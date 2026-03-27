/* locks.h — Section lock manager declarations.
 *           A "section" is a paragraph block identified by section_id (int).
 *           Locks expire after LOCK_TTL seconds of inactivity.
 *           See CLAUDE.md Section 2 M5. */

#ifndef LOCKS_H
#define LOCKS_H

#include <time.h>
#include <pthread.h>

#define MAX_SECTIONS  256  /* maximum independently-lockable sections */
#define LOCK_TTL        5  /* stale lock expiry in seconds            */
#define LOCK_GRANTED    0
#define LOCK_DENIED     1

/* LockState — state of one paragraph section lock. */
typedef struct {
    int    section_id;
    char   owner_token[65];
    char   owner_username[64];
    time_t acquired_at;
    int    active;
} LockState;

/* LockManager — manages all section locks for one document. */
typedef struct {
    LockState        sections[MAX_SECTIONS];
    pthread_mutex_t  map_mutex;
    volatile int    *shutdown_flag; /* point to server's shutdown_flag */
} LockManager;

/**
 * locks_init - Zero-fill all LockState entries and initialise map_mutex.
 * @lm: Uninitialised LockManager. @shutdown_flag: pointer to server flag.
 * Returns 0 on success, -1 on mutex init failure.
 */
int locks_init(LockManager *lm, volatile int *shutdown_flag);

/**
 * locks_request - Try to acquire a section lock.
 * @lm:       Lock manager. @section_id: paragraph index.
 * @token:    64-char session token of the requester.
 * @username: Username of the requester.
 * @owner_out: On LOCK_DENIED, receives the current owner's username (64 bytes).
 *
 * Returns LOCK_GRANTED (0) if acquired or already owned, LOCK_DENIED (1) otherwise.
 * Thread safety: acquires map_mutex.
 */
int locks_request(LockManager *lm, int section_id, const char *token,
                  const char *username, char *owner_out);

/**
 * locks_release - Release a specific section lock if @token owns it.
 * Returns 0 if released, -1 if token does not match or section not locked.
 * Thread safety: acquires map_mutex.
 */
int locks_release(LockManager *lm, int section_id, const char *token);

/**
 * locks_release_all - Release every section locked by @token.
 * Called when a client disconnects. Thread safety: acquires map_mutex.
 */
void locks_release_all(LockManager *lm, const char *token);

/**
 * locks_expire_stale - Expire all locks older than LOCK_TTL seconds.
 * Thread safety: acquires map_mutex.
 * Returns count of locks that were expired.
 */
int locks_expire_stale(LockManager *lm);

/**
 * locks_get_owner - Query the owner of a section.
 * @owner_out: Buffer of at least 64 bytes; receives owner username on success.
 * Returns 0 if locked (copies username to owner_out), -1 if free.
 * Thread safety: acquires map_mutex.
 */
int locks_get_owner(LockManager *lm, int section_id, char *owner_out);

/**
 * locks_timeout_thread - pthread entry point for the stale-lock janitor.
 * @arg: Pointer to LockManager.
 * Calls locks_expire_stale every second, exits when *shutdown_flag != 0.
 */
void *locks_timeout_thread(void *arg);

/**
 * locks_destroy - Destroy map_mutex. Call after all threads have exited.
 */
void locks_destroy(LockManager *lm);

#endif /* LOCKS_H */
