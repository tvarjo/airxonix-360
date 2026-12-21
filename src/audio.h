#ifndef AIRXONIX_AUDIO_H
#define AIRXONIX_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { AX_TRACKS = 10, AX_WAVE_INDEX_BYTES = 416, AX_WAVES = 52 };

#define AX_TAG(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

bool ax_audio_start(const uint8_t wave_index[AX_WAVE_INDEX_BYTES]);
void ax_audio_stop(void);
bool ax_audio_music(unsigned track, float fade_out, float fade_in);
void ax_audio_fade_music(float rate);
void ax_audio_music_step(unsigned elapsed);
void ax_audio_music_balance(float left, float right);
unsigned ax_audio_current_music(void);
bool ax_audio_effect(uint32_t tag, float pan, float gain);
unsigned ax_audio_loop(uint32_t tag, float pan, float gain);
void ax_audio_end_loop(unsigned handle);
void ax_audio_volume(float music, float effects);
void ax_audio_soften_effects(bool soften);
bool ax_audio_test_filter(void);
unsigned ax_audio_played(void);
unsigned ax_audio_wave_count(void);

#endif
