#ifndef ROLLBACK_H
#define ROLLBACK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef RB_MAX_PLAYERS
#define RB_MAX_PLAYERS 8
#endif

#ifndef RB_MAX_ROLLBACK
#define RB_MAX_ROLLBACK 12
#endif

#ifndef RB_DEFAULT_ROLLBACK
#define RB_DEFAULT_ROLLBACK 8 /* 160 ms @ 50 Hz */
#endif

#ifndef RB_MAX_INPUT_DELAY
#define RB_MAX_INPUT_DELAY 6
#endif

#ifndef RB_DEFAULT_INPUT_DELAY
#define RB_DEFAULT_INPUT_DELAY 2 /* 40 ms @ 50 Hz */
#endif

#ifndef RB_INPUT_RING_SIZE
#define RB_INPUT_RING_SIZE 64 /* Must be power of two and > RB_MAX_ROLLBACK + RB_MAX_INPUT_DELAY */
#endif

#ifndef RB_REDUNDANT_INPUTS
#define RB_REDUNDANT_INPUTS 8
#endif

#define RB_TICK_HZ 50
#define RB_TICK_MS 20

#define RB_SNAPSHOT_SLOTS (RB_MAX_ROLLBACK + 2)
#define RB_SYNTH_QUEUE_CAP 256

/* Return codes */
#define RB_OK                     0
#define RB_ERR_INVALID_ARG       -1
#define RB_ERR_NO_MEM            -2
#define RB_ERR_SAVE_FAILED       -3
#define RB_ERR_LOAD_FAILED       -4
#define RB_ERR_ROLLBACK_EXCEEDED -5
#define RB_ERR_DESYNC            -6
#define RB_ERR_NOT_FOUND         -7

/* Compact per-player button bitfield */
#define RB_BTN_ACCEL   (1u << 0)
#define RB_BTN_BRAKE   (1u << 1)
#define RB_BTN_LEFT    (1u << 2)
#define RB_BTN_RIGHT   (1u << 3)
#define RB_BTN_WEAPON  (1u << 4)
#define RB_BTN_RESPAWN (1u << 5)
#define RB_BTN_CAMERA  (1u << 6)
#define RB_BTN_PAUSE   (1u << 7)

typedef struct RBInput {
    uint16_t buttons;  /* RB_BTN_* flags */
    int8_t   steer;    /* quantized analog steering [-127, 127] */
    int8_t   throttle; /* quantized analog throttle [-127, 127] */
} RBInput;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(RBInput) == 4, "RBInput must be exactly 4 bytes");
#elif defined(__cplusplus) && __cplusplus >= 201103L
static_assert(sizeof(RBInput) == 4, "RBInput must be exactly 4 bytes");
#endif

typedef struct RBCallbacks {
    void *user;
    /* Serialize deterministic simulation state into dst (cap bytes). Returns bytes written, or 0 on failure. */
    size_t (*save_state)(void *user, uint8_t *dst, size_t cap);
    /* Restore deterministic simulation state from src (len bytes). Returns non-zero on success. */
    int    (*load_state)(void *user, const uint8_t *src, size_t len);
    /* Advance simulation by one fixed 50 Hz tick. is_replay == 1 during rollback re-simulation. */
    void   (*step_frame)(void *user, const RBInput inputs[RB_MAX_PLAYERS], int is_replay);
    /* Optional canonical gameplay checksum (when NULL, falls back to CRC-32 over raw snapshot bytes). */
    uint32_t (*state_checksum)(void *user);
} RBCallbacks;

typedef struct RBConfig {
    RBCallbacks callbacks;
    size_t      max_state_size;               /* Byte capacity per snapshot slot */
    int         num_players;                  /* [1, RB_MAX_PLAYERS]; 0 -> defaults to 2 */
    int         local_player;                 /* [0, num_players - 1] */
    int         remote_player;                /* Legacy 2P remote slot (<0 for offline/auto multi-player) */
    uint8_t     player_active[RB_MAX_PLAYERS];/* Optional mask; all 0 -> slots [0..num_players-1] active */
    int         rollback_window;              /* [1, RB_MAX_ROLLBACK]; 0 -> RB_DEFAULT_ROLLBACK */
    int         input_delay;                  /* [0, RB_MAX_INPUT_DELAY]; <0 -> RB_DEFAULT_INPUT_DELAY */
    uint32_t    base_time_ms;                 /* Base value for virtual MilliSecs clock */
} RBConfig;

typedef struct RBStats {
    uint32_t rollbacks;
    uint32_t replay_frames;
    uint32_t max_rollback_depth;
    uint32_t mispredictions;
    uint32_t predictions_correct;
    uint32_t frames_stepped;
    uint32_t stalls;
    uint32_t desyncs;
    uint32_t bytes_per_snapshot;
} RBStats;

typedef struct RBInputEntry {
    int32_t frame;
    RBInput input;
    uint8_t confirmed; /* 1 = authoritative input received */
    uint8_t used;      /* 1 = sim has stepped this frame at least once */
    RBInput used_input;
} RBInputEntry;

typedef struct RBChecksumEntry {
    int32_t  frame;
    uint32_t checksum;
    uint8_t  valid;
} RBChecksumEntry;

typedef struct RBSnapshotSlot {
    int32_t  frame;
    uint32_t state_len;
    uint32_t checksum;
    uint8_t  valid;
    uint8_t  checksum_valid;
    uint8_t *data;
} RBSnapshotSlot;

