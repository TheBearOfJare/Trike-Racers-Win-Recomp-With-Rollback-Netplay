/*
 * bb_runtime.h - Umbrella header for Tricycle Racers static recomp runtime.
 */

#ifndef BB_RUNTIME_H
#define BB_RUNTIME_H

#include "bb_api.h"
#include "bb_arenas.h"
#include "bb_math.h"
#include "bb_string.h"
#include "bb_obj.h"
#include "bb_file.h"
#include "bb_subsystems.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Load the extracted #1111 static data slice (0x528F0..0x55373) into BB_DATA_BASE. */
void bb_runtime_load_data(BBState *s, const void *data, uint32_t size);

/* Reset runtime subsystems (files, arenas, obj descriptors) for a fresh boot. */
void bb_runtime_reset(BBState *s);

/* Complete symbol count implemented in bb_dispatch.c (must equal 250). */
#define BB_TOTAL_RT_SYMBOLS 250

#ifdef __cplusplus
}
#endif

#endif /* BB_RUNTIME_H */
