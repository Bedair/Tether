# Codelab: write a forwarding resource manager on QNX 8.0

In about 45 minutes you write three small programs, each building on the one before:

1. **A resource manager** that puts a file into the QNX path space: `cat /dev/codelab_hello` works.
2. **A forwarding resource manager**: every path below `/fwd` is served from a folder elsewhere, and
   `cat`, `echo >` and `od` work through it unchanged. This is the core idea behind Qnet's `/net/<node>`
   and behind Tether.
3. **Deferred replies with a deadline**: a slow file no longer stalls everyone, a request that takes too long
   fails with `ETIMEDOUT`, and a client that gives up is answered at once (`EINTR`).

You learn the QNX-specific parts: the path space and `resmgr_attach()`, open control blocks (OCBs),
replying later with `MsgReply()`, the kernel's `TimerTimeout()`, the unblock pulse and the
`_NTO_MI_UNBLOCK_REQ` race check, the QNX 8.0 `_IO_STAT` reply form, and running with one ability instead
of root (`on -A nonroot,allow,pathspace`).

Every command and every output on this page comes from a real run on QNX 8.0 (x86_64 QEMU quick-start
image, SDP 8.0, `qcc` 12.2.0). `make docs-check` fails if a code excerpt here differs from the files in
`examples/codelab/`, or if a command or output differs from the last recorded run
(`evidence/M8.1/codelab-transcript.json`, produced by `tests/qnx/M8.1.sh`).

## What you need

- The QNX SDP 8.0 on a Linux host (`~/qnx800`), and a QNX 8.0 target you reach over SSH as a user with `sudo`.
  The QEMU quick-start image works: `mkqnximage --run`, then `mkqnximage --getip` for its address.
- The source: `examples/codelab/` in this repository (Apache-2.0).

Commands marked **host** run in a shell on the Linux host, from the repository root. Commands marked
**target** run in a shell on the QNX node (`ssh $SSH_OPTS $TARGET`). Set two variables first (your values):

```sh
export TARGET=qnxuser@192.168.122.146          # user@address of your QNX node
export SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519" # how ssh reaches it
```

## Background: what a resource manager is

QNX is a microkernel. Files, devices and network stacks are ordinary processes called **resource managers**.
A resource manager takes a piece of the **path space** (say `/dev/codelab_hello`). When a program calls
`open()` on that path, the C library asks the process manager who owns the name, then sends an
`_IO_CONNECT` message straight to the owner. `read()`, `write()`, `fstat()` and `close()` on the new file
descriptor become `_IO_READ`, `_IO_WRITE`, `_IO_STAT` and `_IO_CLOSE` messages. The client is blocked until
the server replies with `MsgReply()` (or an error with `MsgError()`).

The resource manager library (`resmgr_*`, `iofunc_*`, `dispatch_*`) receives these messages and calls one
handler per message type. The `iofunc_*_default()` handlers already do the POSIX bookkeeping, so you only
write the handlers that differ.

## Step 1: a file served by your own process

The whole program is `examples/codelab/step1_hello.c`. The read handler answers `_IO_READ` with part of a
fixed text, starting at the client's current offset. The offset lives in the **OCB** (open control block),
which the library creates for each `open()`:

<!-- from: examples/codelab/step1_hello.c -->
```c
static int hello_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    /* Checks that the client opened for reading. */
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS; /* pread() and other special reads are not supported */
    }
    size_t len = sizeof(text) - 1;
    size_t pos = (size_t)ocb->offset < len ? (size_t)ocb->offset : len;
    size_t n = len - pos;
    if (n > msg->i.nbytes) {
        n = msg->i.nbytes;
    }
    ocb->offset += (off_t)n;
    /* The reply: status = byte count, data = one part pointing at our text. */
    _IO_SET_READ_NBYTES(ctp, n);
    SETIOV(ctp->iov, text + pos, n);
    return _RESMGR_NPARTS(n > 0 ? 1 : 0);
}
```

