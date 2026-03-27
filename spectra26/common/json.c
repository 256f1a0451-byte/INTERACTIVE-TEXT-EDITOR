/* json.c — Minimal flat-object JSON encoder/decoder implementation.
 *          No malloc. No external library. C99 + POSIX.
 *          Raw string convenience functions are in json_raw.c.
 *          See CLAUDE.md Section 12 and common/json.h for the full API. */

#include "json.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <inttypes.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

/* find_pair - Linear search for a key; returns index or -1. */
static int find_pair(const JsonObject *o, const char *k)
{
    int i;
    for (i = 0; i < o->count; i++)
        if (strncmp(o->pairs[i].key, k, JSON_MAX_KEY_LEN) == 0) return i;
    return -1;
}

/* alloc_pair - Returns index of existing key or allocates a new slot.
 * Returns -1 if the object is already at JSON_MAX_PAIRS. */
static int alloc_pair(JsonObject *o, const char *k)
{
    int i = find_pair(o, k);
    if (i >= 0) return i;
    if (o->count >= JSON_MAX_PAIRS) return -1;
    i = o->count++;
    snprintf(o->pairs[i].key, JSON_MAX_KEY_LEN + 1, "%s", k);
    return i;
}

/* skip_ws - Advance pointer past ASCII whitespace. */
static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && ((unsigned char)*p <= 0x20)) p++;
    return p;
}

/* japp_c - Append a single character to buf[*pos], respecting cap. */
static void japp_c(char *buf, size_t cap, size_t *pos, char c)
{
    if (*pos + 1 < cap) buf[*pos] = c;
    (*pos)++;
}

/* japp - Append every character of s via japp_c. */
static void japp(char *buf, size_t cap, size_t *pos, const char *s)
{
    for (; *s; s++) japp_c(buf, cap, pos, *s);
}

/* japp_escaped - Append s with JSON string escaping (" and \ only). */
static void japp_escaped(char *buf, size_t cap, size_t *pos, const char *s)
{
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') japp_c(buf, cap, pos, '\\');
        japp_c(buf, cap, pos, *s);
    }
}

