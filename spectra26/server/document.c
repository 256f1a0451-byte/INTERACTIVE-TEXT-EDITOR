/* document.c — Authoritative document engine: auth-gated ops, circular
 *              op-log, disk persistence, section-ID lookup.
 *              See CLAUDE.md Section 2 M2/M4/M5 and Section 10. */

#include "document.h"
#include "auth.h"
#include "../common/piece_table.h"
#include "../common/lamport.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* doc_init — init all sub-components; load existing .doc file if present. */
int doc_init(Document *doc, const char *doc_id, volatile int *shutdown_flag)
{
    char  path[256];
    FILE *f;

    memset(doc, 0, sizeof(*doc));
    if (pt_init(&doc->pt) != 0) return -1;
    if (lamport_init(&doc->clock) != 0)
        { pt_destroy(&doc->pt); return -1; }
    if (locks_init(&doc->locks, shutdown_flag) != 0)
        { lamport_destroy(&doc->clock); pt_destroy(&doc->pt); return -1; }
    if (pthread_rwlock_init(&doc->op_log_lock, NULL) != 0) {
        locks_destroy(&doc->locks); lamport_destroy(&doc->clock);
        pt_destroy(&doc->pt); return -1;
    }
    snprintf(doc->doc_id, 64, "%s", doc_id);

    /* Try to load persisted plain-text content */
    snprintf(path, sizeof(path), "server/data/%s.doc", doc_id);
    f = fopen(path, "rb");
    if (f) {
        long   sz; char *buf;
        fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
        if (sz > 0 && (buf = malloc((size_t)sz + 1)) != NULL) {
            if (fread(buf, 1, (size_t)sz, f) == (size_t)sz)
                pt_insert(&doc->pt, 0, buf, (size_t)sz);
            free(buf);
        }
        fclose(f);
    }
    return 0;
}

/* doc_apply_op — validate token + lock, advance Lamport, mutate piece table,
 *                append to circular op_log. */
int doc_apply_op(Document *doc, EditOp *op, char *error_msg_out)
{
    char       username[64], lock_owner[64];
    int        section_id, rc;

    /* Authenticate and require EDITOR role */
    if (auth_validate_token(op->token, NULL, username) != AUTH_OK) {
        snprintf(error_msg_out, 256, "invalid or expired token");
        return -1;
    }
    if (auth_check_permission(op->token, ROLE_EDITOR) != AUTH_OK) {
        snprintf(error_msg_out, 256, "insufficient role");
        return -1;
    }
    snprintf(op->username, 64, "%s", username);

    /* Section-lock check: if locked, requester must be the owner */
    section_id = doc_get_section_id(doc, op->pos);
    if (locks_get_owner(&doc->locks, section_id, lock_owner) == 0) {
        if (strcmp(lock_owner, username) != 0) {
            snprintf(error_msg_out, 256, "section locked by %s", lock_owner);
            return -1;
        }
    }

    /* Advance Lamport clock and stamp the op */
    op->lamport_ts = lamport_update(&doc->clock, op->lamport_ts);

    /* Apply mutation to PieceTable */
    if (op->type == EDIT_INSERT) {
        rc = pt_insert(&doc->pt, op->pos, op->text, op->text_len);
    } else if (op->type == EDIT_DELETE) {
        rc = pt_delete(&doc->pt, op->pos, op->text_len);
    } else {   /* EDIT_FORMAT — insert markup tag */
        rc = pt_insert(&doc->pt, op->pos, op->text,
                       strnlen(op->text, sizeof(op->text)));
    }
    if (rc != 0) {
        snprintf(error_msg_out, 256, "piece table operation failed");
        return -1;
    }

    /* Append to circular op_log */
    pthread_rwlock_wrlock(&doc->op_log_lock);
    doc->op_log[doc->op_log_head] = *op;
    doc->op_log_head = (doc->op_log_head + 1) % MAX_OP_LOG;
    if (doc->op_log_count < MAX_OP_LOG) doc->op_log_count++;
    pthread_rwlock_unlock(&doc->op_log_lock);
    return 0;
}

/* doc_get_ops_since — return ops with lamport_ts > since_lamport. */
int doc_get_ops_since(Document *doc, uint64_t since_lamport,
                      EditOp *out, int *count_out, int max_ops)
{
    int total, oldest, i, found = 0;

    pthread_rwlock_rdlock(&doc->op_log_lock);
    total  = doc->op_log_count;
    oldest = (doc->op_log_head - total + MAX_OP_LOG) % MAX_OP_LOG;
    for (i = 0; i < total; i++) {
        int idx = (oldest + i) % MAX_OP_LOG;
        if (doc->op_log[idx].lamport_ts > since_lamport) {
            if (found >= max_ops) {
                pthread_rwlock_unlock(&doc->op_log_lock);
                return -1;
            }
            out[found++] = doc->op_log[idx];
        }
    }
    pthread_rwlock_unlock(&doc->op_log_lock);
    *count_out = found;
    return 0;
}

/* doc_get_snapshot — serialize PieceTable; caller frees *out. */
int doc_get_snapshot(Document *doc, uint8_t **out, size_t *out_len)
{
    return pt_serialize(&doc->pt, out, out_len);
}

/* doc_load_snapshot — deserialize binary snapshot into PieceTable. */
int doc_load_snapshot(Document *doc, const uint8_t *data, size_t len)
{
    return pt_deserialize(data, len, &doc->pt);
}

/* doc_save_to_disk — render plain-text to server/data/{doc_id}.doc. */
int doc_save_to_disk(Document *doc)
{
    char    path[256], *buf;
    size_t  cap;
    ssize_t n;
    FILE   *f;

    snprintf(path, sizeof(path), "server/data/%s.doc", doc->doc_id);
    cap = doc->pt.total_len + 65536;
    buf = malloc(cap);
    if (!buf) { perror("[ERROR] doc_save_to_disk"); return -1; }
    n = pt_render(&doc->pt, buf, cap);
    if (n < 0) { free(buf); return -1; }
    f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr,"[ERROR] doc_save_to_disk: fopen(%s): %s\n",
                path, strerror(errno));
        free(buf); return -1;
    }
    fwrite(buf, 1, (size_t)n, f);
    fclose(f); free(buf);
    return 0;
}

/* doc_get_section_id — count '\n' chars before char_pos to get paragraph. */
int doc_get_section_id(Document *doc, size_t char_pos)
{
    char   *buf;
    size_t  cap, i, sections = 0;
    ssize_t n;

    cap = doc->pt.total_len + 2;
    buf = malloc(cap);
    if (!buf) return 0;
    n = pt_render(&doc->pt, buf, cap);
    if (n < 0) { free(buf); return 0; }
    for (i = 0; i < char_pos && i < (size_t)n; i++)
        if (buf[i] == '\n') sections++;
    free(buf);
    return (int)sections;
}

/* doc_get_stats — delegate to pt_* stat functions. */
void doc_get_stats(Document *doc, size_t *words, size_t *chars, size_t *lines)
{
    if (words) *words = pt_word_count(&doc->pt);
    if (chars) *chars = pt_char_count(&doc->pt);
    if (lines) *lines = pt_line_count(&doc->pt);
}

/* doc_destroy — release all resources. */
void doc_destroy(Document *doc)
{
    pthread_rwlock_destroy(&doc->op_log_lock);
    locks_destroy(&doc->locks);
    lamport_destroy(&doc->clock);
    pt_destroy(&doc->pt);
}
