/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: local backend. Performs requests with ordinary POSIX calls on this node.
 * Used directly by the loopback proxy (M0.2/M0.3) and by the exporter (M0.5).
 *
 * Blocking calls are bounded with TimerTimeout(): it arms a kernel timeout for the next
 * blocking kernel call of this thread (the MsgSend to the device's resource manager), so a
 * stuck device releases the worker with ETIMEDOUT. open() is several kernel calls, so only
 * its first one is covered; the proxy's own deadline still bounds what the client sees.
 */
#include <dirent.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/stat.h>

#include "wire.h"

#define LOCAL_MAX_HANDLES 256

struct local_session {
    pthread_mutex_t lock;
    int  fd[LOCAL_MAX_HANDLES];      /* -1 = free */
    char *path[LOCAL_MAX_HANDLES];   /* path-only handles (no access) and directories */
    DIR  *dir[LOCAL_MAX_HANDLES];    /* directories: opened on the first READDIR */
    struct dirent *pend[LOCAL_MAX_HANDLES]; /* entry that did not fit in the last reply */
    int  count;
};

uint64_t sp_now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

struct local_session *local_session_new(void)
{
    struct local_session *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    if (pthread_mutex_init(&s->lock, NULL) != 0) {
        free(s);
        return NULL;
    }
    for (int i = 0; i < LOCAL_MAX_HANDLES; i++) {
        s->fd[i] = -1;
    }
    return s;
}

void local_session_free(struct local_session *s)
{
    if (s == NULL) {
        return;
    }
    for (int i = 0; i < LOCAL_MAX_HANDLES; i++) {
        if (s->fd[i] >= 0) {
            (void)close(s->fd[i]);
        }
        if (s->dir[i] != NULL) {
            (void)closedir(s->dir[i]);
        }
        free(s->pend[i]);
        free(s->path[i]);
    }
    (void)pthread_mutex_destroy(&s->lock);
    free(s);
}

int local_session_open_count(struct local_session *s)
{
    (void)pthread_mutex_lock(&s->lock);
    int n = s->count;
    (void)pthread_mutex_unlock(&s->lock);
    return n;
}

/* Arm a kernel timeout for this thread's next blocking call. */
static void arm_deadline(uint32_t ms)
{
    if (ms == 0) {
        return;
    }
    uint64_t ns = (uint64_t)ms * 1000000u;
    (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
}

static void disarm_deadline(void)
{
    (void)TimerTimeout(CLOCK_MONOTONIC, 0, NULL, NULL, NULL);
}

/* Copy a NUL-terminated path out of a request payload. */
static int req_path(const struct sp_req *req, char *buf, size_t cap)
{
    size_t n = req->h.len;
    if (n == 0 || n >= cap || req->in == NULL) {
        return -ENAMETOOLONG;
    }
    memcpy(buf, req->in, n);
    buf[n] = '\0';
    if (strlen(buf) != n || buf[0] != '/') {
        return -EINVAL;
    }
    return 0;
}

static int handle_alloc(struct local_session *s, int fd, char *path)
{
    int h = -EMFILE;
    (void)pthread_mutex_lock(&s->lock);
    for (int i = 0; i < LOCAL_MAX_HANDLES; i++) {
        if (s->fd[i] == -1 && s->path[i] == NULL && s->dir[i] == NULL) {
            s->fd[i] = fd;
            s->path[i] = path;
            s->count++;
            h = i + 1;
            break;
        }
    }
    (void)pthread_mutex_unlock(&s->lock);
    return h;
}

/* Look up a handle. Returns the fd (>= 0), or -2 for a path-only handle, or -EBADF. */
static int handle_get(struct local_session *s, uint32_t h, char *pathbuf, size_t cap)
{
    int r = -EBADF;
    if (h == 0 || h > LOCAL_MAX_HANDLES) {
        return r;
    }
    (void)pthread_mutex_lock(&s->lock);
    if (s->fd[h - 1] >= 0) {
        r = s->fd[h - 1];
    } else if (s->path[h - 1] != NULL) {
        size_t n = strlen(s->path[h - 1]);
        if (n < cap) {
            memcpy(pathbuf, s->path[h - 1], n + 1);
            r = -2;
        }
    }
    (void)pthread_mutex_unlock(&s->lock);
    return r;
}

static int handle_close(struct local_session *s, uint32_t h)
{
    if (h == 0 || h > LOCAL_MAX_HANDLES) {
        return -EBADF;
    }
    int fd = -1;
    char *p = NULL;
    DIR *d = NULL;
    struct dirent *pe = NULL;
    int found = 0;
    (void)pthread_mutex_lock(&s->lock);
    if (s->fd[h - 1] >= 0 || s->path[h - 1] != NULL) {
        fd = s->fd[h - 1];
        p = s->path[h - 1];
        d = s->dir[h - 1];
        pe = s->pend[h - 1];
        s->fd[h - 1] = -1;
        s->path[h - 1] = NULL;
        s->dir[h - 1] = NULL;
        s->pend[h - 1] = NULL;
        s->count--;
        found = 1;
    }
    (void)pthread_mutex_unlock(&s->lock);
    free(p);
    free(pe);
    if (d != NULL) {
        (void)closedir(d);
    }
    if (!found) {
        return -EBADF;
    }
    if (fd >= 0 && close(fd) != 0) {
        return -errno;
    }
    return 0;
}

/* rewinddir() arrives as lseek(fd, 0, SEEK_SET) on a directory handle. */
static int dir_rewind(struct local_session *s, uint32_t h, int64_t off, int whence)
{
    int done = 0;
    if (h == 0 || h > LOCAL_MAX_HANDLES || off != 0 || whence != SEEK_SET) {
        return 0;
    }
    (void)pthread_mutex_lock(&s->lock);
    if (s->fd[h - 1] >= 0 && s->path[h - 1] != NULL) {
        if (s->dir[h - 1] != NULL) {
            rewinddir(s->dir[h - 1]);
        }
        free(s->pend[h - 1]);
        s->pend[h - 1] = NULL;
        done = 1;
    }
    (void)pthread_mutex_unlock(&s->lock);
    return done;
}

#define DIRENT_ALIGN 8u

/*
 * QNX 8.0 readdir() sends _IO_READ with _IO_XTYPE_READDIR, and the client library merges the
 * entries of every resource manager that serves the directory (/dev is such a union). The proxy is
 * one server to the client, so the union is built here with opendir()/readdir() and the entries
 * are packed as plain struct dirent records (no extra stat data). An entry that does not fit is
 * kept for the next call. The session lock is held: directory reads are short (spike limitation).
 */
static int do_readdir(struct local_session *s, const struct sp_req *req, struct sp_rep *rep)
{
    uint32_t h = req->h.handle;
    if (h == 0 || h > LOCAL_MAX_HANDLES) {
        return -EBADF;
    }
    size_t want = req->h.a;
    if (want > rep->outcap) {
        want = rep->outcap;
    }
    int r = 0;
    size_t pos = 0;
    (void)pthread_mutex_lock(&s->lock);
    int i = (int)h - 1;
    if (s->fd[i] < 0 || s->path[i] == NULL) {
        r = -ENOTDIR;
        goto out;
    }
    if (s->dir[i] == NULL) {
        s->dir[i] = opendir(s->path[i]);
        if (s->dir[i] == NULL) {
            r = -errno;
            goto out;
        }
    }
    for (;;) {
        struct dirent *e = s->pend[i];
        if (e == NULL) {
            errno = 0;
            e = readdir(s->dir[i]);
            if (e == NULL) {
                r = (errno != 0) ? -errno : 0;
                break; /* end of directory */
            }
        }
        size_t nlen = strlen(e->d_name);
        size_t reclen = offsetof(struct dirent, d_name) + nlen + 1;
        reclen = (reclen + DIRENT_ALIGN - 1) & ~(size_t)(DIRENT_ALIGN - 1);
        if (pos + reclen > want) {
            if (s->pend[i] == NULL) {
                struct dirent *keep = malloc(reclen);
                if (keep == NULL) {
                    r = -ENOMEM;
                    break;
                }
                memset(keep, 0, reclen);
                keep->d_ino = e->d_ino;
                memcpy(keep->d_name, e->d_name, nlen + 1);
                s->pend[i] = keep;
            }
            if (pos == 0) {
                r = -EOVERFLOW; /* the caller's buffer cannot hold one entry */
            }
            break;
        }
        struct dirent *d = (struct dirent *)((unsigned char *)rep->out + pos);
        memset(d, 0, reclen);
        d->d_ino = e->d_ino;
        d->d_offset = 0;
        d->d_reclen = (int16_t)reclen;
        d->d_namelen = (int16_t)nlen;
        memcpy(d->d_name, e->d_name, nlen + 1);
        pos += reclen;
        if (e == s->pend[i]) {
            free(s->pend[i]);
            s->pend[i] = NULL;
        }
    }
out:
    (void)pthread_mutex_unlock(&s->lock);
    if (r < 0) {
        return r;
    }
    rep->h.len = (uint32_t)pos;
    return (int)pos;
}

int local_call(void *ctx, const struct sp_req *req, struct sp_rep *rep)
{
    struct local_session *s = ctx;
    char path[SP_MAX_PATH];
    int fd;
    ssize_t n;

    memset(&rep->h, 0, sizeof(rep->h));
    rep->h.magic = SP_MAGIC;
    rep->h.type = SP_REPLY;
    rep->h.id = req->h.id;

    switch (req->h.type) {
    case SP_OPEN: {
        int r = req_path(req, path, sizeof(path));
        if (r < 0) {
            rep->h.status = r;
            break;
        }
        int oflag = (int)req->h.a;
        if ((req->h.flags & SP_F_PATHONLY) != 0) {
            /* No read or write access requested (stat-style open): keep the path only. */
            struct stat st;
            if (stat(path, &st) != 0) {
                rep->h.status = -errno;
                break;
            }
            char *p = strdup(path);
            if (p == NULL) {
                rep->h.status = -ENOMEM;
                break;
            }
            int h = handle_alloc(s, -1, p);
            if (h < 0) {
                free(p);
            }
            rep->h.status = h;
            break;
        }
        arm_deadline(req->h.deadline_ms);
        fd = open(path, oflag, (mode_t)req->h.b);
        int e = errno;
        disarm_deadline();
        if (fd < 0) {
            rep->h.status = -e;
            break;
        }
        /* Directories keep their path: readdir() must see the union of every server. */
        struct stat st;
        char *dpath = NULL;
        if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
            dpath = strdup(path);
            if (dpath == NULL) {
                (void)close(fd);
                rep->h.status = -ENOMEM;
                break;
            }
        }
        int h = handle_alloc(s, fd, dpath);
        if (h < 0) {
            (void)close(fd);
            free(dpath);
        }
        rep->h.status = h;
        break;
    }
    case SP_CLOSE:
        rep->h.status = handle_close(s, req->h.handle);
        break;
    case SP_READ: {
        fd = handle_get(s, req->h.handle, path, sizeof(path));
        if (fd < 0) {
            rep->h.status = (fd == -2) ? -EBADF : fd;
            break;
        }
        size_t want = req->h.a;
        if (want > rep->outcap) {
            want = rep->outcap;
        }
        arm_deadline(req->h.deadline_ms);
        n = read(fd, rep->out, want);
        int e = errno;
        disarm_deadline();
        if (n < 0) {
            rep->h.status = -e;
            break;
        }
        rep->h.status = (int32_t)n;
        rep->h.len = (uint32_t)n;
        break;
    }
    case SP_READDIR:
        rep->h.status = do_readdir(s, req, rep);
        break;
    case SP_WRITE:
        fd = handle_get(s, req->h.handle, path, sizeof(path));
        if (fd < 0) {
            rep->h.status = (fd == -2) ? -EBADF : fd;
            break;
        }
        arm_deadline(req->h.deadline_ms);
        n = write(fd, req->in, req->h.len);
        {
            int e = errno;
            disarm_deadline();
            rep->h.status = (n < 0) ? -e : (int32_t)n;
        }
        break;
    case SP_LSEEK: {
        if (dir_rewind(s, req->h.handle, req->h.off, (int)req->h.a)) {
            rep->h.off = 0;
            break;
        }
        fd = handle_get(s, req->h.handle, path, sizeof(path));
        if (fd < 0) {
            rep->h.status = (fd == -2) ? -EBADF : fd;
            break;
        }
        off_t o = lseek(fd, (off_t)req->h.off, (int)req->h.a);
        if (o == (off_t)-1) {
            rep->h.status = -errno;
            break;
        }
        rep->h.off = (int64_t)o;
        break;
    }
    case SP_FSTAT:
    case SP_STAT: {
        struct stat st;
        int r;
        if (rep->outcap < sizeof(st)) {
            rep->h.status = -EOVERFLOW;
            break;
        }
        if (req->h.type == SP_STAT) {
            r = req_path(req, path, sizeof(path));
            if (r == 0) {
                r = (stat(path, &st) == 0) ? 0 : -errno;
            }
        } else {
            fd = handle_get(s, req->h.handle, path, sizeof(path));
            if (fd == -2) {
                r = (stat(path, &st) == 0) ? 0 : -errno;
            } else if (fd < 0) {
                r = fd;
            } else {
                arm_deadline(req->h.deadline_ms);
                r = (fstat(fd, &st) == 0) ? 0 : -errno;
                disarm_deadline();
            }
        }
        rep->h.status = r;
        if (r == 0 && getenv("SPIKE_DEBUG") != NULL) {
            (void)fprintf(stderr, "[local] %s type=%u mode=%o mtime=%lld\n", req->h.type == SP_STAT ? path : "(fd)",
                          req->h.type, (unsigned)st.st_mode, (long long)st.st_mtime);
        }
        if (r == 0) {
            memcpy(rep->out, &st, sizeof(st));
            rep->h.len = sizeof(st);
        }
        break;
    }
    case SP_DEVCTL: {
        fd = handle_get(s, req->h.handle, path, sizeof(path));
        if (fd < 0) {
            rep->h.status = (fd == -2) ? -EBADF : fd;
            break;
        }
        size_t in = req->h.len;
        size_t out = req->h.b;
        size_t size = (in > out) ? in : out;
        if (size > SP_MAX_DEVCTL || out > rep->outcap) {
            rep->h.status = -E2BIG;
            break;
        }
        unsigned char buf[SP_MAX_DEVCTL];
        memset(buf, 0, size);
        if (in > 0) {
            memcpy(buf, req->in, in);
        }
        int ret = 0;
        arm_deadline(req->h.deadline_ms);
        int e = devctl(fd, (int)req->h.a, (size > 0) ? buf : NULL, size, &ret);
        disarm_deadline();
        if (e != EOK) {
            rep->h.status = -e;
            break;
        }
        rep->h.a = (uint32_t)ret;
        memcpy(rep->out, buf, out);
        rep->h.len = (uint32_t)out;
        break;
    }
    case SP_PING:
        break;
    default:
        rep->h.status = -ENOSYS;
        break;
    }
    return 0;
}
