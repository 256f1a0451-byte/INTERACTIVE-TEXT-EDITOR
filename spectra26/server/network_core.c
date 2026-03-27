/* network_core.c — TCP server: socket setup, accept loop, broadcast,
 * per-client thread lifecycle.
 * See CLAUDE.md Section 7 (threading) and Section 5 (protocol). */

#include "network.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

/* send_raw_msg - Send a binary (non-JSON) framed message: 4B len + 1B type + data. */
static int send_raw_msg(int fd, uint8_t type, const uint8_t *data, size_t len)
{
    uint8_t hdr[5];
    hdr[0]=(uint8_t)(len>>24); hdr[1]=(uint8_t)(len>>16);
    hdr[2]=(uint8_t)(len>> 8); hdr[3]=(uint8_t)len;
    hdr[4]=type;
    /* FIXED: Cast to const uint8_t* instead of const char* */
    if (send_all(fd, (const uint8_t *)hdr, 5) != 0) return -1;
    if (len > 0 && send_all(fd, (const uint8_t *)data, len) != 0) return -1;
    return 0;
}

/* build_presence_json - Build a JSON presence payload from all connected clients.
 * Output written to @buf of @cap bytes. */
static void build_presence_json(ServerState *srv, char *buf, size_t cap)
{
    int    i, first = 1;
    size_t off = 0;

    off += (size_t)snprintf(buf + off, cap - off, "{\"users\":[");
    for (i = 0; i < MAX_CLIENTS; i++) {
        ClientState *c = &srv->clients[i];
        if (!c->connected) continue;
        off += (size_t)snprintf(buf + off, cap - off,
            "%s{\"username\":\"%s\",\"color\":%d,\"cursor\":%zu}",
            first ? "" : ",",
            c->session.username, c->session.color_id, c->session.cursor_pos);
        first = 0;
    }
    snprintf(buf + off, cap - off, "]}");
}