`main()` sets up the handler tables with the defaults, replaces `read`, describes the file (`S_IFREG | 0444`,
its size), and attaches the name. After that a plain loop receives and handles messages for ever
(`dispatch_block()`, then `dispatch_handler()`):

<!-- from: examples/codelab/step1_hello.c -->
```c
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = hello_read;
    iofunc_attr_init(&attr, S_IFREG | 0444, NULL, NULL);
    attr.nbytes = sizeof(text) - 1; /* what stat() and ls -l report as the size */

    if (resmgr_attach(dpp, NULL, name, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1) {
        fprintf(stderr, "step1_hello: resmgr_attach(%s): %s. fix: run as root, or add the path-space "
                        "ability: sudo on -u qnxuser -A nonroot,allow,pathspace ./step1_hello\n",
                name, strerror(errno));
        return 1;
    }
    printf("step1_hello: serving %s\n", name);
```

Build it on the host with `qcc` and copy it to the target:

<!-- run: host -->
```sh
source ~/qnx800/qnxsdp-env.sh > /dev/null
mkdir -p build/codelab
qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o build/codelab/step1_hello examples/codelab/step1_hello.c
scp -q $SSH_OPTS build/codelab/step1_hello $TARGET:/tmp/
echo "built and copied"
```

<!-- output -->
```text
built and copied
```

Taking a name in the path space needs the **path-space ability**. An ordinary user does not have it:

<!-- run: target -->
```sh
/tmp/step1_hello; echo "exit status $?"
```

<!-- output -->
```text
step1_hello: resmgr_attach(/dev/codelab_hello): Operation not permitted. fix: run as root, or add the path-space ability: sudo on -u qnxuser -A nonroot,allow,pathspace ./step1_hello
exit status 1
```

Do not run it as root. QNX can grant a single ability: `on -A nonroot,allow,pathspace` starts the program as
`qnxuser` with only the path-space ability added (`on -u` needs root, hence `sudo`):

<!-- run: target -->
```sh
sudo on -u qnxuser -A nonroot,allow,pathspace /tmp/step1_hello > /tmp/step1.log 2>&1 &
sleep 0.5; cat /tmp/step1.log
cat /dev/codelab_hello
ls -l /dev/codelab_hello | awk '{print $1, $5, $NF}'
pidin -F '%U %N' | awk '/step1_hello/ {print "uid", $1, $2}'
```

<!-- output -->
```text
step1_hello: serving /dev/codelab_hello
hello from a QNX resource manager
-r--r--r-- 34 /dev/codelab_hello
uid 1000 step1_hello
```

`cat` is unchanged: it opened, read until a zero-length reply, and closed. `ls -l` got the mode and the size
from the `iofunc` default `stat` handler, which reads the attribute structure you filled in. `pidin` shows
the server running as uid 1000 (`qnxuser`), not root. Stop it:

<!-- run: target -->
```sh
sudo slay -f step1_hello; echo "stopped"
```

<!-- output -->
```text
stopped
```

## Step 2: forward every path below a folder

Now the interesting part. `examples/codelab/step2_forward.c` attaches `/fwd` with `_RESMGR_FLAG_DIR`, so the
library hands it every open below `/fwd` with the rest of the path (`/fwd/notes/a.txt` arrives as
`notes/a.txt`). It forwards each open to the same name below a target folder, and each later message on
that file to the real file.

The OCB now has to remember the real file descriptor. You extend the library's OCB with your own struct and
tell the headers about it with two macros, **before** including them. Include `sys/iofunc.h` before
`sys/dispatch.h`, otherwise the handler types fall back to `void *`:

<!-- from: examples/codelab/step2_forward.c -->
```c
struct fwd_ocb;
#define IOFUNC_OCB_T struct fwd_ocb
#define RESMGR_OCB_T struct fwd_ocb
#include <sys/iofunc.h> /* before dispatch.h: it sets RESMGR_HANDLE_T to iofunc_attr_t */
#include <sys/dispatch.h>

struct fwd_ocb {
    iofunc_ocb_t hdr; /* first: the iofunc defaults treat our OCB as an iofunc_ocb_t */
    int          fd;  /* the real file, opened in fwd_open() */
};
```

