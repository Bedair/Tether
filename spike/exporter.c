/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: exporter (the server role of tetherd), plain TCP.
 *
 * Accepts connections and forks one worker process per connection. With -u uid the worker
 * switches to that unprivileged uid/gid before it serves anything, so the normal local permission
 * checks of the exported devices apply (M0.7). Requests on a connection run concurrently on up
 * to 16 threads; replies are written as they finish.
 *
 * SPIKE ONLY: no TLS, no policy, no path allowlist. Do not expose it on a real network.
 */
#include <errno.h>
#include <grp.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/wait.h>

#include "wire.h"

#define MAX_INFLIGHT 16

struct conn {
    int             fd;
    struct local_session *s;
    pthread_mutex_t wlock;
    pthread_mutex_t lock;
    pthread_cond_t  cv;
    int             inflight;
};

struct work {
    struct conn  *c;
    struct sp_req req;
    void         *in;
};

static int read_full(int fd, void *buf, size_t n)
{
    unsigned char *p = buf;
    while (n > 0) {
        ssize_t r = recv(fd, p, n, 0);
        if (r == 0) {
            return -ECONNRESET;
        }
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n)
{
    const unsigned char *p = buf;
    while (n > 0) {
        ssize_t r = send(fd, p, n, MSG_NOSIGNAL);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static void send_reply(struct conn *c, const struct sp_hdr *h, const void *data)
{
    (void)pthread_mutex_lock(&c->wlock);
    if (write_full(c->fd, h, sizeof(*h)) == 0 && h->len > 0) {
        (void)write_full(c->fd, data, h->len);
    }
    (void)pthread_mutex_unlock(&c->wlock);
}

static void *work_main(void *arg)
{
    struct work *w = arg;
    struct sp_rep rep;
    memset(&rep, 0, sizeof(rep));
    size_t cap = SP_MAX_DATA;
    rep.out = malloc(cap);
    rep.outcap = (rep.out != NULL) ? cap : 0;
    w->req.in = w->in;
    (void)local_call(w->c->s, &w->req, &rep);
    send_reply(w->c, &rep.h, rep.out);
    free(rep.out);
    free(w->in);
    struct conn *c = w->c;
    free(w);
    (void)pthread_mutex_lock(&c->lock);
    c->inflight--;
    (void)pthread_cond_signal(&c->cv);
    (void)pthread_mutex_unlock(&c->lock);
    return NULL;
}

static void error_reply(struct conn *c, const struct sp_hdr *in, int err)
{
    struct sp_hdr h;
    memset(&h, 0, sizeof(h));
    h.magic = SP_MAGIC;
    h.type = SP_REPLY;
    h.id = in->id;
    h.status = -err;
    send_reply(c, &h, NULL);
}

/* Serve one connection until it closes. Runs in the per-connection worker process. */
static void serve(int fd, const char *peer)
{
    struct conn c;
    memset(&c, 0, sizeof(c));
    c.fd = fd;
    c.s = local_session_new();
    if (c.s == NULL || pthread_mutex_init(&c.wlock, NULL) != 0 || pthread_mutex_init(&c.lock, NULL) != 0 ||
        pthread_cond_init(&c.cv, NULL) != 0) {
        (void)fprintf(stderr, "[exporter] out of memory\n");
        return;
    }
    for (;;) {
        struct sp_hdr h;
        int r = read_full(fd, &h, sizeof(h));
        if (r != 0) {
            break;
        }
        if (h.magic != SP_MAGIC || h.type == 0 || h.type >= SP_REPLY || h.len > SP_MAX_DATA) {
            (void)fprintf(stderr, "[exporter] %s: malformed header (type %u len %u), closing\n", peer,
                          h.type, h.len);
            break;
        }
        void *in = NULL;
        if (h.len > 0) {
            in = malloc(h.len);
            if (in == NULL || read_full(fd, in, h.len) != 0) {
                free(in);
                break;
            }
        }
        if (h.type == SP_PING) {
            free(in);
            error_reply(&c, &h, 0);
            continue;
        }
        (void)pthread_mutex_lock(&c.lock);
        int busy = (c.inflight >= MAX_INFLIGHT);
        if (!busy) {
            c.inflight++;
        }
        (void)pthread_mutex_unlock(&c.lock);
        if (busy) {
            free(in);
            error_reply(&c, &h, EAGAIN);
            continue;
        }
        struct work *w = malloc(sizeof(*w));
        pthread_t t;
        if (w == NULL) {
            free(in);
            error_reply(&c, &h, ENOMEM);
            (void)pthread_mutex_lock(&c.lock);
            c.inflight--;
            (void)pthread_mutex_unlock(&c.lock);
            continue;
        }
        w->c = &c;
        w->req.h = h;
        w->in = in;
        if (pthread_create(&t, NULL, work_main, w) != 0) {
            free(in);
            free(w);
            error_reply(&c, &h, EAGAIN);
            (void)pthread_mutex_lock(&c.lock);
            c.inflight--;
            (void)pthread_mutex_unlock(&c.lock);
            continue;
        }
        (void)pthread_detach(t);
    }
    (void)shutdown(fd, SHUT_RDWR);
    (void)pthread_mutex_lock(&c.lock);
    while (c.inflight > 0) {
        (void)pthread_cond_wait(&c.cv, &c.lock);
    }
    (void)pthread_mutex_unlock(&c.lock);
    (void)fprintf(stderr, "[exporter] %s: connection closed, %d handles released\n", peer,
                  local_session_open_count(c.s));
    local_session_free(c.s);
}

int main(int argc, char **argv)
{
    int port = 7755, uid = -1, opt;
    while ((opt = getopt(argc, argv, "p:u:")) != -1) {
        switch (opt) {
        case 'p': port = atoi(optarg); break;
        case 'u': uid = atoi(optarg); break;
        default:
            (void)fprintf(stderr, "usage: exporter [-p port] [-u uid]\n");
            return 2;
        }
    }
    (void)signal(SIGPIPE, SIG_IGN);
    (void)signal(SIGCHLD, SIG_IGN); /* reap worker processes automatically */

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        perror("socket");
        return 1;
    }
    int one = 1;
    (void)setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(ls, 8) != 0) {
        (void)fprintf(stderr, "[exporter] cannot listen on port %d: %s\n", port, strerror(errno));
        return 1;
    }
    (void)fprintf(stderr, "[exporter] listening on port %d, workers run as uid %d\n", port,
                  uid >= 0 ? uid : (int)getuid());
    for (;;) {
        struct sockaddr_in pa;
        socklen_t pl = sizeof(pa);
        int fd = accept(ls, (struct sockaddr *)&pa, &pl);
        if (fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept");
            return 1;
        }
        char peer[64];
        (void)snprintf(peer, sizeof(peer), "%s:%u", inet_ntoa(pa.sin_addr), ntohs(pa.sin_port));
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            (void)close(fd);
            continue;
        }
        if (pid == 0) {
            (void)close(ls);
            (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            if (uid >= 0) {
                /* Drop supplementary groups, then gid, then uid. Root is never kept. */
                if (setgroups(0, NULL) != 0 || setgid((gid_t)uid) != 0 || setuid((uid_t)uid) != 0) {
                    (void)fprintf(stderr, "[exporter] %s: cannot drop to uid %d: %s\n", peer, uid,
                                  strerror(errno));
                    _exit(1);
                }
                if (setuid(0) == 0) {
                    (void)fprintf(stderr, "[exporter] %s: regained root after drop, refusing\n", peer);
                    _exit(1);
                }
            }
            (void)fprintf(stderr, "[exporter] %s: worker pid %d serving as uid %d gid %d\n", peer,
                          (int)getpid(), (int)getuid(), (int)getgid());
            serve(fd, peer);
            _exit(0);
        }
        (void)close(fd);
    }
}
