/*
 * bb_string.c - Arena-backed Blitz3D BBStr* & string builtins.
 */

#include "bb_string.h"
#include "bb_arenas.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t str_alloc_raw(BBState *s, const char *text, uint32_t len) {
    uint32_t hdr = bb_arena_alloc(s, BB_ARENA_STR, BB_STR_HEADER_SIZE);
    if (hdr == 0u) return 0u;
    uint32_t buf = 0u;
    if (len > 0u) {
        buf = bb_arena_alloc(s, BB_ARENA_STR, len + 1u);
        if (buf == 0u) {
            bb_arena_free(s, BB_ARENA_STR, hdr);
            return 0u;
        }
        memcpy(s->mem + buf, text, len);
        s->mem[buf + len] = '\0';
    }
    bb_w32(s, hdr + BB_STR_OFF_NEXT, 1u);
    bb_w32(s, hdr + BB_STR_OFF_DATA, buf);
    bb_w32(s, hdr + BB_STR_OFF_LEN,  len);
    return hdr;
}

uint32_t bb_str_new_len(BBState *s, const char *text, uint32_t len) {
    if (!text) len = 0u;
    return str_alloc_raw(s, text, len);
}

uint32_t bb_str_new_cstr(BBState *s, const char *text) {
    if (!text) return str_alloc_raw(s, "", 0u);
    return str_alloc_raw(s, text, (uint32_t)strlen(text));
}

const char *bb_str_cstr(const BBState *s, uint32_t str_addr) {
    if (str_addr == 0u) return "";
    uint32_t data_off = bb_r32(s, str_addr + BB_STR_OFF_DATA);
    if (data_off == 0u) return "";
    return (const char *)(s->mem + data_off);
}

uint32_t bb_str_len_raw(const BBState *s, uint32_t str_addr) {
    if (str_addr == 0u) return 0u;
    return bb_r32(s, str_addr + BB_STR_OFF_LEN);
}

uint32_t bb_str_const(BBState *s, uint32_t cstr_addr) {
    if (cstr_addr == 0u) return str_alloc_raw(s, "", 0u);
    const char *p = (const char *)(s->mem + cstr_addr);
    uint32_t max_len = s->mem_size - cstr_addr;
    uint32_t len = 0u;
    while (len < max_len && p[len] != '\0') ++len;
    return str_alloc_raw(s, p, len);
}

uint32_t bb_str_load(BBState *s, uint32_t var_addr) {
    uint32_t cur = bb_r32(s, var_addr);
    if (cur == 0u) return str_alloc_raw(s, "", 0u);
    uint32_t len = bb_r32(s, cur + BB_STR_OFF_LEN);
    uint32_t data_off = bb_r32(s, cur + BB_STR_OFF_DATA);
    return str_alloc_raw(s, data_off ? (const char *)(s->mem + data_off) : "", len);
}

void bb_str_release(BBState *s, uint32_t str_addr) {
    if (str_addr == 0u) return;
    /* Guard: only free blocks residing in BB_STR_BASE. */
    if (str_addr < BB_STR_BASE || str_addr >= BB_STR_BASE + s->arena.str_used) return;
    uint32_t data_off = bb_r32(s, str_addr + BB_STR_OFF_DATA);
    bb_w32(s, str_addr + BB_STR_OFF_DATA, 0u);
    bb_w32(s, str_addr + BB_STR_OFF_LEN,  0u);
    bb_w32(s, str_addr + BB_STR_OFF_NEXT, 0u);
    if (data_off != 0u) bb_arena_free(s, BB_ARENA_STR, data_off);
    bb_arena_free(s, BB_ARENA_STR, str_addr);
}

void bb_str_store(BBState *s, uint32_t var_addr, uint32_t str_addr) {
    uint32_t old = bb_r32(s, var_addr);
    bb_w32(s, var_addr, str_addr);
    if (old != 0u && old != str_addr) {
        bb_str_release(s, old);
    }
}

uint32_t bb_str_concat(BBState *s, uint32_t a_addr, uint32_t b_addr) {
    uint32_t la = bb_str_len_raw(s, a_addr);
    uint32_t lb = bb_str_len_raw(s, b_addr);
    uint32_t total = la + lb;
    uint32_t hdr = bb_arena_alloc(s, BB_ARENA_STR, BB_STR_HEADER_SIZE);
    uint32_t buf = 0u;
    if (hdr != 0u && total > 0u) {
        buf = bb_arena_alloc(s, BB_ARENA_STR, total + 1u);
        if (buf != 0u) {
            if (la > 0u) memcpy(s->mem + buf, bb_str_cstr(s, a_addr), la);
            if (lb > 0u) memcpy(s->mem + buf + la, bb_str_cstr(s, b_addr), lb);
            s->mem[buf + total] = '\0';
        }
    }
    if (hdr != 0u) {
        bb_w32(s, hdr + BB_STR_OFF_NEXT, 1u);
        bb_w32(s, hdr + BB_STR_OFF_DATA, buf);
        bb_w32(s, hdr + BB_STR_OFF_LEN,  buf ? total : 0u);
    }
    bb_str_release(s, a_addr);
    bb_str_release(s, b_addr);
    return hdr;
}

int32_t bb_str_compare(BBState *s, uint32_t a_addr, uint32_t b_addr) {
    const char *a = bb_str_cstr(s, a_addr);
    const char *b = bb_str_cstr(s, b_addr);
    uint32_t la = bb_str_len_raw(s, a_addr);
    uint32_t lb = bb_str_len_raw(s, b_addr);
    uint32_t minl = la < lb ? la : lb;
    int cmp = (minl > 0u) ? memcmp(a, b, minl) : 0;
    if (cmp == 0) {
        if (la < lb) cmp = -1;
        else if (la > lb) cmp = 1;
    }
    bb_str_release(s, a_addr);
    bb_str_release(s, b_addr);
    return cmp < 0 ? -1 : (cmp > 0 ? 1 : 0);
}

