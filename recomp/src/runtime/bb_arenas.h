/*
 * bb_arenas.h - Deterministic 32-bit guest arena allocators and compact
 *               rollback snapshot/restore/hash for BBState.
 *
 * Manages BB_OBJ_BASE, BB_ARR_BASE, BB_STR_BASE, and BB_HEAP_BASE using
 * segregated free lists stored purely as 32-bit guest offsets inside
 * BBState::mem (zero raw host pointers inside guest memory).
 */

#ifndef BB_ARENAS_H
#define BB_ARENAS_H

#include "bb_api.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum BBArenaKind {
    BB_ARENA_OBJ  = 0,
    BB_ARENA_ARR  = 1,
    BB_ARENA_STR  = 2,
    BB_ARENA_HEAP = 3,
    BB_ARENA_COUNT = 4
} BBArenaKind;

/* Initialize arena metadata and zero high-water marks (call once at boot). */
void     bb_arenas_init(BBState *s);

/* Allocate/free 8-byte-aligned blocks inside the specified guest arena.
 * Returns 32-bit guest offset into s->mem, or 0 on OOM. */
uint32_t bb_arena_alloc(BBState *s, BBArenaKind kind, uint32_t size);
void     bb_arena_free(BBState *s, BBArenaKind kind, uint32_t addr);
uint32_t bb_arena_used(const BBState *s, BBArenaKind kind);

/* Snapshot / restore / checksum covering:
 *   - deterministic BBState scalars (sim_tick, sim_base_ms, g_sim_time_ms,
 *     sim_rng_state, fx_rng_state, arena high-water marks, inputs)
 *   - BB_DATA_BASE (full BB_MODULE_DATA_SIZE = 10,884 B)
 *   - active slices [BASE .. BASE + used) of OBJ, ARR, STR, HEAP arenas
 *   - free-list head pointers
 *   - optional s->cb.save_world / s->cb.load_world payload
 */
size_t   bb_sim_snapshot_size(const BBState *s);
size_t   bb_sim_save(const BBState *s, uint8_t *dst, size_t cap);
int      bb_sim_load(BBState *s, const uint8_t *src, size_t len);
uint64_t bb_sim_hash(const BBState *s);

/* Snapshot header magic & version */
#define BB_SNAP_MAGIC   0x42425331u  /* "BBS1" */

#ifdef __cplusplus
}
#endif

#endif /* BB_ARENAS_H */
