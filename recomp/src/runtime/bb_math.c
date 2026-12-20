/*
 * bb_math.c - Deterministic IEEE 754 float math, isolated Park-Miller RNG,
 *             and virtualized simulation clock matching Blitz3D v1.90.
 */

#include "bb_math.h"
#include "bb_subsystems.h"

#include <math.h>

static const float BB_PI     = 3.14159265358979323846f;
static const float BB_DTOR   = 0.01745329251994329577f; /* PI / 180 */
static const float BB_RTOD   = 57.2957795130823208768f; /* 180 / PI */

/* Park-Miller constants verified in TricycleRacers.exe at 0x10038AA0 */
#define BB_RND_A  48271
#define BB_RND_M  2147483647
#define BB_RND_Q  44488
#define BB_RND_R  3399

static const float BB_INV_65536 = 1.0f / 65536.0f;

/* Store per-state fx-stream toggle in pad_mode bit 0 so zero ABI change. */
#define BB_PAD_MODE_FX_RNG 0x01u

int32_t bb_abs_i(int32_t x) { return x < 0 ? -x : x; }
float   bb_fabs_f(float x)  { return x < 0.0f ? -x : x; }
int32_t bb_sgn_i(int32_t x) { return x > 0 ? 1 : (x < 0 ? -1 : 0); }
float   bb_fsgn_f(float x)  { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }

int32_t bb_mod_i(int32_t x, int32_t y) {
    if (y == 0) return 0;
    return x % y;
}

float bb_fmod_f(float x, float y) {
    if (y == 0.0f) return 0.0f;
    return fmodf(x, y);
}

float bb_fpow_f(float x, float y) {
    return powf(x, y);
}

float bb_sin(float deg)          { return sinf(deg * BB_DTOR); }
float bb_cos(float deg)          { return cosf(deg * BB_DTOR); }
float bb_tan(float deg)          { return tanf(deg * BB_DTOR); }
float bb_asin(float x)           { return asinf(x) * BB_RTOD; }
float bb_acos(float x)           { return acosf(x) * BB_RTOD; }
float bb_atan(float x)           { return atanf(x) * BB_RTOD; }
float bb_atan2(float y, float x) { return atan2f(y, x) * BB_RTOD; }
float bb_sqr(float x)            { return x <= 0.0f ? 0.0f : sqrtf(x); }
float bb_floor(float x)          { return floorf(x); }
float bb_ceil(float x)           { return ceilf(x); }
float bb_log(float x)            { return logf(x); }
float bb_log10(float x)          { return log10f(x); }
float bb_exp(float x)            { return expf(x); }

/* -------------------------------------------------------------------------- */
/* Park-Miller LCG (exact match to TricycleRacers.exe 0x10038AA0)             */
/* -------------------------------------------------------------------------- */

void bb_rng_use_fx(BBState *s, int use_fx) {
    if (use_fx) s->pad_mode |= BB_PAD_MODE_FX_RNG;
    else        s->pad_mode &= (uint8_t)(0xFFu ^ BB_PAD_MODE_FX_RNG);
}

int bb_rng_is_fx(const BBState *s) {
    return (s->pad_mode & BB_PAD_MODE_FX_RNG) != 0u;
}

static uint32_t *active_rng(BBState *s) {
    return bb_rng_is_fx(s) ? &s->fx_rng_state : &s->sim_rng_state;
}

static float next_rnd_unit(uint32_t *state_ptr) {
    int32_t state = (int32_t)(*state_ptr);
    if (state == 0) state = 0x1234;
    state = BB_RND_A * (state % BB_RND_Q) - BB_RND_R * (state / BB_RND_Q);
    if (state < 0) state += BB_RND_M;
    *state_ptr = (uint32_t)state;
    return (float)(state & 0xFFFF) * BB_INV_65536 + (0.5f * BB_INV_65536);
}

void bb_math_seed_rnd(BBState *s, int32_t seed) {
    int32_t v = seed & 0x7FFFFFFF;
    if (v == 0 || v == BB_RND_M) v = 0x1234;
    *active_rng(s) = (uint32_t)v;
}

float bb_math_rnd(BBState *s, float from, float to) {
    (void)BB_PI;
    return next_rnd_unit(active_rng(s)) * (to - from) + from;
}

int32_t bb_math_rand(BBState *s, int32_t from, int32_t to) {
    if (to < from) {
        int32_t t = from; from = to; to = t;
    }
    return (int32_t)(next_rnd_unit(active_rng(s)) * (float)(to - from + 1)) + from;
}

int32_t bb_millisecs(BBState *s) {
    if (s->in_sim_step) {
        return s->g_sim_time_ms;
    }
    if (s->cb.get_time_ms) {
        return s->cb.get_time_ms(s);
    }
    return (int32_t)bb_plat_monotonic_ms();
}
