# CLAUDE.md — SPECTRA'26 Promptathon
# Collaborative Rich Text Editor in C

---

## 0. READ THIS FIRST — RULES FOR EVERY CLAUDE SESSION

You are the **primary engineer** on this project. Your job is to write
correct, working, well-structured C code that satisfies every requirement
in the SPECTRA'26 problem statement. This file is the single source of
truth for all decisions — architecture, libraries, protocols, coding
standards, and feature scope.

### Non-Negotiable Rules
- **Language: C only.** C99 standard. No C++, no Python, no shell scripts
  as substitutes for C logic.
- **Never hallucinate.** If you are unsure about a libc, POSIX, ncurses,
  or libcurl function signature — say so explicitly. Do not invent
  function names or parameters.
- **Never stub features.** Every function must be implemented. Placeholder
  `// TODO` bodies are forbidden unless explicitly asked for a skeleton.
- **Never ignore error returns.** Every `malloc`, `socket`, `pthread`,
  `fopen`, `send`, `recv` call must have its return value checked.
- **Never use unsafe functions:** `gets()`, `strcpy()`, `sprintf()`,
  `strcat()` without bounds. Use `fgets()`, `strncpy()`, `snprintf()`,
  `strncat()` instead.
- **Always ask before picking between two valid approaches.** Do not
  choose arbitrarily — present the trade-offs and wait for a decision.
- When a deliberate simplification is made for competition scope, mark it
  exactly like this in the code: `/* SIMPLIFICATION: reason here */`

---

## 1. Project Goal

Build a **terminal-based collaborative rich text editor** where multiple
users can edit the same document simultaneously in real time, with access
control, live user presence, conflict handling, offline support, and
document statistics. All implemented in C, running on Linux.

This is the SPECTRA'26 Promptathon winning submission. Every mandatory
feature must be fully implemented. Every recommended feature must be
attempted and demoed.

---

## 2. Full Feature Checklist

### MANDATORY — All 7 Must Be Implemented

---

#### M1 — Rich Text Editor
- Terminal UI using `ncurses`.
- Supported formatting: **bold**, *italic*, underline, headings H1/H2/H3,
  bullet lists, numbered lists, inline code.
- Formatting stored as lightweight markup tags inside the document buffer,
  rendered visually via ncurses `attron`/`attroff` and `COLOR_PAIR`.
- Keyboard shortcuts:
  - `Ctrl+B` → bold toggle
  - `Ctrl+I` → italic toggle
  - `Ctrl+U` → underline toggle
  - `Ctrl+1/2/3` → Heading level 1/2/3
  - `Ctrl+L` → bullet list
  - `Ctrl+N` → numbered list
  - `Ctrl+K` → inline code
- Cursor navigation: arrow keys, `Home`, `End`, `PgUp`, `PgDn`.
- Text selection: `Shift+Arrow` keys.
- Clipboard: `Ctrl+C` copy, `Ctrl+X` cut, `Ctrl+V` paste (in-process only).
- Scrollable viewport — document can be longer than terminal height.
- Line wrapping at terminal width.

---

#### M2 — Real-Time Collaboration
- Central TCP server handles all connected clients.
- Server is multi-threaded: one `pthread_t` per client connection.
- Clients send **operation diffs** (not full snapshots) to the server.
- Server applies the operation to the master document, then **broadcasts**
  the confirmed operation to all other connected clients.
- Each client applies received operations to its local document copy
  immediately.
- Operation types: `INSERT`, `DELETE`, `FORMAT`, `CURSOR_MOVE`.
- All operations carry a **Lamport logical timestamp** for total ordering.
- Server is authoritative — client never applies its own op locally until
  the server echoes it back (server-authoritative model).

---

#### M3 — Authorization Control
- Users must authenticate before any document access.
- Auth flow: client sends `{username, password_hash}` to server.
  Server validates against `server/data/users.db` (flat file:
  `username:sha256_hex:role` one per line).
