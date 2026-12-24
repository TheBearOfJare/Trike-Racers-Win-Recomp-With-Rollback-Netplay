#include "rollback.h"

#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Input helpers                                                              */
/* -------------------------------------------------------------------------- */

RBInput rb_input_zero(void) {
    RBInput in;
    in.buttons  = 0;
    in.steer    = 0;
    in.throttle = 0;
    return in;
}

int rb_input_equal(RBInput a, RBInput b) {
    return (a.buttons == b.buttons) &&
           (a.steer == b.steer) &&
           (a.throttle == b.throttle);
}

void rb_input_pack(RBInput in, uint8_t dst[4]) {
    dst[0] = (uint8_t)(in.buttons & 0xFFu);
    dst[1] = (uint8_t)((in.buttons >> 8) & 0xFFu);
    dst[2] = (uint8_t)in.steer;
    dst[3] = (uint8_t)in.throttle;
}

RBInput rb_input_unpack(const uint8_t src[4]) {
    RBInput in;
    in.buttons  = (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8));
    in.steer    = (int8_t)src[2];
    in.throttle = (int8_t)src[3];
    return in;
}

/* -------------------------------------------------------------------------- */
/* Checksums: FNV-1a 32-bit & IEEE 802.3 CRC-32                               */
/* -------------------------------------------------------------------------- */

uint32_t rb_fnv1a_32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 0x811C9DC5u;
    size_t i;
    for (i = 0; i < len; ++i) {
        h ^= (uint32_t)p[i];
        h *= 0x01000193u;
    }
    return h;
}

static uint32_t g_crc32_table[256];
static int      g_crc32_ready = 0;

static void init_crc32_table(void) {
    uint32_t i;
    if (g_crc32_ready) {
        return;
    }
    for (i = 0; i < 256u; ++i) {
        uint32_t c = i;
        int k;
        for (k = 0; k < 8; ++k) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        g_crc32_table[i] = c;
    }
    g_crc32_ready = 1;
}

