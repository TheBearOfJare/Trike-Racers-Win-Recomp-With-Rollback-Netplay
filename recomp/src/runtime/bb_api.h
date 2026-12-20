/*
 * bb_api.h - Frozen C11/C++17 ABI contract between statically lifted
 *            TricycleRacers.exe BBModule (#1111) code and the native
 *            Win10/11 deterministic runtime.
 *
 * Design invariants:
 *   1. Host-pointer free guest memory: ALL pointers inside registers,
 *      stack, globals, arrays, BBObj, and BBStr are 32-bit offsets into
 *      BBState::mem. Identical layout on x86 and x64 hosts.
 *   2. Exact x87 _PC_24 semantics: Blitz3D v1.90 runs with
 *      _control87(0x000A001F, 0x000FFFFF) (_PC_24 | _RC_NEAR | _MCW_EM).
 *      Use bb_f24() after arithmetic when emulating x87 24-bit rounding.
 *   3. Callee-cleanup (__stdcall) convention: both internal #1111 _f*
 *      functions and all 250 imported Blitz3D runtime symbols pass args
 *      at ascending stack addresses ([esp+0]=arg0, [esp+4]=arg1, ...),
 *      clean up args in callee, return int/ptr in eax and float in st(0).
 *   4. Rollback-ready: sim state (compact data + arena high-water slices
 *      + RNG/clock state) is strictly separated from gfx/audio host state.
 */

#ifndef BB_API_H
#define BB_API_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/* Fixed 32-bit Guest Virtual Address Map (offsets inside BBState::mem)       */
/* -------------------------------------------------------------------------- */

#define BB_MODULE_DATA_START  0x000528F0u  /* First data byte in #1111 blob    */
#define BB_MODULE_DATA_SIZE   0x00002A84u  /* 10,884 B (..0x55373 incl __DATA) */
#define BB_MODULE_LIBS_OFF    0x0005503Cu  /* Empty __LIBS marker (4 bytes)    */
#define BB_MODULE_DDATA_OFF   0x00055040u  /* __DATA table (820 B, 102 ints)   */

#define BB_NULL_GUARD_BASE    0x00000000u
#define BB_NULL_GUARD_SIZE    0x00001000u  /* 4 KB guard (0 == NULL)           */

#define BB_DATA_BASE          0x00001000u
#define BB_DATA_SIZE          0x00010000u  /* 64 KB static data/globals/types  */

#define BB_RTDESC_BASE        0x00011000u
#define BB_RTDESC_SIZE        0x00001000u  /* 4 KB __bbInt/Flt/StrType descs   */

#define BB_STACK_BASE         0x00012000u
#define BB_STACK_SIZE         0x00100000u  /* 1 MB guest call stack            */
#define BB_STACK_TOP          (BB_STACK_BASE + BB_STACK_SIZE - 0x10u)

#define BB_OBJ_BASE           0x00112000u
#define BB_OBJ_SIZE           0x00800000u  /* 8 MB arena for BBObj instances   */

#define BB_ARR_BASE           0x00912000u
#define BB_ARR_SIZE           0x00400000u  /* 4 MB arena for array storage     */

#define BB_STR_BASE           0x00D12000u
#define BB_STR_SIZE           0x00400000u  /* 4 MB arena for BBStr buffers     */

#define BB_HEAP_BASE          0x01112000u
#define BB_HEAP_SIZE          0x00800000u  /* 8 MB general sim heap            */

#define BB_GFX_BASE           0x01912000u
#define BB_GFX_SIZE           0x00800000u  /* 8 MB non-rollback gfx arena      */

#define BB_MEM_SIZE           (BB_GFX_BASE + BB_GFX_SIZE) /* 0x02112000 (~33 MB) */

/* Convert an original #1111 data offset (0x528F0..0x55373) to guest addr. */
#define BB_DATA_ADDR(orig_off) \
    (BB_DATA_BASE + ((uint32_t)(orig_off) - BB_MODULE_DATA_START))

/* Fixed guest addresses for the 3 abs-referenced Blitz3D type descriptors. */
#define BB_TYPE_INT_ADDR      (BB_RTDESC_BASE + 0x000u)
#define BB_TYPE_FLT_ADDR      (BB_RTDESC_BASE + 0x040u)
#define BB_TYPE_STR_ADDR      (BB_RTDESC_BASE + 0x080u)

