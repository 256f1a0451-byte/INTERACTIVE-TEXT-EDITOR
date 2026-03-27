/* piece_table_core.c — Piece Table core operations: init, destroy,
 *                      insert, delete, render.
 *                      See CLAUDE.md Section 4 for the data-structure spec. */

#include "piece_table.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

/**
 * alloc_piece - Allocate and initialise a Piece node on the heap.
 * Non-static: also called by piece_table_io.c (pt_deserialize).
 * Returns pointer on success, NULL on malloc failure.
 */
Piece *alloc_piece(int source, size_t start, size_t len)
{
    Piece *p = malloc(sizeof(Piece));
    if (!p) {
        fprintf(stderr, "[ERROR] alloc_piece: malloc: %s\n", strerror(errno));
        return NULL;
    }
    p->source = source;
    p->start  = start;
    p->len    = len;
    p->prev   = NULL;
    p->next   = NULL;
    return p;
}

/**
 * piece_insert_after - Insert @new immediately after @after in the list.
 * Non-static: also called by piece_table_io.c (pt_deserialize).
 */
void piece_insert_after(Piece *after, Piece *new_p)
{
    new_p->prev       = after;
    new_p->next       = after->next;
    after->next->prev = new_p;
    after->next       = new_p;
}

/* piece_remove - Unlink and free piece @p. Never call on sentinels. */
static void piece_remove(Piece *p)
{
    p->prev->next = p->next;
    p->next->prev = p->prev;
    free(p);
}

