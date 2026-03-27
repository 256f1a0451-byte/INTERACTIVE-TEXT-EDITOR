/* version_ui.c — Version history panel implementation: ncurses overlay,
 *                version list navigation, right-pane read-only preview,
 *                MSG_VERSION_LIST / REVERT send/receive. See CLAUDE.md R2. */

#include "version_ui.h"
#include "../common/protocol.h"
#include "../common/utils.h"
#include "../common/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static int parse_version_list(const char *json, VersionEntryUI *entries, int max)
{
    const char *p = json;
    int count = 0;
    char *ts_str, *label_str, *author_str, *saved_str, *size_str;

    /* Simple JSON array parsing for version entries */
    p = strchr(p, '[');
    if (!p) return 0;
    p++;

    while (*p && count < max) {
        /* Skip whitespace and commas */
        while (*p == ' ' || *p == '\n' || *p == ',' || *p == '\t') p++;
        if (*p == ']') break;
        if (*p != '{') break;

        /* Find fields in this object */
        const char *obj_start = p;
        const char *obj_end = strchr(p, '}');
        if (!obj_end) break;

        /* Extract lamport_ts */
        ts_str = strstr(obj_start, "\"lamport_ts\":");
        if (ts_str && ts_str < obj_end) {
            ts_str += 13;
            entries[count].lamport_ts = (uint64_t)strtoull(ts_str, NULL, 10);
        }

        /* Extract label */
        label_str = strstr(obj_start, "\"label\":\"");
        if (label_str && label_str < obj_end) {
            label_str += 9;
            int i = 0;
            while (*label_str && *label_str != '"' && i < 40) {
                entries[count].label[i++] = *label_str++;
            }
            entries[count].label[i] = '\0';
        }

        /* Extract author */
        author_str = strstr(obj_start, "\"author\":\"");
        if (author_str && author_str < obj_end) {
            author_str += 10;
            int i = 0;
            while (*author_str && *author_str != '"' && i < 63) {
                entries[count].author[i++] = *author_str++;
            }
            entries[count].author[i] = '\0';
        }

        /* Extract saved_at */
        saved_str = strstr(obj_start, "\"saved_at\":");
        if (saved_str && saved_str < obj_end) {
            saved_str += 11;
            entries[count].saved_at = (time_t)strtol(saved_str, NULL, 10);
        }

        /* Extract size_bytes */
        size_str = strstr(obj_start, "\"size_bytes\":");
        if (size_str && size_str < obj_end) {
            size_str += 13;
            entries[count].size_bytes = (size_t)strtoul(size_str, NULL, 10);
        }

        entries[count].index = count;
        count++;
        p = obj_end + 1;
    }
    return count;
}

/* ── API Implementation ───────────────────────────────────────────────────── */

int vui_init(VersionUIState *vui)
{
    int max_y, max_x, list_width;

    if (!vui) return -1;
    memset(vui, 0, sizeof(*vui));

    getmaxyx(stdscr, max_y, max_x);
    list_width = max_x * VUI_LIST_WIDTH_PCT / 100;

    /* Create list window (left 40%) */
    vui->panel_win = newwin(max_y - 4, list_width, 2, 0);
    if (!vui->panel_win) return -1;

    /* Create preview window (right 60%) */
    vui->preview_win = newwin(max_y - 4, max_x - list_width, 2, list_width);
    if (!vui->preview_win) {
        delwin(vui->panel_win);
        return -1;
    }

    keypad(vui->panel_win, TRUE);
    keypad(vui->preview_win, TRUE);
    return 0;
}

int vui_open(VersionUIState *vui, ClientNetState *net)
{
    char json_req[128], payload[8192];
    uint8_t msg_type;
    ssize_t len;

    if (!vui || !net) return -1;
    if (net->state != CONN_ONLINE) return -1;

    /* Send MSG_VERSION_LIST request */
    snprintf(json_req, sizeof(json_req), "{\"token\":\"%s\"}", net->session.token);
    if (send_message(net->fd, MSG_VERSION_LIST, json_req) != 0) return -1;

    /* Wait for response (blocking) */
    len = recv_message(net->fd, &msg_type, payload, sizeof(payload));
    if (len < 0 || msg_type != MSG_VERSION_LIST_R) return -1;

    /* Parse version list */
    vui->count = parse_version_list(payload, vui->entries, VUI_MAX_ENTRIES);
    vui->selected = 0;
    vui->scroll = 0;
    vui->visible = 1;
    vui->confirming = 0;
    vui->preview_loaded = 0;

    vui_render(vui);
    vui_render_preview(vui, net);
    return 0;
}

void vui_close(VersionUIState *vui)
{
    if (!vui) return;
    vui->visible = 0;
    werase(vui->panel_win);
    werase(vui->preview_win);
    wrefresh(vui->panel_win);
    wrefresh(vui->preview_win);
}

