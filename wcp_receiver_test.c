/* Host test: chrzanowy's wlcpd (his real main loop, only the Apple chip is a stand-in) with the settings
 * card/cp/start.sh writes, behind OUR Bluetooth bridge (wcp_bridge.h, fake Bluetooth functions), against a
 * made-up iPhone. Usage: wcp_receiver_test.sh. The link code of the iPhone's side is iap2/ (the same as his). */
#define AABT_HOST_TEST 1
#include <signal.h>
#include <stdint.h>
static int fake_hotspot = 1;
static int bt_framesize(void *c) { (void)c; return 127; }
static int accepted;
static int bt_accept(void *c, int a) { (void)c; accepted = a; return a ? 0 : 1; }
static int bt_credit(void *c, int n) { (void)c; (void)n; return 0; }
static int bt_send(void *c, void *pkt);
#define SDP_ADD(r) 0
#define RF_REGISTER(a, b, c) 0
#define RF_ACCEPT bt_accept
#define RF_SEND bt_send
#define RF_CREDIT bt_credit
#define RF_FRAMESIZE bt_framesize
#include "aabt_probe.c"
#undef NDEBUG
#include <assert.h>
#include "iap2_link.h"
#include "iap2_msg.h"
#include "iap2_ident.h"
#include "wl_clock.h"

static iap2_link ph;
static uint8_t air[1 << 20];
static volatile unsigned air_n; static unsigned air_done;
static unsigned biggest;
static struct { uint16_t id; uint8_t b[4096]; size_t n; } got[64];
static int ngot;
static uint64_t T(void) { return wl_mono_ms(); }

static int bt_send(void *c, void *pkt)
{
    unsigned n = *(uint16_t *)((uint8_t *)pkt + 0xc);
    (void)c;
    assert(n && n <= 127 && air_n + n <= sizeof air);
    if (n > biggest) biggest = n;
    memcpy(air + air_n, cp_tx, n); air_n += n;
    return 2;
}
static void ph_tx(void *x, const uint8_t *d, size_t n)
{
    uint8_t ev[64] = { 5 };
    (void)x;
    while (n) {
        size_t k = n > 100 ? 100 : n;
        *(uint16_t *)(ev + 8) = (uint16_t)k; *(const uint8_t **)(ev + 0xc) = d;
        cp_callback(cp_chan_mem, ev); d += k; n -= k;
    }
}
static void ph_data(void *x, uint8_t s, const uint8_t *d, size_t n)
{
    iap2_msg_view m;
    (void)x; (void)s;
    assert(iap2_msg_parse(d, n, &m) == 0 && ngot < 64 && n <= sizeof got[0].b);
    got[ngot].id = m.id; memcpy(got[ngot].b, d, n); got[ngot++].n = n;
}
static int up;
static void ph_state(void *x, iap2_link_state st, int why) { (void)x; (void)why; up = st == IAP2_LINK_UP; }
static void say(uint16_t id, uint16_t pid, const void *d, size_t n)
{
    uint8_t b[256]; iap2_wr w;
    iap2_wr_init(&w, b, sizeof b); iap2_wr_msg_begin(&w, id);
    if (d) iap2_wr_param(&w, pid, d, n);
    assert(iap2_link_send_control(&ph, b, (size_t)iap2_wr_msg_end(&w), T()) == 0);
}
static int have(uint16_t id) { int i; for (i = ngot - 1; i >= 0; i--) if (got[i].id == id) return i; return -1; }
static void turn(void)
{
    uint8_t ev[64] = { 6 };
    unsigned n = air_n;
    if (n > air_done) { iap2_link_input(&ph, air + air_done, n - air_done, T()); air_done = n; cp_callback(cp_chan_mem, ev); }
    iap2_link_poll(&ph, T());
    usleep(2000);
}
static int until(uint16_t id, int ms)            /* id 0: until the link is up */
{
    uint64_t end = T() + (uint64_t)ms;
    while (T() < end) { if (id ? have(id) >= 0 : up) return 1; turn(); }
    return 0;
}
static void chan(int e) { uint8_t ev[64] = { 0 }; ev[0] = (uint8_t)e; cp_callback(cp_chan_mem, ev); }
static void arrive(int seq)
{
    iap2_link_params p; iap2_link_cb cb = { NULL, ph_tx, ph_data, ph_state };
    iap2_link_bt_params(&p); assert(iap2_link_init(&ph, &p, &cb, (uint8_t)seq) == 0);
    air_done = air_n; ngot = 0; up = 0; accepted = 0;
    chan(1); assert(accepted); chan(2);
    iap2_link_start(&ph, T());
}
static void leave(void) { chan(4); usleep(300000); iap2_link_free(&ph); }

