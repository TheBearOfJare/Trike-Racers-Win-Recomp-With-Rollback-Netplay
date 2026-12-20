/*
 * bb_obj.c - Exact Blitz3D BBObject, BBType, BBArray, and __DATA helpers.
 *
 * BBType (extended in #1111 after the 44-byte header):
 *   +0x00: int32_t  kind        (5 = BBTYPE_OBJ)
 *   +0x04: BBObj    used        (20 B circular doubly-linked list sentinel)
 *   +0x18: BBObj    free        (20 B free-list sentinel)
 *   +0x2C: int32_t  fieldCnt
 *   +0x30: uint32_t fieldTypes[fieldCnt]
 *
 * Note: Handle == guest address (32-bit offset in BB_OBJ_BASE), which is
 * stable across rollback snapshots on both x86 and x64 hosts!
 */

#include "bb_obj.h"
#include "bb_arenas.h"
#include "bb_string.h"

#define BBTYPE_INT  1
#define BBTYPE_FLT  2
#define BBTYPE_STR  3
#define BBTYPE_OBJ  5
#define BBTYPE_VEC  6

#define BB_TYPE_OFF_FIELDCNT   0x2Cu
#define BB_TYPE_OFF_FIELDTYPES 0x30u

/* Store DATA read cursor inside BB_RTDESC_BASE + 0x120 so snapshots include it. */
#define BB_DATA_CURSOR_OFF     0x00011120u

void bb_obj_system_init(BBState *s) {
    bb_w32(s, BB_TYPE_INT_ADDR + BB_TYPE_OFF_KIND, BBTYPE_INT);
    bb_w32(s, BB_TYPE_FLT_ADDR + BB_TYPE_OFF_KIND, BBTYPE_FLT);
    bb_w32(s, BB_TYPE_STR_ADDR + BB_TYPE_OFF_KIND, BBTYPE_STR);
    bb_w32(s, BB_DATA_CURSOR_OFF, BB_DATA_ADDR(BB_MODULE_DDATA_OFF));
}

static void type_ensure_sentinels(BBState *s, uint32_t type_addr) {
    uint32_t used = type_addr + BB_TYPE_OFF_USED;
    uint32_t fre  = type_addr + BB_TYPE_OFF_FREE;
    if (bb_r32(s, used + BB_OBJ_OFF_NEXT) == 0u) {
        bb_w32(s, used + BB_OBJ_OFF_NEXT, used);
        bb_w32(s, used + BB_OBJ_OFF_PREV, used);
    }
    if (bb_r32(s, fre + BB_OBJ_OFF_NEXT) == 0u) {
        bb_w32(s, fre + BB_OBJ_OFF_NEXT, fre);
        bb_w32(s, fre + BB_OBJ_OFF_PREV, fre);
    }
}

static void list_unlink(BBState *s, uint32_t node) {
    uint32_t nxt = bb_r32(s, node + BB_OBJ_OFF_NEXT);
    uint32_t prv = bb_r32(s, node + BB_OBJ_OFF_PREV);
    bb_w32(s, prv + BB_OBJ_OFF_NEXT, nxt);
    bb_w32(s, nxt + BB_OBJ_OFF_PREV, prv);
}

static void list_insert_before(BBState *s, uint32_t node, uint32_t before) {
    uint32_t prv = bb_r32(s, before + BB_OBJ_OFF_PREV);
    bb_w32(s, node + BB_OBJ_OFF_NEXT, before);
    bb_w32(s, node + BB_OBJ_OFF_PREV, prv);
    bb_w32(s, prv + BB_OBJ_OFF_NEXT,  node);
    bb_w32(s, before + BB_OBJ_OFF_PREV, node);
}

static void list_insert_after(BBState *s, uint32_t node, uint32_t after) {
    uint32_t nxt = bb_r32(s, after + BB_OBJ_OFF_NEXT);
    bb_w32(s, node + BB_OBJ_OFF_NEXT, nxt);
    bb_w32(s, node + BB_OBJ_OFF_PREV, after);
    bb_w32(s, after + BB_OBJ_OFF_NEXT, node);
    bb_w32(s, nxt + BB_OBJ_OFF_PREV,   node);
}