uint32_t rb_crc32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    init_crc32_table();
    for (i = 0; i < len; ++i) {
        c = g_crc32_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

/* -------------------------------------------------------------------------- */
/* Internal helpers                                                           */
/* -------------------------------------------------------------------------- */

static int32_t ring_idx(int32_t frame) {
    return frame & (RB_INPUT_RING_SIZE - 1);
}

static int snap_idx(int32_t frame) {
    int m = (int)(frame % RB_SNAPSHOT_SLOTS);
    return (m < 0) ? (m + RB_SNAPSHOT_SLOTS) : m;
}

static RBSnapshotSlot *get_snap_slot(RBSession *rb, int32_t frame) {
    RBSnapshotSlot *slot = &rb->snapshots[snap_idx(frame)];
    if (slot->valid && slot->frame == frame) {
        return slot;
    }
    return NULL;
}

static const RBSnapshotSlot *get_snap_slot_const(const RBSession *rb, int32_t frame) {
    const RBSnapshotSlot *slot = &rb->snapshots[snap_idx(frame)];
    if (slot->valid && slot->frame == frame) {
        return slot;
    }
    return NULL;
}

static int has_active_remote(const RBSession *rb) {
    int p;
    for (p = 0; p < rb->num_players; ++p) {
        if (rb->player_active[p] && p != rb->cfg.local_player) {
            return 1;
        }
    }
    return 0;
}

static int save_snapshot(RBSession *rb, int32_t frame) {
    RBSnapshotSlot *slot = &rb->snapshots[snap_idx(frame)];
    size_t written = rb->cfg.callbacks.save_state(rb->cfg.callbacks.user,
                                                  slot->data,
                                                  rb->cfg.max_state_size);
    if (written == 0 || written > rb->cfg.max_state_size) {
        return RB_ERR_SAVE_FAILED;
    }
    slot->frame          = frame;
    slot->state_len      = (uint32_t)written;
    slot->valid          = 1;
    if (rb->cfg.callbacks.state_checksum) {
        slot->checksum       = rb->cfg.callbacks.state_checksum(rb->cfg.callbacks.user);
        slot->checksum_valid = 1;
    } else {
        slot->checksum_valid = 0;
    }
    rb->stats.bytes_per_snapshot = (uint32_t)written;
    return RB_OK;
}

static int load_snapshot(RBSession *rb, int32_t frame) {
    RBSnapshotSlot *slot = get_snap_slot(rb, frame);
    if (!slot) {
        return RB_ERR_LOAD_FAILED;
    }
    if (!rb->cfg.callbacks.load_state(rb->cfg.callbacks.user, slot->data, slot->state_len)) {
        return RB_ERR_LOAD_FAILED;
    }
    return RB_OK;
}

static uint32_t ensure_snapshot_checksum(RBSnapshotSlot *slot) {
    if (!slot->checksum_valid) {
        slot->checksum       = rb_crc32(slot->data, slot->state_len);
        slot->checksum_valid = 1;
    }
    return slot->checksum;
}

static void record_confirmed_checksum(RBSession *rb, int32_t frame, uint32_t checksum) {
    RBChecksumEntry *ce = &rb->checksums[ring_idx(frame)];
    ce->frame    = frame;
    ce->checksum = checksum;
    ce->valid    = 1;
}

/* Predict player p's input at frame f by repeating the latest confirmed input <= f. */
static RBInput resolve_player_input(const RBSession *rb, int player, int32_t frame, int *out_predicted) {
    int32_t idx;
    const RBInputEntry *e;
    int32_t search;
    int steps;

    if (player < 0 || player >= rb->num_players || !rb->player_active[player]) {
        if (out_predicted) *out_predicted = 0;
        return rb_input_zero();
    }

    idx = ring_idx(frame);
    e = &rb->inputs[player][idx];
    if (e->frame == frame && e->confirmed) {
        if (out_predicted) *out_predicted = 0;
        return e->input;
    }

    if (out_predicted) *out_predicted = 1;
    /* Walk backward within ring for the most recent confirmed input strictly before frame. */
    search = frame - 1;
    for (steps = 0; steps < RB_INPUT_RING_SIZE && search >= 0; ++steps, --search) {
        const RBInputEntry *prev = &rb->inputs[player][ring_idx(search)];
        if (prev->frame == search && prev->confirmed) {
            return prev->input;
        }
    }
    return rb_input_zero();
}

static void advance_contiguous(RBSession *rb) {
    int p;
    int32_t min_remote = 0x3FFFFFFF;
    int any_remote = 0;

    for (p = 0; p < rb->num_players; ++p) {
        if (!rb->player_active[p]) {
            rb->player_contiguous_frame[p] = 0x3FFFFFFF;
            continue;
        }
        while (1) {
            int32_t next = rb->player_contiguous_frame[p] + 1;
            RBInputEntry *e = &rb->inputs[p][ring_idx(next)];
            if (e->frame == next && e->confirmed) {
                rb->player_contiguous_frame[p] = next;
            } else {
                break;
            }
        }
        if (p != rb->cfg.local_player) {
            any_remote = 1;
            if (rb->player_contiguous_frame[p] < min_remote) {
                min_remote = rb->player_contiguous_frame[p];
            }
        }
    }

    rb->local_contiguous_frame  = rb->player_contiguous_frame[rb->cfg.local_player];
    rb->remote_contiguous_frame = any_remote ? min_remote : 0x3FFFFFFF;
}

static void update_confirmed_frames(RBSession *rb) {
    int32_t max_conf;
    int p;
    advance_contiguous(rb);

    max_conf = rb->current_frame - 1;
    for (p = 0; p < rb->num_players; ++p) {
        if (rb->player_active[p] && rb->player_contiguous_frame[p] < max_conf) {
            max_conf = rb->player_contiguous_frame[p];
        }
    }

    /* Do not confirm past an unresolved misprediction. */
    if (rb->earliest_mispredict >= 0 && rb->earliest_mispredict <= max_conf) {
        max_conf = rb->earliest_mispredict - 1;
    }

    while (rb->confirmed_frame < max_conf) {
        int32_t f = rb->confirmed_frame + 1;
        /* Post-frame-f state resides at snapshot slot f + 1. */
        RBSnapshotSlot *post = get_snap_slot(rb, f + 1);
        if (post) {
            uint32_t cs = ensure_snapshot_checksum(post);
            record_confirmed_checksum(rb, f, cs);
        }
        rb->confirmed_frame = f;
    }
}

static int apply_player_input_now(RBSession *rb, int player, int32_t frame, RBInput input) {
    RBInputEntry *e;

    if (player < 0 || player >= rb->num_players || !rb->player_active[player] || frame < 0) {
        return RB_OK;
    }

    /* Ignore frames already older than our confirmed horizon. */
    if (frame <= rb->confirmed_frame) {
        return RB_OK;
    }

    /* Reject writes that would clobber an active future slot beyond ring capacity. */
    if (frame >= rb->current_frame + (RB_INPUT_RING_SIZE - RB_MAX_ROLLBACK)) {
        return RB_OK;
    }

    e = &rb->inputs[player][ring_idx(frame)];
    if (e->frame == frame && e->confirmed) {
        return RB_OK; /* Duplicate confirmed input (expected with redundant UDP packets). */
    }

    /* If we already stepped this frame with a prediction, check for misprediction. */
    if (e->frame == frame && e->used && frame < rb->current_frame) {
        if (!rb_input_equal(e->used_input, input)) {
            rb->stats.mispredictions++;
            if (rb->earliest_mispredict < 0 || frame < rb->earliest_mispredict) {
                rb->earliest_mispredict = frame;
            }
        } else {
            rb->stats.predictions_correct++;
        }
    }

    if (e->frame != frame) {
        e->used = 0;
    }
    e->frame     = frame;
    e->input     = input;
    e->confirmed = 1;

    if (frame > rb->player_last_received[player]) {
        rb->player_last_received[player] = frame;
    }
    if (player == rb->cfg.local_player) {
        if (frame > rb->last_local_submitted) {
            rb->last_local_submitted = frame;
        }
    } else if (frame > rb->last_remote_received) {
        rb->last_remote_received = frame;
    }
    advance_contiguous(rb);
    return RB_OK;
}

static void flush_synthetic_delay(RBSession *rb) {
    while (rb->synth_count > 0) {
        RBSynthDelayEntry *q = &rb->synth_queue[rb->synth_head];
        if (q->deliver_at <= rb->current_frame) {
            apply_player_input_now(rb, q->player, q->frame, q->input);
            rb->synth_head = (rb->synth_head + 1) % RB_SYNTH_QUEUE_CAP;
            rb->synth_count--;
        } else {
            break;
        }
    }
}

static void seed_initial_inputs(RBSession *rb) {
    int p;
    int32_t f;
    RBInput zero = rb_input_zero();

    memset(rb->inputs, 0, sizeof(rb->inputs));
    for (p = 0; p < RB_MAX_PLAYERS; ++p) {
        int i;
        for (i = 0; i < RB_INPUT_RING_SIZE; ++i) {
            rb->inputs[p][i].frame = -1;
        }
        rb->player_contiguous_frame[p] = rb->player_active[p] ? (rb->cfg.input_delay - 1) : 0x3FFFFFFF;
        rb->player_last_received[p]    = rb->cfg.input_delay - 1;
        rb->remote_frame[p]            = 0;
    }
    for (f = 0; f < rb->cfg.input_delay; ++f) {
        for (p = 0; p < rb->num_players; ++p) {
            RBInputEntry *e = &rb->inputs[p][ring_idx(f)];
            e->frame      = f;
            e->input      = zero;
            e->confirmed  = 1;
            e->used       = 0;
            e->used_input = zero;
        }
    }
    rb->local_contiguous_frame  = rb->cfg.input_delay - 1;
    rb->remote_contiguous_frame = has_active_remote(rb) ? (rb->cfg.input_delay - 1) : 0x3FFFFFFF;
    rb->last_local_submitted    = rb->cfg.input_delay - 1;
    rb->last_remote_received    = rb->cfg.input_delay - 1;
}

/* -------------------------------------------------------------------------- */
/* Public lifecycle                                                           */
/* -------------------------------------------------------------------------- */

int rb_init(RBSession *rb, const RBConfig *cfg) {
    int i;
    int p;
    int any_mask = 0;
    int np;

    if (!rb || !cfg) {
        return RB_ERR_INVALID_ARG;
    }
    if (!cfg->callbacks.save_state || !cfg->callbacks.load_state || !cfg->callbacks.step_frame) {
        return RB_ERR_INVALID_ARG;
    }
    if (cfg->max_state_size == 0) {
        return RB_ERR_INVALID_ARG;
    }

    np = (cfg->num_players <= 0) ? 2 : cfg->num_players;
    if (np < 1 || np > RB_MAX_PLAYERS) {
        return RB_ERR_INVALID_ARG;
    }
    if (cfg->local_player < 0 || cfg->local_player >= np) {
        return RB_ERR_INVALID_ARG;
    }
    if (np == 2 && (cfg->remote_player >= np || cfg->remote_player == cfg->local_player)) {
        return RB_ERR_INVALID_ARG;
    }

    memset(rb, 0, sizeof(*rb));
    rb->cfg = *cfg;
    rb->cfg.num_players = np;
    rb->num_players     = np;

    for (p = 0; p < np; ++p) {
        if (cfg->player_active[p]) {
            any_mask = 1;
            break;
        }
    }
    if (any_mask) {
        for (p = 0; p < np; ++p) {
            rb->player_active[p] = cfg->player_active[p] ? 1u : 0u;
        }
        rb->player_active[cfg->local_player] = 1u;
    } else if (np == 2 && cfg->remote_player < 0) {
        /* Legacy offline single-player mode */
        rb->player_active[cfg->local_player] = 1u;
    } else {
        for (p = 0; p < np; ++p) {
            rb->player_active[p] = 1u;
        }
    }

    if (rb->cfg.rollback_window <= 0) {
        rb->cfg.rollback_window = RB_DEFAULT_ROLLBACK;
    } else if (rb->cfg.rollback_window > RB_MAX_ROLLBACK) {
        rb->cfg.rollback_window = RB_MAX_ROLLBACK;
    }

    if (rb->cfg.input_delay < 0) {
        rb->cfg.input_delay = RB_DEFAULT_INPUT_DELAY;
    } else if (rb->cfg.input_delay > RB_MAX_INPUT_DELAY) {
        rb->cfg.input_delay = RB_MAX_INPUT_DELAY;
    }

    rb->snapshot_pool = (uint8_t *)malloc(rb->cfg.max_state_size * RB_SNAPSHOT_SLOTS);
    if (!rb->snapshot_pool) {
        return RB_ERR_NO_MEM;
    }
    for (i = 0; i < RB_SNAPSHOT_SLOTS; ++i) {
        rb->snapshots[i].data  = rb->snapshot_pool + (size_t)i * rb->cfg.max_state_size;
        rb->snapshots[i].frame = -1;
        rb->snapshots[i].valid = 0;
    }

    rb->initialized = 1;
    return rb_reset(rb);
}

void rb_shutdown(RBSession *rb) {
    if (!rb) {
        return;
    }
    if (rb->snapshot_pool) {
        free(rb->snapshot_pool);
        rb->snapshot_pool = NULL;
    }
    memset(rb, 0, sizeof(*rb));
}

int rb_reset(RBSession *rb) {
    int i;
    if (!rb || !rb->initialized) {
        return RB_ERR_INVALID_ARG;
    }

    for (i = 0; i < RB_SNAPSHOT_SLOTS; ++i) {
        rb->snapshots[i].frame          = -1;
        rb->snapshots[i].state_len      = 0;
        rb->snapshots[i].checksum       = 0;
        rb->snapshots[i].valid          = 0;
        rb->snapshots[i].checksum_valid = 0;
    }
    memset(rb->checksums, 0, sizeof(rb->checksums));
    for (i = 0; i < RB_INPUT_RING_SIZE; ++i) {
        rb->checksums[i].frame = -1;
    }

    rb->current_frame          = 0;
    rb->confirmed_frame        = -1;
    rb->earliest_mispredict    = -1;
    rb->remote_reported_frame  = 0;
    memset(rb->advantage_samples, 0, sizeof(rb->advantage_samples));
    rb->advantage_idx          = 0;
    rb->advantage_count        = 0;
    rb->remote_advantage       = 0.0f;
    rb->desync_frame           = -1;
    rb->desync_local_checksum  = 0;
    rb->desync_remote_checksum = 0;
    rb->has_desync             = 0;
    rb->synth_head             = 0;
    rb->synth_tail             = 0;
    rb->synth_count            = 0;
    memset(&rb->stats, 0, sizeof(rb->stats));

    seed_initial_inputs(rb);
    return save_snapshot(rb, 0);
}

/* -------------------------------------------------------------------------- */
/* Inputs                                                                     */
/* -------------------------------------------------------------------------- */

int rb_add_player_input_for_frame(RBSession *rb, int player, int32_t frame, RBInput input) {
    if (!rb || !rb->initialized || player < 0 || player >= rb->num_players || frame < 0) {
        return RB_ERR_INVALID_ARG;
    }
    return apply_player_input_now(rb, player, frame, input);
}

int rb_add_player_input(RBSession *rb, int player, int32_t frame, RBInput input) {
    if (!rb || !rb->initialized || player < 0 || player >= rb->num_players || frame < 0) {
        return RB_ERR_INVALID_ARG;
    }
    if (player != rb->cfg.local_player && rb->synth_delay_frames > 0 && rb->synth_count < RB_SYNTH_QUEUE_CAP) {
        RBSynthDelayEntry *q = &rb->synth_queue[rb->synth_tail];
        q->player     = player;
        q->frame      = frame;
        q->deliver_at = rb->current_frame + rb->synth_delay_frames;
        q->input      = input;
        rb->synth_tail = (rb->synth_tail + 1) % RB_SYNTH_QUEUE_CAP;
        rb->synth_count++;
        return RB_OK;
    }
    return apply_player_input_now(rb, player, frame, input);
}

int rb_add_local_input_for_frame(RBSession *rb, int32_t frame, RBInput input) {
    if (!rb || !rb->initialized) {
        return RB_ERR_INVALID_ARG;
    }
    return apply_player_input_now(rb, rb->cfg.local_player, frame, input);
}

int rb_add_local_input(RBSession *rb, RBInput input) {
    if (!rb || !rb->initialized) {
        return RB_ERR_INVALID_ARG;
    }
    return rb_add_local_input_for_frame(rb, rb->current_frame + rb->cfg.input_delay, input);
}

int rb_add_remote_input(RBSession *rb, int32_t frame, RBInput input) {
    int rp;
    if (!rb || !rb->initialized || frame < 0) {
        return RB_ERR_INVALID_ARG;
    }
    rp = rb->cfg.remote_player;
    if (rp < 0 || rp >= rb->num_players) {
        return RB_OK;
    }
    return rb_add_player_input(rb, rp, frame, input);
}

int rb_get_player_input_range(const RBSession *rb, int player, int32_t end_frame, int max_count,
                              int32_t *out_start_frame, RBInput *out_inputs, int *out_count) {
    int32_t start;
    int count;
    int i;

    if (!rb || !rb->initialized || !out_start_frame || !out_inputs || !out_count ||
        player < 0 || player >= rb->num_players || max_count <= 0) {
        return RB_ERR_INVALID_ARG;
    }
    if (end_frame < 0) {
        *out_start_frame = 0;
        *out_count       = 0;
        return RB_OK;
    }
    if (end_frame > rb->player_last_received[player]) {
        end_frame = rb->player_last_received[player];
    }
    if (end_frame < 0) {
        *out_start_frame = 0;
        *out_count       = 0;
        return RB_OK;
    }

    start = end_frame - (max_count - 1);
    if (start < 0) {
        start = 0;
    }
    count = 0;
    for (i = start; i <= end_frame; ++i) {
        const RBInputEntry *e = &rb->inputs[player][ring_idx(i)];
        if (e->frame == i && e->confirmed) {
            out_inputs[count++] = e->input;
        } else {
            if (count == 0) {
                start = i + 1;
            } else {
                break;
            }
        }
    }
    *out_start_frame = start;
    *out_count       = count;
    return RB_OK;
}

int rb_get_local_input_range(const RBSession *rb, int32_t end_frame, int max_count,
                             int32_t *out_start_frame, RBInput *out_inputs, int *out_count) {
    if (!rb || !rb->initialized) {
        return RB_ERR_INVALID_ARG;
    }
    return rb_get_player_input_range(rb, rb->cfg.local_player, end_frame, max_count,
                                     out_start_frame, out_inputs, out_count);
}

/* -------------------------------------------------------------------------- */
/* Rollback & Stepping                                                        */
/* -------------------------------------------------------------------------- */

int rb_can_advance(const RBSession *rb) {
    if (!rb || !rb->initialized) {
        return 0;
    }
    if (!has_active_remote(rb)) {
        return 1;
    }
    /* Wait if stepping further could require rolling back deeper than rollback_window. */
    if (rb->current_frame - (rb->confirmed_frame + 1) >= rb->cfg.rollback_window) {
        return 0;
    }
    return 1;
}

int rb_flush_rollbacks(RBSession *rb) {
    int32_t start;
    int32_t f;
    uint32_t depth;
    int rc;

    if (!rb || !rb->initialized) {
        return RB_ERR_INVALID_ARG;
    }

    flush_synthetic_delay(rb);

    if (rb->earliest_mispredict < 0 || rb->earliest_mispredict >= rb->current_frame) {
        rb->earliest_mispredict = -1;
        update_confirmed_frames(rb);
        return RB_OK;
    }

    start = rb->earliest_mispredict;
    depth = (uint32_t)(rb->current_frame - start);
    if (depth > (uint32_t)rb->cfg.rollback_window) {
        return RB_ERR_ROLLBACK_EXCEEDED;
    }

    rc = load_snapshot(rb, start);
    if (rc != RB_OK) {
        return rc;
    }

    rb->stats.rollbacks++;
    if (depth > rb->stats.max_rollback_depth) {
        rb->stats.max_rollback_depth = depth;
    }

    for (f = start; f < rb->current_frame; ++f) {
        RBInput frame_inputs[RB_MAX_PLAYERS];
        int p;
        for (p = 0; p < RB_MAX_PLAYERS; ++p) {
            if (p < rb->num_players && rb->player_active[p]) {
                int predicted = 0;
                RBInputEntry *e = &rb->inputs[p][ring_idx(f)];
                frame_inputs[p] = resolve_player_input(rb, p, f, &predicted);
                if (e->frame != f) {
                    e->confirmed = 0;
                }
                e->frame      = f;
                e->used       = 1;
                e->used_input = frame_inputs[p];
            } else {
                frame_inputs[p] = rb_input_zero();
            }
        }
        rb->cfg.callbacks.step_frame(rb->cfg.callbacks.user, frame_inputs, 1);
        rb->stats.replay_frames++;
        rc = save_snapshot(rb, f + 1);
        if (rc != RB_OK) {
            return rc;
        }
    }

    rb->earliest_mispredict = -1;
    update_confirmed_frames(rb);
    return RB_OK;
}

int rb_step(RBSession *rb) {
    RBInput frame_inputs[RB_MAX_PLAYERS];
    int p;
    int rc;

    if (!rb || !rb->initialized) {
        return RB_ERR_INVALID_ARG;
    }

    rc = rb_flush_rollbacks(rb);
    if (rc != RB_OK) {
        return rc;
    }

    if (!rb_can_advance(rb)) {
        rb->stats.stalls++;
        return RB_ERR_ROLLBACK_EXCEEDED;
    }

    for (p = 0; p < RB_MAX_PLAYERS; ++p) {
        if (p < rb->num_players && rb->player_active[p]) {
            int predicted = 0;
            RBInputEntry *e = &rb->inputs[p][ring_idx(rb->current_frame)];
            frame_inputs[p] = resolve_player_input(rb, p, rb->current_frame, &predicted);
            if (e->frame != rb->current_frame) {
                e->confirmed = 0;
            }
            e->frame      = rb->current_frame;
            e->used       = 1;
            e->used_input = frame_inputs[p];
        } else {
            frame_inputs[p] = rb_input_zero();
        }
    }

    rb->cfg.callbacks.step_frame(rb->cfg.callbacks.user, frame_inputs, 0);
    rb->current_frame++;
    rb->stats.frames_stepped++;

    rc = save_snapshot(rb, rb->current_frame);
    if (rc != RB_OK) {
        return rc;
    }

    update_confirmed_frames(rb);
    return RB_OK;
}

/* -------------------------------------------------------------------------- */
/* Snapshots, Checksums & Desync                                              */
/* -------------------------------------------------------------------------- */

int rb_get_snapshot(const RBSession *rb, int32_t frame, const uint8_t **out_data, uint32_t *out_len) {
    const RBSnapshotSlot *slot;
    if (!rb || !rb->initialized || !out_data || !out_len) {
        return RB_ERR_INVALID_ARG;
    }
    slot = get_snap_slot_const(rb, frame);
    if (!slot) {
        return RB_ERR_NOT_FOUND;
    }
    *out_data = slot->data;
    *out_len  = slot->state_len;
    return RB_OK;
}

int rb_get_confirmed_checksum(const RBSession *rb, int32_t frame, uint32_t *out_checksum) {
    const RBChecksumEntry *ce;
    if (!rb || !rb->initialized || !out_checksum || frame < 0) {
        return RB_ERR_INVALID_ARG;
    }
    ce = &rb->checksums[ring_idx(frame)];
    if (!ce->valid || ce->frame != frame) {
        return RB_ERR_NOT_FOUND;
    }
    *out_checksum = ce->checksum;
    return RB_OK;
}

int rb_verify_checksum(RBSession *rb, int32_t frame, uint32_t expected_checksum, int *out_desync) {
    uint32_t local_cs = 0;
    int rc;
    if (out_desync) {
        *out_desync = 0;
    }
    rc = rb_get_confirmed_checksum(rb, frame, &local_cs);
    if (rc != RB_OK) {
        return rc;
    }
    if (local_cs != expected_checksum) {
        rb->stats.desyncs++;
        rb->has_desync             = 1;
        rb->desync_frame           = frame;
        rb->desync_local_checksum  = local_cs;
        rb->desync_remote_checksum = expected_checksum;
        if (out_desync) {
            *out_desync = 1;
        }
        return RB_ERR_DESYNC;
    }
    return RB_OK;
}

int rb_record_remote_checksum(RBSession *rb, int32_t frame, uint32_t remote_checksum) {
    int desync = 0;
    int rc = rb_verify_checksum(rb, frame, remote_checksum, &desync);
    if (rc == RB_ERR_NOT_FOUND) {
        return RB_OK; /* Local peer has not yet confirmed this frame. */
    }
    return rc;
}

/* -------------------------------------------------------------------------- */
/* Pacing & Frame Advantage                                                   */
/* -------------------------------------------------------------------------- */

uint32_t rb_get_sim_time_ms(const RBSession *rb) {
    if (!rb) {
        return 0;
    }
    return rb->cfg.base_time_ms + (uint32_t)(rb->current_frame * RB_TICK_MS);
}

void rb_update_player_frame(RBSession *rb, int player, int32_t remote_frame, float remote_adv) {
    float local_adv;
    if (!rb || !rb->initialized || player < 0 || player >= rb->num_players) {
        return;
    }
    if (remote_frame > rb->remote_frame[player]) {
        rb->remote_frame[player] = remote_frame;
    }
    if (remote_frame > rb->remote_reported_frame) {
        rb->remote_reported_frame = remote_frame;
    }
    rb->remote_advantage = remote_adv;

    local_adv = (float)(rb->current_frame - remote_frame);
    rb->advantage_samples[rb->advantage_idx] = (local_adv - remote_adv) * 0.5f;
    rb->advantage_idx = (rb->advantage_idx + 1) & 15;
    if (rb->advantage_count < 16) {
        rb->advantage_count++;
    }
}

void rb_update_remote_frame(RBSession *rb, int32_t remote_frame, float remote_adv) {
    int rp;
    if (!rb || !rb->initialized) {
        return;
    }
    rp = (rb->cfg.remote_player >= 0) ? rb->cfg.remote_player : ((rb->cfg.local_player == 0) ? 1 : 0);
    if (rp >= rb->num_players) {
        rp = 0;
    }
    rb_update_player_frame(rb, rp, remote_frame, remote_adv);
}

float rb_get_frame_advantage(const RBSession *rb) {
    float sum = 0.0f;
    int i;
    if (!rb || !rb->initialized || rb->advantage_count == 0) {
        return 0.0f;
    }
    for (i = 0; i < rb->advantage_count; ++i) {
        sum += rb->advantage_samples[i];
    }
    return sum / (float)rb->advantage_count;
}

int rb_recommended_stall_frames(const RBSession *rb) {
    float adv;
    if (!rb || !rb->initialized || !has_active_remote(rb)) {
        return 0;
    }
    adv = rb_get_frame_advantage(rb);
    if (adv >= 2.0f) {
        return 1;
    }
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Offline Loopback Stress-Test Helpers                                       */
/* -------------------------------------------------------------------------- */

void rb_inject_synthetic_delay(RBSession *rb, int delay_frames) {
    if (!rb) {
        return;
    }
    if (delay_frames < 0) {
        delay_frames = 0;
    }
    rb->synth_delay_frames = delay_frames;
}

int rb_verify_determinism_n(const RBConfig *cfg,
                            const RBInput *const traces[RB_MAX_PLAYERS],
                            int num_players,
                            int num_frames,
                            int forced_rollback_stride,
                            uint32_t *out_final_checksum,
                            RBStats *out_stats) {
    RBSession rb;
    RBConfig run_cfg;
    uint8_t *initial_state = NULL;
    size_t initial_len = 0;
    uint32_t *gt_checksums = NULL;
    uint8_t *gt_final = NULL;
    uint32_t gt_final_len = 0;
    const uint8_t *snap_ptr = NULL;
    uint32_t snap_len = 0;
    int rc = RB_OK;
    int f;
    int p;
    int delay;

    if (!cfg || !traces || num_players < 1 || num_players > RB_MAX_PLAYERS || num_frames <= 0) {
        return RB_ERR_INVALID_ARG;
    }
    for (p = 0; p < num_players; ++p) {
        if (!traces[p]) {
            return RB_ERR_INVALID_ARG;
        }
    }

    initial_state = (uint8_t *)malloc(cfg->max_state_size);
    gt_checksums  = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)num_frames);
    gt_final      = (uint8_t *)malloc(cfg->max_state_size);
    if (!initial_state || !gt_checksums || !gt_final) {
        rc = RB_ERR_NO_MEM;
        goto cleanup;
    }

    initial_len = cfg->callbacks.save_state(cfg->callbacks.user, initial_state, cfg->max_state_size);
    if (initial_len == 0 || initial_len > cfg->max_state_size) {
        rc = RB_ERR_SAVE_FAILED;
        goto cleanup;
    }

    /* Run 1: ground truth with zero delay and immediate authoritative inputs. */
    run_cfg = *cfg;
    run_cfg.num_players   = num_players;
    run_cfg.local_player  = 0;
    run_cfg.remote_player = (num_players == 2) ? 1 : -1;
    run_cfg.input_delay   = 0;
    memset(run_cfg.player_active, 0, sizeof(run_cfg.player_active));
    for (p = 0; p < num_players; ++p) {
        run_cfg.player_active[p] = 1u;
    }
    if (run_cfg.rollback_window <= 0) {
        run_cfg.rollback_window = RB_DEFAULT_ROLLBACK;
    }

    rc = rb_init(&rb, &run_cfg);
    if (rc != RB_OK) {
        goto cleanup;
    }

    for (f = 0; f < num_frames; ++f) {
        for (p = 0; p < num_players; ++p) {
            rb_add_player_input_for_frame(&rb, p, f, traces[p][f]);
        }
        rc = rb_step(&rb);
        if (rc != RB_OK) {
            if (out_stats) *out_stats = rb.stats;
            rb_shutdown(&rb);
            goto cleanup;
        }
        rc = rb_get_confirmed_checksum(&rb, f, &gt_checksums[f]);
        if (rc != RB_OK) {
            if (out_stats) *out_stats = rb.stats;
            rb_shutdown(&rb);
            goto cleanup;
        }
    }

    rc = rb_get_snapshot(&rb, num_frames, &snap_ptr, &snap_len);
    if (rc != RB_OK) {
        if (out_stats) *out_stats = rb.stats;
        rb_shutdown(&rb);
        goto cleanup;
    }
    memcpy(gt_final, snap_ptr, snap_len);
    gt_final_len = snap_len;
    rb_shutdown(&rb);

    /* Restore initial state for Run 2. */
    if (!cfg->callbacks.load_state(cfg->callbacks.user, initial_state, initial_len)) {
        rc = RB_ERR_LOAD_FAILED;
        goto cleanup;
    }

    /* Run 2: forced delayed remote inputs triggering continuous rollbacks across all remote slots. */
    {
        int32_t next_check = 0;
        delay = forced_rollback_stride;
        if (delay < 1) {
            delay = 1;
        }
        if (delay >= run_cfg.rollback_window) {
            delay = run_cfg.rollback_window - 1;
            if (delay < 1) {
                delay = 1;
            }
        }

        rc = rb_init(&rb, &run_cfg);
        if (rc != RB_OK) {
            goto cleanup;
        }
        rb_inject_synthetic_delay(&rb, delay);

        for (f = 0; f < num_frames; ++f) {
            rb_add_local_input_for_frame(&rb, f, traces[0][f]);
            for (p = 1; p < num_players; ++p) {
                rb_add_player_input(&rb, p, f, traces[p][f]);
            }
            rc = rb_step(&rb);
            if (rc != RB_OK) {
                if (out_stats) *out_stats = rb.stats;
                rb_shutdown(&rb);
                goto cleanup;
            }
            while (next_check <= rb.confirmed_frame && next_check < num_frames) {
                int desync = 0;
                int crc = rb_verify_checksum(&rb, next_check, gt_checksums[next_check], &desync);
                if (crc == RB_ERR_DESYNC || desync) {
                    rc = RB_ERR_DESYNC;
                    break;
                }
                next_check++;
            }
            if (rc != RB_OK) {
                if (out_stats) *out_stats = rb.stats;
                rb_shutdown(&rb);
                goto cleanup;
            }
        }

        /* Disable synthetic delay and deliver remaining in-flight remote inputs. */
        rb_inject_synthetic_delay(&rb, 0);
        for (f = (num_frames - delay > 0 ? num_frames - delay : 0); f < num_frames; ++f) {
            for (p = 1; p < num_players; ++p) {
                rb_add_player_input(&rb, p, f, traces[p][f]);
            }
        }
        rc = rb_flush_rollbacks(&rb);
        if (rc != RB_OK) {
            if (out_stats) *out_stats = rb.stats;
            rb_shutdown(&rb);
            goto cleanup;
        }

        while (next_check < num_frames) {
            int desync = 0;
            int crc = rb_verify_checksum(&rb, next_check, gt_checksums[next_check], &desync);
            if (crc == RB_ERR_DESYNC || desync) {
                rc = RB_ERR_DESYNC;
                break;
            }
            next_check++;
        }
    }

    if (rc == RB_OK) {
        rc = rb_get_snapshot(&rb, num_frames, &snap_ptr, &snap_len);
        if (rc == RB_OK) {
            if (snap_len != gt_final_len || memcmp(snap_ptr, gt_final, gt_final_len) != 0) {
                rc = RB_ERR_DESYNC;
            }
        }
    }

    if (rc == RB_OK && out_final_checksum) {
        *out_final_checksum = gt_checksums[num_frames - 1];
    }
    if (out_stats) {
        *out_stats = rb.stats;
    }

    rb_shutdown(&rb);

cleanup:
    free(initial_state);
    free(gt_checksums);
    free(gt_final);
    return rc;
}

int rb_verify_determinism(const RBConfig *cfg,
                          const RBInput *p0_trace,
                          const RBInput *p1_trace,
                          int num_frames,
                          int forced_rollback_stride,
                          uint32_t *out_final_checksum,
                          RBStats *out_stats) {
    const RBInput *traces[RB_MAX_PLAYERS] = { p0_trace, p1_trace };
    return rb_verify_determinism_n(cfg, traces, 2, num_frames,
                                   forced_rollback_stride, out_final_checksum, out_stats);
}
