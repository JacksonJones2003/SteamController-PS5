/* sc2_pcm.c — bounded PS5 haptic-audio → SC2 µ-law conversion.
 *
 * Protocol references:
 *  - PS5 vibration ports are 48 kHz stereo s16/float (sceAudioOutOpen type 10
 *    or AudioOut2 type 6); Astro Bot PPSA21564 uses AudioOut2 type 0x6 stereo
 *    and type 0x3 mono speaker.
 *  - Steam Controller 2026 grip PCM is G.711 µ-law at 4 kHz (mode 9) via
 *    reports 0x86/0x88; 31 samples per side per 0x88 report = 7.75 ms.
 * This file only converts; pacing and USB sending live in sc2_haptics.c. */
#include "sc2_pcm.h"

#include <string.h>

void sc2_pcm_reset(sc2_pcm_t *pcm) {
    if (pcm) memset(pcm, 0, sizeof(*pcm));
}

int sc2_pcm_configure(sc2_pcm_t *pcm, uint32_t rate, unsigned channels, unsigned format) {
    if (!pcm || channels == 0 || channels > 8 || (format != 0 && format != 1)) return -1;
    if (rate == 0) rate = 48000;
    memset(pcm, 0, sizeof(*pcm));
    pcm->rate = rate;
    pcm->channels = (uint8_t)channels;
    pcm->format = (uint8_t)format;
    pcm->initialized = 1;
    return 0;
}

uint8_t sc2_pcm_ulaw_from_s16(int16_t sample) {
    int32_t x = (int32_t)sample;
    uint8_t sign = 0;
    if (x < 0) {
        sign = 0x80;
        x = -x;
    }
    if (x > 32635) x = 32635;
    x += 0x84;
    unsigned exponent = 7;
    for (unsigned mask = 0x4000; mask != 0 && (x & (int32_t)mask) == 0; mask >>= 1)
        exponent--;
    unsigned mantissa = ((unsigned)x >> (exponent + 3u)) & 0x0f;
    return (uint8_t)~(sign | (uint8_t)(exponent << 4) | (uint8_t)mantissa);
}

static int32_t float_to_s16(const uint8_t *p) {
    float value;
    memcpy(&value, p, sizeof(value));
    if (value > 1.0f) value = 1.0f;
    if (value < -1.0f) value = -1.0f;
    return (int32_t)(value * 32767.0f);
}

int sc2_pcm_feed(sc2_pcm_t *pcm, const uint8_t *data, size_t frames,
                 uint8_t *left_ulaw, uint8_t *right_ulaw, size_t capacity) {
    if (!pcm || !pcm->initialized || !data || !left_ulaw || !right_ulaw)
        return -1;
    if (pcm->rate < SC2_PCM_OUTPUT_RATE)
        return -1;
    size_t frame_bytes = (size_t)pcm->channels * (pcm->format ? 4u : 2u);
    size_t out = 0;
    for (size_t f = 0; f < frames; f++) {
        const uint8_t *p = data + f * frame_bytes;
        int32_t l, r;
        if (pcm->format) {
            l = float_to_s16(p);
            r = pcm->channels > 1 ? float_to_s16(p + 4) : l;
        } else {
            int16_t sl, sr;
            memcpy(&sl, p, sizeof(sl));
            if (pcm->channels > 1) memcpy(&sr, p + 2, sizeof(sr));
            else sr = sl;
            l = sl;
            r = sr;
        }
        pcm->sum_left += l;
        pcm->sum_right += r;
        pcm->accumulated++;
        pcm->phase += SC2_PCM_OUTPUT_RATE;
        if (pcm->phase < pcm->rate) continue;
        pcm->phase -= pcm->rate;
        if (out >= capacity) return -1;
        int32_t al = (int32_t)(pcm->sum_left / (int64_t)pcm->accumulated);
        int32_t ar = (int32_t)(pcm->sum_right / (int64_t)pcm->accumulated);
        if (al > 32767) al = 32767;
        if (al < -32768) al = -32768;
        if (ar > 32767) ar = 32767;
        if (ar < -32768) ar = -32768;
        left_ulaw[out] = sc2_pcm_ulaw_from_s16((int16_t)al);
        right_ulaw[out] = sc2_pcm_ulaw_from_s16((int16_t)ar);
        out++;
        pcm->sum_left = 0;
        pcm->sum_right = 0;
        pcm->accumulated = 0;
    }
    return (int)out;
}