- Server generates a **session token** on successful login: 32 random
  bytes from `/dev/urandom`, encoded as 64-character hex string.
- Every subsequent message from client must carry this token in the
  payload. Server rejects messages with invalid/missing token immediately
  with `MSG_AUTH_DENY`.
- Two permission levels:
  - `ROLE_READER` — can view document, see cursors, use chat. Cannot edit.
  - `ROLE_EDITOR` — full read/write access.
- Passwords stored as SHA-256 hash only. Use `openssl/sha.h` from libssl.
- Token expires after 1 hour of inactivity (server tracks last active ts).

---

#### M4 — Live User Presence
- Every client sends its **cursor position** `{line, col}` to the server
  after every cursor movement (debounced — max one update per 50ms).
- Server broadcasts all cursor positions to all connected clients via
  `MSG_PRESENCE_BCAST`.
- Each connected user assigned a unique ncurses `COLOR_PAIR` on connect
  (up to 8 simultaneous users with distinct colors; cycle after 8).
- Remote cursors rendered as a colored block `|` at their position.
- Remote text selections rendered as colored highlight over the range.
- **Presence panel** on the right side of the screen (fixed 20-char wide)
  lists: color swatch, username, role, cursor position for every online user.
- When a user disconnects, their cursor and presence entry disappear
  immediately.

---

#### M5 — Conflict Handling
- Document divided into **paragraph-level sections** (each `\n`-terminated
  block is one section, identified by sequential `section_id`).
- Each section has a `pthread_mutex_t` on the server.
- When a client's cursor enters a paragraph, client sends
  `MSG_LOCK_REQ {section_id}`.
- Server responds:
  - `MSG_LOCK_ACK` if section is free — lock granted to this user.
  - `MSG_LOCK_DENY {owner_username}` if another user holds it.
- On `MSG_LOCK_DENY`: client shows non-blocking warning in status bar:
  `[Section locked by username — cannot edit]`. The keystroke is dropped.
- Lock auto-released by server after **5 seconds of inactivity** in the
  section (server lock_timeout_thread checks every 1 second).
- Lock explicitly released when cursor leaves the paragraph
  (`MSG_LOCK_RELEASE {section_id}`).
- Currently locked sections shown in presence panel with `[🔒 username]`.

---

#### M6 — Offline Editing and Merge Handling
- Client detects disconnection via failed `send()`/`recv()` returning
  -1/0, or missing `MSG_PONG` response after 3 consecutive `MSG_PING`.
- On disconnect: client enters **OFFLINE MODE**.
  Status bar shows: `[OFFLINE — edits buffered locally]`
- All edits made offline are appended to a local binary operation log:
  `~/.spectra26/offline_{doc_id}.log`
  Each entry: `{lamport_ts, op_type, pos, text_len, text[]}`
- On reconnect: client sends `MSG_RECONNECT_REQ {token, last_lamport_ts}`.
- Server replies with `MSG_RECONNECT_ACK` containing all operations that
  occurred server-side since `last_lamport_ts` (the missed ops).
- Client applies the missed server ops first (to bring local state current),
  then replays buffered offline ops on top (rebase strategy).
- **Merge conflict detection**: if a server op and an offline op both
  modified the same paragraph (same `section_id`), a conflict is flagged.
- Conflict resolution UI: ncurses split-pane showing local version (left)
  vs server version (right). User presses `L` to keep local, `S` to keep
  server, `E` to manually edit a merged result.
- After resolution, final result sent as `MSG_MERGE_COMMIT`.
- Offline log is deleted after successful merge commit.

---

#### M7 — Status Bar with Statistics
- Permanent bottom bar in ncurses (last 2 rows of terminal), updated live.
- Row 1 (statistics):
  `Words: NNN  Chars: NNN  Lines: NNN  Ln NNN, Col NNN`
- Row 2 (status):
  `[DOC: docname]  [Users: N]  [ONLINE/OFFLINE/RECONNECTING]`
  `[EDITOR/READER]  [Saved: HH:MM:SS]  [Section: Free/Locked by X]`
