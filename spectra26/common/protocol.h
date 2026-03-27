/* protocol.h — Wire-protocol message-type constants and the EditOp struct.
 *              Wire frame: [4-byte big-endian payload_len][1-byte msg_type]
 *              [JSON or binary payload].
 *              Shared by server and client. See CLAUDE.md Section 5. */

#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

/* ── Message type bytes ──────────────────────────────────────────────────── */
#define MSG_AUTH_REQ         0x01u  /* client → server: login request        */
#define MSG_AUTH_ACK         0x02u  /* server → client: login success        */
#define MSG_AUTH_DENY        0x03u  /* server → client: login failure        */
#define MSG_EDIT_OP          0x10u  /* bidirectional: INSERT/DELETE/FORMAT   */
#define MSG_SYNC_STATE       0x20u  /* server → client: full doc snapshot    */
#define MSG_PRESENCE_BCAST   0x30u  /* server → all: cursor/user positions   */
#define MSG_LOCK_REQ         0x40u  /* client → server: request section lock */
#define MSG_LOCK_ACK         0x41u  /* server → client: lock granted         */
#define MSG_LOCK_DENY        0x42u  /* server → client: lock denied          */
#define MSG_CHAT             0x50u  /* bidirectional: chat message           */
#define MSG_RECONNECT_REQ    0x60u  /* client → server: reconnect + sync     */
#define MSG_RECONNECT_ACK    0x61u  /* server → client: missed ops replay    */
#define MSG_MERGE_COMMIT     0x62u  /* client → server: resolved merge text  */
#define MSG_ERROR            0xFFu  /* server → client: error response       */

/* ── Edit operation types ────────────────────────────────────────────────── */
#define EDIT_INSERT  0   /* insert text at pos                               */
#define EDIT_DELETE  1   /* delete text_len bytes starting at pos            */
#define EDIT_FORMAT  2   /* apply formatting tag at pos                      */

/* ── Cursor / presence state ────────────────────────────────────────────── */
typedef struct {
    char   username[64];
    int    color_id;     /* 1-8, assigned at login                          */
    size_t cursor_pos;   /* logical byte offset in the document             */
    int    cursor_line;  /* display line (0-based)                          */
    int    cursor_col;   /* display column (0-based)                        */
} CursorState;

/* ── Additional message types ────────────────────────────────────────────── */
#define MSG_CURSOR_UPDATE    0x31u  /* client → server: cursor byte offset   */
#define MSG_LOCK_RELEASE     0x43u  /* client → server: release lock         */
#define MSG_AI_COMPLETE_REQ  0xA0u  /* client → server: AI prompt request    */
#define MSG_AI_COMPLETE_RES  0xA1u  /* server → client: AI completion text   */
#define MSG_CHAT_BCAST       0x51u  /* server → all:    chat message         */
#define MSG_PING             0x70u  /* client → server: keepalive ping       */
#define MSG_PONG             0x71u  /* server → client: keepalive pong       */

/* ── Version history messages ────────────────────────────────────────────── */
#define MSG_VERSION_SAVE     0x50u  /* client → server: save version         */
#define MSG_VERSION_LIST     0x51u  /* client → server: list versions        */
#define MSG_VERSION_LIST_R   0x52u  /* server → client: version list reply   */
#define MSG_VERSION_REVERT   0x53u  /* client → server: revert to version    */

/* ── Code execution messages ─────────────────────────────────────────────── */
#define MSG_EXEC_REQ         0x80u  /* client → server: execute code block   */
#define MSG_EXEC_RESULT      0x81u  /* server → client: execution result     */

/* ── Media upload messages ───────────────────────────────────────────────── */
#define MSG_MEDIA_UPLOAD     0x90u  /* client → server: upload media file    */
#define MSG_MEDIA_READY      0x91u  /* server → client: media stored path    */

/* ── EditOp — one collaborative editing operation ────────────────────────── */
typedef struct {
    int      type;           /* EDIT_INSERT, EDIT_DELETE, or EDIT_FORMAT     */
    size_t   pos;            /* logical byte offset in the document           */
    char     text[512];      /* inserted/format text (INSERT/FORMAT ops)      */
    size_t   text_len;       /* bytes to delete (DELETE) or insert length     */
    uint64_t lamport_ts;     /* Lamport timestamp; 0 = unassigned by client   */
    char     token[65];      /* 64-char hex session token of the author       */
    char     username[64];   /* username resolved from token by server        */
} EditOp;

#endif /* PROTOCOL_H */
