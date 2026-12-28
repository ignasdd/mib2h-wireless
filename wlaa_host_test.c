/* Host test for wlaa_usb.c: plays the unit's io-usb on one side and a phone on
 * the other, over loopback. Built with the address and thread checkers too. */
#ifndef WLAA_HOST_TEST
#define WLAA_HOST_TEST 1
#endif
#ifndef WLAA_DIR
#define WLAA_DIR "/tmp/wlaa_test"
#endif
#ifndef TEST_PORT
#define TEST_PORT "17501"
#endif
#define WLAA_START_MS 900
#define WLAA_AWAY_MS 300
#define WLAA_GONE_MS 60
#define WLAA_SILENT_MS 1500
#define WLAA_STUCK_MS 1000
#define WLAA_COME_S 1
#define WLAA_LEFT_MS 300
#include "wlaa_usb.c"
#include <assert.h>
static int peer_good = 1;
static uint8_t *map_buf(uintptr_t a, uint32_t len, void **b, size_t *m) { *b = NULL; *m = len; return (uint8_t *)a; }
static void unmap_buf(void *b, size_t m) { (void)b; (void)m; }
static int fake_link = -1;
static int hotspot_link(void) { return __sync_add_and_fetch(&fake_link, 0); }
static void link_is(int v) { __sync_lock_test_and_set(&fake_link, v); }
static int state_is(const char *w) { char b[100]; int n, fd = open(STATE, O_RDONLY); if (fd < 0) return 0; n = (int)read(fd, b, sizeof b - 1); close(fd); if (n < 0) return 0; b[n] = 0; return strstr(b, w) != NULL; }
static int hotspot_ip(void) { my_ip.s_addr = htonl(INADDR_LOOPBACK); return 1; }
static int peer_ok(struct in_addr p) { (void)p; return __sync_add_and_fetch(&peer_good, 0); }

struct urb { uint8_t raw[0x60]; volatile int done; uint32_t alen, st; };
static pthread_mutex_t tm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tc = PTHREAD_COND_INITIALIZER;
static int doubles;
static void on_done(void *u)
{
    struct urb *x = u;
    pthread_mutex_lock(&tm);
    if (x->done) doubles++;
    x->done = 1; memcpy(&x->alen, x->raw + W_URB_ALEN, 4); memcpy(&x->st, x->raw + W_URB_STATUS, 4);
    pthread_cond_broadcast(&tc); pthread_mutex_unlock(&tm);
}
static void urb_new(struct urb *u) { void (*cb)(void *) = on_done; memset(u, 0, sizeof *u); memcpy(u->raw + W_URB_CALLBACK, &cb, sizeof cb); }
static int is_done(struct urb *u) { int d; pthread_mutex_lock(&tm); d = u->done; pthread_mutex_unlock(&tm); return d; }
static int wait_done(struct urb *u, int ms) { while (!is_done(u) && ms > 0) { nap(2); ms -= 2; } return is_done(u); }
static uint8_t ed_in[32], ed_out[32], ed_ctl[32];
static struct w_hc hc;
#define BULK io_usb_dll_entry.bulk
static int ctl(uint8_t t, uint8_t rq, uint16_t v, uint16_t len, uint8_t *out)
{
    uint8_t s[8] = { t, rq, (uint8_t)v, (uint8_t)(v >> 8), 0, 0, (uint8_t)len, (uint8_t)(len >> 8) };
    struct urb u; uint32_t n;
    urb_new(&u);
    BULK->transfer(&hc, &u, ed_ctl, s, 8, W_TOKEN_SETUP);
    BULK->transfer(&hc, &u, ed_ctl, out, len, W_TOKEN_IN);
    memcpy(&n, u.raw + W_URB_ALEN, 4);
    BULK->transfer(&hc, &u, ed_ctl, NULL, 0, 2 | W_LAST);
    assert(u.raw[W_URB_DONE] == 1);
    return (int)n;
}
static int keep_change;
static int present(void) { return hc_methods.check_device_connected(&hc, 0) == 0; }
/* As io-usb: a changed port is looked at, and a device found there is reset. */
static int wait_present(int want, int ms)
{
    while (present() != want && ms > 0) { nap(5); ms -= 5; }
    if (want && present() && !keep_change) hc_methods.set_port_feature(&hc, 0, W_PORT_RESET);
    return present() == want;
}
static void session(long age)
{
    FILE *f = fopen(SESSION, "w"); fprintf(f, "%ld\n", (long)(now_ms() / 1000) - age); fclose(f);
}
static void mark(const char *file, long age)
{
    FILE *f = fopen(file, "w"); fprintf(f, "%ld\n", (long)(now_ms() / 1000) - age); fclose(f);
}
static int phone(void)
{
    struct sockaddr_in a; int i, fd;
    memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(ap_port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 400; i++) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) return fd;
        close(fd); nap(5);
    }
    assert(!"phone cannot connect");
    return -1;
}
static int closed_by_car(int fd) { char c; struct timeval tv = { 3, 0 }; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); return recv(fd, &c, 1, 0) <= 0; }
static int log_now(const char *w) { static char b[LOG_CAP + 1]; FILE *f = fopen(LOGFILE, "r"); size_t n = fread(b, 1, LOG_CAP, f); fclose(f); b[n] = 0; return strstr(b, w) != NULL; }
/* The device is gone a moment before the line that says why: give it that moment. */
static int log_has(const char *w) { int i; for (i = 0; i < 100; i++) { if (log_now(w)) return 1; nap(10); } return 0; }

