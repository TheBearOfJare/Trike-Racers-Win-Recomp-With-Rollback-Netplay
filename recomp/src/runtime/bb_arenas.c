/*
 * bb_arenas.c - Deterministic free-list arena allocators & rollback snapshots.
 *
 * Every allocation is preceded by an 8-byte header inside the guest arena:
 *   +0x00: uint32_t size   (usable payload bytes, 8-byte aligned)
 *   +0x04: uint32_t next   (next free block guest offset, or 0xFFFFFFFFu when live)
 *
 * Because headers and free-list head pointers live entirely in 32-bit guest
 * offsets, memcpy snapshot/restore works identically on x86 and x64 hosts.
 */

#include "bb_arenas.h"

#include <string.h>

#define BB_BLK_HDR_SIZE   8u
#define BB_BLK_LIVE_TAG   0xFFFFFFFFu

/* Store free-list heads in BB_RTDESC_BASE + 0x100 so they live inside mem
 * and are deterministically snapshotted too. */
#define BB_ARENA_META_OFF 0x00011100u

typedef struct ArenaSpec {
    uint32_t base;
    uint32_t size;
} ArenaSpec;

static const ArenaSpec kArenaSpecs[BB_ARENA_COUNT] = {
    { BB_OBJ_BASE,  BB_OBJ_SIZE  },
    { BB_ARR_BASE,  BB_ARR_SIZE  },
    { BB_STR_BASE,  BB_STR_SIZE  },
    { BB_HEAP_BASE, BB_HEAP_SIZE },
};

static uint32_t align8(uint32_t n) {
    if (n == 0u) return 8u;
    return (n + 7u) & ~7u;
}

static uint32_t *get_used_ptr(BBState *s, BBArenaKind kind) {
    switch (kind) {
    case BB_ARENA_OBJ:  return &s->arena.obj_used;
    case BB_ARENA_ARR:  return &s->arena.arr_used;
    case BB_ARENA_STR:  return &s->arena.str_used;
    case BB_ARENA_HEAP: return &s->arena.heap_used;
    default:            return NULL;
    }
}

static uint32_t get_used_const(const BBState *s, BBArenaKind kind) {
    switch (kind) {
    case BB_ARENA_OBJ:  return s->arena.obj_used;
    case BB_ARENA_ARR:  return s->arena.arr_used;
    case BB_ARENA_STR:  return s->arena.str_used;
    case BB_ARENA_HEAP: return s->arena.heap_used;
    default:            return 0u;
    }
}

static uint32_t free_head_addr(BBArenaKind kind) {
    return BB_ARENA_META_OFF + ((uint32_t)kind * 4u);
}

void bb_arenas_init(BBState *s) {
    s->arena.data_used = BB_MODULE_DATA_SIZE;
    s->arena.obj_used  = 0u;
    s->arena.arr_used  = 0u;
    s->arena.str_used  = 0u;
    s->arena.heap_used = 0u;
    for (int i = 0; i < BB_ARENA_COUNT; ++i) {
        bb_w32(s, free_head_addr((BBArenaKind)i), 0u);
    }
}

uint32_t bb_arena_used(const BBState *s, BBArenaKind kind) {
    return get_used_const(s, kind);
}

uint32_t bb_arena_alloc(BBState *s, BBArenaKind kind, uint32_t size) {
    if ((int)kind < 0 || kind >= BB_ARENA_COUNT) return 0u;
    const ArenaSpec *sp = &kArenaSpecs[kind];
    uint32_t need = align8(size);
    uint32_t head_a = free_head_addr(kind);

    /* First-fit search in free list (deterministic order). */
    uint32_t prev = 0u;
    uint32_t cur  = bb_r32(s, head_a);
    while (cur != 0u) {
        uint32_t bsz  = bb_r32(s, cur);
        uint32_t next = bb_r32(s, cur + 4u);
        if (bsz >= need) {
            /* Split block if remainder holds header + >= 8 bytes payload. */
            if (bsz >= need + BB_BLK_HDR_SIZE + 8u) {
                uint32_t rem_addr = cur + BB_BLK_HDR_SIZE + need;
                uint32_t rem_sz   = bsz - need - BB_BLK_HDR_SIZE;
                bb_w32(s, rem_addr, rem_sz);
                bb_w32(s, rem_addr + 4u, next);
                if (prev == 0u) bb_w32(s, head_a, rem_addr);
                else            bb_w32(s, prev + 4u, rem_addr);
                bb_w32(s, cur, need);
            } else {
                if (prev == 0u) bb_w32(s, head_a, next);
                else            bb_w32(s, prev + 4u, next);
            }
            bb_w32(s, cur + 4u, BB_BLK_LIVE_TAG);
            uint32_t payload = cur + BB_BLK_HDR_SIZE;
            memset(s->mem + payload, 0, need);
            return payload;
        }
        prev = cur;
        cur  = next;
    }

    /* Bump allocate from high-water mark. */
    uint32_t *used = get_used_ptr(s, kind);
    uint32_t total = BB_BLK_HDR_SIZE + need;
    if (*used > sp->size || total > sp->size - *used) {
        if (s->cb.on_runtime_error) {
            s->cb.on_runtime_error(s, "BB guest arena out of memory");
        }
        return 0u;
    }
    uint32_t blk = sp->base + *used;
    *used += total;
    bb_w32(s, blk, need);
    bb_w32(s, blk + 4u, BB_BLK_LIVE_TAG);
    uint32_t payload = blk + BB_BLK_HDR_SIZE;
    memset(s->mem + payload, 0, need);
    return payload;
}