static volatile int bridge_stop;
static void *bridge(void *x) { int s = -1; unsigned g = 0; (void)x; while (!bridge_stop) cp_round(&s, &g); return NULL; }

int main(int argc, char **argv)
{
    static const uint8_t challenge[20] = "0123456789abcdefghi";
    const char *gate, *pk;
    char num[16]; int round, i; pthread_t t;
    assert(argc == 4);
    gate = argv[2]; pk = argv[3];
    alarm(100);
    signal(SIGPIPE, SIG_IGN);
    (void)setup_thread; (void)cp_thread; (void)cp_store_address; (void)cp1_attrs; (void)cp2_attrs; (void)fake_hotspot;
    snprintf(num, sizeof num, "%s\n", argv[1]); put_file(CP_READY, num);
    pthread_create(&t, NULL, bridge, NULL);
    for (round = 0; round < 2; round++) {        /* the iPhone comes, goes, and comes back */
        iap2_ident id; iap2_wifi_cfg w; iap2_msg_view m; iap2_param q;
        arrive(7 + round);
        assert(until(0, 8000));
        say(0x1D00, 0, NULL, 0); assert(until(0x1D01, 5000));
        i = have(0x1D01); assert(iap2_ident_parse(got[i].b, got[i].n, &id) == 0);
        assert(!strcmp(id.name, "MIB2H Wireless") && !strcmp(id.model, "MIB2H") && id.wifi.present && id.wifi.carplay && id.bt.has_mac);
        say(0x1D02, 0, NULL, 0); say(0xAA00, 0, NULL, 0); assert(until(0xAA01, 5000));
        say(0xAA02, 0, challenge, 20); assert(until(0xAA03, 5000));
        i = have(0xAA03); assert(iap2_msg_parse(got[i].b, got[i].n, &m) == 0 && iap2_param_find(m.params, m.params_len, 0, &q) == 1);
        assert(q.len == 128 && q.data[5] == (challenge[5] ^ 0x5a));
        say(0xAA05, 0, NULL, 0); say(0x5702, 0, NULL, 0); assert(until(0x5703, 5000));
        i = have(0x5703); assert(iap2_wifi_parse_reply(got[i].b, got[i].n, &w) == 0);
        assert(!strcmp(w.ssid, "My Car") && !strcmp(w.passphrase, "secret88") && w.channel == 6 && w.security == 2);
        /* no receiver yet: the iPhone must not be sent to it */
        unlink(gate);
        { static const uint8_t avail[] = { 0, 5, 0, 0, 1 }; say(0x4300, 1, avail, sizeof avail); }
        assert(!until(0x4301, 2500));
        /* a receiver, but Android Auto was first: the iPhone waits, and is called when that phone has left */
        put_file("/tmp/wcp.hold", "busy\n"); put_file(gate, "");
        assert(!until(0x4301, 5000));
        unlink("/tmp/wcp.hold");
        assert(until(0x4301, 15000));
        i = have(0x4301);
        { size_t k, f = 0; for (k = 0; k + 64 <= got[i].n; k++) if (!memcmp(got[i].b + k, pk, 64)) f = 1; assert(f); }  /* the receiver's key */
        leave();
    }
    bridge_stop = 1; pthread_join(t, NULL);
    printf("real wlcpd behind our bridge: ok (2 visits, largest piece %u bytes)\n", biggest);
    return 0;
}