static void obj_release_fields(BBState *s, uint32_t obj_addr, uint32_t type_addr) {
    uint32_t fields = bb_r32(s, obj_addr + BB_OBJ_OFF_FIELDS);
    if (fields == 0u) return;
    int32_t cnt = (int32_t)bb_r32(s, type_addr + BB_TYPE_OFF_FIELDCNT);
    for (int32_t i = 0; i < cnt; ++i) {
        uint32_t ftype_ptr = bb_r32(s, type_addr + BB_TYPE_OFF_FIELDTYPES + (uint32_t)i * 4u);
        uint32_t faddr = fields + (uint32_t)i * 4u;
        uint32_t fval = bb_r32(s, faddr);
        if (ftype_ptr == 0u || fval == 0u) {
            bb_w32(s, faddr, 0u);
            continue;
        }
        int32_t kind = (int32_t)bb_r32(s, ftype_ptr + BB_TYPE_OFF_KIND);
        if (kind == BBTYPE_STR) {
            bb_w32(s, faddr, 0u);
            bb_str_release(s, fval);
        } else if (kind == BBTYPE_OBJ) {
            bb_w32(s, faddr, 0u);
            bb_obj_release(s, fval);
        } else if (kind == BBTYPE_VEC) {
            int32_t vsz = (int32_t)bb_r32(s, ftype_ptr + 4u);
            uint32_t etype = bb_r32(s, ftype_ptr + 8u);
            int32_t ekind = etype ? (int32_t)bb_r32(s, etype + BB_TYPE_OFF_KIND) : BBTYPE_INT;
            if (ekind == BBTYPE_STR || ekind == BBTYPE_OBJ) {
                for (int32_t j = 0; j < vsz; ++j) {
                    uint32_t ev = bb_r32(s, fval + (uint32_t)j * 4u);
                    if (ev != 0u) {
                        if (ekind == BBTYPE_STR) bb_str_release(s, ev);
                        else                     bb_obj_release(s, ev);
                    }
                }
            }
            bb_w32(s, faddr, 0u);
            bb_arena_free(s, BB_ARENA_OBJ, fval);
        } else {
            bb_w32(s, faddr, 0u);
        }
    }
}

uint32_t bb_obj_new(BBState *s, uint32_t type_addr) {
    if (type_addr == 0u) return 0u;
    type_ensure_sentinels(s, type_addr);

    uint32_t used = type_addr + BB_TYPE_OFF_USED;
    uint32_t fre  = type_addr + BB_TYPE_OFF_FREE;
    int32_t field_cnt = (int32_t)bb_r32(s, type_addr + BB_TYPE_OFF_FIELDCNT);

    uint32_t obj = bb_r32(s, fre + BB_OBJ_OFF_NEXT);
    if (obj != fre) {
        list_unlink(s, obj);
    } else {
        obj = bb_arena_alloc(s, BB_ARENA_OBJ, BB_OBJ_HEADER_SIZE);
        if (obj == 0u) return 0u;
    }

    uint32_t fields = 0u;
    if (field_cnt > 0) {
        fields = bb_arena_alloc(s, BB_ARENA_OBJ, (uint32_t)field_cnt * 4u);
        if (fields == 0u) {
            bb_arena_free(s, BB_ARENA_OBJ, obj);
            return 0u;
        }
    }

    bb_w32(s, obj + BB_OBJ_OFF_FIELDS, fields);
    bb_w32(s, obj + BB_OBJ_OFF_TYPE,   type_addr);
    bb_w32(s, obj + BB_OBJ_OFF_REFCNT, 1u);

    /* Allocate Blitz3D inline vector fields (BBTYPE_VEC, kind == 6). */
    for (int32_t i = 0; i < field_cnt; ++i) {
        uint32_t ftype_ptr = bb_r32(s, type_addr + BB_TYPE_OFF_FIELDTYPES + (uint32_t)i * 4u);
        if (ftype_ptr == 0u) continue;
        if ((int32_t)bb_r32(s, ftype_ptr + BB_TYPE_OFF_KIND) == BBTYPE_VEC) {
            int32_t vsz = (int32_t)bb_r32(s, ftype_ptr + 4u);
            if (vsz > 0) {
                uint32_t vec = bb_arena_alloc(s, BB_ARENA_OBJ, (uint32_t)vsz * 4u);
                bb_w32(s, fields + (uint32_t)i * 4u, vec);
            }
        }
    }

    list_insert_before(s, obj, used);
    return obj;
}

