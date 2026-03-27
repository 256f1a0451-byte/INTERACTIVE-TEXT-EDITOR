/* ai.h — AI completion subsystem declarations: libcurl POST to Claude API,
 *        ai_worker_thread pool (4 threads), request/response routing.
 *        API key loaded from config/api_keys.conf. See CLAUDE.md R1. */

#ifndef AI_H
#define AI_H

#include "network.h"
#include <pthread.h>
#include <stddef.h>

/* ── Constants ────────────────────────────────────────────────────────────── */
#define AI_WORKER_COUNT     4      /* number of worker threads               */
#define AI_QUEUE_CAP        16     /* max pending requests                   */
#define AI_TIMEOUT_SEC      10     /* libcurl request timeout                */
#define AI_MAX_RESPONSE     4096   /* max response buffer size               */

/* ── AiRequest — one completion request from a client ─────────────────────── */
typedef struct {
    char context[512];             /* document context (up to 500 chars)     */
    char system_prompt[512];       /* system prompt for Claude               */
    int  max_tokens;               /* max tokens for completion              */
    char client_token[65];         /* session token of requesting client     */
    int  client_fd;                /* socket fd to send response to          */
} AiRequest;

/* Forward declaration */
struct ServerState;

/* ── AiWorkerPool — manages worker threads and request queue ──────────────── */
typedef struct {
    pthread_t       workers[AI_WORKER_COUNT];
    AiRequest       queue[AI_QUEUE_CAP];
    int             head;          /* next dequeue index                     */
    int             tail;          /* next enqueue index                     */
    int             count;         /* current queue size                     */
    pthread_mutex_t mutex;         /* protects queue state                   */
    pthread_cond_t  cond;          /* signals workers on new request         */
    volatile int    shutdown;      /* set to 1 to terminate workers          */
    struct ServerState *srv;       /* back-pointer to server state           */
    char            api_key[128];  /* loaded from config/api_keys.conf       */
} AiWorkerPool;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * ai_pool_init - Initialise the AI worker pool.
 *
 * Starts AI_WORKER_COUNT worker threads, initialises queue, mutex, and cond.
 * Loads API key from config/api_keys.conf (format: ANTHROPIC_API_KEY=...).
 *
 * @pool: Uninitialised AiWorkerPool.
 * @srv:  ServerState pointer for back-reference.
 *
 * Returns 0 on success, -1 on thread creation or config failure.
 */
int ai_pool_init(AiWorkerPool *pool, struct ServerState *srv);

/**
 * ai_pool_submit - Submit an AI completion request to the queue.
 *
 * Non-blocking. If queue is full, request is silently dropped.
 * Thread-safe.
 *
 * @pool: Initialised AiWorkerPool.
 * @req:  Request to enqueue (copied into queue).
 *
 * Returns 0 if enqueued, -1 if dropped (queue full).
 */
int ai_pool_submit(AiWorkerPool *pool, AiRequest *req);

/**
 * ai_call_claude - Make a blocking HTTP POST to Claude API.
 *
 * Builds JSON request body: model, max_tokens, system prompt, user message.
 * Uses libcurl with AI_TIMEOUT_SEC timeout.
 * Parses response and extracts content[0].text into response_out.
 *
 * @context:       User message (document context).
 * @system_prompt: System prompt for Claude.
 * @max_tokens:    Maximum tokens for completion.
 * @api_key:       Anthropic API key.
 * @response_out:  Buffer for completion text.
 * @response_cap:  Size of response_out.
 *
 * Returns 0 on success, -1 on any failure (network, parse, etc.).
 * Never crashes on API errors.
 */
int ai_call_claude(const char *context, const char *system_prompt,
                   int max_tokens, const char *api_key,
                   char *response_out, size_t response_cap);

/**
 * ai_pool_shutdown - Gracefully shut down the worker pool.
 *
 * Sets shutdown flag, broadcasts cond to wake all workers, joins threads.
 *
 * @pool: AiWorkerPool to shut down.
 */
void ai_pool_shutdown(AiWorkerPool *pool);

#endif /* AI_H */
