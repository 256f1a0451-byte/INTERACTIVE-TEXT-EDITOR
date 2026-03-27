/* document.h — Server-side authoritative document engine.
 *              Wraps PieceTable + LamportClock + LockManager into one unit.
 *              See CLAUDE.md Section 2 M2, M4, M5. */

#ifndef DOCUMENT_H
#define DOCUMENT_H

#include "../common/piece_table.h"
#include "../common/lamport.h"
#include "../common/protocol.h"
#include "locks.h"

#include <pthread.h>
#include <stdint.h>
#include <stddef.h>

#define MAX_OP_LOG  10000   /* circular op-log capacity */

/* Document — the server's master document state. */
typedef struct {
    PieceTable       pt;
    LamportClock     clock;
    LockManager      locks;
    char             doc_id[64];
    pthread_rwlock_t op_log_lock;
    EditOp           op_log[MAX_OP_LOG]; /* circular buffer             */
    int              op_log_head;        /* next write index            */
    int              op_log_count;       /* total ops stored (≤MAX)     */
} Document;

/**
 * doc_init - Initialise a Document: PieceTable, LamportClock, LockManager,
 * and op_log rwlock. Attempts to load existing content from
 * server/data/{doc_id}.doc if present.
 *
 * @doc: Uninitialised Document. @doc_id: document name string (≤63 chars).
 * @shutdown_flag: passed to locks_init; pointer to server shutdown flag.
 *
 * Returns 0 on success, -1 on any failure (partial resources freed).
 */
int doc_init(Document *doc, const char *doc_id, volatile int *shutdown_flag);

/**
 * doc_apply_op - Validate and apply one EditOp to the document.
 * Validates token via auth_validate_token, checks section lock ownership,
 * advances the Lamport clock, applies to PieceTable, and appends to op_log.
 *
 * @error_msg_out: Buffer ≥256 bytes; receives a human-readable error on -1.
 *
 * Returns 0 on success, -1 on validation or apply failure.
 */
int doc_apply_op(Document *doc, EditOp *op, char *error_msg_out);

/**
 * doc_get_ops_since - Return all ops with lamport_ts > @since_lamport.
 * @out:       Caller-supplied EditOp array of @max_ops elements.
 * @count_out: Set to number of ops returned.
 * Thread safety: acquires op_log_lock as reader.
 * Returns 0 on success, -1 if output array is too small.
 */
int doc_get_ops_since(Document *doc, uint64_t since_lamport,
                      EditOp *out, int *count_out, int max_ops);

/**
 * doc_get_snapshot - Serialise the PieceTable via pt_serialize.
 * @out: Set to malloc'd buffer (caller must free). @out_len: byte count.
 * Returns 0 on success, -1 on failure.
 */
int doc_get_snapshot(Document *doc, uint8_t **out, size_t *out_len);

/**
 * doc_load_snapshot - Deserialise a binary snapshot into the PieceTable.
 * Calls pt_deserialize (which destroys existing pt state first).
 * Returns 0 on success, -1 on failure.
 */
int doc_load_snapshot(Document *doc, const uint8_t *data, size_t len);

/**
 * doc_save_to_disk - Render and write document to server/data/{doc_id}.doc.
 * Returns 0 on success, -1 on allocation or I/O failure.
 */
int doc_save_to_disk(Document *doc);

/**
 * doc_get_section_id - Return the paragraph index containing @char_pos.
 * Counts '\n' characters before @char_pos. Thread-safe (pt read-locked).
 */
int doc_get_section_id(Document *doc, size_t char_pos);

/**
 * doc_get_stats - Populate word, char, and line counts via pt_* functions.
 * All three output pointers may be NULL. Thread-safe (delegates to pt locks).
 */
void doc_get_stats(Document *doc, size_t *words, size_t *chars, size_t *lines);

/**
 * doc_destroy - Free PieceTable, destroy LamportClock, locks, and rwlock.
 */
void doc_destroy(Document *doc);

#endif /* DOCUMENT_H */
