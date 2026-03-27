/* network_handlers.c — Per-message-type handlers: auth, edit, cursor,
 * lock, reconnect. See CLAUDE.md Section 5 (protocol). */

#include "network.h"
#include "auth.h"
#include "../common/json.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ── JSON build helpers ──────────────────────────────────────────────────── */

/* Helper to extract integers directly from raw JSON string, avoiding JsonObject overhead */
static int get_raw_int(const char *payload, const char *key, int64_t *out)
{
    char qkey[64];
    const char *p;
    snprintf(qkey, sizeof(qkey), "\"%s\"", key);
    p = strstr(payload, qkey);
    if (!p) return -1;
    p = strchr(p, ':');
    if (!p) return -1;
    *out = (int64_t)strtoll(p + 1, NULL, 10);
    return 0;
}

/* op_to_json - Serialise one confirmed EditOp to a JSON string in @buf. */
static void op_to_json(const EditOp *op, char *buf, size_t cap)
{
    snprintf(buf, cap,
        "{\"type\":%d,\"pos\":%zu,\"text\":\"%.*s\","
        "\"text_len\":%zu,\"lamport_ts\":%llu,\"username\":\"%s\"}",
        op->type, op->pos,
        (int)(sizeof(op->text) - 1), op->text,
        op->text_len,
        (unsigned long long)op->lamport_ts,
        op->username);
}

/* ── Handlers ─────────────────────────────────────────────────────────────── */

/**
 * net_handle_auth - Parse MSG_AUTH_REQ JSON, call auth_login, fill session.
 * Assigns color_id 1-8 based on client slot index.
 * Returns 0 on success, -1 on failure.
 */
int net_handle_auth(ServerState *srv, ClientState *client, const char *payload)
{
    char username[64], password_hash[65], token[65];
    int  role = 0, slot;

    if (json_get_string(payload, "username",      username,      64) < 0 ||
        json_get_string(payload, "password_hash", password_hash, 65) < 0) {
        fprintf(stderr, "[WARN ] net_handle_auth: missing fields\n");
        return -1;
    }

    if (auth_login(username, password_hash, token, &role) != AUTH_OK) {
        fprintf(stderr, "[WARN ] net_handle_auth: login failed for %s\n", username);
        return -1;
    }

    snprintf(client->session.token,    65, "%s", token);
    snprintf(client->session.username, 64, "%s", username);
    client->session.role     = role;
    client->session.cursor_pos = 0;

    /* color_id: slot index mod 8, base-1 */
    slot = (int)(client - srv->clients);
    client->session.color_id = (slot % 8) + 1;

    fprintf(stderr, "[INFO ] auth OK: %s color=%d\n",
            username, client->session.color_id);
    return 0;
}

/**
 * net_handle_edit_op - Parse EditOp from JSON, apply via doc_apply_op,
 * broadcast confirmed op with stamped Lamport clock to all other clients.
 * Sends MSG_ERROR to requesting client on failure.
 */
void net_handle_edit_op(ServerState *srv, ClientState *client,
                        const char *payload)
{
    EditOp  op;
    char    err[256], json[1024];
    int64_t ival64;

    memset(&op, 0, sizeof(op));

    /* Parse fields safely using 64-bit int helper */
    if (get_raw_int(payload, "type", &ival64) == 0) op.type = (int)ival64;
    if (get_raw_int(payload, "pos",  &ival64) == 0) op.pos  = (size_t)ival64;
    if (get_raw_int(payload, "text_len", &ival64) == 0) op.text_len = (size_t)ival64;
    
    json_get_string(payload, "text",  op.text,  sizeof(op.text));
    json_get_string(payload, "token", op.token, 65);

    /* Parse lamport_ts */
    if (get_raw_int(payload, "lamport_ts", &ival64) == 0) {
        op.lamport_ts = (uint64_t)ival64;
    }

    if (doc_apply_op(client->doc, &op, err) != 0) {
        char emsg[320];
        snprintf(emsg, sizeof(emsg), "{\"error\":\"%s\"}", err);
        send_message(client->fd, MSG_ERROR, emsg);
        return;
    }

    /* Broadcast confirmed op to all OTHER clients */
    op_to_json(&op, json, sizeof(json));
    net_broadcast(srv, MSG_EDIT_OP, json, client->fd);

    /* Echo confirmed op (with stamped lamport_ts) back to sender */
    send_message(client->fd, MSG_EDIT_OP, json);
}

