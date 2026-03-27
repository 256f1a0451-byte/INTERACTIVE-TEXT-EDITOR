/* editor_input.c — Input loop, key dispatch, EditOp construction.
 *                  Server-authoritative: no local PieceTable mutations.
 *                  See CLAUDE.md Section 2 M2/M4. */

#include "editor.h"
#include "../common/utils.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ── editor_cursor_to_pos ────────────────────────────────────────────────── */

size_t editor_cursor_to_pos(const EditorState *ed)
{
    char   *buf; size_t cap, pos = 0; ssize_t n;
    int     dl = 0, dc = 0;

    cap = ed->doc->total_len + 2;
    buf = malloc(cap);
    if (!buf) return 0;
    n = pt_render(ed->doc, buf, cap);
    if (n <= 0) { free(buf); return 0; }
    for (ssize_t i = 0; i < n; i++) {
        if (dl == ed->cursor_line && dc == ed->cursor_col) { pos=(size_t)i; break; }
        if (buf[i]=='\n') { dl++; dc=0; } else dc++;
    }
    free(buf);
    return pos;
}

/* ── format key → markup tag ──────────────────────────────────────────────── */

static const char *key_to_tag(int key)
{
    switch (key) {
    case 2:       return "<b>";    /* Ctrl+B bold      */
    case 9:       return "<i>";    /* Ctrl+I italic    */
    case 21:      return "<u>";    /* Ctrl+U underline */
    case KEY_F(1):return "<h1>";   /* F1 heading 1     */
    case KEY_F(2):return "<h2>";   /* F2 heading 2     */
    case KEY_F(3):return "<h3>";   /* F3 heading 3     */
    case 12:      return "<li>";   /* Ctrl+L list item */
    case 14:      return "<ol>";   /* Ctrl+N num list  */
    case 11:      return "<code>"; /* Ctrl+K code      */
    default:      return NULL;
    }
}

/* ── editor_handle_navigation ───────────────────────────────────────────── */

void editor_handle_navigation(EditorState *ed, int key)
{
    int max_line = (int)pt_line_count(ed->doc) - 1;
    if (max_line < 0) max_line = 0;

    switch (key) {
    case KEY_UP:    if (ed->cursor_line > 0) ed->cursor_line--; break;
    case KEY_DOWN:  if (ed->cursor_line < max_line) ed->cursor_line++; break;
    case KEY_LEFT:
        if (ed->cursor_col > 0) ed->cursor_col--;
        else if (ed->cursor_line > 0) { ed->cursor_line--; ed->cursor_col = 9999; }
        break;
    case KEY_RIGHT: ed->cursor_col++; break;
    case KEY_HOME:  ed->cursor_col = 0; break;
    case KEY_END:   ed->cursor_col = 9999; break;
    case KEY_PPAGE:
        ed->cursor_line -= ed->doc_rows;
        if (ed->cursor_line < 0) ed->cursor_line = 0;
        break;
    case KEY_NPAGE:
        ed->cursor_line += ed->doc_rows;
        if (ed->cursor_line > max_line) ed->cursor_line = max_line;
        break;
    }

    /* Scroll viewport to keep cursor visible */
    if (ed->cursor_line < ed->scroll_offset)
        ed->scroll_offset = ed->cursor_line;
    if (ed->cursor_line >= ed->scroll_offset + ed->doc_rows)
        ed->scroll_offset = ed->cursor_line - ed->doc_rows + 1;

    /* Section-change: release old lock, request new implicitly */
    int new_sec = ed->cursor_line; /* simplified: line ≈ section */
    if (new_sec != ed->last_section_id) {
        if (ed->last_section_id >= 0 && ed->net->fd >= 0) {
            char js[64];
            snprintf(js,sizeof(js),"{\"section_id\":%d}",ed->last_section_id);
            send_message(ed->net->fd, MSG_LOCK_RELEASE, js);
        }
        ed->last_section_id  = new_sec;
        ed->section_locked   = 0;
        ed->lock_owner[0]    = '\0';
    }

    /* Send cursor position */
    if (ed->net->fd >= 0) {
        char js[128];
        snprintf(js,sizeof(js),"{\"cursor\":%zu}",editor_cursor_to_pos(ed));
        send_message(ed->net->fd, MSG_CURSOR_UPDATE, js);
    }
}

/* ── editor_handle_text_input ───────────────────────────────────────────── */

void editor_handle_text_input(EditorState *ed, int ch)
{
    /* Read-only guard */
    if (ed->net->session.role < 1) {
        if (ed->status_win)
            mvwprintw(ed->status_win, 1, 0, " [READER — editing disabled]");
        return;
    }

    EditOp op;
    memset(&op, 0, sizeof(op));

    if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
        if (editor_cursor_to_pos(ed) == 0) return;
        op.type     = EDIT_DELETE;
        op.pos      = editor_cursor_to_pos(ed) - 1;
        op.text_len = 1;
    } else {
        op.type      = EDIT_INSERT;
        op.pos       = editor_cursor_to_pos(ed);
        op.text[0]   = (char)ch;
        op.text[1]   = '\0';
        op.text_len  = 1;
    }
    snprintf(op.token, 65, "%s", ed->net->session.token);
    net_client_send_op(ed->net, &op);
    /* DO NOT apply locally — wait for server echo */
}

/* ── editor_handle_formatting ────────────────────────────────────────────── */

void editor_handle_formatting(EditorState *ed, int key)
{
    const char *tag = key_to_tag(key);
    if (!tag) return;

    EditOp op;
    memset(&op, 0, sizeof(op));
    op.type     = EDIT_FORMAT;
    op.pos      = editor_cursor_to_pos(ed);
    snprintf(op.text, sizeof(op.text), "%s", tag);
    op.text_len = strlen(tag);
    snprintf(op.token, 65, "%s", ed->net->session.token);
    net_client_send_op(ed->net, &op);
}