/* ---- the direct way: a stand-in for the unit's Android Auto, with wlaa_direct.c in it ---- */
extern int _ZN9Transport5startEv(void *);
extern void _ZN9Transport11waitForExitEv(void *);
struct car { void **vt; volatile int quit, usb_reads, usb_aborts; pthread_t rd, wr; uint32_t got, bad; int ended; };
static void c_dtor(void *t) { (void)t; }
static void c_abort(void *t) { __sync_fetch_and_add(&((struct car *)t)->usb_aborts, 1); }
static int c_read(void *t, void *b, int n) { (void)b; (void)n; __sync_fetch_and_add(&((struct car *)t)->usb_reads, 1); return -1; }
static int c_write(void *t, void *b, int n) { (void)t; (void)b; (void)n; return -1; }
static void *c_table[2 + 14] = { 0, 0, (void *)c_dtor, (void *)c_dtor, (void *)c_abort, (void *)c_read, (void *)c_write };
typedef int (*io_fn)(void *, void *, int);
#define DTOTAL (3 * 1024 * 1024)
static uint8_t pat(uint32_t i);
static int car_io(struct car *c, int slot, uint8_t *b, int n)     /* the base class: readOrFail and writeOrFail */
{
    while (n > 0 && !__sync_fetch_and_add(&c->quit, 0)) {
        int k = ((io_fn)c->vt[slot])(c, b, n);
        if (k == -1) return 0;
        if (k != -2) { b += k; n -= k; }
    }
    return n < 1;
}
static void *car_read(void *a)
{
    struct car *c = a; static uint8_t b[70000]; uint32_t i, n, round = 0;
    for (;;) {                                     /* as frames: a small header, then a body of any size */
        n = round++ % 2 ? 1 + (round * 7919) % sizeof b : 4;
        if (c->got < DTOTAL && n > DTOTAL - c->got) n = DTOTAL - c->got;
        if (!car_io(c, 3, b, (int)n)) break;
        for (i = 0; i < n; i++) if (b[i] != pat(c->got + i)) c->bad++;
        __atomic_fetch_add(&c->got, n, __ATOMIC_RELEASE);
    }
    __sync_fetch_and_add(&c->ended, 1);
    return NULL;
}
static void *car_write(void *a)
{
    struct car *c = a; static uint8_t b[9000]; uint32_t off = 0, i, n;
    for (; off < DTOTAL / 4; off += n) {
        n = 1 + (off * 7) % sizeof b; if (n > DTOTAL / 4 - off) n = DTOTAL / 4 - off;
        for (i = 0; i < n; i++) b[i] = pat(off + i);
        if (!car_io(c, 4, b, (int)n)) break;
    }
    return NULL;
}
int real_start(void *t) { struct car *c = t; return !pthread_create(&c->rd, NULL, car_read, c) && !pthread_create(&c->wr, NULL, car_write, c); }
void real_wait(void *t) { struct car *c = t; pthread_join(c->rd, NULL); pthread_join(c->wr, NULL); }
static void car_stop(struct car *c)                /* requestStop, then waitForExit */
{
    __sync_fetch_and_add(&c->quit, 1); ((void (*)(void *))c->vt[2])(c); _ZN9Transport11waitForExitEv(c);
}
static void *from_phone(void *arg)
{
    int fd = *(int *)arg; uint32_t off = 0, i; static uint8_t b[30000];
    while (off < DTOTAL) {
        uint32_t n = 1 + (off * 13) % sizeof b; ssize_t k; if (n > DTOTAL - off) n = DTOTAL - off;
        for (i = 0; i < n; i++) b[i] = pat(off + i);
        if ((k = send(fd, b, n, 0)) <= 0) return NULL;
        off += (uint32_t)k;
    }
    return NULL;
}
static void ran_out(struct car *c) { int i; for (i = 0; i < 400 && !__sync_fetch_and_add(&c->ended, 0); i++) nap(5); assert(c->ended == 1); }
static void use_direct(int on) { if (on) close(open(D_USE, O_WRONLY | O_CREAT, 0644)); else unlink(D_USE); }
static void open_pipes(void) { BULK->enable(&hc, NULL, ed_in); BULK->enable(&hc, NULL, ed_out); }
static int in_direct(void) { int d; pthread_mutex_lock(&mx); d = direct; pthread_mutex_unlock(&mx); return d; }
static void car_new(struct car *c) { memset(c, 0, sizeof *c); c->vt = c_table + 2; }
static int phone_got(int fd, uint32_t total)
{
    static uint8_t b[8000]; uint32_t off = 0, i; ssize_t n;
    while (off < total) { if ((n = recv(fd, b, sizeof b, 0)) <= 0) return 0; for (i = 0; i < n; i++) if (b[i] != pat(off + i)) return 0; off += (uint32_t)n; }
    return off == total;
}
static void direct_way(void)
{
    struct car c; pthread_t t; int fd, i; struct urb o;
    /* no virtual phone at all, then one that is plugged in but whose pipes this Android Auto has not opened: a cable */
    use_direct(1); car_new(&c); assert(_ZN9Transport5startEv(&c) && c.vt == c_table + 2); ran_out(&c); car_stop(&c); assert(c.usb_reads == 1);
    session(0); fd = phone(); assert(wait_present(1, 2000));
    car_new(&c); _ZN9Transport5startEv(&c); assert(c.vt == c_table + 2 && !in_direct()); ran_out(&c); car_stop(&c); assert(c.usb_reads == 1);
    /* its own phone, but the switch is off; then the talk has begun already */
    use_direct(0); open_pipes(); car_new(&c); _ZN9Transport5startEv(&c); assert(c.vt == c_table + 2); car_stop(&c);
    use_direct(1); urb_new(&o); BULK->transfer(&hc, &o, ed_out, (uint8_t *)"over", 4, W_LAST); assert(wait_done(&o, 1000));
    car_new(&c); _ZN9Transport5startEv(&c); assert(c.vt == c_table + 2 && present()); car_stop(&c);
    close(fd); assert(wait_present(0, 2000));
    /* the real thing: megabytes both ways at once, every byte once and in order, none over USB */
    session(0); fd = phone(); assert(wait_present(1, 2000)); open_pipes();
    car_new(&c); assert(_ZN9Transport5startEv(&c) && c.vt != c_table + 2);
    pthread_create(&t, NULL, from_phone, &fd);
    assert(phone_got(fd, DTOTAL / 4)); pthread_join(t, NULL);
    for (i = 0; i < 400 && __atomic_load_n(&c.got, __ATOMIC_ACQUIRE) < DTOTAL; i++) nap(10);
    assert(c.got == DTOTAL && !c.bad && !c.usb_reads); nap(300);
    assert(present() && in_direct() && state_is("running, direct") && access(ACTIVE, F_OK) == 0 && access(PHONE, F_OK) == 0);
    /* the unit ends Android Auto: the phone is let go, and the object is as it was */
    car_stop(&c); assert(c.vt == c_table + 2 && c.usb_aborts == 1 && closed_by_car(fd) && wait_present(0, 2000)); close(fd);
    /* the phone hangs up: the reader ends, the device goes */
    session(0); fd = phone(); assert(wait_present(1, 2000)); open_pipes();
    car_new(&c); _ZN9Transport5startEv(&c); assert(c.vt != c_table + 2 && phone_got(fd, DTOTAL / 4) && send(fd, "z", 1, 0) == 1);
    nap(300); close(fd); assert(wait_present(0, 2000) && log_has("the phone ended the connection")); ran_out(&c); car_stop(&c);
    /* the phone goes silent without a goodbye */
    session(0); fd = phone(); assert(wait_present(1, 2000)); open_pipes();
    car_new(&c); _ZN9Transport5startEv(&c); pthread_create(&t, NULL, from_phone, &fd); assert(phone_got(fd, DTOTAL / 4)); pthread_join(t, NULL);
    assert(wait_present(0, 4000) && !c.bad); car_stop(&c); assert(!c.usb_reads); close(fd);
    /* the next one is served over USB when the switch is off again */
    use_direct(0); session(0); fd = phone(); assert(wait_present(1, 2000)); open_pipes();
    urb_new(&o); BULK->transfer(&hc, &o, ed_out, (uint8_t *)"ping", 4, W_LAST); assert(wait_done(&o, 1000) && o.st == 0);
    urb_new(&o); { static uint8_t b[64]; assert(send(fd, "xy", 2, 0) == 2); BULK->transfer(&hc, &o, ed_in, b, 64, W_LAST); assert(wait_done(&o, 1000) && o.alen == 2); }
    close(fd); assert(wait_present(0, 2000));
    puts("the direct way: ok");
}

