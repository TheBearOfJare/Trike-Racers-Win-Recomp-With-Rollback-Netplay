#define _CRT_SECURE_NO_WARNINGS
#include "wav_loader.h"
#include "vfs.h"

#include <stdlib.h>
#include <string.h>

static uint16_t w_u16(const uint8_t *p) {
    uint16_t v = 0;
    memcpy(&v, p, 2);
    return v;
}

static uint32_t w_u32(const uint8_t *p) {
    uint32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

bool wav_load_memory(const uint8_t *data, size_t size, TRWav *out) {
    if (!data || size < 12 || !out) return false;
    memset(out, 0, sizeof(*out));

    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool have_fmt = false;
    bool have_data = false;
    uint16_t audio_fmt = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    uint16_t block_align = 0;
    const uint8_t *pcm_ptr = NULL;
    uint32_t pcm_size = 0;

    size_t pos = 12;
    while (pos + 8 <= size) {
        const uint8_t *cid = data + pos;
        uint32_t csize = w_u32(data + pos + 4);
        pos += 8;
        if (pos + csize > size) {
            /* Clamp truncated trailing data chunk defensively if header says slightly more */
            if (memcmp(cid, "data", 4) == 0 && pos < size) {
                csize = (uint32_t)(size - pos);
            } else {
                break;
            }
        }

        if (memcmp(cid, "fmt ", 4) == 0 && csize >= 16) {
            audio_fmt = w_u16(data + pos + 0);
            channels = w_u16(data + pos + 2);
            sample_rate = w_u32(data + pos + 4);
            block_align = w_u16(data + pos + 12);
            bits_per_sample = w_u16(data + pos + 14);
            have_fmt = true;
        } else if (memcmp(cid, "data", 4) == 0) {
            pcm_ptr = data + pos;
            pcm_size = csize;
            have_data = true;
        }

        pos += csize;
        if (csize & 1u) pos++; /* RIFF word-alignment pad byte */
    }

    if (!have_fmt || !have_data || audio_fmt != 1 || channels == 0 || sample_rate == 0) {
        return false;
    }
    if (bits_per_sample != 8 && bits_per_sample != 16 && bits_per_sample != 24 && bits_per_sample != 32) {
        return false;
    }

    uint32_t bytes_per_sample = bits_per_sample / 8u;
    uint32_t frame_bytes = (block_align > 0) ? block_align : (bytes_per_sample * channels);
    if (frame_bytes == 0) return false;

    uint32_t frame_count = pcm_size / frame_bytes;
    size_t total_samples = (size_t)frame_count * (size_t)channels;
    if (total_samples == 0) return false;

    float *samples = (float *)malloc(total_samples * sizeof(float));
    if (!samples) return false;

    for (uint32_t f = 0; f < frame_count; ++f) {
        const uint8_t *fp = pcm_ptr + (size_t)f * frame_bytes;
        for (uint16_t ch = 0; ch < channels; ++ch) {
            const uint8_t *sp = fp + (size_t)ch * bytes_per_sample;
            float val = 0.0f;
            if (bits_per_sample == 8) {
                /* 8-bit PCM WAV is unsigned [0, 255], center at 128 */
                val = ((int)sp[0] - 128) / 128.0f;
            } else if (bits_per_sample == 16) {
                int16_t s16 = 0;
                memcpy(&s16, sp, 2);
                val = (float)s16 / 32768.0f;
            } else if (bits_per_sample == 24) {
                int32_t s24 = ((int32_t)sp[0]) | ((int32_t)sp[1] << 8) | ((int32_t)sp[2] << 16);
                if (s24 & 0x800000) s24 |= ~0xFFFFFF;
                val = (float)s24 / 8388608.0f;
            } else {
                int32_t s32 = 0;
                memcpy(&s32, sp, 4);
                val = (float)((double)s32 / 2147483648.0);
            }
            samples[(size_t)f * channels + ch] = val;
        }
    }

    out->sample_rate = sample_rate;
    out->channels = channels;
    out->bits_per_sample = bits_per_sample;
    out->frame_count = frame_count;
    out->duration_sec = (double)frame_count / (double)sample_rate;
    out->samples = samples;
    return true;
}

bool wav_load_vfs(const char *rel_path, TRWav *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_file(rel_path, &data, &size)) return false;
    bool ok = wav_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

bool wav_load_os(const char *os_path, TRWav *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_os_file(os_path, &data, &size)) return false;
    bool ok = wav_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

void wav_free(TRWav *wav) {
    if (!wav) return;
    free(wav->samples);
    memset(wav, 0, sizeof(*wav));
}

