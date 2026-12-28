/*
 * wlaa_usb.c - wireless Android Auto, step 2b (TEST ONLY): devu-wlaa.so.
 *
 * A driver for the unit's io-usb with no hardware behind it. It listens on the
 * car's hotspot; when a phone that has just been through the Bluetooth step
 * (aabt_probe.c) connects, a USB phone already in Android Auto accessory mode
 * (18d1:2d00) appears on the unit, and its two bulk pipes carry the phone's
 * TCP stream. The unit starts its own Android Auto as with a cable, so the
 * cluster map hook has nothing to know about. When the phone goes, the device
 * is unplugged.
 *
 * The stock menu never starts a phone it doesn't know yet: it has to be picked
 * by hand once (connectionHandlingNewDeviceNotCarplay). After that it starts it
 * by itself, unless a session ended in FAILED_NO_GAL_DEVICE: then the phone is
 * on its saved blacklist until it is picked by hand again. That happens when the
 * unit's Android Auto gives up (5 pings without an answer) while the device is
 * still plugged in. Unplugged before that, it is only "disconnected", as with a
 * cable, and starts by itself the next time (both seen in the Golf). So a phone
 * that is gone must be unplugged within 5 s. A phone hangs up after
 * 10 s of silence and calls again, so until the unit has sent something, the
 * device stays plugged in while the phone's connections come and go.
 *
 * C port of the design of devu-vaa, korhojoa/qnx650-rpi-drivers rust/vchiq/vusb
 * (Copyright 2026 korhojoa, Apache-2.0), changed: the connection comes first
 * and the device second, no policy files, one phone at a time.
 *
 * With the switch D_USE there and wlaa_direct.c in the unit's Android Auto,
 * the virtual phone only announces the phone: Android Auto then gets the Wi-Fi
 * connection itself and the bulk pipes stay empty (wlaa_direct.h).
 *
 * Loaded by wlaa_start.sh only, never at boot; a restart clears it. It is
 * never unloaded: /tmp/wlaa.off makes it unplug and stop listening.
 * Log: /tmp/wlaa.log (512 KB cap). No phone data is logged.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include "wlaa_ddk.h"
#include "wlaa_direct.h"
#include <sys/ioctl.h>
#include <sys/mman.h>
#ifndef FIONREAD
#include <sys/filio.h>
#endif
#ifndef WLAA_HOST_TEST
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <dlfcn.h>
#include <net/if.h>
#include <net/if_media.h>
#include <sys/sockio.h>
#endif

#ifndef WLAA_DIR
#define WLAA_DIR "/tmp"
#endif
#ifndef WLAA_START_MS
#define WLAA_START_MS 300000      /* how long the unit may take to start Android Auto */
#endif
#ifndef WLAA_AWAY_MS
#define WLAA_AWAY_MS 30000        /* before that: how long the phone may be away */
#endif
#ifndef WLAA_GONE_MS
#define WLAA_GONE_MS 1500         /* the unit waits 750 ms before it believes a removal */
#endif
#ifndef WLAA_SILENT_MS
#define WLAA_SILENT_MS 4000       /* before the unit gives up (about 5 s, see above); the longest silence survived was 3.0 s */
#endif
#ifndef WLAA_STUCK_MS
#define WLAA_STUCK_MS 1500        /* data waits and the unit does not read: its Android Auto has ended, and is tried again 2 s later */
#endif
#define RUNNING_BYTES 100000      /* from the phone: past the greeting, Android Auto really runs */
#define READY   WLAA_DIR "/wlaa.ready"
#define SESSION WLAA_DIR "/wlaa.session"
#define OFF     WLAA_DIR "/wlaa.off"
#define LOGFILE WLAA_DIR "/wlaa.log"
#define ACTIVE  WLAA_DIR "/wlaa.active"   /* the time, while Android Auto runs: no new offer to the phone */
#ifndef WLAA_LEFT_MS
#define WLAA_LEFT_MS 1000         /* nobody on the hotspot any more and no data for this long: the phone is gone */
#endif
#define STATE   WLAA_DIR "/wlaa.state"    /* one line for the Status in the menu */
#define PHONE   WLAA_DIR "/wlaa.phone"    /* the time, while a phone is connected: wlaa_wifi reads it */
#define CP_ACTIVE WLAA_DIR "/wcp.active" /* the Bluetooth half: when CarPlay last had a phone (first_phone.h) */
#define SOCK_BUF (128 * 1024)     /* the most the unit gives (seen in the hook log) */
#define SESSION_S 90
#ifndef WLAA_COME_S
#define WLAA_COME_S 8             /* a phone that has not connected by then won't on this try */
#endif
#define LOG_CAP (512 * 1024)
#define SLOTS 8
#define MAX_STAGES 256
#define MAX_XFER (128 * 1024)
#define RX_CAP (256 * 1024)
#define MAX_NO_STARTS 3

/* ---- log --------------------------------------------------------------- */
static pthread_mutex_t log_mx = PTHREAD_MUTEX_INITIALIZER;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void lg(const char *fmt, ...)
{
    char line[400];
    struct stat st;
    va_list ap;
    int n, fd;
    int64_t t = now_ms();
    n = snprintf(line, sizeof line, "[%5ld.%03d] ", (long)(t / 1000), (int)(t % 1000));
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof line - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n';
    pthread_mutex_lock(&log_mx);
    if (stat(LOGFILE, &st) != 0 || st.st_size < LOG_CAP) {
        fd = open(LOGFILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            if (write(fd, line, n) < 0) { /* nothing to do */ }
            close(fd);
        }
    }
    pthread_mutex_unlock(&log_mx);
}

/* ---- what the virtual phone says about itself --------------------------- */
static const uint8_t d_device[18] = { 18, 1, 0, 2, 0, 0, 0, 64, 0xd1, 0x18, 0x00, 0x2d, 0, 1, 1, 2, 3, 1 };
static const uint8_t d_config[32] = {
    9, 2, 32, 0, 1, 1, 0, 0x80, 0xfa,
    9, 4, 0, 0, 2, 0xff, 0xff, 0, 0,
    7, 5, 0x81, 2, 0, 2, 0,
    7, 5, 0x01, 2, 0, 2, 0 };
static const uint8_t d_lang[4] = { 4, 3, 9, 4 };
static const char *const d_str[3] = { "Android", "Android Auto wireless", "WLAA0001" };

struct setup { uint8_t type, req; uint16_t value, index, length; };