static void *echo(void *arg)       /* the phone: sends back everything */
{
    int fd = *(int *)arg; uint8_t b[5000]; ssize_t n, k, o;
    while ((n = recv(fd, b, sizeof b, 0)) > 0) for (o = 0; o < n; o += k) if ((k = send(fd, b + o, n - o, 0)) <= 0) return NULL;
    return NULL;
}
#define TOTAL (6 * 1024 * 1024)
static uint8_t pat(uint32_t i) { return (uint8_t)(i * 31 + (i >> 9)); }
static void *writer(void *arg)
{
    uint32_t off = 0, i; static uint8_t b[20000]; struct urb u; (void)arg;
    while (off < TOTAL) {
        uint32_t n = 1 + (off * 7) % sizeof b, a; if (n > TOTAL - off) n = TOTAL - off;
        for (i = 0; i < n; i++) b[i] = pat(off + i);
        urb_new(&u); a = n / 3;
        if (a) BULK->transfer(&hc, &u, ed_out, b, a, 0);
        BULK->transfer(&hc, &u, ed_out, b + a, n - a, W_LAST);
        assert(wait_done(&u, 8000) && u.st == 0 && u.alen == n);
        off += n;
    }
    return NULL;
}
/* io-usb as read in the unit's own program: a read whose timer has fired is
 * answered to nobody, and cancelled right after; the unit then reads again into
 * the same buffer. Every byte must still arrive once and in order. */