- Word count: count space-separated tokens excluding markup tags.
- Character count: raw characters excluding markup tags.
- All counts recomputed on every document change (efficient: delta-update,
  not full recount).

---

### RECOMMENDED — All 5 Must Be Attempted

---

#### R1 — AI Completions (Claude API)
- Triggered by `Ctrl+Space` inside the editor.
- Client sends `MSG_AI_COMPLETE_REQ` with the 500 chars before the cursor.
- Server makes a non-blocking POST to Claude API via `libcurl`:
  - URL: `https://api.anthropic.com/v1/messages`
  - Model: `claude-sonnet-4-20250514`
  - Max tokens: 100
  - System: `"You are a writing assistant. Complete the given text
    naturally and concisely. Return only the completion, no explanation."`
  - The 500-char context is the user message.
- API call runs on a dedicated `ai_worker_thread` (pool of 4).
- Server sends `MSG_AI_COMPLETE_RES {completion_text}` to the requesting
  client only.
- Client renders completion as **ghost text** (ncurses `A_DIM`) after cursor.
- `Tab` accepts the ghost text (inserts it as a normal edit op).
- `Esc` or any other key dismisses it.
- API key loaded from `config/api_keys.conf` at server startup.
- If API call fails (network, timeout, quota), silently discard — do not
  crash or block the editor.

---

#### R2 — Version History
- Server auto-saves a full document snapshot every 5 minutes.
- User manually saves with `Ctrl+S` — prompts for optional label
  (max 40 chars), then sends `MSG_VERSION_SAVE {label}`.
- Snapshots stored in `server/data/versions/{doc_id}/` as:
  `{lamport_ts}_{label_or_auto}.snap` — raw serialized PieceTable bytes.
- `Ctrl+H` opens the **Version History Panel** (ncurses overlay):
  - Lists all saved versions: index, timestamp, label, byte size.
  - Arrow keys to navigate the list.
  - `Enter` to preview selected version in a read-only right-side pane.
  - `R` to revert (confirmation: `Are you sure? [y/N]`).
  - `Esc` to close panel.
- Revert sends `MSG_VERSION_REVERT {version_id}` to server.
- Server loads the snapshot, replaces master document, broadcasts
  `MSG_SYNC_STATE` to all clients.
- Maximum 50 versions stored per document. Oldest auto-save deleted on
  overflow (named saves are never auto-deleted).

---

#### R3 — Chat Functionality
- `Ctrl+T` toggles the **Chat Panel** (right side, 30 chars wide, below
  presence panel).
- Two chat modes toggled with `Ctrl+A` inside the chat panel:
  - **User Chat**: message sent to all connected users via server broadcast.
  - **AI Chat**: message sent to Claude API with the full document as
    context. Response appears as `[AI]: response` in chat.
- Chat input: single-line text entry at bottom of chat panel.
- `Enter` sends message.
- Chat history: last 100 messages in memory, scrollable with `PgUp`/`PgDn`.
- Message format: `[HH:MM] username: message text`
- AI chat system prompt: `"You are a helpful assistant. The following is
  the document being edited: {doc_text}. Answer the user's question
  about it."`
- Chat messages are not persisted after server restart.

---

#### R4 — Executable Code Blocks
- In the editor, a fenced code block is delimited by a line starting with
  ` ```lang ` and ending with ` ``` ` (e.g., ` ```c `, ` ```sh `).
- Code blocks rendered with syntax-appropriate color in ncurses
  (keywords in one color, strings in another — basic tokenizer only).
- `Ctrl+R` while cursor is inside a code block sends `MSG_EXEC_REQ`:
  `{token, language, code_text}` to server.
