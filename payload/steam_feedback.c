#include "steam_feedback.h"

#include <string.h>

static void put16le(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

int steam_feedback_encode_pulse(uint8_t *out, size_t capacity, int side,
                                uint16_t on_us, uint16_t off_us,
                                uint16_t repeat) {
    if (!out || capacity < STEAM_HAPTIC_PULSE_SIZE ||
        side < STEAM_HAPTIC_LEFT || side > STEAM_HAPTIC_BOTH) return -1;
    memset(out, 0, STEAM_HAPTIC_PULSE_SIZE);
    out[0] = 0x81;
    out[1] = (uint8_t)(side < STEAM_HAPTIC_BOTH ? side ^ 1 : STEAM_HAPTIC_BOTH);
    put16le(out + 2, on_us);
    put16le(out + 4, off_us);
    put16le(out + 6, repeat);
    return STEAM_HAPTIC_PULSE_SIZE;
}

int steam_feedback_encode_rumble(uint8_t *out, size_t capacity,
                                 uint16_t left, uint16_t right) {
    if (!out || capacity < STEAM_HAPTIC_RUMBLE_SIZE) return -1;
    memset(out, 0, STEAM_HAPTIC_RUMBLE_SIZE);
    out[0] = 0x80;
    put16le(out + 4, left);
    out[6] = 2;
    put16le(out + 7, right);
    return STEAM_HAPTIC_RUMBLE_SIZE;
}

/* 0x86 is safe only as an OUTPUT report; see the feature-report warning in
 * steam_feedback.h. This encoder has no transport knowledge. */
int steam_feedback_encode_pcm_config(uint8_t *out, size_t capacity,
                                     int op, int target, int mode) {
    if (!out || capacity < STEAM_HAPTIC_PCM_CONFIG_SIZE ||
        (op != STEAM_HAPTIC_PCM_OP_OFF && op != STEAM_HAPTIC_PCM_OP_ON) ||
        target < 0 || target > 3 || mode < 0 || mode > 0xff) return -1;
    out[0] = 0x86;
    out[1] = (uint8_t)op;
    out[2] = (uint8_t)target;
    out[3] = (uint8_t)mode;
    return STEAM_HAPTIC_PCM_CONFIG_SIZE;
}

int steam_feedback_encode_pcm(uint8_t *out, size_t capacity,
                              const uint8_t *left_ulaw,
                              const uint8_t *right_ulaw, size_t frames) {
    if (!out || capacity < STEAM_HAPTIC_PCM_REPORT_SIZE || !left_ulaw ||
        !right_ulaw || frames > STEAM_HAPTIC_PCM_CHANNEL_SAMPLES) return -1;
    memset(out, 0xff, STEAM_HAPTIC_PCM_REPORT_SIZE);
    out[0] = 0x88;
    out[1] = STEAM_HAPTIC_PCM_CHANNEL_SAMPLES;
    if (frames) {
        memcpy(out + 2, left_ulaw, frames);
        memcpy(out + 2 + STEAM_HAPTIC_PCM_CHANNEL_SAMPLES, right_ulaw, frames);
    }
    return STEAM_HAPTIC_PCM_REPORT_SIZE;
}
