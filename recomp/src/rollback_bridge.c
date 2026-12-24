/*
 * rollback_bridge.c - Atomic BBState + BBWorld rollback bridge & self-test.
 */

#include "rollback_bridge.h"
#include "net_eos/eos_backend.h"
#include "generated/game_recomp.h"
#include "generated/game_data.h"
#include "world/bb_collision.h"
#include "platform/platform_win32.h"
#include "platform/audio_winmm.h"
#include "gfx/gfx_d3d11.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static TRRollbackBridge *g_active_bridge    = NULL;
static float             g_hook_elapsed     = 1.0f;
static int               g_rb_trace_enabled = 0;

void rb_bridge_set_active(TRRollbackBridge *br) {
    g_active_bridge = br;
}

void rb_bridge_set_trace_enabled(int enabled) {
    g_rb_trace_enabled = enabled ? 1 : 0;
}

int rb_bridge_is_online(void) {
    return (g_active_bridge && g_active_bridge->initialized && g_active_bridge->net_open) ? 1 : 0;
}

int rb_bridge_local_slot(void) {
    return rb_bridge_is_online() ? g_active_bridge->rb.cfg.local_player : 0;
}

int rb_bridge_query_player_action(const BBState *s, int pnum_1based, int action) {
    (void)s;
    if (!rb_bridge_is_online()) return 0;
    int slot = pnum_1based - 1;
    if (slot < 0 || slot >= g_active_bridge->rb.num_players || slot >= RB_MAX_PLAYERS) return 0;
    uint16_t b = g_active_bridge->last_inputs[slot].buttons;
    switch (action) {
        case 0: return (b & RB_BTN_ACCEL)  ? 1 : 0;
        case 1: return (b & RB_BTN_RIGHT)  ? 1 : 0;
        case 2: return (b & RB_BTN_BRAKE)  ? 1 : 0;
        case 3: return (b & RB_BTN_LEFT)   ? 1 : 0;
        case 4: return (b & RB_BTN_WEAPON) ? 1 : 0;
        default: return 0;
    }
}

int rb_bridge_is_local_player_obj(const BBState *s, uint32_t obj_addr) {
    if (!rb_bridge_is_online()) return 1;
    int ls = g_active_bridge->rb.cfg.local_player;
    if (g_active_bridge->slot_map_ready && ls >= 0 && ls < RB_MAX_PLAYERS &&
        g_active_bridge->slot_player_obj[ls] != 0u) {
        return (obj_addr == g_active_bridge->slot_player_obj[ls]) ? 1 : 0;
    }
    if (s && obj_addr && obj_addr + 0x10u <= s->mem_size) {
        uint32_t flds = bb_r32(s, obj_addr + BB_OBJ_OFF_FIELDS);
        if (flds && flds + 0x0cu <= s->mem_size) {
            return ((int32_t)bb_r32(s, flds + 0x08u) == (ls + 1)) ? 1 : 0;
        }
    }
    return 0;
}

static void default_game_tick(BBState *s, BBWorld *w, int is_replay, void *user) {
    (void)w;
    (void)is_replay;
    (void)user;
    uint32_t orig_v1 = 0u;
    int swapped_v1 = 0;
    if (g_active_bridge && g_active_bridge->net_open && g_active_bridge->slot_map_ready) {
        int ls = g_active_bridge->rb.cfg.local_player;
        if (ls >= 0 && ls < RB_MAX_PLAYERS && g_active_bridge->slot_player_obj[ls] != 0u) {
            orig_v1 = bb_r32(s, BB_DATA_ADDR(0x52cfcu)); /* _vplayer1 */
            bb_w32(s, BB_DATA_ADDR(0x52cfcu), g_active_bridge->slot_player_obj[ls]);
            swapped_v1 = 1;
        }
    }
    bb_push32(s, 0u);
    bb_fn__fgameupdate(s);
    if (swapped_v1) {
        bb_w32(s, BB_DATA_ADDR(0x52cfcu), orig_v1);
    }
    bb_world_update_world(g_hook_elapsed);
}

void bb_game_tick_hook(BBState *s, float elapsed) {
    g_hook_elapsed = elapsed;
    if (!g_active_bridge || !g_active_bridge->initialized) {
        bb_push32(s, 0u);
        bb_fn__fgameupdate(s);
        bb_world_update_world(elapsed);
        return;
    }

    int32_t keys[PLAT_PLAYER_KEY_COUNT] = {
        TR_DIK_UP, TR_DIK_RIGHT, TR_DIK_DOWN, TR_DIK_LEFT, TR_DIK_RCONTROL
    };
    /* _aplayerkey is Dim PlayerKey(1, 4) -> Blitz3D column-major layout:
     * index(player, action) = action * 2 + player. Read local keyboard bindings
     * from player 0 so every machine uses its own arrow/numpad/RCtrl keys. */
    uint32_t arr_data = bb_r32(s, BB_ADDR__aplayerkey + BB_ARR_OFF_DATA);
    if (arr_data != 0u) {
        for (int i = 0; i < PLAT_PLAYER_KEY_COUNT; ++i) {
            int32_t k = (int32_t)bb_r32(s, arr_data + ((uint32_t)i * 2u) * 4u);
            if (k > 0) keys[i] = k;
        }
    }
    int local_p = g_active_bridge->rb.cfg.local_player;
    RBInput local = rb_bridge_sample_local_input(local_p, keys);
    uint32_t t0 = bb_plat_monotonic_ms();
    (void)rb_bridge_tick(g_active_bridge, &local, t0);
    uint32_t t1 = bb_plat_monotonic_ms();
    if (g_rb_trace_enabled && (uint32_t)(t1 - t0) > 25u &&
        (uint32_t)(t1 - g_active_bridge->last_perf_log_ms) >= 1000u) {
        g_active_bridge->last_perf_log_ms = t1;
        fprintf(stderr, "[rb-perf] f=%d dt=%ums snap=%uKB rb=%u replay=%u net=%d\n",
                g_active_bridge->rb.current_frame,
                (unsigned)(t1 - t0),
                (unsigned)(g_active_bridge->rb.stats.bytes_per_snapshot / 1024u),
                (unsigned)g_active_bridge->rb.stats.rollbacks,
                (unsigned)g_active_bridge->rb.stats.replay_frames,
                g_active_bridge->net.state);
        fflush(stderr);
    }
}

typedef struct BridgeSnapHdr {
    uint32_t magic;
    uint32_t version;
    uint32_t sim_len;
    uint32_t world_len;
} BridgeSnapHdr;

size_t rb_bridge_save(const TRRollbackBridge *br, uint8_t *dst, size_t cap) {
    if (!br || !br->bb || !br->world || !dst) return 0u;
    if (cap < sizeof(BridgeSnapHdr)) return 0u;

    size_t off = sizeof(BridgeSnapHdr);
    size_t sim_n = bb_sim_save(br->bb, dst + off, cap - off);
    if (sim_n == 0u) return 0u;
    off += sim_n;

    size_t world_n;
    if (br->has_static_baseline) {
        world_n = bb_world_save_fast(br->world, dst + off, cap - off,
                                     br->base_br, br->base_sf, br->base_v,
                                     br->base_i, br->base_tr);
    } else {
        world_n = bb_world_save(br->world, dst + off, cap - off);
    }
    if (world_n == 0u && bb_world_snapshot_size(br->world) > 0u) return 0u;
    if (!br->has_static_baseline ||
        br->world->brush_hwm != br->base_br || br->world->surface_hwm != br->base_sf ||
        br->world->vert_hwm != br->base_v || br->world->idx_hwm != br->base_i ||
        br->world->terrain_hwm != br->base_tr) {
        TRRollbackBridge *mbr = (TRRollbackBridge *)br;
        mbr->base_br = br->world->brush_hwm;
        mbr->base_sf = br->world->surface_hwm;
        mbr->base_v  = br->world->vert_hwm;
        mbr->base_i  = br->world->idx_hwm;
        mbr->base_tr = br->world->terrain_hwm;
        mbr->has_static_baseline = 1;
    }
    off += world_n;

    BridgeSnapHdr hdr;
    hdr.magic     = TR_BRIDGE_SNAP_MAGIC;
    hdr.version   = TR_BRIDGE_SNAP_VERSION;
    hdr.sim_len   = (uint32_t)sim_n;
    hdr.world_len = (uint32_t)world_n;
    memcpy(dst, &hdr, sizeof(hdr));
    return off;
}

int rb_bridge_load(TRRollbackBridge *br, const uint8_t *src, size_t len) {
    if (!br || !br->bb || !br->world || !src) return 0;
    if (len < sizeof(BridgeSnapHdr)) return 0;

    BridgeSnapHdr hdr;
    memcpy(&hdr, src, sizeof(hdr));
    if (hdr.magic != TR_BRIDGE_SNAP_MAGIC || hdr.version != TR_BRIDGE_SNAP_VERSION) return 0;
    if (len < sizeof(BridgeSnapHdr) + (size_t)hdr.sim_len + (size_t)hdr.world_len) return 0;

    size_t off = sizeof(BridgeSnapHdr);
    if (!bb_sim_load(br->bb, src + off, hdr.sim_len)) return 0;
    off += hdr.sim_len;
    if (!bb_world_load_fast(br->world, src + off, hdr.world_len)) return 0;
    br->base_br = br->world->brush_hwm;
    br->base_sf = br->world->surface_hwm;
    br->base_v  = br->world->vert_hwm;
    br->base_i  = br->world->idx_hwm;
    br->base_tr = br->world->terrain_hwm;
    br->has_static_baseline = 1;
    return 1;
}

