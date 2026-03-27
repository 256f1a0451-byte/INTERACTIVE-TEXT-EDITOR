/* utils.c — Shared utility implementations: hex encode/decode, safe string
 *           ops, thread-safe logging, time helpers, and wire-protocol framing.
 *           C99 + _POSIX_C_SOURCE=200809L. No malloc. See CLAUDE.md Sec 10. */

#include "utils.h"

#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>

/* ── Logging globals ─────────────────────────────────────────────────────── */
static LogLevel        g_log_level = LOG_INFO;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

/* ── Hex helpers ─────────────────────────────────────────────────────────── */
static const char HEX_CHARS[] = "0123456789abcdef";

/* hex_val - Map a hex char to 0-15; returns -1 on invalid char. */
static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/**
 * hex_encode - Encode @len bytes from @in as lowercase hex into @out.
 * @in: Raw bytes. @len: byte count.
 * @out: Output buffer (needs len*2+1 bytes min). @out_cap: buffer size.
 * Always NUL-terminates within @out_cap; silently truncates if too small.
 */
void hex_encode(const uint8_t *in, size_t len, char *out, size_t out_cap)
{
    size_t i;
    if (out_cap == 0) return;
    for (i = 0; i < len && i * 2 + 2 < out_cap; i++) {
        out[i * 2]     = HEX_CHARS[(in[i] >> 4) & 0xF];
        out[i * 2 + 1] = HEX_CHARS[in[i] & 0xF];
    }
    out[i * 2 < out_cap ? i * 2 : out_cap - 1] = '\0';
}

/**
 * hex_decode - Decode hex string @hex into bytes in @out.
 * @hex: Even-length NUL-terminated hex string (lower or upper case).
 * @out: Destination buffer. @out_cap: buffer size.
 * @out_len: Set to decoded byte count on success.
 * Returns 0 on success, -1 on bad chars, odd length, or output overflow.
 */
int hex_decode(const char *hex, uint8_t *out, size_t out_cap, size_t *out_len)
{
    size_t n = 0;
    *out_len = 0;
    while (hex[0] != '\0' && hex[1] != '\0') {
        int hi = hex_val(hex[0]);
        int lo = hex_val(hex[1]);
        if (hi < 0 || lo < 0 || n >= out_cap) return -1;
        out[n++] = (uint8_t)((hi << 4) | lo);
        hex += 2;
    }
    if (hex[0] != '\0') return -1;  /* odd number of chars */
    *out_len = n;
    return 0;
}

/* ── Safe string helpers ─────────────────────────────────────────────────── */

/**
 * safe_strncpy - Copy @src into @dst, always NUL-terminating within @dst_cap.
 * @dst: Destination. @src: Source. @dst_cap: buffer size of @dst.
 * Returns @dst. No-op if @dst_cap == 0.
 */
char *safe_strncpy(char *dst, const char *src, size_t dst_cap)
{
    if (dst_cap == 0) return dst;
    strncpy(dst, src, dst_cap - 1);
    dst[dst_cap - 1] = '\0';
    return dst;
}

/**
 * str_trim - Remove leading and trailing ASCII whitespace from @s in-place.
 * @s: NUL-terminated mutable string. Modifies @s directly.
 */
void str_trim(char *s)
{
    char  *p   = s;
    size_t len;
    while (*p && (unsigned char)*p <= 0x20) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    len = strlen(s);
    while (len > 0 && (unsigned char)s[len - 1] <= 0x20) s[--len] = '\0';
}

/**
 * str_starts_with - Return 1 if @s begins with @prefix, else 0.
 * @s: String to test. @prefix: Prefix to check against.
 */
int str_starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* ── Logging ─────────────────────────────────────────────────────────────── */

/**
 * log_set_level - Set the global minimum log level.
 * @level: Messages below @level are silently discarded by log_msg.
 * Thread safety: acquires g_log_mutex.
 */
void log_set_level(LogLevel level)
{
    pthread_mutex_lock(&g_log_mutex);
    g_log_level = level;
    pthread_mutex_unlock(&g_log_mutex);
}

/**
 * log_msg - Print "[LEVEL] HH:MM:SS message\n" to stderr.
 * @level: Severity level (LOG_DEBUG..LOG_ERROR).
 * @fmt:   printf-style format string; remaining args are format arguments.
 * Thread safety: holds g_log_mutex for the entire write. Uses early unlock
 * on level-filter check to minimise contention.
 */
void log_msg(LogLevel level, const char *fmt, ...)
{
    static const char * const LABELS[] = {"DEBUG", "INFO", "WARN", "ERROR"};
    time_t     now;
    struct tm  tm_buf;
    char       ts[16];
    va_list    ap;

    pthread_mutex_lock(&g_log_mutex);
    if (level < g_log_level) {
        pthread_mutex_unlock(&g_log_mutex);
        return;
    }
    now = time(NULL);
    localtime_r(&now, &tm_buf);
    strftime(ts, sizeof(ts), "%H:%M:%S", &tm_buf);
    fprintf(stderr, "[%s] %s ", LABELS[level], ts);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    pthread_mutex_unlock(&g_log_mutex);
}