static void *sender(void *arg)
{
    int fd = *(int *)arg; uint32_t off = 0, i; uint8_t b[3000];
    while (off < TOTAL / 4) {
        uint32_t n = 1 + (off * 13) % sizeof b; if (n > TOTAL / 4 - off) n = TOTAL / 4 - off;
        for (i = 0; i < n; i++) b[i] = pat(off + i);
        if (send(fd, b, n, 0) != (ssize_t)n) return NULL;
        off += n; if (off % 5 == 0) nap(1);
    }
    return NULL;
}
static void lost_reads(int fd)
{
    static uint8_t r[16384]; static struct urb pool[4]; pthread_t t; uint32_t off = 0, k, round = 0; int late = 0, early = 0;
    pthread_create(&t, NULL, sender, &fd);
    while (off < TOTAL / 4) {
        struct urb *u = &pool[round & 3];
        urb_new(u); BULK->transfer(&hc, u, ed_in, r, sizeof r, W_LAST);
        if (round++ % 3 == 1) {
            if (round % 2) nap(1);
            else assert(wait_done(u, 8000));
            if (is_done(u) && u->st == 0) late++; else early++;
            BULK->abort(&hc, u, ed_in); assert(wait_done(u, 1000));      /* the timer: whatever came is thrown away */
            continue;
        }
        assert(wait_done(u, 8000) && u->st == 0 && u->alen > 0);
        for (k = 0; k < u->alen; k++) assert(r[k] == pat(off + k));
        off += u->alen;
    }
    pthread_join(t, NULL);
    assert(off == TOTAL / 4 && late > 20);
    /* the read the unit forgot without telling us: the same buffer comes again */
    urb_new(&pool[0]); BULK->transfer(&hc, &pool[0], ed_in, r, 64, W_LAST);
    urb_new(&pool[1]); BULK->transfer(&hc, &pool[1], ed_in, r, 64, W_LAST);
    assert(send(fd, "once", 4, 0) == 4 && wait_done(&pool[1], 1000) && pool[1].alen == 4 && !memcmp(r, "once", 4) && !is_done(&pool[0]));
    printf("lost reads: %d after the answer, %d before it\n", late, early);
}
/* issue 11: whoever reads the phone's marker while it is renewed finds a time in it, every time */
static volatile int marks_end;
static void *marks(void *a) { (void)a; while (!__sync_fetch_and_add(&marks_end, 0)) write_time(PHONE); return NULL; }
static void marker_test(void)
{
    pthread_t t; int i;
    write_time(PHONE); assert(stamp(PHONE));
    pthread_create(&t, NULL, marks, NULL);
    for (i = 0; i < 20000; i++) assert(stamp(PHONE));
    __sync_fetch_and_add(&marks_end, 1); pthread_join(t, NULL); unlink(PHONE);
}

