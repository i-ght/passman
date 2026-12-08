#ifndef FILEIO_H
#define FILEIO_H

#include <stdint.h>
#include <sys/types.h>

/*
 * fileio: small, careful filesystem helpers.
 *
 * Nothing here follows symlinks: a symlink is reported as PATH_KIND_OTHER or refused.
 * Nothing here exits; every function returns an enum. Each *_str() turns a result
 * into a short message for panic2().
 *
 * Example:
 *     const enum FileWriteResult w = file_write_exact(path, data, len);
 *     if (w != FILE_WRITE_OK) {
 *         panic2(path, file_write_str(w));
 *     }
 */

enum JoinPathResult {
    JOIN_PATH_OK,
    JOIN_PATH_ERR_TOO_LONG
};

enum PathKind {
    PATH_KIND_ABSENT,
    PATH_KIND_FILE,
    PATH_KIND_DIR,
    PATH_KIND_OTHER,   /* symlink, socket, ... */
    PATH_KIND_ERR
};

enum DirCheckResult {
    DIR_CHECK_PRIVATE,
    DIR_CHECK_ERR_STAT,
    DIR_CHECK_ERR_NOT_DIR,   /* includes symlinks */
    DIR_CHECK_ERR_NOT_OWNER,
    DIR_CHECK_ERR_MODE       /* group/other have some access */
};

enum FileSizeResult {
    FILE_SIZE_OK,
    FILE_SIZE_ERR_STAT,
    FILE_SIZE_ERR_NOT_REGULAR,
    FILE_SIZE_ERR_MISMATCH
};

enum FileReadResult {
    FILE_READ_OK,
    FILE_READ_ERR_OPEN,
    FILE_READ_ERR_SHORT,
    FILE_READ_ERR_CLOSE
};

enum FileWriteResult {
    FILE_WRITE_OK,
    FILE_WRITE_ERR_PATH,
    FILE_WRITE_ERR_OPEN,
    FILE_WRITE_ERR_CHMOD,
    FILE_WRITE_ERR_WRITE,
    FILE_WRITE_ERR_SYNC,
    FILE_WRITE_ERR_CLOSE,
    FILE_WRITE_ERR_RENAME
};

enum MkdirsResult {
    MKDIRS_OK,
    MKDIRS_ERR_PATH,
    MKDIRS_ERR_MKDIR,
    MKDIRS_ERR_NOT_DIR
};

/*
 * join_path - out = a + "/" + b.
 *
 * out: PATH_MAX bytes. On JOIN_PATH_ERR_TOO_LONG its contents are unspecified.
 *
 * Example:
 *     char path[PATH_MAX];
 *     if (join_path(path, root, ".head") != JOIN_PATH_OK) { ... }
 */
enum JoinPathResult join_path(char out[], const char* a, const char* b);

/*
 * path_kind - what is at path (lstat; symlinks are not followed).
 *
 * A missing parent ("file/child" where "file" is a file) counts as PATH_KIND_ABSENT.
 */
enum PathKind path_kind(const char* path);

/* dir_check_private - path is a real directory, owned by us, with no group/other permission bits (e.g. 0700). */
enum DirCheckResult dir_check_private(const char* path);

/* file_check_size - path is a regular file of exactly size bytes. */
enum FileSizeResult file_check_size(const char* path, off_t size);

/* file_get_size - *size = size of the regular file at path. *size untouched on error. */
enum FileSizeResult file_get_size(const char* path, off_t* size);

/*
 * file_read_exact - read exactly len bytes from the start of path into data.
 *
 * FILE_READ_ERR_SHORT if the file has fewer bytes. Extra bytes are ignored, so pair
 * with file_check_size() when the size must match.
 */
enum FileReadResult file_read_exact(const char* path, uint8_t data[], uint32_t len);

/*
 * file_write_exact - atomically replace path with data[0..len).
 *
 * Writes "<dir>/.<name>.tmp" (mode 0600), fsyncs it, renames it over path, fsyncs dir.
 * A crash leaves either the old file or the new one, never half of one. The temp file
 * is removed on failure.
 */
enum FileWriteResult file_write_exact(const char* path, const uint8_t data[], uint32_t len);

/*
 * mkdir_parents - create the folders leading up to the last part of rel, under root.
 *
 * Mode 0700. Existing folders are fine; an existing file in the way is
 * MKDIRS_ERR_NOT_DIR. The last part of rel itself is not created.
 *
 * Example:
 *     mkdir_parents("/v", "email/work/gmail");   creates /v/email and /v/email/work
 */
enum MkdirsResult mkdir_parents(const char* root, const char* rel);

/*
 * remove_empty_parents - undo mkdir_parents after the last part of rel was deleted.
 *
 * Climbs from rel's parent towards root, removing folders while they are empty.
 * Never removes root. Best effort: stops quietly at the first folder it cannot remove.
 */
void remove_empty_parents(const char* root, const char* rel);

/* *_str - short human-readable description of a result. Never NULL. */
const char* dir_check_str(enum DirCheckResult r);
const char* file_size_str(enum FileSizeResult r);
const char* file_read_str(enum FileReadResult r);
const char* file_write_str(enum FileWriteResult r);
const char* mkdirs_str(enum MkdirsResult r);

#endif