/* ── Time helpers ────────────────────────────────────────────────────────── */

/**
 * get_timestamp_ms - Return wall-clock milliseconds since the Unix epoch.
 * Uses clock_gettime(CLOCK_REALTIME). Returns 0 on unexpected clock failure.
 */
uint64_t get_timestamp_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000ULL +
           (uint64_t)ts.tv_nsec / 1000000ULL;
}

/**
 * format_time - Format @t as "HH:MM:SS" into @out.
 * @t: time_t to format. @out: output buffer. @cap: buffer size.
 * Always NUL-terminates within @cap (strftime guarantees this).
 */
void format_time(time_t t, char *out, size_t cap)
{
    struct tm tm_buf;
    localtime_r(&t, &tm_buf);
    strftime(out, cap, "%H:%M:%S", &tm_buf);
}

/* ── Network helpers ─────────────────────────────────────────────────────── */

/* put_be32 / get_be32 — portable big-endian uint32 encode/decode. */
static void put_be32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)(v >> 24);
    b[1] = (uint8_t)(v >> 16);
    b[2] = (uint8_t)(v >>  8);
    b[3] = (uint8_t)(v);
}

static uint32_t get_be32(const uint8_t *b)
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16)
         | ((uint32_t)b[2] <<  8) |  (uint32_t)b[3];
}

/**
 * send_all - Write exactly @len bytes from @buf to file descriptor @fd.
 * Retries on EINTR and partial writes. Returns 0 on success, -1 on error.
 * Thread safety: caller must serialise concurrent writes to the same @fd.
 */
int send_all(int fd, const uint8_t *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, buf + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("[ERROR] send_all:write");
            return -1;
        }
        if (n == 0) return -1;  /* unexpected EOF */
        sent += (size_t)n;
    }
    return 0;
}

/**
 * recv_all - Read exactly @len bytes into @buf from file descriptor @fd.
 * Retries on EINTR. Returns 0 on success, -1 on error or clean EOF.
 */
int recv_all(int fd, uint8_t *buf, size_t len)
{
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, buf + got, len - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("[ERROR] recv_all:read");
            return -1;
        }
        if (n == 0) return -1;  /* peer closed connection */
        got += (size_t)n;
    }
    return 0;
}

/**
 * send_message - Frame and send one wire-protocol message.
 * Wire format: [4B big-endian payload_len][1B msg_type][payload bytes].
 * @fd: Socket fd. @msg_type: MSG_* constant. @json_payload: JSON text.
 * Returns 0 on success, -1 on any write failure.
 * Thread safety: caller must serialise concurrent calls on the same @fd.
 */
int send_message(int fd, uint8_t msg_type, const char *json_payload)
{
    uint8_t  hdr[5];
    uint32_t plen = (uint32_t)strlen(json_payload);

    put_be32(hdr, plen);
    hdr[4] = msg_type;

    if (send_all(fd, hdr, 5) != 0) return -1;
    if (plen > 0 &&
        send_all(fd, (const uint8_t *)json_payload, (size_t)plen) != 0)
        return -1;
    return 0;
}

/**
 * recv_message - Receive one wire-protocol message from @fd.
 * @fd:           Socket. @msg_type_out: receives the MSG_* byte.
 * @payload_out:  Buffer for JSON payload. @payload_cap: buffer size.
 * Returns payload byte count on success, -1 on error. On truncation the
 * excess bytes are drained from the socket, payload is NUL-terminated, and
 * -1 is returned so the caller knows the message was incomplete.
 */
ssize_t recv_message(int fd, uint8_t *msg_type_out,
                     char *payload_out, size_t payload_cap)
{
    uint8_t  hdr[5];
    uint32_t plen;
    size_t   to_read;

    if (recv_all(fd, hdr, 5) != 0) return -1;
    plen          = get_be32(hdr);
    *msg_type_out = hdr[4];

    if (plen == 0) {
        if (payload_cap > 0) payload_out[0] = '\0';
        return 0;
    }

    to_read = (plen < (uint32_t)payload_cap)
              ? (size_t)plen : payload_cap - 1;

    if (recv_all(fd, (uint8_t *)payload_out, to_read) != 0) return -1;
    payload_out[to_read] = '\0';

    /* drain leftover bytes we couldn't fit, then signal truncation */
    if ((size_t)plen > to_read) {
        uint8_t sink[256];
        size_t  left = (size_t)plen - to_read;
        while (left > 0) {
            size_t  chunk = left < sizeof(sink) ? left : sizeof(sink);
            if (recv_all(fd, sink, chunk) != 0) return -1;
            left -= chunk;
        }
        return -1;
    }
    return (ssize_t)to_read;
}
