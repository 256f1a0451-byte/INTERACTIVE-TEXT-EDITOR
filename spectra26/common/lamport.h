/* lamport.h — Lamport logical clock declarations for total ordering of
 *             operations across server and all connected clients.
 *             Thread-safe via an embedded pthread_mutex_t.
 *             See CLAUDE.md Section 2 M2 (all ops carry a Lamport timestamp). */

#ifndef LAMPORT_H
#define LAMPORT_H

#include <stdint.h>
#include <pthread.h>

/* lamport_t — Lamport timestamp type. 64 bits gives effectively unlimited
 *             range for any realistic editing session lifetime. */
typedef uint64_t lamport_t;

/* LamportClock — A monotonically increasing logical clock.
 *
 * @value: Current clock value. Always >= 1 after lamport_init().
 * @lock:  Mutex protecting @value. Must not be manipulated directly
 *         by callers — use the provided functions exclusively. */
typedef struct {
    lamport_t        value;
    pthread_mutex_t  lock;
} LamportClock;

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
int lamport_init(LamportClock *clk);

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
lamport_t lamport_tick(LamportClock *clk);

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
lamport_t lamport_update(LamportClock *clk, lamport_t received);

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
lamport_t lamport_get(LamportClock *clk);

/**
 * lamport_destroy - Destroy the mutex embedded in the LamportClock.
 *                  Call this when the clock is no longer needed.
 *
 * @clk: Pointer to an initialised LamportClock. Must not be NULL.
 *
 * Thread safety: Must not be called while any other thread holds clk->lock
 * or is executing any other lamport_* function on this clock.
 */
void lamport_destroy(LamportClock *clk);

#endif /* LAMPORT_H */
