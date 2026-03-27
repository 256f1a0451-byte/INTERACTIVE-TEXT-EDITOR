/* ai.c — AI completion implementation: non-blocking libcurl POST to
 *        https://api.anthropic.com/v1/messages, 4-thread worker pool,
 *        MSG_AI_COMPLETE_REQ handling and MSG_AI_COMPLETE_RES dispatch.
 *        See CLAUDE.md R1. Failures are silently discarded. */

#include "ai.h"
#include "../common/protocol.h"
#include "../common/utils.h"
#include "../common/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>

/* ── libcurl write callback ───────────────────────────────────────────────── */
typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} CurlBuffer;

static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    CurlBuffer *cb = (CurlBuffer *)userdata;
    size_t total = size * nmemb;
    if (cb->len + total >= cb->cap) {
        total = cb->cap - cb->len - 1;
    }
    memcpy(cb->buf + cb->len, ptr, total);
    cb->len += total;
    cb->buf[cb->len] = '\0';
    return size * nmemb;
}

/* ── Internal: load API key from config file ──────────────────────────────── */
static int load_api_key(char *out, size_t cap)
{
    FILE *fp = fopen("config/api_keys.conf", "r");
    char line[256];

    if (!fp) return -1;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "ANTHROPIC_API_KEY=", 18) == 0) {
            char *val = line + 18;
            size_t len = strlen(val);
            while (len > 0 && (val[len-1] == '\n' || val[len-1] == '\r'))
                val[--len] = '\0';
            snprintf(out, cap, "%s", val);
            fclose(fp);
            return 0;
        }
    }
    fclose(fp);
    return -1;
}

/* ── Worker thread function ───────────────────────────────────────────────── */
static void *ai_worker_fn(void *arg)
{
    AiWorkerPool *pool = (AiWorkerPool *)arg;
    AiRequest req;
    char response[AI_MAX_RESPONSE];
    char json_out[AI_MAX_RESPONSE + 128];

    while (1) {
        pthread_mutex_lock(&pool->mutex);
        while (pool->count == 0 && !pool->shutdown) {
            pthread_cond_wait(&pool->cond, &pool->mutex);
        }
        if (pool->shutdown && pool->count == 0) {
            pthread_mutex_unlock(&pool->mutex);
            break;
        }
        req = pool->queue[pool->head];
        pool->head = (pool->head + 1) % AI_QUEUE_CAP;
        pool->count--;
        pthread_mutex_unlock(&pool->mutex);

        /* Process request */
        memset(response, 0, sizeof(response));
        if (ai_call_claude(req.context, req.system_prompt, req.max_tokens,
                          pool->api_key, response, sizeof(response)) == 0) {
            /* Send response back to client */
            char escaped[AI_MAX_RESPONSE];
            size_t i, j = 0;
            for (i = 0; response[i] && j < sizeof(escaped) - 2; i++) {
                if (response[i] == '"' || response[i] == '\\') escaped[j++] = '\\';
                if (response[i] == '\n') {
                    escaped[j++] = '\\'; escaped[j++] = 'n';
                } else {
                    escaped[j++] = response[i];
                }
            }
            escaped[j] = '\0';
            snprintf(json_out, sizeof(json_out), "{\"completion\":\"%s\"}", escaped);
            send_message(req.client_fd, MSG_AI_COMPLETE_RES, json_out);
        }
        /* On failure, silently discard (per CLAUDE.md R1) */
    }
    return NULL;
}

/* ── API Implementation ───────────────────────────────────────────────────── */

int ai_pool_init(AiWorkerPool *pool, struct ServerState *srv)
{
    int i;
    if (!pool || !srv) return -1;

    memset(pool, 0, sizeof(*pool));
    pool->srv = srv;

    if (load_api_key(pool->api_key, sizeof(pool->api_key)) != 0) {
        fprintf(stderr, "[AI] Warning: No API key found in config/api_keys.conf\n");
    }

    if (pthread_mutex_init(&pool->mutex, NULL) != 0) return -1;
    if (pthread_cond_init(&pool->cond, NULL) != 0) {
        pthread_mutex_destroy(&pool->mutex);
        return -1;
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);

    for (i = 0; i < AI_WORKER_COUNT; i++) {
        if (pthread_create(&pool->workers[i], NULL, ai_worker_fn, pool) != 0) {
            pool->shutdown = 1;
            pthread_cond_broadcast(&pool->cond);
            return -1;
        }
    }
    return 0;
}

