
#include "fileio.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum JoinPathResult join_path(char out[], const char* a, const char* b)
{
    const int writ = snprintf(out, PATH_MAX, "%s/%s", a, b);
    if (writ < 0 || writ >= PATH_MAX) {
        return JOIN_PATH_ERR_TOO_LONG;
    }
    return JOIN_PATH_OK;
}

enum PathKind path_kind(const char* path)
{
    struct stat st = {0};
    if (lstat(path, &st) != 0) {
        return (errno == ENOENT || errno == ENOTDIR) ? PATH_KIND_ABSENT : PATH_KIND_ERR;
    }
    if (S_ISREG(st.st_mode)) {
        return PATH_KIND_FILE;
    }
    if (S_ISDIR(st.st_mode)) {
        return PATH_KIND_DIR;
    }
    return PATH_KIND_OTHER;
}

enum DirCheckResult dir_check_private(const char* path)
{
    struct stat st = {0};
    if (lstat(path, &st) != 0) {
        return DIR_CHECK_ERR_STAT;
    }
    if (!S_ISDIR(st.st_mode)) {
        return DIR_CHECK_ERR_NOT_DIR;
    }
    if (st.st_uid != geteuid()) {
        return DIR_CHECK_ERR_NOT_OWNER;
    }
    if ((st.st_mode & 077) != 0) {
        return DIR_CHECK_ERR_MODE;
    }
    return DIR_CHECK_PRIVATE;
}

enum FileSizeResult file_get_size(const char* path, off_t* size)
{
    struct stat st = {0};
    if (lstat(path, &st) != 0) {
        return FILE_SIZE_ERR_STAT;
    }
    if (!S_ISREG(st.st_mode)) {
        return FILE_SIZE_ERR_NOT_REGULAR;
    }
    *size = st.st_size;
    return FILE_SIZE_OK;
}

enum FileSizeResult file_check_size(const char* path, off_t size)
{
    off_t actual = 0;
    const enum FileSizeResult r = file_get_size(path, &actual);
    if (r != FILE_SIZE_OK) {
        return r;
    }
    if (actual != size) {
        return FILE_SIZE_ERR_MISMATCH;
    }
    return FILE_SIZE_OK;
}

enum FileReadResult file_read_exact(const char* path, uint8_t data[], uint32_t len)
{
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd == -1) {
        return FILE_READ_ERR_OPEN;
    }

    uint32_t got = 0;
    while (got < len) {
        const ssize_t r = read(fd, data + got, len - got);
        if (r == -1 && errno == EINTR) {
            continue;
        }
        if (r <= 0) {
            break;
        }
        got += (uint32_t)r;
    }

    if (close(fd) != 0) {
        return FILE_READ_ERR_CLOSE;
    }
    if (got != len) {
        return FILE_READ_ERR_SHORT;
    }
    return FILE_READ_OK;
}

/* Splits path at its last '/'. dir gets "." if there is none. */
static enum JoinPathResult split_path(const char* path, char dir[PATH_MAX], const char** base)
{
    const char* slash = strrchr(path, '/');
    if (slash == NULL) {
        dir[0] = '.';
        dir[1] = '\0';
        *base = path;
        return JOIN_PATH_OK;
    }

    const size_t dlen = (size_t)(slash - path);
    if (dlen + 1 > PATH_MAX) {
        return JOIN_PATH_ERR_TOO_LONG;
    }
    memcpy(dir, path, dlen);
    dir[dlen] = '\0';
    *base = slash + 1;
    return JOIN_PATH_OK;
}

static enum FileWriteResult write_all(int fd, const uint8_t data[], uint32_t len)
{
    uint32_t done = 0;
    while (done < len) {
        const ssize_t w = write(fd, data + done, len - done);
        if (w == -1 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            return FILE_WRITE_ERR_WRITE;
        }
        done += (uint32_t)w;
    }
    return FILE_WRITE_OK;
}

static enum FileWriteResult fsync_dir(const char* dir)
{
    const int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd == -1) {
        return FILE_WRITE_ERR_SYNC;
    }
    const int synced = fsync(fd);
    const int closed = close(fd);
    if (synced != 0 || closed != 0) {
        return FILE_WRITE_ERR_SYNC;
    }
    return FILE_WRITE_OK;
}

/* Writes data to tmp and fsyncs it. Does not rename or clean up. */
static enum FileWriteResult write_temp(const char* tmp, const uint8_t data[], uint32_t len)
{
    /* 0600 for new files; fchmod tightens a stale temp left by a crash. */
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd == -1) {
        return FILE_WRITE_ERR_OPEN;
    }

    enum FileWriteResult r = FILE_WRITE_OK;
    if (fchmod(fd, 0600) == -1) {
        r = FILE_WRITE_ERR_CHMOD;
    } else {
        r = write_all(fd, data, len);
    }
    if (r == FILE_WRITE_OK && fsync(fd) != 0) {
        r = FILE_WRITE_ERR_SYNC;
    }
    if (close(fd) != 0 && r == FILE_WRITE_OK) {
        r = FILE_WRITE_ERR_CLOSE;
    }
    return r;
}

