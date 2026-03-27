/* render.c — ncurses viewport rendering: markup-aware document painter,
 *            presence panel, status bar, and chat panel.
 *            See CLAUDE.md Section 2 M1. */

#include "render.h"
#include "../common/utils.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifndef A_ITALIC
#define A_ITALIC 0
#endif

/* ── Markup tag → ncurses attr ───────────────────────────────────────────── */

static attr_t tag_to_attr(const char *tag)
{
    if (strcmp(tag,"b")==0)    return A_BOLD;
    if (strcmp(tag,"i")==0)    return A_ITALIC;
    if (strcmp(tag,"u")==0)    return A_UNDERLINE;
    if (strcmp(tag,"code")==0) return A_REVERSE | COLOR_PAIR(12);
    if (strcmp(tag,"h1")==0)   return A_BOLD|A_UNDERLINE|COLOR_PAIR(11);
    if (strcmp(tag,"h2")==0)   return A_BOLD|COLOR_PAIR(11);
    if (strcmp(tag,"h3")==0)   return A_ITALIC|COLOR_PAIR(11);
    return A_NORMAL;
}

/* ── render_document ─────────────────────────────────────────────────────── */

void render_document(RenderContext *ctx, PieceTable *pt,
                     int cursor_line, int cursor_col,
                     const char *ghost_text, int ghost_active,
                     int sel_start, int sel_end)
{
    char   *buf; size_t cap; ssize_t total;
    int     dl=0, dc=0;          /* document line/col          */
    int     in_tag=0;
    char    tag_buf[64]; int tl=0;
    attr_t  attr_stk[16]; int astk=0;
    attr_t  cur_attr = A_NORMAL;
    int     li_prefix_pending = 0, ol_num = 1;

    werase(ctx->win);
    cap = pt->total_len + 2;
    buf = malloc(cap);
    if (!buf) return;
    total = pt_render(pt, buf, cap);
    if (total < 0) { free(buf); return; }

    for (ssize_t i = 0; i <= total; i++) {
        unsigned char ch = (i < total) ? (unsigned char)buf[i] : '\n';
        int byte_pos = (int)i;

        /* ── tag state machine ── */
        if (ch == '<' && !in_tag) { in_tag=1; tl=0; tag_buf[0]='\0'; continue; }
        if (in_tag) {
            if (ch == '>' || (ch=='/' && tl>0 && buf[i+1]=='>')) {
                in_tag = 0; tag_buf[tl]='\0';
                int close = (tag_buf[0]=='/');
                const char *tn = close ? tag_buf+1 : tag_buf;
                /* strip attributes from tag name */
                char tn2[32]; int k=0;
                while (tn[k] && tn[k]!=' ' && tn[k]!='/' && k<31) { tn2[k]=tn[k]; k++; }
                tn2[k]='\0';
                if (!close) {
                    attr_t a = tag_to_attr(tn2);
                    if (astk < 16) attr_stk[astk++] = a;
                    if (strcmp(tn2,"li")==0) li_prefix_pending=1;
                    if (strcmp(tn2,"ol")==0) { li_prefix_pending=2; }
                } else {
                    if (astk > 0) astk--;
                }
                /* Recompute current attr */
                cur_attr = A_NORMAL;
                for (int s=0; s<astk; s++) cur_attr |= attr_stk[s];
                if (ch=='/') i++; /* skip > */
            } else if (tl < 63) {
                tag_buf[tl++] = (char)ch;
            }
            continue;
        }

        /* ── visible region check ── */
        int vrow = dl - ctx->scroll_offset;
        if (vrow >= 0 && vrow <= ctx->max_row) {
            wmove(ctx->win, vrow, dc);

            /* List prefix */
            if (li_prefix_pending && dc == 0) {
                wattron(ctx->win, cur_attr);
                if (li_prefix_pending==2) { char num[8]; snprintf(num,8,"%d. ",ol_num++); waddstr(ctx->win,num); dc+=(int)strlen(num); }
                else { waddstr(ctx->win,"* "); dc+=2; }
                li_prefix_pending=0;
                wmove(ctx->win, vrow, dc);
            }

            /* Selection / remote cursor overdraw */
            attr_t disp = cur_attr;
            if (sel_start>=0 && byte_pos>=sel_start && byte_pos<sel_end)
                disp |= A_REVERSE;
            int is_remote_cursor = 0;
            for (int r=0; r<ctx->cursor_count; r++) {
                if ((ssize_t)ctx->remote_cursors[r].cursor_pos == i) {
                    wattron(ctx->win, COLOR_PAIR(ctx->remote_cursors[r].color_id));
                    waddch(ctx->win, '|');
                    wattroff(ctx->win, COLOR_PAIR(ctx->remote_cursors[r].color_id));
                    is_remote_cursor = 1; dc++; break;
                }
            }
            if (!is_remote_cursor) {
                wattron(ctx->win, disp);
                if (ch=='\n' || ch=='\0') waddch(ctx->win,' ');
                else waddch(ctx->win, ch);
                wattroff(ctx->win, disp);
            }

            /* Ghost text after local cursor */
            if (dl==cursor_line && dc==cursor_col+1 && ghost_active && ghost_text && *ghost_text) {
                wattron(ctx->win, COLOR_PAIR(9) | A_DIM);
                waddstr(ctx->win, ghost_text);
                wattroff(ctx->win, COLOR_PAIR(9) | A_DIM);
            }
        }

        /* Advance position */
        if (ch=='\n') { dl++; dc=0; li_prefix_pending=0; }
        else           { dc++; }
        if (vrow > ctx->max_row) break;
    }

    /* Draw local cursor block */
    int vrow = cursor_line - ctx->scroll_offset;
    if (vrow >= 0 && vrow <= ctx->max_row)
        wmove(ctx->win, vrow, cursor_col);
    wnoutrefresh(ctx->win);
    free(buf);
}