/* client_thread - Per-client thread: auth, sync, message loop, cleanup. */
static void *client_thread(void *arg)
{
    ClientState *client  = (ClientState *)arg;
    ServerState *srv     = client->srv;
    uint8_t      msg_type;
    char         payload[65536];
    uint8_t     *snap    = NULL;
    size_t       snap_len;
    char         presence[4096];

    /* First message MUST be MSG_AUTH_REQ */
    if (recv_message(client->fd, &msg_type, payload, sizeof(payload)) < 0
        || msg_type != MSG_AUTH_REQ) {
        fprintf(stderr, "[WARN ] client_thread: expected AUTH_REQ, got 0x%02x\n",
                msg_type);
        close(client->fd);
        client->connected = 0;
        return NULL;
    }

    if (net_handle_auth(srv, client, payload) != 0) {
        send_message(client->fd, MSG_AUTH_DENY,
                     "{\"error\":\"authentication failed\"}");
        close(client->fd);
        client->connected = 0;
        return NULL;
    }

    /* Send AUTH_ACK */
    {
        char ack[256];
        snprintf(ack, sizeof(ack),
            "{\"token\":\"%s\",\"username\":\"%s\","
            "\"role\":%d,\"color_id\":%d}",
            client->session.token, client->session.username,
            client->session.role,  client->session.color_id);
        send_message(client->fd, MSG_AUTH_ACK, ack);
    }

    /* Send full document snapshot (binary payload) */
    if (doc_get_snapshot(client->doc, &snap, &snap_len) == 0) {
        send_raw_msg(client->fd, MSG_SYNC_STATE, snap, snap_len);
        free(snap);
    }

    /* Broadcast updated presence list to all clients */
    pthread_mutex_lock(&srv->clients_mutex);
    build_presence_json(srv, presence, sizeof(presence));
    pthread_mutex_unlock(&srv->clients_mutex);
    net_broadcast(srv, MSG_PRESENCE_BCAST, presence, -1);

    /* ── Message dispatch loop ── */
    while (!srv->shutdown_flag) {
        if (recv_message(client->fd, &msg_type, payload, sizeof(payload)) < 0)
            break;
        switch (msg_type) {
        case MSG_EDIT_OP:       net_handle_edit_op(srv, client, payload);   break;
        case MSG_PRESENCE_BCAST: net_handle_cursor(srv, client, payload);    break;
        case MSG_LOCK_REQ:      net_handle_lock_req(srv, client, payload);  break;
        case MSG_RECONNECT_REQ: net_handle_reconnect(srv, client, payload); break;
        case MSG_CHAT:
            net_broadcast(srv, MSG_CHAT, payload, client->fd);
            break;
        default:
            fprintf(stderr, "[WARN ] unknown msg type 0x%02x from %s\n",
                    msg_type, client->session.username);
            break;
        }
    }

    /* ── Cleanup ── */
    locks_release_all(&client->doc->locks, client->session.token);
    close(client->fd);

    pthread_mutex_lock(&srv->clients_mutex);
    memset(&client->session, 0, sizeof(client->session));
    client->connected = 0;
    build_presence_json(srv, presence, sizeof(presence));
    pthread_mutex_unlock(&srv->clients_mutex);

    net_broadcast(srv, MSG_PRESENCE_BCAST, presence, -1);
    return NULL;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

/**
 * net_server_init - Create and bind the TCP listening socket.
 */
int net_server_init(ServerState *srv, int port, Document *doc)
{
    struct sockaddr_in addr;
    int opt = 1, rc;

    memset(srv, 0, sizeof(*srv));
    srv->doc = doc;
    srv->listen_fd = -1;

    rc = pthread_mutex_init(&srv->clients_mutex, NULL);
    if (rc != 0) {
        fprintf(stderr, "[ERROR] net_server_init: mutex: %s\n", strerror(rc));
        return -1;
    }

    srv->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (srv->listen_fd < 0) {
        perror("[ERROR] net_server_init: socket");
        pthread_mutex_destroy(&srv->clients_mutex);
        return -1;
    }
    setsockopt(srv->listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons((uint16_t)port);

    if (bind(srv->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("[ERROR] net_server_init: bind");
        close(srv->listen_fd); pthread_mutex_destroy(&srv->clients_mutex);
        return -1;
    }
    if (listen(srv->listen_fd, MAX_CLIENTS) < 0) {
        perror("[ERROR] net_server_init: listen");
        close(srv->listen_fd); pthread_mutex_destroy(&srv->clients_mutex);
        return -1;
    }
    return 0;
}

/**
 * net_server_run - Main accept() loop. Runs until shutdown_flag is set.
 */
void net_server_run(ServerState *srv)
{
    struct sockaddr_in peer;
    socklen_t          peer_len = sizeof(peer);
    int                fd, i;

    while (!srv->shutdown_flag) {
        fd = accept(srv->listen_fd, (struct sockaddr *)&peer, &peer_len);
        if (fd < 0) {
            if (srv->shutdown_flag) break;
            perror("[WARN ] net_server_run: accept");
            continue;
        }
        /* Find a free slot */
        pthread_mutex_lock(&srv->clients_mutex);
        for (i = 0; i < MAX_CLIENTS; i++)
            if (!srv->clients[i].connected) break;

        if (i == MAX_CLIENTS) {
            pthread_mutex_unlock(&srv->clients_mutex);
            fprintf(stderr, "[WARN ] net_server_run: max clients reached\n");
            send_message(fd, MSG_ERROR, "{\"error\":\"server full\"}");
            close(fd);
            continue;
        }
        srv->clients[i].fd        = fd;
        srv->clients[i].connected = 1;
        srv->clients[i].doc       = srv->doc;
        srv->clients[i].srv       = srv;
        memset(&srv->clients[i].session, 0, sizeof(srv->clients[i].session));
        pthread_mutex_unlock(&srv->clients_mutex);

        if (pthread_create(&srv->clients[i].thread, NULL,
                           client_thread, &srv->clients[i]) != 0) {
            perror("[ERROR] net_server_run: pthread_create");
            srv->clients[i].connected = 0;
            close(fd);
        }
    }
}

/**
 * net_broadcast - Send (msg_type, payload) to all connected clients except exclude_fd.
 */
void net_broadcast(ServerState *srv, uint8_t msg_type,
                   const char *payload, int exclude_fd)
{
    int i;
    pthread_mutex_lock(&srv->clients_mutex);
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (srv->clients[i].connected && srv->clients[i].fd != exclude_fd)
            send_message(srv->clients[i].fd, msg_type, payload);
    }
    pthread_mutex_unlock(&srv->clients_mutex);
}

/**
 * net_server_shutdown - Set flag, close listen socket, join all client threads.
 */
void net_server_shutdown(ServerState *srv)
{
    int i;
    srv->shutdown_flag = 1;
    if (srv->listen_fd >= 0) { close(srv->listen_fd); srv->listen_fd = -1; }
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (srv->clients[i].connected) {
            close(srv->clients[i].fd);
            pthread_join(srv->clients[i].thread, NULL);
        }
    }
    pthread_mutex_destroy(&srv->clients_mutex);
}