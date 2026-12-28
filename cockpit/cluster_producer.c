/* SPDX-License-Identifier: GPL-3.0-or-later */
/* See cluster_producer.h. One thread (the receiver's cluster thread) makes every call; nothing here blocks. */
#include <stddef.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/types.h>
#include <sys/socket.h>
#include "cluster_producer.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define STATE_FILE "/tmp/mibr-carplay111.state"

static const uint8_t START[4] = {0, 0, 0, 1};

static void say(cluster_producer *cp, int level, const char *msg)
{
    if (cp->cfg.log)
        cp->cfg.log(cp->cfg.ctx, level, msg);
}

static uint64_t now_ms(cluster_producer *cp)
{
    struct timespec t;
    if (cp->cfg.now_ms)
        return cp->cfg.now_ms(cp->cfg.ctx);
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

static void publish(cluster_producer *cp, const char *state)
{
    const char *path = cp->cfg.ring_path ? cp->cfg.ring_path : STATE_FILE;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    char line[32];
    int n = snprintf(line, sizeof line, "%s\n", state);
    if (fd < 0 || write(fd, line, (size_t)n) != n)
        say(cp, CP_LOG_WARN, "the state file could not be written: the cockpit player does not start");
    if (fd >= 0)
        close(fd);
}

static void drop_player(cluster_producer *cp)
{
    if (cp->player_fd >= 0)
        close(cp->player_fd);
    cp->player_fd = -1;
    cp->out_len = cp->out_at = 0;
    cp->wait_key = 1;
}

static void ask_keyframe(cluster_producer *cp)
{
    cp->wait_key = 1;
    cp->kf_pending = 1;
}

static int set_nonblock(int fd)
{
    int f = fcntl(fd, F_GETFL, 0);
    return f < 0 ? -1 : fcntl(fd, F_SETFL, f | O_NONBLOCK);
}

/* sends what is left of the picture; -1: the player is gone */
static int flush_out(cluster_producer *cp)
{
    while (cp->out_at < cp->out_len) {
        ssize_t w = send(cp->player_fd, cp->out + cp->out_at, cp->out_len - cp->out_at, MSG_NOSIGNAL);
        if (w > 0)
            cp->out_at += (size_t)w;
        else if (w < 0 && errno == EINTR)
            continue;
        else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        else {
            say(cp, CP_LOG_INFO, "the cockpit player closed its connection");
            drop_player(cp);
            return -1;
        }
    }
    cp->out_at = cp->out_len = 0;
    return 0;
}

void cluster_producer_init(cluster_producer *cp, const cluster_producer_cfg *cfg)
{
    memset(cp, 0, sizeof *cp);
    cp->cfg = *cfg;
    cp->listen_fd = cp->player_fd = -1;
    cp->nal_len = 4;
    cp->wait_key = 1;
    if (!cp->cfg.keyframe_min_ms)
        cp->cfg.keyframe_min_ms = 1000;
    publish(cp, "listening");      /* what an earlier run left there counts no more */
}

void cluster_producer_new_stream(cluster_producer *cp)
{
    cp->cfg_len = 0;
    cp->wait_key = 1;
}

int cluster_producer_start(cluster_producer *cp)
{
    struct sockaddr_in a;
    int fd, one = 1;
    if (cp->state == CPS_ACTIVE)
        return CP_OK;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return CP_E_IO;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)(cp->cfg.create_ring ? cp->cfg.create_ring : COCKPIT_PORT));
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 1) || set_nonblock(fd)) {
        int busy = errno == EADDRINUSE;
        close(fd);
        cp->state = CPS_BUSY;
        return busy ? CP_E_BUSY : CP_E_IO;
    }
    cp->listen_fd = fd;
    cp->state = CPS_ACTIVE;
    cp->st.starts++;
    return CP_OK;
}

/* SPS and PPS of an avcC record with start codes; 0 = not usable */
static size_t avcc_to_annexb(const uint8_t *c, size_t n, uint8_t *out, size_t cap)
{
    size_t at = 6, used = 0;
    unsigned pass, k, count;
    if (n < 7 || c[0] != 1)
        return 0;
    count = c[5] & 31u;
    for (pass = 0; pass < 2; pass++) {
        if (!count)
            return 0;
        for (k = 0; k < count; k++) {
            size_t len;
            if (n - at < 2)
                return 0;
            len = (size_t)c[at] << 8 | c[at + 1];
            at += 2;
            if (!len || len > n - at || used + 4 + len > cap)
                return 0;
            memcpy(out + used, START, 4);
            memcpy(out + used + 4, c + at, len);
            used += 4 + len;
            at += len;
        }
        if (!pass) {
            if (at >= n)
                return 0;
            count = c[at++];
        }
    }
    return used;
}

int cluster_producer_config(cluster_producer *cp, const uint8_t *avcc, size_t n)
{
    uint8_t fresh[COCKPIT_CFG_MAX];
    size_t len = avcc_to_annexb(avcc, n, fresh, sizeof fresh);
    cp->st.configs_in++;
    if (!len) {
        say(cp, CP_LOG_WARN, "the phone's decoder settings are not usable");
        return CP_E_INVAL;
    }
    cp->nal_len = (avcc[4] & 3) + 1;
    if (len == cp->cfg_len && !memcmp(fresh, cp->cfg_annexb, len))
        return CP_OK;
    memcpy(cp->cfg_annexb, fresh, len);
    cp->cfg_len = len;
    ask_keyframe(cp);
    return CP_OK;
}

