/*
 * rollback_bridge.h - Connects RBSession (rollback.h) + NetUdp (net_udp.h)
 *                     to BBState (bb_api.h/bb_arenas.h) + BBWorld (bb_world.h)
 *                     + platform input overrides + audio/gfx replay suppression.
 *
 * Composite snapshot layout:
 *   [uint32 magic="TRS1", uint32 version=1, uint32 sim_len, uint32 world_len,
 *    sim_bytes[sim_len], world_bytes[world_len]]
 */

#ifndef TR_ROLLBACK_BRIDGE_H
#define TR_ROLLBACK_BRIDGE_H

#include "runtime/bb_runtime.h"
#include "world/bb_world.h"
#include "rollback/rollback.h"
#include "rollback/net_udp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TR_BRIDGE_SNAP_MAGIC   0x54525331u /* "TRS1" */
#define TR_BRIDGE_SNAP_VERSION 1u
#define TR_BRIDGE_DEFAULT_CAP  (4u * 1024u * 1024u) /* minimum 4 MB per snapshot slot */
#define TR_BRIDGE_SNAP_HDR_SZ  16u

typedef void (*TRSimTickFn)(BBState *s, BBWorld *w, int is_replay, void *user);

typedef struct TRRollbackBridgeConfig {
    int         mode;             /* NET_MODE_OFFLINE / HOST / JOIN */
    uint16_t    port;
    const char *join_host;
    int         use_eos;          /* 1 = transport packets over EOS P2P relay instead of UDP */
    const char *eos_peer_puid;    /* remote host/peer ProductUserId (2P relay) */
    int         num_players;      /* 1..RB_MAX_PLAYERS (0 -> 2) */
    int         local_slot;       /* 0 for host, 1..7 for joining client */
    int         rollback_window;  /* 1..RB_MAX_ROLLBACK (0 -> default 8) */
    int         input_delay;      /* 0..RB_MAX_INPUT_DELAY (<0 -> default 2) */
    size_t      max_state_size;   /* 0 -> dynamic via rb_bridge_recommended_cap() */
    uint32_t    base_time_ms;
    uint32_t    seed;
    TRSimTickFn tick_fn;          /* optional custom tick (NULL = default race tick) */
    void       *tick_user;
} TRRollbackBridgeConfig;

typedef struct TRRollbackBridge {
    BBState   *bb;
    BBWorld   *world;
    RBSession  rb;
    NetUdp     net;
    int        mode;
    int        initialized;
    int        net_open;
    int        use_eos;
    char       eos_peer_puid[64];
    int        eos_connected;
    TRSimTickFn tick_fn;
    void      *tick_user;
    uint8_t   *scratch;
    size_t     scratch_cap;
    RBInput    last_inputs[RB_MAX_PLAYERS];
    int32_t    base_br, base_sf, base_tr;
    uint32_t   base_v, base_i;
    int        has_static_baseline;
    uint32_t   last_perf_log_ms;
    int32_t    last_checksum_frame_sent;
    void      *trace_fp;
    uint32_t   slot_player_obj[RB_MAX_PLAYERS];
    int        slot_map_ready;
    uint32_t   saved_vplayer1;
} TRRollbackBridge;

/* Compute a safe per-snapshot byte cap from live BBState + BBWorld sizes
 * (resolving the 4 MB vs ~27.3 MB max BBWorld snapshot mismatch). */
size_t   rb_bridge_recommended_cap(const BBState *bb, const BBWorld *world);

int      rb_bridge_init(TRRollbackBridge *br, BBState *bb, BBWorld *world,
                        const TRRollbackBridgeConfig *cfg);
void     rb_bridge_shutdown(TRRollbackBridge *br);

/* Atomic composite snapshot save/load/hash of BBState + BBWorld. */
size_t   rb_bridge_save(const TRRollbackBridge *br, uint8_t *dst, size_t cap);
int      rb_bridge_load(TRRollbackBridge *br, const uint8_t *src, size_t len);
uint64_t rb_bridge_hash(const TRRollbackBridge *br);

/* Sample local player keyboard/XInput controls into a compact RBInput. */
RBInput  rb_bridge_sample_local_input(int player_idx, const int32_t keys[5]);

/* Pump UDP packets (if online) and advance one 50 Hz rollback tick.
 * Returns RB_OK on advance, >0 if stalled waiting for peer, <0 on error. */
int      rb_bridge_tick(TRRollbackBridge *br, const RBInput *local_input, uint32_t now_ms);

/* Bind the active bridge used by bb_game_tick_hook (NULL = direct passthrough). */
void     rb_bridge_set_active(TRRollbackBridge *br);

/* Direct N-player hook helpers for lifted game code (online rollback mode). */
int      rb_bridge_is_online(void);
int      rb_bridge_local_slot(void);
int      rb_bridge_query_player_action(const BBState *s, int pnum_1based, int action);
int      rb_bridge_is_local_player_obj(const BBState *s, uint32_t obj_addr);

/* Enable/disable verbose rollback diagnostics and sync_trace_slot<N>.log output (--trace). */
void     rb_bridge_set_trace_enabled(int enabled);

/* Hook invoked by lifted bb_fn__fgamenew at the 50 Hz fixed-timestep tick.
 * Executes _fgameupdate + UpdateWorld(elapsed) directly when offline, or
 * drives rb_step() with deterministic inputs/clock/replay when active. */
void     bb_game_tick_hook(BBState *s, float elapsed);

/* Full self-test (--selftest-rollback): boots real BBState + BBWorld, verifies:
 *   1. Composite snapshot save/mutate/load/hash bit-exactness
 *   2. Forced misprediction rollback recovery matching ground truth
 *   3. Localhost UDP loopback session between two real bridges */
int      rb_bridge_selftest(void);

#ifdef __cplusplus
}
#endif

#endif /* TR_ROLLBACK_BRIDGE_H */