int main(void)
{
    uint8_t b[4096]; struct urb u, v, w; int fd, fd2, i; pthread_t t1, t2; uint32_t off, changed;
    signal(SIGPIPE, SIG_IGN);
    assert(system("rm -rf " WLAA_DIR " && mkdir -p " WLAA_DIR) == 0);
    ed_in[W_ED_ADDR] = 0x81; ed_out[W_ED_ADDR] = 0x01;
    assert(io_usb_dll_entry.hc_methods->init(&hc, 0, (char *)"ioport=0,irq=0,apif=lo0,apport=" TEST_PORT) == 0);
    assert(ap_port == atoi(TEST_PORT) && !strcmp(ap_if, "lo0") && hc.num_root_hubs == 1 && !present());
    assert(hc_methods.init(&hc, 0, NULL) == W_HC_FAIL);                 /* loaded twice */
    /* no Bluetooth step, an old one, or the unit itself: refused, nothing appears */
    fd = phone(); assert(closed_by_car(fd) && !present()); close(fd);
    session(SESSION_S + 5); fd = phone(); assert(closed_by_car(fd) && !present()); close(fd);
    /* sent here, but nobody comes: the port is opened anew, once, and works */
    session(3); nap(1500); assert(log_has("did not come (1)") && !log_has("did not come (2)") && !present());
    session(0); __sync_lock_test_and_set(&peer_good, 0); fd = phone(); assert(closed_by_car(fd) && !present()); close(fd);
    __sync_lock_test_and_set(&peer_good, 1);
    /* CarPlay has a phone: refused; an old mark doesn't count (the next phone is taken) */
    mark(CP_ACTIVE, 0); fd = phone(); assert(closed_by_car(fd) && !present() && log_has("CarPlay has a phone")); close(fd);
    mark(CP_ACTIVE, 20);
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 10, W_LAST); assert(u.done && u.st == W_ST_ERROR);
    marker_test();
    /* a phone arrives: the device appears and describes itself */
    keep_change = 1; fd = phone(); assert(wait_present(1, 2000)); keep_change = 0;
    hc_methods.check_port_status(&hc, &changed); assert(changed == 1);
    hc_methods.set_port_feature(&hc, 0, W_PORT_RESET); hc_methods.check_port_status(&hc, &changed); assert(changed == 0);
    assert(ctl(0x80, 6, 0x100, 18, b) == 18 && b[8] == 0xd1 && b[9] == 0x18 && b[10] == 0 && b[11] == 0x2d);
    assert(ctl(0x80, 6, 0x200, 9, b) == 9 && b[2] == 32 && ctl(0x80, 6, 0x200, 255, b) == 32);
    assert(ctl(0x80, 6, 0x302, 255, b) == 44 && b[2] == 'A' && b[1] == 3 && ctl(0x80, 6, 0x309, 255, b) == 0);
    assert(ctl(0xc0, 51, 0, 2, b) == 2 && b[0] == 2);
    BULK->enable(&hc, NULL, ed_in); BULK->disable(&hc, ed_in);          /* only looking: the phone stays */
    nap(300); assert(present());
    /* a read waits for the phone; short reads; a read made of two stages */
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 4096, W_LAST); nap(30); assert(!is_done(&u));
    assert(send(fd, "hello", 5, 0) == 5 && wait_done(&u, 1000) && u.alen == 5 && !memcmp(b, "hello", 5));
    assert(send(fd, "abcdefgh", 8, 0) == 8); nap(50);
    urb_new(&u); memset(b, 0, 64); BULK->transfer(&hc, &u, ed_in, b, 3, 0); BULK->transfer(&hc, &u, ed_in, b + 32, 3, W_LAST);
    assert(wait_done(&u, 1000) && u.alen == 6 && !memcmp(b, "abc", 3) && !memcmp(b + 32, "def", 3));
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST); assert(wait_done(&u, 1000) && u.alen == 2 && b[0] == 'g');
    /* cancel: exactly one answer; a full table is refused; closing the pipe answers the rest */
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST); BULK->abort(&hc, &u, ed_in); assert(u.done && u.st == W_ST_ERROR);
    BULK->abort(&hc, &u, ed_in);
    { struct urb m[SLOTS + 1]; for (i = 0; i <= SLOTS; i++) { urb_new(&m[i]); BULK->transfer(&hc, &m[i], ed_in, b + i * 64, 64, W_LAST); }
      assert(m[SLOTS].done && m[SLOTS].st == W_ST_NOMEM); BULK->disable(&hc, ed_in); for (i = 0; i < SLOTS; i++) assert(m[i].done && m[i].st == W_ST_ERROR); }
    urb_new(&u); BULK->transfer(&hc, &u, ed_out, b, 8, W_SG_LIST | W_LAST); assert(u.done && u.st == W_ST_ERROR);
    urb_new(&u); BULK->transfer(&hc, &u, ed_out, b, 0, W_LAST); assert(wait_done(&u, 1000) && u.st == 0);
    /* 6 MB out and back, both ways at once */
    pthread_create(&t1, NULL, echo, &fd); pthread_create(&t2, NULL, writer, NULL);
    for (off = 0; off < TOTAL; ) {
        static uint8_t r[16384]; uint32_t k;
        urb_new(&v); BULK->transfer(&hc, &v, ed_in, r, sizeof r, W_LAST);
        assert(wait_done(&v, 8000) && v.st == 0 && v.alen > 0);
        for (k = 0; k < v.alen; k++) assert(r[k] == pat(off + k));
        off += v.alen;
    }
    pthread_join(t2, NULL);
    /* the phone leaves: the waiting read is answered and the device goes */
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST);
    shutdown(fd, SHUT_RDWR); pthread_join(t1, NULL); close(fd);
    assert(wait_present(0, 2000) && wait_done(&u, 1000) && u.st == W_ST_ERROR);
    /* it comes back, and a second connection of the phone replaces the first */
    session(0); fd = phone(); assert(wait_present(1, 2000));
    fd2 = phone(); assert(closed_by_car(fd)); close(fd); assert(wait_present(1, 2000));
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, (uint8_t *)"ping", 4, W_LAST); assert(wait_done(&w, 1000) && w.st == 0);
    assert(recv(fd2, b, 4, MSG_WAITALL) == 4 && !memcmp(b, "ping", 4));
    /* before the unit has started: the phone hangs up and calls again, the device stays,
     * and what the unit sends in between reaches the next connection */
    BULK->disable(&hc, ed_in); assert(closed_by_car(fd2) && wait_present(0, 2000)); close(fd2);
    session(0); fd = phone(); assert(wait_present(1, 2000));
    for (i = 0; i < 3; i++) { close(fd); nap(60); assert(present()); fd = phone(); nap(40); assert(present()); }
    close(fd); nap(100);
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, (uint8_t *)"wait", 4, W_LAST); nap(50); assert(!is_done(&w) && present());
    fd2 = phone(); assert(recv(fd2, b, 4, MSG_WAITALL) == 4 && !memcmp(b, "wait", 4) && wait_done(&w, 1000) && w.st == 0);
    assert(log_has("called again"));
    /* while it runs, the Bluetooth half is told so */
    assert(send(fd2, "z", 1, 0) == 1); nap(100); assert(access(ACTIVE, F_OK) == 0);
    /* the unit ends Android Auto: the phone is let go */
    BULK->disable(&hc, ed_in); assert(closed_by_car(fd2) && wait_present(0, 2000)); close(fd2);
    assert(access(ACTIVE, F_OK) != 0);
    /* cancels racing with data, many times: never two answers for one transfer */
    session(0); fd = phone(); assert(wait_present(1, 2000));
    for (i = 0; i < 3000; i++) {
        urb_new(&u); urb_new(&v);
        BULK->transfer(&hc, &v, ed_out, b, 100, W_LAST);
        BULK->transfer(&hc, &u, ed_in, b + 1000, 64, W_LAST);
        if (send(fd, "xy", 2, 0) != 2) break;
        if (i & 1) BULK->abort(&hc, &v, ed_out);
        BULK->abort(&hc, &u, ed_in);
        assert(wait_done(&u, 1000) && wait_done(&v, 1000));
        while (recv(fd, b + 2000, 2000, MSG_DONTWAIT) > 0) { }
    }
    assert(i == 3000 && doubles == 0);
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST); assert(wait_done(&u, 1000) && u.st == 0);   /* a session that ran */
    urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST);
    close(fd); assert(wait_present(0, 2000));
    /* reads given up by the unit: no byte lost, none twice */
    session(0); fd = phone(); assert(wait_present(1, 2000));
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, b, 4, W_LAST); assert(wait_done(&w, 1000)); lost_reads(fd);
    /* running, then the phone goes silent (hotspot gone, no goodbye): the device goes before the phone is back */
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, b, 4, W_LAST); assert(wait_done(&w, 1000));
    assert(access(PHONE, F_OK) == 0 && wait_present(0, 4000) && log_has("the phone went silent")); close(fd);
    /* the hotspot is switched off: noticed before the silence limit; not while data still comes */
    link_is(1); session(0); fd = phone(); assert(wait_present(1, 2000) && state_is("NOT started yet"));
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, b, 4, W_LAST); assert(wait_done(&w, 1000));
    { static uint8_t big[RUNNING_BYTES * 2]; assert(send(fd, big, sizeof big, 0) == (ssize_t)sizeof big);
      for (off = 0; off < (int)sizeof big; off += u.alen) { urb_new(&u); BULK->transfer(&hc, &u, ed_in, big, 16384, W_LAST); assert(wait_done(&u, 1000) && u.st == 0); } }
    nap(250); assert(state_is("is running")); link_is(0);
    for (i = 0; i < 10; i++) { urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST); assert(send(fd, "x", 1, 0) == 1 && wait_done(&u, 1000)); nap(60); assert(present()); }
    assert(wait_present(0, 1100) && log_has("the phone left the hotspot")); close(fd); link_is(-1);
    for (i = 0; i < 200 && !state_is("no phone"); i++) nap(10);
    assert(state_is("no phone"));
    /* running, then the unit's Android Auto dies without closing the pipe */
    session(0); fd = phone(); assert(wait_present(1, 2000));
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, b, 4, W_LAST); assert(wait_done(&w, 1000));
    { static uint8_t big[RUNNING_BYTES * 2]; pthread_t t; (void)t; assert(send(fd, big, sizeof big, 0) == (ssize_t)sizeof big);
      for (off = 0; off <= RUNNING_BYTES; off += u.alen) { urb_new(&u); BULK->transfer(&hc, &u, ed_in, big, 16384, W_LAST); assert(wait_done(&u, 1000) && u.st == 0); } }
    assert(wait_present(0, 4000) && log_has("the unit stopped reading")); close(fd);
    /* a phone that goes away before the start: the device goes too, and a write is answered */
    session(0); fd = phone(); assert(wait_present(1, 2000)); nap(250); close(fd); nap(100);
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, b, 4, W_LAST);
    assert(wait_present(0, 2000) && wait_done(&w, 1000) && w.st == W_ST_ERROR && log_has("went away before"));
    session(0); fd = phone(); assert(wait_present(1, 2000));             /* a good start clears the count */
    urb_new(&w); BULK->transfer(&hc, &w, ed_out, b, 4, W_LAST); assert(wait_done(&w, 1000));
    assert(send(fd, "xy", 2, 0) == 2); urb_new(&u); BULK->transfer(&hc, &u, ed_in, b, 64, W_LAST); assert(wait_done(&u, 1000));
    close(fd); assert(wait_present(0, 2000));
    direct_way();
    /* Android Auto never starts, three times: it stops by itself and says so */
    for (i = 0; i < MAX_NO_STARTS; i++) { session(0); fd = phone(); assert(closed_by_car(fd)); close(fd); }
    nap(1200); assert(!present() && access(READY, F_OK) != 0 && log_has("stopped until the next restart"));
    assert(log_has("no Bluetooth step") && !log_now("hello") && doubles == 0);
    hc_methods.shutdown(&hc);
    puts("wlaa host test: ok");
    return 0;
}
