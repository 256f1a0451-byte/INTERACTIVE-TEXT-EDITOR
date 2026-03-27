/* main.c — SPECTRA'26 Collaborative Editor Server entry point.
 *          Parses CLI args, loads configs, initialises all subsystems,
 *          starts background threads, runs accept loop.
 *          See CLAUDE.md Section 1-3, 7, 10. */

#include "auth.h"
#include "document.h"
#include "network.h"
#include "locks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include <errno.h>

/* ── Globals ─────────────────────────────────────────────────────────────── */
static Document     g_doc;
static ServerState  g_srv;
static char         g_api_key[256] = "";
static ServerState *g_srv_ptr      = NULL;   /* for signal handler */

/* ── Background threads ──────────────────────────────────────────────────── */

static void *autosave_thread(void *arg)
{
    Document *doc = (Document *)arg;
    while (!g_srv.shutdown_flag) {
        sleep(300);  /* 5-minute autosave interval */
        if (!g_srv.shutdown_flag) {
            doc_save_to_disk(doc);
            fprintf(stderr, "[INFO ] autosave complete\n");
        }
    }
    return NULL;
}

/* ── Signal handling ──────────────────────────────────────────────────────── */

static void sig_handler(int sig)
{
    (void)sig;
    if (g_srv_ptr) {
        g_srv_ptr->shutdown_flag = 1;
        if (g_srv_ptr->listen_fd >= 0)
            close(g_srv_ptr->listen_fd);
    }
}

/* ── Config file loader ──────────────────────────────────────────────────── */

/* load_conf - Read key=value lines from @path; populate @port, @doc_name. */
static void load_conf(const char *path, int *port, char *doc_name, size_t dnlen)
{
    FILE *f = fopen(path, "r");
    char  line[256], key[64], val[128];

    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n\r")] = '\0';
        if (line[0] == '#' || line[0] == '\0') continue;
        if (sscanf(line, " %63[^=] = %127[^\n]", key, val) != 2) continue;
        /* trim trailing spaces on key */
        {
            int k = (int)strlen(key) - 1;
            while (k >= 0 && key[k] == ' ') key[k--] = '\0';
        }
        if (strcmp(key, "port") == 0)     *port = atoi(val);
        else if (strcmp(key, "doc") == 0)  snprintf(doc_name, dnlen, "%s", val);
    }
    fclose(f);
}

/* load_api_key - Extract ANTHROPIC_API_KEY from @path. */
static void load_api_key(const char *path)
{
    FILE *f = fopen(path, "r");
    char  line[512];

    if (!f) {
        fprintf(stderr, "[WARN ] api_keys.conf not found; AI features disabled\n");
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n\r")] = '\0';
        if (strncmp(line, "ANTHROPIC_API_KEY", 17) == 0) {
            const char *eq = strchr(line, '=');
            if (eq) {
                snprintf(g_api_key, sizeof(g_api_key), "%s", eq + 1);
                /* skip leading space */
                if (g_api_key[0] == ' ')
                    memmove(g_api_key, g_api_key + 1, strlen(g_api_key));
                if (strncmp(g_api_key, "your-", 5) == 0 || g_api_key[0] == '\0')
                    fprintf(stderr, "[WARN ] ANTHROPIC_API_KEY is placeholder; "
                                    "AI features disabled\n");
                else
                    fprintf(stderr, "[INFO ] API key loaded (%zu chars)\n",
                            strlen(g_api_key));
            }
        }
    }
    fclose(f);
}

/* ── main ─────────────────────────────────────────────────────────────────── */

int main(int argc, char **argv)
{
    int        port    = 8080;
    char       doc_name[64] = "default";
    char       conf_path[256] = "config/server.conf";
    int        i;
    pthread_t  lock_thread, save_thread;
    struct sigaction sa;

    /* Parse command-line arguments */
    for (i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], "--port")     == 0) port = atoi(argv[++i]);
        else if (strcmp(argv[i], "--doc") == 0) snprintf(doc_name, 64, "%s", argv[++i]);
        else if (strcmp(argv[i], "--config") == 0) snprintf(conf_path, 256, "%s", argv[++i]);
        else if (strcmp(argv[i], "--loglevel") == 0) i++; /* accepted, not used yet */
    }

    /* Load config file (CLI overrides happen after, so load first) */
    load_conf(conf_path, &port, doc_name, sizeof(doc_name));

    /* Re-parse CLI to override config-file values */
    for (i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], "--port") == 0) port = atoi(argv[++i]);
        else if (strcmp(argv[i], "--doc") == 0) snprintf(doc_name, 64, "%s", argv[++i]);
        else i++;
    }

    /* Load API key (non-fatal if missing) */
    load_api_key("config/api_keys.conf");

    /* Startup banner */
    fprintf(stderr,
        "\n  SPECTRA'26 Collaborative Editor Server\n"
        "  Listening on port %d | Document: %s | Max clients: %d\n\n",
        port, doc_name, MAX_CLIENTS);

    /* Initialise auth module */
    if (auth_init("server/data/users.db") != 0) {
        fprintf(stderr, "[ERROR] main: auth_init failed\n");
        return 1;
    }

    /* Initialise document (pass pointer to srv's shutdown_flag) */
    /* srv is zeroed at this point; shutdown_flag == 0 initially */
    if (doc_init(&g_doc, doc_name, &g_srv.shutdown_flag) != 0) {
        fprintf(stderr, "[ERROR] main: doc_init failed\n");
        auth_destroy();
        return 1;
    }

    /* Initialise network */
    if (net_server_init(&g_srv, port, &g_doc) != 0) {
        fprintf(stderr, "[ERROR] main: net_server_init failed\n");
        doc_destroy(&g_doc);
        auth_destroy();
        return 1;
    }
    g_srv_ptr = &g_srv;

    /* Set up signal handlers for graceful shutdown */
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sig_handler;
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);  /* ignore broken-pipe on client disconnect */

    /* Start lock expiry janitor thread (detached) */
    if (pthread_create(&lock_thread, NULL, locks_timeout_thread,
                       &g_doc.locks) == 0)
        pthread_detach(lock_thread);

    /* Start autosave thread (detached) */
    if (pthread_create(&save_thread, NULL, autosave_thread, &g_doc) == 0)
        pthread_detach(save_thread);

    /* ── Block until shutdown ── */
    net_server_run(&g_srv);

    /* ── Graceful shutdown ── */
    fprintf(stderr, "\n[INFO ] Shutting down...\n");
    net_server_shutdown(&g_srv);
    doc_save_to_disk(&g_doc);
    doc_destroy(&g_doc);
    auth_destroy();
    fprintf(stderr, "[INFO ] Goodbye.\n");
    return 0;
}