/* Fixed Blitz3D runtime constants verified in TricycleRacers.exe. */
#define BB_SIM_HZ             50u
#define BB_SIM_TICK_MS        20u
#define BB_FPU_CW_DEFAULT     0x007Fu  /* x87 _PC_24, _RC_NEAR, all masked */
#define BB_FPU_CW_EXIT        0x027Fu  /* x87 _PC_53, _RC_NEAR, all masked */

/* -------------------------------------------------------------------------- */
/* Blitz3D Guest Struct Offsets (verified against TricycleRacers.exe)         */
/* -------------------------------------------------------------------------- */

/* BBObj (20 bytes) */
#define BB_OBJ_OFF_FIELDS     0x00u    /* uint32_t: guest offset to fields */
#define BB_OBJ_OFF_NEXT       0x04u    /* uint32_t: next BBObj* in list    */
#define BB_OBJ_OFF_PREV       0x08u    /* uint32_t: prev BBObj* in list    */
#define BB_OBJ_OFF_TYPE       0x0Cu    /* uint32_t: owning BBType*         */
#define BB_OBJ_OFF_REFCNT     0x10u    /* int32_t:  reference count        */
#define BB_OBJ_HEADER_SIZE    0x14u

/* BBType (44 bytes): { int32 kind; BBObj used; BBObj free; } */
#define BB_TYPE_OFF_KIND      0x00u    /* int32_t: 1=int,2=flt,3=str,5=obj */
#define BB_TYPE_OFF_USED      0x04u    /* BBObj sentinel (20 bytes)        */
#define BB_TYPE_OFF_FREE      0x18u    /* BBObj sentinel (20 bytes)        */
#define BB_TYPE_HEADER_SIZE   0x2Cu

/* BBArray header: { uint32 data; uint32 elem_type; int32 dims; int32 scales[dims]; } */
#define BB_ARR_OFF_DATA       0x00u
#define BB_ARR_OFF_TYPE       0x04u
#define BB_ARR_OFF_DIMS       0x08u
#define BB_ARR_OFF_SCALES     0x0Cu

/* BBStr descriptor (12 bytes): { uint32 flags_or_next; uint32 data_off; uint32 len; } */
#define BB_STR_OFF_NEXT       0x00u
#define BB_STR_OFF_DATA       0x04u
#define BB_STR_OFF_LEN        0x08u
#define BB_STR_HEADER_SIZE    0x0Cu

/* -------------------------------------------------------------------------- */
/* Rollback Arena & Host Callback Contract                                    */
/* -------------------------------------------------------------------------- */

typedef struct BBArenaWatermark {
    uint32_t data_used;   /* active bytes from BB_DATA_BASE  */
    uint32_t obj_used;    /* active bytes from BB_OBJ_BASE   */
    uint32_t arr_used;    /* active bytes from BB_ARR_BASE   */
    uint32_t str_used;    /* active bytes from BB_STR_BASE   */
    uint32_t heap_used;   /* active bytes from BB_HEAP_BASE  */
} BBArenaWatermark;

/* Per-frame deterministic player input snapshot (compact for UDP). */
typedef struct BBPlayerInput {
    int8_t  steer;        /* -127..+127 (left..right) */
    int8_t  throttle;     /* -127..+127 (brake..gas)  */
    uint8_t buttons;      /* bit0=fire, bit1=alt/jump, bit2=respawn, bit3=pause */
    uint8_t reserved;
} BBPlayerInput;

/* Optional host hooks for determinism, rollback & platform integration. */
typedef struct BBState BBState;

typedef struct BBHostCallbacks {
    void    (*on_rt_call)(BBState *s, int sym_id);
    int32_t (*get_time_ms)(BBState *s);
    void    (*poll_input)(BBState *s, int player_idx, BBPlayerInput *out);
    size_t  (*save_world)(BBState *s, uint8_t *dst, size_t cap);
    int     (*load_world)(BBState *s, const uint8_t *src, size_t len);
    void    (*on_frame_flip)(BBState *s, int mode);
    void    (*on_runtime_error)(BBState *s, const char *msg);
} BBHostCallbacks;

