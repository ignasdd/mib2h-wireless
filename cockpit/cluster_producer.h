/* SPDX-License-Identifier: GPL-3.0-or-later */
/* CarPlay's cockpit picture over Wi-Fi, handed to the cluster map (mib2h-cluster-map) exactly as CarPlay over the cable
   hands it over: H.264 (Annex B) on 127.0.0.1:19820, and "streaming" in /tmp/mibr-carplay111.state while there is a picture.
   So the cluster map's own player, sizes and settings serve both ways, and nothing sits in between.

   Takes the place of cluster/src/cluster_producer.[ch] of chrzanowy/mhi2-wireless-carplay (GPL-3.0-or-later): same calls, so
   the receiver itself is unchanged. That one writes into a ring of another project. See cockpit/README.md.

     start    listen on the port; busy (the cable's CarPlay has it): CP_E_BUSY, the caller tries again
     config   the phone's decoder settings (avcC), kept for every player that connects
     frame    one picture. A player gets settings + a complete picture first, then every picture. A player that reads too
              slowly loses pictures up to the next complete one: nothing ever waits for it
     tick     a new player, what is left to send, requests for a complete picture
     stop     the player's connection and the port are closed, the state says so */
#ifndef CLUSTER_PRODUCER_H
#define CLUSTER_PRODUCER_H
#include <stddef.h>
#include <stdint.h>

enum { CP_LOG_ERROR = 0, CP_LOG_WARN = 1, CP_LOG_INFO = 2, CP_LOG_DEBUG = 3 };
#define CLUSTER_RETAKE_MIN_MS 200u
#define COCKPIT_PORT 19820
#define COCKPIT_CFG_MAX 4400u           /* CLUSTER_RX_CFG_MAX with start codes */
#define COCKPIT_FRAME_MAX 0x40000u      /* CLUSTER_RX_MAX_PLAIN */

typedef struct cluster_producer_cfg {
    const char *src_dir;      /* not used here */
    const char *ring_path;    /* the state file; NULL = /tmp/mibr-carplay111.state */
    const char *idr_path;     /* not used here */
    int create_ring;          /* tests only: the port to listen on, 0 = COCKPIT_PORT */
    unsigned keyframe_min_ms; /* 0 = 1000 */
    unsigned owner_idle_ms;   /* not used: a map that stands still sends nothing, and stays */
    unsigned keyframe_frames; /* not used */
    void (*want_keyframe)(void *ctx, const char *why);
    void (*log)(void *ctx, int level, const char *msg);
    uint64_t (*now_ms)(void *ctx);
    void *ctx;
} cluster_producer_cfg;

enum { CPS_IDLE = 0, CPS_ACTIVE = 1, CPS_BUSY = 2, CPS_PREEMPTED = 3, CPS_RELEASED = 4 };
enum { CP_OK = 0, CP_DROPPED = 1, CP_E_IO = -1, CP_E_BUSY = -2, CP_E_PREEMPTED = -3, CP_E_INVAL = -4, CP_E_NORING = -5 };

typedef struct cluster_producer_stats {      /* the names the receiver's log prints */
    unsigned long long configs_in, configs_out, frames_in, frames_out, keyframes_out;
    unsigned long long drop_no_config, drop_not_owner, drop_wait_key, drop_too_big;
    unsigned long long kf_requests, idr_files, gen_changes, preemptions, starts, idle_releases, idle_retakes;
} cluster_producer_stats;

typedef struct cluster_producer {
    cluster_producer_cfg cfg;
    int state;                               /* CPS_IDLE, CPS_ACTIVE or CPS_BUSY */
    int listen_fd, player_fd;                /* -1 = none */
    int nal_len, wait_key, streaming;
    int kf_pending, kf_ever;
    uint64_t kf_last_ms;
    size_t cfg_len, out_len, out_at;
    cluster_producer_stats st;
    uint8_t cfg_annexb[COCKPIT_CFG_MAX];
    uint8_t *out;                            /* one picture on its way to the player */
    size_t out_cap;
} cluster_producer;

void cluster_producer_init(cluster_producer *cp, const cluster_producer_cfg *cfg);
void cluster_producer_new_stream(cluster_producer *cp);
int cluster_producer_start(cluster_producer *cp);
int cluster_producer_config(cluster_producer *cp, const uint8_t *avcc, size_t n);
int cluster_producer_frame(cluster_producer *cp, const uint8_t *au, size_t n, uint64_t ntp, int keyframe);
void cluster_producer_stream_error(cluster_producer *cp, const char *why);
int cluster_producer_tick(cluster_producer *cp);
void cluster_producer_stop(cluster_producer *cp, const char *reason);
const char *cluster_producer_state_name(int state);
#endif
