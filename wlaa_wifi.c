/*
 * wlaa_wifi.c - wireless Android Auto (TEST ONLY): keeps the car's own Wi-Fi
 * client quiet while a phone is connected over the hotspot.
 *
 * One radio carries both. While the client looks for its saved networks (every
 * 10 s) Android Auto stutters, and when it joins one, the hotspot restarts and
 * the phone is gone (Golf, two drives on 2026-12-25).
 *
 * It talks to the unit's own wpa_supplicant (0.6.4) the way the unit's
 * connection manager does: DISCONNECT ends the search, RECONNECT starts it
 * again. Nothing is stored: a restart of the unit clears it too.
 * - A client that is switched off, or already connected, is left alone.
 * - Only a client this program stopped is started again.
 * - Started by wlaa_start.sh. SIGTERM: puts the client back and ends.
 *
 * wlaa_wifi <interface>. What to do is read again and again from
 * /tmp/wlaa.wifi_mode: "normal" (nothing), "paused" (while a phone is
 * connected, and from the start until the first one comes, at most FIRST_S:
 * the phone goes first when the car starts; also without the file), "off" (always), "end" (put it back, end).
 * Log: /tmp/wlaa_wifi.log (64 KB cap); network names are never read or logged.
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
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>

#ifndef WLAA_DIR
#define WLAA_DIR "/tmp"
#endif
#ifndef CTRL_DIR
#define CTRL_DIR "/var/run/wpa_supplicant"
#endif
#ifndef HOLD_S
#define HOLD_S 30             /* a phone that lost the hotspot is back within 12-20 s */
#endif
#ifndef FIRST_S
#define FIRST_S 90            /* nobody came: the car may look for its networks */
#endif
#define PHONE   WLAA_DIR "/wlaa.phone"
#define CP_ACTIVE WLAA_DIR "/wcp.active"   /* CarPlay has a phone, or one is on its way (first_phone.h) */
#define OFF     WLAA_DIR "/wlaa.off"
#define PAUSED  WLAA_DIR "/wlaa.wifi_paused"   /* we stopped the client: survives a restart of this program */
#define MODE    WLAA_DIR "/wlaa.wifi_mode"
#define MINE    WLAA_DIR "/wlaa_wifi.sock"
#define LOGFILE WLAA_DIR "/wlaa_wifi.log"
#define LOG_CAP (64 * 1024)