- Server execution in `exec.c`:
  1. Write code to a temp file in `/tmp/spectra_{pid}/`.
  2. `fork()` a child process.
  3. In child: `setrlimit(RLIMIT_CPU, 2s)`, `setrlimit(RLIMIT_AS, 64MB)`,
     redirect stdout/stderr to a pipe, then `execvp()` the compiler/shell.
     - For C: compile with `gcc -o /tmp/out /tmp/code.c`, then run `/tmp/out`.
     - For sh: `/bin/sh /tmp/code.sh`.
  4. Parent reads pipe output with 2-second timeout. If child not done,
     `kill(child_pid, SIGKILL)`.
  5. Capture up to 4096 bytes of output.
- Server sends `MSG_EXEC_RESULT {stdout, stderr, exit_code}` back to client.
- Output displayed in a collapsible result pane below the code block.
- Supported languages: `c`, `sh`. Others show:
  `[Language 'X' not supported for execution]`.

---

#### R5 — Multimedia Support
- `Ctrl+M` opens media insert prompt: `Insert media file path: _`
- User types a local file path. Client reads the file and sends it to
  server via `MSG_MEDIA_UPLOAD {filename, mime_type, byte_len, data}`.
- Server stores in `server/data/media/{doc_id}/{filename}`.
- Server replies `MSG_MEDIA_READY {server_path}`.
- Document stores a media tag inline at cursor position:
  `<media src="{server_path}" type="{image|video}" name="{filename}"/>`
- In editor, media tags rendered as:
  - Images: attempt libsixel inline rendering. If terminal lacks sixel
    support, show `[📷 IMAGE: filename.png]` placeholder in distinct color.
  - Videos: always show `[🎬 VIDEO: filename.mp4 — Ctrl+P to play]`.
- `Ctrl+P` with cursor on a video tag: client spawns `mpv` or `ffplay` as
  a detached subprocess (`fork()` + `execvp()`, parent does not wait).
- Supported image types: `.png`, `.jpg`, `.jpeg`, `.gif`, `.bmp`.
- Supported video types: `.mp4`, `.mkv`, `.avi`, `.webm`.
- Max upload size: 50MB per file.

---

## 3. System Architecture

```
┌──────────────────────────────────────────────────────────────────┐
│                        SERVER (server/main.c)                    │
│                                                                  │
│  ┌─────────────┐  ┌──────────────┐  ┌───────────────────────┐   │
│  │ auth.c       │  │ document.c   │  │ locks.c               │   │
│  │ - login      │  │ - PieceTable │  │ - section mutexes     │   │
│  │ - tokens     │  │ - apply_op   │  │ - timeout eviction    │   │
│  │ - roles      │  │ - lamport    │  └───────────────────────┘   │
│  └─────────────┘  └──────────────┘                               │
│                                                                  │
│  ┌─────────────┐  ┌──────────────┐  ┌───────────────────────┐   │
│  │ network.c    │  │ version.c    │  │ ai.c                  │   │
│  │ - accept     │  │ - snapshots  │  │ - libcurl POST        │   │
│  │ - per-client │  │ - revert     │  │ - worker thread pool  │   │
│  │   pthread    │  └──────────────┘  └───────────────────────┘   │
│  └─────────────┘                                                 │
│                                                                  │
│  ┌─────────────┐  ┌──────────────┐                              │
│  │ exec.c       │  │ media.c      │                              │
│  │ - fork/exec  │  │ - store/serve│                              │
│  │ - rlimit     │  └──────────────┘                              │
│  └─────────────┘                                                 │
└──────────────────────────────────────────────────────────────────┘
         ▲ TCP (POSIX sockets)          ▲ TCP (POSIX sockets)
         │                              │
┌────────┴──────────┐        ┌──────────┴──────────┐
│   CLIENT A         │        │   CLIENT B           │
│                    │        │                      │
│  editor.c          │        │  editor.c            │
│  render.c          │        │  render.c            │
│  presence.c        │        │  presence.c          │
│  chat.c            │        │  chat.c              │
│  offline.c         │        │  offline.c           │
│  version_ui.c      │        │  version_ui.c        │
│  net_client.c      │        │  net_client.c        │
└────────────────────┘        └──────────────────────┘
```

