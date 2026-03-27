/* presence.c — Live user presence implementation: MSG_PRESENCE_BCAST handler,
 *              colored cursor block rendering, right-side panel draw
 *              (color swatch, username, role, line/col). See CLAUDE.md M4. */

#include "presence.h"
#include "../common/utils.h"

#include <stdio.h>
#include <string.h>

/* ── API Implementation ───────────────────────────────────────────────────── */

/**
 * presence_init - Initialise a PresenceState structure.
 *
 * Zeroes the users array, sets count to 0, and initialises the mutex.
 *
 * @ps: Pointer to uninitialised PresenceState. Must not be NULL.
 *
 * Returns 0 on success, -1 if pthread_mutex_init fails.
 */
int presence_init(PresenceState *ps)
{
    int rc;

    if (!ps) {
        fprintf(stderr, "[ERROR] presence_init: ps is NULL\n");
        return -1;
    }

    memset(ps->users, 0, sizeof(ps->users));
    ps->count = 0;

    rc = pthread_mutex_init(&ps->mutex, NULL);
    if (rc != 0) {
        fprintf(stderr, "[ERROR] presence_init: pthread_mutex_init failed: %d\n",
                rc);
        return -1;
    }

    return 0;
}

/**
 * presence_destroy - Destroy mutex and clean up PresenceState.
 *
 * @ps: Previously initialised PresenceState.
 */
void presence_destroy(PresenceState *ps)
{
    if (!ps) {
        return;
    }

    pthread_mutex_destroy(&ps->mutex);
    memset(ps->users, 0, sizeof(ps->users));
    ps->count = 0;
}

/**
 * presence_update - Replace the entire users array with new broadcast data.
 *
 * Called when MSG_PRESENCE_BCAST is received from the server. Atomically
 * replaces all user cursor positions with the new data.
 *
 * @ps:      Target PresenceState. Must not be NULL.
 * @cursors: Array of CursorState from the server broadcast.
 * @count:   Number of entries in @cursors (0..PRESENCE_MAX_USERS).
 *
 * Thread safety: Acquires ps->mutex. Safe to call from recv_thread.
 */
void presence_update(PresenceState *ps, CursorState *cursors, int count)
{
    int i;
    int copy_count;

    if (!ps) {
        return;
    }

    pthread_mutex_lock(&ps->mutex);

    /* Clamp count to maximum allowed users */
    copy_count = (count > PRESENCE_MAX_USERS) ? PRESENCE_MAX_USERS : count;
    if (copy_count < 0) {
        copy_count = 0;
    }

    /* Clear existing array */
    memset(ps->users, 0, sizeof(ps->users));

    /* Copy new cursor states */
    for (i = 0; i < copy_count; i++) {
        /* Copy username safely */
        safe_strncpy(ps->users[i].username, cursors[i].username,
                     sizeof(ps->users[i].username));
        ps->users[i].color_id    = cursors[i].color_id;
        ps->users[i].cursor_pos  = cursors[i].cursor_pos;
        ps->users[i].cursor_line = cursors[i].cursor_line;
        ps->users[i].cursor_col  = cursors[i].cursor_col;
    }

    ps->count = copy_count;

    pthread_mutex_unlock(&ps->mutex);
}

/**
 * presence_remove_user - Remove a user by username from the presence list.
 *
 * Searches for the user and removes them, compacting the array.
 *
 * @ps:       Target PresenceState.
 * @username: Username to remove. Must not be NULL.
 *
 * Thread safety: Acquires ps->mutex.
 */
void presence_remove_user(PresenceState *ps, const char *username)
{
    int i;
    int found_idx;

    if (!ps || !username) {
        return;
    }

    pthread_mutex_lock(&ps->mutex);

    /* Find the user */
    found_idx = -1;
    for (i = 0; i < ps->count; i++) {
        if (strncmp(ps->users[i].username, username, 63) == 0) {
            found_idx = i;
            break;
        }
    }

    if (found_idx < 0) {
        /* User not found */
        pthread_mutex_unlock(&ps->mutex);
        return;
    }

    /* Compact array by shifting remaining users down */
    for (i = found_idx; i < ps->count - 1; i++) {
        ps->users[i] = ps->users[i + 1];
    }

    /* Clear the last slot and decrement count */
    memset(&ps->users[ps->count - 1], 0, sizeof(CursorState));
    ps->count--;

    pthread_mutex_unlock(&ps->mutex);
}

/**
 * presence_get_color - Get the color_id assigned to a specific username.
 *
 * @ps:       PresenceState to search.
 * @username: Username to look up. Must not be NULL.
 *
 * Returns the color_id (1-8) if found, 0 if user not in presence list.
 *
 * Thread safety: Acquires ps->mutex.
 */
int presence_get_color(PresenceState *ps, const char *username)
{
    int i;
    int color_id;

    if (!ps || !username) {
        return 0;
    }

    pthread_mutex_lock(&ps->mutex);

    color_id = 0;
    for (i = 0; i < ps->count; i++) {
        if (strncmp(ps->users[i].username, username, 63) == 0) {
            color_id = ps->users[i].color_id;
            break;
        }
    }

    pthread_mutex_unlock(&ps->mutex);

    return color_id;
}

/**
 * presence_get_all - Get a thread-safe copy of all current users.
 *
 * Copies the current users array into @out and sets @count_out to the
 * number of users copied.
 *
 * @ps:        Source PresenceState.
 * @out:       Destination array (must hold PRESENCE_MAX_USERS entries).
 * @count_out: Set to the number of users copied.
 *
 * Thread safety: Acquires ps->mutex.
 */
void presence_get_all(PresenceState *ps, CursorState *out, int *count_out)
{
    int i;

    if (!ps || !out || !count_out) {
        if (count_out) {
            *count_out = 0;
        }
        return;
    }

    pthread_mutex_lock(&ps->mutex);

    /* Copy all current users */
    for (i = 0; i < ps->count; i++) {
        out[i] = ps->users[i];
    }
    *count_out = ps->count;

    pthread_mutex_unlock(&ps->mutex);
}

/**
 * presence_find_user - Find a user by username and return their index.
 *
 * @ps:       PresenceState to search.
 * @username: Username to look up.
 *
 * Returns index (0..count-1) if found, -1 if not found.
 *
 * Thread safety: Caller must hold ps->mutex, or call from single thread.
 */
int presence_find_user(PresenceState *ps, const char *username)
{
    int i;

    if (!ps || !username) {
        return -1;
    }

    /* Note: Caller should hold mutex for thread safety */
    for (i = 0; i < ps->count; i++) {
        if (strncmp(ps->users[i].username, username, 63) == 0) {
            return i;
        }
    }

    return -1;
}