int32_t bb_str_to_int(BBState *s, uint32_t str_addr) {
    int32_t v = (int32_t)strtol(bb_str_cstr(s, str_addr), NULL, 10);
    bb_str_release(s, str_addr);
    return v;
}

float bb_str_to_float(BBState *s, uint32_t str_addr) {
    float v = (float)strtod(bb_str_cstr(s, str_addr), NULL);
    bb_str_release(s, str_addr);
    return v;
}

uint32_t bb_str_from_int(BBState *s, int32_t n) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", (int)n);
    return bb_str_new_cstr(s, buf);
}

uint32_t bb_str_from_float(BBState *s, float f) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%g", (double)f);
    return bb_str_new_cstr(s, buf);
}

/* -------------------------------------------------------------------------- */
/* Blitz3D String Builtins                                                    */
/* -------------------------------------------------------------------------- */

int32_t bb_fn_asc(BBState *s, uint32_t str_addr) {
    const char *p = bb_str_cstr(s, str_addr);
    int32_t code = bb_str_len_raw(s, str_addr) > 0u ? (uint8_t)p[0] : -1;
    bb_str_release(s, str_addr);
    return code;
}

uint32_t bb_fn_chr(BBState *s, int32_t code) {
    char c = (char)(code & 0xFF);
    return bb_str_new_len(s, &c, 1u);
}

int32_t bb_fn_instr(BBState *s, uint32_t s1_addr, uint32_t s2_addr, int32_t from) {
    const char *s1 = bb_str_cstr(s, s1_addr);
    const char *s2 = bb_str_cstr(s, s2_addr);
    uint32_t l1 = bb_str_len_raw(s, s1_addr);
    uint32_t l2 = bb_str_len_raw(s, s2_addr);
    int32_t res = 0;
    if (from < 1) from = 1;
    if (l2 == 0u) {
        res = (uint32_t)from <= l1 + 1u ? from : 0;
    } else if ((uint32_t)(from - 1) < l1 && l2 <= l1 - (uint32_t)(from - 1)) {
        for (uint32_t i = (uint32_t)(from - 1); i <= l1 - l2; ++i) {
            if (memcmp(s1 + i, s2, l2) == 0) {
                res = (int32_t)i + 1;
                break;
            }
        }
    }
    bb_str_release(s, s1_addr);
    bb_str_release(s, s2_addr);
    return res;
}

uint32_t bb_fn_left(BBState *s, uint32_t str_addr, int32_t count) {
    uint32_t len = bb_str_len_raw(s, str_addr);
    if (count < 0) count = 0;
    uint32_t n = (uint32_t)count < len ? (uint32_t)count : len;
    uint32_t out = bb_str_new_len(s, bb_str_cstr(s, str_addr), n);
    bb_str_release(s, str_addr);
    return out;
}

int32_t bb_fn_len(BBState *s, uint32_t str_addr) {
    int32_t len = (int32_t)bb_str_len_raw(s, str_addr);
    bb_str_release(s, str_addr);
    return len;
}

uint32_t bb_fn_lower(BBState *s, uint32_t str_addr) {
    uint32_t len = bb_str_len_raw(s, str_addr);
    uint32_t out = bb_str_new_len(s, bb_str_cstr(s, str_addr), len);
    if (out != 0u && len > 0u) {
        uint32_t data_off = bb_r32(s, out + BB_STR_OFF_DATA);
        for (uint32_t i = 0u; i < len; ++i) {
            s->mem[data_off + i] = (uint8_t)tolower((unsigned char)s->mem[data_off + i]);
        }
    }
    bb_str_release(s, str_addr);
    return out;
}

uint32_t bb_fn_mid(BBState *s, uint32_t str_addr, int32_t start, int32_t count) {
    uint32_t len = bb_str_len_raw(s, str_addr);
    int32_t idx = start - 1;
    if (idx < 0) idx = 0;
    uint32_t out;
    if ((uint32_t)idx >= len || count == 0) {
        out = bb_str_new_len(s, "", 0u);
    } else {
        uint32_t avail = len - (uint32_t)idx;
        uint32_t n = (count < 0 || (uint32_t)count > avail) ? avail : (uint32_t)count;
        out = bb_str_new_len(s, bb_str_cstr(s, str_addr) + idx, n);
    }
    bb_str_release(s, str_addr);
    return out;
}

uint32_t bb_fn_right(BBState *s, uint32_t str_addr, int32_t count) {
    uint32_t len = bb_str_len_raw(s, str_addr);
    if (count < 0) count = 0;
    uint32_t n = (uint32_t)count < len ? (uint32_t)count : len;
    uint32_t out = bb_str_new_len(s, bb_str_cstr(s, str_addr) + (len - n), n);
    bb_str_release(s, str_addr);
    return out;
}

uint32_t bb_fn_upper(BBState *s, uint32_t str_addr) {
    uint32_t len = bb_str_len_raw(s, str_addr);
    uint32_t out = bb_str_new_len(s, bb_str_cstr(s, str_addr), len);
    if (out != 0u && len > 0u) {
        uint32_t data_off = bb_r32(s, out + BB_STR_OFF_DATA);
        for (uint32_t i = 0u; i < len; ++i) {
            s->mem[data_off + i] = (uint8_t)toupper((unsigned char)s->mem[data_off + i]);
        }
    }
    bb_str_release(s, str_addr);
    return out;
}