uint64_t rb_bridge_hash(const TRRollbackBridge *br) {
    if (!br || !br->bb || !br->world) return 0u;
    uint64_t hs = bb_sim_hash(br->bb);
    uint64_t hw = (uint64_t)bb_world_hash(br->world);
    /* Mix 64-bit FNV-1a sim hash with 32-bit FNV-1a world hash */
    uint64_t h = hs ^ (hw * 0x9E3779B97F4A7C15ULL + 0xBF58476D1CE4E5B9ULL);
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBULL;
    h ^= h >> 31;
    return h;
}

/* -------------------------------------------------------------------------- */
/* RBSession Callbacks                                                        */
/* -------------------------------------------------------------------------- */

static uint32_t fnv32_mix(uint32_t h, const void *data, size_t n) {
    const uint8_t *b = (const uint8_t *)data;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint32_t)b[i];
        h *= 16777619u;
    }
    return h;
}

static int is_descendant_of_cam(const BBWorld *w, int32_t ent_idx,
                                int32_t cam1, int32_t cam1_piv,
                                int32_t cam2, int32_t cam2_piv) {
    if (ent_idx == cam1 || ent_idx == cam1_piv || ent_idx == cam2 || ent_idx == cam2_piv) {
        return 1;
    }
    int32_t cur = w->entities[ent_idx].parent;
    for (int depth = 0; depth < 16 && cur > 0 && cur <= w->entity_hwm; ++depth) {
        if (cur == cam1 || cur == cam1_piv || cur == cam2 || cur == cam2_piv) {
            return 1;
        }
        if (!w->entities[cur].used) break;
        if (w->entities[cur].kind == BB_ENT_CAMERA) {
            return 1;
        }
        cur = w->entities[cur].parent;
    }
    return 0;
}

/* Canonical gameplay checksum: hashes RNG, virtual sim clock, and live entity
 * physics state while ignoring freed menu arena leftovers (str/obj/v/i HWMs)
 * and per-peer camera/HUD presentation hierarchies. */
static uint32_t cb_state_checksum(void *user) {
    const TRRollbackBridge *br = (const TRRollbackBridge *)user;
    if (!br || !br->bb || !br->world) return 0u;
    const BBState *s = br->bb;
    const BBWorld *w = br->world;
    int32_t cam1     = (int32_t)bb_r32(s, BB_DATA_ADDR(0x52c80u)); /* _vgamecamera */
    int32_t cam1_piv = (int32_t)bb_r32(s, BB_DATA_ADDR(0x52c84u)); /* _vgamecamerapivot */
    int32_t cam2     = (int32_t)bb_r32(s, BB_DATA_ADDR(0x52c88u)); /* _vgamecamera2 */
    int32_t cam2_piv = (int32_t)bb_r32(s, BB_DATA_ADDR(0x52c8cu)); /* _vgamecamerapivot2 */
    int32_t sky_ent  = (int32_t)bb_r32(s, BB_DATA_ADDR(0x52d64u)); /* _vworldsky (follows local cam) */
    int32_t hud_pu0  = 0;
    uint32_t gp_arr  = bb_r32(s, BB_DATA_ADDR(0x52c94u)); /* _agamepowerup */
    if (gp_arr && gp_arr + 4u <= s->mem_size) {
        uint32_t gp0 = bb_r32(s, gp_arr);
        if (gp0 && gp0 + 4u <= s->mem_size) {
            uint32_t gf = bb_r32(s, gp0);
            if (gf && gf + 0x48u <= s->mem_size) {
                uint32_t sp_ptr = bb_r32(s, gf + 0x44u);
                if (sp_ptr && sp_ptr + 4u <= s->mem_size) {
                    hud_pu0 = (int32_t)bb_r32(s, sp_ptr);
                }
            }
        }
    }
    uint32_t h = 2166136261u;
    h = fnv32_mix(h, &s->sim_rng_state, sizeof(s->sim_rng_state));
    h = fnv32_mix(h, &s->g_sim_time_ms, sizeof(s->g_sim_time_ms));
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        const BBEntity *e = &w->entities[i];
        if (!e->used) continue;
        /* Skip cameras, skybox (follows local cam), & camera-attached HUD hierarchies */
        if (e->kind == BB_ENT_CAMERA || i == sky_ent || (hud_pu0 > 0 && i == hud_pu0)) continue;
        if (is_descendant_of_cam(w, i, cam1, cam1_piv, cam2, cam2_piv)) continue;
        h = fnv32_mix(h, &i, sizeof(i));
        h = fnv32_mix(h, &e->visible, sizeof(e->visible));
        h = fnv32_mix(h, &e->kind, sizeof(e->kind));
        h = fnv32_mix(h, &e->parent, sizeof(e->parent));
        h = fnv32_mix(h, &e->pos, sizeof(e->pos));
        h = fnv32_mix(h, &e->rot, sizeof(e->rot));
        h = fnv32_mix(h, &e->scale, sizeof(e->scale));
        h = fnv32_mix(h, &e->coll_type, sizeof(e->coll_type));
        h = fnv32_mix(h, &e->hit_count, sizeof(e->hit_count));
        h = fnv32_mix(h, &e->anim_time, sizeof(e->anim_time));
    }
    return h;
}

static uint32_t cb_state_checksum(void *user);

static void write_sync_trace_line(TRRollbackBridge *br, const BBState *s, int32_t f,
                                  const RBInput inputs[RB_MAX_PLAYERS], int is_replay) {
    FILE *fp = (FILE *)br->trace_fp;
    if (!fp) return;
    if (!is_replay) {
        if (f > 400 && f <= 3000 && (f % 5) != 0) return;
        if (f > 3000 && (f % 25) != 0) return;
    } else if (f > 600) {
        return;
    }

    uint32_t cd_timer = bb_r32(s, BB_DATA_ADDR(0x52ca4u));
    uint32_t game_ev  = bb_r32(s, BB_DATA_ADDR(0x52cacu));
    uint32_t up_timer = bb_r32(s, BB_DATA_ADDR(0x52dd8u));
    uint32_t cs = cb_state_checksum(br);
    fprintf(fp, "%sf=%05d t=%d rng=0x%08x cd=0x%x ev=%u upt=%u cs=0x%08x b=%02x,%02x st=%d,%d th=%d,%d rb=%u rep=%u",
            is_replay ? "[RB] " : "",
            f, s->g_sim_time_ms, (unsigned)s->sim_rng_state, (unsigned)cd_timer,
            (unsigned)game_ev, (unsigned)up_timer, (unsigned)cs,
            (unsigned)inputs[0].buttons, (unsigned)inputs[1].buttons,
            (int)inputs[0].steer, (int)inputs[1].steer,
            (int)inputs[0].throttle, (int)inputs[1].throttle,
            (unsigned)br->rb.stats.rollbacks, (unsigned)br->rb.stats.replay_frames);

    uint32_t sent = BB_DATA_ADDR(0x53510u) + BB_TYPE_OFF_USED; /* _tplayer */
    uint32_t cur  = bb_r32(s, sent + BB_OBJ_OFF_NEXT);
    int guard = 0;
    const BBWorld *w = br->world;
    while (cur && cur != sent && cur + 0x14u <= s->mem_size && guard++ < 16) {
        uint32_t flds = bb_r32(s, cur + BB_OBJ_OFF_FIELDS);
        if (flds && flds + 0x60u <= s->mem_size) {
            int32_t pnum = (int32_t)bb_r32(s, flds + 0x08u);
            int32_t ent  = (int32_t)bb_r32(s, flds + 0x10u);
            float vx = bb_rf32(s, flds + 0x50u);
            float vy = bb_rf32(s, flds + 0x54u);
            float vz = bb_rf32(s, flds + 0x58u);
            if (w && ent > 0 && ent <= w->entity_hwm && w->entities[ent].used) {
                const BBEntity *e = &w->entities[ent];
                fprintf(fp, " | P%d(e%d):pos=%.3f,%.3f,%.3f ry=%.2f v=%.4f,%.4f,%.4f hc=%d",
                        pnum, ent, e->pos.x, e->pos.y, e->pos.z, e->rot.y,
                        vx, vy, vz, e->hit_count);
            } else {
                fprintf(fp, " | P%d(e%d):v=%.4f,%.4f,%.4f", pnum, ent, vx, vy, vz);
            }
        }
        cur = bb_r32(s, cur + BB_OBJ_OFF_NEXT);
    }
    fputc('\n', fp);
    if (is_replay || f <= 260 || (f % 25) == 0) {
        fflush(fp);
    }
}

