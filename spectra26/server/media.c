/* media.c — Media upload/storage implementation: receive MSG_MEDIA_UPLOAD,
 * write to server/data/media/{doc_id}/{filename},
 * reply MSG_MEDIA_READY with stored server_path. See CLAUDE.md R5. */

#include "media.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

/* ── Extension to MIME type mapping ───────────────────────────────────────── */
static const struct {
    const char *ext;
    const char *mime;
} mime_map[] = {
    { ".png",  "image/png"         },
    { ".jpg",  "image/jpeg"        },
    { ".jpeg", "image/jpeg"        },
    { ".gif",  "image/gif"         },
    { ".bmp",  "image/bmp"         },
    { ".mp4",  "video/mp4"         },
    { ".mkv",  "video/x-matroska"  },
    { ".avi",  "video/x-msvideo"   },
    { ".webm", "video/webm"        },
    { NULL,    NULL                }
};

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static int ensure_dir(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static const char *get_extension(const char *filename)
{
    const char *dot = strrchr(filename, '.');
    return dot ? dot : "";
}

static int strcasecmp_ext(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (*b + 32) : *b;
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return *a - *b;
}

/* ── API Implementation ───────────────────────────────────────────────────── */

int media_validate_filename(const char *filename)
{
    size_t len, i;

    if (!filename || filename[0] == '\0') {
        return -1;
    }

    len = strlen(filename);
    if (len > 255) {
        return -1;
    }

    /* Check for path traversal and dangerous characters */
    if (strstr(filename, "..") != NULL) return -1;
    if (strchr(filename, '/') != NULL) return -1;
    if (strchr(filename, '\\') != NULL) return -1;

    /* Check for control characters and null bytes */
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)filename[i];
        if (c < 32 || c == 127) return -1;
    }

    return 0;
}

int media_is_supported_ext(const char *filename)
{
    const char *ext;
    int i;

    if (!filename) return 0;

    ext = get_extension(filename);
    if (!ext || ext[0] == '\0') return 0;

    for (i = 0; mime_map[i].ext != NULL; i++) {
        if (strcasecmp_ext(ext, mime_map[i].ext) == 0) {
            return 1;
        }
    }
    return 0;
}

const char *media_get_mime(const char *filename)
{
    const char *ext;
    int i;

    if (!filename) return NULL;

    ext = get_extension(filename);
    if (!ext || ext[0] == '\0') return NULL;

    for (i = 0; mime_map[i].ext != NULL; i++) {
        if (strcasecmp_ext(ext, mime_map[i].ext) == 0) {
            return mime_map[i].mime;
        }
    }
    return NULL;
}

int media_store(const char *doc_id, const char *filename,
                const uint8_t *data, size_t len,
                char *server_path_out, size_t path_cap)
{
    /* FIXED: Increased full_path buffer to 1024 to guarantee no truncation */
    char dir_path[512], full_path[1024];
    FILE *fp;

    if (!doc_id || !filename || !data || !server_path_out) {
        return -1;
    }

    /* Validate filename */
    if (media_validate_filename(filename) != 0) {
        fprintf(stderr, "[MEDIA] Invalid filename: %s\n", filename);
        return -1;
    }

    /* Validate extension */
    if (!media_is_supported_ext(filename)) {
        fprintf(stderr, "[MEDIA] Unsupported file type: %s\n", filename);
        return -1;
    }

    /* Validate size */
    if (len > MEDIA_MAX_SIZE) {
        fprintf(stderr, "[MEDIA] File too large: %zu bytes (max %d)\n",
                len, MEDIA_MAX_SIZE);
        return -1;
    }

    /* Create base directory if needed */
    if (ensure_dir(MEDIA_BASE_DIR) != 0) {
        fprintf(stderr, "[MEDIA] Failed to create base dir: %s\n", MEDIA_BASE_DIR);
        return -1;
    }

    /* Create doc-specific directory */
    snprintf(dir_path, sizeof(dir_path), "%s/%s", MEDIA_BASE_DIR, doc_id);
    if (ensure_dir(dir_path) != 0) {
        fprintf(stderr, "[MEDIA] Failed to create doc dir: %s\n", dir_path);
        return -1;
    }

    /* Build full path */
    snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, filename);

    /* Write file */
    fp = fopen(full_path, "wb");
    if (!fp) {
        fprintf(stderr, "[MEDIA] Failed to create file: %s\n", full_path);
        return -1;
    }

    if (fwrite(data, 1, len, fp) != len) {
        fprintf(stderr, "[MEDIA] Failed to write file: %s\n", full_path);
        fclose(fp);
        return -1;
    }

    fclose(fp);

    /* Copy path to output safely */
    strncpy(server_path_out, full_path, path_cap - 1);
    server_path_out[path_cap - 1] = '\0';

    fprintf(stderr, "[MEDIA] Stored: %s (%zu bytes)\n", full_path, len);
    return 0;
}