/**
 * net_handle_cursor - Update this client's cursor position, broadcast presence.
 * Payload: {"cursor": <byte_offset>}
 */
void net_handle_cursor(ServerState *srv, ClientState *client,
                       const char *payload)
{
    int64_t ival64;
    char   presence[4096];
    int    i, first = 1;
    size_t off = 0;

    if (get_raw_int(payload, "cursor", &ival64) == 0)
        client->session.cursor_pos = (size_t)ival64;

    /* Build presence JSON */
    pthread_mutex_lock(&srv->clients_mutex);
    off += (size_t)snprintf(presence + off, sizeof(presence) - off, "{\"users\":[");
    for (i = 0; i < MAX_CLIENTS; i++) {
        ClientState *c = &srv->clients[i];
        if (!c->connected) continue;
        off += (size_t)snprintf(presence + off, sizeof(presence) - off,
            "%s{\"username\":\"%s\",\"color\":%d,\"cursor\":%zu}",
            first ? "" : ",",
            c->session.username, c->session.color_id, c->session.cursor_pos);
        first = 0;
    }
    snprintf(presence + off, sizeof(presence) - off, "]}");
    pthread_mutex_unlock(&srv->clients_mutex);

    net_broadcast(srv, MSG_PRESENCE_BCAST, presence, -1);
}

/**
 * net_handle_lock_req - Try to acquire section lock; reply ACK or DENY.
 * Payload: {"section_id": <int>}
 */
void net_handle_lock_req(ServerState *srv, ClientState *client,
                         const char *payload)
{
    int64_t ival64;
    int  section_id = -1, result;
    char owner[64], resp[256];

    (void)srv;
    if (get_raw_int(payload, "section_id", &ival64) < 0) {
        send_message(client->fd, MSG_ERROR,
                     "{\"error\":\"missing section_id\"}");
        return;
    }
    section_id = (int)ival64;
    memset(owner, 0, sizeof(owner));

    result = locks_request(&client->doc->locks, section_id,
                           client->session.token,
                           client->session.username, owner);

    if (result == LOCK_GRANTED) {
        snprintf(resp, sizeof(resp),
                 "{\"section_id\":%d,\"owner\":\"%s\"}",
                 section_id, client->session.username);
        send_message(client->fd, MSG_LOCK_ACK, resp);
    } else {
        snprintf(resp, sizeof(resp),
                 "{\"section_id\":%d,\"owner\":\"%s\"}",
                 section_id, owner);
        send_message(client->fd, MSG_LOCK_DENY, resp);
    }
}

/**
 * net_handle_reconnect - Replay missed ops since last_lamport_ts.
 * Payload: {"last_lamport_ts": <uint64>}
 * Sends MSG_RECONNECT_ACK with a JSON array of missed EditOps.
 */
void net_handle_reconnect(ServerState *srv, ClientState *client,
                          const char *payload)
{
    uint64_t  since = 0;
    int64_t   ival64;
    EditOp    ops[256];
    int       count = 0, i;
    char     *resp, op_json[1024];
    size_t    off = 0, cap = 65536;

    (void)srv;
    
    /* Parse last_lamport_ts */
    if (get_raw_int(payload, "last_lamport_ts", &ival64) == 0) {
        since = (uint64_t)ival64;
    }

    if (doc_get_ops_since(client->doc, since, ops, &count, 256) != 0)
        count = 0;

    resp = malloc(cap);
    if (!resp) { send_message(client->fd, MSG_ERROR, "{\"error\":\"oom\"}"); return; }

    off += (size_t)snprintf(resp + off, cap - off,
                            "{\"count\":%d,\"ops\":[", count);
    for (i = 0; i < count; i++) {
        op_to_json(&ops[i], op_json, sizeof(op_json));
        off += (size_t)snprintf(resp + off, cap - off,
                                "%s%s", i ? "," : "", op_json);
    }
    snprintf(resp + off, cap - off, "]}");

    send_message(client->fd, MSG_RECONNECT_ACK, resp);
    free(resp);
}