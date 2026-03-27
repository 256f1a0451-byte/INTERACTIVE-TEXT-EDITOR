/* editor.h — ncurses layout engine: window management, input loop,
 *            remote op application. See CLAUDE.md Section 2 M1/M4/M7. */

#ifndef EDITOR_H
#define EDITOR_H

#include <ncurses.h>
#include "../common/piece_table.h"
#include "../common/protocol.h"
#include "net_client.h"

/* ncurses color pair assignments */
#define CP_USER1    1   /* red     — user presence colors 1-8 */
#define CP_USER2    2
#define CP_USER3    3
#define CP_USER4    4
#define CP_USER5    5
#define CP_USER6    6
#define CP_USER7    7
#define CP_USER8    8
#define CP_GHOST    9   /* dim gray for ghost/AI text           */
#define CP_STATUS  10   /* status bar (black on white)          */
#define CP_HEADING 11   /* yellow for headings                  */
#define CP_CODE    12   /* green  for inline code               */
#define CP_ITALIC  13   /* cyan   for italic                    */
#define CP_CHAT    14   /* magenta for chat panel               */

/* EditorState — all ncurses and cursor state for the editing session. */
typedef struct {
    PieceTable     *doc;           /* local PieceTable (populated by server)  */
    ClientNetState *net;           /* network layer                           */
    WINDOW         *doc_win;       /* main document viewport                  */
    WINDOW         *presence_win;  /* right-side user list                    */
    WINDOW         *chat_win;      /* chat/AI panel (toggled)                 */
    WINDOW         *status_win;    /* 2-row status bar at bottom              */
    int             cursor_line;   /* 0-based line in document                */
    int             cursor_col;    /* 0-based column                          */
    int             scroll_offset; /* first visible line                      */
    int             chat_visible;  /* 1 = chat panel shown                    */
    int             doc_rows;      /* viewport height (computed)              */
    int             doc_cols;      /* viewport width  (computed)              */
    char            clipboard[8192];
    size_t          clipboard_len;
    char            ghost_text[512];  /* AI ghost text                        */
    int             ghost_active;
    int             sel_start;     /* selection: byte offsets                 */
    int             sel_end;
    int             selecting;
    CursorState     remote_cursors[8]; /* presence info from server           */
    int             cursor_count;
    int             section_locked;   /* 1 = current section is locked        */
    char            lock_owner[64];   /* username of lock holder              */
    int             last_section_id;  /* section_id of last cursor position   */
} EditorState;

/**
 * editor_init - Initialise ncurses, create all sub-windows, define color pairs.
 * @doc: local PieceTable. @net: network state.
 */
void editor_init(EditorState *ed, PieceTable *doc, ClientNetState *net);

/**
 * editor_calc_layout - Recompute window sizes from current LINES/COLS.
 * Called on init and on SIGWINCH.
 */
void editor_calc_layout(EditorState *ed);

/**
 * editor_run - Main blocking input loop. Returns when user quits (Ctrl+Q).
 */
void editor_run(EditorState *ed);

/**
 * editor_handle_navigation - Process arrow/Home/End/PgUp/PgDn keys.
 * Sends MSG_LOCK_REQ/RELEASE when section changes, and MSG_CURSOR_UPDATE.
 */
void editor_handle_navigation(EditorState *ed, int key);

/**
 * editor_handle_text_input - Build and send INSERT EditOp; no local apply.
 * Read-only role: shows status message and returns immediately.
 */
void editor_handle_text_input(EditorState *ed, int ch);

/**
 * editor_handle_formatting - Build and send FORMAT EditOp for tag @key.
 */
void editor_handle_formatting(EditorState *ed, int key);

/**
 * editor_handle_clipboard - Ctrl+C copy, Ctrl+X cut, Ctrl+V paste.
 */
void editor_handle_clipboard(EditorState *ed, int key);

/**
 * editor_handle_special - Ctrl+T chat, Ctrl+S save, Ctrl+R reconnect, etc.
 * Returns 1 if the editor should exit (Ctrl+Q), 0 otherwise.
 */
int editor_handle_special(EditorState *ed, int key);

/**
 * editor_apply_remote_op - Apply server-confirmed EditOp to local PieceTable.
 * Called by the op-drain thread; triggers re-render.
 */
void editor_apply_remote_op(EditorState *ed, const EditOp *op);

/**
 * editor_render_all - Redraw all windows and call doupdate().
 */
void editor_render_all(EditorState *ed);

/**
 * editor_cursor_to_pos - Compute byte offset in document for current cursor.
 */
size_t editor_cursor_to_pos(const EditorState *ed);

/**
 * editor_destroy - endwin() and delete all sub-windows.
 */
void editor_destroy(EditorState *ed);

#endif /* EDITOR_H */