int vui_handle_input(VersionUIState *vui, int key, ClientNetState *net)
{
    char json_req[256];

    if (!vui || !vui->visible) return 0;

    /* Handle confirmation dialog */
    if (vui->confirming) {
        if (key == 'y' || key == 'Y') {
            /* Send revert request */
            snprintf(json_req, sizeof(json_req),
                     "{\"token\":\"%s\",\"version_index\":%d}",
                     net->session.token, vui->entries[vui->selected].index);
            send_message(net->fd, MSG_VERSION_REVERT, json_req);
            vui_close(vui);
            return 0;
        } else if (key == 'n' || key == 'N' || key == 27) {
            vui->confirming = 0;
            vui_render(vui);
            return 1;
        }
        return 1;
    }

    switch (key) {
    case KEY_UP:
        if (vui->selected > 0) {
            vui->selected--;
            vui->preview_loaded = 0;
            if (vui->selected < vui->scroll) {
                vui->scroll = vui->selected;
            }
            vui_render(vui);
            vui_render_preview(vui, net);
        }
        break;

    case KEY_DOWN:
        if (vui->selected < vui->count - 1) {
            vui->selected++;
            vui->preview_loaded = 0;
            {
                int max_y, max_x;
                getmaxyx(vui->panel_win, max_y, max_x);
                (void)max_x;
                if (vui->selected >= vui->scroll + max_y - 4) {
                    vui->scroll++;
                }
            }
            vui_render(vui);
            vui_render_preview(vui, net);
        }
        break;

    case 'r': case 'R': case KEY_F(5):
        if (vui->count > 0) {
            vui->confirming = 1;
            vui_render(vui);
        }
        break;

    case 27: case 'q': case 'Q':
        vui_close(vui);
        return 0;

    case KEY_ENTER: case '\n':
        /* Enter on a version could show more details or preview */
        vui_render_preview(vui, net);
        break;
    }

    return 1;
}

void vui_render(VersionUIState *vui)
{
    int max_y, max_x, i, y;
    char time_str[32], line[256];
    struct tm *tm_info;

    if (!vui || !vui->panel_win) return;

    getmaxyx(vui->panel_win, max_y, max_x);
    werase(vui->panel_win);
    box(vui->panel_win, 0, 0);

    /* Title */
    wattron(vui->panel_win, A_BOLD);
    mvwprintw(vui->panel_win, 0, 2, " Version History (%d) ", vui->count);
    wattroff(vui->panel_win, A_BOLD);

    /* Version list */
    y = 1;
    for (i = vui->scroll; i < vui->count && y < max_y - 2; i++, y++) {
        tm_info = localtime(&vui->entries[i].saved_at);
        if (tm_info) {
            strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);
        } else {
            snprintf(time_str, sizeof(time_str), "Unknown");
        }

        snprintf(line, sizeof(line), " %2d. [%s] %-12s (%zu KB)",
                 i + 1, time_str, vui->entries[i].label,
                 vui->entries[i].size_bytes / 1024);

        if (i == vui->selected) {
            wattron(vui->panel_win, A_REVERSE);
        }
        mvwprintw(vui->panel_win, y, 1, "%-*.*s", max_x - 3, max_x - 3, line);
        if (i == vui->selected) {
            wattroff(vui->panel_win, A_REVERSE);
        }
    }

    /* Confirmation dialog */
    if (vui->confirming) {
        int cy = max_y / 2;
        wattron(vui->panel_win, A_BOLD | A_REVERSE);
        mvwprintw(vui->panel_win, cy, 2, " Revert to this version? [y/N] ");
        wattroff(vui->panel_win, A_BOLD | A_REVERSE);
    }

    /* Help line */
    mvwprintw(vui->panel_win, max_y - 1, 2, "[Up/Dn] Select [R]evert [Q]uit");
    wrefresh(vui->panel_win);
}

void vui_render_preview(VersionUIState *vui, ClientNetState *net)
{
    int max_y, max_x, line, col;
    const char *p;
    (void)net; /* Preview fetching would require additional protocol support */

    if (!vui || !vui->preview_win) return;

    getmaxyx(vui->preview_win, max_y, max_x);
    werase(vui->preview_win);
    box(vui->preview_win, 0, 0);

    /* Title */
    wattron(vui->preview_win, A_BOLD);
    mvwprintw(vui->preview_win, 0, 2, " [Read-only Preview] ");
    wattroff(vui->preview_win, A_BOLD);

    if (vui->count == 0 || vui->selected >= vui->count) {
        mvwprintw(vui->preview_win, 2, 2, "(No version selected)");
        wrefresh(vui->preview_win);
        return;
    }

    /* Show version metadata */
    mvwprintw(vui->preview_win, 2, 2, "Timestamp: %llu",
              (unsigned long long)vui->entries[vui->selected].lamport_ts);
    mvwprintw(vui->preview_win, 3, 2, "Label: %s",
              vui->entries[vui->selected].label);
    mvwprintw(vui->preview_win, 4, 2, "Author: %s",
              vui->entries[vui->selected].author);
    mvwprintw(vui->preview_win, 5, 2, "Size: %zu bytes",
              vui->entries[vui->selected].size_bytes);

    /* SIMPLIFICATION: Full preview would require fetching snapshot content
     * from server. For now, show metadata only. A full implementation would
     * send a version preview request and display the document content. */
    mvwprintw(vui->preview_win, 7, 2, "--- Preview not available ---");
    mvwprintw(vui->preview_win, 8, 2, "Press R to revert to this version");

    /* If we had preview text, display it */
    if (vui->preview_loaded && vui->preview_text[0]) {
        p = vui->preview_text;
        line = 7;
        col = 2;
        while (*p && line < max_y - 2) {
            if (*p == '\n') {
                line++;
                col = 2;
            } else if (col < max_x - 2) {
                mvwaddch(vui->preview_win, line, col++, *p);
            }
            p++;
        }
    }

    wrefresh(vui->preview_win);
}

void vui_destroy(VersionUIState *vui)
{
    if (!vui) return;
    if (vui->panel_win) {
        delwin(vui->panel_win);
        vui->panel_win = NULL;
    }
    if (vui->preview_win) {
        delwin(vui->preview_win);
        vui->preview_win = NULL;
    }
}

int vui_is_visible(VersionUIState *vui)
{
    return vui ? vui->visible : 0;
}
