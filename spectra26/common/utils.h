/* utils.h — Shared utility function declarations: hex encoding/decoding,
 *           safe string ops, structured logging, time helpers, and the
 *           wire-protocol framing layer (send_message / recv_message).
 *           Used by both server and client. See CLAUDE.md Section 5 & 10. */

#ifndef UTILS_H
#define UTILS_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <sys/types.h>    /* ssize_t */

/* ── Logging ─────────────────────────────────────────────────────────────── */

typedef enum {
    LOG_DEBUG = 0,
    LOG_INFO  = 1,
    LOG_WARN  = 2,
    LOG_ERROR = 3
} LogLevel;

/**
 * log_set_level - Set the minimum severity printed by log_msg.
 * @level: Messages below this level are silently discarded.
 * Thread safety: acquires internal mutex.
 */
void log_set_level(LogLevel level);

/**
 * log_msg - Print a timestamped log line to stderr.
 * @level: Severity. @fmt: printf-style format string.
 * Output format: "[LEVEL] HH:MM:SS <message>\n"
 * Thread safety: acquires internal mutex for the entire write.
 */
void log_msg(LogLevel level, const char *fmt, ...);

/* ── Hex encoding ────────────────────────────────────────────────────────── */

/**
 * hex_encode - Encode @len raw bytes from @in into lowercase hex in @out.
 * @in: Input bytes. @len: byte count.
 * @out: Destination buffer (needs at least len*2+1 bytes). @out_cap: size.
 * Always NUL-terminates within @out_cap. Silently truncates if @out_cap
 * is too small.
 */
void hex_encode(const uint8_t *in, size_t len, char *out, size_t out_cap);

/**
 * hex_decode - Decode a lowercase or uppercase hex string into bytes.
 * @hex:     NUL-terminated hex string. Must have an even number of chars.
 * @out:     Destination byte buffer. @out_cap: size of @out.
 * @out_len: Set to the number of bytes written on success.
 * Returns 0 on success, -1 if @hex contains non-hex chars, is odd-length,
 * or the decoded output would exceed @out_cap.
 */
int hex_decode(const char *hex, uint8_t *out, size_t out_cap,
               size_t *out_len);

/* ── Safe string helpers ─────────────────────────────────────────────────── */

/**
 * safe_strncpy - Copy @src into @dst, always NUL-terminating within @dst_cap.
 * @dst: Destination buffer. @src: Source string. @dst_cap: size of @dst.
 * Returns @dst. Silently truncates if @src is longer than @dst_cap - 1.
 * No-op if @dst_cap == 0.
 */
char *safe_strncpy(char *dst, const char *src, size_t dst_cap);

/**
 * str_trim - Trim leading and trailing ASCII whitespace from @s in-place.
 * @s: NUL-terminated mutable string. Modifies @s directly.
 */
void str_trim(char *s);

/**
 * str_starts_with - Test whether @s begins with @prefix.
 * Returns 1 if yes, 0 if no.
 */
int str_starts_with(const char *s, const char *prefix);

/* ── Time helpers ────────────────────────────────────────────────────────── */

/**
 * get_timestamp_ms - Return milliseconds since the Unix epoch (wall clock).
 * Uses CLOCK_REALTIME. Returns 0 on clock failure (should not occur).
 */
uint64_t get_timestamp_ms(void);

/**
 * format_time - Format @t as "HH:MM:SS" into @out.
 * @t: time_t value to format. @out: output buffer. @cap: buffer size.
 * Always NUL-terminates within @cap.
 */
void format_time(time_t t, char *out, size_t cap);

/* ── Network wire-protocol helpers ───────────────────────────────────────── */
/*
 * Wire format (CLAUDE.md Section 5):
 *   [4-byte big-endian payload_len][1-byte msg_type][payload (JSON UTF-8)]
 */

/**
 * send_all - Write exactly @len bytes from @buf to socket @fd.
 * Loops on partial writes. Returns 0 on success, -1 on write error.
 * Thread safety: caller must serialise concurrent writes to the same @fd.
 */
int send_all(int fd, const uint8_t *buf, size_t len);

/**
 * recv_all - Read exactly @len bytes from socket @fd into @buf.
 * Loops on partial reads. Returns 0 on success, -1 on error or EOF.
 */
int recv_all(int fd, uint8_t *buf, size_t len);

/**
 * send_message - Frame and send a single protocol message.
 * @fd:           Connected socket file descriptor.
 * @msg_type:     One of the MSG_* constants from protocol.h.
 * @json_payload: NUL-terminated JSON text to send as the payload.
 * Returns 0 on success, -1 on any send failure.
 * Thread safety: caller must serialise concurrent calls on the same @fd.
 */
int send_message(int fd, uint8_t msg_type, const char *json_payload);

/**
 * recv_message - Receive one protocol message from @fd.
 * @fd:            Connected socket file descriptor.
 * @msg_type_out:  Set to the MSG_* byte from the received frame header.
 * @payload_out:   Buffer into which the JSON payload is copied.
 * @payload_cap:   Size of @payload_out in bytes.
 *
 * Returns the number of payload bytes placed in @payload_out on success.
 * Returns -1 on read error, EOF, or if the payload exceeds @payload_cap
 * (excess bytes are drained from the socket before returning -1).
 * @payload_out is always NUL-terminated within @payload_cap on success.
 */
ssize_t recv_message(int fd, uint8_t *msg_type_out,
                     char *payload_out, size_t payload_cap);

#endif /* UTILS_H */
