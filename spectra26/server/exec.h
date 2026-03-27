/* exec.h — Code execution sandbox declarations: fork/execvp child process,
 *          setrlimit CPU (2s) and AS (64MB), pipe capture, 2s timeout kill.
 *          Supported languages: c, sh. See CLAUDE.md R4. */

#ifndef EXEC_H
#define EXEC_H

#include "network.h"
#include <stddef.h>

/* ── Constants ────────────────────────────────────────────────────────────── */
#define EXEC_OUTPUT_CAP   4096     /* max stdout/stderr capture size         */
#define EXEC_CODE_CAP     65536    /* max code size                          */
#define EXEC_TIMEOUT_SEC  2        /* execution timeout                      */
#define EXEC_MEM_LIMIT    (64*1024*1024)   /* 64MB virtual memory limit      */
#define EXEC_FILE_LIMIT   (1*1024*1024)    /* 1MB file write limit           */

/* ── ExecResult — output from code execution ──────────────────────────────── */
typedef struct {
    char stdout_buf[EXEC_OUTPUT_CAP];  /* captured stdout                    */
    char stderr_buf[EXEC_OUTPUT_CAP];  /* captured stderr                    */
    int  exit_code;                    /* process exit code                  */
    int  timed_out;                    /* 1 if killed due to timeout         */
} ExecResult;

/* ── ExecRequest — incoming execution request from client ─────────────────── */
typedef struct {
    char language[16];                 /* "c" or "sh"                        */
    char code[EXEC_CODE_CAP];          /* source code to execute             */
    char client_token[65];             /* session token of requester         */
    int  client_fd;                    /* socket to send result to           */
} ExecRequest;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * exec_run - Execute code in a sandboxed child process.
 *
 * Validates language (only "c" or "sh" accepted). Creates temp directory,
 * writes code to file, forks child with resource limits, captures output.
 *
 * For "c": compiles with gcc, then runs the binary.
 * For "sh": runs with /bin/sh.
 *
 * Child process limits:
 *   RLIMIT_CPU:   2 seconds
 *   RLIMIT_AS:    64MB virtual memory
 *   RLIMIT_FSIZE: 1MB file writes
 *
 * @language: "c" or "sh". Others return -1 with error message.
 * @code:     Source code to execute.
 * @result:   Output structure to populate.
 *
 * Returns 0 on successful execution (even if code failed), -1 on setup error.
 */
int exec_run(const char *language, const char *code, ExecResult *result);

/**
 * exec_handle_request - Process an execution request and send response.
 *
 * Calls exec_run, serializes ExecResult to JSON, sends MSG_EXEC_RESULT
 * to the requesting client.
 *
 * @req: Execution request from client.
 * @srv: Server state (unused but available for future features).
 */
void exec_handle_request(ExecRequest *req, struct ServerState *srv);

/**
 * exec_sanitize_code - Sanitize code input.
 *
 * Strips null bytes, limits length to EXEC_CODE_CAP - 1.
 *
 * @code: Input code string.
 * @out:  Output buffer.
 * @cap:  Capacity of output buffer.
 *
 * Returns sanitized length.
 */
size_t exec_sanitize_code(const char *code, char *out, size_t cap);

#endif /* EXEC_H */