/* ── render_presence_panel ───────────────────────────────────────────────── */

void render_presence_panel(WINDOW *win, const char *self_username, int self_color,
                            CursorState *cursors, int count,
                            int section_locked, const char *lock_owner)
{
    int row = 0;
    werase(win);
    wattron(win, A_BOLD);
    mvwprintw(win, row++, 0, "─── ONLINE ─────────");
    wattroff(win, A_BOLD);

    /* Self */
    wattron(win, COLOR_PAIR(self_color));
    mvwprintw(win, row, 0, "█");
    wattroff(win, COLOR_PAIR(self_color));
    mvwprintw(win, row++, 2, "%-16.16s", self_username);

    /* Remote cursors */
    for (int i = 0; i < count && row < getmaxy(win)-1; i++) {
        int cp = (cursors[i].color_id >= 1 && cursors[i].color_id <= 8)
                 ? cursors[i].color_id : 1;
        wattron(win, COLOR_PAIR(cp));
        mvwprintw(win, row, 0, "█");
        wattroff(win, COLOR_PAIR(cp));
        mvwprintw(win, row++, 2, "%-16.16s", cursors[i].username);
    }

    if (section_locked && lock_owner && lock_owner[0]) {
        row++;
        wattron(win, A_BOLD | COLOR_PAIR(3));
        mvwprintw(win, row, 0, "* %-17.17s", lock_owner);
        wattroff(win, A_BOLD | COLOR_PAIR(3));
    }
    wnoutrefresh(win);
}

/* ── render_status_bar ───────────────────────────────────────────────────── */

