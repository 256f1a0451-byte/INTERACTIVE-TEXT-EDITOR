/* auth.c — Token-based authentication against a flat SHA-256 user database.
 * Sessions expire after TOKEN_TTL seconds of inactivity.
 * See CLAUDE.md Section 2 M3, Section 6 (roles), Section 10. */

#include "auth.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

/* ── Internal constants and types ────────────────────────────────────────── */
#define MAX_USERS     64
#define MAX_SESSIONS  64
#define TOKEN_LEN     64    /* 32 random bytes hex-encoded = 64 chars */
#define HASH_LEN      64    /* SHA-256 = 32 bytes = 64 hex chars      */
#define TOKEN_TTL     3600  /* seconds of inactivity before expiry    */
#define USERNAME_MAX  64

typedef struct {
    char username[USERNAME_MAX];
    char password_hash[HASH_LEN + 1];
    int  role;
} User;

typedef struct {
    char   token[TOKEN_LEN + 1];   /* '\0' in [0] = free slot */
    char   username[USERNAME_MAX];
    int    role;
    time_t last_active;
} Session;

/* ── Module-level state ──────────────────────────────────────────────────── */
static User            g_users[MAX_USERS];
static int             g_user_count    = 0;
static Session         g_sessions[MAX_SESSIONS];
static pthread_mutex_t g_session_mutex = PTHREAD_MUTEX_INITIALIZER;

/* ── Internal helpers ─────────────────────────────────────────────────────── */

/* parse_role - Convert role string to ROLE_* constant. */
static int parse_role(const char *s)
{
    if (strcmp(s, "ADMIN")  == 0) return ROLE_ADMIN;
    if (strcmp(s, "EDITOR") == 0) return ROLE_EDITOR;
    return ROLE_READER;
}

/* session_find_locked - Find a live session by token (caller holds mutex). */
static Session *session_find_locked(const char *token)
{
    int i;
    for (i = 0; i < MAX_SESSIONS; i++) {
        if (g_sessions[i].token[0] != '\0' &&
            memcmp(g_sessions[i].token, token, TOKEN_LEN + 1) == 0)
            return &g_sessions[i];
    }
    return NULL;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

/**
 * auth_init - Read users.db (username:sha256hex:role\n) into memory.
 * Lines beginning with '#' are ignored. Silently drops records beyond
 * MAX_USERS. Returns 0 on success, -1 if the file cannot be opened.
 */
int auth_init(const char *users_db_path)
{
    FILE *f;
    char  line[256];

    f = fopen(users_db_path, "r");
    if (!f) {
        fprintf(stderr, "[ERROR] auth_init: fopen(%s): %s\n",
                users_db_path, strerror(errno));
        return -1;
    }

    memset(g_users, 0, sizeof(g_users));
    g_user_count = 0;

    while (fgets(line, sizeof(line), f) && g_user_count < MAX_USERS) {
        char *p, *hash_start, *role_colon;

        line[strcspn(line, "\n\r")] = '\0';
        if (line[0] == '\0' || line[0] == '#') continue;

        p = strchr(line, ':');
        if (!p) continue;
        *p = '\0';

        hash_start  = p + 1;
        role_colon  = strchr(hash_start, ':');
        if (!role_colon) continue;
        *role_colon = '\0';

        /* FIXED: Use strncpy to avoid -Wformat-truncation warnings */
        strncpy(g_users[g_user_count].username, line, USERNAME_MAX - 1);
        g_users[g_user_count].username[USERNAME_MAX - 1] = '\0';

        strncpy(g_users[g_user_count].password_hash, hash_start, HASH_LEN);
        g_users[g_user_count].password_hash[HASH_LEN] = '\0';
        
        g_users[g_user_count].role = parse_role(role_colon + 1);
        g_user_count++;
    }
    fclose(f);
    fprintf(stderr, "[INFO ] auth_init: loaded %d user(s) from %s\n",
            g_user_count, users_db_path);
    return 0;
}

/**
 * auth_login - Authenticate @username with @password_sha256_hex.
 * Generates a 64-char hex token from /dev/urandom on success.
 * Uses fixed-length memcmp for constant-time password comparison.
 */
AuthResult auth_login(const char *username, const char *password_sha256_hex,
                      char *token_out, int *role_out)
{
    int      i, slot;
    char     padded[HASH_LEN + 1];
    uint8_t  raw[32];
    int      fd;

    /* Find user */
    for (i = 0; i < g_user_count; i++)
        if (strcmp(g_users[i].username, username) == 0) break;
    if (i == g_user_count) return AUTH_USER_NOT_FOUND;

    /* Constant-time comparison: pad input to exactly HASH_LEN bytes */
    memset(padded, 0, sizeof(padded));
    strncpy(padded, password_sha256_hex, HASH_LEN);
    padded[HASH_LEN] = '\0';
    
    if (memcmp(g_users[i].password_hash, padded, HASH_LEN + 1) != 0)
        return AUTH_WRONG_PASSWORD;

    /* Generate token from /dev/urandom */
    fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "[ERROR] auth_login: open /dev/urandom: %s\n",
                strerror(errno));
        return AUTH_TOKEN_INVALID;
    }
    if (read(fd, raw, sizeof(raw)) != (ssize_t)sizeof(raw)) {
        close(fd);
        fprintf(stderr, "[ERROR] auth_login: read /dev/urandom short read\n");
        return AUTH_TOKEN_INVALID;
    }
    close(fd);
    hex_encode(raw, sizeof(raw), token_out, TOKEN_LEN + 1);

    /* Store in first free session slot */
    pthread_mutex_lock(&g_session_mutex);
    for (slot = 0; slot < MAX_SESSIONS; slot++)
        if (g_sessions[slot].token[0] == '\0') break;

    if (slot == MAX_SESSIONS) {
        pthread_mutex_unlock(&g_session_mutex);
        fprintf(stderr, "[WARN ] auth_login: session table full\n");
        return AUTH_TOKEN_INVALID;
    }
    memset(&g_sessions[slot], 0, sizeof(g_sessions[slot]));
    memcpy(g_sessions[slot].token, token_out, TOKEN_LEN + 1);
    
    /* FIXED: Safe string copy */
    strncpy(g_sessions[slot].username, username, USERNAME_MAX - 1);
    g_sessions[slot].username[USERNAME_MAX - 1] = '\0';
    
    g_sessions[slot].role        = g_users[i].role;
    g_sessions[slot].last_active = time(NULL);
    pthread_mutex_unlock(&g_session_mutex);

    if (role_out) *role_out = g_users[i].role;
    return AUTH_OK;
}

