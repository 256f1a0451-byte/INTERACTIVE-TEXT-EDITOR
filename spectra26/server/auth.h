/* auth.h — Authentication and authorisation declarations for the server.
 *          Implements token-based sessions against a flat SHA-256 user DB.
 *          See CLAUDE.md Section 2 M3 and Section 6 (user roles). */

#ifndef AUTH_H
#define AUTH_H

/* ── Role constants ───────────────────────────────────────────────────────── */
#define ROLE_READER  0   /* read-only access          */
#define ROLE_EDITOR  1   /* read + write access        */
#define ROLE_ADMIN   2   /* full access, user mgmt     */

/* ── Result codes ─────────────────────────────────────────────────────────── */
typedef enum {
    AUTH_OK = 0,
    AUTH_WRONG_PASSWORD,
    AUTH_USER_NOT_FOUND,
    AUTH_TOKEN_INVALID,
    AUTH_TOKEN_EXPIRED,
    AUTH_PERMISSION_DENIED
} AuthResult;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * auth_init - Load the user database from @users_db_path into memory.
 * File format (one record per line): username:sha256hex:role\n
 * Role strings: READER, EDITOR, ADMIN.  Lines starting with '#' are skipped.
 *
 * @users_db_path: Path to users.db. Must not be NULL.
 *
 * Returns 0 on success, -1 if the file cannot be opened.
 * Up to MAX_USERS (64) users are loaded; excess records are silently dropped.
 */
int auth_init(const char *users_db_path);

/**
 * auth_login - Authenticate a user and open a new session.
 *
 * @username:           NUL-terminated username string.
 * @password_sha256_hex: 64-character lowercase hex string of SHA-256(password).
 *                       Compared to the stored hash using fixed-length memcmp
 *                       to resist timing attacks.
 * @token_out:          Caller-supplied buffer of at least 65 bytes. On success
 *                       receives a 64-char hex session token (NUL-terminated).
 * @role_out:           Set to the user's ROLE_* constant on success. May be NULL.
 *
 * Returns AUTH_OK, AUTH_USER_NOT_FOUND, AUTH_WRONG_PASSWORD, or
 * AUTH_TOKEN_INVALID (if /dev/urandom fails or the session table is full).
 *
 * Thread safety: acquires internal session mutex.
 */
AuthResult auth_login(const char *username, const char *password_sha256_hex,
                      char *token_out, int *role_out);

/**
 * auth_validate_token - Validate a session token and refresh its expiry.
 *
 * @token:        64-char hex token (NUL-terminated).
 * @role_out:     Set to the session's ROLE_* constant on AUTH_OK. May be NULL.
 * @username_out: Buffer of at least 64 bytes; receives the username on AUTH_OK.
 *                May be NULL.
 *
 * A token is expired if it has been inactive for more than 3600 seconds.
 * On AUTH_OK the token's last_active timestamp is refreshed.
 *
 * Returns AUTH_OK, AUTH_TOKEN_INVALID, or AUTH_TOKEN_EXPIRED.
 *
 * Thread safety: acquires internal session mutex.
 */
AuthResult auth_validate_token(const char *token, int *role_out,
                                char *username_out);

/**
 * auth_revoke_token - Forcibly invalidate a session token (logout).
 *
 * @token: 64-char hex token to remove.
 *
 * Returns 0 if the token was found and removed, -1 if not found.
 *
 * Thread safety: acquires internal session mutex.
 */
int auth_revoke_token(const char *token);

/**
 * auth_check_permission - Atomically validate a token and check its role.
 *
 * @token:         64-char hex session token.
 * @required_role: Minimum ROLE_* value needed (e.g. ROLE_EDITOR).
 *
 * Combines token lookup, expiry check, and role comparison in one locked
 * operation to avoid TOCTOU races.
 *
 * Returns AUTH_OK, AUTH_TOKEN_INVALID, AUTH_TOKEN_EXPIRED, or
 * AUTH_PERMISSION_DENIED.
 *
 * Thread safety: acquires internal session mutex.
 */
AuthResult auth_check_permission(const char *token, int required_role);

/**
 * auth_destroy - Clear all in-memory user and session data.
 * Zeroes both tables so no credentials linger in process memory.
 *
 * Thread safety: acquires internal session mutex.
 */
void auth_destroy(void);

#endif /* AUTH_H */
