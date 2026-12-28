#include "core/atomic_io.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void ensure_parent_dirs(const char *path)
{
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path)
        return;
    char buf[1024];
    size_t len = (size_t)(slash - path);
    if (len >= sizeof(buf))
        return;
    memcpy(buf, path, len);
    buf[len] = '\0';

    for (char *p = buf + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            (void)mkdir(buf, 0755);
            *p = '/';
        }
    }
    (void)mkdir(buf, 0755);
}

static void fsync_parent_dir(const char *path)
{
    const char *slash = strrchr(path, '/');
    char dir_buf[1024];
    const char *dir = ".";
    if (slash) {
        size_t len = (size_t)(slash - path);
        if (len == 0) {
            dir = "/";
        } else if (len < sizeof(dir_buf)) {
            memcpy(dir_buf, path, len);
            dir_buf[len] = '\0';
            dir = dir_buf;
        } else {
            return;
        }
    }
    int fd = open(dir, O_RDONLY);
    if (fd >= 0) {
        (void)fsync(fd);
        close(fd);
    }
}

int atomic_write_file(const char *path, const void *data, size_t len)
{
    if (!path || !path[0])
        return -EINVAL;
    if (len > 0 && !data)
        return -EINVAL;

    size_t path_len = strlen(path);
    char *tmp_path = malloc(path_len + 5);
    if (!tmp_path)
        return -ENOMEM;
    memcpy(tmp_path, path, path_len);
    memcpy(tmp_path + path_len, ".tmp", 5);

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp && errno == ENOENT) {
        ensure_parent_dirs(tmp_path);
        fp = fopen(tmp_path, "wb");
    }
    if (!fp) {
        int err = errno ? -errno : -EIO;
        free(tmp_path);
        return err;
    }

    int err = 0;
    if (len > 0 && fwrite(data, 1, len, fp) != len)
        err = errno ? -errno : -EIO;
    if (err == 0 && fflush(fp) != 0)
        err = errno ? -errno : -EIO;
    if (err == 0 && fsync(fileno(fp)) != 0)
        err = errno ? -errno : -EIO;
    if (fclose(fp) != 0 && err == 0)
        err = errno ? -errno : -EIO;

    if (err != 0) {
        unlink(tmp_path);
        free(tmp_path);
        return err;
    }

    if (rename(tmp_path, path) != 0) {
        err = errno ? -errno : -EIO;
        unlink(tmp_path);
        free(tmp_path);
        return err;
    }

    free(tmp_path);
    fsync_parent_dir(path);
    return 0;
}

char *read_entire_file(const char *path, size_t max_bytes, size_t *out_len)
{
    if (out_len)
        *out_len = 0;
    if (!path || !path[0])
        return NULL;

    FILE *fp = fopen(path, "rb");
    if (!fp)
        return NULL;

    size_t cap = 4096;
    if (cap > max_bytes + 1)
        cap = max_bytes + 1;
    char *buf = malloc(cap);
    if (!buf) {
        fclose(fp);
        return NULL;
    }

    size_t len = 0;
    for (;;) {
        if (len + 1 >= cap) {
            if (len >= max_bytes) {
                /* Check if there is still more data beyond max_bytes. */
                int extra = fgetc(fp);
                if (extra != EOF) {
                    free(buf);
                    fclose(fp);
                    return NULL;
                }
                break;
            }
            size_t next_cap = cap * 2;
            if (next_cap > max_bytes + 1)
                next_cap = max_bytes + 1;
            char *grown = realloc(buf, next_cap);
            if (!grown) {
                free(buf);
                fclose(fp);
                return NULL;
            }
            buf = grown;
            cap = next_cap;
        }
        size_t space = cap - len - 1;
        size_t n = fread(buf + len, 1, space, fp);
        len += n;
        if (n < space) {
            if (ferror(fp)) {
                free(buf);
                fclose(fp);
                return NULL;
            }
            break;
        }
    }

    fclose(fp);
    buf[len] = '\0';
    if (out_len)
        *out_len = len;
    return buf;
}
