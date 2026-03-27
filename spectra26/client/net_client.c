/* net_client.c — TCP client connection, recv/ping threads, op-queue.
 *                Server-authoritative: all ops go to server first.
 *                Send functions are in net_client_send.c.
 *                See CLAUDE.md Section 7 (client thread model). */

#include "net_client.h"
#include "../common/json.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static void parse_op_from_json(const char *json, EditOp *op)
{
    int ival; const char *p;
    memset(op, 0, sizeof(*op));
    if (json_get_int_raw(json,"type",&ival)==0) op->type=(int)ival;
    if (json_get_int_raw(json,"pos", &ival)==0) op->pos =(size_t)ival;
    if (json_get_int_raw(json,"text_len",&ival)==0) op->text_len=(size_t)ival;
    json_get_string(json,"text",    op->text,    sizeof(op->text));
    json_get_string(json,"username",op->username,64);
    p = strstr(json,"\"lamport_ts\"");
    if (p){ p=strchr(p,':'); if(p) op->lamport_ts=strtoull(p+1,NULL,10); }
}

static int parse_presence_json(const char *json, CursorState *out, int max)
{
    int count = 0;
    const char *p = json;
    while (count < max) {
        const char *us = strstr(p, "\"username\":\"");
        if (!us) break;
        us += 12;
        const char *ue = strchr(us, '"');
        if (!ue) break;
        size_t ul = (size_t)(ue - us); if (ul >= 64) ul = 63;
        memcpy(out[count].username, us, ul); out[count].username[ul] = '\0';
        const char *col = strstr(us,"\"color\":"), *cur = strstr(us,"\"cursor\":");
        if (col) out[count].color_id  = atoi(col + 8);
        if (cur) out[count].cursor_pos= (size_t)strtoull(cur+9,NULL,10);
        p = ue + 1; count++;
    }
    return count;
}

/* ── Op queue ─────────────────────────────────────────────────────────────── */

void opqueue_push(OpQueue *q, const EditOp *op)
{
    pthread_mutex_lock(&q->mutex);
    if (q->count < OP_QUEUE_CAP) {
        q->ops[q->tail] = *op;
        q->tail = (q->tail + 1) % OP_QUEUE_CAP;
        q->count++;
        pthread_cond_signal(&q->cond);
    } else {
        fprintf(stderr,"[WARN ] opqueue_push: queue full, dropping op\n");
    }
    pthread_mutex_unlock(&q->mutex);
}

void opqueue_pop(OpQueue *q, EditOp *op)
{
    pthread_mutex_lock(&q->mutex);
    while (q->count == 0) pthread_cond_wait(&q->cond, &q->mutex);
    *op = q->ops[q->head];
    q->head = (q->head + 1) % OP_QUEUE_CAP;
    q->count--;
    pthread_mutex_unlock(&q->mutex);
}

/* ── recv_thread_fn ──────────────────────────────────────────────────────── */

static void *recv_thread_fn(void *arg)
{
    ClientNetState *cn = (ClientNetState *)arg;
    uint8_t  mtype;
    char     payload[65536];
    ssize_t  n;

    while (1) {
        n = recv_message(cn->fd, &mtype, payload, sizeof(payload));
        if (n < 0) {
            fprintf(stderr,"[NET  ] recv error; going offline\n");
            pthread_mutex_lock(&cn->state_mutex);
            cn->state = CONN_OFFLINE;
            pthread_mutex_unlock(&cn->state_mutex);
            net_client_reconnect(cn);
            return NULL;
        }
        switch (mtype) {
        case MSG_EDIT_OP: {
            EditOp op; parse_op_from_json(payload, &op);
            if (op.lamport_ts > cn->last_server_lamport)
                cn->last_server_lamport = op.lamport_ts;
            opqueue_push(&cn->incoming_ops, &op);
            break;
        }
        case MSG_PRESENCE_BCAST: {
            CursorState cs[8];
            int cnt = parse_presence_json(payload, cs, 8);
            if (cn->on_presence) cn->on_presence(cs, cnt);
            break;
        }
        case MSG_LOCK_ACK: case MSG_LOCK_DENY: {
            int sid=0, iv; char owner[64]="";
            if (json_get_int_raw(payload,"section_id",&iv)==0) sid=iv;
            json_get_string(payload,"owner",owner,64);
            if (cn->on_lock_response)
                cn->on_lock_response(sid, mtype==MSG_LOCK_ACK, owner);
            break;
        }
        case MSG_RECONNECT_ACK: {
            const char *pp = payload;
            EditOp op;
            while ((pp = strstr(pp,"\"type\":")) != NULL) {
                const char *ob = pp;
                while (ob > payload && *ob != '{') ob--;
                parse_op_from_json(ob, &op);
                if (op.lamport_ts > cn->last_server_lamport)
                    cn->last_server_lamport = op.lamport_ts;
                opqueue_push(&cn->incoming_ops, &op);
                pp += 7;
            }
            break;
        }
        case MSG_AI_COMPLETE_RES: {
            char result[4096]="";
            json_get_string(payload,"completion",result,sizeof(result));
            if (cn->on_ai_response) cn->on_ai_response(result);
            break;
        }
        case MSG_CHAT_BCAST: {
            char uname[64]="", msg[512]="";
            json_get_string(payload,"username",uname,64);
            json_get_string(payload,"message", msg, 512);
            if (cn->on_chat) cn->on_chat(uname, msg, time(NULL));
            break;
        }
        case MSG_PONG:
            cn->ping_failures = 0;
            break;
        case MSG_ERROR: {
            char err[256]="";
            json_get_string(payload,"error",err,256);
            fprintf(stderr,"[NET_ERR] %s\n", err);
            break;
        }
        default:
            break;
        }
    }
    return NULL;
}

