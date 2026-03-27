/* piece_table_io.c — Piece Table I/O: serialize, deserialize, and
 *                    document statistics (word/char/line counts).
 *                    Depends on alloc_piece / piece_insert_after from
 *                    piece_table_core.c. See CLAUDE.md Section 4. */

#include "piece_table.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

/* Forward declarations for non-static helpers in piece_table_core.c */
Piece *alloc_piece(int source, size_t start, size_t len);
void   piece_insert_after(Piece *after, Piece *new_p);

/* ── Portable big-endian helpers ─────────────────────────────────────────── */
static void put_be32(uint8_t *b, uint32_t v)
{
    b[0]=(uint8_t)(v>>24); b[1]=(uint8_t)(v>>16);
    b[2]=(uint8_t)(v>> 8); b[3]=(uint8_t)(v);
}
static uint32_t get_be32(const uint8_t *b)
{
    return ((uint32_t)b[0]<<24)|((uint32_t)b[1]<<16)
          |((uint32_t)b[2]<< 8)| (uint32_t)b[3];
}
static void put_be64(uint8_t *b, uint64_t v)
{
    int i;
    for (i = 7; i >= 0; i--) { b[i] = (uint8_t)v; v >>= 8; }
}
static uint64_t get_be64(const uint8_t *b)
{
    uint64_t v = 0; int i;
    for (i = 0; i < 8; i++) v = (v << 8) | (uint64_t)b[i];
    return v;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

/**
 * pt_serialize - Produce a binary snapshot of @pt (caller must free *out).
 * Format: 4B total_len | 4B add_len | add bytes | 4B orig_len | orig bytes
 *         | 4B piece_count | per-piece: 1B source + 8B start + 8B len
 * All integers are big-endian. Thread safety: read-locks rwlock.
 */
int pt_serialize(PieceTable *pt, uint8_t **out, size_t *out_len)
{
    Piece   *p;
    size_t   n   = 0, total, off = 0;
    uint8_t *buf;

    pthread_rwlock_rdlock(&pt->rwlock);

    for (p = pt->head->next; p != pt->tail; p = p->next) n++;
    total = 4 + 4 + pt->add.len + 4 + pt->original.len + 4 + n * 17;

    buf = malloc(total);
    if (!buf) {
        pthread_rwlock_unlock(&pt->rwlock);
        fprintf(stderr, "[ERROR] pt_serialize: malloc: %s\n", strerror(errno));
        return -1;
    }

    put_be32(buf + off, (uint32_t)pt->total_len);      off += 4;
    put_be32(buf + off, (uint32_t)pt->add.len);        off += 4;
    memcpy(buf + off, pt->add.data, pt->add.len);      off += pt->add.len;
    put_be32(buf + off, (uint32_t)pt->original.len);   off += 4;
    memcpy(buf + off, pt->original.data, pt->original.len); off += pt->original.len;
    put_be32(buf + off, (uint32_t)n);                  off += 4;

    for (p = pt->head->next; p != pt->tail; p = p->next) {
        buf[off++] = (uint8_t)p->source;
        put_be64(buf + off, (uint64_t)p->start); off += 8;
        put_be64(buf + off, (uint64_t)p->len);   off += 8;
    }

    pthread_rwlock_unlock(&pt->rwlock);
    *out     = buf;
    *out_len = total;
    return 0;
}

/**
 * pt_deserialize - Reconstruct a PieceTable from @data (from pt_serialize).
 * Calls pt_destroy first if pt->head != NULL. On failure @pt is destroyed.
 * Thread safety: not locked — caller must ensure exclusive access.
 */
int pt_deserialize(const uint8_t *data, size_t data_len, PieceTable *pt)
{
    uint32_t  tdl, add_len, orig_len, n_pieces, i;
    size_t    add_off, orig_off, pieces_off, expected;
    char     *new_add, *new_orig;
    Piece    *p;

    /* ── parse / validate ── */
    if (data_len < 16) return -1;
    tdl      = get_be32(data +  0);
    add_len  = get_be32(data +  4);
    add_off  = 8;

    if (add_off + (size_t)add_len + 4 > data_len) return -1;
    orig_len  = get_be32(data + add_off + (size_t)add_len);
    orig_off  = add_off  + (size_t)add_len + 4;

    if (orig_off + (size_t)orig_len + 4 > data_len) return -1;
    n_pieces   = get_be32(data + orig_off + (size_t)orig_len);
    pieces_off = orig_off + (size_t)orig_len + 4;

    if (n_pieces > 0x100000U) return -1;   /* sanity cap */
    expected = pieces_off + (size_t)n_pieces * 17;
    if (expected > data_len) return -1;

    /* ── construct ── */
    if (pt->head) pt_destroy(pt);
    if (pt_init(pt) != 0) return -1;

    new_add = malloc((size_t)add_len + 1);
    if (!new_add) { pt_destroy(pt); return -1; }
    if (add_len) memcpy(new_add, data + add_off, (size_t)add_len);
    new_add[add_len] = '\0';

    new_orig = malloc((size_t)orig_len + 1);
    if (!new_orig) { free(new_add); pt_destroy(pt); return -1; }
    if (orig_len) memcpy(new_orig, data + orig_off, (size_t)orig_len);
    new_orig[orig_len] = '\0';

    free(pt->add.data);
    pt->add.data = new_add;  pt->add.len = (size_t)add_len;
    pt->add.cap  = (size_t)add_len + 1;

    free(pt->original.data);
    pt->original.data = new_orig; pt->original.len = (size_t)orig_len;
    pt->original.cap  = (size_t)orig_len + 1;

    for (i = 0; i < n_pieces; i++) {
        size_t   off     = pieces_off + (size_t)i * 17;
        int      source  = (int)data[off];
        uint64_t pstart  = get_be64(data + off + 1);
        uint64_t plen_   = get_be64(data + off + 9);
        p = alloc_piece(source, (size_t)pstart, (size_t)plen_);
        if (!p) { pt_destroy(pt); return -1; }
        piece_insert_after(pt->tail->prev, p);
    }
    pt->total_len = (size_t)tdl;
    return 0;
}

/**
 * pt_word_count - Count space/newline-separated words, excluding <...> tags.
 * Iterates pieces directly without allocating a render buffer.
 * Thread safety: acquires rwlock as reader.
 */
size_t pt_word_count(PieceTable *pt)
{
    Piece      *p;
    size_t      i, count = 0;
    int         in_tag = 0, in_word = 0;

    pthread_rwlock_rdlock(&pt->rwlock);
    for (p = pt->head->next; p != pt->tail; p = p->next) {
        const char *src = (p->source == PT_SOURCE_ORIGINAL)
                          ? pt->original.data + p->start
                          : pt->add.data      + p->start;
        for (i = 0; i < p->len; i++) {
            unsigned char c = (unsigned char)src[i];
            if (in_tag) {
                if (c == '>') in_tag = 0;
            } else if (c == '<') {
                in_tag = 1; in_word = 0;
            } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                in_word = 0;
            } else {
                if (!in_word) { count++; in_word = 1; }
            }
        }
    }
    pthread_rwlock_unlock(&pt->rwlock);
    return count;
}