enum FileWriteResult file_write_exact(const char* path, const uint8_t data[], uint32_t len)
{
    char dir[PATH_MAX];
    const char* base = NULL;
    if (split_path(path, dir, &base) != JOIN_PATH_OK) {
        return FILE_WRITE_ERR_PATH;
    }

    char tmp[PATH_MAX];
    const int writ = snprintf(tmp, sizeof tmp, "%s/.%s.tmp", dir, base);
    if (writ < 0 || writ >= (int)sizeof tmp) {
        return FILE_WRITE_ERR_PATH;
    }

    enum FileWriteResult r = write_temp(tmp, data, len);
    if (r == FILE_WRITE_OK && rename(tmp, path) != 0) {
        r = FILE_WRITE_ERR_RENAME;
    }
    if (r != FILE_WRITE_OK) {
        (void)unlink(tmp); /* best effort; may not exist */
        return r;
    }
    return fsync_dir(dir);
}

/* Creates root/rel if missing; it must end up a real directory. */
static enum MkdirsResult mkdir_one(const char* root, const char* rel)
{
    char path[PATH_MAX];
    if (join_path(path, root, rel) != JOIN_PATH_OK) {
        return MKDIRS_ERR_PATH;
    }
    if (mkdir(path, 0700) == 0) {
        return MKDIRS_OK;
    }
    if (errno != EEXIST) {
        return MKDIRS_ERR_MKDIR;
    }
    return path_kind(path) == PATH_KIND_DIR ? MKDIRS_OK : MKDIRS_ERR_NOT_DIR;
}

enum MkdirsResult mkdir_parents(const char* root, const char* rel)
{
    char buf[PATH_MAX];
    const int writ = snprintf(buf, sizeof buf, "%s", rel);
    if (writ < 0 || writ >= (int)sizeof buf) {
        return MKDIRS_ERR_PATH;
    }

    for (char* slash = strchr(buf, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        const enum MkdirsResult r = mkdir_one(root, buf);
        *slash = '/';
        if (r != MKDIRS_OK) {
            return r;
        }
    }
    return MKDIRS_OK;
}

void remove_empty_parents(const char* root, const char* rel)
{
    char buf[PATH_MAX];
    const int writ = snprintf(buf, sizeof buf, "%s", rel);
    if (writ < 0 || writ >= (int)sizeof buf) {
        return;
    }

    for (char* slash = strrchr(buf, '/'); slash != NULL; slash = strrchr(buf, '/')) {
        *slash = '\0';
        char path[PATH_MAX];
        if (join_path(path, root, buf) != JOIN_PATH_OK || rmdir(path) != 0) {
            return; /* not empty, or gone: stop climbing */
        }
    }
}

const char* dir_check_str(enum DirCheckResult r)
{
    switch (r) {
    case DIR_CHECK_PRIVATE:       return "ok";
    case DIR_CHECK_ERR_STAT:      return "could not stat";
    case DIR_CHECK_ERR_NOT_DIR:   return "not a directory (or is a symlink)";
    case DIR_CHECK_ERR_NOT_OWNER: return "not owned by you";
    case DIR_CHECK_ERR_MODE:      return "accessible by group or others; chmod 700 it";
    }
    return "unknown error";
}

const char* file_size_str(enum FileSizeResult r)
{
    switch (r) {
    case FILE_SIZE_OK:              return "ok";
    case FILE_SIZE_ERR_STAT:        return "missing or unreadable";
    case FILE_SIZE_ERR_NOT_REGULAR: return "not a regular file";
    case FILE_SIZE_ERR_MISMATCH:    return "wrong size";
    }
    return "unknown error";
}

const char* file_read_str(enum FileReadResult r)
{
    switch (r) {
    case FILE_READ_OK:        return "ok";
    case FILE_READ_ERR_OPEN:  return "could not open";
    case FILE_READ_ERR_SHORT: return "could not read all bytes";
    case FILE_READ_ERR_CLOSE: return "could not close";
    }
    return "unknown error";
}

const char* file_write_str(enum FileWriteResult r)
{
    switch (r) {
    case FILE_WRITE_OK:         return "ok";
    case FILE_WRITE_ERR_PATH:   return "path too long";
    case FILE_WRITE_ERR_OPEN:   return "could not open";
    case FILE_WRITE_ERR_CHMOD:  return "could not set permissions";
    case FILE_WRITE_ERR_WRITE:  return "could not write all bytes";
    case FILE_WRITE_ERR_SYNC:   return "could not sync to disk";
    case FILE_WRITE_ERR_CLOSE:  return "could not close";
    case FILE_WRITE_ERR_RENAME: return "could not move into place";
    }
    return "unknown error";
}

const char* mkdirs_str(enum MkdirsResult r)
{
    switch (r) {
    case MKDIRS_OK:          return "ok";
    case MKDIRS_ERR_PATH:    return "path too long";
    case MKDIRS_ERR_MKDIR:   return "could not create folder";
    case MKDIRS_ERR_NOT_DIR: return "a parent exists but is not a folder";
    }
    return "unknown error";
}
