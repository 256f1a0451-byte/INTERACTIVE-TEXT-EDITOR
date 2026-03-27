/* render.h — ncurses viewport renderer: document, presence, status, chat.
 *            Markup tags stored inline (<b>,<i>,<h1>, etc.) are parsed and
 *            translated into ncurses attributes. See CLAUDE.md Section 2 M1. */

#ifndef RENDER_H
#define RENDER_H

#include <ncurses.h>
#include <stddef.h>
#include <time.h>
#include "../common/piece_table.h"
#include "../common/protocol.h"
#include "net_client.h"   /* ConnectionState, ClientSession */

/* RenderContext — viewport state passed to render_document. */
typedef struct {
    WINDOW     *win;
    int         row, col;          /* current draw position (internal)    */
    int         max_row, max_col;  /* window height-1, width-1            */
    int         scroll_offset;     /* first document line to display      */
    CursorState remote_cursors[8]; /* other users' cursor positions       */
    int         cursor_count;
} RenderContext;

/**
 * render_document - Render the document viewport.
 * Parses inline markup tags, applies ncurses attributes. Draws remote cursor
 * markers (color '|'), selection highlight (A_REVERSE), and ghost text (dim).
 *
 * @ctx:         RenderContext (win, scroll, remote cursors).
 * @pt:          PieceTable to render.
 * @cursor_line: local cursor line (0-based).
 * @cursor_col:  local cursor column (0-based).
 * @ghost_text:  AI ghost text to show after cursor (NULL or empty = none).
 * @ghost_active: non-zero if ghost text should be shown.
 * @sel_start:   selection start byte offset (-1 = no selection).
 * @sel_end:     selection end byte offset.
 */
void render_document(RenderContext *ctx, PieceTable *pt,
                     int cursor_line, int cursor_col,
                     const char *ghost_text, int ghost_active,
                     int sel_start, int sel_end);

/**
 * render_presence_panel - Render the right-side user presence panel.
 * Shows ONLINE header, colored username badge, role, and Ln/Col for each user.
 *
 * @win:           ncurses window (20 chars wide).
 * @self_username: local user's username.
 * @self_color:    local user's color_id (1-8).
 * @cursors:       remote cursor array.
 * @count:         number of remote cursors.
 * @section_locked: 1 if current section is locked.
 * @lock_owner:    username of lock owner (or empty).
 */
void render_presence_panel(WINDOW *win, const char *self_username, int self_color,
                            CursorState *cursors, int count,
                            int section_locked, const char *lock_owner);

/**
 * render_status_bar - Render the 2-row status bar at the bottom.
 * Row 1: words/chars/lines/position.
 * Row 2: doc name, user count, connection state, role, save time.
 */
void render_status_bar(WINDOW *win, PieceTable *pt,
                       const char *username, int role,
                       ConnectionState conn_state,
                       int cursor_line, int cursor_col,
                       int section_locked, const char *lock_owner,
                       time_t last_saved);

/**
 * render_chat_panel - Render the chat/AI panel.
 * @messages:     array of NUL-terminated message strings.
 * @msg_count:    number of messages.
 * @scroll:       scroll offset (0 = oldest visible).
 * @input_buf:    current chat input being typed.
 * @chat_mode_ai: 1 = AI mode header; 0 = normal chat.
 */
void render_chat_panel(WINDOW *win, char messages[][256], int msg_count,
                       int scroll, const char *input_buf, int chat_mode_ai);

/**
 * parse_markup_segment - Strip markup tags from @text and return clean text
 * plus ncurses attribute flags for the opening tag.
 *
 * @text:      input text possibly containing markup.
 * @len:       byte count of @text.
 * @attr_out:  set to the ncurses attr_t for this segment.
 * @clean_out: destination for stripped text.
 * @clean_cap: size of @clean_out buffer.
 *
 * Returns the length of clean text written.
 */
size_t parse_markup_segment(const char *text, size_t len,
                             attr_t *attr_out, char *clean_out, size_t clean_cap);

#endif /* RENDER_H */
