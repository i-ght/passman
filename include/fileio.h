#ifndef FILEIO_H
#define FILEIO_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

bool join_path(char out[], const char* a, const char* b);
bool dir_is_private(const char* path);
bool file_has_size(const char* path, off_t size);
bool file_read_exact(const char* path, uint8_t data[], uint32_t len);
bool file_write_exact(const char* path, const uint8_t data[], uint32_t len);

#endif
