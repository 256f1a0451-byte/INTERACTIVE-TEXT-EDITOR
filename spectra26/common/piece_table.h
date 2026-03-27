/* piece_table.h — Piece Table data structure and function declarations.
 *                 Mandatory document representation per CLAUDE.md Section 4.
 *                 Used by both server (master copy) and client (local copy).
 *                 All write operations are protected by an embedded rwlock. */

#ifndef PIECE_TABLE_H
#define PIECE_TABLE_H

#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/types.h>   /* ssize_t */

/* ── Source buffer IDs ───────────────────────────────────────────────────── */
#define PT_SOURCE_ORIGINAL  0   /* immutable after initial document load */
#define PT_SOURCE_ADD       1   /* append-only; grows on every insert    */

/* ── Raw buffer (owns its allocation) ───────────────────────────────────── */
typedef struct {
    char   *data;   /* heap-allocated byte array                          */
    size_t  len;    /* bytes currently occupied                            */
    size_t  cap;    /* allocated capacity                                  */
} RawBuffer;

/* ── Piece node (doubly-linked list) ─────────────────────────────────────── */
typedef struct Piece {
    int           source;  /* PT_SOURCE_ORIGINAL or PT_SOURCE_ADD          */
    size_t        start;   /* byte offset in the source RawBuffer           */
    size_t        len;     /* byte count of this span                       */
    struct Piece *prev;    /* NULL only for sentinel head                   */
    struct Piece *next;    /* NULL only for sentinel tail                   */
} Piece;

/* ── Piece Table ─────────────────────────────────────────────────────────── */
typedef struct {
    RawBuffer        original;   /* immutable after initial document load   */
    RawBuffer        add;        /* append-only; realloc'd on growth        */
    Piece           *head;       /* sentinel head; never removed            */
    Piece           *tail;       /* sentinel tail; never removed            */
    size_t           total_len;  /* total logical document byte length      */
    uint64_t         lamport_ts; /* current Lamport clock value             */
    pthread_rwlock_t rwlock;     /* many readers OR one writer at a time    */
} PieceTable;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * pt_init - Initialise an empty PieceTable.
 * Allocates original and add buffers (4096 bytes each), creates sentinel
 * head and tail Piece nodes, and initialises the rwlock.
 *
 * @pt: Pointer to an uninitialised PieceTable. Must not be NULL.
 *
 * Returns 0 on success, -1 on any allocation or lock initialisation failure.
 * On failure, partially allocated resources are freed.
 */
int pt_init(PieceTable *pt);

/**
 * pt_destroy - Free all resources held by @pt.
 * Walks the piece list freeing every node (including sentinels), frees
 * both raw buffers, and destroys the rwlock. Sets pt->head to NULL.
 *
 * @pt: Previously initialised PieceTable. No-op if pt->head == NULL.
 *
 * Thread safety: Caller must ensure no other thread is using @pt.
 */
void pt_destroy(PieceTable *pt);

/**
 * pt_insert - Insert @len bytes from @text at logical position @pos.
 * Splits the piece at @pos if necessary, appends text to the add buffer
 * (growing it with realloc if needed), and links in a new Piece node.
 *
 * @pt:   Piece table. @pos: zero-based byte offset (0 .. total_len).
 * @text: Bytes to insert. Must not be NULL. @len: byte count.
 *
 * Returns 0 on success, -1 on invalid @pos or allocation failure.
 *
 * Thread safety: Acquires pt->rwlock as writer.
 */
int pt_insert(PieceTable *pt, size_t pos, const char *text, size_t len);

/**
 * pt_delete - Delete @len bytes starting at logical position @pos.
 * Handles deletion within one piece, spanning multiple pieces, and
 * spanning-entire-piece cases. Splits boundary pieces as required.
 *
 * @pt:  Piece table. @pos: start offset. @len: byte count to delete.
 *
 * Returns 0 on success, -1 if pos+len > total_len or allocation failure.
 *
 * Thread safety: Acquires pt->rwlock as writer.
 */
int pt_delete(PieceTable *pt, size_t pos, size_t len);

/**
 * pt_render - Copy the entire logical document into @out.
 * Walks the piece list in order, copying each span from its source buffer.
 * Always NUL-terminates @out within @out_cap.
 *
 * @pt:      Piece table. @out: destination buffer. @out_cap: buffer size.
 *
 * Returns bytes written (excluding NUL) on success, or -1 if out_cap is
 * too small to hold the full document.
 *
 * Thread safety: Acquires pt->rwlock as reader.
 */
ssize_t pt_render(PieceTable *pt, char *out, size_t out_cap);

/**
 * pt_serialize - Produce a compact binary snapshot of @pt.
 * Format (all integers big-endian):
 *   4B total_len | 4B add_len | add_len bytes | 4B orig_len | orig_len bytes
 *   | 4B piece_count | piece_count × (1B source + 8B start + 8B len)
 *
 * @pt:      Source piece table. @out: set to malloc'd buffer (caller frees).
 * @out_len: Set to byte count of *@out on success.
 *
 * Returns 0 on success, -1 on malloc failure.
 *
 * Thread safety: Acquires pt->rwlock as reader.
 */
int pt_serialize(PieceTable *pt, uint8_t **out, size_t *out_len);

/**
 * pt_deserialize - Reconstruct a PieceTable from bytes produced by pt_serialize.
 * Calls pt_destroy(pt) first if pt->head != NULL, then rebuilds from @data.
 *
 * @data: Binary snapshot. @len: byte count. @pt: destination.
 *
 * Returns 0 on success, -1 on malformed data or allocation failure.
 * On failure @pt is in a destroyed (empty) state.
 */
int pt_deserialize(const uint8_t *data, size_t len, PieceTable *pt);

/**
 * pt_word_count - Count space/newline-separated words, excluding markup tags.
 * Markup tags are any bytes between '<' and '>'. Thread-safe (read lock).
 *
 * @pt: Piece table. Returns word count.
 */
size_t pt_word_count(PieceTable *pt);

/**
 * pt_char_count - Count non-tag bytes in the document.
 * Bytes inside '<...>' markup tags are excluded. Thread-safe (read lock).
 *
 * @pt: Piece table. Returns character count.
 */
size_t pt_char_count(PieceTable *pt);

/**
 * pt_line_count - Return the number of lines (newline count + 1).
 * An empty document has 1 line. Thread-safe (read lock).
 *
 * @pt: Piece table. Returns line count.
 */
size_t pt_line_count(PieceTable *pt);

#endif /* PIECE_TABLE_H */
