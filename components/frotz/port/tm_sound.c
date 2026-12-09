// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Sound: the sound effects and music of a Blorb file (AIFF and Ogg
// Vorbis; MOD music is not played), and the two bleeps of the Z-machine
// (standard 1.1, section 9). One sample plays at a time, as in Frotz's
// other front ends. The audio task (audio_out.c, core 1) pulls blocks of
// 44100 Hz stereo from tm_sound_fill; the story task starts and stops
// samples under a mutex.

#include "tm_sound.h"

#include <stdlib.h>
#include <string.h>

#include "audio_out.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "frotz.h"
#include "tm_blorb.h"

// Only the declarations: the decoder itself is built from stb_vorbis.c.
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

static const char TAG[] = "sound";

// The memory stb_vorbis works in, for one open Ogg file.
#define VORBIS_ARENA (200 * 1024)
#define OGG_BUF      1024  // frames

enum { KIND_AIFF, KIND_OGG };

typedef struct {
    int      number;
    int      kind;
    uint8_t* data;  // the resource, as in the Blorb file
    uint32_t rate;
    int      channels;
    int      volume;   // 0 to 256
    int      repeats;  // plays still to come after this one; -1: forever
    // AIFF: the sample frames, big-endian.
    const uint8_t* pcm;
    uint32_t       frames;
    int            bytes;  // per sample: 1 or 2
    uint32_t       pos;
    // Ogg Vorbis.
    stb_vorbis* vorbis;
    uint8_t*    arena;
    int16_t     buf[OGG_BUF * 2];
    int         buf_frames, buf_pos;
    // The resampler: the source frames on each side of the output frame,
    // and the distance from the first, in 1/65536.
    int32_t  cur[2], next[2];
    uint32_t frac, step;
    bool     ended;
} voice_t;

static SemaphoreHandle_t lock;
static voice_t*          voice;
static bool              audio_on;
static volatile bool     sound_ended;

// A bleep: a square wave for a tenth of a second.
static volatile int beep_left;    // frames
static volatile int beep_period;  // frames

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t* p) {
    return (uint16_t)(p[0] << 8 | p[1]);
}

// The 80-bit IEEE extended number of an AIFF file's sample rate.
static uint32_t extended_rate(const uint8_t* p) {
    const int      exponent = (be16(p) & 0x7FFF) - 16383;
    const uint32_t mantissa = be32(p + 2);
    if (exponent < 0 || exponent > 31) {
        return 0;
    }
    return mantissa >> (31 - exponent);
}

static bool open_aiff(voice_t* v, uint32_t size) {
    const uint8_t* d = v->data;
    if (size < 12 || memcmp(d, "FORM", 4) != 0 || memcmp(d + 8, "AIFF", 4) != 0) {
        return false;
    }
    uint32_t pos  = 12;
    bool     comm = false;
    while (pos + 8 <= size) {
        const uint32_t len  = be32(d + pos + 4);
        const uint8_t* body = d + pos + 8;
        if (pos + 8 + len > size) {
            break;
        }
        if (memcmp(d + pos, "COMM", 4) == 0 && len >= 18) {
            v->channels   = be16(body);
            v->frames     = be32(body + 2);
            const int bit = be16(body + 6);
            v->bytes      = (bit + 7) / 8;
            v->rate       = extended_rate(body + 8);
            comm          = true;
        } else if (memcmp(d + pos, "SSND", 4) == 0 && len >= 8) {
            v->pcm = body + 8 + be32(body);
        }
        pos += 8 + len + (len & 1);
    }
    if (!comm || v->pcm == NULL || v->channels < 1 || v->bytes < 1 || v->bytes > 2 || v->rate == 0) {
        return false;
    }
    // Not more frames than the file holds.
    const uint32_t have = (uint32_t)(d + size - v->pcm) / (uint32_t)(v->channels * v->bytes);
    if (v->frames > have) {
        v->frames = have;
    }
    return true;
}

