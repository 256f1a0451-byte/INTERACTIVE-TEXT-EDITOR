/* json_raw.c — Raw JSON string convenience functions for direct parsing
 *               without first creating a JsonObject.
 *               Core JsonObject functions are in json.c.
 *               See CLAUDE.md Section 12 and common/json.h. */

#include "json.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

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
int json_get_string(const char *json, const char *key, char *out, size_t cap)
{
    char pattern[128];
    const char *p, *val_start;
    size_t i, j;

    if (!json || !key || !out || cap == 0) {
        return -1;
    }

    /* Build search pattern: "key":" */
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    p = strstr(json, pattern);
    if (!p) {
        out[0] = '\0';
        return -1;
    }

    /* Move to the start of the value (after the opening quote) */
    val_start = p + strlen(pattern);

    /* Find the closing quote, handling escapes */
    j = 0;
    for (i = 0; val_start[i] != '\0'; i++) {
        if (val_start[i] == '\\' && val_start[i + 1] != '\0') {
            /* Handle escape sequences */
            i++;
            if (j < cap - 1) {
                switch (val_start[i]) {
                case '"':  out[j++] = '"';  break;
                case '\\': out[j++] = '\\'; break;
                case 'n':  out[j++] = '\n'; break;
                case 'r':  out[j++] = '\r'; break;
                case 't':  out[j++] = '\t'; break;
                default:   out[j++] = val_start[i]; break;
                }
            }
        } else if (val_start[i] == '"') {
            /* End of string value */
            break;
        } else {
            if (j < cap - 1) {
                out[j++] = val_start[i];
            }
        }
    }
    out[j] = '\0';

    return 0;
}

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
int json_get_int_raw(const char *json, const char *key, int *out)
{
    char pattern[128];
    const char *p, *num_start;

    if (!json || !key || !out) {
        return -1;
    }

    /* Build search pattern: "key": */
    snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    p = strstr(json, pattern);
    if (!p) {
        return -1;
    }

    /* Move to the value position */
    num_start = p + strlen(pattern);

    /* Skip whitespace */
    while (*num_start == ' ' || *num_start == '\t') {
        num_start++;
    }

    /* Check if it's a number (digit or minus sign) */
    if ((*num_start < '0' || *num_start > '9') && *num_start != '-') {
        return -1;
    }

    *out = (int)strtol(num_start, NULL, 10);
    return 0;
}

/* ── Test harness (compile with -DJSON_TEST to enable) ───────────────────── */

#ifdef JSON_TEST
#include <assert.h>

int main(void)
{
    JsonObject obj, parsed;
    char buf[4096];
    char sval[256];
    int64_t  ival;
    uint64_t uval;
    size_t   n;

    /* --- round-trip test --- */
    json_init(&obj);
    assert(json_set_str   (&obj, "username",   "alice")                  == 0);
    assert(json_set_int   (&obj, "lamport_ts", (int64_t)-42)             == 0);
    assert(json_set_uint64(&obj, "size", UINT64_MAX)                     == 0);
    assert(json_set_str   (&obj, "text",       "she said \"hi\\there\"") == 0);

    n = json_serialize(&obj, buf, sizeof(buf));
    assert(n > 0 && n < sizeof(buf));
    printf("serialized (%zu bytes): %s\n", n, buf);

    assert(json_parse(buf, n, &parsed) == 0);
    assert(json_get_str   (&parsed, "username",   sval, sizeof(sval)) == 0);
    assert(strcmp(sval, "alice") == 0);
    assert(json_get_int   (&parsed, "lamport_ts", &ival)              == 0);
    assert(ival == -42);
    assert(json_get_uint64(&parsed, "size",        &uval)             == 0);
    assert(uval == UINT64_MAX);
    assert(json_get_str   (&parsed, "text",        sval, sizeof(sval)) == 0);
    assert(strcmp(sval, "she said \"hi\\there\"") == 0);

    /* --- null value --- */
    json_init(&obj);
    assert(json_set_str(&obj, "format_tag", "") == 0);
    obj.pairs[0].type = JSON_TYPE_NULL;
    n = json_serialize(&obj, buf, sizeof(buf));
    assert(json_parse(buf, n, &parsed)                              == 0);
    assert(json_get_str(&parsed, "format_tag", sval, sizeof(sval)) == -1);

    /* --- raw string parsing --- */
    {
        const char *raw = "{\"name\":\"bob\",\"age\":42}";
        char name[64]; int age;
        assert(json_get_string(raw, "name", name, sizeof(name)) == 0);
        assert(strcmp(name, "bob") == 0);
        assert(json_get_int_raw(raw, "age", &age) == 0);
        assert(age == 42);
    }

    /* --- empty object --- */
    assert(json_parse("{}", 2, &parsed) == 0);
    assert(parsed.count == 0);

    /* --- malformed input --- */
    assert(json_parse("",         0, &parsed) == -1);
    assert(json_parse("{bad",     4, &parsed) == -1);
    assert(json_parse("{\"k\":x}",8, &parsed) == -1);

    /* --- object-full guard --- */
    json_init(&obj);
    {
        int k;
        char kbuf[8];
        for (k = 0; k < JSON_MAX_PAIRS; k++) {
            snprintf(kbuf, sizeof(kbuf), "k%d", k);
            assert(json_set_int(&obj, kbuf, k) == 0);
        }
        assert(json_set_int(&obj, "overflow", 0) == -1);
    }

    printf("All JSON tests passed.\n");
    return 0;
}
#endif /* JSON_TEST */