/* -------------------------------------------------------------------------- */
/* Core Virtual CPU / Runtime State                                           */
/* -------------------------------------------------------------------------- */

struct BBState {
    /* 32-bit x86 integer registers */
    uint32_t eax;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
    uint32_t esi;
    uint32_t edi;
    uint32_t ebp;
    uint32_t esp;

    /* x86 EFLAGS subset used by Blitz3D #1111 codegen */
    uint8_t  cf;
    uint8_t  zf;
    uint8_t  sf;
    uint8_t  of;
    uint8_t  pf;
    uint8_t  pad_flags[3];

    /* x87 8-deep FPU stack (ring buffer indexed by fpu_top) */
    double   st[8];
    int32_t  fpu_top;
    uint16_t fpu_cw;
    uint16_t fpu_sw;

    /* Guest memory arena (32-bit offsets only; zero host pointers inside) */
    uint8_t *mem;
    uint32_t mem_size;

    /* Sim arena high-water marks (for compact memcpy rollback snapshots) */
    BBArenaWatermark arena;

    /* Deterministic clock & isolated RNG streams */
    uint32_t sim_tick;        /* increments once per 50 Hz fixed step */
    int32_t  sim_base_ms;     /* virtual clock base for current race  */
    int32_t  g_sim_time_ms;   /* sim_base_ms + sim_tick * 20          */
    uint32_t sim_rng_state;   /* Park-Miller LCG (gameplay stream)    */
    uint32_t fx_rng_state;    /* Park-Miller LCG (particles/trees)    */

    /* Execution mode flags */
    uint8_t  in_sim_step;     /* 1 inside _fgameupdate / UpdateWorld  */
    uint8_t  is_replay;       /* 1 during rollback re-simulation      */
    uint8_t  should_quit;     /* 1 when _fend requested               */
    uint8_t  pad_mode;

    /* Active 2-player inputs for the current simulation tick */
    BBPlayerInput inputs[2];

    /* Opaque host runtime context & callback table (NOT snapshotted) */
    void *host;
    BBHostCallbacks cb;
};

/* -------------------------------------------------------------------------- */
/* Runtime Dispatch & Lifecycle API                                           */
/* -------------------------------------------------------------------------- */

int    bb_state_init(BBState *s, uint32_t mem_size);
void   bb_state_destroy(BBState *s);
void   bb_rt_call(BBState *s, int sym_id);

/* Compact rollback snapshot helpers covering BBState sim fields,
 * active sim arenas (data/obj/arr/str/heap), and host world state. */
size_t bb_sim_snapshot_save(const BBState *s, uint8_t *dst, size_t cap);
int    bb_sim_snapshot_load(BBState *s, const uint8_t *src, size_t len);

/* -------------------------------------------------------------------------- */
/* Inline Guest Memory Helpers (strict-aliasing & unaligned-access safe)      */
/* -------------------------------------------------------------------------- */

#ifdef BB_DEBUG_MEM
#include <stdlib.h>
static inline void bb_check_bounds(const BBState *s, uint32_t addr, uint32_t n) {
    if (addr < BB_NULL_GUARD_SIZE || addr > s->mem_size || n > s->mem_size - addr) {
        if (s->cb.on_runtime_error) {
            s->cb.on_runtime_error((BBState *)s, "Guest memory access out of bounds");
        }
        abort();
    }
}
#else
static inline void bb_check_bounds(const BBState *s, uint32_t addr, uint32_t n) {
    (void)s; (void)addr; (void)n;
}
#endif

static inline uint8_t bb_r8(const BBState *s, uint32_t addr) {
    bb_check_bounds(s, addr, 1);
    return s->mem[addr];
}
static inline uint16_t bb_r16(const BBState *s, uint32_t addr) {
    uint16_t v; bb_check_bounds(s, addr, 2); memcpy(&v, s->mem + addr, 2); return v;
}
static inline uint32_t bb_r32(const BBState *s, uint32_t addr) {
    uint32_t v; bb_check_bounds(s, addr, 4); memcpy(&v, s->mem + addr, 4); return v;
}
static inline uint64_t bb_r64(const BBState *s, uint32_t addr) {
    uint64_t v; bb_check_bounds(s, addr, 8); memcpy(&v, s->mem + addr, 8); return v;
}
static inline float bb_rf32(const BBState *s, uint32_t addr) {
    float v; bb_check_bounds(s, addr, 4); memcpy(&v, s->mem + addr, 4); return v;
}
static inline double bb_rf64(const BBState *s, uint32_t addr) {
    double v; bb_check_bounds(s, addr, 8); memcpy(&v, s->mem + addr, 8); return v;
}