The open handler builds the real path, refuses `..` components (the client must not escape the folder),
translates the open flags and opens the real file. Then `resmgr_open_bind()` ties your OCB to the client's
new file descriptor:

<!-- from: examples/codelab/step2_forward.c -->
```c
static int fwd_open(resmgr_context_t *ctp, io_open_t *msg, iofunc_attr_t *handle, void *extra)
{
    (void)extra;
    uint16_t st = msg->connect.subtype;
    if (st != _IO_CONNECT_OPEN && st != _IO_CONNECT_COMBINE && st != _IO_CONNECT_COMBINE_CLOSE) {
        return ENOSYS;
    }
    char path[PATH_MAX];
    int e = target_path(msg->connect.path, path, sizeof(path));
    if (e != EOK) {
        return e;
    }
    /* ioflag is the client's open flags with the access mode plus one (_IO_FLAG_RD, _IO_FLAG_WR). */
    uint32_t ioflag = msg->connect.ioflag;
    int oflag;
    switch (ioflag & (_IO_FLAG_RD | _IO_FLAG_WR)) {
    case _IO_FLAG_WR: oflag = O_WRONLY; break;
    case _IO_FLAG_RD | _IO_FLAG_WR: oflag = O_RDWR; break;
    default: oflag = O_RDONLY; break;
    }
    oflag |= (int)(ioflag & (O_APPEND | O_CREAT | O_TRUNC | O_EXCL | O_NONBLOCK));
    int fd = open(path, oflag, (mode_t)(msg->connect.mode & 0777));
    if (fd == -1) {
        return errno;
    }
    struct fwd_ocb *ocb = calloc(1, sizeof(*ocb));
    if (ocb == NULL) {
        (void)close(fd);
        return ENOMEM;
    }
    ocb->hdr.attr = handle;
    ocb->hdr.ioflag = ioflag;
    ocb->fd = fd;
    /* Bind the OCB to the client's new file descriptor; later messages on it bring this OCB along. */
    if (resmgr_open_bind(ctp, ocb, &io_funcs) == -1) {
        e = errno;
        (void)close(fd);
        free(ocb);
        return e;
    }
    return EOK;
}
```

Read and write call the real file. Note two habits that matter for any server: the length of a write comes
from the real message size (`ctp->info.srcmsglen`), never only from the header the client filled in; and the
read handler replies itself with `MsgReply()` and returns `_RESMGR_NOREPLY`, so the library does not reply a
second time:

<!-- from: examples/codelab/step2_forward.c -->
```c
static int fwd_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    size_t want = msg->i.nbytes < FWD_MAX_IO ? msg->i.nbytes : FWD_MAX_IO;
    ssize_t n = read(ocb->fd, iobuf, want);
    if (n == -1) {
        return errno;
    }
    (void)MsgReply(ctp->rcvid, n, iobuf, (size_t)n);
    return _RESMGR_NOREPLY; /* we replied ourselves */
}
```

`fstat()` has one QNX 8.0 detail. The status of an `_IO_STAT` reply names the layout of `struct stat`.
Reply `_STAT_FORM_T64_2008`; with `EOK` (0) the C library assumes an old layout and the times come out wrong:

<!-- from: examples/codelab/step2_forward.c -->
```c
static int fwd_stat(resmgr_context_t *ctp, io_stat_t *msg, RESMGR_OCB_T *ocb)
{
    struct stat st;
    if (fstat(ocb->fd, &st) == -1) {
        return errno;
    }
    /* QNX 8.0: the reply status of _IO_STAT names the stat layout. With 0 libc assumes an old layout. */
    (void)MsgReply(ctp->rcvid, _STAT_FORM_T64_2008, &st, sizeof(st));
    (void)msg;
    return _RESMGR_NOREPLY;
}
```

Build, copy, prepare a folder with a file, and start the forwarder:

<!-- run: host -->
```sh
source ~/qnx800/qnxsdp-env.sh > /dev/null
qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o build/codelab/step2_forward examples/codelab/step2_forward.c
scp -q $SSH_OPTS build/codelab/step2_forward $TARGET:/tmp/
echo "built and copied"
```

<!-- output -->
```text
built and copied
```

<!-- run: target -->
```sh
rm -rf /tmp/codelab; mkdir /tmp/codelab; echo "a file in /tmp/codelab" > /tmp/codelab/hello.txt
sudo on -u qnxuser -A nonroot,allow,pathspace /tmp/step2_forward /fwd /tmp/codelab > /tmp/step2.log 2>&1 &
sleep 0.5; cat /tmp/step2.log
cat /fwd/hello.txt
echo "written through /fwd" > /fwd/note.txt; cat /tmp/codelab/note.txt
head -c 12 /fwd/hello.txt | od -An -c
wc -c < /fwd/hello.txt
cat /fwd/missing.txt 2>&1; echo "exit status $?"
```

<!-- output -->
```text
step2_forward: /fwd -> /tmp/codelab
a file in /tmp/codelab
written through /fwd
   a       f   i   l   e       i   n       /   t
23
cat: /fwd/missing.txt: No such file or directory
exit status 1
```

Unchanged tools work, and the real file's errors come back unchanged (`ENOENT` for the missing file).

Now the problem with a synchronous server. Make a FIFO with a writer that never writes, and read it through
`/fwd`. The forwarder's only thread is now blocked inside `read()`, so a second client cannot even open a
file:

<!-- run: target -->
```sh
mkfifo /tmp/codelab/slow
(sleep 4 > /tmp/codelab/slow &)
(cat /fwd/slow > /dev/null &)
sleep 0.3; (cat /fwd/hello.txt > /tmp/second.out 2>&1 &)
sleep 1; echo "second client after 1 s: $(wc -c < /tmp/second.out) bytes"
sleep 3.5; echo "after the writer left: $(cat /tmp/second.out)"
sudo slay -f step2_forward; echo "stopped"
```

<!-- output -->
```text
second client after 1 s: 0 bytes
after the writer left: a file in /tmp/codelab
stopped
```

One slow device stalls every client, and a client of a forwarder over a network would hang just as long as
the slowest link. Step 3 fixes both.

## Step 3: deferred replies, a deadline, and client unblocks

`examples/codelab/step3_deadline.c` keeps step 2 and changes how a read runs. The receive thread no longer
waits for the real file. It records the request (the client's receive id `rcvid` is all it needs to reply
later), starts a reader thread, and returns `_RESMGR_NOREPLY`. The client stays blocked; the receive loop is
free for the next message. The number of waiting reads is bounded; one more gets `EAGAIN`:

<!-- from: examples/codelab/step3_deadline.c -->
```c
/* One deferred read. The client is identified by its receive id (rcvid); exactly one reply per rcvid. */
struct job {
    int     used;
    int     replied; /* the client has its answer (from the reader or from fwd_unblock()) */
    rcvid_t rcvid;
    int     fd;      /* our own dup() of the client's file: a close cannot pull it away from the reader */
    size_t  nbytes;
};

static struct job      jobs[FWD_MAX_JOBS];
static pthread_mutex_t jobs_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t        deadline_ms = 2000;
```

<!-- from: examples/codelab/step3_deadline.c -->
```c
static int fwd_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    (void)pthread_mutex_lock(&jobs_lock);
    struct job *j = NULL;
    for (int i = 0; i < FWD_MAX_JOBS && j == NULL; i++) {
        if (!jobs[i].used) {
            j = &jobs[i];
        }
    }
    if (j == NULL) {
        (void)pthread_mutex_unlock(&jobs_lock);
        return EAGAIN; /* bounded: never an unlimited number of threads */
    }
    int fd = dup(ocb->fd);
    if (fd == -1) {
        int e = errno;
        (void)pthread_mutex_unlock(&jobs_lock);
        return e;
    }
    *j = (struct job){ 1, 0, ctp->rcvid, fd, msg->i.nbytes < FWD_MAX_IO ? msg->i.nbytes : FWD_MAX_IO };
    pthread_attr_t at;
    pthread_t tid;
    (void)pthread_attr_init(&at);
    (void)pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&tid, &at, reader_main, j);
    (void)pthread_attr_destroy(&at);
    if (r != 0) {
        (void)close(fd);
        j->used = 0;
        (void)pthread_mutex_unlock(&jobs_lock);
        return r;
    }
    (void)pthread_mutex_unlock(&jobs_lock);
    return _RESMGR_NOREPLY; /* the reader thread replies later */
}
```