typedef struct RBSynthDelayEntry {
    int     player;
    int32_t frame;
    int32_t deliver_at;
    RBInput input;
} RBSynthDelayEntry;

typedef struct RBSession {
    RBConfig    cfg;
    int         num_players;
    uint8_t     player_active[RB_MAX_PLAYERS];

    uint8_t    *snapshot_pool;
    RBSnapshotSlot snapshots[RB_SNAPSHOT_SLOTS];

    RBInputEntry    inputs[RB_MAX_PLAYERS][RB_INPUT_RING_SIZE];
    RBChecksumEntry checksums[RB_INPUT_RING_SIZE];

    int32_t current_frame;                            /* Next frame index to step (starts at 0) */
    int32_t confirmed_frame;                          /* Highest frame whose post-step state is confirmed (-1 initially) */
    int32_t player_contiguous_frame[RB_MAX_PLAYERS];  /* Highest contiguous confirmed input per slot */
    int32_t player_last_received[RB_MAX_PLAYERS];     /* Highest confirmed input frame received per slot */
    int32_t remote_frame[RB_MAX_PLAYERS];             /* Latest current_frame reported per slot */

    /* Legacy 2P summary fields (kept synced for backwards compatibility) */
    int32_t local_contiguous_frame;
    int32_t remote_contiguous_frame;
    int32_t earliest_mispredict;                      /* Lowest frame needing rollback (-1 if none) */
    int32_t last_local_submitted;
    int32_t last_remote_received;
    int32_t remote_reported_frame;

    /* Frame advantage smoothing for gentle pacing/drift correction */
    float    advantage_samples[16];
    int      advantage_idx;
    int      advantage_count;
    float    remote_advantage;

    /* Desync tracking */
    int32_t  desync_frame;
    uint32_t desync_local_checksum;
    uint32_t desync_remote_checksum;
    uint8_t  has_desync;

    /* Synthetic delay queue (offline loopback testing) */
    int                synth_delay_frames;
    RBSynthDelayEntry  synth_queue[RB_SYNTH_QUEUE_CAP];
    int                synth_head;
    int                synth_tail;
    int                synth_count;

    RBStats stats;
    int     initialized;
} RBSession;

/* Input helpers */
RBInput rb_input_zero(void);
int     rb_input_equal(RBInput a, RBInput b);
void    rb_input_pack(RBInput in, uint8_t dst[4]);
RBInput rb_input_unpack(const uint8_t src[4]);

/* Deterministic checksum helpers */
uint32_t rb_fnv1a_32(const void *data, size_t len);
uint32_t rb_crc32(const void *data, size_t len);

/* Session lifecycle */
int  rb_init(RBSession *rb, const RBConfig *cfg);
void rb_shutdown(RBSession *rb);
int  rb_reset(RBSession *rb);

/* N-player input submission & history retrieval (1..RB_MAX_PLAYERS) */
int rb_add_player_input(RBSession *rb, int player, int32_t frame, RBInput input);
int rb_add_player_input_for_frame(RBSession *rb, int player, int32_t frame, RBInput input);
int rb_get_player_input_range(const RBSession *rb, int player, int32_t end_frame, int max_count,
                              int32_t *out_start_frame, RBInput *out_inputs, int *out_count);

/* Backwards-compatible 2P / local input helpers */
int rb_add_local_input(RBSession *rb, RBInput input);
int rb_add_local_input_for_frame(RBSession *rb, int32_t frame, RBInput input);
int rb_add_remote_input(RBSession *rb, int32_t frame, RBInput input);
int rb_get_local_input_range(const RBSession *rb, int32_t end_frame, int max_count,
                             int32_t *out_start_frame, RBInput *out_inputs, int *out_count);

/* Simulation stepping & explicit rollback flush */
int rb_flush_rollbacks(RBSession *rb);
int rb_step(RBSession *rb);
int rb_can_advance(const RBSession *rb);

/* Snapshot & checksum access */
int rb_get_snapshot(const RBSession *rb, int32_t frame, const uint8_t **out_data, uint32_t *out_len);
int rb_get_confirmed_checksum(const RBSession *rb, int32_t frame, uint32_t *out_checksum);
int rb_record_remote_checksum(RBSession *rb, int32_t frame, uint32_t remote_checksum);
int rb_verify_checksum(RBSession *rb, int32_t frame, uint32_t expected_checksum, int *out_desync);

/* Time / pacing helpers */
uint32_t rb_get_sim_time_ms(const RBSession *rb);
void     rb_update_player_frame(RBSession *rb, int player, int32_t remote_frame, float remote_adv);
void     rb_update_remote_frame(RBSession *rb, int32_t remote_frame, float remote_adv);
float    rb_get_frame_advantage(const RBSession *rb);
int      rb_recommended_stall_frames(const RBSession *rb);

/* Offline loopback stress-test helpers */
void rb_inject_synthetic_delay(RBSession *rb, int delay_frames);
int  rb_verify_determinism_n(const RBConfig *cfg,
                             const RBInput *const traces[RB_MAX_PLAYERS],
                             int num_players,
                             int num_frames,
                             int forced_rollback_stride,
                             uint32_t *out_final_checksum,
                             RBStats *out_stats);
int  rb_verify_determinism(const RBConfig *cfg,
                           const RBInput *p0_trace,
                           const RBInput *p1_trace,
                           int num_frames,
                           int forced_rollback_stride,
                           uint32_t *out_final_checksum,
                           RBStats *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* ROLLBACK_H */
