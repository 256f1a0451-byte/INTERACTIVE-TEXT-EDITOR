/* net_client.h — Client-side network state: connection management,
 *                thread-safe op-queue, and callback hooks.
 *                See CLAUDE.md Section 7 (client threads). */

#ifndef NET_CLIENT_H
#define NET_CLIENT_H

#include "../common/protocol.h"
#include <pthread.h>
#include <stdint.h>
#include <time.h>

/* ── Enums ───────────────────────────────────────────────────────────────── */
typedef enum {
    CONN_DISCONNECTED = 0,
    CONN_CONNECTING,
    CONN_ONLINE,
    CONN_OFFLINE,
    CONN_RECONNECTING
} ConnectionState;

/* ── Client-side session (mirrors server UserSession) ─────────────────────── */
typedef struct {
    char   token[65];
    char   username[64];
    int    role;
    int    color_id;
    size_t cursor_pos;
} ClientSession;

/* ── Thread-safe op queue (recv_thread → UI drain thread) ─────────────────── */
#define OP_QUEUE_CAP 256

typedef struct {
    EditOp          ops[OP_QUEUE_CAP];
    int             head;
    int             tail;
    int             count;
    pthread_mutex_t mutex;
    pthread_cond_t  cond;
} OpQueue;

/* ── Main client network state ──────────────────────────────────────────── */
typedef struct {
    int              fd;
    ConnectionState  state;
    ClientSession    session;
    OpQueue          incoming_ops;
    char             doc_id[64];
    uint64_t         last_server_lamport;
    int              ping_failures;
    pthread_t        recv_thread;
    pthread_t        ping_thread;
    pthread_mutex_t  state_mutex;

    /* Callbacks set by editor layer after init */
    void (*on_sync)(const uint8_t *snapshot, size_t len);
    void (*on_presence)(CursorState *cursors, int count);
    void (*on_lock_response)(int section_id, int granted, const char *owner);
    void (*on_ai_response)(const char *completion);
    void (*on_chat)(const char *username, const char *message, time_t ts);
} ClientNetState;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * net_client_init - Initialise OpQueue, mutexes, set state = DISCONNECTED.
 * @cn: Uninitialised ClientNetState. @doc_id: document name (≤63 chars).
 */
void net_client_init(ClientNetState *cn, const char *doc_id);

/**
 * net_client_connect - TCP connect, authenticate, receive snapshot, start threads.
 * @host: server hostname. @port: TCP port.
 * @username/@password_sha256: credentials (SHA-256 hex of password).
 * Calls on_sync callback with binary MSG_SYNC_STATE payload on success.
 * Returns 0 on success, -1 on any failure.
 */
int net_client_connect(ClientNetState *cn, const char *host, int port,
                       const char *username, const char *password_sha256);

/**
 * net_client_send_op - Serialise @op to JSON and send MSG_EDIT_OP.
 * If OFFLINE: logs to offline file instead (Phase 5).
 * Returns 0 on success, -1 on failure.
 */
int net_client_send_op(ClientNetState *cn, EditOp *op);

/**
 * net_client_reconnect - Reconnect loop with 2-second backoff.
 * Sends MSG_RECONNECT_REQ with last_server_lamport, processes missed ops.
 * Sets state = CONN_ONLINE on success.
 */
void net_client_reconnect(ClientNetState *cn);

/**
 * opqueue_push - Push one op onto the queue (producer, non-blocking).
 * Drops op if queue is full and logs a warning.
 */
void opqueue_push(OpQueue *q, const EditOp *op);

/**
 * opqueue_pop - Pop one op (consumer); blocks until an op is available.
 */
void opqueue_pop(OpQueue *q, EditOp *op);

/**
 * net_client_destroy - Close socket, cancel threads, destroy mutexes.
 */
void net_client_destroy(ClientNetState *cn);

/**
 * net_client_send_chat - Send a user chat message to the server.
 *
 * Constructs MSG_CHAT with the message text and session token, sends to
 * server for broadcast to all connected clients.
 *
 * @cn:      Client network state.
 * @message: Chat message text (max 256 chars).
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_chat(ClientNetState *cn, const char *message);

/**
 * net_client_send_ai_req - Send an AI chat request to the server.
 *
 * Constructs MSG_AI_COMPLETE_REQ with the document context and user prompt.
 * Server will forward to Claude API. Response arrives via on_ai_response.
 *
 * @cn:          Client network state.
 * @doc_context: Document text for AI context (can be truncated by server).
 * @user_prompt: User's question or prompt.
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_ai_req(ClientNetState *cn, const char *doc_context,
                           const char *user_prompt);

/**
 * net_client_send_cursor - Send cursor position update to server.
 *
 * Sends MSG_CURSOR_UPDATE with current cursor position for presence tracking.
 * Should be debounced by caller (max one update per 50ms per CLAUDE.md M4).
 *
 * @cn:         Client network state.
 * @cursor_pos: Logical byte offset in document.
 * @line:       Display line number (0-based).
 * @col:        Display column number (0-based).
 *
 * Returns 0 on success, -1 if offline or send failure.
 */
int net_client_send_cursor(ClientNetState *cn, size_t cursor_pos,
                           int line, int col);

#endif /* NET_CLIENT_H */
