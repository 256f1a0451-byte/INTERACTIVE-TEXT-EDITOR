#define _DEFAULT_SOURCE

#include "exec.h"
#include "../common/protocol.h"
#include "../common/utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <signal.h>
#include <fcntl.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static void cleanup_dir(const char *dir, const char *f1, const char *f2)
{
    char path[512];
    if (f1) { snprintf(path, sizeof(path), "%s/%s", dir, f1); unlink(path); }
    if (f2) { snprintf(path, sizeof(path), "%s/%s", dir, f2); unlink(path); }
    rmdir(dir);
}

static int read_pipe_with_timeout(int fd, char *buf, size_t cap, int timeout_sec)
{
    fd_set rfds;
    struct timeval tv;
    ssize_t n;
    size_t total = 0;

    while (total < cap - 1) {
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = timeout_sec;
        tv.tv_usec = 0;

        if (select(fd + 1, &rfds, NULL, NULL, &tv) <= 0) break;
        n = read(fd, buf + total, cap - total - 1);
        if (n <= 0) break;
        total += (size_t)n;
    }
    buf[total] = '\0';
    return (int)total;
}

static void set_child_limits(void)
{
    struct rlimit rl;

    rl.rlim_cur = EXEC_TIMEOUT_SEC;
    rl.rlim_max = EXEC_TIMEOUT_SEC;
    setrlimit(RLIMIT_CPU, &rl);

    rl.rlim_cur = EXEC_MEM_LIMIT;
    rl.rlim_max = EXEC_MEM_LIMIT;
    setrlimit(RLIMIT_AS, &rl);

    rl.rlim_cur = EXEC_FILE_LIMIT;
    rl.rlim_max = EXEC_FILE_LIMIT;
    setrlimit(RLIMIT_FSIZE, &rl);
}

/* ── API Implementation ───────────────────────────────────────────────────── */

int exec_run(const char *language, const char *code, ExecResult *result)
{
    char tmpdir[256], codefile[512], outfile[512];
    pid_t pid;
    int stdout_pipe[2], stderr_pipe[2];
    int status;
    FILE *fp;

    if (!language || !code || !result) return -1;
    memset(result, 0, sizeof(*result));

    /* Validate language */
    if (strcmp(language, "c") != 0 && strcmp(language, "sh") != 0) {
        snprintf(result->stderr_buf, sizeof(result->stderr_buf),
                 "Language '%s' not supported for execution", language);
        return -1;
    }

    /* Create temp directory */
    snprintf(tmpdir, sizeof(tmpdir), "/tmp/spectra_%d_%d", getpid(), rand());
    if (mkdir(tmpdir, 0700) != 0) {
        snprintf(result->stderr_buf, sizeof(result->stderr_buf),
                 "Failed to create temp directory");
        return -1;
    }

    /* Write code to file */
    snprintf(codefile, sizeof(codefile), "%s/code.%s",
             tmpdir, strcmp(language, "c") == 0 ? "c" : "sh");
    fp = fopen(codefile, "w");
    if (!fp) {
        cleanup_dir(tmpdir, NULL, NULL);
        snprintf(result->stderr_buf, sizeof(result->stderr_buf),
                 "Failed to create code file");
        return -1;
    }
    fprintf(fp, "%s", code);
    fclose(fp);

    /* For C: compile first */
    if (strcmp(language, "c") == 0) {
        snprintf(outfile, sizeof(outfile), "%s/out", tmpdir);

        if (pipe(stderr_pipe) != 0) {
            cleanup_dir(tmpdir, "code.c", NULL);
            return -1;
        }

        pid = fork();
        if (pid < 0) {
            close(stderr_pipe[0]); close(stderr_pipe[1]);
            cleanup_dir(tmpdir, "code.c", NULL);
            return -1;
        }
        if (pid == 0) {
            /* Child: compile */
            close(stderr_pipe[0]);
            dup2(stderr_pipe[1], STDERR_FILENO);
            close(stderr_pipe[1]);
            execlp("gcc", "gcc", "-std=c99", "-o", outfile, codefile, (char*)NULL);
            _exit(127);
        }
        close(stderr_pipe[1]);
        read_pipe_with_timeout(stderr_pipe[0], result->stderr_buf,
                               sizeof(result->stderr_buf), EXEC_TIMEOUT_SEC);
        close(stderr_pipe[0]);
        waitpid(pid, &status, 0);

        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            result->exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
            cleanup_dir(tmpdir, "code.c", "out");
            return 0; /* Compilation failed, but exec_run succeeded */
        }
        /* Clear stderr for execution phase */
        result->stderr_buf[0] = '\0';
    }

    /* Create pipes for stdout/stderr */
    if (pipe(stdout_pipe) != 0 || pipe(stderr_pipe) != 0) {
        cleanup_dir(tmpdir, strcmp(language,"c")==0?"code.c":"code.sh",
                    strcmp(language,"c")==0?"out":NULL);
        return -1;
    }

    pid = fork();
    if (pid < 0) {
        close(stdout_pipe[0]); close(stdout_pipe[1]);
        close(stderr_pipe[0]); close(stderr_pipe[1]);
        cleanup_dir(tmpdir, strcmp(language,"c")==0?"code.c":"code.sh",
                    strcmp(language,"c")==0?"out":NULL);
        return -1;
    }

    if (pid == 0) {
        /* Child: set limits and execute */
        close(stdout_pipe[0]);
        close(stderr_pipe[0]);
        dup2(stdout_pipe[1], STDOUT_FILENO);
        dup2(stderr_pipe[1], STDERR_FILENO);
        close(stdout_pipe[1]);
        close(stderr_pipe[1]);

        set_child_limits();

        if (chdir(tmpdir) != 0) _exit(127);

        if (strcmp(language, "c") == 0) {
            execl("./out", "./out", (char*)NULL);
        } else {
            execl("/bin/sh", "sh", "code.sh", (char*)NULL);
        }
        _exit(127);
    }

    /* Parent: read output with timeout */
    close(stdout_pipe[1]);
    close(stderr_pipe[1]);

    read_pipe_with_timeout(stdout_pipe[0], result->stdout_buf,
                           sizeof(result->stdout_buf), EXEC_TIMEOUT_SEC);
    read_pipe_with_timeout(stderr_pipe[0], result->stderr_buf,
                           sizeof(result->stderr_buf), EXEC_TIMEOUT_SEC);

    close(stdout_pipe[0]);
    close(stderr_pipe[0]);

    /* Wait with timeout */
    {
        int wait_ms = 0;
        while (wait_ms < EXEC_TIMEOUT_SEC * 1000) {
            if (waitpid(pid, &status, WNOHANG) > 0) break;
            usleep(10000);
            wait_ms += 10;
        }
        if (wait_ms >= EXEC_TIMEOUT_SEC * 1000) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            result->timed_out = 1;
        }
    }

    result->exit_code = WIFEXITED(status) ? WEXITSTATUS(status) :
                        (WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 1);

    cleanup_dir(tmpdir, strcmp(language,"c")==0?"code.c":"code.sh",
               strcmp(language,"c")==0?"out":NULL);
    return 0;
}