static volatile sig_atomic_t stop;
static void on_term(int s) { (void)s; stop = 1; }

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void lg(const char *fmt, ...)
{
    char b[200];
    struct stat st;
    va_list ap;
    int64_t t = now_ms();
    int fd, n = snprintf(b, sizeof b, "[%5ld.%03d] ", (long)(t / 1000), (int)(t % 1000));
    va_start(ap, fmt);
    n += vsnprintf(b + n, sizeof b - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 2) n = sizeof b - 2;
    b[n++] = '\n';
    if (stat(LOGFILE, &st) == 0 && st.st_size > LOG_CAP) return;
    fd = open(LOGFILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    if (write(fd, b, n) < 0) { /* nothing to do */ }
    close(fd);
}

/* One command, one answer. Returns the answer's length, or -1. */
static int ask(const char *ifname, const char *cmd, char *out, int cap)
{
    struct sockaddr_un me, it;
    struct pollfd p;
    int n = -1, tries, s = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    memset(&me, 0, sizeof me); me.sun_family = AF_UNIX;
    memset(&it, 0, sizeof it); it.sun_family = AF_UNIX;
    snprintf(me.sun_path, sizeof me.sun_path, "%s", MINE);
    snprintf(it.sun_path, sizeof it.sun_path, "%s/%s", CTRL_DIR, ifname);
    unlink(MINE);
    if (bind(s, (struct sockaddr *)&me, sizeof me) == 0 && connect(s, (struct sockaddr *)&it, sizeof it) == 0 &&
        send(s, cmd, strlen(cmd), 0) == (ssize_t)strlen(cmd)) {
        for (tries = 0; tries < 4 && n < 0; tries++) {
            p.fd = s; p.events = POLLIN; p.revents = 0;
            if (poll(&p, 1, 500) <= 0) continue;
            n = (int)recv(s, out, cap - 1, 0);
            if (n > 0 && out[0] == '<') n = -1;      /* an event, not our answer */
        }
    }
    close(s);
    unlink(MINE);
    if (n >= 0) out[n] = 0;
    return n;
}

static int command(const char *ifname, const char *cmd)
{
    char b[64];
    return ask(ifname, cmd, b, sizeof b) >= 2 && strncmp(b, "OK", 2) == 0;
}

enum { C_NONE, C_IDLE, C_BUSY, C_JOINED };
/* Only the state is taken from the answer. */
static int client_state(const char *ifname)
{
    char b[2048], *p;
    if (ask(ifname, "STATUS", b, sizeof b) < 0) return C_NONE;
    p = strstr(b, "wpa_state=");
    if (!p) return C_NONE;
    p += 10;
    if (!strncmp(p, "COMPLETED", 9)) return C_JOINED;
    if (!strncmp(p, "DISCONNECTED", 12) || !strncmp(p, "INACTIVE", 8)) return C_IDLE;
    return C_BUSY;                                   /* searching, or on its way into a network */
}

/* No file: no phone. A file without a time in it is being written: the last time read still counts. */
static int stamped(const char *file, long *last)
{
    char b[32];
    long t = 0, now = (long)(now_ms() / 1000);
    int n, fd;
    fd = open(file, O_RDONLY);
    if (fd < 0) return *last = 0;
    n = (int)read(fd, b, sizeof b - 1);
    close(fd);
    if (n > 0) { b[n] = 0; t = strtol(b, NULL, 10); }
    if (t > 0) *last = t;
    return *last > 0 && *last <= now && now - *last <= HOLD_S;
}
/* A phone of either kind. */
static int phone_here(void)
{
    static long aa, cp;
    return (access(OFF, F_OK) != 0 && stamped(PHONE, &aa)) || stamped(CP_ACTIVE, &cp);
}

static char mode(void)            /* n, p, o or e */
{
    char c = 'p';
    int fd = open(MODE, O_RDONLY);
    if (fd < 0) return c;
    if (read(fd, &c, 1) != 1 || !strchr("npoe", c)) c = 'p';
    close(fd);
    return c;
}

static void mark(int on)
{
    int fd;
    if (!on) { unlink(PAUSED); return; }
    fd = open(PAUSED, O_WRONLY | O_CREAT, 0644);
    if (fd >= 0) close(fd);
}

static void nap(int ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
}

int main(int argc, char **argv)
{
    const char *ifname = argc > 1 ? argv[1] : "mlan0";
    char m, last = 0;
    int paused = access(PAUSED, F_OK) == 0, again = 0, told = 0, always, want, st, first = 1;
    int64_t began = now_ms();
    signal(SIGTERM, on_term); signal(SIGINT, on_term); signal(SIGHUP, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    lg("wlaa_wifi (%s %s) for %s%s", __DATE__, __TIME__, ifname,
       paused ? ", stopped by an earlier run" : "");
    setsid();                                        /* the menu that started us may go */
    while (!stop && (m = mode()) != 'e') {
        if (m != last) lg("the car's own Wi-Fi: %s", m == 'n' ? "normal" : m == 'o' ? "off" : "paused while a phone is connected");
        last = m;
        always = m == 'o';
        want = m == 'n' ? 0 : always ? access(OFF, F_OK) != 0 : phone_here();
        if (first && (m == 'n' || want || now_ms() - began > FIRST_S * 1000)) {
            if (m == 'p' && !want) lg("no phone came: the car's Wi-Fi may search");
            first = 0;
        }
        if (first && access(OFF, F_OK) != 0) want = 1;
        if (want) {
            st = client_state(ifname);
            if (st == C_NONE) { if (!told++) lg("the Wi-Fi client does not answer"); }
            else if (st == C_BUSY || (always && st == C_JOINED)) {
                mark(1);                             /* first the note, then the command */
                if (command(ifname, "DISCONNECT")) {
                    if (!paused) lg("the car's Wi-Fi client: search stopped");
                    else if (++again <= 20) lg("the car's Wi-Fi client had started again: stopped");
                    paused = 1;
                } else {
                    if (!paused) mark(0);
                    if (!told++) lg("the Wi-Fi client did not take the command");
                }
            }
        } else if (paused) {
            st = client_state(ifname);
            if (st == C_IDLE && !command(ifname, "RECONNECT")) { nap(2000); continue; }
            if (st != C_NONE) { lg("the car's Wi-Fi client: on again"); paused = 0; again = 0; mark(0); }
        }
        nap(want ? 500 : 1000);
    }
    if (paused) {
        if (client_state(ifname) == C_IDLE && !command(ifname, "RECONNECT")) lg("could not start the Wi-Fi client again");
        else { mark(0); lg("the car's Wi-Fi client: on again (stopped)"); }
    }
    lg("ended");
    return 0;
}