void bb_arena_free(BBState *s, BBArenaKind kind, uint32_t addr) {
    if (addr == 0u || (int)kind < 0 || kind >= BB_ARENA_COUNT) return;
    const ArenaSpec *sp = &kArenaSpecs[kind];
    uint32_t used = get_used_const(s, kind);
    if (addr < sp->base + BB_BLK_HDR_SIZE || addr >= sp->base + used) return;

    uint32_t blk = addr - BB_BLK_HDR_SIZE;
    uint32_t tag = bb_r32(s, blk + 4u);
    if (tag != BB_BLK_LIVE_TAG) return; /* guard double-free */

    /* Push onto free list head (O(1), deterministic LIFO order). */
    uint32_t head_a = free_head_addr(kind);
    uint32_t old_head = bb_r32(s, head_a);
    bb_w32(s, blk + 4u, old_head);
    bb_w32(s, head_a, blk);
}

/* -------------------------------------------------------------------------- */
/* Compact Snapshot / Restore / FNV-1a Hash                                   */
/* -------------------------------------------------------------------------- */

typedef struct SnapHeader {
    uint32_t magic;
    uint32_t data_used;
    uint32_t obj_used;
    uint32_t arr_used;
    uint32_t str_used;
    uint32_t heap_used;
    uint32_t free_heads[BB_ARENA_COUNT];
    uint32_t sim_tick;
    int32_t  sim_base_ms;
    int32_t  g_sim_time_ms;
    uint32_t sim_rng_state;
    uint32_t fx_rng_state;
    uint32_t world_bytes;
    BBPlayerInput inputs[2];
} SnapHeader;

size_t bb_sim_snapshot_size(const BBState *s) {
    size_t sz = sizeof(SnapHeader);
    sz += (size_t)s->arena.data_used;
    sz += (size_t)s->arena.obj_used;
    sz += (size_t)s->arena.arr_used;
    sz += (size_t)s->arena.str_used;
    sz += (size_t)s->arena.heap_used;
    if (s->cb.save_world) {
        sz += s->cb.save_world((BBState *)s, NULL, 0u);
    }
    return sz;
}

size_t bb_sim_save(const BBState *s, uint8_t *dst, size_t cap) {
    size_t base_sz = sizeof(SnapHeader)
                   + (size_t)s->arena.data_used
                   + (size_t)s->arena.obj_used
                   + (size_t)s->arena.arr_used
                   + (size_t)s->arena.str_used
                   + (size_t)s->arena.heap_used;
    if (!dst || cap < base_sz) return 0u;

    size_t off = sizeof(SnapHeader);
    memcpy(dst + off, s->mem + BB_DATA_BASE, s->arena.data_used); off += s->arena.data_used;
    memcpy(dst + off, s->mem + BB_OBJ_BASE,  s->arena.obj_used);  off += s->arena.obj_used;
    memcpy(dst + off, s->mem + BB_ARR_BASE,  s->arena.arr_used);  off += s->arena.arr_used;
    memcpy(dst + off, s->mem + BB_STR_BASE,  s->arena.str_used);  off += s->arena.str_used;
    memcpy(dst + off, s->mem + BB_HEAP_BASE, s->arena.heap_used); off += s->arena.heap_used;

    uint32_t world_bytes = 0u;
    if (s->cb.save_world) {
        size_t w = s->cb.save_world((BBState *)s, dst + off, cap - off);
        if (w == 0u && s->cb.save_world((BBState *)s, NULL, 0u) > 0u) {
            return 0u; /* buffer too small for world payload */
        }
        world_bytes = (uint32_t)w;
        off += w;
    }

    SnapHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic         = BB_SNAP_MAGIC;
    hdr.data_used     = s->arena.data_used;
    hdr.obj_used      = s->arena.obj_used;
    hdr.arr_used      = s->arena.arr_used;
    hdr.str_used      = s->arena.str_used;
    hdr.heap_used     = s->arena.heap_used;
    for (int i = 0; i < BB_ARENA_COUNT; ++i) {
        hdr.free_heads[i] = bb_r32(s, free_head_addr((BBArenaKind)i));
    }
    hdr.sim_tick      = s->sim_tick;
    hdr.sim_base_ms   = s->sim_base_ms;
    hdr.g_sim_time_ms = s->g_sim_time_ms;
    hdr.sim_rng_state = s->sim_rng_state;
    hdr.fx_rng_state  = s->fx_rng_state;
    hdr.world_bytes   = world_bytes;
    hdr.inputs[0]     = s->inputs[0];
    hdr.inputs[1]     = s->inputs[1];
    memcpy(dst, &hdr, sizeof(hdr));
    return off;
}