void exec_handle_request(ExecRequest *req, struct ServerState *srv)
{
    ExecResult result;
    char json[EXEC_OUTPUT_CAP * 2 + 256];
    char escaped_stdout[EXEC_OUTPUT_CAP], escaped_stderr[EXEC_OUTPUT_CAP];
    size_t i, j;
    (void)srv;

    exec_run(req->language, req->code, &result);

    /* FIXED: Correctly escape output for JSON */
    j = 0;
    for (i = 0; result.stdout_buf[i] && j < sizeof(escaped_stdout) - 3; i++) {
        if (result.stdout_buf[i] == '"' || result.stdout_buf[i] == '\\') {
            escaped_stdout[j++] = '\\';
            escaped_stdout[j++] = result.stdout_buf[i];
        } else if (result.stdout_buf[i] == '\n') {
            escaped_stdout[j++] = '\\'; 
            escaped_stdout[j++] = 'n'; 
        } else {
            escaped_stdout[j++] = result.stdout_buf[i];
        }
    }
    escaped_stdout[j] = '\0';

    j = 0;
    for (i = 0; result.stderr_buf[i] && j < sizeof(escaped_stderr) - 3; i++) {
        if (result.stderr_buf[i] == '"' || result.stderr_buf[i] == '\\') {
            escaped_stderr[j++] = '\\';
            escaped_stderr[j++] = result.stderr_buf[i];
        } else if (result.stderr_buf[i] == '\n') {
            escaped_stderr[j++] = '\\'; 
            escaped_stderr[j++] = 'n'; 
        } else {
            escaped_stderr[j++] = result.stderr_buf[i];
        }
    }
    escaped_stderr[j] = '\0';

    snprintf(json, sizeof(json),
             "{\"stdout\":\"%s\",\"stderr\":\"%s\",\"exit_code\":%d,\"timed_out\":%s}",
             escaped_stdout, escaped_stderr, result.exit_code,
             result.timed_out ? "true" : "false");

    send_message(req->client_fd, MSG_EXEC_RESULT, json);
}

size_t exec_sanitize_code(const char *code, char *out, size_t cap)
{
    size_t i, j = 0;
    if (!code || !out || cap == 0) return 0;
    for (i = 0; code[i] && j < cap - 1; i++) {
        if (code[i] != '\0') out[j++] = code[i];
    }
    out[j] = '\0';
    return j;
}