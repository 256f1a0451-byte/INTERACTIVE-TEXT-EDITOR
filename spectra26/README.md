# SPECTRA'26 — Collaborative Rich Text Editor in C

A terminal-based collaborative rich text editor where multiple users can edit
the same document simultaneously in real time. Implemented entirely in C99
for Linux, using ncurses for the terminal UI.

**SPECTRA'26 Promptathon Submission**

---

## Table of Contents

1. [Prerequisites](#prerequisites)
2. [Build Instructions](#build-instructions)
3. [User Management](#user-management)
4. [Running the Application](#running-the-application)
5. [Keyboard Shortcuts](#keyboard-shortcuts)
6. [Feature List](#feature-list)
7. [Configuration](#configuration)
8. [Testing](#testing)
9. [Architecture](#architecture)

---

## Prerequisites

### Ubuntu/Debian

```bash
sudo apt-get update
sudo apt-get install -y \
    gcc \
    make \
    libncurses5-dev \
    libssl-dev \
    libcurl4-openssl-dev \
    libsixel-dev \
    valgrind \
    mpv
```

### Fedora/RHEL

```bash
sudo dnf install -y \
    gcc \
    make \
    ncurses-devel \
    openssl-devel \
    libcurl-devel \
    libsixel-devel \
    valgrind \
    mpv
```

### Arch Linux

```bash
sudo pacman -S \
    gcc \
    make \
    ncurses \
    openssl \
    curl \
    libsixel \
    valgrind \
    mpv
```

---

## Build Instructions

```bash
# Clone or extract the project
cd spectra26

# Build both server and client
make

# Build only server
make server

# Build only client
make client

# Clean build artifacts
make clean

# Run with memory checking (requires valgrind)
make valgrind-server
```

The build produces:
- `server/spectra_server` — the collaboration server
- `client/spectra_client` — the ncurses-based editor client

---

## User Management

Users are stored in `server/data/users.db` with the format:

```
username:sha256_password_hash:role
```

### Roles

| Role | Permissions |
|------|-------------|
| `EDITOR` | Full read/write access to documents |
| `READER` | View-only access, can see cursors and chat |

### Creating Users

1. Generate SHA-256 hash of the password:

```bash
echo -n "mypassword" | sha256sum | cut -d' ' -f1
```

2. Add to `server/data/users.db`:

```
alice:5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96:EDITOR
bob:5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96:EDITOR
carol:5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96:READER
```

### Default Test Users

The integration tests create these users (all with password "password"):

| Username | Password Hash (SHA-256 of "password") | Role |
|----------|---------------------------------------|------|
| alice | `5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96` | EDITOR |
| bob | `5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96` | EDITOR |
| carol | `5e884898da28047d9171684925cbd0e4e4d2d9fe7bab0b4816d62e8eecf99e96` | READER |

---

## Running the Application

### Start the Server

```bash
./server/spectra_server --port 8080 --doc mydocument
```

Options:
- `--port PORT` — TCP port to listen on (default: 8080)
- `--doc NAME` — Document name/ID to serve

### Connect Clients

```bash
./client/spectra_client --host 127.0.0.1 --port 8080 --user alice
```

Options:
- `--host HOST` — Server hostname or IP
- `--port PORT` — Server port
- `--user NAME` — Username for authentication

You will be prompted for your password.

### Multi-User Demo

```bash
# Terminal 1 — Start server
./server/spectra_server --port 8080 --doc demo

# Terminal 2 — Alice (Editor)
./client/spectra_client --host 127.0.0.1 --port 8080 --user alice

# Terminal 3 — Bob (Editor)
./client/spectra_client --host 127.0.0.1 --port 8080 --user bob

# Terminal 4 — Carol (Reader)
./client/spectra_client --host 127.0.0.1 --port 8080 --user carol
```

---

## Keyboard Shortcuts

### Text Editing

| Shortcut | Action |
|----------|--------|
| Arrow keys | Move cursor |
| `Home` / `End` | Start/end of line |
| `PgUp` / `PgDn` | Scroll page |
| `Backspace` | Delete character before cursor |
| `Delete` | Delete character at cursor |
| `Enter` | Insert newline |
| `Shift+Arrow` | Select text |
| `Ctrl+C` | Copy selection |
| `Ctrl+X` | Cut selection |
| `Ctrl+V` | Paste |

### Formatting

| Shortcut | Action |
|----------|--------|
| `Ctrl+B` | Toggle **bold** |
| `Ctrl+I` | Toggle *italic* |
| `Ctrl+U` | Toggle underline |
| `Ctrl+1` | Heading level 1 |
| `Ctrl+2` | Heading level 2 |
| `Ctrl+3` | Heading level 3 |
| `Ctrl+L` | Bullet list |
| `Ctrl+N` | Numbered list |
| `Ctrl+K` | Inline code |

### Features

| Shortcut | Action |
|----------|--------|
| `Ctrl+S` | Save version (with optional label) |
| `Ctrl+H` | Open version history panel |
| `Ctrl+T` | Toggle chat panel |
| `Ctrl+A` | Toggle AI chat mode (in chat) |
| `Ctrl+Space` | AI text completion |
| `Ctrl+R` | Execute code block (in code block) |
| `Ctrl+M` | Insert media file |
| `Ctrl+P` | Play video (on video tag) |
| `Ctrl+Q` | Quit editor |

### Version History Panel

| Key | Action |
|-----|--------|
| `↑` / `↓` | Navigate versions |
| `R` | Revert to selected version |
| `Enter` | Preview version |
| `Esc` / `Q` | Close panel |

### Chat Panel

| Key | Action |
|-----|--------|
| `Enter` | Send message |
| `PgUp` / `PgDn` | Scroll history |
| `Ctrl+A` | Toggle User/AI chat mode |
| `Esc` | Close chat |

---

## Feature List

### Mandatory Features (M1-M7)

| ID | Feature | Status |
|----|---------|--------|
| **M1** | **Rich Text Editor** | ✅ Implemented |
| | ncurses terminal UI | ✅ |
| | Bold, italic, underline formatting | ✅ |
| | Headings H1/H2/H3 | ✅ |
| | Bullet and numbered lists | ✅ |
| | Inline code | ✅ |
| | Cursor navigation | ✅ |
| | Text selection | ✅ |
| | Copy/cut/paste | ✅ |
| | Line wrapping | ✅ |
| **M2** | **Real-Time Collaboration** | ✅ Implemented |
| | TCP server with multi-threading | ✅ |
| | Operation diffs (INSERT/DELETE/FORMAT) | ✅ |
| | Server broadcasts to all clients | ✅ |
| | Lamport timestamp ordering | ✅ |
| | Server-authoritative model | ✅ |
| **M3** | **Authorization Control** | ✅ Implemented |
| | Username/password authentication | ✅ |
| | SHA-256 password hashing | ✅ |
| | Session tokens (64-char hex) | ✅ |
| | EDITOR/READER roles | ✅ |
| | Token expiry (1 hour) | ✅ |
| **M4** | **Live User Presence** | ✅ Implemented |
| | Cursor position broadcast | ✅ |
| | Colored remote cursors (8 colors) | ✅ |
| | Presence panel with user list | ✅ |
| | Real-time disconnect detection | ✅ |
| **M5** | **Conflict Handling** | ✅ Implemented |
| | Paragraph-level section locking | ✅ |
| | Lock request/grant/deny protocol | ✅ |
| | 5-second auto-release timeout | ✅ |
| | Lock status in presence panel | ✅ |
| **M6** | **Offline Editing & Merge** | ✅ Implemented |
| | Disconnect detection (ping/pong) | ✅ |
| | Local operation logging | ✅ |
| | Reconnect with missed ops sync | ✅ |
| | Merge conflict UI | ✅ |
| **M7** | **Status Bar with Statistics** | ✅ Implemented |
| | Word/character/line count | ✅ |
| | Cursor position display | ✅ |
| | Connection status | ✅ |
| | Role indicator | ✅ |
| | Last save time | ✅ |

### Recommended Features (R1-R5)

| ID | Feature | Status |
|----|---------|--------|
| **R1** | **AI Completions (Claude API)** | ✅ Implemented |
| | Ctrl+Space trigger | ✅ |
| | Ghost text preview | ✅ |
| | Tab to accept | ✅ |
| | Claude API integration via libcurl | ✅ |
| **R2** | **Version History** | ✅ Implemented |
| | Auto-save every 5 minutes | ✅ |
| | Manual save with labels (Ctrl+S) | ✅ |
| | Version history panel (Ctrl+H) | ✅ |
| | Preview and revert | ✅ |
| | Max 50 versions per document | ✅ |
| **R3** | **Chat Functionality** | ✅ Implemented |
| | Chat panel (Ctrl+T) | ✅ |
| | User-to-user messaging | ✅ |
| | AI chat mode with document context | ✅ |
| | Scrollable history (100 messages) | ✅ |
| **R4** | **Executable Code Blocks** | ✅ Implemented |
| | Fenced code blocks (```lang) | ✅ |
| | Execute with Ctrl+R | ✅ |
| | Sandboxed execution (rlimit) | ✅ |
| | C and shell support | ✅ |
| | Output display | ✅ |
| **R5** | **Multimedia Support** | ✅ Implemented |
| | Media insert (Ctrl+M) | ✅ |
| | Image placeholders (libsixel) | ✅ |
| | Video placeholders | ✅ |
| | Video playback (mpv/ffplay) | ✅ |
| | 50MB upload limit | ✅ |

---

## Configuration

### Server Configuration

`config/server.conf`:
```
port=8080
max_clients=32
doc_dir=./server/data
log_level=INFO
autosave_interval=300
```

### API Keys

`config/api_keys.conf` (gitignored — never commit):
```
ANTHROPIC_API_KEY=sk-ant-api03-...
```

### File Locations

| Path | Description |
|------|-------------|
| `server/data/users.db` | User credentials |
| `server/data/versions/{doc_id}/` | Version snapshots |
| `server/data/media/{doc_id}/` | Uploaded media files |
| `~/.spectra26/offline_{doc_id}.log` | Client offline operation log |

---

## Testing

### Integration Tests

```bash
# Run full integration test suite
./test/integration_test.sh

# Run memory leak check
./test/valgrind_test.sh
```

### Manual Testing

1. Start server and connect multiple clients
2. Verify real-time text sync between clients
3. Test formatting shortcuts (Ctrl+B, Ctrl+I, etc.)
4. Test chat functionality (Ctrl+T)
5. Test version history (Ctrl+H, save with Ctrl+S)
6. Disconnect a client and reconnect to test offline sync
7. Test code execution (create ```c block, Ctrl+R)

---

## Architecture

```
┌────────────────────────────────────────────────────────────┐
│                    SERVER (spectra_server)                  │
│                                                             │
│  ┌──────────┐  ┌───────────┐  ┌────────────┐  ┌─────────┐  │
│  │ auth.c   │  │ document.c│  │ locks.c    │  │version.c│  │
│  │ login    │  │ PieceTable│  │ section    │  │snapshots│  │
│  │ tokens   │  │ apply_op  │  │ mutexes    │  │ revert  │  │
│  └──────────┘  └───────────┘  └────────────┘  └─────────┘  │
│                                                             │
│  ┌──────────┐  ┌───────────┐  ┌────────────┐  ┌─────────┐  │
│  │network.c │  │ ai.c      │  │ exec.c     │  │ media.c │  │
│  │ TCP      │  │ Claude API│  │ fork/exec  │  │ upload  │  │
│  │ pthread  │  │ libcurl   │  │ sandbox    │  │ storage │  │
│  └──────────┘  └───────────┘  └────────────┘  └─────────┘  │
└────────────────────────────────────────────────────────────┘
                          │ TCP
        ┌─────────────────┼─────────────────┐
        │                 │                 │
        ▼                 ▼                 ▼
┌───────────────┐ ┌───────────────┐ ┌───────────────┐
│   CLIENT A    │ │   CLIENT B    │ │   CLIENT C    │
│               │ │               │ │               │
│ editor.c      │ │ editor.c      │ │ editor.c      │
│ render.c      │ │ render.c      │ │ render.c      │
│ presence.c    │ │ presence.c    │ │ presence.c    │
│ chat.c        │ │ chat.c        │ │ chat.c        │
│ offline.c     │ │ offline.c     │ │ offline.c     │
│ version_ui.c  │ │ version_ui.c  │ │ version_ui.c  │
│ net_client.c  │ │ net_client.c  │ │ net_client.c  │
└───────────────┘ └───────────────┘ └───────────────┘
```

### Data Structures

- **Piece Table** — Efficient text editing with O(1) insert/delete
- **Lamport Clock** — Logical timestamps for operation ordering
- **Operation Queue** — Thread-safe message passing between threads

### Threading Model

**Server:**
| Thread | Count | Purpose |
|--------|-------|---------|
| main | 1 | accept() loop |
| client_thread | 1/client | Per-client I/O |
| lock_timeout | 1 | Expire stale locks |
| ai_worker | 4 | Claude API calls |
| autosave | 1 | Periodic snapshots |

**Client:**
| Thread | Count | Purpose |
|--------|-------|---------|
| main | 1 | ncurses UI loop |
| recv_thread | 1 | Network receive |
| ping_thread | 1 | Keepalive |

---

## License

SPECTRA'26 Promptathon Submission — Educational/Competition Use

---

## Authors

Built with Claude Code for SPECTRA'26 Promptathon
