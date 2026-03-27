/* chat_input.c — Chat panel input handling and getter functions.
 *                Keyboard input processing, state accessors for rendering.
 *                Core functions are in chat.c. See CLAUDE.md R3. */

#include "chat.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <ncurses.h>

/* ── External helper from chat.c ─────────────────────────────────────────── */
extern int chat_get_next_index(int current);
extern int chat_get_message_index(ChatState *cs, int linear_idx);

/* ── Forward declaration ─────────────────────────────────────────────────── */
extern int net_client_send_chat(ClientNetState *cn, const char *message);

/**
 * chat_handle_input - Handle a keyboard input in the chat panel.
 *
 * @cs:  Target ChatState.
 * @key: ncurses key code or ASCII character.
 *
 * Returns 1 if input was handled, 0 if key should be ignored.
 */
int chat_handle_input(ChatState *cs, int key)
{
    int handled = 1;

    if (!cs) {
        return 0;
    }

    pthread_mutex_lock(&cs->mutex);

    switch (key) {
    case '\n':
    case '\r':
    case KEY_ENTER:
        /* Send message on Enter */
        if (cs->input_len > 0) {
            cs->input_buf[cs->input_len] = '\0';
            pthread_mutex_unlock(&cs->mutex);

            if (cs->mode_ai) {
                chat_send_ai(cs);
            } else {
                /* Send user chat message */
                if (cs->net) {
                    net_client_send_chat(cs->net, cs->input_buf);
                }
            }

            pthread_mutex_lock(&cs->mutex);
            /* Clear input buffer after send */
            memset(cs->input_buf, 0, sizeof(cs->input_buf));
            cs->input_len = 0;
            cs->input_pos = 0;
        }
        break;

    case KEY_BACKSPACE:
    case 127:
    case '\b':
        /* Delete character before cursor */
        if (cs->input_pos > 0) {
            int i;
            for (i = cs->input_pos - 1; i < cs->input_len - 1; i++) {
                cs->input_buf[i] = cs->input_buf[i + 1];
            }
            cs->input_len--;
            cs->input_pos--;
            cs->input_buf[cs->input_len] = '\0';
        }
        break;

    case KEY_DC:
        /* Delete character at cursor */
        if (cs->input_pos < cs->input_len) {
            int i;
            for (i = cs->input_pos; i < cs->input_len - 1; i++) {
                cs->input_buf[i] = cs->input_buf[i + 1];
            }
            cs->input_len--;
            cs->input_buf[cs->input_len] = '\0';
        }
        break;

    case KEY_LEFT:
        /* Move cursor left */
        if (cs->input_pos > 0) {
            cs->input_pos--;
        }
        break;

    case KEY_RIGHT:
        /* Move cursor right */
        if (cs->input_pos < cs->input_len) {
            cs->input_pos++;
        }
        break;

    case KEY_HOME:
        /* Move cursor to start */
        cs->input_pos = 0;
        break;

    case KEY_END:
        /* Move cursor to end */
        cs->input_pos = cs->input_len;
        break;

    case KEY_PPAGE:
        /* Page up - handled by chat_scroll_up */
        pthread_mutex_unlock(&cs->mutex);
        chat_scroll_up(cs, 10);
        return 1;

    case KEY_NPAGE:
        /* Page down - handled by chat_scroll_down */
        pthread_mutex_unlock(&cs->mutex);
        chat_scroll_down(cs, 10);
        return 1;

    default:
        /* Regular character input */
        if (key >= 32 && key < 127 &&
            cs->input_len < CHAT_INPUT_BUF_LEN - 1) {
            /* Shift characters right from cursor position */
            int i;
            for (i = cs->input_len; i > cs->input_pos; i--) {
                cs->input_buf[i] = cs->input_buf[i - 1];
            }
            cs->input_buf[cs->input_pos] = (char)key;
            cs->input_len++;
            cs->input_pos++;
            cs->input_buf[cs->input_len] = '\0';
        } else {
            handled = 0;
        }
        break;
    }

    pthread_mutex_unlock(&cs->mutex);
    return handled;
}

/**
 * chat_get_visible - Check if chat panel is currently visible.
 *
 * @cs: ChatState to check.
 *
 * Returns 1 if visible, 0 if hidden.
 */
int chat_get_visible(ChatState *cs)
{
    int visible;

    if (!cs) {
        return 0;
    }

    pthread_mutex_lock(&cs->mutex);
    visible = cs->visible;
    pthread_mutex_unlock(&cs->mutex);

    return visible;
}

/**
 * chat_get_mode - Get the current chat mode.
 *
 * @cs: ChatState to check.
 *
 * Returns 1 if AI mode, 0 if user chat mode.
 */
int chat_get_mode(ChatState *cs)
{
    int mode;

    if (!cs) {
        return 0;
    }

    pthread_mutex_lock(&cs->mutex);
    mode = cs->mode_ai;
    pthread_mutex_unlock(&cs->mutex);

    return mode;
}

/**
 * chat_get_input - Get a copy of the current input buffer.
 *
 * @cs:  Source ChatState.
 * @out: Destination buffer (must be at least CHAT_INPUT_BUF_LEN).
 * @len: Set to current input length.
 * @pos: Set to current cursor position.
 */
void chat_get_input(ChatState *cs, char *out, int *len, int *pos)
{
    if (!cs || !out || !len || !pos) {
        if (len) *len = 0;
        if (pos) *pos = 0;
        return;
    }

    pthread_mutex_lock(&cs->mutex);
    memcpy(out, cs->input_buf, CHAT_INPUT_BUF_LEN);
    *len = cs->input_len;
    *pos = cs->input_pos;
    pthread_mutex_unlock(&cs->mutex);
}

/**
 * chat_get_messages - Get a copy of visible chat messages for rendering.
 *
 * @cs:        Source ChatState.
 * @out:       Destination array (caller provides CHAT_MAX_HISTORY entries).
 * @count_out: Set to number of messages copied.
 * @scroll:    Set to current scroll offset.
 */
void chat_get_messages(ChatState *cs, ChatMessage *out, int *count_out,
                       int *scroll)
{
    int i;

    if (!cs || !out || !count_out || !scroll) {
        if (count_out) *count_out = 0;
        if (scroll) *scroll = 0;
        return;
    }

    pthread_mutex_lock(&cs->mutex);

    /* Copy messages in order from oldest to newest */
    for (i = 0; i < cs->count; i++) {
        int ring_idx = chat_get_message_index(cs, i);
        out[i] = cs->history[ring_idx];
    }
    *count_out = cs->count;
    *scroll = cs->scroll;

    pthread_mutex_unlock(&cs->mutex);
}
