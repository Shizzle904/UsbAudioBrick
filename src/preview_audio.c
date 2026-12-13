#define _POSIX_C_SOURCE 200809L
#include "preview_audio.h"

#include <SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static SDL_AudioDeviceID g_dev = 0;
static int               g_audio_inited = 0;
static int               g_mode = PREVIEW_OFF;
static char              g_alsa_dev[64] = "";

/* Synth & pink noise state (owned by SDL audio thread once opened) */
static double   g_phase[5] = {0};
static double   g_lfo_phase = 0.0;
static uint32_t g_rng = 0x12345678u;
static double   g_b0 = 0, g_b1 = 0, g_b2 = 0, g_b3 = 0, g_b4 = 0, g_b5 = 0, g_b6 = 0;

static float next_white(void) {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return ((float)(x & 0x00ffffffu) / 8388608.0f) - 1.0f;
}

static void audio_cb(void *userdata, Uint8 *stream, int len) {
    (void)userdata;
    int16_t *out = (int16_t *)stream;
    int frames = len / (int)(2 * sizeof(int16_t));
    int mode = g_mode;

    if (mode == PREVIEW_OFF) {
        memset(stream, 0, (size_t)len);
        return;
    }

    const double sr = 48000.0;
    if (mode == PREVIEW_PINK_NOISE) {
        for (int i = 0; i < frames; i++) {
            double white = (double)next_white();
            g_b0 = 0.99886 * g_b0 + white * 0.0555179;
            g_b1 = 0.99332 * g_b1 + white * 0.0750759;
            g_b2 = 0.96900 * g_b2 + white * 0.1538520;
            g_b3 = 0.86650 * g_b3 + white * 0.3104856;
            g_b4 = 0.55000 * g_b4 + white * 0.5329522;
            g_b5 = -0.7616 * g_b5 - white * 0.0168980;
            double pink = (g_b0 + g_b1 + g_b2 + g_b3 + g_b4 + g_b5 + g_b6 + white * 0.5362) * 0.04;
            g_b6 = white * 0.115926;
            long v = lrint(pink * 32767.0);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            out[i * 2 + 0] = (int16_t)v;
            out[i * 2 + 1] = (int16_t)v;
        }
    } else {
        /* Warm rich harmonic chord (55Hz bass + 220Hz + 330Hz + 660Hz + 2640Hz shimmer) */
        static const double freqs[5] = { 55.0, 220.0, 329.63, 659.25, 2637.02 };
        static const double amps[5]  = { 0.22, 0.16, 0.12,   0.08,   0.04 };
        for (int i = 0; i < frames; i++) {
            g_lfo_phase += 2.0 * M_PI * 1.2 / sr;
            if (g_lfo_phase > 2.0 * M_PI) g_lfo_phase -= 2.0 * M_PI;
            double env = 0.72 + 0.28 * sin(g_lfo_phase);

            double sum = 0.0;
            for (int k = 0; k < 5; k++) {
                g_phase[k] += 2.0 * M_PI * freqs[k] / sr;
                if (g_phase[k] > 2.0 * M_PI) g_phase[k] -= 2.0 * M_PI;
                sum += amps[k] * sin(g_phase[k]);
            }
            double s = sum * env;
            long v = lrint(s * 32767.0);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            out[i * 2 + 0] = (int16_t)v;
            out[i * 2 + 1] = (int16_t)v;
        }
    }
}

static void open_preview_device(void) {
    if (g_dev != 0) return;
    if (!g_audio_inited) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return;
        g_audio_inited = 1;
    }
    const char *prev = getenv("AUDIODEV");
    char saved[64] = "";
    int had_prev = 0;
    if (prev) {
        snprintf(saved, sizeof(saved), "%s", prev);
        had_prev = 1;
    }
    if (g_alsa_dev[0]) setenv("AUDIODEV", g_alsa_dev, 1);
    else unsetenv("AUDIODEV");

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = audio_cb;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);

    if (had_prev) setenv("AUDIODEV", saved, 1);
    else unsetenv("AUDIODEV");

    if (g_dev != 0) {
        SDL_PauseAudioDevice(g_dev, 0);
    }
}

void preview_audio_set_device(const char *alsa_dev) {
    const char *want = (alsa_dev && alsa_dev[0]) ? alsa_dev : "";
    if (strcmp(g_alsa_dev, want) == 0) return;
    snprintf(g_alsa_dev, sizeof(g_alsa_dev), "%s", want);
    if (g_dev != 0) {
        SDL_CloseAudioDevice(g_dev);
        g_dev = 0;
        if (g_mode != PREVIEW_OFF) open_preview_device();
    }
}

void preview_audio_set_mode(int mode) {
    if (mode < 0 || mode >= PREVIEW_COUNT) mode = PREVIEW_OFF;
    g_mode = mode;

    if (mode == PREVIEW_OFF) {
        if (g_dev != 0) {
            SDL_CloseAudioDevice(g_dev);
            g_dev = 0;
        }
        return;
    }
    open_preview_device();
}

int preview_audio_get_mode(void) {
    return g_mode;
}

const char *preview_audio_mode_label(int mode) {
    switch (mode) {
    case PREVIEW_CHORD:      return "温暖和弦";
    case PREVIEW_PINK_NOISE: return "粉红噪声";
    default:                 return "关闭";
    }
}

void preview_audio_shutdown(void) {
    preview_audio_set_mode(PREVIEW_OFF);
    if (g_audio_inited) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        g_audio_inited = 0;
    }
}