static size_t cb_save_state(void *user, uint8_t *dst, size_t cap) {
    return rb_bridge_save((const TRRollbackBridge *)user, dst, cap);
}

static int cb_load_state(void *user, const uint8_t *src, size_t len) {
    return rb_bridge_load((TRRollbackBridge *)user, src, len);
}

static void cb_step_frame(void *user, const RBInput inputs[RB_MAX_PLAYERS], int is_replay) {
    TRRollbackBridge *br = (TRRollbackBridge *)user;
    BBState *s = br->bb;

    uint8_t prev_sim   = s->in_sim_step;
    uint8_t prev_rep   = s->is_replay;

    if (br->net_open && br->rb.current_frame == 0 && !is_replay) {
        /* Guarantee both peers begin race simulation tick 0 from the exact
         * same virtual clock and match seed. */
        s->sim_rng_state = br->net.match_seed ? br->net.match_seed : s->sim_rng_state;
        s->g_sim_time_ms = s->sim_base_ms;
        s->sim_tick      = 0u;
        bb_w32(s, BB_DATA_ADDR(0x52ca4u), 0x7FFFFFFFu); /* _vgamestarttimer: lock to sim ticks */
        bb_w32(s, BB_DATA_ADDR(0x52ca8u), 0x7FFFFFFFu); /* _vgameendtimer: lock to sim ticks */
        bb_w32(s, BB_DATA_ADDR(0x52cacu), 0u);          /* _vgameevent: start at 0 on both peers */
        bb_w32(s, BB_DATA_ADDR(0x52dd8u), 0u);          /* _vupdatepositiontimer: deterministic player sort */
        bb_w32(s, BB_DATA_ADDR(0x52970u), (uint32_t)s->sim_base_ms); /* _valphatimer */
        bb_w32(s, BB_DATA_ADDR(0x52978u), (uint32_t)s->sim_base_ms); /* _valphagadgettimer */
        bb_w32(s, BB_DATA_ADDR(0x52c64u), (uint32_t)s->sim_base_ms); /* _vfadetimer */

        /* Assign deterministic online slot -> _tplayer mapping (identical on all peers).
         * Slots 0..num_players-1 get pnum = 1..num_players; remaining racers stay AI (pnum = 0). */
        br->saved_vplayer1 = bb_r32(s, BB_DATA_ADDR(0x52cfcu));
        memset(br->slot_player_obj, 0, sizeof(br->slot_player_obj));
        int mapped = 0;
        uint32_t sent = BB_DATA_ADDR(0x53510u) + BB_TYPE_OFF_USED; /* _tplayer */
        uint32_t cur  = bb_r32(s, sent + BB_OBJ_OFF_NEXT);
        int guard = 0;
        while (cur && cur != sent && cur + 0x14u <= s->mem_size &&
               mapped < br->rb.num_players && mapped < RB_MAX_PLAYERS && guard++ < 16) {
            uint32_t flds = bb_r32(s, cur + BB_OBJ_OFF_FIELDS);
            if (flds && flds + 0x10u <= s->mem_size) {
                br->slot_player_obj[mapped] = cur;
                bb_w32(s, flds + 0x08u, (uint32_t)(mapped + 1)); /* pnum = 1..np */
                mapped++;
            }
            cur = bb_r32(s, cur + BB_OBJ_OFF_NEXT);
        }
        br->slot_map_ready = (mapped > 0) ? 1 : 0;
        if (g_rb_trace_enabled) {
            fprintf(stderr, "[rb-slots] slot=%d np=%d mapped=%d v1=0x%08x\n",
                    br->rb.cfg.local_player, br->rb.num_players, mapped,
                    (unsigned)br->saved_vplayer1);
            fflush(stderr);
        }
        if (g_rb_trace_enabled) {
            fprintf(stderr,
                    "[rb-sync] start seed=0x%08x slot=%d np=%d game_port=%u sim=0x%016llx world=0x%08x ent=%d\n"
                    "[rb-dump] arenas data=%u obj=%u arr=%u str=%u heap=%u | world br=%d sf=%d v=%u i=%u tr=%d cp=%d dirty=%u\n",
                    (unsigned)s->sim_rng_state, br->rb.cfg.local_player,
                    br->rb.num_players, (unsigned)net_udp_get_local_port(&br->net),
                    (unsigned long long)bb_sim_hash(s),
                    (unsigned)bb_world_hash(br->world),
                    br->world->entity_hwm,
                    (unsigned)s->arena.data_used, (unsigned)s->arena.obj_used,
                    (unsigned)s->arena.arr_used, (unsigned)s->arena.str_used,
                    (unsigned)s->arena.heap_used,
                    br->world->brush_hwm, br->world->surface_hwm,
                    (unsigned)br->world->vert_hwm, (unsigned)br->world->idx_hwm,
                    br->world->terrain_hwm, br->world->coll_pair_count,
                    (unsigned)br->world->global_dirty_version);
            fflush(stderr);
        }
        if (g_rb_trace_enabled && !br->trace_fp && br->rb.num_players >= 2 && br->tick_fn == default_game_tick) {
            char tpath[128];
            FILE *fp = NULL;
            sprintf_s(tpath, sizeof(tpath), "sync_trace_slot%d.log", br->rb.cfg.local_player);
            if (fopen_s(&fp, tpath, "w") == 0 && fp) {
                br->trace_fp = fp;
                fprintf(fp, "# seed=0x%08x slot=%d np=%d use_eos=%d\n",
                        (unsigned)s->sim_rng_state, br->rb.cfg.local_player,
                        br->rb.num_players, br->use_eos);
                fflush(fp);
                fprintf(stderr, "[rb-trace] Writing player state trace to %s\n", tpath);
                fflush(stderr);
            }
        }
    }
    if (br->net_open) {
        /* Drive _fgamenew's 1-second countdown transitions deterministically using
         * s->sim_tick (NOT rb.current_frame), and gate each step on the expected
         * _vgameevent value so neither stalls nor rollback replays can ever advance
         * a countdown step early or twice. */
        int32_t f = (int32_t)s->sim_tick;
        uint32_t ev = bb_r32(s, BB_DATA_ADDR(0x52cacu));
        if (f <= 250) {
            if (!is_replay &&
                ((f == 50  && ev == 0u) ||
                 (f == 100 && ev == 1u) ||
                 (f == 150 && ev == 2u) ||
                 (f == 200 && ev == 3u) ||
                 (f == 250 && ev == 4u))) {
                bb_w32(s, BB_DATA_ADDR(0x52ca4u), 0u);
                if (f == 250 && ev == 4u) {
                    /* Explicitly hide startlight housing + bulbs so children don't linger */
                    uint32_t sc_arr = bb_r32(s, BB_DATA_ADDR(0x52cbcu)); /* _astartlightcube */
                    uint32_t sl_arr = bb_r32(s, BB_DATA_ADDR(0x52cccu)); /* _astartlight */
                    if (sc_arr) {
                        for (int k = 0; k <= 3; ++k) {
                            int32_t h = (int32_t)bb_r32(s, sc_arr + (uint32_t)k * 4u);
                            if (h > 0) bb_hide_entity(br->world, h);
                        }
                    }
                    if (sl_arr) {
                        for (int k = 0; k <= 2; ++k) {
                            int32_t h = (int32_t)bb_r32(s, sl_arr + (uint32_t)k * 4u);
                            if (h > 0) bb_hide_entity(br->world, h);
                        }
                    }
                }
                if (g_rb_trace_enabled) {
                    fprintf(stderr, "[rb-cd] slot=%d f=%d t=%d ev=%u rng=0x%08x\n",
                            br->rb.cfg.local_player, f, s->g_sim_time_ms,
                            (unsigned)ev, (unsigned)s->sim_rng_state);
                    fflush(stderr);
                }
            } else {
                bb_w32(s, BB_DATA_ADDR(0x52ca4u), 0x7FFFFFFFu);
            }
        }
    }
    s->in_sim_step = 1u;
    s->is_replay   = (uint8_t)(is_replay ? 1 : 0);
    s->g_sim_time_ms = s->sim_base_ms + (int32_t)(s->sim_tick * BB_SIM_TICK_MS);
    s->sim_tick += 1u;

    for (int p = 0; p < RB_MAX_PLAYERS; ++p) {
        br->last_inputs[p] = inputs[p];
    }
    uint32_t arr_data = bb_r32(s, BB_ADDR__aplayerkey + BB_ARR_OFF_DATA);
    for (int p = 0; p < 2; ++p) {
        if (arr_data != 0u) {
            int32_t pkeys[PLAT_PLAYER_KEY_COUNT];
            for (int a = 0; a < PLAT_PLAYER_KEY_COUNT; ++a) {
                pkeys[a] = (int32_t)bb_r32(s, arr_data + ((uint32_t)a * 2u + (uint32_t)p) * 4u);
            }
            /* Both _aplayerkey and plat_set_player_keys use {0=UP, 1=RIGHT, 2=DOWN, 3=LEFT, 4=FIRE}. */
            plat_set_player_keys(p, pkeys);
            if (g_rb_trace_enabled && br->net_open && br->rb.current_frame == 0 && !is_replay) {
                fprintf(stderr, "[rb-keys] slot=%d p=%d keys=[%d,%d,%d,%d,%d]\n",
                        br->rb.cfg.local_player, p,
                        pkeys[0], pkeys[1], pkeys[2], pkeys[3], pkeys[4]);
                fflush(stderr);
            }
        }
        s->inputs[p].buttons  = (uint8_t)(inputs[p].buttons & 0xFFu);
        s->inputs[p].steer    = inputs[p].steer;
        s->inputs[p].throttle = inputs[p].throttle;
        plat_set_input_override(p, 1, inputs[p].buttons, inputs[p].steer, inputs[p].throttle);
    }

    /* Route P1/P2 strictly through per-player KeyDown(PlayerKey[p,*]) during
     * rollback simulation so shared default joy_port=0 never leaks P0 to P1. */
    uint32_t ctrl_data = bb_r32(s, BB_DATA_ADDR(0x52918u)); /* _aplayercontrol */
    if (ctrl_data != 0u) {
        bb_w32(s, ctrl_data + 0u, 0u);
        bb_w32(s, ctrl_data + 4u, 0u);
    }
    plat_set_override_joy_enabled(0);

    audio_set_suppressed(is_replay ? 1 : 0);
    gfx_set_replay(is_replay ? 1 : 0);

    int32_t trace_frame = (int32_t)s->sim_tick;
    if (br->tick_fn) {
        br->tick_fn(s, br->world, is_replay, br->tick_user);
    }

    if (br->net_open && br->trace_fp) {
        write_sync_trace_line(br, s, trace_frame, inputs, is_replay);
    }

    gfx_set_replay(0);
    audio_set_suppressed(0);
    plat_set_override_joy_enabled(1);
    plat_clear_input_overrides();

    s->in_sim_step = prev_sim;
    s->is_replay   = prev_rep;
}

