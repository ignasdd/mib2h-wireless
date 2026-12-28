/* Host test for aabt_probe.c: the frame bytes, the SDP attributes and the
 * RFCOMM callback sequence, with fake stack functions.
 *   cc -DAABT_HOST_TEST -o /tmp/t aabt_host_test.c -lpthread && /tmp/t
 * On a 64-bit host the packet's data pointer (+8) and length (+0xc) overlap,
 * so the fake send reads the bytes from tx; on the unit's 32-bit ARM they do not. */
#define AABT_HOST_TEST 1
#define READY_STEP 0
#define WLAA_DIR "/tmp/aabt_test"
#define CP_SESSION WLAA_DIR "/hmi_session"
#define CABLE_IPHONE WLAA_DIR "/ipod0"
static int fake_hotspot = 1;
#define AP_CFG "/tmp/aabt_test_uaputl.cfg"
#define AP_KEY "/tmp/aabt_test_password"
#include <stdint.h>
static int fake_send_calls, fake_credit_calls, fake_accept_calls;
static uint8_t last_sent[256];
static int last_sent_len;
static int fake_framesize(void *c) { (void)c; return 127; }
static int fake_accept(void *c, int a) { (void)c; fake_accept_calls += a; return 0; }
static int fake_send(void *c, void *pkt);
static int fake_credit(void *c, int n) { (void)c; fake_credit_calls += n; return 0; }
#define SDP_ADD(r) 0
#define RF_REGISTER(a, b, c) 0
#define RF_ACCEPT fake_accept
#define RF_SEND fake_send
#define RF_CREDIT fake_credit
#define RF_FRAMESIZE fake_framesize
#include "aabt_probe.c"
#include <assert.h>
static int fake_send(void *c, void *pkt)
{
    (void)c;
    last_sent_len = *(uint16_t *)((uint8_t *)pkt + 0xc);
    memcpy(last_sent, tx, last_sent_len);
    fake_send_calls++;
    return 2;                                   /* pending, as the stack answers */
}
int main(void)
{
    static const uint8_t want[] = { 0x00, 0x11, 0x00, 0x01, 0x0a, 0x0c, '1','0','.','1','7','3','.','1','8','9','.','1',
                                    0x10, 0xcd, 0x3a };
    uint8_t f[64], ev[32] = {0}, data[] = { 0x00, 0x00, 0x00, 0x02 };
    size_t i;
    int n;
    char log[8192];
    FILE *c;
    assert(system("rm -rf " WLAA_DIR " && mkdir -p " WLAA_DIR) == 0);
    assert(!read_ready());
    ev[0] = 2; rf_callback(chan_mem, ev); assert(fake_send_calls == 0);   /* USB half not running: silent */
    put_file(READY, "garbage\n"); assert(!read_ready());
    put_file(READY, "10.173.189.1 7501\n"); assert(read_ready() && tcp_port == 7501);
    n = build_start_request(f);
    (void)setup_thread; (void)cp_thread;
    {
        static const uint8_t none[6], ff[6] = { 255, 255, 255, 255, 255, 255 }, car[6] = { 1, 2, 3, 4, 5, 6 };
        assert(wait_for_stack(car) == 2 && wait_for_stack(none) == 30 && wait_for_stack(ff) == 30 && wait_for_stack(NULL) == 30);
    }
    remove("/tmp/aabt.log");
    assert(n == (int)sizeof want && memcmp(f, want, n) == 0);
    assert(attrs[0].id == 1);                   /* the stack's record check wants 0x0001 first */
    for (i = 1; i < sizeof attrs / sizeof attrs[0]; i++) assert(attrs[i].id > attrs[i - 1].id);
    assert(a_class[1] + 2 == (int)sizeof a_class && a_proto[1] + 2 == (int)sizeof a_proto);
    assert(a_name[1] + 2 == (int)sizeof a_name);
    ev[0] = 1; rf_callback(chan_mem, ev); assert(fake_accept_calls == 1);
    ev[0] = 2; rf_callback(chan_mem, ev);
    assert(fake_send_calls == 1 && last_sent_len == n && memcmp(last_sent, want, n) == 0 && tx_busy);
    ev[0] = 6; rf_callback(chan_mem, ev); assert(!tx_busy);
    ev[0] = 5; *(uint16_t *)(ev + 8) = 4; *(uint8_t **)(ev + 0xc) = data;
    rf_callback(chan_mem, ev); assert(fake_credit_calls == 1);
    assert(fake_send_calls == 1);               /* no hotspot file: nothing sent */
    c = fopen(AP_CFG, "w");
    fputs("ap_config={\n SSID=\"Te=st AP\"\n BroadcastSSID=1\n AP_MAC=02:00:00:00:00:01\n PSK=s3cret pass\n}\n", c);
    fclose(c);
    rf_callback(chan_mem, ev);
    {
        static const uint8_t info[] = "\0\x30\0\3\x0a\x08Te=st AP\x12\x0bs3cret pass\x1a\x11" "02:00:00:00:00:01\x20\x08\x28\x01";
        assert(fake_send_calls == 2 && last_sent_len == (int)sizeof info - 1 && last_sent[1] == last_sent_len - 4);
        assert(memcmp(last_sent + 4, info + 4, last_sent_len - 4) == 0 && last_sent[3] == 3);
    }
    /* the unit has only the 64-digit key: nothing goes out until the password is there */
    c = fopen(AP_CFG, "w");
    fputs(" SSID=\"Te=st AP\"\n AP_MAC=02:00:00:00:00:01\n PSK=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n", c);
    fclose(c);
    remove(AP_KEY);
    tx_busy = 0;
    rf_callback(chan_mem, ev); assert(fake_send_calls == 2 && !ap.key[0]);
    c = fopen(AP_KEY, "w"); fputs("s3cret pass\n", c); fclose(c);
    rf_callback(chan_mem, ev); assert(fake_send_calls == 3 && strcmp(ap.key, "s3cret pass") == 0);
    remove(AP_KEY);
    /* what the phone reports becomes a line for the green menu, and the USB half gets its time stamp */
    {
        uint8_t good[] = { 0, 2, 0, 6, 8, 0 }, bad[] = { 0, 11, 0, 6, 8, 0xf5, 255, 255, 255, 255, 255, 255, 255, 255, 1 };
        char st[200];
#define SAYS(w) (c = fopen(STATUS, "r"), st[fread(st, 1, sizeof st - 1, c)] = 0, fclose(c), strstr(st, w) != NULL)
        c = fopen(SESSION, "r"); assert(c && fscanf(c, "%d", &n) == 1 && n == (int)told_at.tv_sec); fclose(c);
        *(uint16_t *)(ev + 8) = sizeof good; *(uint8_t **)(ev + 0xc) = good; rf_callback(chan_mem, ev); assert(SAYS("joined"));
        *(uint16_t *)(ev + 8) = sizeof bad; *(uint8_t **)(ev + 0xc) = bad; rf_callback(chan_mem, ev); assert(SAYS("REFUSED"));
        told_at.tv_sec -= 36; rf_callback(chan_mem, ev); assert(SAYS("SWITCH ON THE HOTSPOT"));
        {   /* a running session gets no second offer; an old mark does not count */
            char at[32]; struct timespec t; int before;
            clock_gettime(CLOCK_MONOTONIC, &t);
            tx_busy = 0; ev[0] = 2; before = fake_send_calls;
            snprintf(at, sizeof at, "%ld\n", (long)t.tv_sec); put_file(ACTIVE, at);
            rf_callback(chan_mem, ev); assert(fake_send_calls == before);
            snprintf(at, sizeof at, "%ld\n", (long)t.tv_sec - 20); put_file(ACTIVE, at);
            rf_callback(chan_mem, ev); assert(fake_send_calls == before + 1);
            unlink(ACTIVE);
        }
        {   /* the first phone wins (first_phone.h) */
            uint8_t cv[64] = { 0 }; int before;
#define HELD (access(CP_HOLD, F_OK) == 0)
#define NEXT (next_turn = 0, turns())
            aa_claim = cp_claim = cp_seen = 0; ev[0] = 2; tx_busy = 0;
            put_file(CP_READY, "57342\n");
            rf_callback(chan_mem, ev); assert(aa_claim && HELD);                 /* an Android phone gets the offer: CarPlay is told at once */
            cv[0] = 2; cp_callback(cp_chan_mem, cv); assert(!cp_claim && cp_open);   /* the iPhone is heard, but has no claim */
            n = (int)aa_claim; aa_claim = n - 20; tx_busy = 0; rf_callback(chan_mem, ev); assert(aa_claim == n - 20);  /* asking again: no longer turn */
            aa_claim = secs() - CLAIM_S - 1; NEXT; assert(!HELD && cp_claim);    /* it never came: the waiting iPhone's turn */
            c = fopen(CP_ACTIVE, "r"); assert(c && fscanf(c, "%d", &n) == 1 && n <= secs() && n >= secs() - 3); fclose(c);
            before = fake_send_calls; tx_busy = 0; rf_callback(chan_mem, ev); assert(fake_send_calls == before && aa_waits);
            cp_claim = 0; put_file(CP_SESSION, "v=1\nid=1\nstate=up\n"); NEXT; assert(fake_send_calls == before && cp_seen);   /* CarPlay runs */
            put_file(CP_SESSION, "v=1\nhotspot=want\n"); cp_seen = secs() - 10; NEXT; assert(fake_send_calls == before);   /* gone for a moment */
            cp_seen = secs() - KEEP_S - 1; NEXT; assert(fake_send_calls == before + 1 && !aa_waits && HELD);   /* left: the Android phone's turn */
            {   char at[24]; aa_claim = 0; snprintf(at, sizeof at, "%ld\n", secs() - 11); put_file(PHONE_AA, at); NEXT; assert(HELD);   /* off the hotspot for 10 s */
                put_file(OFF_AA, ""); NEXT; assert(!HELD); unlink(OFF_AA);                                     /* Stop */
                snprintf(at, sizeof at, "%ld\n", secs() - 60); put_file(PHONE_AA, at); NEXT; assert(!HELD); }
            put_file(CABLE_IPHONE, ""); NEXT; assert(HELD); unlink(CABLE_IPHONE);
            cp_claim = secs(); put_file(CP_READY, "0\n"); tx_busy = 0; before = fake_send_calls;    /* CarPlay stopped: it blocks nobody */
            rf_callback(chan_mem, ev); assert(fake_send_calls == before + 1);
            ev[0] = 4; aa_waits = 1; rf_callback(chan_mem, ev); assert(!aa_waits); cv[0] = 4; cp_callback(cp_chan_mem, cv);
            aa_claim = cp_claim = cp_seen = 0; unlink(CP_READY); NEXT; assert(!HELD);
        }
        put_file(STATUS, "x"); fake_hotspot = -1; tx_busy = 0; ev[0] = 2; rf_callback(chan_mem, ev); assert(SAYS("switched on in the unit's Wi-Fi menu?"));
    }
    /* the name and the key never reach the log */
    c = fopen("/tmp/aabt.log", "r"); log[fread(log, 1, sizeof log - 1, c)] = 0; fclose(c);
    assert(strstr(log, "joined the car's hotspot"));
    assert(!strstr(log, "s3cret") && !strstr(log, "Te=st") && !strstr(log, "73 33 63"));
    remove(AP_CFG);
    ev[0] = 4; rf_callback(chan_mem, ev); assert(!tx_busy);
    puts("aabt host test: ok");
    return 0;
}
