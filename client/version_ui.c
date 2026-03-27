#include "version_ui.h"
#include "net_client.h"
#include "render.h"
#include "../common/protocol.h"
#include "../common/json.h"
#include "../common/piece_table.h"
#include "../common/utils.h"

#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <pthread.h>

/* Static helper: format timestamp as YYYY-MM-DD HH:MM:SS */
static void format_timestamp(uint64_t ts, char *buf, size_t bufsiz) {
    time_t sec = (time_t)(ts / 1000);  /* ts is in milliseconds from epoch */
    struct tm *tm_info = localtime(&sec);
    if (tm_info) {
        strftime(buf, bufsiz, "%Y-%m-%d %H:%M:%S", tm_info);
    } else {
        snprintf(buf, bufsiz, "???");
    }
}

/**
 * vui_init - Initialize the version UI state and create overlay windows.
 */
int vui_init(VersionUIState *vui) {
    if (!vui) return -1;

    memset(vui, 0, sizeof(*vui));

    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);

    int list_width = max_x * 40 / 100;
    int preview_width = max_x - list_width;
    int panel_height = max_y - 4;  /* leave room for status bar at bottom */

    /* Create list window (left side) */
    vui->list_win = newwin(panel_height, list_width, 2, 0);
    if (!vui->list_win) {
        fprintf(stderr, "[ERROR] Failed to create list window\n");
        return -1;
    }
    box(vui->list_win, 0, 0);
    mvwprintw(vui->list_win, 0, 1, " Version History ");
    wrefresh(vui->list_win);

    /* Create preview window (right side) */
    vui->preview_win = newwin(panel_height, preview_width, 2, list_width);
    if (!vui->preview_win) {
        fprintf(stderr, "[ERROR] Failed to create preview window\n");
        delwin(vui->list_win);
        return -1;
    }
    box(vui->preview_win, 0, 0);
    mvwprintw(vui->preview_win, 0, 1, " Preview (Read-Only) ");
    wrefresh(vui->preview_win);

    vui->visible = 0;
    vui->count = 0;
    vui->selected = 0;
    vui->scroll = 0;

    return 0;
}

/**
 * vui_destroy - Cleanup and delete overlay windows.
 */
void vui_destroy(VersionUIState *vui) {
    if (!vui) return;

    if (vui->list_win) {
        delwin(vui->list_win);
        vui->list_win = NULL;
    }
    if (vui->preview_win) {
        delwin(vui->preview_win);
        vui->preview_win = NULL;
    }
}

/**
 * vui_open - Open the version history panel and fetch version list from server.
 */
int vui_open(VersionUIState *vui, ClientNetState *net) {
    if (!vui || !net) return -1;

    /* Prepare and send MSG_VERSION_LIST */
    JSONObject jo;
    json_init(&jo);
    json_add_string(&jo, "token", net->session_token);

    uint8_t buf[4096];
    size_t buf_len;
    if (json_serialize(&jo, buf, sizeof(buf), &buf_len) < 0) {
        fprintf(stderr, "[ERROR] Failed to serialize VERSION_LIST request\n");
        return -1;
    }

    if (net_send_message(net, MSG_VERSION_LIST, buf, buf_len) < 0) {
        fprintf(stderr, "[ERROR] Failed to send MSG_VERSION_LIST\n");
        return -1;
    }

    /* Wait for MSG_VERSION_LIST_R response */
    uint8_t resp_buf[8192];
    size_t resp_len;
    uint8_t resp_type;

    if (net_recv_message(net, &resp_type, resp_buf, sizeof(resp_buf), &resp_len) < 0) {
        fprintf(stderr, "[ERROR] Failed to receive version list\n");
        return -1;
    }

    if (resp_type != MSG_VERSION_LIST_R) {
        fprintf(stderr, "[ERROR] Expected MSG_VERSION_LIST_R, got 0x%02x\n", resp_type);
        return -1;
    }

    /* Parse response JSON: { "versions": [ { "ts": N, "label": "...", "size": N }, ... ] } */
    JSONObject resp_jo;
    if (json_deserialize(resp_buf, resp_len, &resp_jo) < 0) {
        fprintf(stderr, "[ERROR] Failed to parse VERSION_LIST_R response\n");
        return -1;
    }

    vui->count = 0;
    for (int i = 0; i < resp_jo.field_count && vui->count < 50; i++) {
        JSONField *field = &resp_jo.fields[i];
        if (strcmp(field->key, "versions") == 0 && field->type == JSON_ARRAY) {
            for (int j = 0; j < field->array_len && vui->count < 50; j++) {
                JSONObject *ver = &field->array_objs[j];
                uint64_t ts = 0;
                char label[41] = "";
                size_t size = 0;

                for (int k = 0; k < ver->field_count; k++) {
                    JSONField *vf = &ver->fields[k];
                    if (strcmp(vf->key, "ts") == 0 && vf->type == JSON_NUMBER) {
                        ts = (uint64_t)vf->num_value;
                    } else if (strcmp(vf->key, "label") == 0 && vf->type == JSON_STRING) {
                        strncpy(label, vf->str_value, 40);
                        label[40] = '\0';
                    } else if (strcmp(vf->key, "size") == 0 && vf->type == JSON_NUMBER) {
                        size = (size_t)vf->num_value;
                    }
                }

                vui->entries[vui->count].lamport_ts = ts;
                strncpy(vui->entries[vui->count].label, label, 40);
                vui->entries[vui->count].label[40] = '\0';
                vui->entries[vui->count].size_bytes = size;
                vui->count++;
            }
        }
    }

    vui->visible = 1;
    vui->selected = 0;
    vui->scroll = 0;

    vui_render(vui);
    return 0;
}