void bb_obj_release(BBState *s, uint32_t obj_addr) {
    if (obj_addr == 0u) return;
    int32_t rc = (int32_t)bb_r32(s, obj_addr + BB_OBJ_OFF_REFCNT) - 1;
    bb_w32(s, obj_addr + BB_OBJ_OFF_REFCNT, (uint32_t)rc);
    if (rc <= 0) {
        uint32_t type_addr = bb_r32(s, obj_addr + BB_OBJ_OFF_TYPE);
        if (type_addr != 0u) {
            type_ensure_sentinels(s, type_addr);
            list_unlink(s, obj_addr);
            list_insert_before(s, obj_addr, type_addr + BB_TYPE_OFF_FREE);
        }
    }
}

void bb_obj_delete(BBState *s, uint32_t obj_addr) {
    if (obj_addr == 0u) return;
    uint32_t fields = bb_r32(s, obj_addr + BB_OBJ_OFF_FIELDS);
    if (fields == 0u && bb_r32(s, obj_addr + BB_OBJ_OFF_TYPE) != 0u) {
        /* Already deleted (maybe still referenced by iteration var). */
        int32_t fc = (int32_t)bb_r32(s, bb_r32(s, obj_addr + BB_OBJ_OFF_TYPE) + BB_TYPE_OFF_FIELDCNT);
        if (fc > 0) return;
    }
    uint32_t type_addr = bb_r32(s, obj_addr + BB_OBJ_OFF_TYPE);
    if (type_addr != 0u) {
        obj_release_fields(s, obj_addr, type_addr);
    }
    if (fields != 0u) {
        bb_arena_free(s, BB_ARENA_OBJ, fields);
        bb_w32(s, obj_addr + BB_OBJ_OFF_FIELDS, 0u);
    }
    bb_obj_release(s, obj_addr);
}

void bb_obj_delete_each(BBState *s, uint32_t type_addr) {
    if (type_addr == 0u) return;
    type_ensure_sentinels(s, type_addr);
    uint32_t used = type_addr + BB_TYPE_OFF_USED;
    uint32_t cur = bb_r32(s, used + BB_OBJ_OFF_NEXT);
    while (cur != used && cur != 0u) {
        uint32_t nxt = bb_r32(s, cur + BB_OBJ_OFF_NEXT);
        if (bb_r32(s, cur + BB_OBJ_OFF_FIELDS) != 0u ||
            (int32_t)bb_r32(s, type_addr + BB_TYPE_OFF_FIELDCNT) == 0) {
            bb_obj_delete(s, cur);
        }
        cur = nxt;
    }
}

void bb_obj_store(BBState *s, uint32_t var_addr, uint32_t obj_addr) {
    if (obj_addr != 0u) {
        int32_t rc = (int32_t)bb_r32(s, obj_addr + BB_OBJ_OFF_REFCNT);
        bb_w32(s, obj_addr + BB_OBJ_OFF_REFCNT, (uint32_t)(rc + 1));
    }
    uint32_t old = bb_r32(s, var_addr);
    bb_w32(s, var_addr, obj_addr);
    if (old != 0u) bb_obj_release(s, old);
}