/* parse_str - Parse a JSON string value. *pp must point at opening '"'. */
static int parse_str(const char **pp, const char *end, char *out, size_t cap)
{
    const char *p = *pp;
    size_t n = 0;
    char c;

    if (p >= end || *p != '"') return -1;
    p++;
    while (p < end && *p != '"') {
        if (*p == '\\') {
            p++;
            if (p >= end) return -1;
            switch (*p) {
                case '"':  c = '"';  break;
                case '\\': c = '\\'; break;
                case 'n':  c = '\n'; break;
                case 'r':  c = '\r'; break;
                case 't':  c = '\t'; break;
                default:   c = *p;   break;
            }
        } else {
            c = *p;
        }
        if (n + 1 < cap) out[n++] = c;
        p++;
    }
    if (p >= end || *p != '"') return -1;
    p++;
    out[n < cap ? n : cap - 1] = '\0';
    *pp = p;
    return 0;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

void json_init(JsonObject *obj)
{
    memset(obj, 0, sizeof(*obj));
}

int json_set_str(JsonObject *obj, const char *key, const char *value)
{
    int i = alloc_pair(obj, key);
    if (i < 0) return -1;
    snprintf(obj->pairs[i].val, JSON_MAX_VAL_LEN + 1, "%s", value);
    obj->pairs[i].type = JSON_TYPE_STRING;
    return 0;
}

int json_set_int(JsonObject *obj, const char *key, int64_t value)
{
    int i = alloc_pair(obj, key);
    if (i < 0) return -1;
    snprintf(obj->pairs[i].val, JSON_MAX_VAL_LEN + 1, "%" PRId64, value);
    obj->pairs[i].type = JSON_TYPE_INT;
    return 0;
}

int json_set_uint64(JsonObject *obj, const char *key, uint64_t value)
{
    int i = alloc_pair(obj, key);
    if (i < 0) return -1;
    snprintf(obj->pairs[i].val, JSON_MAX_VAL_LEN + 1, "%" PRIu64, value);
    obj->pairs[i].type = JSON_TYPE_UINT64;
    return 0;
}

size_t json_serialize(const JsonObject *obj, char *out, size_t out_cap)
{
    size_t pos = 0;
    int i;

    if (out_cap == 0) return 0;

    japp_c(out, out_cap, &pos, '{');
    for (i = 0; i < obj->count; i++) {
        if (i > 0) japp_c(out, out_cap, &pos, ',');
        japp_c(out, out_cap, &pos, '"');
        japp_escaped(out, out_cap, &pos, obj->pairs[i].key);
        japp_c(out, out_cap, &pos, '"');
        japp_c(out, out_cap, &pos, ':');
        switch (obj->pairs[i].type) {
            case JSON_TYPE_STRING:
                japp_c(out, out_cap, &pos, '"');
                japp_escaped(out, out_cap, &pos, obj->pairs[i].val);
                japp_c(out, out_cap, &pos, '"');
                break;
            case JSON_TYPE_INT:
            case JSON_TYPE_UINT64:
                japp(out, out_cap, &pos, obj->pairs[i].val);
                break;
            case JSON_TYPE_NULL:
                japp(out, out_cap, &pos, "null");
                break;
        }
    }
    japp_c(out, out_cap, &pos, '}');

    out[pos < out_cap ? pos : out_cap - 1] = '\0';
    return pos;
}

int json_parse(const char *input, size_t len, JsonObject *out)
{
    const char *p   = input;
    const char *end = input + len;

    json_init(out);

    p = skip_ws(p, end);
    if (p >= end || *p != '{') return -1;
    p++;

    for (;;) {
        char key[JSON_MAX_KEY_LEN + 1];
        int idx;

        p = skip_ws(p, end);
        if (p >= end) return -1;
        if (*p == '}') return 0;
        if (out->count >= JSON_MAX_PAIRS) return -1;

        if (*p != '"') return -1;
        if (parse_str(&p, end, key, sizeof(key)) != 0) return -1;

        p = skip_ws(p, end);
        if (p >= end || *p != ':') return -1;
        p++;
        p = skip_ws(p, end);
        if (p >= end) return -1;

        idx = out->count++;
        snprintf(out->pairs[idx].key, JSON_MAX_KEY_LEN + 1, "%s", key);

        if (*p == '"') {
            if (parse_str(&p, end, out->pairs[idx].val,
                          JSON_MAX_VAL_LEN + 1) != 0) return -1;
            out->pairs[idx].type = JSON_TYPE_STRING;
        } else if (*p == 'n') {
            if ((size_t)(end - p) < 4 || strncmp(p, "null", 4) != 0)
                return -1;
            p += 4;
            out->pairs[idx].val[0] = '\0';
            out->pairs[idx].type = JSON_TYPE_NULL;
        } else if (*p == '-' || ((unsigned char)*p >= '0' &&
                                  (unsigned char)*p <= '9')) {
            size_t n = 0;
            while (p < end && (*p == '-' ||
                   ((unsigned char)*p >= '0' && (unsigned char)*p <= '9'))) {
                if (n < JSON_MAX_VAL_LEN) out->pairs[idx].val[n++] = *p;
                p++;
            }
            out->pairs[idx].val[n] = '\0';
            out->pairs[idx].type = JSON_TYPE_INT;
        } else {
            return -1;
        }

        p = skip_ws(p, end);
        if (p < end && *p == ',') p++;
    }
}

int json_get_str(const JsonObject *obj, const char *key,
                 char *out, size_t cap)
{
    int i = find_pair(obj, key);
    if (i < 0 || obj->pairs[i].type != JSON_TYPE_STRING) return -1;
    snprintf(out, cap, "%s", obj->pairs[i].val);
    return 0;
}

int json_get_int(const JsonObject *obj, const char *key, int64_t *out)
{
    char *ep;
    int i = find_pair(obj, key);
    if (i < 0 || obj->pairs[i].type == JSON_TYPE_STRING
               || obj->pairs[i].type == JSON_TYPE_NULL) return -1;
    errno = 0;
    *out = (int64_t)strtoll(obj->pairs[i].val, &ep, 10);
    return (errno != 0 || ep == obj->pairs[i].val) ? -1 : 0;
}

int json_get_uint64(const JsonObject *obj, const char *key, uint64_t *out)
{
    char *ep;
    int i = find_pair(obj, key);
    if (i < 0 || obj->pairs[i].type == JSON_TYPE_STRING
               || obj->pairs[i].type == JSON_TYPE_NULL) return -1;
    errno = 0;
    *out = (uint64_t)strtoull(obj->pairs[i].val, &ep, 10);
    return (errno != 0 || ep == obj->pairs[i].val) ? -1 : 0;
}