/**
 * vui_close - Close the version history panel.
 */
void vui_close(VersionUIState *vui) {
    if (vui) {
        vui->visible = 0;
    }
}

/**
 * vui_handle_input - Process keyboard input in version history panel.
 */
void vui_handle_input(VersionUIState *vui, int key, ClientNetState *net) {
    if (!vui || !vui->visible) return;

    switch (key) {
        case KEY_UP:
            if (vui->selected > 0) {
                vui->selected--;
            }
            vui_render(vui);
            break;

        case KEY_DOWN:
            if (vui->selected < vui->count - 1) {
                vui->selected++;
            }
            vui_render(vui);
            break;

        case 'R':
        case 'r': {
            /* Show revert confirmation */
            mvprintw(23, 0, "Revert to this version? [y/N] ");
            refresh();

            int confirm = getch();
            if (confirm == 'y' || confirm == 'Y') {
                /* Send MSG_VERSION_REVERT */
                JSONObject jo;
                json_init(&jo);
                json_add_string(&jo, "token", net->session_token);
                json_add_number(&jo, "version_index", vui->selected);

                uint8_t buf[1024];
                size_t buf_len;
                if (json_serialize(&jo, buf, sizeof(buf), &buf_len) == 0) {
                    net_send_message(net, MSG_VERSION_REVERT, buf, buf_len);
                }
            }

            /* Clear status line */
            move(23, 0);
            clrtoeol();
            refresh();

            vui_close(vui);
            break;
        }

        case 27:  /* ESC */
        case 'q':
        case 'Q':
            vui_close(vui);
            break;

        default:
            break;
    }
}

/**
 * vui_render - Render the entire version history panel.
 */
void vui_render(VersionUIState *vui) {
    if (!vui || !vui->visible) return;

    vui_render_list(vui);
    vui_render_preview(vui);
}

/**
 * vui_render_list - Render the version list on the left window.
 */
void vui_render_list(VersionUIState *vui) {
    if (!vui || !vui->list_win) return;

    int max_y, max_x;
    getmaxyx(vui->list_win, max_y, max_x);

    wclear(vui->list_win);
    box(vui->list_win, 0, 0);
    mvwprintw(vui->list_win, 0, 1, " Version History ");

    int row = 2;
    for (int i = 0; i < vui->count && row < max_y - 1; i++) {
        VersionEntry *ve = &vui->entries[i];

        /* Format timestamp */
        char ts_buf[64];
        format_timestamp(ve->lamport_ts, ts_buf, sizeof(ts_buf));

        /* Format size */
        char size_str[32];
        if (ve->size_bytes < 1024) {
            snprintf(size_str, sizeof(size_str), "%lu B", ve->size_bytes);
        } else {
            snprintf(size_str, sizeof(size_str), "%lu KB", ve->size_bytes / 1024);
        }

        char line[max_x];
        snprintf(line, max_x, " %d. [%s] %s (%s)",
                 i + 1, ts_buf, ve->label, size_str);

        if (i == vui->selected) {
            wattron(vui->list_win, A_REVERSE);
        }

        mvwprintw(vui->list_win, row, 0, "%-*s", max_x - 2, line);

        if (i == vui->selected) {
            wattroff(vui->list_win, A_REVERSE);
        }

        row++;
    }

    mvwprintw(vui->list_win, max_y - 2, 1, "[↑/↓ navigate] [R revert] [ESC close]");
    wrefresh(vui->list_win);
}

/**
 * vui_render_preview - Render preview of the selected version.
 */
void vui_render_preview(VersionUIState *vui) {
    if (!vui || !vui->preview_win || vui->selected >= vui->count) return;

    int max_y, max_x;
    getmaxyx(vui->preview_win, max_y, max_x);

    wclear(vui->preview_win);
    box(vui->preview_win, 0, 0);
    mvwprintw(vui->preview_win, 0, 1, " Preview (Read-Only) ");

    VersionEntry *ve = &vui->entries[vui->selected];

    /* Format metadata line */
    char ts_buf[64];
    format_timestamp(ve->lamport_ts, ts_buf, sizeof(ts_buf));

    mvwprintw(vui->preview_win, 2, 2, "Label: %s", ve->label);
    mvwprintw(vui->preview_win, 3, 2, "Time:  %s", ts_buf);
    mvwprintw(vui->preview_win, 4, 2, "Size:  %lu bytes", ve->size_bytes);

    /* TODO: In full implementation, would fetch and deserialize the snapshot
     * from server and display first 20 lines of content here.
     * For now, show placeholder. */
    mvwprintw(vui->preview_win, 6, 2, "[Preview content would load here]");
    mvwprintw(vui->preview_win, 7, 2, "(Full implementation fetches snapshot)");

    wrefresh(vui->preview_win);
}