/* ── ping_thread_fn ──────────────────────────────────────────────────────── */

static void *ping_thread_fn(void *arg)
{
    ClientNetState *cn = (ClientNetState *)arg;
    while (cn->state != CONN_DISCONNECTED) {
        sleep(15);
        if (cn->state != CONN_ONLINE) continue;
        send_message(cn->fd, MSG_PING, "{}");
        cn->ping_failures++;
        if (cn->ping_failures >= 3) {
            fprintf(stderr,"[NET  ] ping timeout; going offline\n");
            pthread_mutex_lock(&cn->state_mutex);
            cn->state = CONN_OFFLINE;
            pthread_mutex_unlock(&cn->state_mutex);
        }
    }
    return NULL;
}

/* ── Public API — Core functions ─────────────────────────────────────────── */

void net_client_init(ClientNetState *cn, const char *doc_id)
{
    memset(cn, 0, sizeof(*cn));
    cn->fd    = -1;
    cn->state = CONN_DISCONNECTED;
    snprintf(cn->doc_id, 64, "%s", doc_id);
    pthread_mutex_init(&cn->incoming_ops.mutex, NULL);
    pthread_cond_init (&cn->incoming_ops.cond,  NULL);
    pthread_mutex_init(&cn->state_mutex, NULL);
}

int net_client_connect(ClientNetState *cn, const char *host, int port,
                       const char *username, const char *password_sha256)
{
    struct sockaddr_in addr;
    struct hostent    *he;
    uint8_t mtype; char payload[65536]; ssize_t n;
    char req[512];

    pthread_mutex_lock(&cn->state_mutex);
    cn->state = CONN_CONNECTING;
    pthread_mutex_unlock(&cn->state_mutex);

    cn->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (cn->fd < 0) { perror("[NET  ] socket"); return -1; }

    he = gethostbyname(host);
    if (!he) { fprintf(stderr,"[NET  ] gethostbyname(%s) failed\n",host); return -1; }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons((uint16_t)port);
    memcpy(&addr.sin_addr, he->h_addr, (size_t)he->h_length);

    if (connect(cn->fd,(struct sockaddr*)&addr,sizeof(addr)) < 0) {
        perror("[NET  ] connect"); close(cn->fd); cn->fd=-1; return -1;
    }

    snprintf(req, sizeof(req),
             "{\"username\":\"%s\",\"password_hash\":\"%s\",\"doc_id\":\"%s\"}",
             username, password_sha256, cn->doc_id);
    if (send_message(cn->fd, MSG_AUTH_REQ, req) != 0) {
        close(cn->fd); cn->fd=-1; return -1;
    }

    n = recv_message(cn->fd, &mtype, payload, sizeof(payload));
    if (n < 0 || mtype != MSG_AUTH_ACK) {
        fprintf(stderr,"[NET  ] auth failed: %s\n",
                (mtype==MSG_AUTH_DENY)?payload:"no response");
        close(cn->fd); cn->fd=-1; return -1;
    }
    json_get_string(payload,"token",    cn->session.token,    65);
    json_get_string(payload,"username", cn->session.username, 64);
    { int iv=0; if(json_get_int_raw(payload,"role",&iv)==0) cn->session.role=iv; }
    { int iv=0; if(json_get_int_raw(payload,"color_id",&iv)==0) cn->session.color_id=iv; }

    /* Receive initial document snapshot */
    n = recv_message(cn->fd, &mtype, payload, sizeof(payload));
    if (n >= 0 && mtype == MSG_SYNC_STATE && cn->on_sync)
        cn->on_sync((const uint8_t*)payload, (size_t)n);

    pthread_mutex_lock(&cn->state_mutex);
    cn->state = CONN_ONLINE;
    pthread_mutex_unlock(&cn->state_mutex);

    pthread_create(&cn->recv_thread, NULL, recv_thread_fn, cn);
    pthread_create(&cn->ping_thread, NULL, ping_thread_fn, cn);
    return 0;
}

void net_client_destroy(ClientNetState *cn)
{
    pthread_mutex_lock(&cn->state_mutex);
    cn->state = CONN_DISCONNECTED;
    pthread_mutex_unlock(&cn->state_mutex);
    if (cn->fd >= 0) { close(cn->fd); cn->fd = -1; }
    pthread_cancel(cn->recv_thread);
    pthread_cancel(cn->ping_thread);
    pthread_mutex_destroy(&cn->incoming_ops.mutex);
    pthread_cond_destroy (&cn->incoming_ops.cond);
    pthread_mutex_destroy(&cn->state_mutex);
}
