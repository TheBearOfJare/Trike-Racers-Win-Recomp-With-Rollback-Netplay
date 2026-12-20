/*
 * bb_string.h - Arena-backed Blitz3D BBStr* helpers and _f* string builtins.
 *
 * Guest BBStr layout (12 bytes inside BB_STR_BASE):
 *   +0x00: uint32_t ref_cnt  (0 = empty/static or dead; >=1 live)
 *   +0x04: uint32_t data_off (guest offset to NUL-terminated buffer)
 *   +0x08: uint32_t length   (byte length excluding NUL)
 */

#ifndef BB_STRING_H
#define BB_STRING_H

#include "bb_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Create a new guest BBStr* from a host C string (length-explicit or NUL-terminated). */
uint32_t bb_str_new_cstr(BBState *s, const char *text);
uint32_t bb_str_new_len(BBState *s, const char *text, uint32_t len);

/* Read guest BBStr* as host NUL-terminated string (returns "" for NULL/empty). */
const char *bb_str_cstr(const BBState *s, uint32_t str_addr);
uint32_t    bb_str_len_raw(const BBState *s, uint32_t str_addr);

/* Internal __bbStr* helpers (guest pointers are 32-bit offsets into s->mem). */
uint32_t bb_str_const(BBState *s, uint32_t cstr_addr);
uint32_t bb_str_load(BBState *s, uint32_t var_addr);
void     bb_str_store(BBState *s, uint32_t var_addr, uint32_t str_addr);
void     bb_str_release(BBState *s, uint32_t str_addr);
uint32_t bb_str_concat(BBState *s, uint32_t a_addr, uint32_t b_addr);
int32_t  bb_str_compare(BBState *s, uint32_t a_addr, uint32_t b_addr);
int32_t  bb_str_to_int(BBState *s, uint32_t str_addr);
float    bb_str_to_float(BBState *s, uint32_t str_addr);
uint32_t bb_str_from_int(BBState *s, int32_t n);
uint32_t bb_str_from_float(BBState *s, float f);

/* Blitz3D user string functions (consume their BBStr* parameters!). */
int32_t  bb_fn_asc(BBState *s, uint32_t str_addr);
uint32_t bb_fn_chr(BBState *s, int32_t code);
int32_t  bb_fn_instr(BBState *s, uint32_t s1_addr, uint32_t s2_addr, int32_t from);
uint32_t bb_fn_left(BBState *s, uint32_t str_addr, int32_t count);
int32_t  bb_fn_len(BBState *s, uint32_t str_addr);
uint32_t bb_fn_lower(BBState *s, uint32_t str_addr);
uint32_t bb_fn_mid(BBState *s, uint32_t str_addr, int32_t start, int32_t count);
uint32_t bb_fn_right(BBState *s, uint32_t str_addr, int32_t count);
uint32_t bb_fn_upper(BBState *s, uint32_t str_addr);

#ifdef __cplusplus
}
#endif

#endif /* BB_STRING_H */