static int control_in(const struct setup *s, uint8_t *out, int cap)
{
    uint8_t tmp[64];
    const uint8_t *src = NULL;
    const char *p;
    int n = 0;
    if (s->type == 0xc0 && s->req == 51) {              /* accessory protocol version 2 */
        tmp[0] = 2; tmp[1] = 0; src = tmp; n = 2;
    } else if (s->req == 6 && (s->type & 0x60) == 0) {
        switch (s->value >> 8) {
        case 1: src = d_device; n = sizeof d_device; break;
        case 2: src = d_config; n = sizeof d_config; break;
        case 3:
            if ((s->value & 0xff) == 0) { src = d_lang; n = sizeof d_lang; }
            else if ((s->value & 0xff) <= 3) {
                for (n = 2, p = d_str[(s->value & 0xff) - 1]; *p; p++) { tmp[n++] = (uint8_t)*p; tmp[n++] = 0; }
                tmp[0] = (uint8_t)n; tmp[1] = 3; src = tmp;
            }
            break;
        }
    } else if (s->req == 8 && s->type == 0x80) {        /* current configuration */
        tmp[0] = 1; src = tmp; n = 1;
    } else if (s->req == 0 && (s->type & 0xe0) == 0x80) { /* status */
        tmp[0] = tmp[1] = 0; src = tmp; n = 2;
    }
    if (n > s->length) n = s->length;
    if (n > cap) n = cap;
    if (n > 0) memcpy(out, src, n);
    return n;
}

/* ---- the unit's buffers are physical addresses --------------------------- */
#ifndef WLAA_HOST_TEST
static uint8_t *map_buf(uintptr_t phys, uint32_t len, void **base, size_t *mlen)
{
    uint32_t off = phys & 0xfff;
    *mlen = (off + len + 0xfff) & ~0xfffu;
    *base = mmap64(NULL, *mlen, PROT_READ | PROT_WRITE | PROT_NOCACHE, MAP_SHARED | MAP_PHYS,
                   NOFD, (off64_t)(phys & ~(uintptr_t)0xfff));
    return *base == MAP_FAILED ? NULL : (uint8_t *)*base + off;
}
static void unmap_buf(void *base, size_t mlen) { munmap(base, mlen); }
#else
static uint8_t *map_buf(uintptr_t phys, uint32_t len, void **base, size_t *mlen);
static void unmap_buf(void *base, size_t mlen);
static int hotspot_ip(void);
static int hotspot_link(void);
static int peer_ok(struct in_addr p);
#endif

/* ---- transfers ------------------------------------------------------------ */
struct xfer {
    void *urb;                      /* NULL: slot free */
    uint64_t seq;
    uint32_t total;
    int nst, ready;
    uint8_t *data;                  /* OUT: the bytes, copied while the unit's buffer is ours */
    struct { uintptr_t phys; uint32_t len; } st[MAX_STAGES];
};
static struct xfer in_x[SLOTS], out_x[SLOTS];
static uint64_t next_seq = 1;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
/* Transfers being handed back right now: an abort waits for its own. */
static struct { void *urb; pthread_t who; } handing[SLOTS * 2 + 4];

static struct w_hc *the_hc;
static int up;                      /* the rest: under mx */
static int plugged, change_pending;
static int data_fd = -1;
static uint32_t stream_gen;         /* +1 for every phone connection */
static uint32_t out_bytes, in_bytes;
/* The last read we answered with data. io-usb throws that data away without a
 * word when the read's timer (the unit's Android Auto: 2 s, counted in ticks
 * of 1 s) fires at the same moment, and then cancels the read. So the bytes
 * stay in rx until the unit reads again; a cancel before that puts them back. */
static void *held_urb;
static uint32_t held, give_back;
static uint32_t n_cancelled, n_returned, n_dead;
static int pipe_closed;
static uint32_t frame;
static struct setup cur_setup;
static int setup_logged;

static void put32(void *p, int off, uint32_t v) { *(volatile uint32_t *)((uint8_t *)p + off) = v; }

/* Never called with mx held: io-usb may submit the next transfer from here. */
static void hand_back(void *urb, uint32_t bytes, uint32_t status)
{
    void (*cb)(void *);
    put32(urb, W_URB_ALEN, bytes);
    put32(urb, W_URB_STATUS, status);
    memcpy(&cb, (uint8_t *)urb + W_URB_CALLBACK, sizeof cb);
    if (cb) cb(urb);
}

/* mx held: takes the transfer out of its slot; exactly one caller gets it. */
static void *take(struct xfer *x)
{
    void *urb = x->urb;
    size_t i;
    x->urb = NULL;
    for (i = 0; i < sizeof handing / sizeof handing[0]; i++)
        if (!handing[i].urb) { handing[i].urb = urb; handing[i].who = pthread_self(); break; }
    return urb;
}

/* mx not held. */
static void finish(void *urb, uint32_t bytes, uint32_t status)
{
    size_t i;
    hand_back(urb, bytes, status);
    pthread_mutex_lock(&mx);
    for (i = 0; i < sizeof handing / sizeof handing[0]; i++)
        if (handing[i].urb == urb && pthread_equal(handing[i].who, pthread_self())) { handing[i].urb = NULL; break; }
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
}

static struct xfer *find(struct xfer *t, void *urb)
{
    int i;
    for (i = 0; i < SLOTS; i++) if (t[i].urb == urb) return &t[i];
    return NULL;
}

static struct xfer *oldest(struct xfer *t)
{
    struct xfer *b = NULL;
    int i;
    for (i = 0; i < SLOTS; i++)
        if (t[i].urb && t[i].ready && (!b || t[i].seq < b->seq)) b = &t[i];
    return b;
}

static int flush(struct xfer *t)
{
    void *urbs[SLOTS];
    uint8_t *old[SLOTS];
    int i, n = 0;
    pthread_mutex_lock(&mx);
    for (i = 0; i < SLOTS; i++)
        if (t[i].urb) { old[n] = t[i].data; t[i].data = NULL; urbs[n++] = take(&t[i]); }
    pthread_mutex_unlock(&mx);
    for (i = 0; i < n; i++) { free(old[i]); finish(urbs[i], 0, W_ST_ERROR); }
    return n;
}

