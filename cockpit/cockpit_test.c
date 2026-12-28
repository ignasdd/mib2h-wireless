/* The hand-over to the cluster map, with a made-up phone stream and player: cc cockpit_test.c cluster_producer.c */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include "cluster_producer.h"
static int fails, asked; static uint64_t clk = 5000; static char st_path[64];
#define CHECK(c, t) do { if (c) printf("ok   %s\n", t); else { printf("FAIL %s (line %d)\n", t, __LINE__); fails++; } } while (0)
static void kf(void *c, const char *w) { (void)c; (void)w; asked++; }
static uint64_t now(void *c) { (void)c; return clk; }
static int state_is(const char *want) { char b[40] = ""; FILE *f = fopen(st_path, "r"); if (f) { if (!fgets(b, 40, f)) b[0] = 0; fclose(f); } b[strcspn(b, "\n")] = 0; return !strcmp(b, want); }
static int player(int port) { struct sockaddr_in a; int s = socket(AF_INET, SOCK_STREAM, 0); memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((uint16_t)port); if (connect(s, (struct sockaddr *)&a, sizeof a)) { close(s); return -1; } usleep(20000); return s; }
static size_t get(int s, uint8_t *b, size_t cap) { size_t n = 0; ssize_t r; usleep(20000); while (n < cap && (r = recv(s, b + n, cap - n, MSG_DONTWAIT)) > 0) n += (size_t)r; return n; }
int main(void)
{
    static const uint8_t avcc[] = {1, 0x64, 0, 0x1f, 0xff, 0xe1, 0, 3, 0x67, 1, 2, 1, 0, 2, 0x68, 9};
    static const uint8_t avcc2[] = {1, 0x64, 0, 0x1f, 0xff, 0xe1, 0, 3, 0x67, 7, 7, 1, 0, 2, 0x68, 9};
    static const uint8_t bad[] = {1, 0x64, 0, 0x1f, 0xff, 0xe1, 0, 99, 0x67, 1, 2};
    static const uint8_t idr[] = {0, 0, 0, 2, 0x65, 5, 0, 0, 0, 1, 0x06}, p1[] = {0, 0, 0, 2, 0x41, 6}, broken[] = {0, 0, 0, 9, 0x41};
    static const uint8_t first[] = {0, 0, 0, 1, 0x67, 1, 2, 0, 0, 0, 1, 0x68, 9, 0, 0, 0, 1, 0x65, 5, 0, 0, 0, 1, 0x06};
    static uint8_t b[4000000], big[200000];
    cluster_producer cp, cable; cluster_producer_cfg c; int port = 20000 + (int)(getpid() % 20000), s, i; size_t n, total;
    snprintf(st_path, sizeof st_path, "/tmp/cockpit_test.%d", (int)getpid());
    memset(&c, 0, sizeof c); c.ring_path = st_path; c.create_ring = port; c.want_keyframe = kf; c.now_ms = now; c.keyframe_min_ms = 100;
    cluster_producer_init(&cp, &c); CHECK(state_is("listening"), "an old state is cleared at the start");
    CHECK(cluster_producer_start(&cp) == CP_OK && cp.state == CPS_ACTIVE, "listens");
    cluster_producer_init(&cable, &c); CHECK(cluster_producer_start(&cable) == CP_E_BUSY && cable.state == CPS_BUSY, "port taken (cable): busy, tries later");
    CHECK(cluster_producer_frame(&cp, idr, sizeof idr, 0, 1) == CP_DROPPED && !state_is("streaming"), "no picture before the settings");
    CHECK(cluster_producer_config(&cp, bad, sizeof bad) == CP_E_INVAL && !cp.cfg_len, "damaged settings refused");
    CHECK(cluster_producer_config(&cp, avcc, sizeof avcc) == CP_OK, "settings taken");
    cluster_producer_tick(&cp); CHECK(!asked, "no request while no player looks");
    CHECK(cluster_producer_frame(&cp, idr, sizeof idr, 0, 1) == CP_DROPPED && state_is("streaming"), "first picture: state says streaming");
    s = player(port); cluster_producer_tick(&cp); CHECK(s >= 0 && cp.player_fd >= 0 && asked == 1, "player connects: a complete picture is asked for");
    CHECK(cluster_producer_frame(&cp, p1, sizeof p1, 0, 0) == CP_DROPPED && !get(s, b, sizeof b), "nothing before a complete picture");
    cluster_producer_tick(&cp); CHECK(asked == 1, "not asked twice within the limit"); clk += 100; cluster_producer_tick(&cp); CHECK(asked == 2, "asked again after it");
    CHECK(cluster_producer_frame(&cp, idr, sizeof idr, 0, 1) == CP_OK, "complete picture"); n = get(s, b, sizeof b); CHECK(n == sizeof first && !memcmp(b, first, n), "player gets settings + picture, Annex B");
    clk += 500; cluster_producer_tick(&cp); CHECK(asked == 2, "no more requests");
    CHECK(cluster_producer_frame(&cp, p1, sizeof p1, 0, 0) == CP_OK && get(s, b, sizeof b) == 6 && !memcmp(b, "\0\0\0\1\x41\6", 6), "then every picture");
    CHECK(cluster_producer_frame(&cp, broken, sizeof broken, 0, 0) == CP_E_INVAL && cp.wait_key, "damaged picture: waits for a complete one");
    cluster_producer_frame(&cp, idr, sizeof idr, 0, 1); get(s, b, sizeof b);
    CHECK(cluster_producer_config(&cp, avcc, sizeof avcc) == CP_OK && !cp.wait_key, "same settings again: nothing happens");
    cluster_producer_config(&cp, avcc2, sizeof avcc2); cluster_producer_frame(&cp, p1, sizeof p1, 0, 0); cluster_producer_frame(&cp, idr, sizeof idr, 0, 1); n = get(s, b, sizeof b); CHECK(n == sizeof first && b[5] == 7, "new settings go out with the next complete picture");
    /* a player that does not read */
    memset(big, 1, sizeof big); big[0] = 0; big[1] = 3; big[2] = 0x0d; big[3] = 0x3c; /* 199996 */ big[4] = 0x41;
    for (i = 0, n = 0; i < 60; i++) if (cluster_producer_frame(&cp, big, sizeof big, 0, 0) == CP_OK) n++;
    CHECK(n > 0 && n < 60 && cp.wait_key, "slow player: pictures dropped, nothing waits"); total = 0;
    for (i = 0; i < 40; i++) { total += get(s, b, sizeof b); cluster_producer_tick(&cp); }
    CHECK(total == n * sizeof big && !cp.out_len, "what was begun is finished whole");
    cluster_producer_frame(&cp, idr, sizeof idr, 0, 1); CHECK(get(s, b, sizeof b) == sizeof first && !cp.wait_key, "and goes on with a complete picture");
    close(s); for (i = 0; i < 5; i++) { cluster_producer_frame(&cp, p1, sizeof p1, 0, 0); usleep(5000); } CHECK(cp.player_fd < 0 && cp.state == CPS_ACTIVE, "player gone: noticed, still listening");
    s = player(port); cluster_producer_tick(&cp); i = player(port); cluster_producer_tick(&cp); cluster_producer_frame(&cp, idr, sizeof idr, 0, 1);
    CHECK(get(i, b, sizeof b) == sizeof first && recv(s, b, 1, 0) == 0, "a newer player takes over"); close(s); close(i);
    cluster_producer_stop(&cp, "done"); CHECK(state_is("disconnected") && player(port) < 0, "stop: state and port");
    CHECK(cluster_producer_start(&cable) == CP_OK, "the port is free again"); cluster_producer_stop(&cable, "done"); CHECK(state_is("disconnected"), "a stop without a picture changes no state");
    unlink(st_path); printf("%s\n", fails ? "COCKPIT_FAILED" : "COCKPIT_OK"); return fails != 0;
}
