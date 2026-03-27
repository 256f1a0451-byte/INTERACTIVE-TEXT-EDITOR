/* media.h — Media upload/storage declarations: receive binary payload,
 *           store under server/data/media/{doc_id}/, serve path back.
 *           Max 50MB per file. Supported: png/jpg/gif/bmp/mp4/mkv/avi/webm.
 *           See CLAUDE.md R5. */

#ifndef MEDIA_H
#define MEDIA_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* ── Constants ────────────────────────────────────────────────────────────── */
#define MEDIA_MAX_SIZE     (50*1024*1024)  /* 50MB max upload size            */
#define MEDIA_BASE_DIR     "server/data/media"

/* ── MediaEntry — metadata for one uploaded file ──────────────────────────── */
typedef struct {
    char   filename[256];          /* original filename                       */
    char   server_path[512];       /* full server storage path                */
    char   mime_type[64];          /* MIME type (e.g., "image/png")           */
    size_t size_bytes;             /* file size in bytes                      */
    time_t uploaded_at;            /* upload timestamp                        */
} MediaEntry;

/* ── API ─────────────────────────────────────────────────────────────────── */

/**
 * media_store - Store uploaded media file to disk.
 *
 * Validates:
 *   - Filename: no path traversal (rejects if contains "/" or "..")
 *   - Extension: must be supported (png, jpg, jpeg, gif, bmp, mp4, mkv, avi, webm)
 *   - Size: must be <= 50MB
 *
 * Creates server/data/media/{doc_id}/ directory if not exists.
 * Writes data to server/data/media/{doc_id}/{filename}.
 *
 * @doc_id:          Document identifier.
 * @filename:        Original filename from client.
 * @data:            Binary file data.
 * @len:             Length of data in bytes.
 * @server_path_out: Buffer to receive the full server storage path.
 * @path_cap:        Capacity of server_path_out.
 *
 * Returns 0 on success, -1 on validation failure or I/O error.
 */
int media_store(const char *doc_id, const char *filename,
                const uint8_t *data, size_t len,
                char *server_path_out, size_t path_cap);

/**
 * media_get_mime - Get MIME type string for a filename.
 *
 * Based on file extension:
 *   .png         -> "image/png"
 *   .jpg, .jpeg  -> "image/jpeg"
 *   .gif         -> "image/gif"
 *   .bmp         -> "image/bmp"
 *   .mp4         -> "video/mp4"
 *   .mkv         -> "video/x-matroska"
 *   .avi         -> "video/x-msvideo"
 *   .webm        -> "video/webm"
 *
 * @filename: Filename with extension.
 *
 * Returns MIME type string, or NULL for unsupported types.
 */
const char *media_get_mime(const char *filename);

/**
 * media_validate_filename - Check if filename is safe for storage.
 *
 * Rejects filenames containing:
 *   - Path traversal sequences: "/", "..", "\\"
 *   - Null bytes or other control characters
 *   - Empty or too long (>255 chars)
 *
 * @filename: Filename to validate.
 *
 * Returns 0 if safe, -1 if unsafe.
 */
int media_validate_filename(const char *filename);

/**
 * media_is_supported_ext - Check if file extension is supported.
 *
 * @filename: Filename with extension.
 *
 * Returns 1 if supported, 0 if not.
 */
int media_is_supported_ext(const char *filename);

#endif /* MEDIA_H */
