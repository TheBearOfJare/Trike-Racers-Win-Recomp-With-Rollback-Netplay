/*
 * audio_winmm.c - Pure WinMM waveOut 44.1 kHz 16-bit Stereo Software Mixer.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio_winmm.h"

#define TR_RING_BUFFERS     3
#define TR_RING_FRAMES      1024u
#define TR_RING_SAMPLES     (TR_RING_FRAMES * TR_AUDIO_CHANNELS)

typedef struct SoundAsset {
    int       used;
    int       is_3d;
    int       loop;
    uint32_t  sample_rate;
    uint16_t  channels;
    uint32_t  frame_count;
    float    *samples;         /* owned interleaved float PCM in [-1, 1] */
    int32_t   default_pitch;   /* Hz; 0 = native sample_rate */
    float     default_volume;  /* [0, 1] */
    float     default_pan;     /* [-1, 1] */
} SoundAsset;

typedef struct VoiceSlot {
    int       active;
    int       paused;
    int       loop;
    int       is_music;
    uint32_t  generation;
    int32_t   sound_id;        /* 1-based index into sounds[] */
    int32_t   entity;          /* attached entity handle for EmitSound (0 = none) */
    double    cursor;          /* fractional frame offset in sound */
    int32_t   pitch;           /* Hz */
    float     volume;          /* [0, 1] */
    float     pan;             /* [-1, 1] */
} VoiceSlot;

typedef struct AudioState {
    int              initialized;
    int              lock_ready;
    CRITICAL_SECTION lock;

    volatile LONG    suppressed;
    float            master_volume;

    int32_t          listener_entity;
    float            listener_x, listener_y, listener_z;
    float            listener_yaw;
    float            rolloff;
    float            doppler;
    float            dist_scale;

    SoundAsset       sounds[TR_AUDIO_MAX_SOUNDS];
    VoiceSlot        voices[TR_AUDIO_MAX_VOICES];
    uint32_t         next_gen;
    int32_t          music_sound_id;
    int32_t          music_channel;

    /* WinMM triple-buffered ring */
    HWAVEOUT         wave_out;
    HANDLE           wave_event;
    HANDLE           thread;
    volatile LONG    thread_stop;
    WAVEHDR          headers[TR_RING_BUFFERS];
    int16_t          ring_buf[TR_RING_BUFFERS][TR_RING_SAMPLES];
} AudioState;

static AudioState g_audio;

/* -------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* -------------------------------------------------------------------------- */

