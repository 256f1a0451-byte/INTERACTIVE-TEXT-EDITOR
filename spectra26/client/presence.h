/* presence.h — Live user presence panel declarations: remote cursor drawing,
 *              colored user blocks, presence side panel (20-char wide),
 *              lock indicator display. See CLAUDE.md Section 2 M4. */

#ifndef PRESENCE_H
#define PRESENCE_H

#include "../common/protocol.h"
#include <pthread.h>

/* ── Constants ─────────────────────────────────────────────────────────────── */
#define PRESENCE_MAX_USERS  8   /* max simultaneous users with distinct colors */

/* ── PresenceState — authoritative list of remote users' cursor states ────── */

/**
 * PresenceState - Thread-safe container for all remote users' cursors.
 *
 * @users:  Array of CursorState structs, one per connected user.
 * @count:  Number of currently active users (0..PRESENCE_MAX_USERS).
 * @mutex:  Protects concurrent access from recv_thread and UI thread.
 */
typedef struct {
    CursorState     users[PRESENCE_MAX_USERS];
    int             count;
    pthread_mutex_t mutex;
} PresenceState;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * presence_init - Initialise a PresenceState structure.
 *
 * Zeroes the users array, sets count to 0, and initialises the mutex.
 *
 * @ps: Pointer to uninitialised PresenceState. Must not be NULL.
 *
 * Returns 0 on success, -1 if pthread_mutex_init fails.
 */
int presence_init(PresenceState *ps);

/**
 * presence_destroy - Destroy mutex and clean up PresenceState.
 *
 * @ps: Previously initialised PresenceState.
 */
void presence_destroy(PresenceState *ps);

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
void presence_update(PresenceState *ps, CursorState *cursors, int count);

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
void presence_remove_user(PresenceState *ps, const char *username);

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
int presence_get_color(PresenceState *ps, const char *username);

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
void presence_get_all(PresenceState *ps, CursorState *out, int *count_out);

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
int presence_find_user(PresenceState *ps, const char *username);

#endif /* PRESENCE_H */