/**
 * pt_char_count - Count document bytes that are not inside <...> markup tags.
 * Iterates pieces directly. Thread safety: acquires rwlock as reader.
 */
size_t pt_char_count(PieceTable *pt)
{
    Piece      *p;
    size_t      i, count = 0;
    int         in_tag = 0;

    pthread_rwlock_rdlock(&pt->rwlock);
    for (p = pt->head->next; p != pt->tail; p = p->next) {
        const char *src = (p->source == PT_SOURCE_ORIGINAL)
                          ? pt->original.data + p->start
                          : pt->add.data      + p->start;
        for (i = 0; i < p->len; i++) {
            unsigned char c = (unsigned char)src[i];
            if (in_tag)       { if (c == '>') in_tag = 0; }
            else if (c == '<') { in_tag = 1; }
            else               { count++; }
        }
    }
    pthread_rwlock_unlock(&pt->rwlock);
    return count;
}

/**
 * pt_line_count - Return '\n' count + 1 (empty document = 1 line).
 * Iterates pieces directly. Thread safety: acquires rwlock as reader.
 */
size_t pt_line_count(PieceTable *pt)
{
    Piece      *p;
    size_t      i, newlines = 0;

    pthread_rwlock_rdlock(&pt->rwlock);
    for (p = pt->head->next; p != pt->tail; p = p->next) {
        const char *src = (p->source == PT_SOURCE_ORIGINAL)
                          ? pt->original.data + p->start
                          : pt->add.data      + p->start;
        for (i = 0; i < p->len; i++)
            if (src[i] == '\n') newlines++;
    }
    pthread_rwlock_unlock(&pt->rwlock);
    return newlines + 1;
}
