#include "bb_rng.h"

#include <stddef.h>

/* Exact float constants from TricycleRacers.exe .rdata (0x10100550, 0x10100554). */
static const float BB_RND_BASE  = 1.0f / 131072.0f; /* 0x37000000 = 0.5f / 65536.0f */
static const float BB_RND_SCALE = 1.0f / 65536.0f;  /* 0x37800000 */

static BBRngState g_default_rng = {
    { BB_RNG_DEFAULT_SEED },
    { BB_RNG_DEFAULT_SEED }
};
static BBRngState *g_bound_rng = NULL;
static int         g_active_stream = BB_RNG_STREAM_SIM;

static BBRngState *active_state(void) {
    return g_bound_rng ? g_bound_rng : &g_default_rng;
}

static BBRngStream *active_stream(void) {
    BBRngState *st = active_state();
    return (g_active_stream == BB_RNG_STREAM_FX) ? &st->fx : &st->sim;
}

void bb_rng_stream_seed(BBRngStream *rng, int32_t seed) {
    int32_t s;
    if (!rng) {
        return;
    }
    /* Match TricycleRacers.exe 0x10038BD0: seed &= 0x7FFFFFFF; if (seed == 0) seed = 1; */
    s = seed & BB_RNG_M;
    if (s == 0) {
        s = 1;
    }
    rng->state = s;
}

int32_t bb_rng_stream_get_seed(const BBRngStream *rng) {
    return rng ? rng->state : 0;
}

int32_t bb_rng_stream_step(BBRngStream *rng) {
    int32_t s;
    int32_t t;
    if (!rng) {
        return 0;
    }
    s = rng->state;
    if (s <= 0) {
        s = 1;
    }
    t = BB_RNG_A * (s % BB_RNG_Q) - BB_RNG_R * (s / BB_RNG_Q);
    if (t < 0) {
        t += BB_RNG_M;
    }
    if (t == 0) {
        t = 1;
    }
    rng->state = t;
    return t;
}

float bb_rng_stream_unit(BBRngStream *rng) {
    int32_t s = bb_rng_stream_step(rng);
    /* Match TricycleRacers.exe 0x10038AF5..0x10038B0F (16-bit fraction + half-LSB bias). */
    return (float)(s & 0xFFFF) * BB_RND_SCALE + BB_RND_BASE;
}

float bb_rng_stream_rnd(BBRngStream *rng, float from, float to) {
    float u = bb_rng_stream_unit(rng);
    return u * (to - from) + from;
}

int32_t bb_rng_stream_rand(BBRngStream *rng, int32_t from, int32_t to) {
    float u;
    int32_t span;
    if (to < from) {
        int32_t tmp = from;
        from = to;
        to = tmp;
    }
    u = bb_rng_stream_unit(rng);
    span = to - from + 1;
    return (int32_t)(u * (float)span) + from;
}

void bb_rng_init(BBRngState *rng, int32_t sim_seed, int32_t fx_seed) {
    if (!rng) {
        return;
    }
    bb_rng_stream_seed(&rng->sim, sim_seed);
    bb_rng_stream_seed(&rng->fx, fx_seed);
}

void bb_rng_seed_sim(BBRngState *rng, int32_t seed) {
    if (rng) {
        bb_rng_stream_seed(&rng->sim, seed);
    }
}

void bb_rng_seed_fx(BBRngState *rng, int32_t seed) {
    if (rng) {
        bb_rng_stream_seed(&rng->fx, seed);
    }
}

float bb_rng_rnd_sim(BBRngState *rng, float from, float to) {
    return bb_rng_stream_rnd(&rng->sim, from, to);
}

float bb_rng_rnd_fx(BBRngState *rng, float from, float to) {
    return bb_rng_stream_rnd(&rng->fx, from, to);
}

int32_t bb_rng_rand_sim(BBRngState *rng, int32_t from, int32_t to) {
    return bb_rng_stream_rand(&rng->sim, from, to);
}

int32_t bb_rng_rand_fx(BBRngState *rng, int32_t from, int32_t to) {
    return bb_rng_stream_rand(&rng->fx, from, to);
}

static void write_le32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t read_le32(const uint8_t *src) {
    return ((uint32_t)src[0]) |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

void bb_rng_save(const BBRngState *rng, uint8_t dst[BB_RNG_SERIALIZED_SIZE]) {
    if (!rng || !dst) {
        return;
    }
    write_le32(dst + 0, (uint32_t)rng->sim.state);
    write_le32(dst + 4, (uint32_t)rng->fx.state);
}

void bb_rng_load(BBRngState *rng, const uint8_t src[BB_RNG_SERIALIZED_SIZE]) {
    if (!rng || !src) {
        return;
    }
    rng->sim.state = (int32_t)read_le32(src + 0);
    rng->fx.state  = (int32_t)read_le32(src + 4);
}

void bb_rng_bind(BBRngState *rng) {
    g_bound_rng = rng;
}

int bb_rng_select(int stream_id) {
    int prev = g_active_stream;
    g_active_stream = (stream_id == BB_RNG_STREAM_FX) ? BB_RNG_STREAM_FX : BB_RNG_STREAM_SIM;
    return prev;
}

int bb_rng_active_stream(void) {
    return g_active_stream;
}

void bb_seed_rnd(int seed) {
    bb_rng_stream_seed(active_stream(), (int32_t)seed);
}

int bb_rnd_seed(void) {
    return (int)bb_rng_stream_get_seed(active_stream());
}

float bb_rnd(float a, float b) {
    return bb_rng_stream_rnd(active_stream(), a, b);
}

int bb_rand(int a, int b) {
    return (int)bb_rng_stream_rand(active_stream(), (int32_t)a, (int32_t)b);
}
