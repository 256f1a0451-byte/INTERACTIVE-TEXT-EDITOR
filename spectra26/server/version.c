/* version.c — Version history implementation: PieceTable serialisation to
 *             .snap files, 5-minute autosave_thread, revert broadcast,
 *             50-version LRU eviction for auto-saves. See CLAUDE.md R2. */

#include "version.h"
#include "../common/utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static int ensure_dir(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0) return S_ISDIR(st.st_mode) ? 0 : -1;
    if (mkdir(path, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static void sanitize_label(const char *label, char *out, size_t cap)
{
    size_t i, j = 0;
    for (i = 0; label[i] && j < cap - 1; i++) {
        char c = label[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out[j++] = c;
        }
    }
    out[j] = '\0';
    if (j == 0) snprintf(out, cap, "unnamed");
}

static int cmp_entry_ts(const void *a, const void *b)
{
    const VersionEntry *ea = (const VersionEntry *)a;
    const VersionEntry *eb = (const VersionEntry *)b;
    if (ea->lamport_ts < eb->lamport_ts) return -1;
    if (ea->lamport_ts > eb->lamport_ts) return 1;
    return 0;
}

static int parse_snap_filename(const char *name, uint64_t *ts, char *label, size_t cap)
{
    const char *p;
    char *endptr;
    size_t ext_pos;

    *ts = strtoull(name, &endptr, 10);
    if (endptr == name || *endptr != '_') return -1;
    p = endptr + 1;
    ext_pos = strlen(p);
    if (ext_pos < 5 || strcmp(p + ext_pos - 5, ".snap") != 0) return -1;
    snprintf(label, cap, "%.*s", (int)(ext_pos - 5), p);
    return 0;
}

/* ── API Implementation ───────────────────────────────────────────────────── */

int version_init(VersionStore *vs, const char *doc_id, const char *base_dir)
{
    char doc_dir[512];
    DIR *dir;
    struct dirent *ent;
    struct stat st;

    if (!vs || !doc_id || !base_dir) return -1;
    memset(vs, 0, sizeof(*vs));
    snprintf(vs->doc_id, sizeof(vs->doc_id), "%s", doc_id);
    snprintf(vs->base_dir, sizeof(vs->base_dir), "%s", base_dir);

    if (pthread_mutex_init(&vs->mutex, NULL) != 0) return -1;
    if (ensure_dir(base_dir) != 0) return -1;

    snprintf(doc_dir, sizeof(doc_dir), "%s/%s", base_dir, doc_id);
    if (ensure_dir(doc_dir) != 0) return -1;

    dir = opendir(doc_dir);
    if (!dir) return -1;

    while ((ent = readdir(dir)) != NULL && vs->count < VERSION_MAX_ENTRIES) {
        uint64_t ts;
        char label[41];
        if (parse_snap_filename(ent->d_name, &ts, label, sizeof(label)) != 0)
            continue;

        snprintf(vs->entries[vs->count].filepath, 256, "%s/%s", doc_dir, ent->d_name);
        if (stat(vs->entries[vs->count].filepath, &st) == 0) {
            vs->entries[vs->count].lamport_ts = ts;
            snprintf(vs->entries[vs->count].label, 41, "%s", label);
            vs->entries[vs->count].size_bytes = (size_t)st.st_size;
            vs->entries[vs->count].saved_at = st.st_mtime;
            vs->count++;
        }
    }
    closedir(dir);
    qsort(vs->entries, (size_t)vs->count, sizeof(VersionEntry), cmp_entry_ts);
    return 0;
}

int version_save(VersionStore *vs, Document *doc, const char *label,
                 const char *author)
{
    uint8_t *snap = NULL;
    size_t snap_len;
    char sanitized[41], filename[128], filepath[512];
    FILE *fp;
    int i, oldest_auto = -1;

    if (!vs || !doc || !label || !author) return -1;
    pthread_mutex_lock(&vs->mutex);

    /* Evict oldest auto-save if at capacity */
    if (vs->count >= VERSION_MAX_ENTRIES) {
        for (i = 0; i < vs->count; i++) {
            if (strcmp(vs->entries[i].label, "auto") == 0) {
                oldest_auto = i;
                break;
            }
        }
        if (oldest_auto >= 0) {
            unlink(vs->entries[oldest_auto].filepath);
            memmove(&vs->entries[oldest_auto], &vs->entries[oldest_auto + 1],
                    sizeof(VersionEntry) * (size_t)(vs->count - oldest_auto - 1));
            vs->count--;
        } else {
            pthread_mutex_unlock(&vs->mutex);
            return -1; /* all are named saves, cannot evict */
        }
    }

    if (doc_get_snapshot(doc, &snap, &snap_len) != 0) {
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }

    sanitize_label(label, sanitized, sizeof(sanitized));
    snprintf(filename, sizeof(filename), "%llu_%s.snap",
             (unsigned long long)doc->clock.value, sanitized);
    snprintf(filepath, sizeof(filepath), "%s/%s/%s",
             vs->base_dir, vs->doc_id, filename);

    fp = fopen(filepath, "wb");
    if (!fp) {
        free(snap);
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }
    if (fwrite(snap, 1, snap_len, fp) != snap_len) {
        fclose(fp);
        free(snap);
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }
    fclose(fp);

    vs->entries[vs->count].lamport_ts = doc->clock.value;
    snprintf(vs->entries[vs->count].label, 41, "%s", sanitized);
    snprintf(vs->entries[vs->count].author, 64, "%s", author);
    vs->entries[vs->count].saved_at = time(NULL);
    snprintf(vs->entries[vs->count].filepath, 256, "%s", filepath);
    vs->entries[vs->count].size_bytes = snap_len;
    vs->count++;

    free(snap);
    pthread_mutex_unlock(&vs->mutex);
    return 0;
}

void version_list(VersionStore *vs, VersionEntry *out, int *count_out)
{
    if (!vs || !out || !count_out) return;
    pthread_mutex_lock(&vs->mutex);
    memcpy(out, vs->entries, sizeof(VersionEntry) * (size_t)vs->count);
    *count_out = vs->count;
    pthread_mutex_unlock(&vs->mutex);
}

int version_load(VersionStore *vs, int index, uint8_t **out, size_t *out_len)
{
    FILE *fp;
    size_t sz;

    if (!vs || !out || !out_len) return -1;
    pthread_mutex_lock(&vs->mutex);

    if (index < 0 || index >= vs->count) {
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }

    fp = fopen(vs->entries[index].filepath, "rb");
    if (!fp) {
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }

    fseek(fp, 0, SEEK_END);
    sz = (size_t)ftell(fp);
    fseek(fp, 0, SEEK_SET);

    *out = malloc(sz);
    if (!*out) {
        fclose(fp);
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }

    if (fread(*out, 1, sz, fp) != sz) {
        free(*out);
        *out = NULL;
        fclose(fp);
        pthread_mutex_unlock(&vs->mutex);
        return -1;
    }
    fclose(fp);
    *out_len = sz;

    pthread_mutex_unlock(&vs->mutex);
    return 0;
}

int version_revert(VersionStore *vs, Document *doc, int index)
{
    uint8_t *snap = NULL;
    size_t snap_len;

    if (!vs || !doc) return -1;

    /* Safety: save current state before reverting */
    version_save(vs, doc, "pre-revert", "server");

    if (version_load(vs, index, &snap, &snap_len) != 0) return -1;

    if (doc_load_snapshot(doc, snap, snap_len) != 0) {
        free(snap);
        return -1;
    }
    free(snap);
    return 0;
}

void *version_autosave_thread(void *arg)
{
    VersionAutosaveArgs *args = (VersionAutosaveArgs *)arg;
    int elapsed = 0;

    while (!(*args->shutdown)) {
        sleep(1);
        elapsed++;
        if (elapsed >= VERSION_AUTOSAVE_SEC) {
            version_save(args->vs, args->doc, "auto", "server");
            elapsed = 0;
        }
    }
    return NULL;
}

void version_destroy(VersionStore *vs)
{
    if (!vs) return;
    pthread_mutex_destroy(&vs->mutex);
}