/* settings (when with_cfg) + picture into cp->out; 0 = not valid or no memory */
static size_t picture(cluster_producer *cp, const uint8_t *au, size_t n, int with_cfg)
{
    size_t at = 0, used = 0, nl = (size_t)cp->nal_len;
    size_t need = (with_cfg ? cp->cfg_len : 0) + (nl == 4 ? n : n * 4);     /* a NAL has at least one byte */
    if (need > cp->out_cap) {
        uint8_t *p = realloc(cp->out, need);
        if (!p)
            return 0;
        cp->out = p;
        cp->out_cap = need;
    }
    if (with_cfg) {
        memcpy(cp->out, cp->cfg_annexb, cp->cfg_len);
        used = cp->cfg_len;
    }
    while (at < n) {
        size_t len = 0, i;
        if (n - at <= nl)
            return 0;
        for (i = 0; i < nl; i++)
            len = len << 8 | au[at + i];
        at += nl;
        if (!len || len > n - at)
            return 0;
        memcpy(cp->out + used, START, 4);
        memcpy(cp->out + used + 4, au + at, len);
        used += 4 + len;
        at += len;
    }
    return used;
}

int cluster_producer_frame(cluster_producer *cp, const uint8_t *au, size_t n, uint64_t ntp, int keyframe)
{
    size_t len;
    (void)ntp;
    cp->st.frames_in++;
    if (!au || !n || n > COCKPIT_FRAME_MAX)
        return CP_E_INVAL;
    if (!cp->cfg_len) {
        cp->st.drop_no_config++;
        return CP_DROPPED;
    }
    if (cp->state != CPS_ACTIVE) {
        cp->st.drop_not_owner++;
        return CP_DROPPED;
    }
    if (!cp->streaming) {               /* the cluster map's supervisor starts the player now */
        cp->streaming = 1;
        publish(cp, "streaming");
        say(cp, CP_LOG_INFO, "picture from the phone: the cockpit player may start");
    }
    if (cp->player_fd < 0 || flush_out(cp)) {
        cp->st.drop_not_owner++;
        return CP_DROPPED;
    }
    if (cp->out_len) {                  /* the player still reads the last one */
        if (!cp->wait_key || !cp->kf_pending)
            ask_keyframe(cp);
        cp->st.drop_wait_key++;
        return CP_DROPPED;
    }
    if (cp->wait_key && !keyframe) {
        cp->st.drop_wait_key++;
        return CP_DROPPED;
    }
    len = picture(cp, au, n, cp->wait_key);
    if (!len) {
        ask_keyframe(cp);
        return CP_E_INVAL;
    }
    if (cp->wait_key)
        cp->st.configs_out++;
    if (keyframe) {
        cp->wait_key = cp->kf_pending = 0;
        cp->st.keyframes_out++;
    }
    cp->out_len = len;
    cp->out_at = 0;
    cp->st.frames_out++;
    (void)flush_out(cp);
    return CP_OK;
}

void cluster_producer_stream_error(cluster_producer *cp, const char *why)
{
    (void)why;
    ask_keyframe(cp);
}

int cluster_producer_tick(cluster_producer *cp)
{
    if (cp->listen_fd >= 0) {
        int fd = accept(cp->listen_fd, NULL, NULL);
        if (fd >= 0) {
            int one = 1, room = 262144;
            if (set_nonblock(fd))
                close(fd);
            else {
                (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                (void)setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
#ifdef SO_NOSIGPIPE
                (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                drop_player(cp);
                cp->player_fd = fd;
                ask_keyframe(cp);
                say(cp, CP_LOG_INFO, "the cockpit player is connected");
            }
        }
    }
    if (cp->player_fd >= 0)
        (void)flush_out(cp);
    if (cp->kf_pending && cp->state == CPS_ACTIVE && cp->player_fd >= 0) {
        uint64_t t = now_ms(cp);
        if (!cp->kf_ever || t - cp->kf_last_ms >= cp->cfg.keyframe_min_ms) {
            cp->kf_ever = 1;
            cp->kf_last_ms = t;     /* asked again after this time until one has come */
            cp->st.kf_requests++;
            if (cp->cfg.want_keyframe)
                cp->cfg.want_keyframe(cp->cfg.ctx, "cockpit");
        }
    }
    return CP_OK;
}

void cluster_producer_stop(cluster_producer *cp, const char *reason)
{
    (void)reason;
    drop_player(cp);
    if (cp->listen_fd >= 0)
        close(cp->listen_fd);
    cp->listen_fd = -1;
    if (cp->streaming)
        publish(cp, "disconnected");
    cp->streaming = 0;
    cp->state = CPS_IDLE;
    cp->cfg_len = 0;
    cp->kf_pending = 0;
    free(cp->out);
    cp->out = NULL;
    cp->out_cap = 0;
}

const char *cluster_producer_state_name(int state)
{
    static const char *const N[] = {"idle", "active", "busy", "preempted", "released"};
    return state >= 0 && state < 5 ? N[state] : "?";
}
