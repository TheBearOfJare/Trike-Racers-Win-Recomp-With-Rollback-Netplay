/*
 * bb_obj.h - Blitz3D BBObject / BBType / BBArray / __DATA runtime helpers.
 *
 * Uses 32-bit guest offsets inside BB_OBJ_BASE / BB_ARR_BASE / BB_RTDESC_BASE.
 * Exact binary layout matches TricycleRacers.exe (verified at 0x10005680..0x100065E0).
 */

#ifndef BB_OBJ_H
#define BB_OBJ_H

#include "bb_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize __bbIntType, __bbFltType, __bbStrType descriptors & DATA cursor. */
void bb_obj_system_init(BBState *s);

/* __bbObj* helpers */
uint32_t bb_obj_new(BBState *s, uint32_t type_addr);
void     bb_obj_delete(BBState *s, uint32_t obj_addr);
void     bb_obj_delete_each(BBState *s, uint32_t type_addr);
void     bb_obj_store(BBState *s, uint32_t var_addr, uint32_t obj_addr);
void     bb_obj_release(BBState *s, uint32_t obj_addr);
int32_t  bb_obj_compare(BBState *s, uint32_t a_addr, uint32_t b_addr);
int32_t  bb_obj_each_first(BBState *s, uint32_t var_addr, uint32_t type_addr);
int32_t  bb_obj_each_next(BBState *s, uint32_t var_addr);
uint32_t bb_obj_first(BBState *s, uint32_t type_addr);
uint32_t bb_obj_last(BBState *s, uint32_t type_addr);
uint32_t bb_obj_next(BBState *s, uint32_t obj_addr);
uint32_t bb_obj_prev(BBState *s, uint32_t obj_addr);
void     bb_obj_ins_after(BBState *s, uint32_t obj_addr, uint32_t target_addr);
int32_t  bb_obj_to_handle(BBState *s, uint32_t obj_addr);
uint32_t bb_obj_from_handle(BBState *s, int32_t handle, uint32_t type_addr);

/* __bbDimArray / __bbUndimArray */
void     bb_dim_array(BBState *s, uint32_t arr_addr);
void     bb_undim_array(BBState *s, uint32_t arr_addr);

/* __bbRestore / __bbRead* */
void     bb_restore(BBState *s, uint32_t data_addr);
int32_t  bb_read_int(BBState *s);
float    bb_read_float(BBState *s);

#ifdef __cplusplus
}
#endif

#endif /* BB_OBJ_H */
