#include "bb_rng.h"
#include "net_udp.h"
#include "rollback.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Minimal test harness macros                                                */
/* -------------------------------------------------------------------------- */

static int g_tests_run    = 0;
static int g_tests_failed = 0;

#define CHECK(cond, msg)                                                                \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));           \
            g_tests_failed++;                                                           \
            return 0;                                                                   \
        }                                                                               \
    } while (0)

#define RUN_TEST(fn)                                                                    \
    do {                                                                                \
        int ok_;                                                                        \
        g_tests_run++;                                                                  \
        ok_ = (fn)();                                                                   \
        if (ok_) {                                                                      \
            printf("PASS: %s\n", #fn);                                                  \
        } else {                                                                        \
            printf("FAIL: %s\n", #fn);                                                  \
        }                                                                               \
    } while (0)

/* -------------------------------------------------------------------------- */
/* Deterministic mock 8-player Tricycle Racers simulation                     */
/* -------------------------------------------------------------------------- */

typedef struct MockTrike {
    float    x;
    float    z;
    float    vx;
    float    vz;
    float    heading;
    int32_t  cooldown;
    int32_t  score;
} MockTrike;

typedef struct MockGameState {
    int32_t    tick;
    uint32_t   virtual_ms;
    int32_t    num_players;
    MockTrike  trikes[RB_MAX_PLAYERS];
    BBRngState rng;
} MockGameState;

typedef struct MockGameCtx {
    MockGameState state;
    uint32_t      replay_calls;
    uint32_t      live_calls;
} MockGameCtx;

static size_t mock_save_state(void *user, uint8_t *dst, size_t cap) {
    const MockGameCtx *ctx = (const MockGameCtx *)user;
    if (cap < sizeof(MockGameState)) {
        return 0;
    }
    memcpy(dst, &ctx->state, sizeof(MockGameState));
    return sizeof(MockGameState);
}

static int mock_load_state(void *user, const uint8_t *src, size_t len) {
    MockGameCtx *ctx = (MockGameCtx *)user;
    if (len != sizeof(MockGameState)) {
        return 0;
    }
    memcpy(&ctx->state, src, sizeof(MockGameState));
    return 1;
}

static void mock_step_frame(void *user, const RBInput inputs[RB_MAX_PLAYERS], int is_replay) {
    MockGameCtx *ctx = (MockGameCtx *)user;
    MockGameState *st = &ctx->state;
    int p;

    if (is_replay) {
        ctx->replay_calls++;
    } else {
        ctx->live_calls++;
    }

    bb_rng_bind(&st->rng);

    /* Simulate visual-only _ftreeupdate calling SeedRnd(tree\seed) mid-race. */
    bb_rng_select(BB_RNG_STREAM_FX);
    bb_seed_rnd(st->tick * 73 + 919);
    (void)bb_rnd(-1.0f, 1.0f);
    (void)bb_rand(0, 100);

    bb_rng_select(BB_RNG_STREAM_SIM);

    for (p = 0; p < st->num_players; ++p) {
        MockTrike *t = &st->trikes[p];
        RBInput in = inputs[p];
        float steer = (float)in.steer / 127.0f;
        float accel = (float)in.throttle / 127.0f;

        if (in.buttons & RB_BTN_LEFT)  steer -= 0.75f;
        if (in.buttons & RB_BTN_RIGHT) steer += 0.75f;
        if (in.buttons & RB_BTN_ACCEL) accel += 1.0f;
        if (in.buttons & RB_BTN_BRAKE) accel -= 0.8f;

        t->heading += steer * 0.06f;
        t->vx = t->vx * 0.94f + cosf(t->heading) * accel * 0.45f;
        t->vz = t->vz * 0.94f + sinf(t->heading) * accel * 0.45f;
        t->x += t->vx;
        t->z += t->vz;

        if (t->cooldown > 0) {
            t->cooldown--;
        }
        if ((in.buttons & RB_BTN_WEAPON) && t->cooldown == 0) {
            float spread = bb_rnd(-0.25f, 0.25f);
            int32_t bonus = bb_rand(1, 5);
            t->heading += spread;
            t->score   += bonus;
            t->cooldown = 8;
        }
        if (in.buttons & RB_BTN_RESPAWN) {
            t->x *= 0.5f;
            t->z *= 0.5f;
            t->vx = 0.0f;
            t->vz = 0.0f;
        }
    }

    st->tick++;
    st->virtual_ms += RB_TICK_MS;
}

static void mock_init(MockGameCtx *ctx, int num_players, int32_t sim_seed, int32_t fx_seed) {
    int p;
    memset(ctx, 0, sizeof(*ctx));
    ctx->state.num_players = num_players;
    bb_rng_init(&ctx->state.rng, sim_seed, fx_seed);
    for (p = 0; p < num_players; ++p) {
        ctx->state.trikes[p].x = (float)(p * 4 - (num_players - 1) * 2);
    }
}

static void build_chaotic_inputs_n(RBInput traces[RB_MAX_PLAYERS][200], int num_players, int count) {
    BBRngStream gen;
    int p, i;
    bb_rng_stream_seed(&gen, 0x20261220);

    for (p = 0; p < num_players; ++p) {
        for (i = 0; i < count; ++i) {
            uint16_t b = 0;
            if (bb_rng_stream_rand(&gen, 0, 10) > 2)  b |= RB_BTN_ACCEL;
            if (bb_rng_stream_rand(&gen, 0, 10) > 7)  b |= RB_BTN_BRAKE;
            if (bb_rng_stream_rand(&gen, 0, 10) > 6)  b |= RB_BTN_LEFT;
            if (bb_rng_stream_rand(&gen, 0, 10) > 6)  b |= RB_BTN_RIGHT;
            if (bb_rng_stream_rand(&gen, 0, 10) > 8)  b |= RB_BTN_WEAPON;
            if (bb_rng_stream_rand(&gen, 0, 60) == 0) b |= RB_BTN_RESPAWN;
            traces[p][i].buttons  = b;
            traces[p][i].steer    = (int8_t)bb_rng_stream_rand(&gen, -127, 127);
            traces[p][i].throttle = (int8_t)bb_rng_stream_rand(&gen, -64, 127);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Test 1: Exact Blitz3D Park-Miller RNG & dual-stream isolation              */
/* -------------------------------------------------------------------------- */

static int test_rng_exact_and_isolation(void) {
    BBRngStream ref;
    int32_t s;
    int i;
    BBRngState dual_a, dual_b, dual_restored;
    uint8_t ser[BB_RNG_SERIALIZED_SIZE];

    bb_rng_stream_seed(&ref, 0);
    CHECK(bb_rng_stream_get_seed(&ref) == 1, "SeedRnd(0) -> 1");
    bb_rng_stream_seed(&ref, (int32_t)0x80001234u);
    CHECK(bb_rng_stream_get_seed(&ref) == 0x1234, "SeedRnd masks sign bit");

    s = BB_RNG_DEFAULT_SEED;
    bb_rng_stream_seed(&ref, BB_RNG_DEFAULT_SEED);
    for (i = 0; i < 20; ++i) {
        int32_t expected = 48271 * (s % 44488) - 3399 * (s / 44488);
        if (expected < 0) expected += 2147483647;
        s = expected;
        CHECK(bb_rng_stream_step(&ref) == expected, "Park-Miller step exact match");
    }

    s = 42;
    bb_rng_stream_seed(&ref, 42);
    for (i = 0; i < 16; ++i) {
        float expected_u, actual_u;
        s = 48271 * (s % 44488) - 3399 * (s / 44488);
        if (s < 0) s += 2147483647;
        expected_u = (float)(s & 0xFFFF) * (1.0f / 65536.0f) + (1.0f / 131072.0f);
        actual_u   = bb_rng_stream_unit(&ref);
        CHECK(memcmp(&expected_u, &actual_u, sizeof(float)) == 0, "bb_rng_stream_unit bit-exact match");
    }

    bb_rng_stream_seed(&ref, 777);
    for (i = 0; i < 200; ++i) {
        float r = bb_rng_stream_rnd(&ref, -5.0f, 12.5f);
        int32_t k = bb_rng_stream_rand(&ref, 10, 3);
        CHECK(r >= -5.0f && r <= 12.5f, "bb_rnd out of range");
        CHECK(k >= 3 && k <= 10, "bb_rand swapped bounds out of range");
    }

    bb_rng_init(&dual_a, 12345, 999);
    bb_rng_init(&dual_b, 12345, 111);
    for (i = 0; i < 100; ++i) {
        float sa, sb;
        bb_rng_bind(&dual_b);
        bb_rng_select(BB_RNG_STREAM_FX);
        bb_seed_rnd(i * 313 + 17);
        (void)bb_rnd(0.0f, 1000.0f);
        (void)bb_rand(1, 9999);
        bb_rng_select(BB_RNG_STREAM_SIM);

        sa = bb_rng_rnd_sim(&dual_a, -10.0f, 10.0f);
        sb = bb_rnd(-10.0f, 10.0f);
        CHECK(memcmp(&sa, &sb, sizeof(float)) == 0, "FX stream perturbed SIM stream!");
    }

    bb_rng_save(&dual_a, ser);
    bb_rng_init(&dual_restored, 1, 1);
    bb_rng_load(&dual_restored, ser);
    CHECK(dual_restored.sim.state == dual_a.sim.state, "RNG save/load sim mismatch");
    CHECK(dual_restored.fx.state  == dual_a.fx.state,  "RNG save/load fx mismatch");
    bb_rng_bind(NULL);
    bb_rng_select(BB_RNG_STREAM_SIM);
    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 2: Ring buffer save/restore & hash determinism                        */
/* -------------------------------------------------------------------------- */

static int test_snapshot_ring_and_hashes(void) {
    MockGameCtx ctx;
    RBSession rb;
    RBConfig cfg;
    RBInput traces[RB_MAX_PLAYERS][200];
    uint8_t saved_40[sizeof(MockGameState)];
    uint32_t cs_before_crc, cs_before_fnv, cs_after_crc, cs_after_fnv;
    const uint8_t *snap = NULL;
    uint32_t snap_len = 0;
    int f;

    mock_init(&ctx, 2, 5555, 8888);
    build_chaotic_inputs_n(traces, 2, 120);

    memset(&cfg, 0, sizeof(cfg));
    cfg.callbacks.user       = &ctx;
    cfg.callbacks.save_state = mock_save_state;
    cfg.callbacks.load_state = mock_load_state;
    cfg.callbacks.step_frame = mock_step_frame;
    cfg.max_state_size       = sizeof(MockGameState);
    cfg.num_players          = 2;
    cfg.local_player         = 0;
    cfg.remote_player        = 1;
    cfg.rollback_window      = RB_DEFAULT_ROLLBACK;
    cfg.input_delay          = 0;
    cfg.base_time_ms         = 1000;

    CHECK(rb_init(&rb, &cfg) == RB_OK, "rb_init failed");

    for (f = 0; f < 50; ++f) {
        rb_add_local_input_for_frame(&rb, f, traces[0][f]);
        rb_add_remote_input(&rb, f, traces[1][f]);
        CHECK(rb_step(&rb) == RB_OK, "rb_step failed");
        if (f == 39) {
            CHECK(rb_get_snapshot(&rb, 40, &snap, &snap_len) == RB_OK, "get snap 40");
            memcpy(saved_40, snap, snap_len);
        }
    }

    CHECK(rb_get_snapshot(&rb, 50, &snap, &snap_len) == RB_OK, "get snap 50");
    cs_before_crc = rb_crc32(snap, snap_len);
    cs_before_fnv = rb_fnv1a_32(snap, snap_len);
    CHECK(rb_get_sim_time_ms(&rb) == 1000u + 50u * RB_TICK_MS, "virtual sim clock mismatch");

    CHECK(mock_load_state(&ctx, saved_40, sizeof(saved_40)) == 1, "load 40 failed");
    for (f = 40; f < 50; ++f) {
        RBInput arr[RB_MAX_PLAYERS];
        memset(arr, 0, sizeof(arr));
        arr[0] = traces[0][f];
        arr[1] = traces[1][f];
        mock_step_frame(&ctx, arr, 1);
    }
    cs_after_crc = rb_crc32(&ctx.state, sizeof(MockGameState));
    cs_after_fnv = rb_fnv1a_32(&ctx.state, sizeof(MockGameState));
    CHECK(cs_before_crc == cs_after_crc, "CRC32 mismatch");
    CHECK(cs_before_fnv == cs_after_fnv, "FNV-1a mismatch");

    saved_40[7] ^= 0x01u;
    CHECK(rb_crc32(saved_40, sizeof(saved_40)) != cs_before_crc, "CRC32 missed flip");
    CHECK(rb_get_snapshot(&rb, 0, &snap, &snap_len) == RB_ERR_NOT_FOUND, "old slot not evicted");

    rb_shutdown(&rb);
    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 3: Forced misprediction & rollback recovery (2P + 8P)                 */
/* -------------------------------------------------------------------------- */

static int test_forced_rollback_recovery(void) {
    static const int k_strides_2p[] = { 1, 3, 5, 8, 11 };
    static const int k_strides_8p[] = { 1, 3, 6 };
    RBInput traces[RB_MAX_PLAYERS][200];
    const RBInput *ptrs[RB_MAX_PLAYERS];
    uint32_t baseline_2p = 0, baseline_8p = 0;
    size_t i;
    int p;

    build_chaotic_inputs_n(traces, RB_MAX_PLAYERS, 200);
    for (p = 0; p < RB_MAX_PLAYERS; ++p) {
        ptrs[p] = traces[p];
    }

    for (i = 0; i < sizeof(k_strides_2p) / sizeof(k_strides_2p[0]); ++i) {
        MockGameCtx ctx;
        RBConfig cfg;
        RBStats stats;
        uint32_t final_cs = 0;

        mock_init(&ctx, 2, 0xCAFE, 0xBEEF);
        memset(&cfg, 0, sizeof(cfg));
        cfg.callbacks.user       = &ctx;
        cfg.callbacks.save_state = mock_save_state;
        cfg.callbacks.load_state = mock_load_state;
        cfg.callbacks.step_frame = mock_step_frame;
        cfg.max_state_size       = sizeof(MockGameState);
        cfg.num_players          = 2;
        cfg.rollback_window      = RB_MAX_ROLLBACK;
        cfg.input_delay          = 0;

        CHECK(rb_verify_determinism(&cfg, traces[0], traces[1], 200, k_strides_2p[i],
                                    &final_cs, &stats) == RB_OK, "2P rb_verify_determinism failed");
        CHECK(stats.rollbacks > 0 && stats.replay_frames > 0 && stats.desyncs == 0, "2P stats");
        if (i == 0) baseline_2p = final_cs;
        else CHECK(final_cs == baseline_2p, "2P stride mismatch");
        printf("   [2P stride=%2d] rollbacks=%u replays=%u max_depth=%u final_crc=0x%08X\n",
               k_strides_2p[i], stats.rollbacks, stats.replay_frames, stats.max_rollback_depth, final_cs);
    }

    for (i = 0; i < sizeof(k_strides_8p) / sizeof(k_strides_8p[0]); ++i) {
        MockGameCtx ctx;
        RBConfig cfg;
        RBStats stats;
        uint32_t final_cs = 0;

        mock_init(&ctx, 8, 0xCAFE, 0xBEEF);
        memset(&cfg, 0, sizeof(cfg));
        cfg.callbacks.user       = &ctx;
        cfg.callbacks.save_state = mock_save_state;
        cfg.callbacks.load_state = mock_load_state;
        cfg.callbacks.step_frame = mock_step_frame;
        cfg.max_state_size       = sizeof(MockGameState);
        cfg.num_players          = 8;
        cfg.rollback_window      = RB_MAX_ROLLBACK;
        cfg.input_delay          = 0;

        CHECK(rb_verify_determinism_n(&cfg, ptrs, 8, 200, k_strides_8p[i],
                                      &final_cs, &stats) == RB_OK, "8P rb_verify_determinism_n failed");
        CHECK(stats.rollbacks > 0 && stats.replay_frames > 0 && stats.desyncs == 0, "8P stats");
        if (i == 0) baseline_8p = final_cs;
        else CHECK(final_cs == baseline_8p, "8P stride mismatch");
        printf("   [8P stride=%2d] rollbacks=%u replays=%u max_depth=%u final_crc=0x%08X\n",
               k_strides_8p[i], stats.rollbacks, stats.replay_frames, stats.max_rollback_depth, final_cs);
    }

    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 4: 8-player host-relay UDP loopback (lobby + packet loss + desync)    */
/* -------------------------------------------------------------------------- */

static int test_udp_8p_host_relay_loopback(void) {
    enum { NP = 8, TOTAL_FRAMES = 90 };
    MockGameCtx ctx[NP];
    RBSession   rb[NP];
    NetUdp      udp[NP];
    RBInput     traces[RB_MAX_PLAYERS][200];
    BBRngStream loss_rng;
    uint16_t    host_port;
    uint32_t    t_ms = 10000u;
    int         p, f, i;
    int         dropped_c2h = 0, dropped_h2c = 0;
    uint32_t    ref_cs = 0;

    build_chaotic_inputs_n(traces, NP, TOTAL_FRAMES);
    bb_rng_stream_seed(&loss_rng, 0x5150);

    /* Open 1 host + 7 clients on loopback ephemeral ports. */
    CHECK(net_udp_open(&udp[0], 0, 1) == NET_OK, "host open");
    net_udp_configure_lobby(&udp[0], "Friday Night Trikes", "HostP0", NP, 3);
    host_port = net_udp_get_local_port(&udp[0]);
    CHECK(host_port > 0, "host port");

    for (p = 1; p < NP; ++p) {
        char pname[32];
        sprintf_s(pname, sizeof(pname), "Racer_%d", p);
        CHECK(net_udp_open(&udp[p], 0, 0) == NET_OK, "client open");
        CHECK(net_udp_set_peer(&udp[p], "127.0.0.1", host_port) == NET_OK, "client set peer");
        CHECK(net_udp_send_lobby_join(&udp[p], pname) == NET_OK, "client send LOBBY_JOIN");
    }

    /* Lobby join phase */
    for (i = 0; i < 60; ++i) {
        int all_lobby = (net_udp_active_peer_count(&udp[0]) == NP);
        for (p = 0; p < NP; ++p) {
            int desync = 0;
            net_udp_pump_session(&udp[p], NULL, t_ms, &desync);
            if (p >= 1 && udp[p].state != NET_STATE_LOBBY) {
                all_lobby = 0;
            }
        }
        if (all_lobby) break;
        t_ms += 10u;
    }
    CHECK(net_udp_active_peer_count(&udp[0]) == NP, "all 8 players joined lobby");
    for (p = 1; p < NP; ++p) {
        CHECK(udp[p].local_slot == p, "client assigned sequential slot");
        CHECK(net_udp_send_lobby_ready(&udp[p], 1) == NET_OK, "client send ready");
    }

    for (i = 0; i < 30; ++i) {
        int all_ready = 1;
        net_udp_pump_session(&udp[0], NULL, t_ms, NULL);
        for (p = 1; p < NP; ++p) {
            net_udp_pump_session(&udp[p], NULL, t_ms, NULL);
            if (!udp[0].peers[p].ready) all_ready = 0;
        }
        if (all_ready) break;
        t_ms += 10u;
    }
    for (p = 1; p < NP; ++p) {
        CHECK(udp[0].peers[p].ready == 1u, "all clients marked ready on host");
    }

    /* Host broadcasts MATCH_START with shared seed & track. */
    CHECK(net_udp_send_match_start(&udp[0], 0x8888u, 3, RB_DEFAULT_ROLLBACK, 2) == NET_OK,
          "host MATCH_START");
    for (i = 0; i < 30; ++i) {
        int all_go = (udp[0].state == NET_STATE_CONNECTED);
        for (p = 1; p < NP; ++p) {
            net_udp_pump_session(&udp[p], NULL, t_ms, NULL);
            if (udp[p].state != NET_STATE_CONNECTED) all_go = 0;
        }
        if (all_go) break;
        t_ms += 10u;
    }
    for (p = 0; p < NP; ++p) {
        RBConfig cfg;
        CHECK(udp[p].state == NET_STATE_CONNECTED, "peer connected");
        CHECK(udp[p].match_seed == 0x8888u && udp[p].num_players == NP, "shared match params");
        /* Distinct fx seeds to verify isolation across all 8 peers. */
        mock_init(&ctx[p], NP, 0x8888, 1000 + p * 77);
        memset(&cfg, 0, sizeof(cfg));
        cfg.callbacks.user       = &ctx[p];
        cfg.callbacks.save_state = mock_save_state;
        cfg.callbacks.load_state = mock_load_state;
        cfg.callbacks.step_frame = mock_step_frame;
        cfg.max_state_size       = sizeof(MockGameState);
        cfg.num_players          = NP;
        cfg.local_player         = udp[p].local_slot;
        cfg.remote_player        = -1;
        cfg.rollback_window      = RB_DEFAULT_ROLLBACK;
        cfg.input_delay          = 2;
        CHECK(rb_init(&rb[p], &cfg) == RB_OK, "rb_init 8P peer");
    }

    /* Run 90-frame relay race with ~15% packet loss on INPUT and FRAME_BUNDLE. */
    for (f = 0; f < TOTAL_FRAMES; ++f) {
        /* Wait/pump if any peer hit rollback window before advancing (real game pacing). */
        int guard;
        for (guard = 0; guard < 12; ++guard) {
            int can_all = 1;
            int desync = 0;
            for (p = 0; p < NP; ++p) {
                net_udp_pump_session(&udp[p], &rb[p], t_ms, &desync);
                CHECK(!desync, "unexpected desync during 8P race");
                if (!rb_can_advance(&rb[p])) can_all = 0;
            }
            if (can_all) break;
            /* Re-send bundles/inputs to recover dropped packets. */
            for (p = 1; p < NP; ++p) {
                net_udp_send_inputs(&udp[p], &rb[p], rb[p].last_local_submitted);
            }
            net_udp_send_frame_bundle(&udp[0], &rb[0], rb[0].last_local_submitted);
            t_ms += 10u;
        }

        /* Every peer submits its own local input. */
        for (p = 0; p < NP; ++p) {
            CHECK(rb_add_local_input(&rb[p], traces[p][f]) == RB_OK, "8P local input");
        }

        /* Clients send INPUT to host (with simulated ~15% loss). */
        for (p = 1; p < NP; ++p) {
            if (bb_rng_stream_rand(&loss_rng, 0, 99) < 15) {
                dropped_c2h++;
            } else {
                CHECK(net_udp_send_inputs(&udp[p], &rb[p], rb[p].last_local_submitted) == NET_OK,
                      "client send input");
            }
        }

        /* Host pumps incoming client inputs, then broadcasts FRAME_BUNDLE. */
        {
            int desync = 0;
            net_udp_pump_session(&udp[0], &rb[0], t_ms, &desync);
            CHECK(!desync, "host desync");
        }
        if (bb_rng_stream_rand(&loss_rng, 0, 99) < 15) {
            dropped_h2c++;
        } else {
            CHECK(net_udp_send_frame_bundle(&udp[0], &rb[0], rb[0].last_local_submitted) == NET_OK,
                  "host send frame bundle");
        }

        /* Clients pump bundle and all 8 peers step. */
        for (p = 0; p < NP; ++p) {
            int desync = 0;
            if (p >= 1) net_udp_pump_session(&udp[p], &rb[p], t_ms, &desync);
            CHECK(!desync, "peer desync before step");
            CHECK(rb_step(&rb[p]) == RB_OK, "8P peer step");
        }
        t_ms += RB_TICK_MS;
    }

    /* Final catch-up exchange so every peer confirms up to TOTAL_FRAMES - 1. */
    for (i = 0; i < 20; ++i) {
        int desync = 0;
        for (p = 1; p < NP; ++p) {
            net_udp_send_inputs(&udp[p], &rb[p], rb[p].last_local_submitted);
        }
        net_udp_pump_session(&udp[0], &rb[0], t_ms, &desync);
        CHECK(!desync, "host final desync");
        net_udp_send_frame_bundle(&udp[0], &rb[0], rb[0].last_local_submitted);
        for (p = 0; p < NP; ++p) {
            net_udp_pump_session(&udp[p], &rb[p], t_ms, &desync);
            CHECK(!desync, "peer final desync");
            CHECK(rb_flush_rollbacks(&rb[p]) == RB_OK, "peer final flush");
        }
        t_ms += 10u;
    }

    /* Verify all 8 peers converged to identical CRC32 on frame TOTAL_FRAMES - 1. */
    CHECK(rb_get_confirmed_checksum(&rb[0], TOTAL_FRAMES - 1, &ref_cs) == RB_OK, "host final cs");
    for (p = 1; p < NP; ++p) {
        uint32_t cs = 0;
        CHECK(rb_get_confirmed_checksum(&rb[p], TOTAL_FRAMES - 1, &cs) == RB_OK, "client final cs");
        CHECK(cs == ref_cs, "8P peer checksum mismatch!");
        CHECK(rb[p].stats.desyncs == 0, "8P peer desync counter non-zero");
    }

    printf("   [8P relay] frames=%d dropped_c2h=%d dropped_h2c=%d host_rb=%u max_cli_rb=%u crc=0x%08X\n",
           TOTAL_FRAMES, dropped_c2h, dropped_h2c, rb[0].stats.rollbacks, rb[1].stats.rollbacks, ref_cs);

    /* Deliberate desync check */
    {
        int desync = 0;
        CHECK(net_udp_send_checksum(&udp[0], TOTAL_FRAMES - 1, ref_cs ^ 0xBAD0BEEFu) == NET_OK,
              "send corrupt cs");
        for (i = 0; i < 10 && !desync; ++i) {
            net_udp_pump_session(&udp[1], &rb[1], t_ms, &desync);
        }
        CHECK(desync == 1, "8P desync detection failed");
    }

    for (p = 0; p < NP; ++p) {
        rb_shutdown(&rb[p]);
        net_udp_close(&udp[p]);
    }
    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 5: LAN discovery beacons, stale expiry, CLI v2, wire codec sizes      */
/* -------------------------------------------------------------------------- */

static int test_beacons_cli_and_wire_codec(void) {
    NetUdp sender, listener;
    NetLobbyBeacon beacon;
    NetLobbyList list;
    NetCliOptions opts;
    char err[128];
    const char *argv_lan[]  = { "game.exe", "--lan-host", "JaredsLAN", "--max-players", "8", "--rollback", "10" };
    const char *argv_join[] = { "game.exe", "--join", "127.0.0.1:7000", "--delay", "2", "--rollback", "12" };
    const char *argv_bad1[] = { "game.exe", "--max-players", "9" };
    const char *argv_bad2[] = { "game.exe", "--lan-host", "X", "--join", "127.0.0.1:7000" };
    uint8_t buf[NET_MAX_PACKET_SIZE];
    NetPacket pkt, dec;
    size_t len;
    uint16_t disc_port;
    int i;

    /* CLI parser checks */
    CHECK(net_parse_cli(7, argv_lan, &opts, err, sizeof(err)) == NET_OK, "parse lan-host");
    CHECK(opts.mode == NET_MODE_HOST && strcmp(opts.lobby_name, "JaredsLAN") == 0 &&
          opts.max_players == 8 && opts.listen_port == 7000 && opts.rollback_window == 10, "lan-host values");
    CHECK(net_parse_cli(7, argv_join, &opts, err, sizeof(err)) == NET_OK, "parse join");
    CHECK(opts.mode == NET_MODE_JOIN && opts.join_port == 7000 && opts.input_delay == 2, "join values");
    CHECK(net_parse_cli(3, argv_bad1, &opts, err, sizeof(err)) != NET_OK, "reject max-players 9");
    CHECK(net_parse_cli(5, argv_bad2, &opts, err, sizeof(err)) != NET_OK, "reject lan-host+join");

    /* Max-size FRAME_BUNDLE (8 players x 8 frames) codec roundtrip */
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_FRAME_BUNDLE;
    pkt.session_id = 0xCAFEBABEu;
    pkt.body.bundle.seq = 77;
    pkt.body.bundle.current_frame = 120;
    pkt.body.bundle.start_frame = 113;
    pkt.body.bundle.frame_advantage = 0.25f;
    pkt.body.bundle.num_players = NET_MAX_PLAYERS;
    pkt.body.bundle.count = RB_REDUNDANT_INPUTS;
    pkt.body.bundle.inputs[7][7].buttons = RB_BTN_ACCEL | RB_BTN_WEAPON;
    pkt.body.bundle.inputs[7][7].steer = -99;
    pkt.body.bundle.inputs[7][7].throttle = 127;
    len = net_encode_packet(&pkt, buf, sizeof(buf));
    CHECK(len == 290u && len <= NET_MAX_PACKET_SIZE, "max FRAME_BUNDLE size == 290 B");
    CHECK(net_decode_packet(buf, len, &dec) == NET_OK, "decode FRAME_BUNDLE");
    CHECK(rb_input_equal(dec.body.bundle.inputs[7][7], pkt.body.bundle.inputs[7][7]), "FRAME_BUNDLE payload");

    /* LOBBY_STATE codec roundtrip */
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_LOBBY_STATE;
    pkt.session_id = 0x11223344u;
    strcpy_s(pkt.body.lobby_state.lobby_name, NET_NAME_LEN, "TestRoom");
    pkt.body.lobby_state.num_players = 3;
    pkt.body.lobby_state.max_players = 8;
    pkt.body.lobby_state.assigned_slot = 2;
    pkt.body.lobby_state.slots[0].active = 1;
    strcpy_s(pkt.body.lobby_state.slots[0].name, NET_NAME_LEN, "Host");
    len = net_encode_packet(&pkt, buf, sizeof(buf));
    CHECK(len > 0 && len <= NET_MAX_PACKET_SIZE, "LOBBY_STATE fits in 512 B");
    CHECK(net_decode_packet(buf, len, &dec) == NET_OK &&
          strcmp(dec.body.lobby_state.lobby_name, "TestRoom") == 0 &&
          dec.body.lobby_state.assigned_slot == 2, "decode LOBBY_STATE");
    printf("   [wire sizes] FRAME_BUNDLE(8x8)=290 B, LOBBY_STATE=%zu B, BEACON=%zu B\n",
           len, (size_t)(NET_HEADER_SIZE + NET_NAME_LEN * 2u + 6u));

    /* Reject truncated & bad version */
    CHECK(net_decode_packet(buf, len - 1, &dec) == NET_ERR_BAD_PACKET, "reject truncated");
    buf[2] = 1u; /* old v1 rejected by v2 */
    CHECK(net_decode_packet(buf, len, &dec) == NET_ERR_BAD_PACKET, "reject v1 version");

    /* Live loopback BEACON send/poll + 4 s stale expiry */
    memset(&list, 0, sizeof(list));
    memset(&beacon, 0, sizeof(beacon));
    CHECK(net_udp_open_discovery(&listener, 0) == NET_OK, "open discovery listener");
    CHECK(net_udp_open_discovery(&sender, 0) == NET_OK, "open discovery sender");
    disc_port = net_udp_get_local_port(&listener);

    strcpy_s(beacon.lobby_name, NET_NAME_LEN, "LAN Party");
    strcpy_s(beacon.host_name, NET_NAME_LEN, "HostOne");
    beacon.game_port    = 7000u;
    beacon.track_index  = 5u;
    beacon.player_count = 3u;
    beacon.max_players  = 8u;
    beacon.session_id   = 0xABCDu;
    CHECK(net_udp_send_beacon_to(&sender, &beacon, "127.0.0.1", disc_port) == NET_OK, "send beacon");

    for (i = 0; i < 20 && list.count == 0; ++i) {
        net_udp_poll_beacons(&listener, &list, 1000u);
    }
    CHECK(list.count == 1, "beacon discovered");
    CHECK(strcmp(list.items[0].lobby_name, "LAN Party") == 0 &&
          list.items[0].game_port == 7000u &&
          list.items[0].player_count == 3u, "beacon fields match");

    /* Still fresh at +3900 ms, expired at +4100 ms. */
    net_lobby_list_prune(&list, 4900u, NET_BEACON_STALE_MS);
    CHECK(list.count == 1, "beacon still fresh at 3.9 s");
    net_lobby_list_prune(&list, 5100u, NET_BEACON_STALE_MS);
    CHECK(list.count == 0, "beacon expired at 4.1 s");

    net_udp_close(&sender);
    net_udp_close(&listener);
    return 1;
}

int main(void) {
    printf("=== Tricycle Racers 8P Rollback & LAN Relay Test Suite ===\n");
    RUN_TEST(test_rng_exact_and_isolation);
    RUN_TEST(test_snapshot_ring_and_hashes);
    RUN_TEST(test_forced_rollback_recovery);
    RUN_TEST(test_udp_8p_host_relay_loopback);
    RUN_TEST(test_beacons_cli_and_wire_codec);
    printf("Result: %d/%d passed, %d failed\n",
           g_tests_run - g_tests_failed, g_tests_run, g_tests_failed);
    return (g_tests_failed == 0) ? 0 : 1;
}
