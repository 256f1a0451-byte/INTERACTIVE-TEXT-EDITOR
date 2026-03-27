/* version.h — Version history declarations: snapshot save/load, list,
 *             revert, and auto-save thread. Max 50 snapshots per document.
 *             Stored under server/data/versions/{doc_id}/. See CLAUDE.md R2. */

#ifndef VERSION_H
#define VERSION_H

#include "document.h"
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

/* ── Constants ────────────────────────────────────────────────────────────── */
#define VERSION_MAX_ENTRIES   50     /* max snapshots per document            */
#define VERSION_AUTOSAVE_SEC  300    /* 5 minutes between auto-saves          */

/* ── VersionEntry — metadata for one saved snapshot ───────────────────────── */
typedef struct {
    uint64_t lamport_ts;             /* Lamport timestamp at save time        */
    char     label[41];              /* user-provided label (or "auto")       */
    char     author[64];             /* username who triggered save           */
    time_t   saved_at;               /* wall-clock time of save               */
    char     filepath[256];          /* full path to .snap file               */
    size_t   size_bytes;             /* snapshot file size                    */
} VersionEntry;

/* ── VersionStore — manages all snapshots for one document ────────────────── */
typedef struct {
    VersionEntry    entries[VERSION_MAX_ENTRIES];
    int             count;           /* current number of entries             */
    char            doc_id[64];      /* document identifier                   */
    char            base_dir[256];   /* base path for version storage         */
    pthread_mutex_t mutex;           /* protects entries and count            */
} VersionStore;

/* ── VersionAutosaveArgs — passed to autosave thread ──────────────────────── */
typedef struct {
    VersionStore   *vs;
    Document       *doc;
    volatile int   *shutdown;
} VersionAutosaveArgs;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * version_init - Initialise version store and scan for existing snapshots.
 *
 * Creates base_dir/{doc_id}/ if it does not exist. Scans directory for
 * existing .snap files and populates entries[]. Sorts by lamport_ts ascending.
 *
 * @vs:       Uninitialised VersionStore.
 * @doc_id:   Document identifier.
 * @base_dir: Base directory for version storage (e.g., "server/data/versions").
 *
 * Returns 0 on success, -1 on directory creation or scan failure.
 */
int version_init(VersionStore *vs, const char *doc_id, const char *base_dir);

/**
 * version_save - Save a new document snapshot.
 *
 * Calls doc_get_snapshot to get serialized bytes. Writes to file with name:
 * {lamport_ts}_{label_sanitized}.snap. If count == 50, deletes oldest auto-save
 * (named saves are never auto-deleted).
 *
 * @vs:     Initialised VersionStore.
 * @doc:    Document to snapshot.
 * @label:  User label (max 40 chars) or "auto" for auto-saves.
 * @author: Username who triggered the save.
 *
 * Returns 0 on success, -1 on serialization or I/O failure.
 */
int version_save(VersionStore *vs, Document *doc, const char *label,
                 const char *author);

/**
 * version_list - Get a thread-safe copy of all version entries.
 *
 * @vs:        VersionStore to query.
 * @out:       Caller-supplied array of VERSION_MAX_ENTRIES elements.
 * @count_out: Set to number of entries copied.
 */
void version_list(VersionStore *vs, VersionEntry *out, int *count_out);

/**
 * version_load - Load a snapshot file into memory.
 *
 * @vs:      VersionStore.
 * @index:   Index into entries[] (0 to count-1).
 * @out:     Set to malloc'd buffer containing snapshot bytes. Caller frees.
 * @out_len: Set to byte count of *out.
 *
 * Returns 0 on success, -1 on invalid index or read failure.
 */
int version_load(VersionStore *vs, int index, uint8_t **out, size_t *out_len);

/**
 * version_revert - Revert document to a saved snapshot.
 *
 * First saves the current state as an auto-save (safety backup), then loads
 * the specified snapshot and applies it to the document.
 *
 * @vs:    VersionStore.
 * @doc:   Document to revert.
 * @index: Index of the snapshot to revert to.
 *
 * Returns 0 on success, -1 on failure.
 */
int version_revert(VersionStore *vs, Document *doc, int index);

/**
 * version_autosave_thread - Background thread for periodic auto-saves.
 *
 * Runs every VERSION_AUTOSAVE_SEC seconds, calling version_save with
 * label "auto" and author "server". Exits when *shutdown == 1.
 *
 * @arg: Pointer to VersionAutosaveArgs.
 *
 * Returns NULL on thread exit.
 */
void *version_autosave_thread(void *arg);

/**
 * version_destroy - Destroy mutex and free resources.
 *
 * @vs: VersionStore to destroy.
 */
void version_destroy(VersionStore *vs);

#endif /* VERSION_H */
