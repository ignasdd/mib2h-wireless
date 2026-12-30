/*
 * first_phone.h - Android Auto and CarPlay both wait, the first phone wins.
 * Part of aabt_probe.c. Both offers go out over Bluetooth through this one
 * library, and btstack runs its callbacks one after the other: so who was
 * first is decided here, and nowhere else.
 *
 * A side is busy while it has a phone, for KEEP_S after that (a phone that
 * lost the hotspot is back within 20 s), and for CLAIM_S after its offer (the
 * phone is joining the hotspot). A claim that comes to nothing lapses; asking
 * again does not make it longer, so the other side gets its turn.
 *
 *   Android Auto busy: CP_HOLD is there. CarPlay's programs then treat it as
 *     they treat an iPhone on a cable: no iPhone is called over, and they let
 *     go of screen and sound. Gone: they wait again by themselves.
 *   CarPlay busy: no offer to an Android phone, and CP_ACTIVE holds the time,
 *     so that the USB half takes no late one and the car's Wi-Fi stays quiet.
 */
#define PHONE_AA  WLAA_DIR "/wlaa.phone"    /* the USB half: when a phone was last connected */
#define OFF_AA    WLAA_DIR "/wlaa.off"      /* Android Auto stopped by hand */
#define CP_HOLD   WLAA_DIR "/wcp.hold"      /* us: CarPlay has to wait */
#define CP_ACTIVE WLAA_DIR "/wcp.active"    /* us: when CarPlay last had a phone, or was about to */
#ifndef CP_SESSION
#define CP_SESSION "/ramdisk/wlcp/hmi/session"  /* airplayd: only there while it has an iPhone, renewed every 5 s */
#endif
#ifndef CABLE_IPHONE
#define CABLE_IPHONE "/dev/ipod0"           /* what CP_HOLD stands in for in the settings of CarPlay's programs */
#endif
#define CLAIM_S 45
#define KEEP_S  30

static volatile long aa_claim, cp_claim, cp_seen;   /* seconds since start, 0: none */
static volatile int aa_was;                         /* Android Auto was busy at the last look */
static volatile int aa_waits;                       /* an Android phone's channel is open and it got no offer */

static long secs(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec + 1;                      /* never 0 */
}
static int recent(long at, long span) { return at && secs() - at <= span; }
static long stamp_in(const char *file)              /* 0: none */
{
    long at = 0;
    FILE *f = fopen(file, "r");
    if (!f) return 0;
    if (fscanf(f, "%ld", &at) != 1 || at > secs()) at = 0;
    fclose(f);
    return at;
}
static int stamped(const char *file, long span) { return recent(stamp_in(file), span); }
/* Written over in place, never emptied first: a reader would take an empty file for "no phone". */
static void put_time(const char *file, const char *text)
{
    int fd = open(file, O_WRONLY | O_CREAT, 0644);
    if (fd < 0) return;
    if (write(fd, text, strlen(text)) < 0) { /* the next one comes in 2 s */ }
    close(fd);
}
static int cp_session(void)
{
    char b[512];
    int n, fd = open(CP_SESSION, O_RDONLY);
    if (fd < 0) return 0;
    n = (int)read(fd, b, sizeof b - 1);
    close(fd);
    b[n > 0 ? n : 0] = 0;
    return strstr(b, "\nstate=") != NULL;           /* without a session the file only holds a hint */
}
static int aa_busy(void)
{
    if (access(OFF_AA, F_OK) == 0) return 0;
    return recent(aa_claim, CLAIM_S) || stamped(PHONE_AA, KEEP_S);
}
static int cp_port(void);
static int cp_busy(void)
{
    if (!cp_port()) return 0;                       /* not running, or stopped */
    if (cp_session()) cp_seen = secs();
    return recent(cp_seen, KEEP_S) || recent(cp_claim, CLAIM_S);
}
static void claim(volatile long *at) { if (!recent(*at, CLAIM_S)) *at = secs(); }
static void hold(int on)
{
    if (on == (access(CP_HOLD, F_OK) == 0)) return;
    if (on) put_file(CP_HOLD, "busy\n"); else unlink(CP_HOLD);
}