void render_status_bar(WINDOW *win, PieceTable *pt,
                       const char *username, int role,
                       ConnectionState conn_state,
                       int cursor_line, int cursor_col,
                       int section_locked, const char *lock_owner,
                       time_t last_saved)
{
    size_t words = pt_word_count(pt);
    size_t chars = pt_char_count(pt);
    size_t lines = pt_line_count(pt);
    const char *role_str = (role >= 2) ? "ADMIN" : (role >= 1) ? "EDITOR" : "READER";
    const char *conn_str;
    int         conn_cp = CP_STATUS;

    werase(win);
    wattron(win, COLOR_PAIR(CP_STATUS));

    /* Row 1 */
    mvwprintw(win, 0, 0,
        " Words:%-5zu  Chars:%-6zu  Lines:%-5zu  Ln %d, Col %d",
        words, chars, lines, cursor_line+1, cursor_col+1);

    /* Row 2 */
    switch (conn_state) {
    case CONN_ONLINE:        conn_str="ONLINE";        conn_cp=CP_STATUS; break;
    case CONN_OFFLINE:       conn_str="OFFLINE";       conn_cp=2; break;  /* red bg */
    case CONN_RECONNECTING:  conn_str="RECONNECTING";  conn_cp=3; break;
    default:                 conn_str="DISCONNECTED";  conn_cp=CP_STATUS; break;
    }

    char ts[16]="--:--:--";
    if (last_saved) { struct tm *t=localtime(&last_saved); strftime(ts,sizeof(ts),"%H:%M:%S",t); }

    mvwprintw(win, 1, 0, " [%s] [%s] ", username, role_str);
    wattroff(win, COLOR_PAIR(CP_STATUS));
    wattron(win, COLOR_PAIR(conn_cp) | A_BOLD);
    wprintw(win, "[%s]", conn_str);
    wattroff(win, COLOR_PAIR(conn_cp) | A_BOLD);
    wattron(win, COLOR_PAIR(CP_STATUS));
    if (section_locked && lock_owner && lock_owner[0])
        wprintw(win, " [Locked:%s]", lock_owner);
    wprintw(win, " [Saved:%s]", ts);

    wattroff(win, COLOR_PAIR(CP_STATUS));
    wnoutrefresh(win);
}

/* ── render_chat_panel ───────────────────────────────────────────────────── */

void render_chat_panel(WINDOW *win, char messages[][256], int msg_count,
                       int scroll, const char *input_buf, int chat_mode_ai)
{
    int h = getmaxy(win), i, row = 0;
    werase(win);
    wattron(win, A_BOLD | COLOR_PAIR(CP_CHAT));
    mvwprintw(win, 0, 0, chat_mode_ai ? "─── AI CHAT ─────────" : "─── CHAT ────────────");
    wattroff(win, A_BOLD | COLOR_PAIR(CP_CHAT));
    row = 1;
    int start = (msg_count > h-2) ? msg_count-(h-2) : 0;
    start += scroll;
    if (start < 0) start = 0;
    for (i = start; i < msg_count && row < h-1; i++)
        mvwprintw(win, row++, 0, "%.*s", getmaxx(win), messages[i]);
    /* Input line */
    mvwprintw(win, h-1, 0, "> %s", input_buf ? input_buf : "");
    wnoutrefresh(win);
}

/* ── parse_markup_segment ────────────────────────────────────────────────── */

size_t parse_markup_segment(const char *text, size_t len,
                             attr_t *attr_out, char *clean_out, size_t clean_cap)
{
    size_t ci = 0;
    int    in_tag = 0;
    char   tag_buf[64]; int tl = 0;
    attr_t attr = A_NORMAL;

    for (size_t i = 0; i < len && ci < clean_cap-1; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c=='<' && !in_tag) { in_tag=1; tl=0; continue; }
        if (in_tag) {
            if (c=='>') {
                in_tag=0; tag_buf[tl]='\0';
                if (tag_buf[0]!='/') attr = tag_to_attr(tag_buf);
            } else if (tl<63) tag_buf[tl++]=(char)c;
            continue;
        }
        clean_out[ci++] = (char)c;
    }
    clean_out[ci] = '\0';
    *attr_out = attr;
    return ci;
}
