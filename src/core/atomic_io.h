#ifndef SPOTIPLAY_ATOMIC_IO_H
#define SPOTIPLAY_ATOMIC_IO_H

#include <stddef.h>

/* Safely write data to <path>.tmp, fflush + fsync + close, then rename onto <path>.
 * Returns 0 on success, negative errno on failure. */
int atomic_write_file(const char *path, const void *data, size_t len);

/* Read an entire file up to max_bytes into a newly allocated NUL-terminated buffer.
 * Caller owns the returned buffer and must free() it. Returns NULL on error. */
char *read_entire_file(const char *path, size_t max_bytes, size_t *out_len);

#endif /* SPOTIPLAY_ATOMIC_IO_H */
