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
/* Deterministic mock 2-player Tricycle Racers simulation                     */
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
    MockTrike  trikes[RB_MAX_PLAYERS];
    BBRngState rng;
    uint32_t   fx_noise_count; /* Non-authoritative check counter (separate from sim RNG) */
} MockGameState;

typedef struct MockGameCtx {
    MockGameState state;
    uint32_t      replay_calls;
    uint32_t      live_calls;
    int           corrupt_once_at_tick;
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

    /* Bind session RNG so global bb_rnd/bb_rand/bb_seed_rnd exercise stream isolation. */
    bb_rng_bind(&st->rng);

    /* Simulate visual-only _ftreeupdate calling SeedRnd(tree\seed) mid-race! */
    bb_rng_select(BB_RNG_STREAM_FX);
    bb_seed_rnd(st->tick * 73 + 919);
    (void)bb_rnd(-1.0f, 1.0f);
    (void)bb_rand(0, 100);

    /* Switch back to gameplay sim RNG stream. */
    bb_rng_select(BB_RNG_STREAM_SIM);

    for (p = 0; p < RB_MAX_PLAYERS; ++p) {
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
            /* Deterministic weapon spread using sim_rng ONLY. */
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

    if (ctx->corrupt_once_at_tick == st->tick) {
        st->trikes[0].x += 0.001f;
        ctx->corrupt_once_at_tick = -1;
    }
}

static void mock_init(MockGameCtx *ctx, int32_t sim_seed, int32_t fx_seed) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->corrupt_once_at_tick = -1;
    bb_rng_init(&ctx->state.rng, sim_seed, fx_seed);
    ctx->state.trikes[0].x = -2.0f;
    ctx->state.trikes[1].x =  2.0f;
}

static void build_chaotic_inputs(RBInput *p0, RBInput *p1, int count) {
    BBRngStream gen;
    int i;
    bb_rng_stream_seed(&gen, 0x20261220);

    for (i = 0; i < count; ++i) {
        uint16_t b0 = 0;
        uint16_t b1 = 0;
        if (bb_rng_stream_rand(&gen, 0, 10) > 2)  b0 |= RB_BTN_ACCEL;
        if (bb_rng_stream_rand(&gen, 0, 10) > 7)  b0 |= RB_BTN_BRAKE;
        if (bb_rng_stream_rand(&gen, 0, 10) > 6)  b0 |= RB_BTN_LEFT;
        if (bb_rng_stream_rand(&gen, 0, 10) > 6)  b0 |= RB_BTN_RIGHT;
        if (bb_rng_stream_rand(&gen, 0, 10) > 8)  b0 |= RB_BTN_WEAPON;
        if (bb_rng_stream_rand(&gen, 0, 60) == 0) b0 |= RB_BTN_RESPAWN;

        if (bb_rng_stream_rand(&gen, 0, 10) > 2)  b1 |= RB_BTN_ACCEL;
        if (bb_rng_stream_rand(&gen, 0, 10) > 7)  b1 |= RB_BTN_BRAKE;
        if (bb_rng_stream_rand(&gen, 0, 10) > 6)  b1 |= RB_BTN_LEFT;
        if (bb_rng_stream_rand(&gen, 0, 10) > 6)  b1 |= RB_BTN_RIGHT;
        if (bb_rng_stream_rand(&gen, 0, 10) > 8)  b1 |= RB_BTN_WEAPON;
        if (bb_rng_stream_rand(&gen, 0, 60) == 0) b1 |= RB_BTN_RESPAWN;

        p0[i].buttons  = b0;
        p0[i].steer    = (int8_t)bb_rng_stream_rand(&gen, -127, 127);
        p0[i].throttle = (int8_t)bb_rng_stream_rand(&gen, -64, 127);

        p1[i].buttons  = b1;
        p1[i].steer    = (int8_t)bb_rng_stream_rand(&gen, -127, 127);
        p1[i].throttle = (int8_t)bb_rng_stream_rand(&gen, -64, 127);
    }
}

/* -------------------------------------------------------------------------- */
/* Test 1: Exact Blitz3D Park-Miller RNG & dual-stream isolation              */
/* -------------------------------------------------------------------------- */