---

## 4. Document Data Structure — Piece Table (Mandatory)

Do not use `char*`, `char[]`, linked-list-of-chars, or gap buffer.
The document is a **Piece Table**. This decision is final.

```c
/* Source buffer IDs */
#define PT_SOURCE_ORIGINAL  0
#define PT_SOURCE_ADD       1

/* Raw buffers */
typedef struct {
    char   *data;
    size_t  len;
    size_t  cap;
} RawBuffer;

/* One piece: a span within a source buffer */
typedef struct Piece {
    int          source;     /* PT_SOURCE_ORIGINAL or PT_SOURCE_ADD */
    size_t       start;      /* byte offset in source buffer */
    size_t       len;        /* byte count of this span */
    struct Piece *prev;
    struct Piece *next;
} Piece;

/* The Piece Table */
typedef struct {
    RawBuffer        original;      /* immutable after initial load */
    RawBuffer        add;           /* append-only */
    Piece           *head;          /* sentinel head of doubly-linked list */
    Piece           *tail;          /* sentinel tail */
    size_t           total_len;     /* total logical document length */
    uint64_t         lamport_ts;    /* current Lamport clock value */
    pthread_rwlock_t rwlock;        /* many readers OK, one writer at a time */
} PieceTable;
```

Required PieceTable functions (implement all of these):
```c
int      pt_init(PieceTable *pt);
void     pt_destroy(PieceTable *pt);
int      pt_insert(PieceTable *pt, size_t pos, const char *text, size_t len);
int      pt_delete(PieceTable *pt, size_t pos, size_t len);
ssize_t  pt_render(PieceTable *pt, char *out, size_t out_cap);
int      pt_serialize(PieceTable *pt, uint8_t **out, size_t *out_len);
int      pt_deserialize(const uint8_t *data, size_t len, PieceTable *pt);
size_t   pt_word_count(PieceTable *pt);
size_t   pt_char_count(PieceTable *pt);
size_t   pt_line_count(PieceTable *pt);
```

---

## 5. Network Protocol — Wire Format

```
┌──────────────┬─────────────┬────────────────────────┐
│  4 bytes      │  1 byte     │  N bytes               │
│  payload_len  │  msg_type   │  payload (JSON UTF-8)  │
│  (big-endian) │  (uint8_t)  │                        │
└──────────────┴─────────────┴────────────────────────┘
```

### Message Type Codes

```c
/* Authentication */
#define MSG_AUTH_REQ        0x01
#define MSG_AUTH_ACK        0x02
#define MSG_AUTH_DENY       0x03

/* Document editing */
#define MSG_EDIT_OP         0x10
#define MSG_CURSOR_UPDATE   0x11
#define MSG_PRESENCE_BCAST  0x12

/* Conflict / locking */
#define MSG_LOCK_REQ        0x20
#define MSG_LOCK_ACK        0x21
#define MSG_LOCK_DENY       0x22
#define MSG_LOCK_RELEASE    0x23

/* Sync */
#define MSG_SYNC_REQ        0x30
#define MSG_SYNC_STATE      0x31

/* Offline / reconnect */
#define MSG_RECONNECT_REQ   0x40
#define MSG_RECONNECT_ACK   0x41
#define MSG_MERGE_COMMIT    0x42

/* Version history */
#define MSG_VERSION_SAVE    0x50
#define MSG_VERSION_LIST    0x51
#define MSG_VERSION_LIST_R  0x52
#define MSG_VERSION_REVERT  0x53

/* Chat */
#define MSG_CHAT_SEND       0x60
#define MSG_CHAT_BCAST      0x61

/* AI completions */
#define MSG_AI_COMPLETE_REQ 0x70
#define MSG_AI_COMPLETE_RES 0x71

/* Code execution */
#define MSG_EXEC_REQ        0x80
#define MSG_EXEC_RESULT     0x81

/* Media */
#define MSG_MEDIA_UPLOAD    0x90
#define MSG_MEDIA_READY     0x91

/* Keepalive */
#define MSG_PING            0xF0
#define MSG_PONG            0xF1
#define MSG_ERROR           0xFF
```

