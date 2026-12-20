/*
 * audio_winmm.h - Pure WinMM waveOut 44.1 kHz 16-bit Stereo Software Mixer
 *                 for TricycleRacersRecomp.
 *
 * Implements all bb_audio_* symbols declared in recomp/src/runtime/bb_subsystems.h
 * plus the full Blitz3D LoadSound/SoundPitch/SoundVolume/SoundPan/PlaySound/
 * Channel APIs/PlayMusic/StopMusic API.
 *
 * Features:
 *   - Triple-buffered WinMM waveOut output ring (44.1 kHz, 16-bit stereo PCM).
 *   - Graceful silent fallback if no audio device is present (headless/sandbox).
 *   - Consumes normalized interleaved float PCM from recomp/src/assets/wav_loader.h.
 *   - Rollback suppression: audio_set_suppressed(1) skips triggering new voices
 *     during deterministic rollback replay ticks.
 */

#ifndef TR_AUDIO_WINMM_H
#define TR_AUDIO_WINMM_H

#include <stdint.h>
#include <stddef.h>
#include "../runtime/bb_subsystems.h"
#include "../assets/wav_loader.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TR_AUDIO_SAMPLE_RATE  44100u
#define TR_AUDIO_CHANNELS     2u
#define TR_AUDIO_MAX_SOUNDS   128
#define TR_AUDIO_MAX_VOICES   64

/* -------------------------------------------------------------------------- */
/* Lifecycle & Mixing Control                                                 */
/* -------------------------------------------------------------------------- */

/* Initialize the mixer and attempt to open a WinMM waveOut device.
 * If allow_device == 0, runs purely in headless software-mix mode.
 * Always returns 1 unless fatal OS lock creation fails; check
 * audio_is_device_open() to see if physical hardware playback is active. */
int  audio_init(int allow_device);
void audio_shutdown(void);
int  audio_is_device_open(void);

/* Rollback suppression: skip triggering new voices when suppressed != 0. */
void audio_set_suppressed(int suppressed);
int  audio_is_suppressed(void);

/* Master gain scalar [0.0, 2.0] (default 1.0). */
void  audio_set_master_volume(float vol);
float audio_get_master_volume(void);

/* Render frame_count stereo interleaved int16_t frames into dst_stereo.
 * Thread-safe and callable even with no physical audio device open. */
void audio_render_mix(int16_t *dst_stereo, uint32_t frame_count);

/* Optional 3D attenuation hook (listener/entity positions updated by host). */
void audio_set_listener_pose(float x, float y, float z, float yaw_deg);
void audio_set_3d_distance_factor(float scale);
void audio_reset_all_voices(void);

/* -------------------------------------------------------------------------- */
/* Blitz3D Sound / Channel / Music APIs                                       */
/* -------------------------------------------------------------------------- */

int32_t bb_audio_load_sound(const char *file);
int32_t bb_audio_load_sound_wav(const TRWav *wav, int is_3d);
void    bb_audio_loop_sound(int32_t sound);
void    bb_audio_sound_pitch(int32_t sound, int32_t pitch);
void    bb_audio_sound_volume(int32_t sound, float volume);
void    bb_audio_sound_pan(int32_t sound, float pan);
int32_t bb_audio_play_sound(int32_t sound);

void    bb_audio_stop_channel(int32_t channel);
void    bb_audio_pause_channel(int32_t channel);
void    bb_audio_resume_channel(int32_t channel);
void    bb_audio_channel_pitch(int32_t channel, int32_t pitch);
void    bb_audio_channel_volume(int32_t channel, float volume);
void    bb_audio_channel_pan(int32_t channel, float pan);
int32_t bb_audio_channel_playing(int32_t channel);

int32_t bb_audio_play_music(const char *file, int32_t mode);
void    bb_audio_stop_music(void);

#ifdef __cplusplus
}
#endif

#endif /* TR_AUDIO_WINMM_H */