/* One stage of a bulk transfer; returns a status, W_ST_OK = accepted. */
static uint32_t submit(int is_in, void *urb, uintptr_t phys, uint32_t len, int last)
{
    struct xfer *t = is_in ? in_x : out_x, *x;
    uint32_t rc = W_ST_OK;
    int i;
    pthread_mutex_lock(&mx);
    if (!plugged) { pthread_mutex_unlock(&mx); return W_ST_ERROR; }
    x = find(t, urb);
    if (is_in && !x) {
        held = 0; held_urb = NULL;          /* the unit reads on: it has the last answer */
        /* The same buffer again: its older read is over, only nobody told us. */
        for (i = 0; i < SLOTS; i++)
            if (t[i].urb && t[i].ready && t[i].st[0].phys == phys) { t[i].urb = NULL; n_dead++; }
    }
    if (!x) {
        x = find(t, NULL);
        if (!x) { pthread_mutex_unlock(&mx); return W_ST_NOMEM; }
        x->urb = urb; x->seq = next_seq++; x->total = 0; x->nst = 0; x->ready = 0; x->data = NULL;
    }
    if (x->ready || x->nst == MAX_STAGES || len > MAX_XFER - x->total) rc = W_ST_ERROR;
    else {
        x->st[x->nst].phys = phys; x->st[x->nst].len = len; x->nst++;
        x->total += len;
    }
    if (rc == W_ST_OK && last) {
        if (!is_in) {
            uint32_t off = 0;
            x->data = malloc(x->total);
            if (!x->data) rc = W_ST_NOMEM;
            for (i = 0; rc == W_ST_OK && i < x->nst; i++) {
                void *base; size_t mlen;
                uint8_t *p = map_buf(x->st[i].phys, x->st[i].len, &base, &mlen);
                if (!p) { rc = W_ST_ERROR; break; }
                memcpy(x->data + off, p, x->st[i].len);
                off += x->st[i].len;
                unmap_buf(base, mlen);
            }
        }
        if (rc == W_ST_OK) { x->ready = 1; pthread_cond_broadcast(&cv); }
    }
    if (rc != W_ST_OK) { free(x->data); x->data = NULL; x->urb = NULL; }
    pthread_mutex_unlock(&mx);
    return rc;
}

/* ---- plugging and unplugging ---------------------------------------------- */
static int pipes_open;            /* mx: bulk pipes of ours that a program has open */
static int direct;                /* mx: the phone's connection is with Android Auto */

static void rescan(void)
{
#ifndef WLAA_HOST_TEST
    if (the_hc && the_hc->coid > 0) MsgSendPulse(the_hc->coid, -1, 1, 0);
#endif
}

static pthread_mutex_t send_mx = PTHREAD_MUTEX_INITIALIZER;   /* held while a socket is in use for sending */

/* mx not held. The device stays plugged in; what the unit sends now waits. */
static void set_stream(int fd)
{
    pthread_mutex_lock(&mx);
    if (data_fd >= 0) shutdown(data_fd, SHUT_RDWR);
    data_fd = fd; stream_gen++;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
}

/* A socket no longer in data_fd: closed once the sender is done with it. */
static void close_stream(int fd)
{
    pthread_mutex_lock(&send_mx);
    close(fd);
    pthread_mutex_unlock(&send_mx);
}

static void nap(int ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
}

static void plug(void)
{
    int i, waiting = 1;
    pthread_mutex_lock(&mx);
    out_bytes = in_bytes = 0; held = give_back = 0; held_urb = NULL; n_cancelled = n_returned = n_dead = 0; pipe_closed = 0; setup_logged = 0;
    plugged = 1; change_pending = 1; direct = 0; pipes_open = 0;
    pthread_mutex_unlock(&mx);
    lg("virtual phone plugged in");
    for (i = 0; i < 10 && waiting; i++) {
        rescan();
        nap(100);
        pthread_mutex_lock(&mx); waiting = change_pending; pthread_mutex_unlock(&mx);
    }
    if (waiting) lg("the USB system has not looked at the new device yet");
}

static void unplug(const char *why)
{
    int i, fd, was;
    pthread_mutex_lock(&mx);
    was = plugged;
    fd = data_fd; data_fd = -1; stream_gen++;
    plugged = 0;
    if (was) change_pending = 1;
    if (fd >= 0) shutdown(fd, SHUT_RDWR);     /* wakes the sender; it no longer uses fd after this lock */
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
    if (!was && fd < 0) return;
    lg("virtual phone unplugged: %s (to phone %lu, from phone %lu bytes)", why,
       (unsigned long)out_bytes, (unsigned long)in_bytes);
    flush(in_x); flush(out_x);
    for (i = 0; i < 6; i++) { rescan(); nap(50); }
}

/* ---- the unit -> the phone -------------------------------------------------- */
static int send_all(int fd, uint32_t gen, const uint8_t *p, uint32_t n)
{
    int stalls = 0, cur;
    while (n) {
        ssize_t k = send(fd, p, n, 0);
        if (k > 0) { p += k; n -= (uint32_t)k; stalls = 0; continue; }
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ETIMEDOUT)) {
            pthread_mutex_lock(&mx); cur = gen == stream_gen; pthread_mutex_unlock(&mx);
            if (cur && ++stalls <= 20) continue;       /* 20 x 500 ms */
        }
        return 0;
    }
    return 1;
}

static void *out_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mx);
    for (;;) {
        struct xfer *x = oldest(out_x);
        uint8_t *data;
        uint32_t n, gen;
        uint64_t seq;
        int fd, ok;
        if (!x || data_fd < 0) { pthread_cond_wait(&cv, &mx); continue; }
        data = x->data; x->data = NULL; x->ready = 0;    /* the bytes are ours; the transfer stays cancellable */
        n = x->total; seq = x->seq; fd = data_fd; gen = stream_gen;
        pthread_mutex_unlock(&mx);
        pthread_mutex_lock(&send_mx);
        pthread_mutex_lock(&mx); ok = gen == stream_gen; pthread_mutex_unlock(&mx);
        ok = ok && send_all(fd, gen, data, n);
        pthread_mutex_unlock(&send_mx);
        free(data);
        pthread_mutex_lock(&mx);
        if (gen == stream_gen) { if (ok) out_bytes += n; else shutdown(fd, SHUT_RDWR); }
        if (x->urb && x->seq == seq) {
            void *urb = take(x);
            pthread_mutex_unlock(&mx);
            finish(urb, ok ? n : 0, ok ? W_ST_OK : W_ST_ERROR);
            pthread_mutex_lock(&mx);
        }
    }
    return NULL;
}

/* ---- the phone -> the unit -------------------------------------------------- */
static uint8_t rx[RX_CAP];
static uint32_t rx_head, rx_len;     /* used by net_thread only */

static void rx_empty(void)           /* another stream: nothing of the old one may follow */
{
    pthread_mutex_lock(&mx);
    rx_head = rx_len = 0; held = give_back = 0; held_urb = NULL;
    pthread_mutex_unlock(&mx);
}