/* -------------------------------------------------------------------------- */
/* Lifecycle & Tick                                                           */
/* -------------------------------------------------------------------------- */

size_t rb_bridge_recommended_cap(const BBState *bb, const BBWorld *world) {
    size_t sim_sz   = bb ? bb_sim_snapshot_size(bb) : 0u;
    size_t world_sz = world ? bb_world_snapshot_max_size() : 0u;
    size_t total    = TR_BRIDGE_SNAP_HDR_SZ + sim_sz + world_sz + (1u * 1024u * 1024u);
    if (total < TR_BRIDGE_DEFAULT_CAP) {
        total = TR_BRIDGE_DEFAULT_CAP;
    }
    /* Align up to 64 KB */
    total = (total + 0xFFFFu) & ~(size_t)0xFFFFu;
    return total;
}

int rb_bridge_init(TRRollbackBridge *br, BBState *bb, BBWorld *world,
                   const TRRollbackBridgeConfig *cfg) {
    if (!br || !bb || !world || !cfg) return 0;
    memset(br, 0, sizeof(*br));
    br->bb = bb;
    br->world = world;
    br->mode = cfg->mode;
    br->tick_fn = cfg->tick_fn ? cfg->tick_fn : default_game_tick;
    br->tick_user = cfg->tick_user;

    int np = (cfg->num_players > 0) ? cfg->num_players : 2;
    if (np < 1) np = 1;
    if (np > RB_MAX_PLAYERS) np = RB_MAX_PLAYERS;
    int local_slot = (cfg->mode == NET_MODE_JOIN)
        ? ((cfg->local_slot >= 1 && cfg->local_slot < np) ? cfg->local_slot : 1)
        : 0;

    size_t cap = cfg->max_state_size ? cfg->max_state_size : rb_bridge_recommended_cap(bb, world);
    RBConfig rbc;
    memset(&rbc, 0, sizeof(rbc));
    rbc.callbacks.user           = br;
    rbc.callbacks.save_state     = cb_save_state;
    rbc.callbacks.load_state     = cb_load_state;
    rbc.callbacks.step_frame     = cb_step_frame;
    rbc.callbacks.state_checksum = cb_state_checksum;
    rbc.max_state_size       = cap;
    rbc.num_players          = np;
    rbc.local_player         = local_slot;
    rbc.remote_player        = (cfg->mode == NET_MODE_OFFLINE || np > 2) ? -1 : (1 - local_slot);
    rbc.rollback_window      = cfg->rollback_window;
    rbc.input_delay          = cfg->input_delay;
    rbc.base_time_ms         = cfg->base_time_ms;

    if (rb_init(&br->rb, &rbc) != RB_OK) {
        return 0;
    }

    br->scratch_cap = cap;
    br->scratch = (uint8_t *)malloc(cap);
    if (!br->scratch) {
        rb_shutdown(&br->rb);
        return 0;
    }

    if (cfg->use_eos && eos_is_compiled_in()) {
        br->use_eos = 1;
        br->net.is_host = (cfg->mode == NET_MODE_HOST) ? 1 : 0;
        br->net.match_seed = cfg->seed ? cfg->seed : 0x1234u;
        br->net.state = NET_STATE_CONNECTED;
        br->net_open = 1;
        if (cfg->eos_peer_puid && cfg->eos_peer_puid[0]) {
            strncpy_s(br->eos_peer_puid, sizeof(br->eos_peer_puid), cfg->eos_peer_puid, _TRUNCATE);
        }
        br->eos_connected = 1;
    } else if (cfg->mode == NET_MODE_HOST || cfg->mode == NET_MODE_JOIN) {
        uint16_t bind_port = (cfg->mode == NET_MODE_HOST) ? cfg->port : 0u;
        int is_host = (cfg->mode == NET_MODE_HOST) ? 1 : 0;
        if (net_udp_open(&br->net, bind_port, is_host) != NET_OK) {
            free(br->scratch);
            br->scratch = NULL;
            rb_shutdown(&br->rb);
            return 0;
        }
        br->net.match_seed = cfg->seed;
        br->net_open = 1;
        if (cfg->mode == NET_MODE_JOIN && cfg->join_host && cfg->join_host[0]) {
            if (net_udp_set_peer(&br->net, cfg->join_host, cfg->port) != NET_OK) {
                net_udp_close(&br->net);
                br->net_open = 0;
                free(br->scratch);
                br->scratch = NULL;
                rb_shutdown(&br->rb);
                return 0;
            }
            net_udp_send_hello(&br->net, (uint8_t)br->rb.cfg.rollback_window, (uint8_t)br->rb.cfg.input_delay);
        }
    }

    bb->sim_base_ms = (int32_t)cfg->base_time_ms;
    bb->g_sim_time_ms = (int32_t)cfg->base_time_ms;
    bb->sim_rng_state = cfg->seed ? cfg->seed : 0x1234u;
    br->initialized = 1;
    return 1;
}

void rb_bridge_shutdown(TRRollbackBridge *br) {
    if (!br) return;
    if (br->trace_fp) {
        fclose((FILE *)br->trace_fp);
        br->trace_fp = NULL;
    }
    if (br->net_open) {
        net_udp_close(&br->net);
        br->net_open = 0;
    }
    if (br->initialized) {
        rb_shutdown(&br->rb);
        br->initialized = 0;
    }
    if (br->scratch) {
        free(br->scratch);
        br->scratch = NULL;
    }
    br->scratch_cap = 0u;
}

RBInput rb_bridge_sample_local_input(int player_idx, const int32_t keys[5]) {
    RBInput inp;
    memset(&inp, 0, sizeof(inp));
    if (keys) {
        if (bb_plat_key_down(keys[0])) inp.buttons |= RB_BTN_ACCEL;
        if (bb_plat_key_down(keys[1])) inp.buttons |= RB_BTN_RIGHT;
        if (bb_plat_key_down(keys[2])) inp.buttons |= RB_BTN_BRAKE;
        if (bb_plat_key_down(keys[3])) inp.buttons |= RB_BTN_LEFT;
        if (bb_plat_key_down(keys[4])) inp.buttons |= RB_BTN_WEAPON;
    }
    /* Optional XInput analog steering/throttle augmentation */
    float jx = plat_joy_x(player_idx);
    float jy = plat_joy_y(player_idx);
    int32_t steer = 0;
    if (inp.buttons & RB_BTN_LEFT)  steer -= 127;
    if (inp.buttons & RB_BTN_RIGHT) steer += 127;
    if (jx < -0.15f || jx > 0.15f)  steer = (int32_t)(jx * 127.0f);
    if (steer < -127) steer = -127;
    if (steer >  127) steer =  127;
    inp.steer = (int8_t)steer;

    int32_t thr = 0;
    if (inp.buttons & RB_BTN_ACCEL) thr += 127;
    if (inp.buttons & RB_BTN_BRAKE) thr -= 127;
    if (jy < -0.15f || jy > 0.15f)  thr = (int32_t)(-jy * 127.0f);
    if (thr < -127) thr = -127;
    if (thr >  127) thr =  127;
    inp.throttle = (int8_t)thr;
    return inp;
}

