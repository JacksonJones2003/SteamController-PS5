/* sc2_pcm.h — PS5 haptic-audio to Steam Controller grip PCM conversion.
 *
 * The PS5's DualSense haptic ports deliver 48 kHz s16/float stereo (or mono)
 * actuator audio. The Steam Controller 2026 grips accept G.711 µ-law PCM at
 * 4 kHz (mode 9). This module converts one port's stream into 4 kHz stereo
 * µ-law with bounded streaming state; it performs no USB I/O. */
#ifndef SC2_PCM_H
#define SC2_PCM_H

#include <stddef.h>
#include <stdint.h>

#define SC2_PCM_OUTPUT_RATE 4000u

typedef struct {
    uint32_t rate;
    uint8_t channels;
    uint8_t format;       /* 0 = s16 LE, 1 = float32 LE */
    uint8_t initialized;
    uint8_t pad;
    uint32_t phase;       /* source-rate accumulator; outputs when >= rate */
    uint32_t accumulated; /* source frames in the current output bin */
    int64_t sum_left;
    int64_t sum_right;
} sc2_pcm_t;

/* reset/config clear streaming state. configure(rate==0) uses 48000 Hz. */
void sc2_pcm_reset(sc2_pcm_t *pcm);
int sc2_pcm_configure(sc2_pcm_t *pcm, uint32_t rate, unsigned channels, unsigned format);

/* Feed one source block and append up to capacity 4 kHz µ-law stereo frames.
 * Returns the number of output frames, or -1 for invalid input/capacity. */
int sc2_pcm_feed(sc2_pcm_t *pcm, const uint8_t *data, size_t frames,
                 uint8_t *left_ulaw, uint8_t *right_ulaw, size_t capacity);

/* G.711 µ-law; silence is 0xFF. */
uint8_t sc2_pcm_ulaw_from_s16(int16_t sample);

#endif