/* Hands waiting bytes to the oldest waiting read. Returns 1 if it did. */
static int serve_in(void)
{
    struct xfer *x;
    void *urb;
    uint32_t n, off = 0, st = W_ST_OK;
    int i;
    pthread_mutex_lock(&mx);
    if (give_back) {
        rx_head = (rx_head + RX_CAP - give_back) % RX_CAP; rx_len += give_back; in_bytes -= give_back;
        give_back = 0; n_returned++;
    }
    x = oldest(in_x);
    if (!x || !rx_len) { pthread_mutex_unlock(&mx); return 0; }
    n = rx_len < x->total ? rx_len : x->total;
    for (i = 0; i < x->nst && off < n; i++) {
        uint32_t k = x->st[i].len < n - off ? x->st[i].len : n - off, a;
        void *base; size_t mlen;
        uint8_t *p = map_buf(x->st[i].phys, k, &base, &mlen);
        if (!p) { st = W_ST_ERROR; break; }
        a = RX_CAP - rx_head < k ? RX_CAP - rx_head : k;
        memcpy(p, rx + rx_head, a);
        memcpy(p + a, rx, k - a);
        unmap_buf(base, mlen);
        rx_head = (rx_head + k) % RX_CAP; rx_len -= k; off += k;
    }
    in_bytes += off;
    held = off; held_urb = x->urb;
    urb = take(x);
    pthread_mutex_unlock(&mx);
    finish(urb, st == W_ST_OK ? n : 0, st);
    return 1;
}

static struct in_addr my_ip;
/* Facts of the unit, from units/<train>.conf through the mount options. */
static char ap_if[16] = "uap0";
static int ap_port = 7501;

static void read_options(const char *o)
{
    const char *p;
    if (!o) return;
    if ((p = strstr(o, "apport=")) != NULL && atoi(p + 7) > 0 && atoi(p + 7) < 65536) ap_port = atoi(p + 7);
    if ((p = strstr(o, "apif=")) != NULL) {
        size_t n = strcspn(p + 5, ", ");
        if (n > 0 && n < sizeof ap_if) { memcpy(ap_if, p + 5, n); ap_if[n] = 0; }
    }
}

#ifndef WLAA_HOST_TEST
static int hotspot_ip(void)
{
    struct ifreq ifr;
    int ok, s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    memset(&ifr, 0, sizeof ifr);
    memcpy(ifr.ifr_name, ap_if, sizeof ap_if <= sizeof ifr.ifr_name ? sizeof ap_if : sizeof ifr.ifr_name);
    ok = ioctl(s, SIOCGIFADDR, &ifr) == 0;
    if (ok) my_ip = ((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr;
    close(s);
    return ok && my_ip.s_addr != 0;
}
/* 1: somebody is on the hotspot, 0: nobody (or it is off), -1: the driver does
 * not say. A question, no command. Golf: 3 with the phone on it, 1 without. */
static int hotspot_link(void)
{
    struct ifmediareq m;
    int rc, s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    memset(&m, 0, sizeof m);
    memcpy(m.ifm_name, ap_if, sizeof ap_if <= sizeof m.ifm_name ? sizeof ap_if : sizeof m.ifm_name);
    rc = ioctl(s, SIOCGIFMEDIA, &m);
    close(s);
    if (rc != 0 || !(m.ifm_status & IFM_AVALID)) return -1;
    return (m.ifm_status & IFM_ACTIVE) != 0;
}
static int peer_ok(struct in_addr p)     /* on the hotspot, and not the unit itself (its MirrorLink asks here too) */
{
    return p.s_addr != my_ip.s_addr && ((p.s_addr ^ my_ip.s_addr) & htonl(0xffffff00)) == 0;
}
#endif

/* The Bluetooth side writes the time (seconds since start) at which it gave a
 * phone the hotspot's details. */
static long stamp(const char *file)   /* 0: none */
{
    char b[32];
    long t;
    int n, fd = open(file, O_RDONLY);
    if (fd < 0) return 0;
    n = (int)read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    t = strtol(b, NULL, 10);
    return t > 0 && t <= (long)(now_ms() / 1000) ? t : 0;
}
static int session_fresh(void)
{
    long t = stamp(SESSION);
    return t && (long)(now_ms() / 1000) - t <= SESSION_S;
}

/* CarPlay has the car, or an iPhone is on its way: an Android phone sent here before that comes too late. */
static int carplay_busy(void)
{
    long t = stamp(CP_ACTIVE);
    return t && (long)(now_ms() / 1000) - t <= 6;
}

static int open_listener(void)
{
    struct sockaddr_in a;
    int one = 1, buf = SOCK_BUF, s;
    if (!hotspot_ip()) return -1;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    fcntl(s, F_SETFD, FD_CLOEXEC);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &buf, sizeof buf);   /* before listen: the window is agreed at connect */
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, &buf, sizeof buf);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(ap_port);
    a.sin_addr = my_ip;
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 4) != 0) {
        int e = errno;
        close(s);
        errno = e;
        return -1;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    return s;
}

static int accept_phone(int s)
{
    struct sockaddr_in p;
    socklen_t len = sizeof p;
    struct timeval tv = { 0, 500000 };
    int one = 1, fd = accept(s, (struct sockaddr *)&p, &len);
    if (fd < 0) return -1;
    if (!peer_ok(p.sin_addr)) {
        static int n;
        if (p.sin_addr.s_addr != my_ip.s_addr && n++ < 5) lg("connection refused: not from a phone on the hotspot");
        close(fd); return -1;
    }
    if (!session_fresh()) { lg("connection refused: no Bluetooth step just before it"); close(fd); return -1; }
    if (carplay_busy()) { lg("connection refused: CarPlay has a phone"); close(fd); return -1; }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* Written over in place, always the same length: emptied first, a reader could find nothing in it and
 * think the phone had left (frekbou, issue 11: the car's Wi-Fi came back on during a session). */
static void write_time(const char *file)
{
    char b[32];
    int n = snprintf(b, sizeof b, "%10ld\n", (long)(now_ms() / 1000));
    int fd = open(file, O_WRONLY | O_CREAT, 0644);
    if (fd < 0) return;
    if (write(fd, b, n) < 0) { /* the phone may then be offered a second connection */ }
    close(fd);
}

static void write_state(const char *what)
{
    int fd = open(STATE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, what, strlen(what)) < 0) { /* only Status misses it */ }
    close(fd);
}

static void write_ready(void)
{
    char b[64];
    int n = snprintf(b, sizeof b, "%s %d\n", inet_ntoa(my_ip), ap_port);
    int fd = open(READY, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, b, n) < 0) { /* the Bluetooth side then stays quiet */ }
    close(fd);
}

/* ---- the direct way: Android Auto takes the connection itself --------------- */
static int dir_s = -1;            /* where Android Auto asks */
static int owner = -1;            /* the Android Auto that asked: open as long as it runs */
static uint32_t owner_pid;
static struct d_page *dpage;