static void eos_bridge_pump(TRRollbackBridge *br, uint32_t now_ms, int do_tick) {
    char from_puid[64];
    uint8_t buf[NET_MAX_PACKET_SIZE];
    size_t len = 0;
    if (do_tick) {
        eos_tick();
    }
    while (eos_recv_packet(from_puid, sizeof(from_puid), buf, sizeof(buf), &len)) {
        NetPacket pkt;
        if (net_decode_packet(buf, len, &pkt) != NET_OK) continue;
        if (from_puid[0] && !br->eos_peer_puid[0]) {
            strncpy_s(br->eos_peer_puid, sizeof(br->eos_peer_puid), from_puid, _TRUNCATE);
        }
        if (pkt.type == NET_PKT_INPUT) {
            int remote_p = (br->rb.cfg.local_player == 0) ? 1 : 0;
            rb_update_player_frame(&br->rb, remote_p, pkt.body.input.current_frame,
                                   pkt.body.input.frame_advantage);
            for (uint8_t i = 0; i < pkt.body.input.count; ++i) {
                rb_add_player_input(&br->rb, remote_p,
                                    pkt.body.input.start_frame + (int32_t)i,
                                    pkt.body.input.inputs[i]);
            }
        } else if (pkt.type == NET_PKT_CHECKSUM) {
            int rc = rb_record_remote_checksum(&br->rb, pkt.body.checksum.frame,
                                               pkt.body.checksum.checksum);
            if (rc == RB_ERR_DESYNC && (uint32_t)(now_ms - br->last_perf_log_ms) >= 1000u) {
                br->last_perf_log_ms = now_ms;
                uint32_t local_cs = 0u;
                (void)rb_get_confirmed_checksum(&br->rb, pkt.body.checksum.frame, &local_cs);
                fprintf(stderr,
                        "[rb-DESYNC] (EOS) f=%d cf=%d conf=%d rb=%u desyncs=%u local=0x%08x remote=0x%08x\n",
                        br->rb.current_frame, pkt.body.checksum.frame,
                        br->rb.confirmed_frame,
                        br->rb.stats.rollbacks, br->rb.stats.desyncs,
                        (unsigned)local_cs, (unsigned)pkt.body.checksum.checksum);
                fflush(stderr);
            }
        }
    }
}

static void eos_bridge_send_inputs(TRRollbackBridge *br, int32_t latest_frame) {
    if (!br->eos_peer_puid[0]) {
        char members[NET_MAX_PLAYERS][64];
        int n = eos_get_lobby_members(members, NET_MAX_PLAYERS);
        const char *me = eos_get_local_puid();
        for (int i = 0; i < n; ++i) {
            if (me[0] && strcmp(members[i], me) != 0) {
                strncpy_s(br->eos_peer_puid, sizeof(br->eos_peer_puid), members[i], _TRUNCATE);
                break;
            }
        }
    }
    if (!br->eos_peer_puid[0]) return;
    RBInput buf[RB_REDUNDANT_INPUTS];
    int32_t start = 0;
    int count = 0;
    if (rb_get_local_input_range(&br->rb, latest_frame, RB_REDUNDANT_INPUTS,
                                 &start, buf, &count) != RB_OK || count <= 0) {
        return;
    }

    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_INPUT;
    pkt.body.input.seq = ++br->net.tx_seq;
    pkt.body.input.current_frame = br->rb.current_frame;
    pkt.body.input.start_frame = start;
    pkt.body.input.frame_advantage = rb_get_frame_advantage(&br->rb);
    pkt.body.input.player_slot = (uint8_t)br->rb.cfg.local_player;
    pkt.body.input.count = (uint8_t)count;
    for (int i = 0; i < count; ++i) pkt.body.input.inputs[i] = buf[i];

    uint8_t wire[NET_MAX_PACKET_SIZE];
    size_t wlen = net_encode_packet(&pkt, wire, sizeof(wire));
    if (wlen > 0) eos_send_packet(br->eos_peer_puid, wire, wlen, 0);
}

static void eos_bridge_send_checksum(TRRollbackBridge *br, int32_t frame, uint32_t cs) {
    if (!br->eos_peer_puid[0]) return;
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_CHECKSUM;
    pkt.body.checksum.frame = frame;
    pkt.body.checksum.checksum = cs;
    uint8_t wire[NET_MAX_PACKET_SIZE];
    size_t wlen = net_encode_packet(&pkt, wire, sizeof(wire));
    if (wlen > 0) eos_send_packet(br->eos_peer_puid, wire, wlen, 0);
}

int rb_bridge_tick(TRRollbackBridge *br, const RBInput *local_input, uint32_t now_ms) {
    if (!br || !br->initialized || !local_input) return RB_ERR_INVALID_ARG;

    if (br->use_eos) {
        static uint32_t s_last_eos_resend_ms = 0u;
        uint32_t t_a = bb_plat_monotonic_ms();
        eos_bridge_pump(br, now_ms, 1);
        uint32_t t_b = bb_plat_monotonic_ms();
        if (rb_recommended_stall_frames(&br->rb) > 0) {
            /* Never let _fgamenew observe _vgamestarttimer == 0 while stalled! */
            if (br->bb && (int32_t)br->bb->sim_tick < 250) {
                bb_w32(br->bb, BB_DATA_ADDR(0x52ca4u), 0x7FFFFFFFu);
            }
            if (g_rb_trace_enabled && (uint32_t)(now_ms - br->last_perf_log_ms) >= 1000u) {
                br->last_perf_log_ms = now_ms;
                fprintf(stderr, "[eos-rb] waiting f=%d conf=%d peer=%s b=[0x%02x,0x%02x]\n",
                        br->rb.current_frame, br->rb.confirmed_frame,
                        br->eos_peer_puid[0] ? br->eos_peer_puid : "(none)",
                        (unsigned)br->last_inputs[0].buttons,
                        (unsigned)br->last_inputs[1].buttons);
                fflush(stderr);
            }
            if (br->rb.last_local_submitted >= 0 &&
                (uint32_t)(now_ms - s_last_eos_resend_ms) >= 40u) {
                s_last_eos_resend_ms = now_ms;
                eos_bridge_send_inputs(br, br->rb.last_local_submitted);
            }
            return 1;
        }
        int rc = rb_add_local_input(&br->rb, *local_input);
        if (rc != RB_OK) return rc;
        eos_bridge_send_inputs(br, br->rb.last_local_submitted);
        uint32_t t_c = bb_plat_monotonic_ms();
        uint32_t prev_rb = br->rb.stats.rollbacks;
        uint32_t prev_rep = br->rb.stats.replay_frames;
        rc = rb_step(&br->rb);
        uint32_t t_d = bb_plat_monotonic_ms();
        if (rc == RB_OK && br->rb.confirmed_frame >= br->last_checksum_frame_sent + 10) {
            uint32_t cs = 0u;
            if (rb_get_confirmed_checksum(&br->rb, br->rb.confirmed_frame, &cs) == RB_OK) {
                eos_bridge_send_checksum(br, br->rb.confirmed_frame, cs);
                br->last_checksum_frame_sent = br->rb.confirmed_frame;
            }
        }
        if (g_rb_trace_enabled && rc == RB_OK && br->rb.current_frame > 0 && (br->rb.current_frame % 150) == 0) {
            fprintf(stderr, "[rb-sync] (EOS) f=%d conf=%d rb=%u rep=%u desyncs=%u rng=0x%08x b=[0x%02x,0x%02x]\n",
                    br->rb.current_frame, br->rb.confirmed_frame,
                    br->rb.stats.rollbacks, br->rb.stats.replay_frames,
                    br->rb.stats.desyncs, (unsigned)br->bb->sim_rng_state,
                    (unsigned)br->last_inputs[0].buttons,
                    (unsigned)br->last_inputs[1].buttons);
            fflush(stderr);
        }
        eos_bridge_pump(br, now_ms, 0);
        uint32_t t_e = bb_plat_monotonic_ms();
        if (g_rb_trace_enabled && (uint32_t)(t_e - t_a) >= 20u) {
            fprintf(stderr, "[rb-hitch] f=%d tot=%ums pump1=%ums send=%ums step=%ums pump2=%ums rb+%u rep+%u snap=%uKB\n",
                    br->rb.current_frame,
                    (unsigned)(t_e - t_a), (unsigned)(t_b - t_a), (unsigned)(t_c - t_b),
                    (unsigned)(t_d - t_c), (unsigned)(t_e - t_d),
                    (unsigned)(br->rb.stats.rollbacks - prev_rb),
                    (unsigned)(br->rb.stats.replay_frames - prev_rep),
                    (unsigned)(br->rb.stats.bytes_per_snapshot / 1024u));
            fflush(stderr);
        }
        return rc;
    }

    if (br->net_open) {
        int desync = 0;
        net_udp_pump_session(&br->net, &br->rb, now_ms, &desync);
        if (desync && (uint32_t)(now_ms - br->last_perf_log_ms) >= 1000u) {
            br->last_perf_log_ms = now_ms;
            fprintf(stderr,
                    "[rb-DESYNC] f=%d conf=%d rb=%u desyncs=%u sim=0x%016llx world=0x%08x rng=0x%08x t=%d ent=%d snap=%uB\n",
                    br->rb.current_frame, br->rb.confirmed_frame,
                    br->rb.stats.rollbacks, br->rb.stats.desyncs,
                    (unsigned long long)bb_sim_hash(br->bb),
                    (unsigned)bb_world_hash(br->world),
                    (unsigned)br->bb->sim_rng_state,
                    br->bb->g_sim_time_ms,
                    br->world->entity_hwm,
                    br->rb.stats.bytes_per_snapshot);
            fflush(stderr);
        }
        if (br->net.state != NET_STATE_CONNECTED) {
            return 1; /* waiting for peer handshake */
        }
        if (rb_recommended_stall_frames(&br->rb) > 0) {
            return 1;
        }
    }

    int rc = rb_add_local_input(&br->rb, *local_input);
    if (rc != RB_OK) return rc;
    if (br->net_open) {
        if (br->net.is_host && br->rb.num_players > 2) {
            net_udp_send_frame_bundle(&br->net, &br->rb, br->rb.last_local_submitted);
        } else {
            net_udp_send_inputs(&br->net, &br->rb, br->rb.last_local_submitted);
        }
    }
    rc = rb_step(&br->rb);
    if (rc == RB_OK && br->net_open) {
        int desync = 0;
        if (br->rb.confirmed_frame > br->net.last_sent_checksum_frame &&
            br->rb.confirmed_frame >= br->last_checksum_frame_sent + 10) {
            uint32_t cs = 0u;
            if (rb_get_confirmed_checksum(&br->rb, br->rb.confirmed_frame, &cs) == RB_OK) {
                net_udp_send_checksum(&br->net, br->rb.confirmed_frame, cs);
                br->last_checksum_frame_sent = br->rb.confirmed_frame;
            }
        }
        net_udp_pump_session(&br->net, &br->rb, now_ms, &desync);
        if (desync && (uint32_t)(now_ms - br->last_perf_log_ms) >= 1000u) {
            br->last_perf_log_ms = now_ms;
            fprintf(stderr,
                    "[rb-DESYNC] f=%d conf=%d rb=%u desyncs=%u sim=0x%016llx world=0x%08x rng=0x%08x t=%d ent=%d snap=%uB\n",
                    br->rb.current_frame, br->rb.confirmed_frame,
                    br->rb.stats.rollbacks, br->rb.stats.desyncs,
                    (unsigned long long)bb_sim_hash(br->bb),
                    (unsigned)bb_world_hash(br->world),
                    (unsigned)br->bb->sim_rng_state,
                    br->bb->g_sim_time_ms,
                    br->world->entity_hwm,
                    br->rb.stats.bytes_per_snapshot);
            fflush(stderr);
        } else if (g_rb_trace_enabled && br->rb.current_frame > 0 && (br->rb.current_frame % 150) == 0) {
            uint32_t eh = 2166136261u;
            for (int32_t i = 1; i <= br->world->entity_hwm; ++i) {
                const BBEntity *e = &br->world->entities[i];
                if (!e->used) continue;
                const uint8_t *bp = (const uint8_t *)&e->pos;
                for (size_t k = 0; k < sizeof(e->pos); ++k) { eh ^= bp[k]; eh *= 16777619u; }
                eh ^= (uint32_t)e->visible; eh *= 16777619u;
            }
            fprintf(stderr,
                    "[rb-sync] f=%d conf=%d rb=%u rep=%u ent=%d ent_hash=%08x rng=0x%08x rtt=%.1fms\n",
                    br->rb.current_frame, br->rb.confirmed_frame,
                    br->rb.stats.rollbacks, br->rb.stats.replay_frames,
                    br->world->entity_hwm, eh,
                    (unsigned)br->bb->sim_rng_state,
                    br->net.rtt_ms);
            fflush(stderr);
        }
    }
    return rc;
}