int32_t bb_obj_compare(BBState *s, uint32_t a_addr, uint32_t b_addr) {
    uint32_t af = a_addr ? bb_r32(s, a_addr + BB_OBJ_OFF_FIELDS) : 0u;
    uint32_t bf = b_addr ? bb_r32(s, b_addr + BB_OBJ_OFF_FIELDS) : 0u;
    if (a_addr != 0u && af == 0u) a_addr = 0u;
    if (b_addr != 0u && bf == 0u) b_addr = 0u;
    return a_addr != b_addr ? 1 : 0;
}

static uint32_t next_live_obj(const BBState *s, uint32_t start) {
    uint32_t o = start;
    while (o != 0u && bb_r32(s, o + BB_OBJ_OFF_TYPE) != 0u) {
        if (bb_r32(s, o + BB_OBJ_OFF_FIELDS) != 0u) return o;
        o = bb_r32(s, o + BB_OBJ_OFF_NEXT);
    }
    return 0u;
}

static uint32_t prev_live_obj(const BBState *s, uint32_t start) {
    uint32_t o = start;
    while (o != 0u && bb_r32(s, o + BB_OBJ_OFF_TYPE) != 0u) {
        if (bb_r32(s, o + BB_OBJ_OFF_FIELDS) != 0u) return o;
        o = bb_r32(s, o + BB_OBJ_OFF_PREV);
    }
    return 0u;
}

int32_t bb_obj_each_first(BBState *s, uint32_t var_addr, uint32_t type_addr) {
    if (type_addr == 0u) {
        bb_obj_store(s, var_addr, 0u);
        return 0;
    }
    type_ensure_sentinels(s, type_addr);
    uint32_t o = next_live_obj(s, bb_r32(s, type_addr + BB_TYPE_OFF_USED + BB_OBJ_OFF_NEXT));
    bb_obj_store(s, var_addr, o);
    return o != 0u ? 1 : 0;
}

int32_t bb_obj_each_next(BBState *s, uint32_t var_addr) {
    uint32_t cur = bb_r32(s, var_addr);
    if (cur == 0u) return 0;
    uint32_t o = next_live_obj(s, bb_r32(s, cur + BB_OBJ_OFF_NEXT));
    bb_obj_store(s, var_addr, o);
    return o != 0u ? 1 : 0;
}

uint32_t bb_obj_first(BBState *s, uint32_t type_addr) {
    if (type_addr == 0u) return 0u;
    type_ensure_sentinels(s, type_addr);
    return next_live_obj(s, bb_r32(s, type_addr + BB_TYPE_OFF_USED + BB_OBJ_OFF_NEXT));
}

uint32_t bb_obj_last(BBState *s, uint32_t type_addr) {
    if (type_addr == 0u) return 0u;
    type_ensure_sentinels(s, type_addr);
    return prev_live_obj(s, bb_r32(s, type_addr + BB_TYPE_OFF_USED + BB_OBJ_OFF_PREV));
}

uint32_t bb_obj_next(BBState *s, uint32_t obj_addr) {
    if (obj_addr == 0u) return 0u;
    return next_live_obj(s, bb_r32(s, obj_addr + BB_OBJ_OFF_NEXT));
}

uint32_t bb_obj_prev(BBState *s, uint32_t obj_addr) {
    if (obj_addr == 0u) return 0u;
    return prev_live_obj(s, bb_r32(s, obj_addr + BB_OBJ_OFF_PREV));
}

void bb_obj_ins_after(BBState *s, uint32_t obj_addr, uint32_t target_addr) {
    if (obj_addr == 0u || target_addr == 0u || obj_addr == target_addr) return;
    list_unlink(s, obj_addr);
    list_insert_after(s, obj_addr, target_addr);
}

int32_t bb_obj_to_handle(BBState *s, uint32_t obj_addr) {
    if (obj_addr == 0u) return 0;
    if (bb_r32(s, obj_addr + BB_OBJ_OFF_FIELDS) == 0u) return 0;
    return (int32_t)obj_addr;
}

uint32_t bb_obj_from_handle(BBState *s, int32_t handle, uint32_t type_addr) {
    uint32_t obj = (uint32_t)handle;
    if (obj < BB_OBJ_BASE || obj >= BB_OBJ_BASE + s->arena.obj_used) return 0u;
    if (bb_r32(s, obj + BB_OBJ_OFF_TYPE) != type_addr) return 0u;
    if (bb_r32(s, obj + BB_OBJ_OFF_FIELDS) == 0u) return 0u;
    return obj;
}

