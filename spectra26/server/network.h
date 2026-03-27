/* network.h — TCP server hub: ClientState, ServerState, and function
 *             declarations. See CLAUDE.md Section 7 (threading model)
 *             and Section 5 (protocol). */

#ifndef NETWORK_H
#define NETWORK_H

#include "document.h"
#include "../common/protocol.h"
#include <pthread.h>

#define MAX_CLIENTS  16

/* UserSession — per-connection authentication and cursor state. */
typedef struct {
    char   token[65];
    char   username[64];
    int    role;
    int    color_id;    /* 1-8, assigned at login          */
    size_t cursor_pos;  /* last known cursor byte offset   */
} UserSession;

/* Forward declaration so ClientState can reference ServerState. */
struct ServerState;

/* ClientState — per-connection state; one per accepted TCP client. */
typedef struct {
    int               fd;
    UserSession       session;
    pthread_t         thread;
    int               connected;
    Document         *doc;
    struct ServerState *srv;   /* back-pointer, set before thread spawn */
} ClientState;

/* ServerState — shared server state. */
typedef struct ServerState {
    int              listen_fd;
    ClientState      clients[MAX_CLIENTS];
    int              client_count;
    pthread_mutex_t  clients_mutex;
    Document        *doc;
    volatile int     shutdown_flag;
} ServerState;

/**
 * net_server_init - Create TCP socket, setsockopt SO_REUSEADDR, bind, listen.
 * @srv: uninitialised ServerState. @port: TCP port. @doc: shared document.
 * Returns 0 on success, -1 on failure.
 */
int net_server_init(ServerState *srv, int port, Document *doc);

/**
 * net_server_run - Main accept() loop. Blocks until srv->shutdown_flag == 1.
 * Spawns client_thread per connection.
 */
void net_server_run(ServerState *srv);

/**
 * net_handle_auth - Parse MSG_AUTH_REQ JSON payload, call auth_login, fill session.
 * @payload: NUL-terminated JSON string. Returns 0 on success, -1 on failure.
 */
int net_handle_auth(ServerState *srv, ClientState *client, const char *payload);

/**
 * net_handle_edit_op - Parse EditOp JSON, call doc_apply_op, broadcast result.
 */
void net_handle_edit_op(ServerState *srv, ClientState *client, const char *payload);

/**
 * net_handle_cursor - Update cursor_pos from JSON, broadcast MSG_PRESENCE_BCAST.
 */
void net_handle_cursor(ServerState *srv, ClientState *client, const char *payload);

/**
 * net_handle_lock_req - Parse section_id, call locks_request, reply ACK or DENY.
 */
void net_handle_lock_req(ServerState *srv, ClientState *client, const char *payload);

/**
 * net_handle_reconnect - Parse last_lamport_ts, call doc_get_ops_since, reply ACK.
 */
void net_handle_reconnect(ServerState *srv, ClientState *client, const char *payload);

/**
 * net_broadcast - Send (msg_type, payload) to every connected client except exclude_fd.
 * Thread safety: acquires clients_mutex.
 */
void net_broadcast(ServerState *srv, uint8_t msg_type,
                   const char *payload, int exclude_fd);

/**
 * net_server_shutdown - Set shutdown_flag, close listen_fd, join all threads.
 */
void net_server_shutdown(ServerState *srv);

#endif /* NETWORK_H */