The reader thread bounds the blocking call with `TimerTimeout()`. This is a kernel feature: it arms a timeout
for the calling thread's **next** blocking kernel call, here the message that `read()` sends to the file's
server. When it expires, the kernel does not simply fail the call: the file's server asked for unblock
pulses, so the kernel sends it one, and the server decides how the call ends. The pipe manager answers
`EINTR` (measured on QNX 8.0). The reader knows its deadline has passed and replies `ETIMEDOUT`, but only if
nobody else has answered the client yet:

<!-- from: examples/codelab/step3_deadline.c -->
```c
/* Reader thread: the blocking read, bounded by the deadline, then the one reply. */
static void *reader_main(void *arg)
{
    struct job *j = arg;
    char *buf = malloc(j->nbytes > 0 ? j->nbytes : 1);
    ssize_t n = -1;
    int e = ENOMEM;
    if (buf != NULL) {
        struct timespec t0, t1;
        (void)clock_gettime(CLOCK_MONOTONIC, &t0);
        /* The kernel bounds this thread's next blocking call: the message to the file's server. */
        uint64_t ns = deadline_ms * 1000000u;
        (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
        n = read(j->fd, buf, j->nbytes);
        e = errno;
        (void)clock_gettime(CLOCK_MONOTONIC, &t1);
        int64_t took_ms = (int64_t)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        /* A server that asked for unblock pulses (most do) decides how a timed-out call ends: the pipe
         * manager answers EINTR. We know our deadline passed, so the client gets ETIMEDOUT. */
        if (n == -1 && e == EINTR && took_ms >= (int64_t)deadline_ms) {
            e = ETIMEDOUT;
        }
    }
    (void)pthread_mutex_lock(&jobs_lock);
    if (!j->replied) {
        j->replied = 1;
        if (n >= 0) {
            (void)MsgReply(j->rcvid, n, buf, (size_t)n);
        } else {
            (void)MsgError(j->rcvid, e);
        }
    }
    (void)close(j->fd);
    j->used = 0;
    (void)pthread_mutex_unlock(&jobs_lock);
    free(buf);
    return NULL;
}
```

A blocked client can also give up: a signal arrives, or the client used `TimerTimeout()` itself. Because the
resource manager's channel asks for unblock notifications, the kernel does not just free the client: it
sends the server an **unblock pulse** and lets the server decide. The library calls the `unblock` handler.
The server answers `EINTR` (the QNX convention), after the documented race check with `MsgInfo()`: the
reply may already have gone out, and then `_NTO_MI_UNBLOCK_REQ` is no longer set:

<!-- from: examples/codelab/step3_deadline.c -->
```c
/* The client wants to stop waiting (a signal, or its own TimerTimeout()). */
static int fwd_unblock(resmgr_context_t *ctp, io_pulse_t *msg, RESMGR_OCB_T *ocb)
{
    /* The default handles requests that are not ours (for example a blocked lock). */
    int st = iofunc_unblock_default(ctp, msg, &ocb->hdr);
    if (st != _RESMGR_DEFAULT) {
        return st;
    }
    (void)pthread_mutex_lock(&jobs_lock);
    for (int i = 0; i < FWD_MAX_JOBS; i++) {
        struct job *j = &jobs[i];
        if (!j->used || j->replied || j->rcvid != ctp->rcvid) {
            continue;
        }
        /* The documented race check: is the unblock request still pending for this client? */
        struct _msg_info info;
        if (MsgInfo(ctp->rcvid, &info) != -1 && (info.flags & _NTO_MI_UNBLOCK_REQ) != 0) {
            j->replied = 1; /* the reader's late result is dropped */
            (void)MsgError(ctp->rcvid, EINTR);
        }
        break;
    }
    (void)pthread_mutex_unlock(&jobs_lock);
    return _RESMGR_NOREPLY;
}
```

