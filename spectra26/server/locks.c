/* locks.c — Section lock manager implementation.
 *           Expiry janitor runs in locks_timeout_thread (1-second tick).
 *           See CLAUDE.md Section 2 M5 and Section 10 (mutex pattern). */

#include "locks.h"

#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>  /* sleep() */

/**
 * locks_init - Zero-fill sections[], initialise map_mutex.
 * @shutdown_flag: pointer to server's volatile shutdown flag.
 * Returns 0 on success, -1 on pthread_mutex_init failure.
 */
int locks_init(LockManager *lm, volatile int *shutdown_flag)
{
    int rc;
    memset(lm->sections, 0, sizeof(lm->sections));
    lm->shutdown_flag = shutdown_flag;
    rc = pthread_mutex_init(&lm->map_mutex, NULL);
    if (rc != 0) {
        fprintf(stderr, "[ERROR] locks_init: pthread_mutex_init: %s\n",
                strerror(rc));
        return -1;
    }
    return 0;
}

/**
 * locks_request - Acquire a section lock for (token, username).
 * Returns LOCK_GRANTED if acquired or already owned by this token.
 * Returns LOCK_DENIED and copies current owner to owner_out otherwise.
 */
int locks_request(LockManager *lm, int section_id, const char *token,
                  const char *username, char *owner_out)
{
    LockState *ls;
    int        result;

    if (section_id < 0 || section_id >= MAX_SECTIONS) return LOCK_DENIED;

    pthread_mutex_lock(&lm->map_mutex);
    ls = &lm->sections[section_id];

    if (!ls->active) {
        /* free — acquire */
        ls->section_id = section_id;
        snprintf(ls->owner_token,    65,  "%s", token);
        snprintf(ls->owner_username, 64,  "%s", username);
        ls->acquired_at = time(NULL);
        ls->active = 1;
        result = LOCK_GRANTED;
    } else if (memcmp(ls->owner_token, token, 65) == 0) {
        /* already owned by this token */
        ls->acquired_at = time(NULL);   /* refresh */
        result = LOCK_GRANTED;
    } else {
        /* owned by someone else */
        if (owner_out) snprintf(owner_out, 64, "%s", ls->owner_username);
        result = LOCK_DENIED;
    }
    pthread_mutex_unlock(&lm->map_mutex);
    return result;
}

/**
 * locks_release - Release section @section_id only if @token owns it.
 * Returns 0 if released, -1 if not owner or not locked.
 */
int locks_release(LockManager *lm, int section_id, const char *token)
{
    LockState *ls;
    int        rc = -1;

    if (section_id < 0 || section_id >= MAX_SECTIONS) return -1;

    pthread_mutex_lock(&lm->map_mutex);
    ls = &lm->sections[section_id];
    if (ls->active && memcmp(ls->owner_token, token, 65) == 0) {
        memset(ls, 0, sizeof(*ls));
        rc = 0;
    }
    pthread_mutex_unlock(&lm->map_mutex);
    return rc;
}

/**
 * locks_release_all - Release every section owned by @token.
 * Called on client disconnect. Thread safety: acquires map_mutex once.
 */
void locks_release_all(LockManager *lm, const char *token)
{
    int i;
    pthread_mutex_lock(&lm->map_mutex);
    for (i = 0; i < MAX_SECTIONS; i++) {
        if (lm->sections[i].active &&
            memcmp(lm->sections[i].owner_token, token, 65) == 0)
            memset(&lm->sections[i], 0, sizeof(lm->sections[i]));
    }
    pthread_mutex_unlock(&lm->map_mutex);
}

/**
 * locks_expire_stale - Expire any lock where (now - acquired_at) > LOCK_TTL.
 * Returns count of expired locks.
 */
int locks_expire_stale(LockManager *lm)
{
    time_t now = time(NULL);
    int    i, expired = 0;

    pthread_mutex_lock(&lm->map_mutex);
    for (i = 0; i < MAX_SECTIONS; i++) {
        if (lm->sections[i].active &&
            (now - lm->sections[i].acquired_at) > LOCK_TTL) {
            memset(&lm->sections[i], 0, sizeof(lm->sections[i]));
            expired++;
        }
    }
    pthread_mutex_unlock(&lm->map_mutex);
    return expired;
}

/**
 * locks_get_owner - Copy current owner username into @owner_out (≥64 bytes).
 * Returns 0 if locked, -1 if free. Thread safety: acquires map_mutex.
 */
int locks_get_owner(LockManager *lm, int section_id, char *owner_out)
{
    int rc = -1;
    if (section_id < 0 || section_id >= MAX_SECTIONS) return -1;
    pthread_mutex_lock(&lm->map_mutex);
    if (lm->sections[section_id].active) {
        if (owner_out)
            snprintf(owner_out, 64, "%s", lm->sections[section_id].owner_username);
        rc = 0;
    }
    pthread_mutex_unlock(&lm->map_mutex);
    return rc;
}

/**
 * locks_timeout_thread - Stale-lock janitor thread.
 * Calls locks_expire_stale every second until *shutdown_flag != 0.
 */
void *locks_timeout_thread(void *arg)
{
    LockManager *lm = (LockManager *)arg;
    while (!lm->shutdown_flag || !(*lm->shutdown_flag)) {
        sleep(1);
        locks_expire_stale(lm);
    }
    return NULL;
}

/**
 * locks_destroy - Destroy map_mutex. Call after all threads have exited.
 */
void locks_destroy(LockManager *lm)
{
    pthread_mutex_destroy(&lm->map_mutex);
}