int ai_pool_submit(AiWorkerPool *pool, AiRequest *req)
{
    if (!pool || !req) return -1;

    pthread_mutex_lock(&pool->mutex);
    if (pool->count >= AI_QUEUE_CAP) {
        pthread_mutex_unlock(&pool->mutex);
        return -1; /* Queue full, drop request */
    }
    pool->queue[pool->tail] = *req;
    pool->tail = (pool->tail + 1) % AI_QUEUE_CAP;
    pool->count++;
    pthread_cond_signal(&pool->cond);
    pthread_mutex_unlock(&pool->mutex);
    return 0;
}

int ai_call_claude(const char *context, const char *system_prompt,
                   int max_tokens, const char *api_key,
                   char *response_out, size_t response_cap)
{
    CURL *curl;
    CURLcode res;
    struct curl_slist *headers = NULL;
    char *json_body = NULL;
    char auth_header[256];
    CurlBuffer cb;
    char esc_ctx[1024], esc_sys[1024];
    size_t i, j;
    const char *p;

    if (!context || !api_key || !response_out || api_key[0] == '\0') return -1;

    curl = curl_easy_init();
    if (!curl) return -1;

    /* Escape context and system prompt for JSON */
    j = 0;
    for (i = 0; context[i] && j < sizeof(esc_ctx) - 2; i++) {
        if (context[i] == '"' || context[i] == '\\') esc_ctx[j++] = '\\';
        if (context[i] == '\n') { esc_ctx[j++] = '\\'; esc_ctx[j++] = 'n'; }
        else esc_ctx[j++] = context[i];
    }
    esc_ctx[j] = '\0';

    j = 0;
    for (i = 0; system_prompt && system_prompt[i] && j < sizeof(esc_sys) - 2; i++) {
        if (system_prompt[i] == '"' || system_prompt[i] == '\\') esc_sys[j++] = '\\';
        if (system_prompt[i] == '\n') { esc_sys[j++] = '\\'; esc_sys[j++] = 'n'; }
        else esc_sys[j++] = system_prompt[i];
    }
    esc_sys[j] = '\0';

    json_body = malloc(4096);
    if (!json_body) { curl_easy_cleanup(curl); return -1; }

    snprintf(json_body, 4096,
        "{\"model\":\"claude-sonnet-4-20250514\",\"max_tokens\":%d,"
        "\"system\":\"%s\","
        "\"messages\":[{\"role\":\"user\",\"content\":\"%s\"}]}",
        max_tokens > 0 ? max_tokens : 100, esc_sys, esc_ctx);

    cb.buf = malloc(16384);
    if (!cb.buf) { free(json_body); curl_easy_cleanup(curl); return -1; }
    cb.len = 0;
    cb.cap = 16384;

    snprintf(auth_header, sizeof(auth_header), "x-api-key: %s", api_key);
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth_header);
    headers = curl_slist_append(headers, "anthropic-version: 2023-06-01");

    curl_easy_setopt(curl, CURLOPT_URL, "https://api.anthropic.com/v1/messages");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &cb);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)AI_TIMEOUT_SEC);

    res = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    free(json_body);

    if (res != CURLE_OK) {
        free(cb.buf);
        return -1;
    }

    /* Parse response: extract content[0].text */
    p = strstr(cb.buf, "\"text\":\"");
    if (p) {
        p += 8;
        j = 0;
        while (*p && *p != '"' && j < response_cap - 1) {
            if (*p == '\\' && *(p+1)) {
                p++;
                if (*p == 'n') response_out[j++] = '\n';
                else if (*p == 't') response_out[j++] = '\t';
                else response_out[j++] = *p;
            } else {
                response_out[j++] = *p;
            }
            p++;
        }
        response_out[j] = '\0';
    } else {
        response_out[0] = '\0';
    }

    free(cb.buf);
    return (response_out[0] != '\0') ? 0 : -1;
}

void ai_pool_shutdown(AiWorkerPool *pool)
{
    int i;
    if (!pool) return;

    pthread_mutex_lock(&pool->mutex);
    pool->shutdown = 1;
    pthread_cond_broadcast(&pool->cond);
    pthread_mutex_unlock(&pool->mutex);

    for (i = 0; i < AI_WORKER_COUNT; i++) {
        pthread_join(pool->workers[i], NULL);
    }

    pthread_mutex_destroy(&pool->mutex);
    pthread_cond_destroy(&pool->cond);
    curl_global_cleanup();
}