static float clampf(float v, float lo, float hi) {
    if (!(v == v)) return 0.0f; /* NaN guard */
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int32_t make_channel_handle(int slot_idx, uint32_t gen) {
    return (int32_t)(((gen & 0x007FFFu) << 8) | ((uint32_t)(slot_idx + 1) & 0xFFu));
}

static VoiceSlot *resolve_channel(int32_t handle) {
    int idx;
    uint32_t gen;
    if (handle <= 0) return NULL;
    idx = (int)((uint32_t)handle & 0xFFu) - 1;
    gen = ((uint32_t)handle >> 8) & 0x007FFFu;
    if (idx < 0 || idx >= TR_AUDIO_MAX_VOICES) return NULL;
    if (!g_audio.voices[idx].active) return NULL;
    if ((g_audio.voices[idx].generation & 0x007FFFu) != gen) return NULL;
    return &g_audio.voices[idx];
}

static void free_sound_slot_locked(int idx) {
    int v;
    int32_t sid = idx + 1;
    if (idx < 0 || idx >= TR_AUDIO_MAX_SOUNDS) return;
    if (!g_audio.sounds[idx].used) return;
    for (v = 0; v < TR_AUDIO_MAX_VOICES; v++) {
        if (g_audio.voices[v].active && g_audio.voices[v].sound_id == sid) {
            g_audio.voices[v].active = 0;
            g_audio.voices[v].sound_id = 0;
        }
    }
    free(g_audio.sounds[idx].samples);
    memset(&g_audio.sounds[idx], 0, sizeof(g_audio.sounds[idx]));
}

static int32_t alloc_sound_from_wav_locked(const TRWav *wav, int is_3d) {
    int idx;
    size_t sample_count;
    float *copy;

    if (!wav || !wav->samples || wav->frame_count == 0 ||
        (wav->channels != 1 && wav->channels != 2) || wav->sample_rate == 0) {
        return 0;
    }

    for (idx = 0; idx < TR_AUDIO_MAX_SOUNDS; idx++) {
        if (!g_audio.sounds[idx].used) break;
    }
    if (idx >= TR_AUDIO_MAX_SOUNDS) return 0;

    sample_count = (size_t)wav->frame_count * (size_t)wav->channels;
    copy = (float *)malloc(sample_count * sizeof(float));
    if (!copy) return 0;
    memcpy(copy, wav->samples, sample_count * sizeof(float));

    memset(&g_audio.sounds[idx], 0, sizeof(g_audio.sounds[idx]));
    g_audio.sounds[idx].used           = 1;
    g_audio.sounds[idx].is_3d          = is_3d ? 1 : 0;
    g_audio.sounds[idx].loop           = 0;
    g_audio.sounds[idx].sample_rate    = wav->sample_rate;
    g_audio.sounds[idx].channels       = wav->channels;
    g_audio.sounds[idx].frame_count    = wav->frame_count;
    g_audio.sounds[idx].samples        = copy;
    g_audio.sounds[idx].default_pitch  = (int32_t)wav->sample_rate;
    g_audio.sounds[idx].default_volume = 1.0f;
    g_audio.sounds[idx].default_pan    = 0.0f;
    return idx + 1;
}

static int32_t start_voice_locked(int32_t sound_id, int32_t entity, int is_music, int force_loop) {
    SoundAsset *snd;
    int idx;
    int chosen = -1;
    double oldest_cursor = -1.0;

    if (sound_id <= 0 || sound_id > TR_AUDIO_MAX_SOUNDS) return 0;
    snd = &g_audio.sounds[sound_id - 1];
    if (!snd->used || !snd->samples || snd->frame_count == 0) return 0;

    for (idx = 0; idx < TR_AUDIO_MAX_VOICES; idx++) {
        if (!g_audio.voices[idx].active) {
            chosen = idx;
            break;
        }
        if (!g_audio.voices[idx].is_music && g_audio.voices[idx].cursor > oldest_cursor) {
            oldest_cursor = g_audio.voices[idx].cursor;
            chosen = idx;
        }
    }
    if (chosen < 0) chosen = 0;

    g_audio.next_gen = (g_audio.next_gen + 1u) & 0x007FFFu;
    if (g_audio.next_gen == 0u) g_audio.next_gen = 1u;

    memset(&g_audio.voices[chosen], 0, sizeof(g_audio.voices[chosen]));
    g_audio.voices[chosen].active     = 1;
    g_audio.voices[chosen].paused     = 0;
    g_audio.voices[chosen].loop       = (force_loop || snd->loop) ? 1 : 0;
    g_audio.voices[chosen].is_music   = is_music ? 1 : 0;
    g_audio.voices[chosen].generation = g_audio.next_gen;
    g_audio.voices[chosen].sound_id   = sound_id;
    g_audio.voices[chosen].entity     = entity;
    g_audio.voices[chosen].cursor     = 0.0;
    g_audio.voices[chosen].pitch      = (snd->default_pitch > 0) ? snd->default_pitch : (int32_t)snd->sample_rate;
    g_audio.voices[chosen].volume     = snd->default_volume;
    g_audio.voices[chosen].pan        = snd->default_pan;

    return make_channel_handle(chosen, g_audio.voices[chosen].generation);
}

/* -------------------------------------------------------------------------- */
/* Software Mixer                                                             */
/* -------------------------------------------------------------------------- */

void audio_render_mix(int16_t *dst_stereo, uint32_t frame_count) {
    uint32_t f;
    int v;
    float mix_buf[2];
    float master;

    if (!dst_stereo || frame_count == 0) return;

    if (!g_audio.lock_ready) {
        memset(dst_stereo, 0, (size_t)frame_count * TR_AUDIO_CHANNELS * sizeof(int16_t));
        return;
    }

    EnterCriticalSection(&g_audio.lock);
    master = clampf(g_audio.master_volume, 0.0f, 2.0f);

    for (f = 0; f < frame_count; f++) {
        mix_buf[0] = 0.0f;
        mix_buf[1] = 0.0f;

        for (v = 0; v < TR_AUDIO_MAX_VOICES; v++) {
            VoiceSlot *vs = &g_audio.voices[v];
            SoundAsset *snd;
            uint32_t i0, i1;
            float frac, sl, sr, gain_l, gain_r, pan;
            double step;

            if (!vs->active || vs->paused) continue;
            if (vs->sound_id <= 0 || vs->sound_id > TR_AUDIO_MAX_SOUNDS) {
                vs->active = 0;
                continue;
            }
            snd = &g_audio.sounds[vs->sound_id - 1];
            if (!snd->used || !snd->samples || snd->frame_count == 0) {
                vs->active = 0;
                continue;
            }

            if (vs->cursor >= (double)snd->frame_count) {
                if (vs->loop) {
                    vs->cursor = fmod(vs->cursor, (double)snd->frame_count);
                } else {
                    vs->active = 0;
                    continue;
                }
            }

            i0 = (uint32_t)vs->cursor;
            i1 = i0 + 1u;
            if (i1 >= snd->frame_count) {
                i1 = vs->loop ? 0u : i0;
            }
            frac = (float)(vs->cursor - (double)i0);

            if (snd->channels == 1) {
                float s0 = snd->samples[i0];
                float s1 = snd->samples[i1];
                float s  = s0 + (s1 - s0) * frac;
                sl = s;
                sr = s;
            } else {
                float l0 = snd->samples[i0 * 2u + 0u];
                float r0 = snd->samples[i0 * 2u + 1u];
                float l1 = snd->samples[i1 * 2u + 0u];
                float r1 = snd->samples[i1 * 2u + 1u];
                sl = l0 + (l1 - l0) * frac;
                sr = r0 + (r1 - r0) * frac;
            }

            pan = clampf(vs->pan, -1.0f, 1.0f);
            gain_l = vs->volume * ((pan > 0.0f) ? (1.0f - pan) : 1.0f);
            gain_r = vs->volume * ((pan < 0.0f) ? (1.0f + pan) : 1.0f);

            mix_buf[0] += sl * gain_l;
            mix_buf[1] += sr * gain_r;

            step = ((vs->pitch > 0) ? (double)vs->pitch : (double)snd->sample_rate) /
                   (double)TR_AUDIO_SAMPLE_RATE;
            if (step < 0.01) step = 0.01;
            if (step > 16.0) step = 16.0;
            vs->cursor += step;

            if (vs->cursor >= (double)snd->frame_count) {
                if (vs->loop) {
                    vs->cursor = fmod(vs->cursor, (double)snd->frame_count);
                } else {
                    vs->active = 0;
                }
            }
        }

        {
            float out_l = clampf(mix_buf[0] * master, -1.0f, 1.0f);
            float out_r = clampf(mix_buf[1] * master, -1.0f, 1.0f);
            dst_stereo[f * 2u + 0u] = (int16_t)(out_l * 32767.0f);
            dst_stereo[f * 2u + 1u] = (int16_t)(out_r * 32767.0f);
        }
    }

    LeaveCriticalSection(&g_audio.lock);
}

/* -------------------------------------------------------------------------- */
/* WinMM Worker Thread                                                        */
/* -------------------------------------------------------------------------- */

static DWORD WINAPI audio_thread_proc(LPVOID param) {
    int i;
    (void)param;

    for (i = 0; i < TR_RING_BUFFERS; i++) {
        memset(&g_audio.headers[i], 0, sizeof(WAVEHDR));
        g_audio.headers[i].lpData         = (LPSTR)g_audio.ring_buf[i];
        g_audio.headers[i].dwBufferLength = (DWORD)(TR_RING_SAMPLES * sizeof(int16_t));
        if (waveOutPrepareHeader(g_audio.wave_out, &g_audio.headers[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
            audio_render_mix(g_audio.ring_buf[i], TR_RING_FRAMES);
            waveOutWrite(g_audio.wave_out, &g_audio.headers[i], sizeof(WAVEHDR));
        }
    }

    while (InterlockedCompareExchange(&g_audio.thread_stop, 0, 0) == 0) {
        WaitForSingleObject(g_audio.wave_event, 20);
        if (InterlockedCompareExchange(&g_audio.thread_stop, 0, 0) != 0) break;

        for (i = 0; i < TR_RING_BUFFERS; i++) {
            if (g_audio.headers[i].dwFlags & WHDR_DONE) {
                audio_render_mix(g_audio.ring_buf[i], TR_RING_FRAMES);
                waveOutWrite(g_audio.wave_out, &g_audio.headers[i], sizeof(WAVEHDR));
            }
        }
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
/* Lifecycle                                                                  */
/* -------------------------------------------------------------------------- */

int audio_init(int allow_device) {
    if (g_audio.initialized) return 1;
    memset(&g_audio, 0, sizeof(g_audio));

    InitializeCriticalSection(&g_audio.lock);
    g_audio.lock_ready    = 1;
    g_audio.master_volume = 1.0f;
    g_audio.rolloff       = 1.0f;
    g_audio.doppler       = 1.0f;
    g_audio.dist_scale    = 1.0f;
    g_audio.next_gen      = 1u;

    if (allow_device && waveOutGetNumDevs() > 0) {
        WAVEFORMATEX wf;
        memset(&wf, 0, sizeof(wf));
        wf.wFormatTag      = WAVE_FORMAT_PCM;
        wf.nChannels       = TR_AUDIO_CHANNELS;
        wf.nSamplesPerSec  = TR_AUDIO_SAMPLE_RATE;
        wf.wBitsPerSample  = 16;
        wf.nBlockAlign     = (WORD)(wf.nChannels * (wf.wBitsPerSample / 8));
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

        g_audio.wave_event = CreateEventA(NULL, FALSE, FALSE, NULL);
        if (g_audio.wave_event) {
            MMRESULT mm = waveOutOpen(&g_audio.wave_out, WAVE_MAPPER, &wf,
                                      (DWORD_PTR)g_audio.wave_event, 0, CALLBACK_EVENT);
            if (mm == MMSYSERR_NOERROR && g_audio.wave_out) {
                InterlockedExchange(&g_audio.thread_stop, 0);
                g_audio.thread = CreateThread(NULL, 0, audio_thread_proc, NULL, 0, NULL);
                if (!g_audio.thread) {
                    waveOutClose(g_audio.wave_out);
                    g_audio.wave_out = NULL;
                    CloseHandle(g_audio.wave_event);
                    g_audio.wave_event = NULL;
                }
            } else {
                CloseHandle(g_audio.wave_event);
                g_audio.wave_event = NULL;
                g_audio.wave_out = NULL;
            }
        }
    }

    g_audio.initialized = 1;
    return 1;
}

void audio_shutdown(void) {
    int i;
    if (!g_audio.initialized) return;

    if (g_audio.thread) {
        InterlockedExchange(&g_audio.thread_stop, 1);
        if (g_audio.wave_event) SetEvent(g_audio.wave_event);
        WaitForSingleObject(g_audio.thread, 2000);
        CloseHandle(g_audio.thread);
        g_audio.thread = NULL;
    }

    if (g_audio.wave_out) {
        waveOutReset(g_audio.wave_out);
        for (i = 0; i < TR_RING_BUFFERS; i++) {
            if (g_audio.headers[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(g_audio.wave_out, &g_audio.headers[i], sizeof(WAVEHDR));
            }
        }
        waveOutClose(g_audio.wave_out);
        g_audio.wave_out = NULL;
    }

    if (g_audio.wave_event) {
        CloseHandle(g_audio.wave_event);
        g_audio.wave_event = NULL;
    }

    EnterCriticalSection(&g_audio.lock);
    for (i = 0; i < TR_AUDIO_MAX_SOUNDS; i++) {
        free_sound_slot_locked(i);
    }
    memset(g_audio.voices, 0, sizeof(g_audio.voices));
    g_audio.music_sound_id = 0;
    g_audio.music_channel  = 0;
    LeaveCriticalSection(&g_audio.lock);

    DeleteCriticalSection(&g_audio.lock);
    g_audio.lock_ready  = 0;
    g_audio.initialized = 0;
}

int audio_is_device_open(void) {
    return g_audio.wave_out ? 1 : 0;
}

void audio_set_suppressed(int suppressed) {
    InterlockedExchange(&g_audio.suppressed, suppressed ? 1 : 0);
}

int audio_is_suppressed(void) {
    return (InterlockedCompareExchange(&g_audio.suppressed, 0, 0) != 0) ? 1 : 0;
}

void audio_set_master_volume(float vol) {
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    g_audio.master_volume = clampf(vol, 0.0f, 2.0f);
    LeaveCriticalSection(&g_audio.lock);
}

float audio_get_master_volume(void) {
    float v = 1.0f;
    if (!g_audio.lock_ready) return v;
    EnterCriticalSection(&g_audio.lock);
    v = g_audio.master_volume;
    LeaveCriticalSection(&g_audio.lock);
    return v;
}

void audio_set_listener_pose(float x, float y, float z, float yaw_deg) {
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    g_audio.listener_x   = x;
    g_audio.listener_y   = y;
    g_audio.listener_z   = z;
    g_audio.listener_yaw = yaw_deg;
    LeaveCriticalSection(&g_audio.lock);
}

void audio_set_3d_distance_factor(float scale) {
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    g_audio.dist_scale = (scale > 0.0001f) ? scale : 1.0f;
    LeaveCriticalSection(&g_audio.lock);
}

void audio_reset_all_voices(void) {
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    memset(g_audio.voices, 0, sizeof(g_audio.voices));
    g_audio.music_channel = 0;
    LeaveCriticalSection(&g_audio.lock);
}

/* -------------------------------------------------------------------------- */
/* Blitz3D Sound / Channel / Music APIs                                       */
/* -------------------------------------------------------------------------- */

static int32_t load_sound_common(const char *file, int is_3d) {
    TRWav wav;
    int32_t id = 0;

    if (!file || file[0] == '\0') return 0;
    if (!g_audio.initialized) audio_init(1);

    memset(&wav, 0, sizeof(wav));
    if (!wav_load_vfs(file, &wav)) {
        if (!wav_load_os(file, &wav)) {
            return 0;
        }
    }

    EnterCriticalSection(&g_audio.lock);
    id = alloc_sound_from_wav_locked(&wav, is_3d);
    LeaveCriticalSection(&g_audio.lock);

    wav_free(&wav);
    return id;
}

int32_t bb_audio_load_sound(const char *file) {
    return load_sound_common(file, 0);
}

int32_t bb_audio_load_3d_sound(const char *file) {
    return load_sound_common(file, 1);
}

int32_t bb_audio_load_sound_wav(const TRWav *wav, int is_3d) {
    int32_t id;
    if (!g_audio.initialized) audio_init(1);
    EnterCriticalSection(&g_audio.lock);
    id = alloc_sound_from_wav_locked(wav, is_3d);
    LeaveCriticalSection(&g_audio.lock);
    return id;
}

void bb_audio_free_sound(int32_t sound) {
    if (!g_audio.lock_ready || sound <= 0 || sound > TR_AUDIO_MAX_SOUNDS) return;
    EnterCriticalSection(&g_audio.lock);
    free_sound_slot_locked(sound - 1);
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_loop_sound(int32_t sound) {
    if (!g_audio.lock_ready || sound <= 0 || sound > TR_AUDIO_MAX_SOUNDS) return;
    EnterCriticalSection(&g_audio.lock);
    if (g_audio.sounds[sound - 1].used) {
        g_audio.sounds[sound - 1].loop = 1;
    }
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_sound_pitch(int32_t sound, int32_t pitch) {
    if (!g_audio.lock_ready || sound <= 0 || sound > TR_AUDIO_MAX_SOUNDS) return;
    EnterCriticalSection(&g_audio.lock);
    if (g_audio.sounds[sound - 1].used) {
        g_audio.sounds[sound - 1].default_pitch = (pitch > 0) ? pitch : 0;
    }
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_sound_volume(int32_t sound, float volume) {
    if (!g_audio.lock_ready || sound <= 0 || sound > TR_AUDIO_MAX_SOUNDS) return;
    EnterCriticalSection(&g_audio.lock);
    if (g_audio.sounds[sound - 1].used) {
        g_audio.sounds[sound - 1].default_volume = clampf(volume, 0.0f, 1.0f);
    }
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_sound_pan(int32_t sound, float pan) {
    if (!g_audio.lock_ready || sound <= 0 || sound > TR_AUDIO_MAX_SOUNDS) return;
    EnterCriticalSection(&g_audio.lock);
    if (g_audio.sounds[sound - 1].used) {
        g_audio.sounds[sound - 1].default_pan = clampf(pan, -1.0f, 1.0f);
    }
    LeaveCriticalSection(&g_audio.lock);
}

int32_t bb_audio_play_sound(int32_t sound) {
    int32_t ch;
    if (!g_audio.lock_ready || audio_is_suppressed()) return 0;
    EnterCriticalSection(&g_audio.lock);
    ch = start_voice_locked(sound, 0, 0, 0);
    LeaveCriticalSection(&g_audio.lock);
    return ch;
}

int32_t bb_audio_emit_sound(int32_t sound, int32_t entity) {
    int32_t ch;
    if (!g_audio.lock_ready || audio_is_suppressed()) return 0;
    EnterCriticalSection(&g_audio.lock);
    ch = start_voice_locked(sound, entity, 0, 0);
    LeaveCriticalSection(&g_audio.lock);
    return ch;
}

int32_t bb_audio_create_listener(int32_t parent, float rolloff, float doppler, float dist_scale) {
    if (!g_audio.initialized) audio_init(1);
    EnterCriticalSection(&g_audio.lock);
    g_audio.listener_entity = parent;
    g_audio.rolloff         = (rolloff >= 0.0f) ? rolloff : 1.0f;
    g_audio.doppler         = (doppler >= 0.0f) ? doppler : 1.0f;
    g_audio.dist_scale      = (dist_scale > 0.0f) ? dist_scale : 1.0f;
    LeaveCriticalSection(&g_audio.lock);
    return 1;
}

void bb_audio_stop_channel(int32_t channel) {
    VoiceSlot *vs;
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    vs = resolve_channel(channel);
    if (vs) {
        if (channel == g_audio.music_channel) {
            g_audio.music_channel = 0;
        }
        vs->active = 0;
    }
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_pause_channel(int32_t channel) {
    VoiceSlot *vs;
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    vs = resolve_channel(channel);
    if (vs) vs->paused = 1;
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_resume_channel(int32_t channel) {
    VoiceSlot *vs;
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    vs = resolve_channel(channel);
    if (vs) vs->paused = 0;
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_channel_pitch(int32_t channel, int32_t pitch) {
    VoiceSlot *vs;
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    vs = resolve_channel(channel);
    if (vs && pitch > 0) vs->pitch = pitch;
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_channel_volume(int32_t channel, float volume) {
    VoiceSlot *vs;
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    vs = resolve_channel(channel);
    if (vs) vs->volume = clampf(volume, 0.0f, 1.0f);
    LeaveCriticalSection(&g_audio.lock);
}

void bb_audio_channel_pan(int32_t channel, float pan) {
    VoiceSlot *vs;
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    vs = resolve_channel(channel);
    if (vs) vs->pan = clampf(pan, -1.0f, 1.0f);
    LeaveCriticalSection(&g_audio.lock);
}

int32_t bb_audio_channel_playing(int32_t channel) {
    int playing = 0;
    if (!g_audio.lock_ready) return 0;
    EnterCriticalSection(&g_audio.lock);
    if (resolve_channel(channel) != NULL) playing = 1;
    LeaveCriticalSection(&g_audio.lock);
    return playing;
}

int32_t bb_audio_play_music(const char *file, int32_t mode) {
    int32_t sid, ch;
    (void)mode;
    if (audio_is_suppressed()) return 0;
    bb_audio_stop_music();
    sid = load_sound_common(file, 0);
    if (sid <= 0) return 0;

    EnterCriticalSection(&g_audio.lock);
    g_audio.music_sound_id = sid;
    ch = start_voice_locked(sid, 0, 1, 1);
    g_audio.music_channel = ch;
    LeaveCriticalSection(&g_audio.lock);
    return ch;
}

void bb_audio_stop_music(void) {
    if (!g_audio.lock_ready) return;
    EnterCriticalSection(&g_audio.lock);
    if (g_audio.music_channel > 0) {
        VoiceSlot *vs = resolve_channel(g_audio.music_channel);
        if (vs) vs->active = 0;
        g_audio.music_channel = 0;
    }
    if (g_audio.music_sound_id > 0) {
        free_sound_slot_locked(g_audio.music_sound_id - 1);
        g_audio.music_sound_id = 0;
    }
    LeaveCriticalSection(&g_audio.lock);
}