static void direct_open(void)
{
    struct sockaddr_un a;
    int fd;
    while (dir_s >= 0 && (fd = accept(dir_s, NULL, NULL)) >= 0) close(fd);   /* who asked before this phone came */
    if (dir_s >= 0) return;
    if (!dpage) {
        void *p;
        fd = open(D_PAGE, O_RDWR | O_CREAT, 0600);
        if (fd < 0) return;
        if (ftruncate(fd, sizeof *dpage) != 0) { close(fd); return; }
        p = mmap(NULL, sizeof *dpage, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        if (p == MAP_FAILED) return;
        dpage = p;
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path, D_SOCK);
    unlink(D_SOCK);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 2) != 0) {
        static int told;
        if (!told++) lg("the direct way is not available: errno %d. USB is used", errno);
        close(fd);
        return;
    }
    chmod(D_SOCK, 0600);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    dir_s = fd;
}

/* An Android Auto that is about to start asks: is this phone yours to give?
 * Only if it has opened OUR pipes (else it has a phone on a cable) and nothing
 * has been said over them yet. Returns 1 when it has the connection. */
static int direct_offer(int fd)
{
    struct timeval tv = { 1, 0 };
    uint32_t pid = 0;
    int c, x = -1, ours;
    char yes = 0;
    if (dir_s < 0 || (c = accept(dir_s, NULL, NULL)) < 0) return 0;
    fcntl(c, F_SETFD, FD_CLOEXEC);
    fcntl(c, F_SETFL, fcntl(c, F_GETFL) & ~O_NONBLOCK);
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (!d_recv(c, &pid, &x)) { if (x >= 0) close(x); close(c); return 0; }
    if (x >= 0) close(x);
    pthread_mutex_lock(&mx);
    ours = plugged && pipes_open > 0;
    pthread_mutex_unlock(&mx);
    if (!ours) { d_send(c, D_USB, -1); close(c); return 0; }
    if (owner >= 0) close(owner);
    owner = c; owner_pid = pid;
    pthread_mutex_lock(&mx);
    ours = !out_bytes && !in_bytes && !rx_len && !held && !give_back && !oldest(out_x);
    pthread_mutex_unlock(&mx);
    if (!ours || fd < 0 || access(D_USE, F_OK) != 0) {
        d_send(c, D_USB, -1);
        lg("Android Auto runs over the virtual USB phone%s", ours ? "" : ": the talk had begun already");
        return 0;
    }
    if (!d_send(c, D_DIRECT, fd)) { lg("the connection could not be handed over: errno %d. USB is used", errno); return 0; }
    if (recv(c, &yes, 1, 0) != 1 || yes != D_YES) {
        /* 'N': it stays with USB, and so do we. No answer: it may have it or not, so nobody may go on with it. */
        lg("Android Auto did not take the connection%s", yes == D_NO ? ". USB is used" : ": starting over");
        if (yes != D_NO) shutdown(fd, SHUT_RDWR);
        return 0;
    }
    pthread_mutex_lock(&mx);
    direct = 1; data_fd = -1; stream_gen++;       /* not shut down: it is in use */
    pthread_mutex_unlock(&mx);
    return 1;
}

/* How busy the unit is: the same line for both ways, so that they can be compared. */
#ifdef WLAA_HOST_TEST
static void load_line(int first) { (void)first; }
#else
/* Looked up, not linked: a unit without them only misses this line. */
static int (*clock_id)(pid_t, int);
static int n_cpu;
static uint64_t cpu_ns(int pid, int tid)
{
    struct timespec t;
    int id = clock_id(pid, tid);
    if (id == -1 || clock_gettime(id, &t) != 0) return 0;
    return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}
static void load_line(int first)
{
    static uint64_t t0, idle0, aa0, usb0;
    static uint32_t pid0;
    uint64_t t = (uint64_t)now_ms() * 1000000ull, idle = 0, aa, usb, all;
    int i, n;
    struct stat st;
    if (!n_cpu) {
        struct syspage_entry **sp = (struct syspage_entry **)dlsym(RTLD_DEFAULT, "_syspage_ptr");
        clock_id = (int (*)(pid_t, int))dlsym(RTLD_DEFAULT, "ClockId");
        n_cpu = clock_id && sp && *sp ? (*sp)->num_cpu : -1;
        if (n_cpu < 0) lg("this unit does not tell how busy it is");
    }
    if (n_cpu < 1) return;
    n = n_cpu;
    for (i = 1; i <= n; i++) idle += cpu_ns(1, i);     /* the kernel's idle threads, one per core */
    aa = owner >= 0 && owner_pid ? cpu_ns((int)owner_pid, 0) : 0;
    usb = cpu_ns(getpid(), 0);
    all = (t - t0) * n / 1000;                         /* tenths of a percent of all cores */
    if (!first && all && owner_pid == pid0) {
        unsigned bi = (unsigned)((idle - idle0) / all);
        unsigned ba = (unsigned)((aa - aa0) / all), bu = (unsigned)((usb - usb0) / all);
        lg("%s: unit %u.%u%% busy, Android Auto %u.%u%%, USB program %u.%u%%, %lu MB free",
           direct ? "DIRECT" : "USB", bi < 1000 ? (1000 - bi) / 10 : 0, bi < 1000 ? (1000 - bi) % 10 : 0,
           ba / 10, ba % 10, bu / 10, bu % 10, stat("/proc", &st) == 0 ? (unsigned long)(st.st_size / 1048576) : 0ul);
    }
    t0 = t; idle0 = idle; aa0 = aa; usb0 = usb; pid0 = owner_pid;
}
#endif

