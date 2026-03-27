/* chat.h — Chat panel declarations: user chat broadcast and AI chat mode,
 *          100-message scrollable history, Ctrl+T toggle, Ctrl+A mode switch.
 *          See CLAUDE.md Section 2 R3. */

#ifndef CHAT_H
#define CHAT_H

#include "../common/protocol.h"
#include "../common/piece_table.h"
#include "net_client.h"

#include <pthread.h>
#include <time.h>

/* ── Constants ─────────────────────────────────────────────────────────────── */
#define CHAT_MAX_HISTORY    100   /* max messages in scrollable history */
#define CHAT_MAX_MSG_LEN    256   /* max message text length             */
#define CHAT_MAX_USER_LEN   64    /* max username length                 */
#define CHAT_INPUT_BUF_LEN  256   /* max input buffer length             */
#define CHAT_PANEL_WIDTH    30    /* fixed chat panel width in chars     */

/* ── ChatMessage — one message in the chat history ─────────────────────────── */

/**
 * ChatMessage - A single chat message entry.
 *
 * @username: Sender username (or "AI" for AI responses).
 * @text:     Message text content.
 * @ts:       Timestamp when message was received/sent.
 * @is_ai:    1 if this is an AI response, 0 for user messages.
 */
typedef struct {
    char   username[CHAT_MAX_USER_LEN];
    char   text[CHAT_MAX_MSG_LEN];
    time_t ts;
    int    is_ai;
} ChatMessage;

/* ── ChatState — the complete chat panel state ─────────────────────────────── */

/**
 * ChatState - Full state for the chat panel.
 *
 * @history:    Circular buffer of chat messages (up to CHAT_MAX_HISTORY).
 * @count:      Total messages stored (0..CHAT_MAX_HISTORY).
 * @head:       Index of oldest message in circular buffer.
 * @scroll:     Scroll offset for display (0 = most recent at bottom).
 * @input_buf:  Current text being typed in the input line.
 * @input_len:  Current length of input_buf.
 * @input_pos:  Cursor position within input_buf.
 * @mode_ai:    0 = user chat mode, 1 = AI chat mode.
 * @visible:    1 = chat panel is visible, 0 = hidden.
 * @net:        Pointer to network state for sending messages.
 * @doc:        Pointer to document for AI context extraction.
 * @mutex:      Protects concurrent access from recv_thread and UI.
 */
typedef struct {
    ChatMessage      history[CHAT_MAX_HISTORY];
    int              count;
    int              head;
    int              scroll;
    char             input_buf[CHAT_INPUT_BUF_LEN];
    int              input_len;
    int              input_pos;
    int              mode_ai;
    int              visible;
    ClientNetState  *net;
    PieceTable      *doc;
    pthread_mutex_t  mutex;
} ChatState;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * chat_init - Initialise a ChatState structure.
 *
 * Sets up the circular buffer, input buffer, mode flags, and mutex.
 * Links the network and document state pointers for message sending.
 *
 * @cs:  Pointer to uninitialised ChatState. Must not be NULL.
 * @net: Pointer to ClientNetState for network operations.
 * @doc: Pointer to PieceTable for AI context extraction.
 *
 * Returns 0 on success, -1 if mutex initialisation fails.
 */
int chat_init(ChatState *cs, ClientNetState *net, PieceTable *doc);

/**
 * chat_destroy - Clean up ChatState and destroy mutex.
 *
 * @cs: Previously initialised ChatState.
 */
void chat_destroy(ChatState *cs);

/**
 * chat_append - Add a new message to the history buffer.
 *
 * Appends to the circular buffer, overwriting oldest if full.
 * Thread-safe: called from recv_thread when MSG_CHAT_BCAST arrives.
 *
 * @cs:       Target ChatState.
 * @username: Message sender username.
 * @text:     Message text content.
 * @is_ai:    1 if AI response, 0 if user message.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_append(ChatState *cs, const char *username, const char *text,
                 int is_ai);

/**
 * chat_handle_input - Handle a keyboard input in the chat panel.
 *
 * Processes typing, backspace, delete, arrow keys for cursor movement,
 * and Enter for sending. On Enter:
 *   - If mode_ai == 0: sends user chat via net_client_send_chat()
 *   - If mode_ai == 1: sends AI chat via chat_send_ai()
 * Clears input buffer after successful send.
 *
 * @cs:  Target ChatState.
 * @key: ncurses key code or ASCII character.
 *
 * Returns 1 if input was handled, 0 if key should be ignored.
 *
 * Thread safety: Acquires cs->mutex.
 */
int chat_handle_input(ChatState *cs, int key);

/**
 * chat_send_ai - Send the current input as an AI chat request.
 *
 * Renders the full document via pt_render, constructs a system prompt
 * with the document content, and sends MSG_AI_COMPLETE_REQ to the server.
 * The response arrives asynchronously via on_ai_response callback and
 * is appended to history with is_ai=1.
 *
 * @cs: ChatState with current input buffer.
 *
 * Returns 0 on success, -1 on failure.
 *
 * Thread safety: Acquires cs->mutex internally.
 */
int chat_send_ai(ChatState *cs);

/**
 * chat_toggle - Toggle the chat panel visibility.
 *
 * @cs: Target ChatState.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_toggle(ChatState *cs);

/**
 * chat_toggle_ai_mode - Toggle between user chat and AI chat mode.
 *
 * @cs: Target ChatState.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_toggle_ai_mode(ChatState *cs);

/**
 * chat_scroll_up - Scroll the chat history up by one page.
 *
 * @cs:         Target ChatState.
 * @page_lines: Number of visible lines in the chat display area.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_scroll_up(ChatState *cs, int page_lines);

/**
 * chat_scroll_down - Scroll the chat history down by one page.
 *
 * @cs:         Target ChatState.
 * @page_lines: Number of visible lines in the chat display area.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_scroll_down(ChatState *cs, int page_lines);

/**
 * chat_get_visible - Check if chat panel is currently visible.
 *
 * @cs: ChatState to check.
 *
 * Returns 1 if visible, 0 if hidden.
 */
int chat_get_visible(ChatState *cs);

/**
 * chat_get_mode - Get the current chat mode.
 *
 * @cs: ChatState to check.
 *
 * Returns 1 if AI mode, 0 if user chat mode.
 */
int chat_get_mode(ChatState *cs);

/**
 * chat_get_input - Get a copy of the current input buffer.
 *
 * @cs:  Source ChatState.
 * @out: Destination buffer (must be at least CHAT_INPUT_BUF_LEN).
 * @len: Set to current input length.
 * @pos: Set to current cursor position.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_get_input(ChatState *cs, char *out, int *len, int *pos);

/**
 * chat_get_messages - Get a copy of visible chat messages for rendering.
 *
 * @cs:        Source ChatState.
 * @out:       Destination array (caller provides CHAT_MAX_HISTORY entries).
 * @count_out: Set to number of messages copied.
 * @scroll:    Set to current scroll offset.
 *
 * Thread safety: Acquires cs->mutex.
 */
void chat_get_messages(ChatState *cs, ChatMessage *out, int *count_out,
                       int *scroll);

#endif /* CHAT_H */