static bool open_ogg(voice_t* v, uint32_t size) {
    v->arena = malloc(VORBIS_ARENA);
    if (v->arena == NULL) {
        return false;
    }
    const stb_vorbis_alloc memory = {.alloc_buffer = (char*)v->arena, .alloc_buffer_length_in_bytes = VORBIS_ARENA};
    int                    error  = 0;
    v->vorbis                     = stb_vorbis_open_memory(v->data, (int)size, &error, &memory);
    if (v->vorbis == NULL) {
        ESP_LOGW(TAG, "Sound %d: not an Ogg Vorbis file that plays here (error %d)", v->number, error);
        return false;
    }
    const stb_vorbis_info info = stb_vorbis_get_info(v->vorbis);
    v->rate                    = info.sample_rate;
    v->channels                = 2;  // stb_vorbis mixes to the channels asked for
    return v->rate >= 4000 && v->rate <= 96000;
}

// The next source frame, or false at the end of the sample (after its
// repeats).
static bool read_frame(voice_t* v, int32_t out[2]) {
    for (int tries = 0; tries < 2; tries++) {
        if (v->kind == KIND_AIFF) {
            if (v->pos < v->frames) {
                const uint8_t* p = v->pcm + (size_t)v->pos * v->channels * v->bytes;
                for (int c = 0; c < 2; c++) {
                    const uint8_t* s = p + (c < v->channels ? c : 0) * v->bytes;
                    out[c]           = v->bytes == 2 ? (int16_t)be16(s) : (int8_t)s[0] * 256;
                }
                v->pos++;
                return true;
            }
        } else {
            if (v->buf_pos == v->buf_frames) {
                v->buf_frames = stb_vorbis_get_samples_short_interleaved(v->vorbis, 2, v->buf, OGG_BUF * 2);
                v->buf_pos    = 0;
            }
            if (v->buf_pos < v->buf_frames) {
                out[0] = v->buf[v->buf_pos * 2];
                out[1] = v->buf[v->buf_pos * 2 + 1];
                v->buf_pos++;
                return true;
            }
        }
        // The end: play it again, or stop.
        if (v->repeats == 0) {
            return false;
        }
        if (v->repeats > 0) {
            v->repeats--;
        }
        v->pos = 0;
        if (v->vorbis != NULL) {
            stb_vorbis_seek_start(v->vorbis);
            v->buf_frames = v->buf_pos = 0;
        }
    }
    return false;
}

static int16_t clamp16(int32_t x) {
    return x > 32767 ? 32767 : x < -32768 ? -32768 : (int16_t)x;
}

void tm_sound_fill(int16_t* samples, int frames) {
    memset(samples, 0, (size_t)frames * 2 * sizeof(int16_t));
    xSemaphoreTake(lock, portMAX_DELAY);
    voice_t* v = voice;
    if (v != NULL && !v->ended) {
        for (int i = 0; i < frames; i++) {
            for (int c = 0; c < 2; c++) {
                const int32_t s = v->cur[c] + (int32_t)(((int64_t)(v->next[c] - v->cur[c]) * v->frac) >> 16);
                samples[i * 2 + c] = clamp16(s * v->volume / 256);
            }
            v->frac += v->step;
            while (v->frac >= 0x10000) {
                v->frac -= 0x10000;
                v->cur[0] = v->next[0];
                v->cur[1] = v->next[1];
                if (!read_frame(v, v->next)) {
                    v->ended    = true;
                    sound_ended = true;
                    break;
                }
            }
            if (v->ended) {
                break;
            }
        }
    }
    xSemaphoreGive(lock);
    // The bleep, over the sample.
    for (int i = 0; i < frames && beep_left > 0; i++, beep_left--) {
        const int16_t s = (beep_left / (beep_period / 2)) & 1 ? 6000 : -6000;
        samples[i * 2]     = clamp16(samples[i * 2] + s);
        samples[i * 2 + 1] = clamp16(samples[i * 2 + 1] + s);
    }
}

static void free_voice(voice_t* v) {
    if (v != NULL) {
        free(v->arena);
        free(v->data);
        free(v);
    }
}