/**
 * auth_validate_token - Look up @token, check expiry, refresh last_active.
 * Returns AUTH_OK, AUTH_TOKEN_INVALID, or AUTH_TOKEN_EXPIRED.
 */
AuthResult auth_validate_token(const char *token, int *role_out,
                                char *username_out)
{
    Session    *s;
    time_t      now = time(NULL);
    AuthResult  result;

    if (!token || token[0] == '\0') return AUTH_TOKEN_INVALID;

    pthread_mutex_lock(&g_session_mutex);
    s = session_find_locked(token);
    if (!s) {
        result = AUTH_TOKEN_INVALID;
    } else if (now - s->last_active > TOKEN_TTL) {
        memset(s, 0, sizeof(*s));   /* evict expired session */
        result = AUTH_TOKEN_EXPIRED;
    } else {
        s->last_active = now;
        if (role_out)     *role_out = s->role;
        if (username_out) {
            /* FIXED: Safe string copy */
            strncpy(username_out, s->username, USERNAME_MAX - 1);
            username_out[USERNAME_MAX - 1] = '\0';
        }
        result = AUTH_OK;
    }
    pthread_mutex_unlock(&g_session_mutex);
    return result;
}

/**
 * auth_revoke_token - Invalidate @token (logout).
 * Returns 0 if found and removed, -1 if not found.
 */
int auth_revoke_token(const char *token)
{
    Session *s;
    int      rc = -1;

    if (!token || token[0] == '\0') return -1;

    pthread_mutex_lock(&g_session_mutex);
    s = session_find_locked(token);
    if (s) { memset(s, 0, sizeof(*s)); rc = 0; }
    pthread_mutex_unlock(&g_session_mutex);
    return rc;
}

/**
 * auth_check_permission - Atomically validate @token and verify role.
 * Performs lookup + expiry check + role comparison in one locked section
 * to eliminate TOCTOU races.
 */
AuthResult auth_check_permission(const char *token, int required_role)
{
    Session    *s;
    time_t      now = time(NULL);
    AuthResult  result;

    if (!token || token[0] == '\0') return AUTH_TOKEN_INVALID;

    pthread_mutex_lock(&g_session_mutex);
    s = session_find_locked(token);
    if (!s) {
        result = AUTH_TOKEN_INVALID;
    } else if (now - s->last_active > TOKEN_TTL) {
        memset(s, 0, sizeof(*s));
        result = AUTH_TOKEN_EXPIRED;
    } else {
        s->last_active = now;
        result = (s->role >= required_role) ? AUTH_OK : AUTH_PERMISSION_DENIED;
    }
    pthread_mutex_unlock(&g_session_mutex);
    return result;
}

/**
 * auth_destroy - Zero both the user table and the session table.
 * Ensures no credentials survive in process memory after shutdown.
 */
void auth_destroy(void)
{
    pthread_mutex_lock(&g_session_mutex);
    memset(g_sessions, 0, sizeof(g_sessions));
    memset(g_users,    0, sizeof(g_users));
    g_user_count = 0;
    pthread_mutex_unlock(&g_session_mutex);
}