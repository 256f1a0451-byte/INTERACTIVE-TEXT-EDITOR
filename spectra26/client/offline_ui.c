/* offline_ui.c — Offline merge conflict resolution UI: split-pane display,
 *                L/S/E choice handling, MSG_MERGE_COMMIT sending.
 *                Core offline logging logic is in offline.c.
 *                See CLAUDE.md Section 2 M6. */

#include "offline.h"
#include "../common/utils.h"

#include <string.h>

/* ── API Implementation: Conflict Resolution ──────────────────────────────── */

/**
 * offline_resolve_conflict - Send resolved conflict text to server.
 *
 * Sends MSG_MERGE_COMMIT with the resolved text for the given section.
 * Escapes special characters (", \) for JSON safety.
 *
 * @net:       Client network state.
 * @conflict:  The conflict being resolved.
 * @choice:    RESOLVE_LOCAL, RESOLVE_SERVER, or RESOLVE_EDITED.
 * @edit_text: For RESOLVE_EDITED, the manually edited text. NULL otherwise.
 *
 * Returns 0 on success, -1 on send failure or invalid input.
 */
int offline_resolve_conflict(ClientNetState *net, MergeConflict *conflict,
                              int choice, const char *edit_text)
{
    char json[8192], escaped[4096];
    const char *resolved_text;
    size_t i, j;

    if (!net || !conflict) return -1;
    if (net->state != CONN_ONLINE) return -1;

    switch (choice) {
    case RESOLVE_LOCAL:  resolved_text = conflict->local_text; break;
    case RESOLVE_SERVER: resolved_text = conflict->server_text; break;
    case RESOLVE_EDITED: resolved_text = edit_text ? edit_text : ""; break;
    default: return -1;
    }

    /* Escape special characters for JSON encoding */
    j = 0;
    for (i = 0; resolved_text[i] && j < sizeof(escaped) - 2; i++) {
        if (resolved_text[i] == '"' || resolved_text[i] == '\\') {
            escaped[j++] = '\\';
        }
        if (resolved_text[i] == '\n') {
            escaped[j++] = '\\';
            escaped[j++] = 'n';
        } else if (resolved_text[i] == '\r') {
            escaped[j++] = '\\';
            escaped[j++] = 'r';
        } else {
            escaped[j++] = resolved_text[i];
        }
    }
    escaped[j] = '\0';

    snprintf(json, sizeof(json),
             "{\"token\":\"%s\",\"section_id\":%d,\"resolved_text\":\"%s\"}",
             net->session.token, conflict->section_id, escaped);

    return send_message(net->fd, MSG_MERGE_COMMIT, json);
}

/**
 * offline_show_merge_ui - Display ncurses split-pane merge conflict UI.
 *
 * Shows a split-pane view with navigation and resolution options:
 *   Left pane:  local version of conflicting text.
 *   Right pane: server version of conflicting text.
 *
 * Keys:
 *   Up/Down: navigate between conflicts.
 *   L: keep local version for current conflict.
 *   S: keep server version for current conflict.
 *   E: mark as edited (caller provides edit buffer).
 *   Enter: confirm all resolutions and exit (requires all resolved).
 *   Esc: cancel and return -1.
 *
 * @win:         ncurses window to render in.
 * @conflicts:   Array of conflicts to resolve.
 * @count:       Number of conflicts.
 * @choices_out: Array to receive user choices (RESOLVE_* values).
 * @edits_out:   Array of edited text buffers (4096 each) for RESOLVE_EDITED.
 *
 * Returns 0 when all conflicts resolved, -1 if user cancels (Esc).
 */
int offline_show_merge_ui(WINDOW *win, MergeConflict *conflicts, int count,
                          int *choices_out, char edits_out[][4096])
{
    int curr = 0, ch, mid, max_y, max_x, i, line;
    int all_resolved = 0;

    if (!win || !conflicts || count <= 0 || !choices_out) return -1;
    getmaxyx(win, max_y, max_x);
    mid = max_x / 2;

    /* Initialise all choices to unresolved (-1) */
    for (i = 0; i < count; i++) choices_out[i] = -1;

    keypad(win, TRUE);  /* Enable arrow key handling */

    while (!all_resolved) {
        werase(win);
        box(win, 0, 0);

        /* Title bar with conflict counter */
        mvwprintw(win, 0, 2, " Merge Conflicts (%d/%d) ", curr + 1, count);
        mvwprintw(win, 0, max_x - 20, " Section %d ",
                  conflicts[curr].section_id);

        /* Left pane header: local version */
        wattron(win, A_BOLD);
        mvwprintw(win, 1, 2, "LOCAL VERSION (press L)");
        wattroff(win, A_BOLD);

        /* Display local text (wrap at pane width) */
        for (line = 0; line < max_y - 6 && conflicts[curr].local_text[line * (mid - 4)]; line++) {
            mvwprintw(win, 2 + line, 2, "%.*s", mid - 4,
                      conflicts[curr].local_text + line * (mid - 4));
        }

        /* Vertical separator */
        mvwvline(win, 1, mid, ACS_VLINE, max_y - 3);

        /* Right pane header: server version */
        wattron(win, A_BOLD);
        mvwprintw(win, 1, mid + 2, "SERVER VERSION (press S)");
        wattroff(win, A_BOLD);

        /* Display server text */
        for (line = 0; line < max_y - 6 && conflicts[curr].server_text[line * (mid - 4)]; line++) {
            mvwprintw(win, 2 + line, mid + 2, "%.*s", mid - 4,
                      conflicts[curr].server_text + line * (mid - 4));
        }

        /* Status line showing current choice */
        mvwprintw(win, max_y - 3, 2, "Current choice: ");
        wattron(win, A_BOLD);
        switch (choices_out[curr]) {
        case RESOLVE_LOCAL:  wprintw(win, "LOCAL");  break;
        case RESOLVE_SERVER: wprintw(win, "SERVER"); break;
        case RESOLVE_EDITED: wprintw(win, "EDITED"); break;
        default:             wprintw(win, "---");    break;
        }
        wattroff(win, A_BOLD);

        /* Help line */
        mvwprintw(win, max_y - 2, 2,
                  "[Up/Down] Navigate  [L]ocal  [S]erver  [E]dit  [Enter] Done  [Esc] Cancel");

        wrefresh(win);

        ch = wgetch(win);
        switch (ch) {
        case KEY_UP:
            if (curr > 0) curr--;
            break;
        case KEY_DOWN:
            if (curr < count - 1) curr++;
            break;
        case 'l': case 'L':
            choices_out[curr] = RESOLVE_LOCAL;
            break;
        case 's': case 'S':
            choices_out[curr] = RESOLVE_SERVER;
            break;
        case 'e': case 'E':
            choices_out[curr] = RESOLVE_EDITED;
            if (edits_out) {
                /* Pre-populate edit buffer with local text */
                snprintf(edits_out[curr], 4096, "%s", conflicts[curr].local_text);
            }
            break;
        case 27: /* Esc key */
            return -1;
        case '\n': case KEY_ENTER:
            /* Check if all conflicts are resolved */
            all_resolved = 1;
            for (i = 0; i < count; i++) {
                if (choices_out[i] < 0) {
                    all_resolved = 0;
                    /* Flash a message that not all conflicts are resolved */
                    mvwprintw(win, max_y - 4, 2, "* Resolve all conflicts first! *");
                    wrefresh(win);
                    napms(500);
                    break;
                }
            }
            break;
        }
    }
    return 0;
}
