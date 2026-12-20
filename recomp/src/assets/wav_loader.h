#ifndef TR_WAV_LOADER_H
#define TR_WAV_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct TRWav {
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bits_per_sample;
    uint32_t frame_count;     /* number of multi-channel frames */
    double duration_sec;
    float *samples;           /* interleaved normalized PCM in [-1.0, 1.0], frame_count * channels floats */
} TRWav;

bool wav_load_memory(const uint8_t *data, size_t size, TRWav *out);
bool wav_load_vfs(const char *rel_path, TRWav *out);
bool wav_load_os(const char *os_path, TRWav *out);
void wav_free(TRWav *wav);

#ifdef __cplusplus
}
#endif

#endif /* TR_WAV_LOADER_H */

