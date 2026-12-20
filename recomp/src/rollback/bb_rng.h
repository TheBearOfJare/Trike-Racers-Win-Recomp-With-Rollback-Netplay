#ifndef BB_RNG_H
#define BB_RNG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Blitz3D v1.90 Park-Miller LCG constants (verified at TricycleRacers.exe 0x10038AA0). */
#define BB_RNG_A            48271
#define BB_RNG_Q            44488
#define BB_RNG_R            3399
#define BB_RNG_M            2147483647
#define BB_RNG_DEFAULT_SEED 0x1234

#define BB_RNG_STREAM_SIM   0
#define BB_RNG_STREAM_FX    1

#define BB_RNG_SERIALIZED_SIZE 8u

typedef struct BBRngStream {
    int32_t state;
} BBRngStream;

/*
 * Dual isolated PRNG streams:
 *   sim - authoritative gameplay simulation stream (snapshotted for rollback).
 *   fx  - visual/tree/particle stream (isolated so mid-race SeedRnd(tree\seed)
 *         cannot perturb gameplay determinism).
 */
typedef struct BBRngState {
    BBRngStream sim;
    BBRngStream fx;
} BBRngState;

/* Single-stream operations (exact match to Blitz3D SeedRnd / RndSeed / Rnd / Rand). */
void    bb_rng_stream_seed(BBRngStream *rng, int32_t seed);
int32_t bb_rng_stream_get_seed(const BBRngStream *rng);
int32_t bb_rng_stream_step(BBRngStream *rng);
float   bb_rng_stream_unit(BBRngStream *rng);
float   bb_rng_stream_rnd(BBRngStream *rng, float from, float to);
int32_t bb_rng_stream_rand(BBRngStream *rng, int32_t from, int32_t to);

/* Dual-stream context operations. */
void    bb_rng_init(BBRngState *rng, int32_t sim_seed, int32_t fx_seed);
void    bb_rng_seed_sim(BBRngState *rng, int32_t seed);
void    bb_rng_seed_fx(BBRngState *rng, int32_t seed);
float   bb_rng_rnd_sim(BBRngState *rng, float from, float to);
float   bb_rng_rnd_fx(BBRngState *rng, float from, float to);
int32_t bb_rng_rand_sim(BBRngState *rng, int32_t from, int32_t to);
int32_t bb_rng_rand_fx(BBRngState *rng, int32_t from, int32_t to);

/* Deterministic little-endian serialization (8 bytes: sim state, then fx state). */
void bb_rng_save(const BBRngState *rng, uint8_t dst[BB_RNG_SERIALIZED_SIZE]);
void bb_rng_load(BBRngState *rng, const uint8_t src[BB_RNG_SERIALIZED_SIZE]);

/*
 * Process-global convenience wrappers matching Blitz3D naming.
 * Call bb_rng_bind() to point at a session-owned BBRngState, or leave unbound
 * to use the built-in static default state. Use bb_rng_select(BB_RNG_STREAM_FX)
 * while inside visual-only code (e.g., _ftreeupdate, particle rendering) so
 * SeedRnd/Rnd/Rand calls touch only fx_rng and never desync sim_rng.
 */
void    bb_rng_bind(BBRngState *rng);
int     bb_rng_select(int stream_id);
int     bb_rng_active_stream(void);
void    bb_seed_rnd(int seed);
int     bb_rnd_seed(void);
float   bb_rnd(float a, float b);
int     bb_rand(int a, int b);

#ifdef __cplusplus
}
#endif

#endif /* BB_RNG_H */