`examples/codelab/step3_client.c` reads once and says how the read ended; with `-t MS` it uses
`TimerTimeout()` on its own read. It prints the time in whole tenths of a second, cut rather than rounded
(`2.0 s` means at least 2.0 and under 2.1 s), so a deadline that fires a few milliseconds late on a busy
node still shows the value it kept. Build both and start the forwarder with a 2000 ms deadline:

<!-- run: host -->
```sh
source ~/qnx800/qnxsdp-env.sh > /dev/null
qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o build/codelab/step3_deadline examples/codelab/step3_deadline.c
qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o build/codelab/step3_client examples/codelab/step3_client.c
scp -q $SSH_OPTS build/codelab/step3_deadline build/codelab/step3_client $TARGET:/tmp/
echo "built and copied"
```

<!-- output -->
```text
built and copied
```

<!-- run: target -->
```sh
sudo on -u qnxuser -A nonroot,allow,pathspace /tmp/step3_deadline /fwd /tmp/codelab 2000 > /tmp/step3.log 2>&1 &
sleep 0.5; cat /tmp/step3.log
(sleep 8 > /tmp/codelab/slow &)
(/tmp/step3_client /fwd/slow > /tmp/slow.out &)
sleep 0.3; /tmp/step3_client /fwd/hello.txt
sleep 2.2; cat /tmp/slow.out
/tmp/step3_client -t 500 /fwd/slow
cat /fwd/hello.txt
```

<!-- output -->
```text
step3_deadline: /fwd -> /tmp/codelab, deadline 2000 ms
read 23 bytes after 0.0 s
read failed after 2.0 s: Connection timed out (ETIMEDOUT)
read failed after 0.5 s: Interrupted function call (EINTR)
a file in /tmp/codelab
```

Read the four results in order:

- While a read of the FIFO was waiting, a second client was served at once (`after 0.0 s`).
- The FIFO read failed with `ETIMEDOUT` at the 2 s deadline: `TimerTimeout()` in the reader thread.
- A client that gave up after 500 ms with its own `TimerTimeout()` got `EINTR` at once: the unblock handler.
- The forwarder still serves; nothing is stuck.

Clean up:

<!-- run: target -->
```sh
sudo slay -f step3_deadline; sudo slay -f sleep; rm -rf /tmp/codelab /tmp/step*.log /tmp/second.out /tmp/slow.out; echo "clean"
```

<!-- output -->
```text
clean
```

## From here to Tether

Replace "open the real file" with "send the request over an authenticated TLS connection to another node,
which opens the real file there" and you have the shape of Tether's proxy (`src/tetherd/proxy.c`). The
production version adds what this codelab leaves out:

- combined messages (`stat()` on a path arrives as `_IO_CONNECT_COMBINE`), `readdir`, `devctl`, `lseek` in
  combined messages;
- a deadline reaper for requests whose reader cannot be interrupted, and a bounded window per peer;
- the exporting side: per-peer policy, a worker process running as an unprivileged mapped user, and an
  audit log (`src/tetherd/exporter.c`);
- heartbeats, reconnects and handles that fail cleanly with `ENOTCONN` after a link loss.

The design notes are in `docs/PROTOCOL.md` and `docs/THREAT_MODEL.md`; the QNX features used and where they
are tested are listed in `docs/EVIDENCE_MAP.md`.

## Limits of the codelab code

It is teaching code. It runs one receive thread, forwards only plain reads and writes (no `readdir`,
`devctl` or `pread`), and the reader thread trusts `TimerTimeout()` to end every read: a server that ignores
unblock pulses could keep a reader thread (one of the 16 slots) until its read returns. Tether's exporter
adds a signal as a second way to interrupt such a call (`src/tetherd/exporter.c`).