/* ── editor_handle_clipboard ─────────────────────────────────────────────── */

void editor_handle_clipboard(EditorState *ed, int key)
{
    char  *buf; size_t cap; ssize_t n;

    if (key == 3 || key == 24) {  /* Ctrl+C or Ctrl+X: copy/cut */
        if (ed->sel_start < 0 || ed->sel_end <= ed->sel_start) return;
        cap = ed->doc->total_len + 2;
        buf = malloc(cap);
        if (!buf) return;
        n = pt_render(ed->doc, buf, cap);
        if (n > 0) {
            size_t len = (size_t)(ed->sel_end - ed->sel_start);
            if (len >= sizeof(ed->clipboard)) len = sizeof(ed->clipboard)-1;
            memcpy(ed->clipboard, buf + ed->sel_start, len);
            ed->clipboard[len] = '\0';
            ed->clipboard_len  = len;
        }
        free(buf);
        if (key == 24) {  /* Ctrl+X: cut */
            EditOp op;
            memset(&op, 0, sizeof(op));
            op.type     = EDIT_DELETE;
            op.pos      = (size_t)ed->sel_start;
            op.text_len = (size_t)(ed->sel_end - ed->sel_start);
            snprintf(op.token,65,"%s",ed->net->session.token);
            net_client_send_op(ed->net, &op);
        }
        ed->sel_start = ed->sel_end = -1; ed->selecting = 0;
    } else if (key == 22 && ed->clipboard_len > 0) {  /* Ctrl+V: paste */
        EditOp op;
        memset(&op, 0, sizeof(op));
        op.type     = EDIT_INSERT;
        op.pos      = editor_cursor_to_pos(ed);
        size_t len  = ed->clipboard_len;
        if (len > sizeof(op.text)-1) len = sizeof(op.text)-1;
        memcpy(op.text, ed->clipboard, len);
        op.text[len]= '\0';
        op.text_len = len;
        snprintf(op.token,65,"%s",ed->net->session.token);
        net_client_send_op(ed->net, &op);
    }
}

/* ── editor_handle_special ───────────────────────────────────────────────── */

int editor_handle_special(EditorState *ed, int key)
{
    switch (key) {
    case 17:  /* Ctrl+Q — quit */
        return 1;
    case 20:  /* Ctrl+T — toggle chat */
        ed->chat_visible = !ed->chat_visible;
        editor_calc_layout(ed);
        break;
    case 19:  /* Ctrl+S — request save (server auto-saves; notify only) */
        if (ed->net->fd >= 0)
            send_message(ed->net->fd, MSG_CHAT, "{\"message\":\"[SAVE]\"}");
        break;
    case 18:  /* Ctrl+R — reconnect */
        if (ed->net->state != CONN_ONLINE)
            net_client_reconnect(ed->net);
        break;
    case 0:   /* Ctrl+Space — toggle selection */
        if (!ed->selecting) {
            ed->sel_start = (int)editor_cursor_to_pos(ed);
            ed->sel_end   = ed->sel_start;
            ed->selecting = 1;
        } else {
            ed->sel_end   = (int)editor_cursor_to_pos(ed);
            ed->selecting = 0;
        }
        break;
    case 1:   /* Ctrl+A — request AI completion */
        if (ed->net->fd >= 0) {
            char js[256];
            snprintf(js,sizeof(js),"{\"pos\":%zu,\"token\":\"%s\"}",
                     editor_cursor_to_pos(ed), ed->net->session.token);
            send_message(ed->net->fd, MSG_AI_COMPLETE_REQ, js);
        }
        break;
    default: break;
    }
    return 0;
}

/* ── editor_run ─────────────────────────────────────────────────────────── */

void editor_run(EditorState *ed)
{
    int ch;
    editor_render_all(ed);
    while (1) {
        ch = wgetch(ed->doc_win ? ed->doc_win : stdscr);
        if (ch == ERR) continue;

        /* Navigation keys */
        if (ch==KEY_UP||ch==KEY_DOWN||ch==KEY_LEFT||ch==KEY_RIGHT||
            ch==KEY_HOME||ch==KEY_END||ch==KEY_PPAGE||ch==KEY_NPAGE) {
            editor_handle_navigation(ed, ch);
        }
        /* Formatting: Ctrl+B/I/U/L/N/K or F1-F3 */
        else if (ch==2||ch==9||ch==21||ch==12||ch==14||ch==11||
                 ch==KEY_F(1)||ch==KEY_F(2)||ch==KEY_F(3)) {
            editor_handle_formatting(ed, ch);
        }
        /* Clipboard: Ctrl+C/X/V */
        else if (ch==3||ch==24||ch==22) {
            editor_handle_clipboard(ed, ch);
        }
        /* Special commands */
        else if (ch==17||ch==20||ch==19||ch==18||ch==0||ch==1) {
            if (editor_handle_special(ed, ch)) break;
        }
        /* Enter / Return */
        else if (ch=='\n'||ch=='\r'||ch==KEY_ENTER) {
            editor_handle_text_input(ed, '\n');
        }
        /* Printable text + backspace */
        else if (ch>=32 && ch<127) {
            editor_handle_text_input(ed, ch);
        }
        else if (ch==KEY_BACKSPACE||ch==127||ch==8) {
            editor_handle_text_input(ed, KEY_BACKSPACE);
        }

        /* Update selection end while dragging */
        if (ed->selecting)
            ed->sel_end = (int)editor_cursor_to_pos(ed);

        editor_render_all(ed);
    }
}