### Key JSON Payload Schemas

**MSG_AUTH_REQ**
```json
{ "username": "alice", "password_hash": "sha256hex", "doc_id": "doc1" }
```
**MSG_AUTH_ACK**
```json
{ "token": "64hexchars", "role": "EDITOR", "color_id": 2 }
```
**MSG_EDIT_OP**
```json
{
  "token": "...",
  "lamport_ts": 42,
  "op_type": "INSERT",
  "pos": 150,
  "text": "hello world",
  "format_tag": null,
  "section_id": 7
}
```
`op_type` values: `"INSERT"`, `"DELETE"`, `"FORMAT"`, `"CURSOR_MOVE"`

**MSG_CURSOR_UPDATE**
```json
{ "token": "...", "line": 5, "col": 12, "sel_start": -1, "sel_end": -1 }
```
`sel_start`/`sel_end` = -1 means no selection active.

**MSG_LOCK_DENY**
```json
{ "section_id": 7, "owner_username": "bob" }
```

**MSG_RECONNECT_REQ**
```json
{ "token": "...", "doc_id": "doc1", "last_lamport_ts": 199 }
```

**MSG_RECONNECT_ACK**
```json
{ "missed_ops": [ { ...op... }, { ...op... } ] }
```

**MSG_AI_COMPLETE_REQ**
```json
{ "token": "...", "context": "last 500 chars of document before cursor" }
```

**MSG_EXEC_REQ**
```json
{ "token": "...", "language": "c", "code": "int main(){...}" }
```

**MSG_EXEC_RESULT**
```json
{ "stdout": "Hello World\n", "stderr": "", "exit_code": 0, "timed_out": false }
```

---

## 6. File and Directory Structure

```
spectra26/
├── CLAUDE.md                        ← This file. Single source of truth.
├── Makefile
├── README.md
├── .gitignore                       ← Must include: config/api_keys.conf
│
├── common/
│   ├── protocol.h                   ← All MSG_ defines, shared structs
│   ├── piece_table.h / piece_table.c ← Piece Table (used by both sides)
│   ├── lamport.h / lamport.c        ← Lamport clock functions
│   ├── json.h / json.c              ← Minimal flat-object JSON (no lib)
│   └── utils.h / utils.c           ← Hex encoding, logging, safe string ops
│
├── server/
│   ├── main.c                       ← Entry point, config load, thread start
│   ├── auth.h / auth.c              ← Login, token gen, role check, expiry
│   ├── document.h / document.c      ← Master PieceTable, apply_op, section map
│   ├── network.h / network.c        ← TCP accept loop, per-client pthread
│   ├── locks.h / locks.c            ← Section lock map, timeout eviction thread
│   ├── version.h / version.c        ← Snapshot save/load/list/revert
│   ├── ai.h / ai.c                  ← libcurl → Claude API, worker pool
│   ├── exec.h / exec.c              ← fork/execvp sandbox, rlimit, pipe
│   ├── media.h / media.c            ← Upload receive, file store, serve
│   └── data/
│       ├── users.db                 ← username:sha256:role (one per line)
│       ├── versions/                ← Subdirs per doc_id
│       └── media/                   ← Subdirs per doc_id
│
├── client/
│   ├── main.c                       ← Entry point, args, connect, auth
│   ├── editor.h / editor.c          ← ncurses layout, main input loop
│   ├── render.h / render.c          ← Markup tag → ncurses attr rendering
│   ├── presence.h / presence.c      ← Remote cursor draw, user panel
│   ├── chat.h / chat.c              ← Chat panel, AI chat mode
│   ├── offline.h / offline.c        ← Offline log, reconnect, merge UI
│   ├── version_ui.h / version_ui.c  ← Version history panel overlay
│   └── net_client.h / net_client.c  ← TCP connect, recv thread, ping thread
│
└── config/
    ├── server.conf                  ← port, max_clients, doc_dir, log_level
    └── api_keys.conf                ← ANTHROPIC_API_KEY=... (gitignored)
```

