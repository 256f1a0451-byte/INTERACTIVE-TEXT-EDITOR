/* chat.c — Chat panel core implementation: init/destroy, message append,
 *          toggle visibility, AI mode. See CLAUDE.md R3.
 *          Input handling and getters are in chat_input.c. */

#include "chat.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ── Forward declarations for network send functions ─────────────────────── */
extern int net_client_send_chat(ClientNetState *cn, const char *message);
extern int net_client_send_ai_req(ClientNetState *cn, const char *context,
                                  const char *user_prompt);

/* ── Internal helpers ────────────────────────────────────────────────────── */

/**
 * get_next_index - Get the next index in the circular buffer.
 */
int chat_get_next_index(int current)
{
    return (current + 1) % CHAT_MAX_HISTORY;
}

/**
 * get_message_index - Convert a linear index (0=oldest) to ring buffer index.
 */
int chat_get_message_index(ChatState *cs, int linear_idx)
{
    return (cs->head + linear_idx) % CHAT_MAX_HISTORY;
}

/* ── API Implementation ───────────────────────────────────────────────────── */

/**
 * chat_init - Initialise a ChatState structure.
 *
 * @cs:  Pointer to uninitialised ChatState. Must not be NULL.
 * @net: Pointer to ClientNetState for network operations.
 * @doc: Pointer to PieceTable for AI context extraction.
 *
 * Returns 0 on success, -1 if mutex initialisation fails.
 */
int chat_init(ChatState *cs, ClientNetState *net, PieceTable *doc)
{
    int rc;

    if (!cs) {
        fprintf(stderr, "[ERROR] chat_init: cs is NULL\n");
        return -1;
    }

    memset(cs->history, 0, sizeof(cs->history));
    cs->count      = 0;
    cs->head       = 0;
    cs->scroll     = 0;
    cs->input_len  = 0;
    cs->input_pos  = 0;
    cs->mode_ai    = 0;
    cs->visible    = 0;
    cs->net        = net;
    cs->doc        = doc;

    memset(cs->input_buf, 0, sizeof(cs->input_buf));

    rc = pthread_mutex_init(&cs->mutex, NULL);
    if (rc != 0) {
        fprintf(stderr, "[ERROR] chat_init: pthread_mutex_init failed: %d\n",
                rc);
        return -1;
    }

    return 0;
}

/**
 * chat_destroy - Clean up ChatState and destroy mutex.
 *
 * @cs: Previously initialised ChatState.
 */
void chat_destroy(ChatState *cs)
{
    if (!cs) {
        return;
    }

    pthread_mutex_destroy(&cs->mutex);
    memset(cs->history, 0, sizeof(cs->history));
    cs->count     = 0;
    cs->input_len = 0;
    cs->net       = NULL;
    cs->doc       = NULL;
}

/**
 * chat_append - Add a new message to the history buffer.
 *
 * @cs:       Target ChatState.
 * @username: Message sender username.
 * @text:     Message text content.
 * @is_ai:    1 if AI response, 0 if user message.
 */
void chat_append(ChatState *cs, const char *username, const char *text,
                 int is_ai)
{
    int insert_idx;

    if (!cs || !username || !text) {
        return;
    }

    pthread_mutex_lock(&cs->mutex);

    if (cs->count < CHAT_MAX_HISTORY) {
        /* Buffer not full yet - append at count position */
        insert_idx = (cs->head + cs->count) % CHAT_MAX_HISTORY;
        cs->count++;
    } else {
        /* Buffer full - overwrite oldest message */
        insert_idx = cs->head;
        cs->head = chat_get_next_index(cs->head);
    }

    /* Fill in the message */
    safe_strncpy(cs->history[insert_idx].username, username,
                 sizeof(cs->history[insert_idx].username));
    safe_strncpy(cs->history[insert_idx].text, text,
                 sizeof(cs->history[insert_idx].text));
    cs->history[insert_idx].ts = time(NULL);
    cs->history[insert_idx].is_ai = is_ai;

    /* Reset scroll to bottom when new message arrives */
    cs->scroll = 0;

    pthread_mutex_unlock(&cs->mutex);
}

/**
 * chat_send_ai - Send the current input as an AI chat request.
 *
 * @cs: ChatState with current input buffer.
 *
 * Returns 0 on success, -1 on failure.
 */
int chat_send_ai(ChatState *cs)
{
    char doc_text[16384];
    char user_prompt[CHAT_INPUT_BUF_LEN];
    ssize_t doc_len;

    if (!cs || !cs->net || !cs->doc) {
        return -1;
    }

    pthread_mutex_lock(&cs->mutex);
    safe_strncpy(user_prompt, cs->input_buf, sizeof(user_prompt));
    pthread_mutex_unlock(&cs->mutex);

    if (user_prompt[0] == '\0') {
        return -1;
    }

    /* Render full document for context */
    doc_len = pt_render(cs->doc, doc_text, sizeof(doc_text));
    if (doc_len < 0) {
        doc_text[0] = '\0';
    }

    /* Append user's message to local history (shows what user asked) */
    chat_append(cs, cs->net->session.username, user_prompt, 0);

    /* Send AI request to server */
    return net_client_send_ai_req(cs->net, doc_text, user_prompt);
}

/**
 * chat_toggle - Toggle the chat panel visibility.
 *
 * @cs: Target ChatState.
 */
void chat_toggle(ChatState *cs)
{
    if (!cs) {
        return;
    }

    pthread_mutex_lock(&cs->mutex);
    cs->visible = !cs->visible;
    pthread_mutex_unlock(&cs->mutex);
}

/**
 * chat_toggle_ai_mode - Toggle between user chat and AI chat mode.
 *
 * @cs: Target ChatState.
 */
void chat_toggle_ai_mode(ChatState *cs)
{
    if (!cs) {
        return;
    }

    pthread_mutex_lock(&cs->mutex);
    cs->mode_ai = !cs->mode_ai;
    pthread_mutex_unlock(&cs->mutex);
}

/**
 * chat_scroll_up - Scroll the chat history up by one page.
 *
 * @cs:         Target ChatState.
 * @page_lines: Number of visible lines in the chat display area.
 */
void chat_scroll_up(ChatState *cs, int page_lines)
{
    int max_scroll;

    if (!cs || page_lines <= 0) {
        return;
    }

    pthread_mutex_lock(&cs->mutex);

    max_scroll = cs->count - page_lines;
    if (max_scroll < 0) {
        max_scroll = 0;
    }

    cs->scroll += page_lines;
    if (cs->scroll > max_scroll) {
        cs->scroll = max_scroll;
    }

    pthread_mutex_unlock(&cs->mutex);
}

/**
 * chat_scroll_down - Scroll the chat history down by one page.
 *
 * @cs:         Target ChatState.
 * @page_lines: Number of visible lines in the chat display area.
 */
void chat_scroll_down(ChatState *cs, int page_lines)
{
    if (!cs || page_lines <= 0) {
        return;
    }

    pthread_mutex_lock(&cs->mutex);

    cs->scroll -= page_lines;
    if (cs->scroll < 0) {
        cs->scroll = 0;
    }

    pthread_mutex_unlock(&cs->mutex);
}