// Swaps in a new voice (or none) and frees the old one.
static void set_voice(voice_t* v) {
    xSemaphoreTake(lock, portMAX_DELAY);
    voice_t* old = voice;
    voice        = v;
    sound_ended  = false;
    xSemaphoreGive(lock);
    free_voice(old);
}

// Loads sample `number` from the Blorb file, ready to play.
static voice_t* load_voice(int number) {
    if (tm_blorb_map == NULL || tm_blorb_fp == NULL) {
        return NULL;
    }
    bb_result_t res;
    if (bb_load_resource(tm_blorb_map, bb_method_FilePos, &res, bb_ID_Snd, number) != bb_err_None) {
        ESP_LOGW(TAG, "No sound %d in the Blorb file", number);
        return NULL;
    }
    const uint32_t type = tm_blorb_map->chunks[res.chunknum].type;
    voice_t*       v    = calloc(1, sizeof(voice_t));
    if (v == NULL) {
        return NULL;
    }
    v->number = number;
    v->data   = malloc(res.length);
    if (v->data == NULL || fseek(tm_blorb_fp, res.data.startpos, SEEK_SET) != 0 ||
        fread(v->data, 1, res.length, tm_blorb_fp) != res.length) {
        ESP_LOGW(TAG, "Sound %d: cannot read %u bytes", number, (unsigned)res.length);
        free_voice(v);
        return NULL;
    }
    bool ok = false;
    if (type == bb_ID_FORM) {
        v->kind = KIND_AIFF;
        ok      = open_aiff(v, res.length);
    } else if (type == bb_ID_OGGV) {
        v->kind = KIND_OGG;
        ok      = open_ogg(v, res.length);
    } else {
        ESP_LOGW(TAG, "Sound %d: MOD music does not play here", number);
    }
    if (!ok) {
        free_voice(v);
        return NULL;
    }
    return v;
}

bool tm_sound_start(int number, int volume, int repeats) {
    set_voice(NULL);
    voice_t* v = load_voice(number);
    if (v == NULL) {
        return false;
    }
    // Volume 1 to 8, 255 the loudest; repeats 255 forever (standard 1.1,
    // section 9.4), as Frotz's SDL front end reads them.
    if (volume < 1 || volume > 8) {
        volume = 8;
    }
    v->volume  = volume * 32;
    v->repeats = repeats == 255 ? -1 : repeats < 1 ? 0 : repeats - 1;
    v->step    = (uint32_t)(((uint64_t)v->rate << 16) / AUDIO_SAMPLE_RATE);
    if (!read_frame(v, v->cur) || !read_frame(v, v->next)) {
        free_voice(v);
        return false;
    }
    ESP_LOGI(TAG, "Sound %d: %s, %u Hz, %d channel(s)", number, v->kind == KIND_AIFF ? "AIFF" : "Ogg",
             (unsigned)v->rate, v->channels);
    set_voice(v);
    return true;
}

bool tm_sound_take_ended(void) {
    if (!sound_ended) {
        return false;
    }
    sound_ended = false;
    return true;
}

static void start_audio(void) {
    if (lock == NULL) {
        lock = xSemaphoreCreateMutex();
    }
    if (!audio_on) {
        audio_on = audio_out_start(tm_sound_fill) == ESP_OK;
    }
}

// Frotz's sound functions.

void os_init_sound(void) {
    start_audio();
}

void os_beep(int number) {
    start_audio();
    // 1: a high bleep, 2: a low one.
    beep_period = AUDIO_SAMPLE_RATE / (number == 1 ? 880 : 440);
    beep_left   = AUDIO_SAMPLE_RATE / 10;
}

void os_prepare_sample(int number) {
    (void)number;
}

void os_start_sample(int number, int volume, int repeats, zword eos) {
    (void)eos;  // the core keeps the routine and calls it (end_of_sound)
    start_audio();
    tm_sound_start(number, volume, repeats);
}

void os_stop_sample(int number) {
    if (lock != NULL && voice != NULL && (number == 0 || voice->number == number)) {
        set_voice(NULL);
    }
}

void os_finish_with_sample(int number) {
    os_stop_sample(number);
}