/* Android Auto has the connection. Here we only watch, and unplug when it is over. */
static const char *serve_direct(int fd, int s, int *next)
{
    int64_t since = now_ms(), report = since, beat = 0, phone_beat = 0, link_at = 0, left = 0, read_ok = since, unread = 0;
    uint32_t rx = 0, last_in = 0, last_out = 0, silent;
    int linked = 0, link, waiting, runs = 0, closed;
    const char *why = NULL;
    lg("DIRECT: Android Auto has the connection, the virtual USB phone only announces it");
    while (!why) {
        struct pollfd p[2];
        char c;
        p[0].fd = s; p[0].events = POLLIN; p[0].revents = 0;
        p[1].fd = owner; p[1].events = POLLIN; p[1].revents = 0;
        if (poll(p, 2, 200) < 0 && errno != EINTR) why = "poll failed";
        if (p[1].revents && recv(owner, &c, 1, 0) <= 0) why = "the unit ended Android Auto";
        if (p[0].revents && (*next = accept_phone(s)) >= 0) why = "the phone connected again";
        if (now_ms() - phone_beat >= 1000) { phone_beat = now_ms(); write_time(PHONE); }
        pthread_mutex_lock(&mx);
        out_bytes = dpage->tx; in_bytes = dpage->rx; closed = pipe_closed;
        pthread_mutex_unlock(&mx);
        waiting = 0;
        if (ioctl(fd, FIONREAD, &waiting) != 0) waiting = 0;
        if (dpage->rx != rx || !waiting) {
            if (dpage->rx != rx && now_ms() - beat >= 1000) { beat = now_ms(); write_time(ACTIVE); }
            rx = dpage->rx; read_ok = now_ms();
        }
        if (now_ms() - read_ok > unread) unread = now_ms() - read_ok;
        if (!runs && dpage->rx && dpage->tx) {
            runs = 1;
            lg("the unit started Android Auto");
            write_state("Android Auto is running, direct\n");
        }
        if (now_ms() - link_at >= 200) {
            link_at = now_ms();
            link = hotspot_link();
            if (link == 1) { linked = 1; left = 0; }
            else if (link == 0 && linked && !left) left = link_at;
            else if (link < 0) left = 0;
        }
        silent = (uint32_t)now_ms() - dpage->last_rx;
        if (silent > 0x7fffffffu) silent = 0;          /* it arrived just now */
        if (rx > RUNNING_BYTES && !why) {
            if (now_ms() - read_ok > WLAA_STUCK_MS) why = "the unit stopped reading";
            else if (!waiting && left && now_ms() - left > WLAA_LEFT_MS && silent > WLAA_LEFT_MS) why = "the phone left the hotspot";
            else if (!waiting && silent > WLAA_SILENT_MS) why = "the phone went silent";
        }
        if (closed) why = "the unit ended Android Auto";
        else if (dpage->ended) why = dpage->ended == 1 ? "the phone ended the connection" : "the connection was lost";
        if (!runs && now_ms() - since > WLAA_AWAY_MS) why = "the unit did not start Android Auto";
        if (access(OFF, F_OK) == 0) why = "switched off";
        if (now_ms() - report >= 10000) {
            uint32_t worst = __sync_lock_test_and_set(&dpage->worst, 0);
            lg("10 s: %lu bytes to the phone, %lu from it, %d waiting; longest silence %lu ms, %lu over 250 ms so far; longest without a read %ld ms",
               (unsigned long)(dpage->tx - last_out), (unsigned long)(dpage->rx - last_in), waiting,
               (unsigned long)worst, (unsigned long)dpage->stalls, (long)unread);
            load_line(0);
            last_out = dpage->tx; last_in = dpage->rx; unread = 0; report = now_ms();
        }
    }
    shutdown(fd, SHUT_RDWR);                            /* for Android Auto too */
    return why;
}

/* From plug to unplug. Returns a newer connection of the phone that replaces a
 * session that had started, or -1. *started: the unit really talked to it. */
static int serve_phone(int fd, int s, int *started)
{
    int64_t since = now_ms(), report = since, away = 0, last_rx = since, beat = 0, gap, worst = 0;
    int stalls = 0, got = 0;
    socklen_t blen = sizeof got;
    const char *why = NULL, *lost;
    int next = -1, closed, calls = 1;
    int64_t read_ok = since, phone_beat = 0, unread = 0, link_at = 0, left = 0;
    int link, linked = 0, runs = 0;
    uint32_t keep, was_in = 0, cancelled, returned, dead;
    uint32_t outb, inb, last_out = 0, last_in = 0;
    rx_empty();
    set_stream(fd);
    getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &got, &blen);
    lg("phone connected over the hotspot (receive buffer %d)", got);
    write_state("a phone is connected, but Android Auto has NOT started yet\n");
    direct_open();
    load_line(1);
    plug();
    while (!why) {
        struct pollfd p[2];
        lost = NULL;
        if (!runs && direct_offer(fd)) { why = serve_direct(fd, s, &next); break; }
        while (serve_in()) { }
        pthread_mutex_lock(&mx); keep = held + give_back; pthread_mutex_unlock(&mx);   /* only serve_in raises it */
        if (now_ms() - phone_beat >= 1000) { phone_beat = now_ms(); write_time(PHONE); }
        p[0].fd = s; p[0].events = POLLIN; p[0].revents = 0;
        p[1].fd = fd; p[1].events = POLLIN; p[1].revents = 0;
        /* Bytes are waiting for the unit to read: look again soon. */
        if (rx_len) {
            struct timespec t;
            clock_gettime(CLOCK_REALTIME, &t);
            t.tv_nsec += 5 * 1000000L;
            if (t.tv_nsec >= 1000000000L) { t.tv_nsec -= 1000000000L; t.tv_sec++; }
            pthread_mutex_lock(&mx);
            if (!oldest(in_x)) pthread_cond_timedwait(&cv, &mx, &t);
            pthread_mutex_unlock(&mx);
        }
        if (poll(p, fd >= 0 && rx_len + keep < RX_CAP ? 2 : 1, rx_len ? 0 : 200) < 0 && errno != EINTR) why = "poll failed";
        if (fd >= 0 && p[1].revents && rx_len + keep < RX_CAP) {
            uint32_t tail = (rx_head + rx_len) % RX_CAP;
            uint32_t room = RX_CAP - rx_len - keep, k = RX_CAP - tail < room ? RX_CAP - tail : room;
            ssize_t n = recv(fd, rx + tail, k, 0);
            if (n > 0) {
                rx_len += (uint32_t)n;
                gap = now_ms() - last_rx; last_rx += gap;
                if (gap > worst) worst = gap;
                if (gap > 250) stalls++;
                if (last_rx - beat >= 1000) {
                    int run;
                    beat = last_rx;
                    pthread_mutex_lock(&mx); run = out_bytes > 0; pthread_mutex_unlock(&mx);
                    if (run) write_time(ACTIVE);
                }
            }
            else if (n == 0) lost = "the phone ended the connection";
            else if (errno != EINTR && errno != EAGAIN) lost = "the connection was lost";
        }
        if (p[0].revents && (next = accept_phone(s)) >= 0) lost = "the phone connected again";
        pthread_mutex_lock(&mx);
        outb = out_bytes; inb = in_bytes; closed = pipe_closed;
        cancelled = n_cancelled; returned = n_returned; dead = n_dead;
        pthread_mutex_unlock(&mx);
        if (!runs && outb && inb) {
            runs = 1;
            lg("the unit started Android Auto, %ld s after the phone came", (long)((now_ms() - since) / 1000));
            write_state("Android Auto is running\n");
        }
        if (now_ms() - link_at >= 200) {       /* the hotspot switched off, or the phone left it: sooner than by silence */
            link_at = now_ms();
            link = hotspot_link();
            if (link == 1) { linked = 1; left = 0; }
            else if (link == 0 && linked && !left) left = link_at;
            else if (link < 0) left = 0;
        }
        if (lost && outb) why = lost;
        else if (lost) {                       /* not started yet: keep the device, change the stream */
            set_stream(-1);
            if (fd >= 0) close_stream(fd);
            fd = next; next = -1;
            rx_empty();
            if (fd < 0) away = now_ms();
            else {
                set_stream(fd); last_rx = now_ms();
                if (++calls <= 3 || calls % 10 == 0)
                    lg("the phone called again (%d): still waiting for the unit to start Android Auto", calls);
            }
        }
        if (fd < 0 && now_ms() - away > WLAA_AWAY_MS) why = "the phone went away before Android Auto started";
        if (outb && rx_len && now_ms() - read_ok > unread) unread = now_ms() - read_ok;
        if (inb != was_in || !rx_len) { was_in = inb; read_ok = now_ms(); }
        if (outb && inb > RUNNING_BYTES && !why) {
            if (now_ms() - read_ok > WLAA_STUCK_MS) why = "the unit stopped reading";
            else if (!rx_len && left && now_ms() - left > WLAA_LEFT_MS && now_ms() - last_rx > WLAA_LEFT_MS) why = "the phone left the hotspot";
            else if (!rx_len && now_ms() - last_rx > WLAA_SILENT_MS) why = "the phone went silent";
        }
        if (closed) why = "the unit ended Android Auto";
        if (!outb && now_ms() - since > WLAA_START_MS) why = "the unit did not start Android Auto";
        if (access(OFF, F_OK) == 0) why = "switched off";
        if (now_ms() - report >= 10000) {
            lg("10 s: %lu bytes to the phone, %lu from it, %lu waiting; longest silence %ld ms, %d over 250 ms; longest without a read %ld ms",
               (unsigned long)(outb - last_out), (unsigned long)(inb - last_in), (unsigned long)rx_len,
               (long)worst, stalls, (long)unread);
            if (cancelled || returned || dead)
                lg("reads given up by the unit so far: %lu; data put back: %lu; forgotten reads: %lu",
                   (unsigned long)cancelled, (unsigned long)returned, (unsigned long)dead);
            load_line(0);
            worst = 0; stalls = 0; unread = 0;
            last_out = outb; last_in = inb; report = now_ms();
        }
    }
    pthread_mutex_lock(&mx); *started = out_bytes > 0 && in_bytes > 0; pthread_mutex_unlock(&mx);
    unlink(ACTIVE);
    unplug(why);
    if (owner >= 0) { close(owner); owner = -1; owner_pid = 0; }
    write_state("no phone is connected\n");
    if (fd >= 0) close_stream(fd);
    nap(WLAA_GONE_MS);
    return next;
}

