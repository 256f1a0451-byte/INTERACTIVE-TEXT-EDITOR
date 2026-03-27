/* lamport.c — Lamport logical clock implementation: tick, update, get,
 *             and destroy. All operations are thread-safe via an embedded
 *             pthread_mutex_t. See CLAUDE.md Section 2 M2, Section 10. */

#include "lamport.h"

#include <stdio.h>
#include <string.h>

/**
 * lamport_init - Initialise a LamportClock to value 0 and set up its mutex.
 *
 * @clk: Pointer to an uninitialised LamportClock. Must not be NULL.
 *
 * Returns 0 on success, -1 if pthread_mutex_init fails.
 *
 * Thread safety: Must be called exactly once before any other lamport_*
 * function. Not safe to call concurrently on the same @clk.
 */
int lamport_init(LamportClock *clk)
{
    int rc;

    clk->value = 0;

    rc = pthread_mutex_init(&clk->lock, NULL);
    if (rc != 0) {
        fprintf(stderr, "[ERROR] lamport_init: pthread_mutex_init: %s\n",
                strerror(rc));
        return -1;
    }

    return 0;
}

/**
 * lamport_tick - Increment the clock by one (local event) and return the
 *               new value. Used when the local process generates an event.
 *
 * @clk: Pointer to an initialised LamportClock. Must not be NULL.
 *
 * Returns the new clock value after the increment.
 *
 * Thread safety: Acquires and releases clk->lock internally.
 */
lamport_t lamport_tick(LamportClock *clk)
{
    lamport_t new_value;

    pthread_mutex_lock(&clk->lock);
    clk->value += 1;
    new_value = clk->value;
    pthread_mutex_unlock(&clk->lock);

    return new_value;
}

/**
 * lamport_update - Advance the clock on receipt of a remote timestamp.
 *                 Applies the Lamport rule: value = max(local, received) + 1.
 *                 Must be called when processing every incoming operation.
 *
 * @clk:      Pointer to an initialised LamportClock. Must not be NULL.
 * @received: The Lamport timestamp carried by the incoming message.
 *
 * Returns the new clock value after the update.
 *
 * Thread safety: Acquires and releases clk->lock internally.
 */
lamport_t lamport_update(LamportClock *clk, lamport_t received)
{
    lamport_t new_value;

    pthread_mutex_lock(&clk->lock);

    if (received > clk->value) {
        clk->value = received;
    }
    clk->value += 1;
    new_value = clk->value;

    pthread_mutex_unlock(&clk->lock);

    return new_value;
}

/**
 * lamport_get - Read the current clock value without advancing it.
 *              Useful for attaching the current time to a snapshot or log.
 *
 * @clk: Pointer to an initialised LamportClock. Must not be NULL.
 *
 * Returns the current clock value.
 *
 * Thread safety: Acquires and releases clk->lock internally.
 */
lamport_t lamport_get(LamportClock *clk)
{
    lamport_t current;

    pthread_mutex_lock(&clk->lock);
    current = clk->value;
    pthread_mutex_unlock(&clk->lock);

    return current;
}

/**
 * lamport_destroy - Destroy the mutex embedded in the LamportClock.
 *                  Call this when the clock is no longer needed.
 *
 * @clk: Pointer to an initialised LamportClock. Must not be NULL.
 *
 * Thread safety: Must not be called while any other thread holds clk->lock
 * or is executing any other lamport_* function on this clock.
 */
void lamport_destroy(LamportClock *clk)
{
    pthread_mutex_destroy(&clk->lock);
    clk->value = 0;
}
