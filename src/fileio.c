#include "fileio.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* out must be PATH_MAX bytes. */
bool join_path(char out[], const char* a, const char* b)
{
    const int writ = snprintf(out, PATH_MAX, "%s/%s", a, b);
    return writ >= 0 && writ < PATH_MAX;
}

bool file_has_size(const char* path, off_t size)
{
    struct stat st = {0};
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == size;
}

/* True if path is a real directory (not a symlink) owned by us with no group/other access. */
bool dir_is_private(const char* path)
{
    struct stat st = {0};
    return lstat(path, &st) == 0
        && S_ISDIR(st.st_mode)
        && st.st_uid == geteuid()
        && (st.st_mode & 077) == 0;
}

bool file_read_exact(const char* path, uint8_t data[], uint32_t len)
{
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }

    bool ok = fread(data, 1, len, file) == len;
    ok = (fclose(file) == 0) && ok;
    return ok;
}

bool file_write_exact(const char* path, const uint8_t data[], uint32_t len)
{
    /* 0600 for new files; fchmod tightens files that already existed. */
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd == -1) {
        return false;
    }
    if (fchmod(fd, 0600) == -1) {
        close(fd);
        return false;
    }

    FILE* file = fdopen(fd, "wb");
    if (file == NULL) {
        close(fd);
        return false;
    }

    bool ok = fwrite(data, 1, len, file) == len;
    ok = (fclose(file) == 0) && ok;
    return ok;
}