static inline void bb_w8(BBState *s, uint32_t addr, uint8_t v) {
    bb_check_bounds(s, addr, 1); s->mem[addr] = v;
}
static inline void bb_w16(BBState *s, uint32_t addr, uint16_t v) {
    bb_check_bounds(s, addr, 2); memcpy(s->mem + addr, &v, 2);
}
static inline void bb_w32(BBState *s, uint32_t addr, uint32_t v) {
    bb_check_bounds(s, addr, 4); memcpy(s->mem + addr, &v, 4);
}
static inline void bb_w64(BBState *s, uint32_t addr, uint64_t v) {
    bb_check_bounds(s, addr, 8); memcpy(s->mem + addr, &v, 8);
}
static inline void bb_wf32(BBState *s, uint32_t addr, float v) {
    bb_check_bounds(s, addr, 4); memcpy(s->mem + addr, &v, 4);
}
static inline void bb_wf64(BBState *s, uint32_t addr, double v) {
    bb_check_bounds(s, addr, 8); memcpy(s->mem + addr, &v, 8);
}

/* Guest stack helpers (32-bit x86 push/pop). */
static inline void bb_push32(BBState *s, uint32_t v) {
    s->esp -= 4u;
    bb_w32(s, s->esp, v);
}
static inline uint32_t bb_pop32(BBState *s) {
    uint32_t v = bb_r32(s, s->esp);
    s->esp += 4u;
    return v;
}

/* -------------------------------------------------------------------------- */
/* Inline x87 FPU Helpers (_PC_24 single-precision rounding)                  */
/* -------------------------------------------------------------------------- */

static inline double bb_f24(double x) {
    return (double)((float)x);
}

static inline double *bb_fpu_ptr(BBState *s, int i) {
    return &s->st[(s->fpu_top + i) & 7];
}

static inline double bb_fpu_st(const BBState *s, int i) {
    return s->st[(s->fpu_top + i) & 7];
}

static inline void bb_fpu_push(BBState *s, double v) {
    s->fpu_top = (s->fpu_top - 1) & 7;
    s->st[s->fpu_top] = v;
}

static inline double bb_fpu_pop(BBState *s) {
    double v = s->st[s->fpu_top];
    s->fpu_top = (s->fpu_top + 1) & 7;
    return v;
}

static inline void bb_fpu_cmp(BBState *s, double a, double b) {
    /* Clear C3(14), C2(10), C0(8); set per x87 FCOM/FUCOM semantics. */
    s->fpu_sw &= (uint16_t)(0xFFFFu ^ 0x4500u);
    if (a == b) {
        s->fpu_sw |= 0x4000u; /* C3=1 */
    } else if (a < b) {
        s->fpu_sw |= 0x0100u; /* C0=1 */
    } else if (!(a > b)) {
        s->fpu_sw |= 0x4500u; /* unordered (NaN): C3=C2=C0=1 */
    }
}

static inline uint8_t bb_parity8(uint8_t v) {
    v ^= (uint8_t)(v >> 4);
    v ^= (uint8_t)(v >> 2);
    v ^= (uint8_t)(v >> 1);
    return (uint8_t)(~v & 1u);
}

static inline void bb_sahf(BBState *s) {
    uint8_t ah = (uint8_t)((s->eax >> 8) & 0xFFu);
    s->sf = (uint8_t)((ah >> 7) & 1u);
    s->zf = (uint8_t)((ah >> 6) & 1u);
    s->pf = (uint8_t)((ah >> 2) & 1u);
    s->cf = (uint8_t)(ah & 1u);
}

static inline void bb_update_szp32(BBState *s, uint32_t r) {
    s->zf = (uint8_t)(r == 0u);
    s->sf = (uint8_t)((r >> 31) & 1u);
    s->pf = bb_parity8((uint8_t)(r & 0xFFu));
}

#ifdef __cplusplus
}
#endif

#endif /* BB_API_H */