---

## 7. Threading Model

### Server Threads
| Thread | Count | Purpose |
|---|---|---|
| `main` | 1 | `accept()` loop, spawns client threads |
| `client_thread` | 1 per client | Handles all send/recv for one client |
| `lock_timeout_thread` | 1 | Wakes every 1s, expires stale locks |
| `ai_worker_thread` | 4 (pool) | Handles async Claude API HTTP calls |
| `autosave_thread` | 1 | Auto-saves version snapshot every 5 min |

### Client Threads
| Thread | Count | Purpose |
|---|---|---|
| `main` (UI thread) | 1 | ncurses input loop + rendering |
| `recv_thread` | 1 | Blocking `recv()`, pushes to op queue |
| `ping_thread` | 1 | Sends `MSG_PING` every 15s, detects disconnect |

### Synchronization Rules
- Master `PieceTable` on server: `pthread_rwlock_t` (many readers, one writer).
- Section lock map: `pthread_mutex_t locks_map_mutex` around the map itself.
- Each section's individual lock: `pthread_mutex_t section_mutex[MAX_SECTIONS]`.
- Client op queue: `pthread_mutex_t queue_mutex` + `pthread_cond_t queue_cond`.
- No global mutable state without its own mutex. No exceptions.

---

## 8. Makefile

```makefile
CC       = gcc
CFLAGS   = -std=c99 -Wall -Wextra -Wpedantic -g \
           -D_POSIX_C_SOURCE=200809L \
           -D_XOPEN_SOURCE=700

LDFLAGS_SERVER = -lpthread -lssl -lcrypto -lcurl -lncurses
LDFLAGS_CLIENT = -lpthread -lncurses -lsixel

COMMON_SRC = common/piece_table.c common/lamport.c \
             common/json.c common/utils.c

SERVER_SRC = server/main.c server/auth.c server/document.c \
             server/network.c server/locks.c server/version.c \
             server/ai.c server/exec.c server/media.c \
             $(COMMON_SRC)

CLIENT_SRC = client/main.c client/editor.c client/render.c \
             client/presence.c client/chat.c client/offline.c \
             client/version_ui.c client/net_client.c \
             $(COMMON_SRC)

all: server client

server: $(SERVER_SRC)
	$(CC) $(CFLAGS) -o server/spectra_server $(SERVER_SRC) $(LDFLAGS_SERVER)

client: $(CLIENT_SRC)
	$(CC) $(CFLAGS) -o client/spectra_client $(CLIENT_SRC) $(LDFLAGS_CLIENT)

clean:
	rm -f server/spectra_server client/spectra_client

valgrind-server:
	valgrind --leak-check=full --track-origins=yes \
	  ./server/spectra_server --port 8080 --doc demo

.PHONY: all server client clean valgrind-server
```

---

## 9. Build Dependencies (Ubuntu/Debian)

```bash
sudo apt-get install -y \
    gcc \
    make \
    libncurses5-dev \
    libssl-dev \
    libcurl4-openssl-dev \
    libsixel-dev \
    valgrind \
    gcc \
    mpv
```

---

## 10. Coding Standards — Strictly Enforced

### Function Header (every single function, no exceptions)
```c
/**
 * pt_insert - Insert text into the piece table at a given position.
 *
 * @pt:   Pointer to the PieceTable. Must not be NULL.
 * @pos:  Zero-based logical character offset at which to insert.
 * @text: Bytes to insert. Must not be NULL.
 * @len:  Number of bytes to insert from @text.
 *
 * Returns 0 on success, -1 on allocation failure.
 *
 * Thread safety: Acquires pt->rwlock as writer. Do not call
 * while already holding this lock.
 */
int pt_insert(PieceTable *pt, size_t pos, const char *text, size_t len);
```