/* rawbuf_append - Append @len bytes from @data to @buf, growing as needed. */
static int rawbuf_append(RawBuffer *buf, const char *data, size_t len)
{
    if (buf->len + len > buf->cap) {
        size_t newcap = buf->cap ? buf->cap * 2 : 4096;
        char  *newdata;
        while (newcap < buf->len + len) newcap *= 2;
        newdata = realloc(buf->data, newcap);
        if (!newdata) {
            fprintf(stderr, "[ERROR] rawbuf_append: realloc: %s\n",
                    strerror(errno));
            return -1;
        }
        buf->data = newdata;
        buf->cap  = newcap;
    }
    memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    return 0;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

/**
 * pt_init - Initialise an empty PieceTable with 4096-byte buffers and
 *           sentinel head/tail nodes. See piece_table.h for full spec.
 */
int pt_init(PieceTable *pt)
{
    int rc;
    memset(pt, 0, sizeof(*pt));

    pt->original.data = malloc(4096);
    if (!pt->original.data) { fprintf(stderr,"[ERROR] pt_init: %s\n",strerror(errno)); return -1; }
    pt->original.cap = 4096;

    pt->add.data = malloc(4096);
    if (!pt->add.data) {
        free(pt->original.data); pt->original.data = NULL;
        fprintf(stderr,"[ERROR] pt_init: %s\n",strerror(errno)); return -1;
    }
    pt->add.cap = 4096;

    pt->head = alloc_piece(PT_SOURCE_ORIGINAL, 0, 0);
    if (!pt->head) {
        free(pt->original.data); free(pt->add.data); return -1;
    }
    pt->tail = alloc_piece(PT_SOURCE_ORIGINAL, 0, 0);
    if (!pt->tail) {
        free(pt->head); free(pt->original.data); free(pt->add.data);
        pt->head = NULL; return -1;
    }
    pt->head->next = pt->tail;
    pt->tail->prev = pt->head;

    rc = pthread_rwlock_init(&pt->rwlock, NULL);
    if (rc != 0) {
        fprintf(stderr, "[ERROR] pt_init: pthread_rwlock_init: %s\n", strerror(rc));
        free(pt->head); free(pt->tail);
        free(pt->original.data); free(pt->add.data);
        pt->head = NULL; return -1;
    }
    return 0;
}

/**
 * pt_destroy - Free all piece nodes, buffers, and destroy the rwlock.
 * Sets pt->head to NULL. No-op if pt->head == NULL.
 */
void pt_destroy(PieceTable *pt)
{
    Piece *p, *nx;
    if (!pt->head) return;
    p = pt->head;
    while (p) { nx = p->next; free(p); p = nx; }
    free(pt->original.data);
    free(pt->add.data);
    pthread_rwlock_destroy(&pt->rwlock);
    memset(pt, 0, sizeof(*pt));  /* sets head = NULL */
}

/**
 * pt_insert - Insert @len bytes from @text at logical byte offset @pos.
 * Appends to add buffer (realloc on growth), splits piece if mid-piece.
 */
int pt_insert(PieceTable *pt, size_t pos, const char *text, size_t len)
{
    Piece  *p;
    size_t  acc = 0, add_start;
    Piece  *new_p;

    if (len == 0) return 0;
    pthread_rwlock_wrlock(&pt->rwlock);
    if (pos > pt->total_len) {
        pthread_rwlock_unlock(&pt->rwlock);
        return -1;
    }

    /* Find piece containing pos */
    p = pt->head->next;
    while (p != pt->tail && acc + p->len < pos) { acc += p->len; p = p->next; }
    /* p is the first piece where acc + p->len >= pos */

    add_start = pt->add.len;
    if (rawbuf_append(&pt->add, text, len) != 0) {
        pthread_rwlock_unlock(&pt->rwlock);
        return -1;
    }
    new_p = alloc_piece(PT_SOURCE_ADD, add_start, len);
    if (!new_p) {
        pt->add.len = add_start;   /* revert append */
        pthread_rwlock_unlock(&pt->rwlock);
        return -1;
    }

    if (p == pt->tail) {
        piece_insert_after(pt->tail->prev, new_p);
    } else {
        size_t off = pos - acc;
        if (off == 0) {
            piece_insert_after(p->prev, new_p);
        } else if (off == p->len) {
            piece_insert_after(p, new_p);
        } else {
            /* Split p at off */
            Piece *p2 = alloc_piece(p->source, p->start + off, p->len - off);
            if (!p2) {
                free(new_p); pt->add.len = add_start;
                pthread_rwlock_unlock(&pt->rwlock);
                return -1;
            }
            p->len = off;
            piece_insert_after(p, p2);
            piece_insert_after(p, new_p);
        }
    }
    pt->total_len += len;
    pthread_rwlock_unlock(&pt->rwlock);
    return 0;
}

/**
 * pt_delete - Delete @len bytes starting at logical byte offset @pos.
 * Handles within-one-piece, multi-piece, and spanning-entire-piece cases.
 */
int pt_delete(PieceTable *pt, size_t pos, size_t len)
{
    size_t  del_end, acc, orig_len;
    Piece  *p, *nx;

    if (len == 0) return 0;
    pthread_rwlock_wrlock(&pt->rwlock);
    del_end = pos + len;
    if (del_end > pt->total_len) {
        pthread_rwlock_unlock(&pt->rwlock);
        return -1;
    }

    acc = 0;
    p   = pt->head->next;
    /* skip pieces entirely before deletion */
    while (p != pt->tail && acc + p->len <= pos) { acc += p->len; p = p->next; }

    while (p != pt->tail && acc < del_end) {
        orig_len = p->len;
        nx       = p->next;

        if (acc >= pos && acc + orig_len <= del_end) {
            /* fully within range */
            piece_remove(p);
        } else if (acc < pos && acc + orig_len > del_end) {
            /* spans entire range: split into prefix + suffix */
            Piece *sfx = alloc_piece(p->source,
                                      p->start + (del_end - acc),
                                      (acc + orig_len) - del_end);
            if (!sfx) { pthread_rwlock_unlock(&pt->rwlock); return -1; }
            p->len = pos - acc;
            piece_insert_after(p, sfx);
            break;
        } else if (acc < pos) {
            /* overlaps start of range: trim end */
            p->len = pos - acc;
        } else {
            /* overlaps end of range: trim start */
            size_t trim = del_end - acc;
            p->start += trim;
            p->len   -= trim;
            break;
        }
        acc += orig_len;
        p    = nx;
    }
    pt->total_len -= len;
    pthread_rwlock_unlock(&pt->rwlock);
    return 0;
}

/**
 * pt_render - Render the full document into @out (NUL-terminated).
 * Returns bytes written (excl. NUL), or -1 if out_cap is too small.
 */
ssize_t pt_render(PieceTable *pt, char *out, size_t out_cap)
{
    Piece       *p;
    size_t       pos = 0;
    const char  *src;

    pthread_rwlock_rdlock(&pt->rwlock);
    if (pt->total_len + 1 > out_cap) {
        pthread_rwlock_unlock(&pt->rwlock);
        return -1;
    }
    for (p = pt->head->next; p != pt->tail; p = p->next) {
        src = (p->source == PT_SOURCE_ORIGINAL)
              ? pt->original.data + p->start
              : pt->add.data      + p->start;
        memcpy(out + pos, src, p->len);
        pos += p->len;
    }
    out[pos] = '\0';
    pthread_rwlock_unlock(&pt->rwlock);
    return (ssize_t)pos;
}
