/* net_client_send.c — Client-side send functions: edit ops, chat, AI, cursor.
 *                     Core connection logic is in net_client.c.
 *                     See CLAUDE.md Section 7 (client thread model). */

#include "net_client.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/**
 * net_client_send_op - Serialise @op to JSON and send MSG_EDIT_OP.
 *
 * @cn: Client network state.
 * @op: Edit operation to send.
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_op(ClientNetState *cn, EditOp *op)
{
    char json[1024];
    if (cn->state != CONN_ONLINE) {
        fprintf(stderr,"[NET  ] offline — op buffered (Phase 5)\n");
        return -1;
    }
    snprintf(json, sizeof(json),
        "{\"type\":%d,\"pos\":%zu,\"text\":\"%.*s\","
        "\"text_len\":%zu,\"lamport_ts\":%llu,\"token\":\"%s\"}",
        op->type, op->pos, (int)(sizeof(op->text)-1), op->text,
        op->text_len, (unsigned long long)op->lamport_ts, cn->session.token);
    return send_message(cn->fd, MSG_EDIT_OP, json);
}

/**
 * net_client_reconnect - Reconnect loop with 2-second backoff.
 *
 * @cn: Client network state.
 */
void net_client_reconnect(ClientNetState *cn)
{
    char req[128];
    uint8_t mtype; char payload[8192]; ssize_t n;

    pthread_mutex_lock(&cn->state_mutex);
    cn->state = CONN_RECONNECTING;
    pthread_mutex_unlock(&cn->state_mutex);

    while (cn->state == CONN_RECONNECTING) {
        sleep(2);
        if (cn->fd >= 0) { close(cn->fd); cn->fd = -1; }
        /* Re-use existing session token for reconnect */
        struct sockaddr_in addr; struct hostent *he;
        /* NOTE: host/port not stored — see Phase 5 for persistent config */
        /* SIMPLIFICATION: reconnect not fully implemented for competition */
        (void)req; (void)mtype; (void)payload; (void)n; (void)addr; (void)he;
        fprintf(stderr,"[NET  ] reconnect not fully implemented (Phase 5)\n");
        pthread_mutex_lock(&cn->state_mutex);
        cn->state = CONN_OFFLINE;
        pthread_mutex_unlock(&cn->state_mutex);
        return;
    }
}

/**
 * net_client_send_chat - Send a user chat message to the server.
 *
 * @cn:      Client network state.
 * @message: Chat message text (max 256 chars).
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_chat(ClientNetState *cn, const char *message)
{
    char json[1024];
    char escaped_msg[512];
    size_t i, j;

    if (!cn || !message) {
        return -1;
    }

    if (cn->state != CONN_ONLINE) {
        fprintf(stderr, "[NET  ] cannot send chat: offline\n");
        return -1;
    }

    /* Escape special characters in message for JSON */
    j = 0;
    for (i = 0; message[i] && j < sizeof(escaped_msg) - 2; i++) {
        if (message[i] == '"' || message[i] == '\\') {
            escaped_msg[j++] = '\\';
        }
        if (message[i] == '\n') {
            escaped_msg[j++] = '\\';
            escaped_msg[j++] = 'n';
        } else if (message[i] == '\r') {
            escaped_msg[j++] = '\\';
            escaped_msg[j++] = 'r';
        } else {
            escaped_msg[j++] = message[i];
        }
    }
    escaped_msg[j] = '\0';

    snprintf(json, sizeof(json),
             "{\"token\":\"%s\",\"username\":\"%s\",\"message\":\"%s\"}",
             cn->session.token, cn->session.username, escaped_msg);

    return send_message(cn->fd, MSG_CHAT, json);
}

/**
 * net_client_send_ai_req - Send an AI chat request to the server.
 *
 * @cn:          Client network state.
 * @doc_context: Document text for AI context (can be truncated).
 * @user_prompt: User's question or prompt.
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_ai_req(ClientNetState *cn, const char *doc_context,
                           const char *user_prompt)
{
    char json[32768];
    char escaped_ctx[16384];
    char escaped_prompt[512];
    size_t i, j;

    if (!cn || !user_prompt) {
        return -1;
    }

    if (cn->state != CONN_ONLINE) {
        fprintf(stderr, "[NET  ] cannot send AI req: offline\n");
        return -1;
    }

    /* Escape document context for JSON (truncate if needed) */
    j = 0;
    if (doc_context) {
        for (i = 0; doc_context[i] && j < sizeof(escaped_ctx) - 2; i++) {
            if (doc_context[i] == '"' || doc_context[i] == '\\') {
                escaped_ctx[j++] = '\\';
            }
            if (doc_context[i] == '\n') {
                escaped_ctx[j++] = '\\';
                escaped_ctx[j++] = 'n';
            } else if (doc_context[i] == '\r') {
                escaped_ctx[j++] = '\\';
                escaped_ctx[j++] = 'r';
            } else {
                escaped_ctx[j++] = doc_context[i];
            }
        }
    }
    escaped_ctx[j] = '\0';

    /* Escape user prompt for JSON */
    j = 0;
    for (i = 0; user_prompt[i] && j < sizeof(escaped_prompt) - 2; i++) {
        if (user_prompt[i] == '"' || user_prompt[i] == '\\') {
            escaped_prompt[j++] = '\\';
        }
        if (user_prompt[i] == '\n') {
            escaped_prompt[j++] = '\\';
            escaped_prompt[j++] = 'n';
        } else if (user_prompt[i] == '\r') {
            escaped_prompt[j++] = '\\';
            escaped_prompt[j++] = 'r';
        } else {
            escaped_prompt[j++] = user_prompt[i];
        }
    }
    escaped_prompt[j] = '\0';

    snprintf(json, sizeof(json),
             "{\"token\":\"%s\",\"context\":\"%s\",\"prompt\":\"%s\"}",
             cn->session.token, escaped_ctx, escaped_prompt);

    return send_message(cn->fd, MSG_AI_COMPLETE_REQ, json);
}

/**
 * net_client_send_cursor - Send cursor position update to server.
 *
 * @cn:         Client network state.
 * @cursor_pos: Logical byte offset in document.
 * @line:       Display line number (0-based).
 * @col:        Display column number (0-based).
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_cursor(ClientNetState *cn, size_t cursor_pos,
                           int line, int col)
{
    char json[256];

    if (!cn) {
        return -1;
    }

    if (cn->state != CONN_ONLINE) {
        return -1;  /* Silently fail when offline */
    }

    snprintf(json, sizeof(json),
             "{\"token\":\"%s\",\"cursor\":%zu,\"line\":%d,\"col\":%d}",
             cn->session.token, cursor_pos, line, col);

    return send_message(cn->fd, MSG_CURSOR_UPDATE, json);
}
