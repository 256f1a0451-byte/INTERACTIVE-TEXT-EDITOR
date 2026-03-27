/* json.h — Minimal flat-object JSON encoder/decoder declarations.
 *          No external library. No malloc. All storage inside JsonObject.
 *          Supports flat objects only — no nested objects, no arrays.
 *          See CLAUDE.md Section 12 (no external JSON library). */

#ifndef JSON_H
#define JSON_H

#include <stdint.h>
#include <stddef.h>

/* ── Limits ──────────────────────────────────────────────────────────────── */

#define JSON_MAX_PAIRS    32     /* max key-value pairs per object           */
#define JSON_MAX_KEY_LEN  64     /* max key length in bytes (excl. NUL)      */
#define JSON_MAX_VAL_LEN  8192   /* max value length in bytes (excl. NUL)    */

/* ── Types ───────────────────────────────────────────────────────────────── */

/* JsonValueType — how a stored value is interpreted during serialisation. */
typedef enum {
    JSON_TYPE_STRING = 0,  /* serialise as "..." with escape handling    */
    JSON_TYPE_INT,         /* serialise as bare signed integer           */
    JSON_TYPE_UINT64,      /* serialise as bare unsigned 64-bit integer  */
    JSON_TYPE_NULL         /* serialise as null                          */
} JsonValueType;

/* JsonPair — one key-value pair inside a JsonObject. */
typedef struct {
    char           key[JSON_MAX_KEY_LEN + 1];
    char           val[JSON_MAX_VAL_LEN + 1]; /* raw string or numeric str */
    JsonValueType  type;
} JsonPair;

/* JsonObject — a flat key-value store. All storage is inline (no malloc).
 *
 * @pairs: Array of up to JSON_MAX_PAIRS key-value entries.
 * @count: Number of pairs currently stored. */
typedef struct {
    JsonPair  pairs[JSON_MAX_PAIRS];
    int       count;
} JsonObject;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * json_init - Zero-initialise a JsonObject. Must be called before any other
 *             json_* function on a given object.
 *
 * @obj: Pointer to JsonObject to initialise. Must not be NULL.
 */
void json_init(JsonObject *obj);

/**
 * json_set_str - Insert or overwrite a string-valued key.
 *
 * @obj:   Target object. Must not be NULL.
 * @key:   NUL-terminated key string, max JSON_MAX_KEY_LEN bytes.
 * @value: NUL-terminated value string, max JSON_MAX_VAL_LEN bytes.
 *         Stored as-is; serialised with quote escaping applied.
 *
 * Returns 0 on success, -1 if the object already has JSON_MAX_PAIRS entries.
 */
int json_set_str(JsonObject *obj, const char *key, const char *value);

/**
 * json_set_int - Insert or overwrite a signed 64-bit integer key.
 *
 * @obj:   Target object. Must not be NULL.
 * @key:   NUL-terminated key string, max JSON_MAX_KEY_LEN bytes.
 * @value: Integer value; stored internally as a decimal string.
 *
 * Returns 0 on success, -1 if the object is full.
 */
int json_set_int(JsonObject *obj, const char *key, int64_t value);

/**
 * json_set_uint64 - Insert or overwrite an unsigned 64-bit integer key.
 *
 * @obj:   Target object. Must not be NULL.
 * @key:   NUL-terminated key string.
 * @value: Unsigned 64-bit value; stored as decimal string.
 *
 * Returns 0 on success, -1 if the object is full.
 */
int json_set_uint64(JsonObject *obj, const char *key, uint64_t value);

/**
 * json_serialize - Serialise a JsonObject to a NUL-terminated JSON string.
 *
 * @obj:     Source object. Must not be NULL.
 * @out:     Destination buffer.
 * @out_cap: Size of @out in bytes. Must be > 0.
 *
 * Returns the number of bytes that would be written (excluding NUL).
 * If the returned value >= @out_cap the output was truncated, but @out
 * is always NUL-terminated when @out_cap > 0.
 */
size_t json_serialize(const JsonObject *obj, char *out, size_t out_cap);

/**
 * json_parse - Parse a flat JSON object into a JsonObject.
 *
 * @input: Pointer to JSON text (need not be NUL-terminated).
 * @len:   Number of bytes in @input to examine.
 * @out:   Destination JsonObject; initialised by this function.
 *
 * Returns 0 on success. Returns -1 on any parse error without crashing.
 * On -1, @out is partially initialised and must not be used.
 */
int json_parse(const char *input, size_t len, JsonObject *out);

/**
 * json_get_str - Retrieve a string value by key.
 *
 * @obj: Source object. @key: NUL-terminated key.
 * @out: Destination buffer. @cap: size of @out.
 *
 * Returns 0 on success, -1 if key absent or value type is not STRING.
 */
int json_get_str(const JsonObject *obj, const char *key,
                 char *out, size_t cap);

/**
 * json_get_int - Retrieve a signed 64-bit integer value by key.
 *
 * @obj: Source object. @key: NUL-terminated key. @out: result pointer.
 *
 * Returns 0 on success, -1 if key absent, type is STRING/NULL, or the
 * stored decimal string cannot be parsed by strtoll.
 */
int json_get_int(const JsonObject *obj, const char *key, int64_t *out);

/**
 * json_get_uint64 - Retrieve an unsigned 64-bit integer value by key.
 *
 * @obj: Source object. @key: NUL-terminated key. @out: result pointer.
 *
 * Returns 0 on success, -1 if key absent, type is STRING/NULL, or the
 * stored decimal string cannot be parsed by strtoull.
 */
int json_get_uint64(const JsonObject *obj, const char *key, uint64_t *out);

/* ── Convenience functions for raw JSON string parsing ───────────────────── */
/* These functions parse values directly from raw JSON text without needing
 * to first parse into a JsonObject. Useful for simple single-value lookups. */

/**
 * json_get_string - Extract a string value directly from raw JSON text.
 *
 * Searches for "key":"value" pattern and extracts the value.
 * Handles basic JSON string escapes (\", \\, \n, \r, \t).
 *
 * @json: Raw JSON text (NUL-terminated).
 * @key:  Key to search for.
 * @out:  Destination buffer for the value.
 * @cap:  Size of @out buffer.
 *
 * Returns 0 on success, -1 if key not found or not a string value.
 */
int json_get_string(const char *json, const char *key, char *out, size_t cap);

/**
 * json_get_int_raw - Extract an integer value directly from raw JSON text.
 *
 * Searches for "key":number pattern and parses the number.
 *
 * @json: Raw JSON text (NUL-terminated).
 * @key:  Key to search for.
 * @out:  Destination for the integer value.
 *
 * Returns 0 on success, -1 if key not found or not a numeric value.
 */
int json_get_int_raw(const char *json, const char *key, int *out);

#endif /* JSON_H */
