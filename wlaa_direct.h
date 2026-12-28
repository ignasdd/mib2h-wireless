/*
 * wlaa_direct.h - what wlaa_usb.c (in the unit's USB program) and wlaa_direct.c
 * (in the unit's Android Auto) say to each other.
 *
 * Android Auto connects to SOCK just before it starts its transport and sends
 * a hello. The answer says "USB", or "DIRECT" and carries the phone's open
 * connection. It confirms with one byte. The local connection then stays open:
 * its end means that Android Auto has ended.
 */
#ifndef WLAA_DIRECT_H
#define WLAA_DIRECT_H
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/uio.h>
#ifndef WLAA_DIR
#define WLAA_DIR "/tmp"
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define D_SOCK WLAA_DIR "/wlaa.sock"
#define D_PAGE WLAA_DIR "/wlaa.shared"
#ifndef D_USE
#define D_USE "/mnt/app/eso/lib/mib2h_direct/on"     /* there: hand the connection over. Read at each start of Android Auto */
#endif
#define D_MAGIC 0x574c4431u                  /* another build of the other side: stay with USB */
#define D_USB 0
#define D_DIRECT 1
#define D_YES 'Y'
#define D_NO 'N'

struct d_msg { uint32_t magic, value; };     /* hello: the process id; answer: D_USB or D_DIRECT */

struct d_page {                              /* written by Android Auto's side, read by the USB side */
    volatile uint32_t rx, tx;                /* bytes from and to the phone */
    volatile uint32_t last_rx;               /* ms, monotonic clock */
    volatile uint32_t worst, stalls;         /* longest silence since it was last read; silences over 250 ms */
    volatile uint32_t ended;                 /* 1: the phone hung up, 2: the connection was lost */
};

/* The control buffer is far larger than needed: a too small one is reported to crash io-pkt. */
union d_ctl { struct cmsghdr h; char b[256]; };

static inline int d_send(int s, uint32_t value, int fd)
{
    struct d_msg m = { D_MAGIC, value };
    struct iovec v = { &m, sizeof m };
    struct msghdr h;
    union d_ctl c;
    memset(&h, 0, sizeof h); memset(&c, 0, sizeof c);
    h.msg_iov = &v; h.msg_iovlen = 1;
    if (fd >= 0) {
        struct cmsghdr *p;
        /* io-pkt refuses (EINVAL) unless this equals cmsg_len exactly: not CMSG_SPACE, which is
         * 24 for 20 where the unit aligns to 8 (Golf P4521, 2026-12-28, unp_internalize). */
        h.msg_control = c.b; h.msg_controllen = CMSG_LEN(sizeof fd);
        p = CMSG_FIRSTHDR(&h);
        p->cmsg_level = SOL_SOCKET; p->cmsg_type = SCM_RIGHTS; p->cmsg_len = CMSG_LEN(sizeof fd);
        memcpy(CMSG_DATA(p), &fd, sizeof fd);
    }
    return sendmsg(s, &h, MSG_NOSIGNAL) == (ssize_t)sizeof m;
}

/* 1: a whole message of this build. *fd: the connection it carried, or -1. */
static inline int d_recv(int s, uint32_t *value, int *fd)
{
    struct d_msg m = { 0, 0 };
    struct iovec v = { &m, sizeof m };
    struct msghdr h;
    union d_ctl c;
    struct cmsghdr *p;
    ssize_t n;
    memset(&h, 0, sizeof h); memset(&c, 0, sizeof c);
    h.msg_iov = &v; h.msg_iovlen = 1; h.msg_control = c.b; h.msg_controllen = sizeof c.b;
    *fd = -1;
    n = recvmsg(s, &h, 0);
    if (n <= 0) return 0;
    p = h.msg_controllen >= sizeof *p ? CMSG_FIRSTHDR(&h) : NULL;
    if (p && p->cmsg_level == SOL_SOCKET && p->cmsg_type == SCM_RIGHTS && p->cmsg_len >= CMSG_LEN(sizeof *fd))
        memcpy(fd, CMSG_DATA(p), sizeof *fd);
    *value = m.value;
    return n == (ssize_t)sizeof m && m.magic == D_MAGIC;
}
#endif