### Error Check Pattern
```c
/* Socket */
int fd = socket(AF_INET, SOCK_STREAM, 0);
if (fd < 0) {
    perror("socket");
    return -1;
}

/* malloc */
char *buf = malloc(size);
if (!buf) {
    fprintf(stderr, "[ERROR] malloc(%zu) failed\n", size);
    return NULL;
}

/* pthread */
int rc = pthread_create(&tid, NULL, worker_fn, arg);
if (rc != 0) {
    fprintf(stderr, "[ERROR] pthread_create: %s\n", strerror(rc));
    return -1;
}
```

### Mutex Pattern (no exceptions — always unlock on all paths)
```c
pthread_mutex_lock(&state->mutex);

if (some_error_condition) {
    pthread_mutex_unlock(&state->mutex);   /* unlock before early return */
    return -1;
}

/* do work */

pthread_mutex_unlock(&state->mutex);
return 0;
```

### Memory Pattern
```c
void *ptr = malloc(n);
if (!ptr) { /* handle */ }
/* use */
free(ptr);
ptr = NULL;   /* always NULL after free */
```

### File size limit
- Maximum 300 lines per `.c` file.
- If a module exceeds this, split into `module_core.c`, `module_io.c`, etc.

---

## 11. Demo Script for Judges

The submission must be demonstrable in this sequence from a clean terminal:

```bash
# Terminal 1 — start server
cd spectra26
./server/spectra_server --port 8080 --doc demo

# Terminal 2 — Alice (Editor)
./client/spectra_client --host 127.0.0.1 --port 8080 --user alice

# Terminal 3 — Bob (Editor)
./client/spectra_client --host 127.0.0.1 --port 8080 --user bob

# Terminal 4 — Carol (Reader — to demo auth roles)
./client/spectra_client --host 127.0.0.1 --port 8080 --user carol
```

**Demo sequence:**
1. Alice types bold heading → visible with formatting on Alice's screen.
2. Bob opens same doc → sees Alice's content live as she types (M2).
3. Carol tries to type → status bar shows `[READER — editing disabled]` (M3).
4. Connect with wrong password → `AUTH_DENY` displayed on client (M3).
5. Move cursors → both see each other's colored cursor positions (M4).
6. Alice and Bob both try to edit same paragraph → Bob gets lock warning (M5).
7. Disconnect Bob's terminal (`Ctrl+C`) → type offline → reconnect → merge UI (M6).
8. Status bar shows live word count updating, user count drops to 2 (M7).
9. Alice hits `Ctrl+Space` → ghost AI text suggestion appears (R1).
10. Alice hits `Ctrl+H` → version history panel opens, revert to v1 (R2).
11. Alice hits `Ctrl+T` → chat panel, send message, Bob sees it (R3).
12. Insert ` ```c ` block, write hello world, `Ctrl+R` → output appears (R4).
13. `Ctrl+M` → insert image → placeholder renders in editor (R5).

---

## 12. What Claude Must Never Do

- Use C++ syntax or features (`new`, `delete`, `class`, `std::`,
  templates, references, RAII, exceptions). This is C99, not C++.
- Use `system()` anywhere except inside `server/exec.c` sandbox.
- Perform blocking I/O on the ncurses UI thread.
- Access shared state without holding the appropriate lock.
- Use `gets()`, `strcpy()`, `strcat()`, `sprintf()` without bounds.
- Use any external JSON library — implement what is needed in `common/json.c`.
- Generate code that only compiles with gcc extensions — use only C99 +
  explicit `_POSIX_C_SOURCE=200809L`.
- Commit or hardcode API keys in source files.
- Write `.c` files longer than 300 lines without splitting them.
- Leave `malloc`/`socket`/`pthread` return values unchecked.
- Pick between two equally valid technical approaches without first
  presenting the trade-offs to the developer.