static void *net_thread(void *arg)
{
    int s = -1, fd = -1, no_start = 0, started, told = 0, missed = 0;
    long sent, seen = 0;
    (void)arg;
    for (;;) {
        if (access(OFF, F_OK) == 0 || no_start >= MAX_NO_STARTS) {
            if (fd >= 0) { close(fd); fd = -1; }
            if (s >= 0) {
                close(s); s = -1; unlink(READY);
                lg(no_start >= MAX_NO_STARTS ? "RESULT: Android Auto did not start %d times: stopped until the next restart"
                                             : "switched off", no_start);
            }
            nap(1000);
            continue;
        }
        if (s < 0) {
            s = open_listener();
            if (s < 0) { if (!told++) lg("cannot listen on the hotspot yet: errno %d", errno); nap(2000); continue; }
            told = 0;
            lg("listening on the hotspot %s, port %d", ap_if, ap_port);
            write_ready();
        }
        if (fd < 0) {
            struct pollfd p;
            p.fd = s; p.events = POLLIN; p.revents = 0;
            if (poll(&p, 1, 500) <= 0) {
                /* A phone connects within a second or two of being sent here. In the Golf (2026-12-25)
                 * one joined the hotspot eleven times and never came: so open the port anew. */
                sent = stamp(SESSION);
                if (sent && sent != seen && (long)(now_ms() / 1000) - sent >= WLAA_COME_S) {
                    seen = sent;
                    if (++missed <= 5 || missed % 20 == 0) lg("the phone was sent here but did not come (%d): the port is opened anew", missed);
                    close(s); s = -1;
                }
                continue;
            }
            fd = accept_phone(s);
            if (fd < 0) continue;
        }
        fd = serve_phone(fd, s, &started);
        if (started) { no_start = 0; lg("RESULT: the unit and the phone talked Android Auto over Wi-Fi"); }
        else no_start++;
    }
    return NULL;
}

/* ---- io-usb calls these ------------------------------------------------------ */
static int start_thread(void *(*fn)(void *))
{
    pthread_t t;
    pthread_attr_t a;
    sigset_t all, old;
    int rc;
    sigfillset(&all);                    /* io-usb takes its signals in its main thread */
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 64 * 1024);
    rc = pthread_create(&t, &a, fn, NULL);
    pthread_attr_destroy(&a);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return rc == 0;
}

static char cname[] = "wlaa";

static uint32_t hc_init(struct w_hc *hc, uint32_t flags, char *args)
{
    (void)flags;
    if (up) { lg("already loaded: refused"); return W_HC_FAIL; }
    if (!hc->cname) hc->cname = cname;
    hc->num_root_hubs = 1;
    the_hc = hc;
    up = 1;
    read_options(args);
    unlink(READY);
    write_state("no phone is connected\n");
    lg("devu-wlaa step 3 (%s %s)", __DATE__, __TIME__);
    if (!start_thread(out_thread) || !start_thread(net_thread)) lg("thread not started");
    return 0;
}
static uint32_t hc_shutdown(struct w_hc *hc)
{
    int fd;
    (void)hc;
    lg("shutdown");
    unlink(READY);
    fd = open(OFF, O_WRONLY | O_CREAT, 0644);
    if (fd >= 0) close(fd);
    unplug("driver shut down");
    return 0;
}
static uint32_t hc_bus_state(struct w_hc *hc, uint32_t s) { (void)hc; (void)s; return 0; }
static void *hc_dma_malloc(struct w_hc *hc, size_t n) { (void)hc; return malloc(n); }
static uint32_t hc_dma_free(struct w_hc *hc, uint32_t *p, size_t n) { (void)hc; (void)n; free(p); return 0; }
static uint32_t hc_set_feature(struct w_hc *hc, uint32_t port, uint32_t f)
{
    (void)hc; (void)port;
    if (f == W_PORT_RESET) { pthread_mutex_lock(&mx); change_pending = 0; pthread_mutex_unlock(&mx); }
    return 0;
}
static uint32_t hc_clear_feature(struct w_hc *hc, uint32_t port, uint32_t f) { (void)hc; (void)port; (void)f; return 0; }
static uint32_t hc_port_status(struct w_hc *hc, uint32_t *changed)
{
    (void)hc;
    pthread_mutex_lock(&mx); *changed = change_pending ? 1 : 0; pthread_mutex_unlock(&mx);
    return 0;
}
static uint32_t hc_connected(struct w_hc *hc, uint32_t port)
{
    int c;
    (void)hc; (void)port;
    pthread_mutex_lock(&mx);
    c = plugged;
    if (!c) change_pending = 0;
    pthread_mutex_unlock(&mx);
    return c ? 0 : W_HC_FAIL;
}
static uint32_t hc_speed(struct w_hc *hc, uint32_t port) { (void)hc; (void)port; return W_SPEED_HIGH; }
static uint32_t hc_frame(struct w_hc *hc) { (void)hc; return __sync_add_and_fetch(&frame, 1); }

