/* main.c — SPECTRA'26 Client entry point.
 *          Parses CLI args, authenticates, wires callbacks, starts threads,
 *          runs the ncurses editor loop. See CLAUDE.md Section 1-3, 7. */

#include "editor.h"
#include "net_client.h"
#include "../common/piece_table.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include <termios.h>
#include <openssl/sha.h>

/* ── Globals shared by callbacks ─────────────────────────────────────────── */
static PieceTable      g_pt;
static ClientNetState  g_net;
static EditorState     g_ed;

/* ── Callbacks (wired from net to editor) ────────────────────────────────── */

static void on_sync(const uint8_t *snapshot, size_t len)
{
    pt_deserialize(snapshot, len, &g_pt);
}

static void on_presence(CursorState *cursors, int count)
{
    int n = (count > 8) ? 8 : count;
    memcpy(g_ed.remote_cursors, cursors, (size_t)n * sizeof(CursorState));
    g_ed.cursor_count = n;
    if (g_ed.doc_win) editor_render_all(&g_ed);
}

static void on_lock_response(int section_id, int granted, const char *owner)
{
    if (section_id == g_ed.last_section_id) {
        g_ed.section_locked = granted ? 0 : 1;
        if (!granted) snprintf(g_ed.lock_owner, 64, "%s", owner);
        else          g_ed.lock_owner[0] = '\0';
    }
}

static void on_ai_response(const char *completion)
{
    snprintf(g_ed.ghost_text, sizeof(g_ed.ghost_text), "%s", completion);
    g_ed.ghost_active = 1;
    if (g_ed.doc_win) editor_render_all(&g_ed);
}

static void on_chat(const char *username, const char *message, time_t ts)
{
    /* Chat history rendering implemented in Phase 4; log for now */
    (void)username; (void)message; (void)ts;
}

/* ── Op-drain thread ─────────────────────────────────────────────────────── */

typedef struct { EditorState *ed; ClientNetState *cn; } DrainArg;

static void *op_drain_thread(void *arg)
{
    DrainArg *da = (DrainArg *)arg;
    EditOp    op;
    while (1) {
        opqueue_pop(&da->cn->incoming_ops, &op);
        editor_apply_remote_op(da->ed, &op);
    }
    return NULL;
}

/* ── SIGWINCH (terminal resize) ──────────────────────────────────────────── */

static void sigwinch_handler(int sig)
{
    (void)sig;
    endwin();
    refresh();
    clear();
    editor_calc_layout(&g_ed);
    editor_render_all(&g_ed);
}

/* ── Password prompt (echo disabled) ────────────────────────────────────── */

static void read_password(char *buf, size_t cap)
{
    struct termios old, noecho;
    tcgetattr(STDIN_FILENO, &old);
    noecho = old;
    noecho.c_lflag &= ~(tcflag_t)ECHO;
    tcsetattr(STDIN_FILENO, TCSANOW, &noecho);
    printf("Password: "); fflush(stdout);
    if (fgets(buf, (int)cap, stdin))
        buf[strcspn(buf, "\n")] = '\0';
    tcsetattr(STDIN_FILENO, TCSANOW, &old);
    putchar('\n');
}

/* ── SHA-256 hex encode ──────────────────────────────────────────────────── */

static void sha256_hex(const char *input, char out_hex[65])
{
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256((const unsigned char *)input, strlen(input), digest);
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++)
        sprintf(out_hex + i * 2, "%02x", digest[i]);
    out_hex[64] = '\0';
}

/* ── main ─────────────────────────────────────────────────────────────────── */

int main(int argc, char **argv)
{
    char host[128]    = "127.0.0.1";
    int  port         = 8080;
    char username[64] = "";
    char doc_name[64] = "default";
    char password[256]= "";
    char pw_hash[65]  = "";
    int  i;

    /* Parse CLI arguments */
    for (i = 1; i < argc - 1; i++) {
        if      (strcmp(argv[i],"--host")==0) snprintf(host,128,"%s",argv[++i]);
        else if (strcmp(argv[i],"--port")==0) port = atoi(argv[++i]);
        else if (strcmp(argv[i],"--user")==0) snprintf(username,64,"%s",argv[++i]);
        else if (strcmp(argv[i],"--doc") ==0) snprintf(doc_name,64,"%s",argv[++i]);
    }

    if (username[0] == '\0') {
        fprintf(stderr, "Usage: %s --user <name> [--host H] [--port N] [--doc D]\n",
                argv[0]);
        return 1;
    }

    /* Securely prompt for password and hash it */
    read_password(password, sizeof(password));
    if (password[0] == '\0') {
        fprintf(stderr, "Error: empty password.\n");
        return 1;
    }
    sha256_hex(password, pw_hash);
    memset(password, 0, sizeof(password)); /* scrub plaintext */

    /* Initialise local PieceTable (populated from server snapshot) */
    if (pt_init(&g_pt) != 0) {
        fprintf(stderr, "Error: pt_init failed.\n");
        return 1;
    }

    /* Initialise network client and wire callbacks */
    net_client_init(&g_net, doc_name);
    g_net.on_sync          = on_sync;
    g_net.on_presence      = on_presence;
    g_net.on_lock_response = on_lock_response;
    g_net.on_ai_response   = on_ai_response;
    g_net.on_chat          = on_chat;

    /* Connect and authenticate */
    printf("Connecting to %s:%d as '%s' (doc: %s)...\n",
           host, port, username, doc_name);
    if (net_client_connect(&g_net, host, port, username, pw_hash) != 0) {
        fprintf(stderr, "Authentication failed or server unreachable.\n");
        pt_destroy(&g_pt);
        return 1;
    }
    printf("Connected.\n");

    /* Start op-drain thread (incoming_ops queue → editor) */
    static DrainArg drain_arg;
    pthread_t drain_tid;
    drain_arg.ed = &g_ed;
    drain_arg.cn = &g_net;
    pthread_create(&drain_tid, NULL, op_drain_thread, &drain_arg);
    pthread_detach(drain_tid);

    /* Signal handlers */
    signal(SIGWINCH, sigwinch_handler);
    signal(SIGPIPE,  SIG_IGN);

    /* Initialise ncurses editor and run the main UI loop */
    editor_init(&g_ed, &g_pt, &g_net);
    editor_run(&g_ed);          /* blocks until Ctrl+Q */

    /* ── Graceful shutdown ── */
    /* Release all held section locks */
    if (g_net.fd >= 0 && g_ed.last_section_id >= 0) {
        char js[64];
        snprintf(js, sizeof(js), "{\"section_id\":%d}", g_ed.last_section_id);
        send_message(g_net.fd, MSG_LOCK_RELEASE, js);
    }

    editor_destroy(&g_ed);      /* endwin() */
    net_client_destroy(&g_net);
    pt_destroy(&g_pt);
    return 0;
}
