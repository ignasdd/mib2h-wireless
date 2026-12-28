/*
 * wlaa_direct.c - wireless Android Auto, the direct way: libwlaa_direct.so,
 * loaded into the unit's own Android Auto (gal).
 *
 * gal reads and writes the phone through a Transport object: the base class is
 * in the unit's own library, the USB part is gal's. gal calls Transport::start,
 * ::requestStop and ::waitForExit by name on all 60 trains with Android Auto,
 * and the base class reaches the USB part only through three entries of the
 * object's function table: abort, read, write. So just before a transport
 * starts we ask the virtual phone (wlaa_usb.c) for the phone's Wi-Fi
 * connection. If we get it, this one object gets a copy of its table with our
 * three functions. If anything is missing or refused, nothing is changed and
 * Android Auto runs over USB: a cable, or the virtual phone as before.
 *
 * No address of any firmware is used. No phone data is logged.
 * Log: /tmp/wlaa_direct.log, a few lines per start, 32 KB cap.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/time.h>
#include "wlaa_direct.h"

#define EXPORT __attribute__((visibility("default")))
#define DLOG WLAA_DIR "/wlaa_direct.log"
#define TABLE 14                  /* entries copied; the longest table seen has 12 */
#define BEFORE 2                  /* the two words in front of it: offset and type */
#define ABORT 2
#define READ 3
#define WRITE 4
#define BUF (32 * 1024)
#define AGAIN (-2)                /* Transport: nothing happened, look at the stop flag and try again */
#define FAILED (-1)

typedef void (*abort_fn)(void *);
static void *table[BEFORE + TABLE];
static void **old_table;
static void *direct;              /* the transport that is ours now */
static int phone = -1, side = -1; /* the phone; the local connection to the virtual phone */
static struct d_page *page;
static uint8_t buf[BUF];
static int buf_at, buf_len;       /* the reader thread's */
static int send_stalls;           /* the writer thread's */

static uint32_t ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static void lg(const char *fmt, ...)
{
    char b[200];
    struct stat st;
    va_list ap;
    int n, fd = open(DLOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    n = snprintf(b, sizeof b, "%lu ", (unsigned long)ms());
    va_start(ap, fmt); n += vsnprintf(b + n, sizeof b - n - 1, fmt, ap); va_end(ap);
    if (n > (int)sizeof b - 2) n = sizeof b - 2;
    b[n++] = '\n';
    if (fstat(fd, &st) == 0 && st.st_size < 32768 && write(fd, b, n) < 0) { /* only the log misses it */ }
    close(fd);
}

/* ---- the three functions ------------------------------------------------- */
static int took(int n)
{
    uint32_t now = ms(), gap = now - page->last_rx;
    if (page->rx && gap > page->worst) page->worst = gap;
    if (page->rx && gap > 250) page->stalls++;
    page->last_rx = now;
    page->rx += (uint32_t)n;
    return n;
}

static int d_read(void *self, void *to, int want)
{
    ssize_t n;
    (void)self;
    if (want <= 0) return AGAIN;
    if (!buf_len) {
        int big = want >= BUF;            /* small reads (a frame's header) take what is there in one go */
        n = recv(phone, big ? to : buf, big ? (size_t)want : sizeof buf, 0);
        if (n == 0) { page->ended = 1; return FAILED; }
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK || errno == ETIMEDOUT)) return AGAIN;
        if (n < 0) { page->ended = 2; return FAILED; }
        took((int)n);
        if (big) return (int)n;
        buf_at = 0; buf_len = (int)n;
    }
    n = want < buf_len ? want : buf_len;
    memcpy(to, buf + buf_at, n);
    buf_at += n; buf_len -= n;
    return (int)n;
}

static int d_write(void *self, void *from, int len)
{
    ssize_t n;
    (void)self;
    if (len <= 0) return AGAIN;
    n = send(phone, from, (size_t)len, MSG_NOSIGNAL);
    if (n > 0) { send_stalls = 0; page->tx += (uint32_t)n; return (int)n; }
    if (n < 0 && errno == EINTR) return AGAIN;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ETIMEDOUT) && ++send_stalls <= 20) return AGAIN;   /* 20 x 500 ms */
    page->ended = 2;
    return FAILED;
}

