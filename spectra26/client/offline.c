/* offline.c — Offline mode implementation: failed send/recv detection,
 *             binary op log append, MSG_RECONNECT_REQ/ACK handling,
 *             missed-op rebase, L/S/E conflict resolution UI. See CLAUDE.md M6. */

#include "offline.h"
#include "../common/utils.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static int ensure_dir_exists(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

/* ── API Implementation ───────────────────────────────────────────────────── */

int offline_log_init(OfflineLog *log, const char *doc_id)
{
    char dir_path[256];
    const char *home = getenv("HOME");

    if (!log || !doc_id) return -1;
    memset(log, 0, sizeof(*log));

    if (!home) home = "/tmp";
    snprintf(dir_path, sizeof(dir_path), "%s/.spectra26", home);
    if (ensure_dir_exists(dir_path) != 0) {
        fprintf(stderr, "[OFFLINE] Failed to create dir: %s\n", dir_path);
        return -1;
    }
    snprintf(log->path, sizeof(log->path), "%s/offline_%s.log", dir_path, doc_id);
    log->fp = fopen(log->path, "a+b");
    if (!log->fp) {
        fprintf(stderr, "[OFFLINE] Failed to open: %s\n", log->path);
        return -1;
    }
    if (pthread_mutex_init(&log->mutex, NULL) != 0) {
        fclose(log->fp);
        return -1;
    }
    log->count = 0;
    return 0;
}

int offline_log_write(OfflineLog *log, EditOp *op)
{
    uint64_t ts, pos, tlen;
    uint8_t type;
    size_t written;

    if (!log || !log->fp || !op) return -1;
    pthread_mutex_lock(&log->mutex);

    ts   = op->lamport_ts;
    type = (uint8_t)op->type;
    pos  = (uint64_t)op->pos;
    tlen = (uint64_t)op->text_len;

    fseek(log->fp, 0, SEEK_END);
    written  = fwrite(&ts, sizeof(ts), 1, log->fp);
    written += fwrite(&type, sizeof(type), 1, log->fp);
    written += fwrite(&pos, sizeof(pos), 1, log->fp);
    written += fwrite(&tlen, sizeof(tlen), 1, log->fp);
    if (tlen > 0 && tlen <= sizeof(op->text)) {
        written += fwrite(op->text, 1, (size_t)tlen, log->fp);
    }
    fflush(log->fp);
    log->count++;

    pthread_mutex_unlock(&log->mutex);
    return (written >= 4) ? 0 : -1;
}

int offline_log_read_all(OfflineLog *log, EditOp *ops_out, int *count_out,
                         int max_ops)
{
    uint64_t ts, pos, tlen;
    uint8_t type;
    int idx = 0;

    if (!log || !log->fp || !ops_out || !count_out) return -1;
    pthread_mutex_lock(&log->mutex);

    fseek(log->fp, 0, SEEK_SET);
    while (idx < max_ops) {
        if (fread(&ts, sizeof(ts), 1, log->fp) != 1) break;
        if (fread(&type, sizeof(type), 1, log->fp) != 1) break;
        if (fread(&pos, sizeof(pos), 1, log->fp) != 1) break;
        if (fread(&tlen, sizeof(tlen), 1, log->fp) != 1) break;

        memset(&ops_out[idx], 0, sizeof(EditOp));
        ops_out[idx].lamport_ts = ts;
        ops_out[idx].type       = (int)type;
        ops_out[idx].pos        = (size_t)pos;
        ops_out[idx].text_len   = (size_t)tlen;

        if (tlen > 0 && tlen <= sizeof(ops_out[idx].text)) {
            if (fread(ops_out[idx].text, 1, (size_t)tlen, log->fp) != tlen) break;
        }
        idx++;
    }
    *count_out = idx;

    pthread_mutex_unlock(&log->mutex);
    return 0;
}

int offline_log_clear(OfflineLog *log)
{
    if (!log || !log->fp) return -1;
    pthread_mutex_lock(&log->mutex);

    if (freopen(log->path, "w+b", log->fp) == NULL) {
        log->fp = fopen(log->path, "w+b");
    }
    log->count = 0;

    pthread_mutex_unlock(&log->mutex);
    return (log->fp) ? 0 : -1;
}

void offline_log_destroy(OfflineLog *log)
{
    if (!log) return;
    if (log->fp) { fclose(log->fp); log->fp = NULL; }
    pthread_mutex_destroy(&log->mutex);
}

int get_section_id(PieceTable *doc, size_t pos)
{
    char *buf;
    ssize_t len;
    int section = 0;
    size_t i;

    if (!doc || doc->total_len == 0) return 0;
    buf = malloc(doc->total_len + 1);
    if (!buf) return 0;

    len = pt_render(doc, buf, doc->total_len + 1);
    if (len < 0) { free(buf); return 0; }

    for (i = 0; i < pos && i < (size_t)len; i++) {
        if (buf[i] == '\n') section++;
    }
    free(buf);
    return section;
}

int offline_replay(ClientNetState *net, PieceTable *local_doc,
                   OfflineLog *log, EditOp *missed_server_ops, int missed_count,
                   MergeConflict *conflicts_out, int *conflict_count_out)
{
    EditOp offline_ops[OFFLINE_MAX_OPS];
    int offline_count = 0, server_sections[256], i, j;
    int conflict_idx = 0;

    if (!local_doc || !log || !conflicts_out || !conflict_count_out) return -1;
    (void)net; /* used in future for sending ops */

    /* Step 1: Apply missed server ops to bring local doc up to date */
    for (i = 0; i < missed_count; i++) {
        EditOp *op = &missed_server_ops[i];
        if (op->type == EDIT_INSERT) {
            pt_insert(local_doc, op->pos, op->text, op->text_len);
        } else if (op->type == EDIT_DELETE) {
            pt_delete(local_doc, op->pos, op->text_len);
        }
        if (i < 256) server_sections[i] = get_section_id(local_doc, op->pos);
    }

    /* Step 2: Read offline ops */
    if (offline_log_read_all(log, offline_ops, &offline_count, OFFLINE_MAX_OPS) != 0) {
        *conflict_count_out = 0;
        return -1;
    }

    /* Step 3: Check for conflicts and apply non-conflicting ops */
    for (i = 0; i < offline_count && conflict_idx < OFFLINE_MAX_CONFLICTS; i++) {
        EditOp *off_op = &offline_ops[i];
        int off_sec = get_section_id(local_doc, off_op->pos);
        int has_conflict = 0;

        for (j = 0; j < missed_count && j < 256; j++) {
            if (server_sections[j] == off_sec) {
                has_conflict = 1;
                break;
            }
        }
        if (has_conflict) {
            conflicts_out[conflict_idx].section_id = off_sec;
            snprintf(conflicts_out[conflict_idx].local_text,
                     sizeof(conflicts_out[conflict_idx].local_text),
                     "%.*s", (int)off_op->text_len, off_op->text);
            snprintf(conflicts_out[conflict_idx].server_text,
                     sizeof(conflicts_out[conflict_idx].server_text),
                     "[Server edit in section %d]", off_sec);
            conflict_idx++;
        } else {
            if (off_op->type == EDIT_INSERT) {
                pt_insert(local_doc, off_op->pos, off_op->text, off_op->text_len);
            } else if (off_op->type == EDIT_DELETE) {
                pt_delete(local_doc, off_op->pos, off_op->text_len);
            }
        }
    }
    *conflict_count_out = conflict_idx;
    return 0;
}

/* UI functions (offline_resolve_conflict, offline_show_merge_ui) are in
 * offline_ui.c to keep this file under 300 lines per CLAUDE.md Section 10. */
