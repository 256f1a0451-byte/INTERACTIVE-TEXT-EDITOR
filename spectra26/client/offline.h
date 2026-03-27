/* offline.h — Offline editing and merge-on-reconnect declarations:
 *             disconnect detection, binary op log (~/.spectra26/offline_*.log),
 *             reconnect rebase, conflict resolution split-pane UI.
 *             See CLAUDE.md Section 2 M6. */

#ifndef OFFLINE_H
#define OFFLINE_H

#include "../common/protocol.h"
#include "../common/piece_table.h"
#include "net_client.h"
#include <pthread.h>
#include <ncurses.h>
#include <stdio.h>

/* ── Maximum constants ───────────────────────────────────────────────────── */
#define OFFLINE_MAX_OPS      256    /* max ops stored in offline log          */
#define OFFLINE_MAX_CONFLICTS 16    /* max conflicts to track during merge    */

/* ── OfflineLog — Persistent binary operation log for offline edits ──────── */
typedef struct {
    FILE           *fp;             /* file handle for append+read            */
    char            path[256];      /* full path to log file                  */
    int             count;          /* number of ops currently logged         */
    pthread_mutex_t mutex;          /* thread-safe access to the log          */
} OfflineLog;

/* ── MergeConflict — One paragraph-level conflict between local and server ─ */
typedef struct {
    int  section_id;                /* paragraph index (0-based)              */
    char local_text[4096];          /* local version of conflicting text      */
    char server_text[4096];         /* server version of conflicting text     */
} MergeConflict;

/* ── Conflict resolution choices ─────────────────────────────────────────── */
#define RESOLVE_LOCAL   0   /* keep local version                             */
#define RESOLVE_SERVER  1   /* keep server version                            */
#define RESOLVE_EDITED  2   /* user manually edited a merged result           */

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * offline_log_init - Initialise the offline operation log.
 *
 * Constructs path: ~/.spectra26/offline_{doc_id}.log
 * Creates ~/.spectra26/ directory if it does not exist (mode 0700).
 * Opens file for append+binary mode. Initialises mutex.
 *
 * @log:    Uninitialised OfflineLog structure.
 * @doc_id: Document identifier (used in filename).
 *
 * Returns 0 on success, -1 on directory creation or file open failure.
 */
int offline_log_init(OfflineLog *log, const char *doc_id);

/**
 * offline_log_write - Write an edit operation to the offline log.
 *
 * Binary record format:
 *   lamport_ts (8 bytes) | op_type (1 byte) | pos (8 bytes) |
 *   text_len (8 bytes)   | text[text_len]
 * All integers are stored in little-endian (native) format.
 * Calls fflush after write. Thread-safe.
 *
 * @log: Initialised OfflineLog.
 * @op:  Edit operation to write.
 *
 * Returns 0 on success, -1 on write failure.
 */
int offline_log_write(OfflineLog *log, EditOp *op);

/**
 * offline_log_read_all - Read all buffered operations from the offline log.
 *
 * Seeks to beginning of file and reads all binary records into ops_out.
 * Does not close or modify the file position after reading.
 *
 * @log:       Initialised OfflineLog.
 * @ops_out:   Array to receive the operations.
 * @count_out: Set to number of operations read.
 * @max_ops:   Maximum capacity of ops_out array.
 *
 * Returns 0 on success, -1 on read failure.
 */
int offline_log_read_all(OfflineLog *log, EditOp *ops_out, int *count_out,
                         int max_ops);

/**
 * offline_log_clear - Truncate the offline log file to zero length.
 *
 * Called after successful merge commit to discard buffered ops.
 * Resets count to 0.
 *
 * @log: Initialised OfflineLog.
 *
 * Returns 0 on success, -1 on truncation failure.
 */
int offline_log_clear(OfflineLog *log);

/**
 * offline_log_destroy - Close file and destroy mutex.
 *
 * @log: Initialised OfflineLog to destroy.
 */
void offline_log_destroy(OfflineLog *log);

/**
 * offline_replay - Rebase offline ops onto server state after reconnect.
 *
 * Algorithm:
 *   1. Apply missed_server_ops to local_doc (brings it to server state).
 *   2. Read offline ops from log.
 *   3. For each offline op: check if same section_id was touched by any
 *      missed_server_op. If yes, record as conflict and skip applying.
 *   4. Apply non-conflicting offline ops directly to local_doc.
 *   5. Return list of conflicts for UI resolution.
 *
 * @net:               Client network state (for token, sending).
 * @local_doc:         Local PieceTable to update.
 * @log:               Offline operation log.
 * @missed_server_ops: Array of operations from server's MSG_RECONNECT_ACK.
 * @missed_count:      Number of missed server ops.
 * @conflicts_out:     Array to receive detected conflicts.
 * @conflict_count_out: Set to number of conflicts detected.
 *
 * Returns 0 on success, -1 on failure.
 */
int offline_replay(ClientNetState *net, PieceTable *local_doc,
                   OfflineLog *log, EditOp *missed_server_ops, int missed_count,
                   MergeConflict *conflicts_out, int *conflict_count_out);

/**
 * offline_resolve_conflict - Send resolved conflict text to server.
 *
 * Sends MSG_MERGE_COMMIT with the resolved text for the given section.
 *
 * @net:       Client network state.
 * @conflict:  The conflict being resolved.
 * @choice:    RESOLVE_LOCAL, RESOLVE_SERVER, or RESOLVE_EDITED.
 * @edit_text: For RESOLVE_EDITED, the manually edited text. NULL otherwise.
 *
 * Returns 0 on success, -1 on send failure.
 */
int offline_resolve_conflict(ClientNetState *net, MergeConflict *conflict,
                              int choice, const char *edit_text);

/**
 * offline_show_merge_ui - Display ncurses split-pane merge conflict UI.
 *
 * Shows a split-pane view:
 *   Left pane:  local version of conflicting text.
 *   Right pane: server version of conflicting text.
 *
 * Navigation:
 *   Up/Down arrows: navigate between conflicts.
 *   L: keep local version for current conflict.
 *   S: keep server version for current conflict.
 *   E: open inline editor to manually merge.
 *   Enter: confirm all resolutions and exit.
 *
 * @win:         ncurses window to render in.
 * @conflicts:   Array of conflicts to resolve.
 * @count:       Number of conflicts.
 * @choices_out: Array to receive user choices (RESOLVE_* values).
 * @edits_out:   Array of edited text buffers (4096 each) for RESOLVE_EDITED.
 *
 * Returns 0 when all conflicts resolved, -1 if user cancels (Esc).
 */
int offline_show_merge_ui(WINDOW *win, MergeConflict *conflicts, int count,
                          int *choices_out, char edits_out[][4096]);

/**
 * get_section_id - Calculate section (paragraph) ID from byte position.
 *
 * Sections are paragraph-level: each '\n'-terminated block is one section.
 * Section 0 is from document start to first '\n', section 1 is next, etc.
 *
 * @doc: PieceTable to scan.
 * @pos: Byte position in document.
 *
 * Returns the section ID (0-based paragraph index).
 */
int get_section_id(PieceTable *doc, size_t pos);

#endif /* OFFLINE_H */