static int test_rng_exact_and_isolation(void) {
    BBRngStream ref;
    int32_t s;
    int i;
    BBRngState dual_a;
    BBRngState dual_b;
    BBRngState dual_restored;
    uint8_t ser[BB_RNG_SERIALIZED_SIZE];

    /* SeedRnd(0) must become 1; negative seed masked with 0x7FFFFFFF. */
    bb_rng_stream_seed(&ref, 0);
    CHECK(bb_rng_stream_get_seed(&ref) == 1, "SeedRnd(0) -> 1");
    bb_rng_stream_seed(&ref, (int32_t)0x80001234u);
    CHECK(bb_rng_stream_get_seed(&ref) == 0x1234, "SeedRnd masks sign bit");

    /* Exact Park-Miller recurrence for default seed 0x1234. */
    s = BB_RNG_DEFAULT_SEED;
    bb_rng_stream_seed(&ref, BB_RNG_DEFAULT_SEED);
    for (i = 0; i < 20; ++i) {
        int32_t expected = 48271 * (s % 44488) - 3399 * (s / 44488);
        int32_t actual;
        if (expected < 0) expected += 2147483647;
        s = expected;
        actual = bb_rng_stream_step(&ref);
        CHECK(actual == expected, "Park-Miller step exact match");
    }

    /* Check unit float formula matches TricycleRacers.exe 0x10038AA0 bit-for-bit. */
    s = 42;
    bb_rng_stream_seed(&ref, 42);
    for (i = 0; i < 16; ++i) {
        float expected_u;
        float actual_u;
        s = 48271 * (s % 44488) - 3399 * (s / 44488);
        if (s < 0) s += 2147483647;
        expected_u = (float)(s & 0xFFFF) * (1.0f / 65536.0f) + (1.0f / 131072.0f);
        actual_u   = bb_rng_stream_unit(&ref);
        CHECK(memcmp(&expected_u, &actual_u, sizeof(float)) == 0, "bb_rng_stream_unit bit-exact match");
    }

    /* Check bounds of bb_rnd and swapped-argument bb_rand. */
    bb_rng_stream_seed(&ref, 777);
    for (i = 0; i < 200; ++i) {
        float r = bb_rng_stream_rnd(&ref, -5.0f, 12.5f);
        int32_t k = bb_rng_stream_rand(&ref, 10, 3); /* swapped intentionally */
        CHECK(r >= -5.0f && r <= 12.5f, "bb_rnd out of range");
        CHECK(k >= 3 && k <= 10, "bb_rand swapped bounds out of range");
    }

    /* Dual-stream isolation: Hammering fx_rng + mid-race SeedRnd must NOT alter sim_rng! */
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

    /* Serialization round-trip */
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
    RBInput p0[120];
    RBInput p1[120];
    uint8_t saved_40[sizeof(MockGameState)];
    uint32_t cs_before_crc = 0;
    uint32_t cs_before_fnv = 0;
    uint32_t cs_after_crc  = 0;
    uint32_t cs_after_fnv  = 0;
    const uint8_t *snap = NULL;
    uint32_t snap_len = 0;
    int f;

    mock_init(&ctx, 5555, 8888);
    build_chaotic_inputs(p0, p1, 120);

    memset(&cfg, 0, sizeof(cfg));
    cfg.callbacks.user       = &ctx;
    cfg.callbacks.save_state = mock_save_state;
    cfg.callbacks.load_state = mock_load_state;
    cfg.callbacks.step_frame = mock_step_frame;
    cfg.max_state_size       = sizeof(MockGameState);
    cfg.local_player         = 0;
    cfg.remote_player        = 1;
    cfg.rollback_window      = RB_DEFAULT_ROLLBACK;
    cfg.input_delay          = 0;
    cfg.base_time_ms         = 1000;

    CHECK(rb_init(&rb, &cfg) == RB_OK, "rb_init failed");

    for (f = 0; f < 50; ++f) {
        rb_add_local_input_for_frame(&rb, f, p0[f]);
        rb_add_remote_input(&rb, f, p1[f]);
        CHECK(rb_step(&rb) == RB_OK, "rb_step failed");
        if (f == 39) {
            CHECK(rb_get_snapshot(&rb, 40, &snap, &snap_len) == RB_OK, "get snap 40");
            CHECK(snap_len == sizeof(MockGameState), "snap 40 len");
            memcpy(saved_40, snap, snap_len);
        }
    }

    CHECK(rb_get_snapshot(&rb, 50, &snap, &snap_len) == RB_OK, "get snap 50");
    cs_before_crc = rb_crc32(snap, snap_len);
    cs_before_fnv = rb_fnv1a_32(snap, snap_len);
    CHECK(rb_get_sim_time_ms(&rb) == 1000u + 50u * RB_TICK_MS, "virtual sim clock mismatch");

    /* Restore frame 40 and advance 40..49 again; must match frame 50 bit-for-bit. */
    CHECK(mock_load_state(&ctx, saved_40, sizeof(saved_40)) == 1, "load 40 failed");
    for (f = 40; f < 50; ++f) {
        RBInput pair[RB_MAX_PLAYERS];
        pair[0] = p0[f];
        pair[1] = p1[f];
        mock_step_frame(&ctx, pair, 1);
    }
    cs_after_crc = rb_crc32(&ctx.state, sizeof(MockGameState));
    cs_after_fnv = rb_fnv1a_32(&ctx.state, sizeof(MockGameState));
    CHECK(cs_before_crc == cs_after_crc, "CRC32 mismatch after save->advance->load->replay");
    CHECK(cs_before_fnv == cs_after_fnv, "FNV-1a mismatch after save->advance->load->replay");

    /* Single-bit flip must alter both CRC32 and FNV-1a. */
    saved_40[7] ^= 0x01u;
    CHECK(rb_crc32(saved_40, sizeof(saved_40)) != cs_before_crc, "CRC32 missed flip");
    saved_40[7] ^= 0x01u;

    /* Snapshot slot 0 must already be overwritten (evicted) after 50 frames. */
    CHECK(rb_get_snapshot(&rb, 0, &snap, &snap_len) == RB_ERR_NOT_FOUND, "old slot not evicted");

    rb_shutdown(&rb);
    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 3: Forced misprediction & rollback recovery (depths 1..11)            */
/* -------------------------------------------------------------------------- */

static int test_forced_rollback_recovery(void) {
    static const int k_strides[] = { 1, 3, 5, 8, 11 };
    RBInput p0[200];
    RBInput p1[200];
    uint32_t baseline_cs = 0;
    size_t i;

    build_chaotic_inputs(p0, p1, 200);

    for (i = 0; i < sizeof(k_strides) / sizeof(k_strides[0]); ++i) {
        MockGameCtx ctx;
        RBConfig cfg;
        RBStats stats;
        uint32_t final_cs = 0;
        int rc;

        mock_init(&ctx, 0xCAFE, 0xBEEF);
        memset(&cfg, 0, sizeof(cfg));
        cfg.callbacks.user       = &ctx;
        cfg.callbacks.save_state = mock_save_state;
        cfg.callbacks.load_state = mock_load_state;
        cfg.callbacks.step_frame = mock_step_frame;
        cfg.max_state_size       = sizeof(MockGameState);
        cfg.rollback_window      = RB_MAX_ROLLBACK;
        cfg.input_delay          = 0;

        rc = rb_verify_determinism(&cfg, p0, p1, 200, k_strides[i], &final_cs, &stats);
        if (rc != RB_OK) {
            fprintf(stderr, "   [stride=%d] rc=%d rollbacks=%u replays=%u desyncs=%u\n",
                    k_strides[i], rc, stats.rollbacks, stats.replay_frames, stats.desyncs);
        }
        CHECK(rc == RB_OK, "rb_verify_determinism failed");
        CHECK(stats.rollbacks > 0, "expected forced rollbacks > 0");
        CHECK(stats.replay_frames > 0, "expected replay_frames > 0");
        CHECK(stats.desyncs == 0, "expected 0 desyncs");

        if (i == 0) {
            baseline_cs = final_cs;
        } else {
            CHECK(final_cs == baseline_cs, "different rollback stride diverged from baseline!");
        }
        printf("   [stride=%2d] rollbacks=%u replays=%u max_depth=%u mispreds=%u final_crc=0x%08X\n",
               k_strides[i], stats.rollbacks, stats.replay_frames,
               stats.max_rollback_depth, stats.mispredictions, final_cs);
    }

    /* Out-of-order remote arrival test (f+2 arrives before f, then f triggers rollback). */
    {
        MockGameCtx ctx_gt;
        MockGameCtx ctx_ooo;
        RBSession rb_gt;
        RBSession rb_ooo;
        RBConfig cfg_gt;
        RBConfig cfg_ooo;
        uint32_t cs_gt = 0;
        uint32_t cs_ooo = 0;
        int f;

        mock_init(&ctx_gt, 4242, 1313);
        mock_init(&ctx_ooo, 4242, 1313);
        memset(&cfg_gt, 0, sizeof(cfg_gt));
        cfg_gt.callbacks.user       = &ctx_gt;
        cfg_gt.callbacks.save_state = mock_save_state;
        cfg_gt.callbacks.load_state = mock_load_state;
        cfg_gt.callbacks.step_frame = mock_step_frame;
        cfg_gt.max_state_size       = sizeof(MockGameState);
        cfg_gt.local_player         = 0;
        cfg_gt.remote_player        = 1;
        cfg_gt.rollback_window      = 8;
        cfg_gt.input_delay          = 0;

        cfg_ooo = cfg_gt;
        cfg_ooo.callbacks.user = &ctx_ooo;

        CHECK(rb_init(&rb_gt, &cfg_gt) == RB_OK, "gt init");
        CHECK(rb_init(&rb_ooo, &cfg_ooo) == RB_OK, "ooo init");

        for (f = 0; f < 30; ++f) {
            rb_add_local_input_for_frame(&rb_gt, f, p0[f]);
            rb_add_remote_input(&rb_gt, f, p1[f]);
            CHECK(rb_step(&rb_gt) == RB_OK, "gt step");

            rb_add_local_input_for_frame(&rb_ooo, f, p0[f]);
            if (f == 12) {
                /* Skip 10,11; deliver 12 first (out of order!). */
                rb_add_remote_input(&rb_ooo, 12, p1[12]);
            } else if (f == 13) {
                rb_add_remote_input(&rb_ooo, 13, p1[13]);
                rb_add_remote_input(&rb_ooo, 11, p1[11]);
                rb_add_remote_input(&rb_ooo, 10, p1[10]);
            } else if (f != 10 && f != 11) {
                rb_add_remote_input(&rb_ooo, f, p1[f]);
            }
            CHECK(rb_step(&rb_ooo) == RB_OK, "ooo step");
        }
        CHECK(rb_get_confirmed_checksum(&rb_gt, 29, &cs_gt) == RB_OK, "gt cs");
        CHECK(rb_get_confirmed_checksum(&rb_ooo, 29, &cs_ooo) == RB_OK, "ooo cs");
        CHECK(cs_gt == cs_ooo, "out-of-order remote recovery mismatch");

        rb_shutdown(&rb_gt);
        rb_shutdown(&rb_ooo);
    }

    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 4: WinSock2 UDP loopback with latency, packet loss & desync detection */
/* -------------------------------------------------------------------------- */

typedef struct DelayedNetPkt {
    int       deliver_tick;
    NetPacket pkt;
} DelayedNetPkt;

#define LOOP_QUEUE_CAP 64

typedef struct LoopQueue {
    DelayedNetPkt items[LOOP_QUEUE_CAP];
    int           head;
    int           tail;
    int           count;
} LoopQueue;

static void lq_push(LoopQueue *q, int deliver_tick, const NetPacket *pkt) {
    if (q->count >= LOOP_QUEUE_CAP) {
        return;
    }
    q->items[q->tail].deliver_tick = deliver_tick;
    q->items[q->tail].pkt          = *pkt;
    q->tail = (q->tail + 1) % LOOP_QUEUE_CAP;
    q->count++;
}

static void lq_flush(LoopQueue *q, int now_tick, NetUdp *dst, RBSession *dst_rb, int *out_desync) {
    while (q->count > 0 && q->items[q->head].deliver_tick <= now_tick) {
        const NetPacket *p = &q->items[q->head].pkt;
        if (p->type == NET_PKT_INPUT) {
            uint8_t i;
            rb_update_remote_frame(dst_rb, p->body.input.current_frame, p->body.input.frame_advantage);
            for (i = 0; i < p->body.input.count; ++i) {
                rb_add_remote_input(dst_rb, p->body.input.start_frame + (int32_t)i, p->body.input.inputs[i]);
            }
        } else if (p->type == NET_PKT_CHECKSUM) {
            if (rb_record_remote_checksum(dst_rb, p->body.checksum.frame, p->body.checksum.checksum) == RB_ERR_DESYNC) {
                *out_desync = 1;
            }
        } else if (p->type == NET_PKT_PING) {
            net_udp_send_pong(dst, p->body.ping.timestamp_ms);
        }
        q->head = (q->head + 1) % LOOP_QUEUE_CAP;
        q->count--;
    }
}

static int test_udp_loopback_session(void) {
    enum { TOTAL_FRAMES = 180 };
    MockGameCtx ctx_host, ctx_cli;
    RBSession   rb_host, rb_cli;
    RBConfig    cfg_host, cfg_cli;
    NetUdp      udp_host, udp_cli;
    RBInput     p0[TOTAL_FRAMES], p1[TOTAL_FRAMES];
    LoopQueue   q_to_cli, q_to_host;
    BBRngStream loss_rng;
    uint16_t    host_port;
    uint32_t    t0;
    int         f;
    int         desync_host = 0;
    int         desync_cli  = 0;
    int         dropped_pkts = 0;
    uint32_t    host_cs = 0, cli_cs = 0;
    int         i;

    build_chaotic_inputs(p0, p1, TOTAL_FRAMES);
    memset(&q_to_cli, 0, sizeof(q_to_cli));
    memset(&q_to_host, 0, sizeof(q_to_host));
    bb_rng_stream_seed(&loss_rng, 0x1337);

    CHECK(net_udp_open(&udp_host, 0, 1) == NET_OK, "open host UDP");
    host_port = net_udp_get_local_port(&udp_host);
    CHECK(host_port > 0, "host ephemeral port");

    CHECK(net_udp_open(&udp_cli, 0, 0) == NET_OK, "open client UDP");
    CHECK(net_udp_set_peer(&udp_cli, "127.0.0.1", host_port) == NET_OK, "client set peer");

    mock_init(&ctx_host, 0x7777, 0x1111);
    mock_init(&ctx_cli,  0x7777, 0x2222); /* Intentionally different FX seed! Must STILL match sim! */

    memset(&cfg_host, 0, sizeof(cfg_host));
    cfg_host.callbacks.user       = &ctx_host;
    cfg_host.callbacks.save_state = mock_save_state;
    cfg_host.callbacks.load_state = mock_load_state;
    cfg_host.callbacks.step_frame = mock_step_frame;
    cfg_host.max_state_size       = sizeof(MockGameState);
    cfg_host.local_player         = 0;
    cfg_host.remote_player        = 1;
    cfg_host.rollback_window      = RB_DEFAULT_ROLLBACK;
    cfg_host.input_delay          = 1;

    cfg_cli = cfg_host;
    cfg_cli.callbacks.user = &ctx_cli;
    cfg_cli.local_player   = 1;
    cfg_cli.remote_player  = 0;

    CHECK(rb_init(&rb_host, &cfg_host) == RB_OK, "rb_host init");
    CHECK(rb_init(&rb_cli,  &cfg_cli)  == RB_OK, "rb_cli init");

    /* 1. Handshake: HELLO -> HELLO_ACK + PING -> PONG over real 127.0.0.1 UDP sockets. */
    t0 = net_udp_now_ms();
    udp_host.match_seed = 0x7777u;
    CHECK(net_udp_send_hello(&udp_cli, RB_DEFAULT_ROLLBACK, 1) == NET_OK, "send HELLO");

    for (i = 0; i < 50 && (udp_host.state != NET_STATE_CONNECTED || udp_cli.state != NET_STATE_CONNECTED); ++i) {
        net_udp_pump_session(&udp_host, &rb_host, net_udp_now_ms(), &desync_host);
        net_udp_pump_session(&udp_cli,  &rb_cli,  net_udp_now_ms(), &desync_cli);
    }
    CHECK(udp_host.state == NET_STATE_CONNECTED, "host connected");
    CHECK(udp_cli.state  == NET_STATE_CONNECTED, "client connected");
    CHECK(udp_cli.session_id == udp_host.session_id, "session_id match");
    CHECK(udp_cli.match_seed == 0x7777u, "match_seed match");

    CHECK(net_udp_send_ping(&udp_cli, t0) == NET_OK, "send PING");
    for (i = 0; i < 50 && !udp_cli.rtt_valid; ++i) {
        net_udp_pump_session(&udp_host, &rb_host, net_udp_now_ms(), &desync_host);
        net_udp_pump_session(&udp_cli,  &rb_cli,  net_udp_now_ms(), &desync_cli);
    }
    CHECK(udp_cli.rtt_valid, "RTT measurement valid");

    /* 2. Real UDP loopback race with simulated 3-tick latency & ~15% INPUT packet loss. */
    for (f = 0; f < TOTAL_FRAMES; ++f) {
        NetPacket pkt;
        int target_h;
        int target_c;

        target_h = rb_host.current_frame + rb_host.cfg.input_delay;
        target_c = rb_cli.current_frame  + rb_cli.cfg.input_delay;

        rb_add_local_input(&rb_host, p0[f]);
        rb_add_local_input(&rb_cli,  p1[f]);

        CHECK(net_udp_send_inputs(&udp_host, &rb_host, target_h) == NET_OK, "host send inputs");
        CHECK(net_udp_send_inputs(&udp_cli,  &rb_cli,  target_c) == NET_OK, "cli send inputs");

        /* Intercept actual UDP packets from WinSock2 sockets, drop ~15%, delay 3 ticks. */
        while (net_udp_poll(&udp_cli, &pkt) > 0) {
            if (pkt.type == NET_PKT_INPUT && bb_rng_stream_rand(&loss_rng, 0, 99) < 15) {
                dropped_pkts++;
            } else {
                lq_push(&q_to_cli, f + 3, &pkt);
            }
        }
        while (net_udp_poll(&udp_host, &pkt) > 0) {
            if (pkt.type == NET_PKT_INPUT && bb_rng_stream_rand(&loss_rng, 0, 99) < 15) {
                dropped_pkts++;
            } else {
                lq_push(&q_to_host, f + 3, &pkt);
            }
        }

        lq_flush(&q_to_cli,  f, &udp_cli,  &rb_cli,  &desync_cli);
        lq_flush(&q_to_host, f, &udp_host, &rb_host, &desync_host);

        CHECK(rb_step(&rb_host) == RB_OK, "host step");
        CHECK(rb_step(&rb_cli)  == RB_OK, "cli step");

        /* Send periodic CRC32 checksum verification over UDP. */
        if (rb_host.confirmed_frame > udp_host.last_sent_checksum_frame) {
            uint32_t cs = 0;
            if (rb_get_confirmed_checksum(&rb_host, rb_host.confirmed_frame, &cs) == RB_OK) {
                net_udp_send_checksum(&udp_host, rb_host.confirmed_frame, cs);
                udp_host.last_sent_checksum_frame = rb_host.confirmed_frame;
            }
        }
        if (rb_cli.confirmed_frame > udp_cli.last_sent_checksum_frame) {
            uint32_t cs = 0;
            if (rb_get_confirmed_checksum(&rb_cli, rb_cli.confirmed_frame, &cs) == RB_OK) {
                net_udp_send_checksum(&udp_cli, rb_cli.confirmed_frame, cs);
                udp_cli.last_sent_checksum_frame = rb_cli.confirmed_frame;
            }
        }

        if (desync_host || desync_cli) {
            fprintf(stderr, "   [UDP f=%d] desync_host=%d (f=%d loc=%08X rem=%08X) desync_cli=%d (f=%d loc=%08X rem=%08X)\n",
                    f, desync_host, rb_host.desync_frame, rb_host.desync_local_checksum, rb_host.desync_remote_checksum,
                    desync_cli, rb_cli.desync_frame, rb_cli.desync_local_checksum, rb_cli.desync_remote_checksum);
        }
        CHECK(!desync_host && !desync_cli, "unexpected desync during loopback");
    }

    /* Flush trailing delayed packets and confirm all frames. */
    for (i = 0; i < 10; ++i) {
        NetPacket pkt;
        while (net_udp_poll(&udp_cli, &pkt) > 0)  lq_push(&q_to_cli,  TOTAL_FRAMES + 10, &pkt);
        while (net_udp_poll(&udp_host, &pkt) > 0) lq_push(&q_to_host, TOTAL_FRAMES + 10, &pkt);
        lq_flush(&q_to_cli,  TOTAL_FRAMES + 10, &udp_cli,  &rb_cli,  &desync_cli);
        lq_flush(&q_to_host, TOTAL_FRAMES + 10, &udp_host, &rb_host, &desync_host);
        CHECK(rb_flush_rollbacks(&rb_host) == RB_OK, "host final flush");
        CHECK(rb_flush_rollbacks(&rb_cli)  == RB_OK, "cli final flush");
    }

    CHECK(!desync_host && !desync_cli, "desync after final flush");
    CHECK(rb_host.stats.rollbacks > 0 && rb_cli.stats.rollbacks > 0, "expected UDP rollbacks");
    CHECK(dropped_pkts > 0, "expected simulated packet loss > 0");

    /* Confirm both peers agree bit-for-bit on confirmed checksums! */
    {
        int32_t check_frame = rb_host.confirmed_frame;
        if (rb_cli.confirmed_frame < check_frame) {
            check_frame = rb_cli.confirmed_frame;
        }
        CHECK(check_frame >= TOTAL_FRAMES - 1, "expected almost all frames confirmed");
        CHECK(rb_get_confirmed_checksum(&rb_host, check_frame, &host_cs) == RB_OK, "host final cs");
        CHECK(rb_get_confirmed_checksum(&rb_cli,  check_frame, &cli_cs)  == RB_OK, "cli final cs");
        CHECK(host_cs == cli_cs, "host & client final checksums differ!");
        printf("   [UDP loopback] frames=%d confirmed=%d dropped=%d host_rb=%u cli_rb=%u rtt=%.2fms crc=0x%08X\n",
               TOTAL_FRAMES, check_frame + 1, dropped_pkts,
               rb_host.stats.rollbacks, rb_cli.stats.rollbacks, udp_cli.rtt_ms, host_cs);

        /* 3. Verify deliberate desync detection via CHECKSUM packet. */
        CHECK(net_udp_send_checksum(&udp_host, check_frame, host_cs ^ 0xDEAD0001u) == NET_OK, "send corrupt cs");
        for (i = 0; i < 20 && !desync_cli; ++i) {
            net_udp_pump_session(&udp_cli, &rb_cli, net_udp_now_ms(), &desync_cli);
        }
        CHECK(desync_cli == 1, "desync detection failed to catch corrupted checksum!");
    }

    /* 4. Clean disconnect packet. */
    CHECK(net_udp_send_disconnect(&udp_cli, 42) == NET_OK, "send disconnect");
    for (i = 0; i < 20 && udp_host.state != NET_STATE_DISCONNECTED; ++i) {
        net_udp_pump_session(&udp_host, &rb_host, net_udp_now_ms(), &desync_host);
    }
    CHECK(udp_host.state == NET_STATE_DISCONNECTED, "host did not receive disconnect");
    CHECK(udp_host.last_disconnect_reason == 42u, "disconnect reason mismatch");

    rb_shutdown(&rb_host);
    rb_shutdown(&rb_cli);
    net_udp_close(&udp_host);
    net_udp_close(&udp_cli);
    return 1;
}

/* -------------------------------------------------------------------------- */
/* Test 5: CLI option parser & packet round-trip validation                   */
/* -------------------------------------------------------------------------- */

static int test_cli_and_wire_codec(void) {
    NetCliOptions opts;
    char err[128];
    const char *argv_host[] = { "game.exe", "--host", "7777", "--delay", "2", "--rollback", "10" };
    const char *argv_join[] = { "game.exe", "--join", "127.0.0.1:7777", "--delay", "0", "--rollback", "12" };
    const char *argv_bad1[] = { "game.exe", "--host", "7777", "--join", "127.0.0.1:7777" };
    const char *argv_bad2[] = { "game.exe", "--join", "not_an_ip:7777" };
    const char *argv_bad3[] = { "game.exe", "--rollback", "99" };
    uint8_t buf[NET_MAX_PACKET_SIZE];
    NetPacket pkt, dec;
    size_t len;

    CHECK(net_parse_cli(7, argv_host, &opts, err, sizeof(err)) == NET_OK, "parse host");
    CHECK(opts.mode == NET_MODE_HOST && opts.listen_port == 7777 &&
          opts.input_delay == 2 && opts.rollback_window == 10, "host values");

    CHECK(net_parse_cli(7, argv_join, &opts, err, sizeof(err)) == NET_OK, "parse join");
    CHECK(opts.mode == NET_MODE_JOIN && strcmp(opts.join_ip, "127.0.0.1") == 0 &&
          opts.join_port == 7777 && opts.input_delay == 0 && opts.rollback_window == 12, "join values");

    CHECK(net_parse_cli(5, argv_bad1, &opts, err, sizeof(err)) != NET_OK, "reject host+join");
    CHECK(net_parse_cli(3, argv_bad2, &opts, err, sizeof(err)) != NET_OK, "reject bad ip");
    CHECK(net_parse_cli(3, argv_bad3, &opts, err, sizeof(err)) != NET_OK, "reject bad rollback");

    /* Verify exact INPUT packet size with 8 redundant frames. */
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_INPUT;
    pkt.session_id = 0x12345678u;
    pkt.body.input.seq = 9;
    pkt.body.input.current_frame = 42;
    pkt.body.input.remote_ack_frame = 40;
    pkt.body.input.start_frame = 35;
    pkt.body.input.frame_advantage = 0.5f;
    pkt.body.input.count = RB_REDUNDANT_INPUTS;
    pkt.body.input.inputs[7].buttons = RB_BTN_ACCEL | RB_BTN_WEAPON;
    pkt.body.input.inputs[7].steer = -42;
    pkt.body.input.inputs[7].throttle = 127;

    len = net_encode_packet(&pkt, buf, sizeof(buf));
    CHECK(len == NET_HEADER_SIZE + 21 + RB_REDUNDANT_INPUTS * 4, "encoded INPUT size");
    CHECK(net_decode_packet(buf, len, &dec) == NET_OK, "decode INPUT");
    CHECK(dec.session_id == 0x12345678u && dec.body.input.count == 8 &&
          rb_input_equal(dec.body.input.inputs[7], pkt.body.input.inputs[7]), "INPUT payload match");

    /* Reject truncated & bad-magic packets. */
    CHECK(net_decode_packet(buf, len - 1, &dec) == NET_ERR_BAD_PACKET, "reject truncated");
    buf[0] ^= 0xFFu;
    CHECK(net_decode_packet(buf, len, &dec) == NET_ERR_BAD_PACKET, "reject bad magic");
    return 1;
}

int main(void) {
    printf("=== Tricycle Racers Rollback Engine & UDP Test Suite ===\n");
    RUN_TEST(test_rng_exact_and_isolation);
    RUN_TEST(test_snapshot_ring_and_hashes);
    RUN_TEST(test_forced_rollback_recovery);
    RUN_TEST(test_udp_loopback_session);
    RUN_TEST(test_cli_and_wire_codec);
    printf("Result: %d/%d passed, %d failed\n",
           g_tests_run - g_tests_failed, g_tests_run, g_tests_failed);
    return (g_tests_failed == 0) ? 0 : 1;
}