static void d_abort(void *self)
{
    if (phone >= 0) shutdown(phone, SHUT_RDWR);      /* wakes both threads */
    ((abort_fn)old_table[ABORT])(self);
}

/* ---- the handover ------------------------------------------------------------ */
static int hello(void)          /* a connection to the virtual phone, or -1 */
{
    struct sockaddr_un a;
    struct timeval tv = { 1, 0 };
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) return -1;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path, D_SOCK);
    fcntl(s, F_SETFD, FD_CLOEXEC);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (connect(s, (struct sockaddr *)&a, sizeof a) != 0 || !d_send(s, (uint32_t)getpid(), -1)) { close(s); return -1; }
    return s;
}

static struct d_page *open_page(void)
{
    void *p;
    int fd = open(D_PAGE, O_RDWR);
    if (fd < 0) return NULL;
    p = mmap(NULL, sizeof(struct d_page), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    return p == MAP_FAILED ? NULL : p;
}

static void take_over(void *self)
{
    struct timeval tv = { 1, 0 };
    uint32_t mode = D_USB;
    char yes = D_YES, no = D_NO;
    int fd = -1, ok;
    if (side >= 0) { close(side); side = -1; }
    side = hello();
    if (side < 0) return;                       /* no virtual phone: a cable. Nothing to say */
    ok = d_recv(side, &mode, &fd);
    if (!ok || mode != D_DIRECT) {
        if (fd >= 0) close(fd);
        lg("over USB%s", ok ? "" : ": the virtual phone did not answer");
        return;                                 /* side stays open: the USB side measures our share of the processor */
    }
    if (!page) page = open_page();
    if (fd < 0 || !page) {
        lg("over USB: %s", fd < 0 ? "the connection did not arrive" : "no shared page");
        if (fd >= 0) close(fd);
        if (send(side, &no, 1, MSG_NOSIGNAL) < 0) { /* it then hears nothing and gives up */ }
        return;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    page->rx = page->tx = page->worst = page->stalls = page->ended = 0; page->last_rx = ms();
    buf_at = buf_len = send_stalls = 0;
    if (send(side, &yes, 1, MSG_NOSIGNAL) != 1) {
        close(fd); lg("over USB: the virtual phone is gone");
        return;
    }
    phone = fd;
    old_table = *(void ***)self;
    memcpy(table, old_table - BEFORE, sizeof table);
    table[BEFORE + ABORT] = (void *)d_abort;
    table[BEFORE + READ] = (void *)d_read;
    table[BEFORE + WRITE] = (void *)d_write;
    *(void ***)self = table + BEFORE;
    direct = self;
    lg("DIRECT: Android Auto has the phone's Wi-Fi connection");
}

#ifdef WLAA_HOST_TEST
extern int real_start(void *);
extern void real_wait(void *);
#else
static void *next(const char *name)
{
    void *f = dlsym(RTLD_NEXT, name);
    if (!f) lg("%s not found", name);
    return f;
}
static int real_start(void *self)
{
    static int (*f)(void *);
    if (!f) f = (int (*)(void *))next("_ZN9Transport5startEv");
    return f ? f(self) : 0;
}
static void real_wait(void *self)
{
    static void (*f)(void *);
    if (!f) f = (void (*)(void *))next("_ZN9Transport11waitForExitEv");
    if (f) f(self);
}
#endif

/* The install script asks whether the unit loads two libraries named in one entry. */
__attribute__((constructor)) static void loaded(void)
{
    static const char w[] = "wlaa_direct loaded\n";
    if (getenv("WLAA_DIRECT_CHECK") && write(1, w, sizeof w - 1) < 0) { /* then it counts as not loaded */ }
}

/* Transport::start(): its two threads do not run yet. */
EXPORT int _ZN9Transport5startEv(void *self)
{
    if (!direct) take_over(self);
    return real_start(self);
}

/* Transport::waitForExit(): afterwards nobody uses the connection any more. */
EXPORT void _ZN9Transport11waitForExitEv(void *self)
{
    real_wait(self);
    if (self != direct) return;
    *(void ***)self = old_table;
    direct = NULL;
    lg("ended: %lu bytes from the phone, %lu to it", (unsigned long)page->rx, (unsigned long)page->tx);
    close(phone); phone = -1;
    if (side >= 0) { close(side); side = -1; }
}