/* -------------------------------------------------------------------------- */
/* Integrated Self-Test (--selftest-rollback)                                 */
/* -------------------------------------------------------------------------- */

static void selftest_sim_tick(BBState *s, BBWorld *w, int is_replay, void *user) {
    (void)is_replay;
    int32_t *ents = (int32_t *)user;
    /* Exercise BBState data/RNG/clock + BBWorld entity transforms + collision */
    for (int p = 0; p < 2; ++p) {
        int32_t e = ents[p];
        float steer = (float)s->inputs[p].steer / 127.0f;
        float thr   = (float)s->inputs[p].throttle / 127.0f;
        float jitter = bb_math_rnd(s, -0.01f, 0.01f);
        bb_turn_entity(w, e, 0.0f, steer * 3.5f + jitter, 0.0f, 0);
        bb_move_entity(w, e, 0.0f, 0.0f, thr * 0.6f);
        /* Store checksum-relevant integer counter in BB_DATA_BASE */
        uint32_t addr = BB_DATA_BASE + 0x20u + (uint32_t)p * 4u;
        int32_t acc = (int32_t)bb_r32(s, addr);
        acc += (int32_t)(s->inputs[p].buttons) + (int32_t)bb_millisecs(s) % 7;
        bb_w32(s, addr, (uint32_t)acc);
    }
    bb_capture_world(w);
    bb_update_world(w, 1.0f);
}

static RBInput gen_test_input(int p, int frame) {
    RBInput inp;
    memset(&inp, 0, sizeof(inp));
    int ph = (frame + p * 17) % 40;
    inp.buttons = RB_BTN_ACCEL;
    inp.throttle = 127;
    if (ph < 12) { inp.buttons |= RB_BTN_LEFT;  inp.steer = -100; }
    else if (ph < 24) { inp.buttons |= RB_BTN_RIGHT; inp.steer = 100; }
    else if (ph < 30) { inp.buttons = RB_BTN_BRAKE; inp.throttle = -80; }
    if ((frame + p * 5) % 19 == 0) inp.buttons |= RB_BTN_WEAPON;
    return inp;
}

static void setup_test_entities(BBWorld *w, int32_t ents[2]) {
    bb_world_reset(w);
    ents[0] = bb_create_pivot(w, 0);
    ents[1] = bb_create_pivot(w, 0);
    bb_position_entity(w, ents[0], -4.0f, 0.0f, 0.0f, 0);
    bb_position_entity(w, ents[1],  4.0f, 0.0f, 0.0f, 0);
    bb_capture_world(w);
}