int bb_sim_load(BBState *s, const uint8_t *src, size_t len) {
    if (!src || len < sizeof(SnapHeader)) return 0;
    SnapHeader hdr;
    memcpy(&hdr, src, sizeof(hdr));
    if (hdr.magic != BB_SNAP_MAGIC) return 0;
    if (hdr.data_used > BB_DATA_SIZE || hdr.obj_used > BB_OBJ_SIZE ||
        hdr.arr_used > BB_ARR_SIZE || hdr.str_used > BB_STR_SIZE ||
        hdr.heap_used > BB_HEAP_SIZE) {
        return 0;
    }

    size_t need = sizeof(SnapHeader)
                + (size_t)hdr.data_used
                + (size_t)hdr.obj_used
                + (size_t)hdr.arr_used
                + (size_t)hdr.str_used
                + (size_t)hdr.heap_used
                + (size_t)hdr.world_bytes;
    if (len < need) return 0;

    size_t off = sizeof(SnapHeader);
    memcpy(s->mem + BB_DATA_BASE, src + off, hdr.data_used); off += hdr.data_used;
    memcpy(s->mem + BB_OBJ_BASE,  src + off, hdr.obj_used);  off += hdr.obj_used;
    memcpy(s->mem + BB_ARR_BASE,  src + off, hdr.arr_used);  off += hdr.arr_used;
    memcpy(s->mem + BB_STR_BASE,  src + off, hdr.str_used);  off += hdr.str_used;
    memcpy(s->mem + BB_HEAP_BASE, src + off, hdr.heap_used); off += hdr.heap_used;

    s->arena.data_used = hdr.data_used;
    s->arena.obj_used  = hdr.obj_used;
    s->arena.arr_used  = hdr.arr_used;
    s->arena.str_used  = hdr.str_used;
    s->arena.heap_used = hdr.heap_used;
    for (int i = 0; i < BB_ARENA_COUNT; ++i) {
        bb_w32(s, free_head_addr((BBArenaKind)i), hdr.free_heads[i]);
    }
    s->sim_tick      = hdr.sim_tick;
    s->sim_base_ms   = hdr.sim_base_ms;
    s->g_sim_time_ms = hdr.g_sim_time_ms;
    s->sim_rng_state = hdr.sim_rng_state;
    s->fx_rng_state  = hdr.fx_rng_state;
    s->inputs[0]     = hdr.inputs[0];
    s->inputs[1]     = hdr.inputs[1];

    if (hdr.world_bytes > 0u) {
        if (!s->cb.load_world || !s->cb.load_world(s, src + off, hdr.world_bytes)) {
            return 0;
        }
    }
    return 1;
}

static uint64_t fnv1a_update(uint64_t h, const void *data, size_t n) {
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

uint64_t bb_sim_hash(const BBState *s) {
    uint64_t h = 14695981039346656037ULL;
    h = fnv1a_update(h, &s->sim_tick,      sizeof(s->sim_tick));
    h = fnv1a_update(h, &s->g_sim_time_ms, sizeof(s->g_sim_time_ms));
    h = fnv1a_update(h, &s->sim_rng_state, sizeof(s->sim_rng_state));
    h = fnv1a_update(h, &s->arena,         sizeof(s->arena));
    h = fnv1a_update(h, s->mem + BB_ARENA_META_OFF, BB_ARENA_COUNT * 4u);
    h = fnv1a_update(h, s->mem + BB_DATA_BASE, s->arena.data_used);
    h = fnv1a_update(h, s->mem + BB_OBJ_BASE,  s->arena.obj_used);
    h = fnv1a_update(h, s->mem + BB_ARR_BASE,  s->arena.arr_used);
    h = fnv1a_update(h, s->mem + BB_STR_BASE,  s->arena.str_used);
    h = fnv1a_update(h, s->mem + BB_HEAP_BASE, s->arena.heap_used);
    return h;
}

/* bb_api.h thin wrappers */
size_t bb_sim_snapshot_save(const BBState *s, uint8_t *dst, size_t cap) {
    return bb_sim_save(s, dst, cap);
}

int bb_sim_snapshot_load(BBState *s, const uint8_t *src, size_t len) {
    return bb_sim_load(s, src, len);
}