/* -------------------------------------------------------------------------- */
/* BBArray (__bbDimArray / __bbUndimArray)                                    */
/* -------------------------------------------------------------------------- */

void bb_undim_array(BBState *s, uint32_t arr_addr) {
    if (arr_addr == 0u) return;
    uint32_t data = bb_r32(s, arr_addr + BB_ARR_OFF_DATA);
    if (data == 0u) return;

    uint32_t elem_type = bb_r32(s, arr_addr + BB_ARR_OFF_TYPE);
    int32_t dims = (int32_t)bb_r32(s, arr_addr + BB_ARR_OFF_DIMS);
    int32_t kind = elem_type ? (int32_t)bb_r32(s, elem_type + BB_TYPE_OFF_KIND) : BBTYPE_INT;
    if (dims > 0 && (kind == BBTYPE_STR || kind == BBTYPE_OBJ)) {
        uint32_t total = bb_r32(s, arr_addr + BB_ARR_OFF_SCALES + (uint32_t)(dims - 1) * 4u);
        for (uint32_t i = 0u; i < total; ++i) {
            uint32_t val = bb_r32(s, data + i * 4u);
            if (val != 0u) {
                if (kind == BBTYPE_STR) bb_str_release(s, val);
                else if (kind == BBTYPE_OBJ) bb_obj_release(s, val);
            }
        }
    }
    bb_arena_free(s, BB_ARENA_ARR, data);
    bb_w32(s, arr_addr + BB_ARR_OFF_DATA, 0u);
}

void bb_dim_array(BBState *s, uint32_t arr_addr) {
    if (arr_addr == 0u) return;
    int32_t dims = (int32_t)bb_r32(s, arr_addr + BB_ARR_OFF_DIMS);
    if (dims <= 0) return;

    /* Blitz3D stores raw dimension bounds in scales[0..dims-1]; convert in-place
     * to cumulative strides (size = bound + 1), matching bbruntime/bbobj.cpp. */
    uint32_t total = 1u;
    for (int32_t i = 0; i < dims; ++i) {
        uint32_t slot = arr_addr + BB_ARR_OFF_SCALES + (uint32_t)i * 4u;
        uint32_t bound = bb_r32(s, slot) + 1u;
        total *= bound;
        bb_w32(s, slot, total);
    }

    uint32_t data = bb_arena_alloc(s, BB_ARENA_ARR, total * 4u);
    bb_w32(s, arr_addr + BB_ARR_OFF_DATA, data);
}

/* -------------------------------------------------------------------------- */
/* __DATA (__bbRestore / __bbReadInt / __bbReadFloat)                         */
/* -------------------------------------------------------------------------- */

void bb_restore(BBState *s, uint32_t data_addr) {
    bb_w32(s, BB_DATA_CURSOR_OFF, data_addr);
}

int32_t bb_read_int(BBState *s) {
    uint32_t cur = bb_r32(s, BB_DATA_CURSOR_OFF);
    if (cur < BB_DATA_BASE || cur + 8u > BB_DATA_BASE + BB_MODULE_DATA_SIZE) return 0;
    /* Blitz3D __DATA entries are tagged pairs: (int32 type, int32 value). */
    int32_t val = (int32_t)bb_r32(s, cur + 4u);
    bb_w32(s, BB_DATA_CURSOR_OFF, cur + 8u);
    return val;
}

float bb_read_float(BBState *s) {
    uint32_t cur = bb_r32(s, BB_DATA_CURSOR_OFF);
    if (cur < BB_DATA_BASE || cur + 8u > BB_DATA_BASE + BB_MODULE_DATA_SIZE) return 0.0f;
    float val = bb_rf32(s, cur + 4u);
    bb_w32(s, BB_DATA_CURSOR_OFF, cur + 8u);
    return val;
}
