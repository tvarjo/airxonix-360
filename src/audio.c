#include "audio.h"
#include "wire.h"

#include <xsdk/audio.h>
#include <xsdk/thread.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SOURCE_RATE = 22050, VOICES = 12 };

struct AudioBytes {
    uint8_t *data;
    size_t size;
};

struct Wave {
    uint32_t tag;
    size_t offset, size;
};

struct Voice {
    const uint8_t *data;
    size_t index, size;
    unsigned phase;
    float left, right;
    bool loop;
};

struct EffectsFilter {
    float first, second;
};

static struct {
    struct AudioBytes bank, track, pending_track;
    struct Wave waves[AX_WAVES];
    struct Voice music, effects[VOICES];
    unsigned wave_count, next_effect;
    unsigned track_number, pending_number;
    float music_volume, effects_volume;
    float music_gain, music_rate, pending_fade_in;
    float music_left, music_right;
    struct EffectsFilter filter_left, filter_right;
    float filter_mix;
    bool soften_effects;
    bool started;
} audio;

static pthread_mutex_t mixer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t mixer_thread;
static bool mixer_running, mixer_created;
static void *mix_audio(void *unused);

static bool read_music_file(unsigned track, struct AudioBytes *result)
{
    char path[40];
    snprintf(path, sizeof(path), "game:\\assets\\music\\%02u.mus", track);
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    long length = ftell(file);
    if (length <= 0 || length > 2 * 1024 * 1024 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    uint8_t *data = malloc((size_t)length);
    bool ok = data && fread(data, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (!ok) {
        free(data);
        return false;
    }
    *result = (struct AudioBytes){data, (size_t)length};
    return true;
}

bool ax_audio_start(const uint8_t wave_index[AX_WAVE_INDEX_BYTES])
{
    if (audio.started || !read_music_file(29, &audio.bank))
        return false;
    size_t offset = 0;
    for (unsigned i = 0; i < AX_WAVES; ++i) {
        uint32_t tag = ax_read_le32(wave_index + i * 8);
        size_t length = ax_read_le32(wave_index + i * 8 + 4);
        if (!tag)
            break;
        if (length > audio.bank.size - offset) {
            ax_audio_stop();
            return false;
        }
        size_t played_length = length;
        if (length >= 2000 && (tag == AX_TAG('l', 'e', 'v', 'l') || tag == AX_TAG('g', 'a', 'm', 'e')))
            played_length -= 2000;
        audio.waves[audio.wave_count++] = (struct Wave){tag, offset, played_length};
        offset += length;
    }
    if (!NT_SUCCESS(xsdk_audio_open(XSDK_AUDIO_FRAMES_AHEAD_MAX))) {
        ax_audio_stop();
        return false;
    }
    audio.started = true;
    ax_audio_volume(0.8f, 0.8f);
    ax_audio_music_balance(1, 1);
    mixer_running = true;
    if (pthread_create(&mixer_thread, NULL, mix_audio, NULL) != 0) {
        ax_audio_stop();
        return false;
    }
    mixer_created = true;
    xsdk_thread_place(xsdk_pthread_handle(mixer_thread),
                      xsdk_thread_hardware_thread() < 2 ? 2 : 0);
    return true;
}

void ax_audio_stop(void)
{
    pthread_mutex_lock(&mixer_lock);
    mixer_running = false;
    pthread_mutex_unlock(&mixer_lock);
    if (mixer_created) {
        pthread_join(mixer_thread, NULL);
        mixer_created = false;
    }
    if (audio.started)
        xsdk_audio_close();
    free(audio.pending_track.data);
    free(audio.track.data);
    free(audio.bank.data);
    memset(&audio, 0, sizeof(audio));
}

/* Windows replaces the music stream after the outgoing fade reaches zero. */
static void replace_music(void)
{
    free(audio.track.data);
    audio.track = audio.pending_track;
    audio.track_number = audio.pending_number;
    audio.pending_track = (struct AudioBytes){0};
    audio.music = (struct Voice){.data = audio.track.data, .size = audio.track.size};
    audio.music_rate = audio.track.size ? audio.pending_fade_in : 0;
    audio.music_gain = audio.track.size && audio.music_rate == 0 ? 1 : 0;
}

bool ax_audio_music(unsigned track, float fade_out, float fade_in)
{
    struct AudioBytes bytes;
    if (!audio.started || track >= AX_TRACKS || !read_music_file(track, &bytes))
        return false;
    pthread_mutex_lock(&mixer_lock);
    free(audio.pending_track.data);
    audio.pending_track = bytes;
    audio.pending_number = track;
    audio.pending_fade_in = fade_in;
    if (audio.music_gain == 0 || fade_out == 0)
        replace_music();
    else
        audio.music_rate = -fade_out;
    pthread_mutex_unlock(&mixer_lock);
    return true;
}

void ax_audio_fade_music(float rate)
{
    pthread_mutex_lock(&mixer_lock);
    free(audio.pending_track.data);
    audio.pending_track = (struct AudioBytes){0};
    if (audio.music_gain == 0 || rate == 0)
        replace_music();
    else
        audio.music_rate = -rate;
    pthread_mutex_unlock(&mixer_lock);
}

void ax_audio_music_step(unsigned elapsed)
{
    pthread_mutex_lock(&mixer_lock);
    if (audio.music_rate != 0 && elapsed != 0) {
        audio.music_gain += elapsed * audio.music_rate;
        if (audio.music_gain <= 0)
            replace_music();
        else if (audio.music_gain >= 1) {
            audio.music_gain = 1;
            audio.music_rate = 0;
        }
    }
    pthread_mutex_unlock(&mixer_lock);
}

void ax_audio_music_balance(float left, float right)
{
    pthread_mutex_lock(&mixer_lock);
    audio.music_left = left;
    audio.music_right = right;
    pthread_mutex_unlock(&mixer_lock);
}

unsigned ax_audio_current_music(void)
{
    return audio.music.size ? audio.track_number : AX_TRACKS;
}

static float clamp(float value, float minimum, float maximum)
{
    if (value < minimum)
        return minimum;
    return value > maximum ? maximum : value;
}

static unsigned play_effect(uint32_t tag, float pan, float gain, bool loop)
{
    if (!audio.started)
        return 0;
    for (unsigned i = 0; i < audio.wave_count; ++i) {
        const struct Wave *wave = &audio.waves[i];
        if (wave->tag != tag || wave->size == 0)
            continue;
        for (unsigned attempt = 0; attempt < VOICES; ++attempt) {
            unsigned slot = audio.next_effect++ % VOICES;
            struct Voice *voice = &audio.effects[slot];
            if (voice->loop)
                continue;
            pan = clamp(pan, -1.0f, 1.0f);
            *voice = (struct Voice){.data = audio.bank.data + wave->offset, .size = wave->size,
                .left = gain * (pan > 0.0f ? 1.0f - pan : 1.0f),
                .right = gain * (pan < 0.0f ? 1.0f + pan : 1.0f), .loop = loop};
            return slot + 1;
        }
        break;
    }
    return 0;
}

bool ax_audio_effect(uint32_t tag, float pan, float gain)
{
    pthread_mutex_lock(&mixer_lock);
    unsigned handle = play_effect(tag, pan, gain, false);
    pthread_mutex_unlock(&mixer_lock);
    return handle != 0;
}

unsigned ax_audio_loop(uint32_t tag, float pan, float gain)
{
    pthread_mutex_lock(&mixer_lock);
    unsigned handle = play_effect(tag, pan, gain, true);
    pthread_mutex_unlock(&mixer_lock);
    return handle;
}

void ax_audio_end_loop(unsigned handle)
{
    if (handle == 0 || handle > VOICES)
        return;
    pthread_mutex_lock(&mixer_lock);
    if (audio.effects[handle - 1].loop)
        audio.effects[handle - 1] = (struct Voice){0};
    pthread_mutex_unlock(&mixer_lock);
}

void ax_audio_volume(float music, float effects)
{
    pthread_mutex_lock(&mixer_lock);
    audio.music_volume = clamp(music, 0.0f, 1.0f);
    audio.effects_volume = clamp(effects, 0.0f, 1.0f);
    pthread_mutex_unlock(&mixer_lock);
}

void ax_audio_soften_effects(bool soften)
{
    pthread_mutex_lock(&mixer_lock);
    audio.soften_effects = soften;
    pthread_mutex_unlock(&mixer_lock);
}

static float filter_effect(struct EffectsFilter *filter, float input, float mix)
{
    /* Two one-pole stages roll off the treble. Retain some dry signal for definition. */
    filter->first += 0.44f * (input - filter->first);
    filter->second += 0.44f * (filter->first - filter->second);
    return input + 0.72f * mix * (filter->second - input);
}

static float output_sample(float input, float mix)
{
    float dry = clamp(input, -1.0f, 1.0f);
    const float knee = 0.9f;
    float magnitude = input < 0 ? -input : input;
    if (mix == 0 || magnitude <= knee)
        return dry;

    /* Round peaks as effects stack up, with a continuous slope at the knee. */
    float excess = magnitude - knee;
    float soft = knee + (1.0f - knee) * excess / ((1.0f - knee) + excess);
    return dry + mix * ((input < 0 ? -soft : soft) - dry);
}

/* Original unsigned 8-bit PCM, resampled from 22,050 Hz to XAM's 48 kHz. */
static float sample(struct Voice *voice, bool loop)
{
    if (voice->index == voice->size)
        return 0.0f;
    size_t next = voice->index + 1;
    int from = voice->data[voice->index] - 128;
    int to = next < voice->size ? voice->data[next] - 128 : loop ? voice->data[0] - 128 : 0;
    float value = (from + (to - from) * ((float)voice->phase / XSDK_AUDIO_RATE_HZ)) / 128.0f;
    voice->phase += SOURCE_RATE;
    if (voice->phase >= XSDK_AUDIO_RATE_HZ) {
        voice->phase -= XSDK_AUDIO_RATE_HZ;
        voice->index = loop && next == voice->size ? 0 : next;
    }
    return value;
}

bool ax_audio_test_filter(void)
{
    struct EffectsFilter dc = {0}, treble = {0};
    float held = 0, dry_energy = 0, soft_energy = 0;
    for (unsigned i = 0; i < 512; ++i) {
        float input = i % 8 < 4 ? 0.5f : -0.5f;
        float filtered = filter_effect(&treble, input, 1);
        held = filter_effect(&dc, 0.25f, 1);
        dry_energy += input * input;
        soft_energy += filtered * filtered;
    }
    return held > 0.249f && held < 0.251f && soft_energy < dry_energy * 0.4f &&
           output_sample(1.2f, 0) == 1 && output_sample(1.2f, 1) < 1 &&
           output_sample(-1.2f, 1) > -1 && filter_effect(&treble, 0.25f, 0) == 0.25f;
}

static void *mix_audio(void *unused)
{
    (void)unused;
    for (;;) {
        float *frame;
        NTSTATUS status = xsdk_audio_next_frame(10, &frame);
        pthread_mutex_lock(&mixer_lock);
        if (!mixer_running) {
            pthread_mutex_unlock(&mixer_lock);
            break;
        }
        if (status != STATUS_SUCCESS) {
            pthread_mutex_unlock(&mixer_lock);
            if (status != STATUS_IO_TIMEOUT)
                break;
            continue;
        }
        memset(frame, 0, XSDK_AUDIO_FRAME_FLOATS * sizeof(*frame));
        for (unsigned j = 0; j < XSDK_AUDIO_FRAME_SAMPLES; ++j) {
            float music = sample(&audio.music, true) * audio.music_volume * audio.music_gain;
            float left = 0, right = 0;
            for (unsigned i = 0; i < VOICES; ++i) {
                struct Voice *voice = &audio.effects[i];
                float effect = sample(voice, voice->loop) * audio.effects_volume;
                left += effect * voice->left;
                right += effect * voice->right;
            }
            float step = audio.soften_effects ? 0.004f : -0.004f;
            audio.filter_mix = clamp(audio.filter_mix + step, 0, 1);
            float mix = audio.filter_mix;
            left = filter_effect(&audio.filter_left, left, mix) + music * audio.music_left;
            right = filter_effect(&audio.filter_right, right, mix) + music * audio.music_right;
            frame[XSDK_AUDIO_FRONT_LEFT * XSDK_AUDIO_FRAME_SAMPLES + j] = output_sample(left, mix);
            frame[XSDK_AUDIO_FRONT_RIGHT * XSDK_AUDIO_FRAME_SAMPLES + j] = output_sample(right, mix);
        }
        pthread_mutex_unlock(&mixer_lock);
        xsdk_audio_queue_frame();
    }
    return NULL;
}

unsigned ax_audio_played(void)
{
    XsdkAudioStats stats = {0};
    if (audio.started)
        xsdk_audio_stats(&stats);
    return stats.played;
}

unsigned ax_audio_wave_count(void)
{
    return audio.wave_count;
}