int rb_bridge_selftest(void) {
    int fails = 0;
    printf("[selftest] Starting integrated BBState + BBWorld rollback self-test...\n");

    BBState s1, s2;
    if (!bb_state_init(&s1, BB_MEM_SIZE) || !bb_state_init(&s2, BB_MEM_SIZE)) {
        fprintf(stderr, "[selftest] FAIL: bb_state_init\n");
        return 1;
    }
    BBWorld *w1 = bb_world_create();
    BBWorld *w2 = bb_world_create();
    if (!w1 || !w2) {
        fprintf(stderr, "[selftest] FAIL: bb_world_create\n");
        bb_state_destroy(&s1);
        bb_state_destroy(&s2);
        return 1;
    }

    int32_t e1[2] = {0, 0}, e2[2] = {0, 0};
    setup_test_entities(w1, e1);
    setup_test_entities(w2, e2);

    /* 1. Ground-truth 2P run (120 frames @ 50 Hz, zero-delay remote inputs) */
    TRRollbackBridgeConfig c1;
    memset(&c1, 0, sizeof(c1));
    c1.mode = NET_MODE_OFFLINE;
    c1.rollback_window = 8;
    c1.input_delay = 0;
    c1.seed = 0x1337u;
    c1.tick_fn = selftest_sim_tick;
    c1.tick_user = e1;

    TRRollbackBridge br1;
    if (!rb_bridge_init(&br1, &s1, w1, &c1)) {
        fprintf(stderr, "[selftest] FAIL: rb_bridge_init offline\n");
        return 1;
    }
    /* Re-init RBSession as a real 2P session (local=0, remote=1) for ground truth. */
    {
        RBConfig rbc = br1.rb.cfg;
        rb_shutdown(&br1.rb);
        rbc.local_player = 0;
        rbc.remote_player = 1;
        rbc.input_delay = 0;
        rbc.rollback_window = 8;
        if (rb_init(&br1.rb, &rbc) != RB_OK) {
            fprintf(stderr, "[selftest] FAIL: rb_init truth 2P\n");
            return 1;
        }
    }

    /* Snapshot save/mutate/load/hash roundtrip */
    size_t sz0 = rb_bridge_save(&br1, br1.scratch, br1.scratch_cap);
    uint64_t h0 = rb_bridge_hash(&br1);
    s1.sim_tick = 77u;
    bb_position_entity(w1, e1[0], 99.0f, 88.0f, 77.0f, 0);
    if (rb_bridge_hash(&br1) == h0) {
        fprintf(stderr, "[selftest] FAIL: hash did not change after mutation\n");
        fails++;
    }
    if (!rb_bridge_load(&br1, br1.scratch, sz0) || rb_bridge_hash(&br1) != h0) {
        fprintf(stderr, "[selftest] FAIL: composite snapshot restore mismatch\n");
        fails++;
    } else {
        printf("[selftest] PASS: composite save/load/hash (size=%zu bytes, hash=0x%016llx)\n",
               sz0, (unsigned long long)h0);
    }

    const int N = 120;
    for (int f = 0; f < N; ++f) {
        RBInput i0 = gen_test_input(0, f);
        RBInput i1 = gen_test_input(1, f);
        rb_add_local_input_for_frame(&br1.rb, f, i0);
        rb_add_remote_input(&br1.rb, f, i1);
        if (rb_step(&br1.rb) != RB_OK) {
            fprintf(stderr, "[selftest] FAIL: ground-truth step %d\n", f);
            fails++;
            break;
        }
    }
    uint64_t truth_hash = rb_bridge_hash(&br1);
    rb_bridge_shutdown(&br1);

    /* 2. Forced rollback recovery run (remote inputs delayed by 4 frames!) */
    bb_runtime_reset(&s2);
    memset(s2.mem + BB_DATA_BASE, 0, BB_MODULE_DATA_SIZE);
    s2.sim_rng_state = 0x1337u;
    setup_test_entities(w2, e2);

    TRRollbackBridgeConfig c2;
    memset(&c2, 0, sizeof(c2));
    c2.mode = NET_MODE_OFFLINE;
    c2.rollback_window = 8;
    c2.input_delay = 0;
    c2.seed = 0x1337u;
    c2.tick_fn = selftest_sim_tick;
    c2.tick_user = e2;

    TRRollbackBridge br2;
    if (!rb_bridge_init(&br2, &s2, w2, &c2)) {
        fprintf(stderr, "[selftest] FAIL: rb_bridge_init rollback\n");
        return 1;
    }
    {
        RBConfig rbc = br2.rb.cfg;
        rb_shutdown(&br2.rb);
        rbc.local_player = 0;
        rbc.remote_player = 1;
        rbc.input_delay = 0;
        rbc.rollback_window = 8;
        if (rb_init(&br2.rb, &rbc) != RB_OK) {
            fprintf(stderr, "[selftest] FAIL: rb_init rollback 2P\n");
            return 1;
        }
    }
    for (int f = 0; f < N; ++f) {
        rb_add_local_input_for_frame(&br2.rb, f, gen_test_input(0, f));
        if (f >= 4) {
            rb_add_remote_input(&br2.rb, f - 4, gen_test_input(1, f - 4));
        }
        if (rb_step(&br2.rb) != RB_OK) {
            fprintf(stderr, "[selftest] FAIL: rollback step %d\n", f);
            fails++;
            break;
        }
    }
    for (int f = N - 4; f < N; ++f) {
        rb_add_remote_input(&br2.rb, f, gen_test_input(1, f));
    }
    rb_flush_rollbacks(&br2.rb);
    uint64_t rb_hash = rb_bridge_hash(&br2);
    if (rb_hash != truth_hash) {
        fprintf(stderr, "[selftest] FAIL: forced rollback hash mismatch (got 0x%016llx, want 0x%016llx)\n",
                (unsigned long long)rb_hash, (unsigned long long)truth_hash);
        fails++;
    } else {
        printf("[selftest] PASS: forced rollback recovery (rollbacks=%u, replays=%u, hash=0x%016llx)\n",
               br2.rb.stats.rollbacks, br2.rb.stats.replay_frames, (unsigned long long)rb_hash);
    }
    rb_bridge_shutdown(&br2);

    /* 3. Real localhost UDP loopback test between two TRRollbackBridge peers */
    bb_runtime_reset(&s1); bb_runtime_reset(&s2);
    memset(s1.mem + BB_DATA_BASE, 0, BB_MODULE_DATA_SIZE);
    memset(s2.mem + BB_DATA_BASE, 0, BB_MODULE_DATA_SIZE);
    s1.sim_rng_state = 0x4242u; s2.sim_rng_state = 0x4242u;
    setup_test_entities(w1, e1); setup_test_entities(w2, e2);

    TRRollbackBridge bh, bc;
    TRRollbackBridgeConfig ch, cc;
    memset(&ch, 0, sizeof(ch));
    ch.mode = NET_MODE_HOST; ch.port = 0; ch.rollback_window = 8; ch.input_delay = 2;
    ch.seed = 0x4242u; ch.tick_fn = selftest_sim_tick; ch.tick_user = e1;
    if (!rb_bridge_init(&bh, &s1, w1, &ch)) {
        fprintf(stderr, "[selftest] FAIL: host UDP open\n");
        fails++;
    } else {
        memset(&cc, 0, sizeof(cc));
        cc.mode = NET_MODE_JOIN; cc.port = bh.net.local_port; cc.join_host = "127.0.0.1";
        cc.rollback_window = 8; cc.input_delay = 2; cc.seed = 0x4242u;
        cc.tick_fn = selftest_sim_tick; cc.tick_user = e2;
        if (!rb_bridge_init(&bc, &s2, w2, &cc)) {
            fprintf(stderr, "[selftest] FAIL: client UDP open\n");
            rb_bridge_shutdown(&bh);
            fails++;
        } else {
            uint32_t t = 1000u;
            int desync_h = 0, desync_c = 0;
            for (int iter = 0; iter < 50 && (bh.net.state != NET_STATE_CONNECTED || bc.net.state != NET_STATE_CONNECTED); ++iter) {
                net_udp_pump_session(&bh.net, &bh.rb, t, &desync_h);
                net_udp_pump_session(&bc.net, &bc.rb, t, &desync_c);
                t += 5u;
            }
            if (bh.net.state != NET_STATE_CONNECTED || bc.net.state != NET_STATE_CONNECTED) {
                fprintf(stderr, "[selftest] FAIL: UDP handshake did not connect\n");
                fails++;
            } else {
                const int M = 80;
                int f = 0;
                for (int iter = 0; iter < M * 4 && f < M; ++iter) {
                    net_udp_pump_session(&bh.net, &bh.rb, t, &desync_h);
                    net_udp_pump_session(&bc.net, &bc.rb, t, &desync_c);
                    if (rb_can_advance(&bh.rb) && rb_can_advance(&bc.rb)) {
                        RBInput hi = gen_test_input(0, f);
                        RBInput ci = gen_test_input(1, f);
                        rb_add_local_input(&bh.rb, hi);
                        rb_add_local_input(&bc.rb, ci);
                        net_udp_send_inputs(&bh.net, &bh.rb, bh.rb.last_local_submitted);
                        net_udp_send_inputs(&bc.net, &bc.rb, bc.rb.last_local_submitted);
                        rb_step(&bh.rb);
                        rb_step(&bc.rb);
                        if (bh.rb.confirmed_frame > bh.net.last_sent_checksum_frame) {
                            uint32_t cs = 0u;
                            if (rb_get_confirmed_checksum(&bh.rb, bh.rb.confirmed_frame, &cs) == RB_OK) {
                                net_udp_send_checksum(&bh.net, bh.rb.confirmed_frame, cs);
                            }
                        }
                        if (bc.rb.confirmed_frame > bc.net.last_sent_checksum_frame) {
                            uint32_t cs = 0u;
                            if (rb_get_confirmed_checksum(&bc.rb, bc.rb.confirmed_frame, &cs) == RB_OK) {
                                net_udp_send_checksum(&bc.net, bc.rb.confirmed_frame, cs);
                            }
                        }
                        f++;
                    }
                    net_udp_pump_session(&bh.net, &bh.rb, t, &desync_h);
                    net_udp_pump_session(&bc.net, &bc.rb, t, &desync_c);
                    t += 20u;
                }
                for (int iter = 0; iter < 32; ++iter) {
                    net_udp_send_inputs(&bh.net, &bh.rb, bh.rb.last_local_submitted);
                    net_udp_send_inputs(&bc.net, &bc.rb, bc.rb.last_local_submitted);
                    net_udp_pump_session(&bh.net, &bh.rb, t, &desync_h);
                    net_udp_pump_session(&bc.net, &bc.rb, t, &desync_c);
                    rb_flush_rollbacks(&bh.rb);
                    rb_flush_rollbacks(&bc.rb);
                    t += 20u;
                }
                uint64_t hh = rb_bridge_hash(&bh);
                uint64_t hc = rb_bridge_hash(&bc);
                if (hh != hc || bh.rb.stats.desyncs != 0 || bc.rb.stats.desyncs != 0) {
                    fprintf(stderr, "[selftest] FAIL: UDP loopback mismatch (host=0x%016llx cli=0x%016llx desync=%u/%u) frames=%d/%d conf=%d/%d h_contig=[%d,%d] c_contig=[%d,%d] h_rx=%u/%u c_rx=%u/%u\n",
                            (unsigned long long)hh, (unsigned long long)hc,
                            bh.rb.stats.desyncs, bc.rb.stats.desyncs,
                            bh.rb.current_frame, bc.rb.current_frame,
                            bh.rb.confirmed_frame, bc.rb.confirmed_frame,
                            bh.rb.player_contiguous_frame[0], bh.rb.player_contiguous_frame[1],
                            bc.rb.player_contiguous_frame[0], bc.rb.player_contiguous_frame[1],
                            bh.net.packets_recv, bh.net.packets_dropped_bad,
                            bc.net.packets_recv, bc.net.packets_dropped_bad);
                    fails++;
                } else {
                    printf("[selftest] PASS: UDP loopback 80 frames (host_rb=%u cli_rb=%u hash=0x%016llx)\n",
                           bh.rb.stats.rollbacks, bc.rb.stats.rollbacks, (unsigned long long)hh);
                }
            }
            rb_bridge_shutdown(&bc);
        }
        rb_bridge_shutdown(&bh);
    }

    bb_world_destroy(w1);
    bb_world_destroy(w2);
    bb_state_destroy(&s1);
    bb_state_destroy(&s2);

    /* 4. 8-player host-relay LAN loopback test (lobby join -> ready -> MATCH_START -> 64 frames + loss) */
    {
        enum { NP8 = 8, FRAMES8 = 64 };
        BBState ss[NP8];
        BBWorld *ww[NP8];
        int32_t ee[NP8][2];
        TRRollbackBridge brs[NP8];
        memset(brs, 0, sizeof(brs));
        memset(ww, 0, sizeof(ww));
        memset(ss, 0, sizeof(ss));

        int ok_alloc = 1;
        for (int p = 0; p < NP8; ++p) {
            if (!bb_state_init(&ss[p], BB_MEM_SIZE) || !(ww[p] = bb_world_create())) {
                ok_alloc = 0;
                break;
            }
            setup_test_entities(ww[p], ee[p]);
            ss[p].sim_rng_state = 0x8080u;
        }
        if (!ok_alloc) {
            fprintf(stderr, "[selftest] FAIL: 8P allocation failed\n");
            fails++;
        } else {
            TRRollbackBridgeConfig cfg8;
            memset(&cfg8, 0, sizeof(cfg8));
            cfg8.mode = NET_MODE_HOST;
            cfg8.port = 0;
            cfg8.num_players = NP8;
            cfg8.local_slot = 0;
            cfg8.rollback_window = 8;
            cfg8.input_delay = 2;
            cfg8.max_state_size = 1024u * 1024u;
            cfg8.seed = 0x8080u;
            cfg8.tick_fn = selftest_sim_tick;
            cfg8.tick_user = ee[0];

            if (!rb_bridge_init(&brs[0], &ss[0], ww[0], &cfg8)) {
                fprintf(stderr, "[selftest] FAIL: 8P host init\n");
                fails++;
            } else {
                net_udp_configure_lobby(&brs[0].net, "SelfTest LAN", "Host", NP8, 2);
                uint16_t hport = net_udp_get_local_port(&brs[0].net);
                int clients_ok = 1;
                for (int p = 1; p < NP8; ++p) {
                    TRRollbackBridgeConfig ccfg = cfg8;
                    ccfg.mode = NET_MODE_JOIN;
                    ccfg.port = hport;
                    ccfg.join_host = "127.0.0.1";
                    ccfg.local_slot = p;
                    ccfg.tick_user = ee[p];
                    if (!rb_bridge_init(&brs[p], &ss[p], ww[p], &ccfg)) {
                        clients_ok = 0;
                        break;
                    }
                    char nm[32];
                    sprintf_s(nm, sizeof(nm), "P%d", p);
                    net_udp_send_lobby_join(&brs[p].net, nm);
                }

                if (!clients_ok) {
                    fprintf(stderr, "[selftest] FAIL: 8P client init\n");
                    fails++;
                } else {
                    uint32_t t = 5000u;
                    int d = 0;
                    for (int it = 0; it < 40; ++it) {
                        int ready_cnt = 1;
                        for (int p = 0; p < NP8; ++p) {
                            net_udp_pump_session(&brs[p].net, NULL, t, &d);
                            if (p >= 1 && brs[p].net.state == NET_STATE_LOBBY) ready_cnt++;
                        }
                        if (net_udp_active_peer_count(&brs[0].net) == NP8 && ready_cnt == NP8) break;
                        t += 10u;
                    }
                    for (int p = 1; p < NP8; ++p) {
                        net_udp_send_lobby_ready(&brs[p].net, 1);
                    }
                    for (int it = 0; it < 20; ++it) {
                        int r = 1;
                        net_udp_pump_session(&brs[0].net, NULL, t, &d);
                        for (int p = 1; p < NP8; ++p) {
                            net_udp_pump_session(&brs[p].net, NULL, t, &d);
                            if (!brs[0].net.peers[p].ready) r = 0;
                        }
                        if (r) break;
                        t += 10u;
                    }
                    net_udp_send_match_start(&brs[0].net, 0x8080u, 2, 8, 2);
                    for (int it = 0; it < 20; ++it) {
                        int go = 1;
                        for (int p = 1; p < NP8; ++p) {
                            net_udp_pump_session(&brs[p].net, NULL, t, &d);
                            if (brs[p].net.state != NET_STATE_CONNECTED) go = 0;
                        }
                        if (go) break;
                        t += 10u;
                    }

                    /* Re-seat clients' local_player to match assigned_slot from MATCH_START */
                    int all_conn = (brs[0].net.state == NET_STATE_CONNECTED);
                    for (int p = 1; p < NP8; ++p) {
                        if (brs[p].net.state != NET_STATE_CONNECTED || brs[p].net.local_slot != p) {
                            all_conn = 0;
                        }
                    }
                    if (!all_conn) {
                        fprintf(stderr, "[selftest] FAIL: 8P lobby handshake failed (peers=%d)\n",
                                net_udp_active_peer_count(&brs[0].net));
                        fails++;
                    } else {
                        int dropped = 0;
                        for (int f = 0; f < FRAMES8; ++f) {
                            for (int g = 0; g < 10; ++g) {
                                int can_all = 1;
                                for (int p = 0; p < NP8; ++p) {
                                    net_udp_pump_session(&brs[p].net, &brs[p].rb, t, &d);
                                    if (!rb_can_advance(&brs[p].rb)) can_all = 0;
                                }
                                if (can_all) break;
                                for (int p = 1; p < NP8; ++p) {
                                    net_udp_send_inputs(&brs[p].net, &brs[p].rb, brs[p].rb.last_local_submitted);
                                }
                                net_udp_send_frame_bundle(&brs[0].net, &brs[0].rb, brs[0].rb.last_local_submitted);
                                t += 10u;
                            }
                            for (int p = 0; p < NP8; ++p) {
                                rb_add_local_input(&brs[p].rb, gen_test_input(p, f));
                            }
                            for (int p = 1; p < NP8; ++p) {
                                if (((f * 7 + p * 3) % 11) == 0) { dropped++; continue; }
                                net_udp_send_inputs(&brs[p].net, &brs[p].rb, brs[p].rb.last_local_submitted);
                            }
                            net_udp_pump_session(&brs[0].net, &brs[0].rb, t, &d);
                            if ((f % 9) == 0) {
                                dropped++;
                            } else {
                                net_udp_send_frame_bundle(&brs[0].net, &brs[0].rb, brs[0].rb.last_local_submitted);
                            }
                            for (int p = 0; p < NP8; ++p) {
                                if (p >= 1) net_udp_pump_session(&brs[p].net, &brs[p].rb, t, &d);
                                rb_step(&brs[p].rb);
                            }
                            t += 20u;
                        }
                        for (int it = 0; it < 20; ++it) {
                            for (int p = 1; p < NP8; ++p) {
                                net_udp_send_inputs(&brs[p].net, &brs[p].rb, brs[p].rb.last_local_submitted);
                            }
                            net_udp_pump_session(&brs[0].net, &brs[0].rb, t, &d);
                            net_udp_send_frame_bundle(&brs[0].net, &brs[0].rb, brs[0].rb.last_local_submitted);
                            for (int p = 0; p < NP8; ++p) {
                                net_udp_pump_session(&brs[p].net, &brs[p].rb, t, &d);
                                rb_flush_rollbacks(&brs[p].rb);
                            }
                            t += 10u;
                        }
                        uint64_t h_ref = rb_bridge_hash(&brs[0]);
                        int mismatch = 0;
                        for (int p = 1; p < NP8; ++p) {
                            if (rb_bridge_hash(&brs[p]) != h_ref || brs[p].rb.stats.desyncs != 0) {
                                mismatch = 1;
                            }
                        }
                        if (mismatch || brs[0].rb.stats.desyncs != 0) {
                            fprintf(stderr, "[selftest] FAIL: 8P host-relay hash mismatch (ref=0x%016llx)\n",
                                    (unsigned long long)h_ref);
                            fails++;
                        } else {
                            printf("[selftest] PASS: 8P host-relay LAN loopback (%d frames, dropped=%d, host_rb=%u, hash=0x%016llx)\n",
                                   FRAMES8, dropped, brs[0].rb.stats.rollbacks, (unsigned long long)h_ref);
                        }
                    }
                }
            }
        }
        for (int p = 0; p < NP8; ++p) {
            if (brs[p].initialized) rb_bridge_shutdown(&brs[p]);
            if (ww[p]) bb_world_destroy(ww[p]);
            if (ss[p].mem) bb_state_destroy(&ss[p]);
        }
    }

    printf("[selftest] Done (%d failures)\n", fails);
    return fails ? 1 : 0;
}
