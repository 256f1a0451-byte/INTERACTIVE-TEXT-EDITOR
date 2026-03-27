/* editor_render.c — ncurses initialisation, layout computation, window
 *                   creation, render dispatch, remote op application.
 *                   See CLAUDE.md Section 2 M1/M4. */

#include "editor.h"
#include "render.h"
#include "../common/utils.h"
#include <string.h>
#include <stdlib.h>

#define PRESENCE_COLS 20
#define STATUS_ROWS   2

/* ── editor_init ──────────────────────────────────────────────────────────── */

void editor_init(EditorState *ed, PieceTable *doc, ClientNetState *net)
{
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    start_color();
    use_default_colors();

    /* User presence colors 1-8 */
    init_pair(CP_USER1, COLOR_RED,     -1);
    init_pair(CP_USER2, COLOR_GREEN,   -1);
    init_pair(CP_USER3, COLOR_YELLOW,  -1);
    init_pair(CP_USER4, COLOR_BLUE,    -1);
    init_pair(CP_USER5, COLOR_MAGENTA, -1);
    init_pair(CP_USER6, COLOR_CYAN,    -1);
    init_pair(CP_USER7, COLOR_WHITE,   -1);
    init_pair(CP_USER8, COLOR_RED,     -1);  /* wrap: reuse red */
    /* Utility pairs */
    init_pair(CP_GHOST,  COLOR_BLACK, -1);
    init_pair(CP_STATUS, COLOR_BLACK, COLOR_WHITE);
    init_pair(CP_HEADING,COLOR_YELLOW,-1);
    init_pair(CP_CODE,   COLOR_GREEN, -1);
    init_pair(CP_ITALIC, COLOR_CYAN,  -1);
    init_pair(CP_CHAT,   COLOR_MAGENTA,-1);

    memset(ed, 0, sizeof(*ed));
    ed->doc             = doc;
    ed->net             = net;
    ed->last_section_id = -1;
    ed->sel_start       = -1;
    ed->sel_end         = -1;

    editor_calc_layout(ed);
}

/* ── editor_calc_layout ──────────────────────────────────────────────────── */

void editor_calc_layout(EditorState *ed)
{
    int rows = LINES, cols = COLS;

    ed->doc_rows = rows - STATUS_ROWS;
    ed->doc_cols = cols - PRESENCE_COLS - 1;   /* -1 for vertical separator */

    if (ed->doc_rows < 1) ed->doc_rows = 1;
    if (ed->doc_cols < 1) ed->doc_cols = 1;

    int pr_rows = ed->chat_visible ? ed->doc_rows / 2 : ed->doc_rows;
    int ch_rows = ed->doc_rows - pr_rows;

    /* Destroy existing sub-windows */
    if (ed->doc_win)      { delwin(ed->doc_win);      ed->doc_win      = NULL; }
    if (ed->presence_win) { delwin(ed->presence_win); ed->presence_win = NULL; }
    if (ed->chat_win)     { delwin(ed->chat_win);      ed->chat_win     = NULL; }
    if (ed->status_win)   { delwin(ed->status_win);    ed->status_win   = NULL; }

    /* Create sub-windows */
    ed->doc_win      = newwin(ed->doc_rows, ed->doc_cols, 0, 0);
    ed->presence_win = newwin(pr_rows, PRESENCE_COLS, 0, ed->doc_cols + 1);
    if (ed->chat_visible && ch_rows > 2)
        ed->chat_win = newwin(ch_rows, PRESENCE_COLS, pr_rows, ed->doc_cols + 1);
    ed->status_win   = newwin(STATUS_ROWS, cols, ed->doc_rows, 0);

    if (ed->doc_win) {
        keypad(ed->doc_win, TRUE);
        scrollok(ed->doc_win, FALSE);
    }

    /* Vertical separator */
    clear(); refresh();
    mvvline(0, ed->doc_cols, ACS_VLINE, ed->doc_rows);
    mvhline(ed->doc_rows, 0, ACS_HLINE, cols);
    refresh();
}

/* ── editor_apply_remote_op ──────────────────────────────────────────────── */

void editor_apply_remote_op(EditorState *ed, const EditOp *op)
{
    if (!ed->doc) return;
    if (op->type == EDIT_INSERT)
        pt_insert(ed->doc, op->pos, op->text, op->text_len);
    else if (op->type == EDIT_DELETE)
        pt_delete(ed->doc, op->pos, op->text_len);
    else   /* EDIT_FORMAT */
        pt_insert(ed->doc, op->pos, op->text,
                  strnlen(op->text, sizeof(op->text)));
    editor_render_all(ed);
}

/* ── editor_render_all ───────────────────────────────────────────────────── */

void editor_render_all(EditorState *ed)
{
    if (!ed->doc_win) return;

    /* Document viewport */
    RenderContext rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.win           = ed->doc_win;
    rctx.max_row       = ed->doc_rows - 1;
    rctx.max_col       = ed->doc_cols - 1;
    rctx.scroll_offset = ed->scroll_offset;
    if (ed->cursor_count > 0) {
        int n = ed->cursor_count > 8 ? 8 : ed->cursor_count;
        memcpy(rctx.remote_cursors, ed->remote_cursors, (size_t)n * sizeof(CursorState));
        rctx.cursor_count = n;
    }
    render_document(&rctx, ed->doc,
                    ed->cursor_line, ed->cursor_col,
                    ed->ghost_text, ed->ghost_active,
                    ed->sel_start,  ed->sel_end);

    /* Presence panel */
    if (ed->presence_win)
        render_presence_panel(ed->presence_win,
                              ed->net->session.username,
                              ed->net->session.color_id,
                              ed->remote_cursors, ed->cursor_count,
                              ed->section_locked, ed->lock_owner);

    /* Status bar */
    if (ed->status_win)
        render_status_bar(ed->status_win, ed->doc,
                          ed->net->session.username,
                          ed->net->session.role,
                          ed->net->state,
                          ed->cursor_line, ed->cursor_col,
                          ed->section_locked, ed->lock_owner, 0);

    /* Chat panel (optional) */
    if (ed->chat_visible && ed->chat_win)
        render_chat_panel(ed->chat_win, NULL, 0, 0, "", 0);

    doupdate();
}

/* ── editor_destroy ──────────────────────────────────────────────────────── */

void editor_destroy(EditorState *ed)
{
    if (ed->doc_win)      delwin(ed->doc_win);
    if (ed->presence_win) delwin(ed->presence_win);
    if (ed->chat_win)     delwin(ed->chat_win);
    if (ed->status_win)   delwin(ed->status_win);
    endwin();
}
