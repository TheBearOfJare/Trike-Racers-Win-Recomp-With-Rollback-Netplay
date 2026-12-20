/*
 * bb_math.h - Deterministic IEEE 754 float math, Blitz3D Park-Miller RNG
 *             with dual isolated streams (sim vs fx), and virtualized clock.
 */

#ifndef BB_MATH_H
#define BB_MATH_H

#include "bb_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Internal __bb* math helpers */
int32_t bb_abs_i(int32_t x);
float   bb_fabs_f(float x);
int32_t bb_sgn_i(int32_t x);
float   bb_fsgn_f(float x);
int32_t bb_mod_i(int32_t x, int32_t y);
float   bb_fmod_f(float x, float y);
float   bb_fpow_f(float x, float y);

/* Degree-based Blitz3D trig & float math */
float   bb_sin(float deg);
float   bb_cos(float deg);
float   bb_tan(float deg);
float   bb_asin(float x);
float   bb_acos(float x);
float   bb_atan(float x);
float   bb_atan2(float y, float x);
float   bb_sqr(float x);
float   bb_floor(float x);
float   bb_ceil(float x);
float   bb_log(float x);
float   bb_log10(float x);
float   bb_exp(float x);

/* Exact Blitz3D Park-Miller LCG (a=48271, q=44488, r=3399, m=2147483647)
 * with stream isolation: set use_fx=1 inside cosmetic code (particles/trees)
 * so mid-race SeedRnd(tree\seed) never perturbs sim_rng_state. */
void    bb_rng_use_fx(BBState *s, int use_fx);
int     bb_rng_is_fx(const BBState *s);
void    bb_math_seed_rnd(BBState *s, int32_t seed);
float   bb_math_rnd(BBState *s, float from, float to);
int32_t bb_math_rand(BBState *s, int32_t from, int32_t to);

/* Virtualized clock: returns s->g_sim_time_ms during sim step, else host ms. */
int32_t bb_millisecs(BBState *s);

#ifdef __cplusplus
}
#endif

#endif /* BB_MATH_H */