static uint8_t ed_addr(void *ed) { return *((volatile uint8_t *)ed + W_ED_ADDR); }
static void ed_priv(void *ed, uintptr_t v) { void *p = (void *)v; memcpy((uint8_t *)ed + W_ED_PRIV, &p, sizeof p); }

static uint32_t ep_enable(struct w_hc *hc, void *dd, void *ed)
{
    (void)hc; (void)dd;
    ed_priv(ed, ed_addr(ed) ? ed_addr(ed) : 0x100);
    if (ed_addr(ed) & 0x0f) { pthread_mutex_lock(&mx); pipes_open++; pthread_mutex_unlock(&mx); }
    return 0;
}
static uint32_t ep_disable(struct w_hc *hc, void *ed)
{
    uint8_t a = ed_addr(ed);
    int n;
    (void)hc;
    ed_priv(ed, 0);
    if (!(a & 0x0f)) return 0;
    n = flush(a & 0x80 ? in_x : out_x);
    pthread_mutex_lock(&mx);
    if (pipes_open > 0) pipes_open--;
    if (plugged && (out_bytes || direct)) pipe_closed = 1;   /* before that the unit is only looking at the device */
    pthread_mutex_unlock(&mx);
    lg("the unit closes pipe %02x (%d transfers waiting)", a, n);
    return 0;
}

#ifdef WLAA_HOST_TEST
static void control_done(void *urb) { put32(urb, W_URB_DONE, 1); }
#else
static void control_done(void *urb)     /* io-usb sleeps on exactly this address */
{
    void *a = (uint8_t *)urb + W_URB_DONE;
    pthread_sleepon_lock();
    put32(urb, W_URB_DONE, 1);
    pthread_sleepon_signal(a);
    pthread_sleepon_unlock();
}
#endif

static uint32_t control(void *urb, uint8_t *buf, uint32_t len, uint32_t flags)
{
    void *base; size_t mlen;
    uint8_t *p;
    if (flags & W_TOKEN_SETUP) {
        if (len >= 8 && (p = map_buf((uintptr_t)buf, 8, &base, &mlen)) != NULL) {
            cur_setup.type = p[0]; cur_setup.req = p[1];
            cur_setup.value = (uint16_t)(p[2] | p[3] << 8);
            cur_setup.index = (uint16_t)(p[4] | p[5] << 8);
            cur_setup.length = (uint16_t)(p[6] | p[7] << 8);
            unmap_buf(base, mlen);
            if (setup_logged++ < 40)
                lg("the unit asks: type %02x request %d value %04x length %d", cur_setup.type, cur_setup.req,
                   cur_setup.value, cur_setup.length);
        }
    } else if (flags & W_TOKEN_IN) {
        int n = 0;
        if (len && buf && (p = map_buf((uintptr_t)buf, len, &base, &mlen)) != NULL) {
            n = control_in(&cur_setup, p, (int)len);
            unmap_buf(base, mlen);
        }
        put32(urb, W_URB_ALEN, (uint32_t)n);
    }
    put32(urb, W_URB_STATUS, W_ST_OK);
    if (flags & W_LAST) control_done(urb);
    return 0;
}

static uint32_t transfer(struct w_hc *hc, void *urb, void *ed, uint8_t *buf, uint32_t len, uint32_t flags)
{
    uint8_t a = ed_addr(ed);
    uint32_t st;
    (void)hc;
    if (!(a & 0x0f)) return control(urb, buf, len, flags);
    if (flags & W_SG_LIST) { lg("list transfer not supported"); st = W_ST_ERROR; }
    else st = submit(a & 0x80 ? 1 : 0, urb, (uintptr_t)buf, len, (flags & W_LAST) != 0);
    if (st != W_ST_OK) hand_back(urb, 0, st);
    return 0;
}

static uint32_t transfer_abort(struct w_hc *hc, void *urb, void *ed)
{
    struct xfer *x;
    void *mine = NULL;
    uint8_t *data = NULL;
    size_t i;
    int busy;
    (void)hc;
    if (!urb) {
        if (ed && (ed_addr(ed) & 0x0f)) flush(ed_addr(ed) & 0x80 ? in_x : out_x);
        return 0;
    }
    pthread_mutex_lock(&mx);
    x = find(in_x, urb);
    if (!x) x = find(out_x, urb);
    if (x) { if (x >= in_x && x < in_x + SLOTS) n_cancelled++; data = x->data; x->data = NULL; mine = take(x); }
    else if (urb == held_urb && held) { give_back = held; held = 0; held_urb = NULL; pthread_cond_broadcast(&cv); }
    if (!x) do {                            /* being handed back by another thread: let it finish first */
        busy = 0;
        for (i = 0; i < sizeof handing / sizeof handing[0]; i++)
            if (handing[i].urb == urb && !pthread_equal(handing[i].who, pthread_self())) busy = 1;
        if (busy) pthread_cond_wait(&cv, &mx);
    } while (busy);
    pthread_mutex_unlock(&mx);
    free(data);
    if (mine) finish(mine, 0, W_ST_ERROR);
    return 0;
}

static const struct w_hc_methods hc_methods = {
    12, hc_init, hc_shutdown, hc_bus_state, hc_dma_malloc, hc_dma_free, NULL, hc_set_feature,
    hc_clear_feature, hc_port_status, hc_connected, hc_speed, hc_frame };
static const struct w_pipe_methods pipes = { ep_enable, ep_disable, transfer, transfer_abort, NULL };

static int dll_init(void *h, void *d, void *u, char *o) { (void)h; (void)d; (void)u; (void)o; return 0; }
static int dll_shutdown(void *h) { (void)h; return 0; }

__attribute__((visibility("default"))) struct w_dll_entry io_usb_dll_entry = {
    "WLAA", 0, dll_init, dll_shutdown, &hc_methods, &pipes, &pipes, &pipes, &pipes };
