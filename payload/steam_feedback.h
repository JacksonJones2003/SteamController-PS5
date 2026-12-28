#ifndef STEAM_FEEDBACK_H
#define STEAM_FEEDBACK_H

#include <stddef.h>
#include <stdint.h>

enum steam_haptic_side {
    STEAM_HAPTIC_LEFT = 0,
    STEAM_HAPTIC_RIGHT = 1,
    STEAM_HAPTIC_BOTH = 2
};

#define STEAM_HAPTIC_PULSE_SIZE 8
#define STEAM_HAPTIC_RUMBLE_SIZE 10

/* Steam Controller (2026) grip PCM output. Third-party hardware/protocol
 * reports (not independently reproduced on hardware by this project):
 *   https://github.com/trzz1214/RenHDrum/issues/5          (Puck 0x86/0x88,
 *                                                           formats 8/9, 4 kHz)
 *   https://github.com/iczero/steam-controller-stuff       (0x88 31+31 layout)
 *   https://github.com/hifihedgehog/PadForge/issues/381    (0x86 op/target/mode)
 * The legacy 0x80/0x81 formats above are from Linux hid-steam Ibex; the PCM
 * reports below are from the third-party reports listed here:
 *   0x86 config (4 bytes): [0x86, op, target, mode]
 *        op 1 = off, op 2 = on; target 2 = both grip actuators;
 *        mode 9 = G.711 u-law 4 kHz.
 *   0x88 data (64 bytes): [0x88, 31, left[31], right[31]]
 *        byte 1 is bytes per channel (31 samples = 7.75 ms at 4 kHz);
 *        silence is u-law 0xFF; short blocks are padded with silence.
 * Both report IDs are OUTPUT reports only. Sending report 0x86 as a HID
 * FEATURE report is the controller factory reset, so callers must never
 * route 0x86/0x88 through a feature (SET_REPORT type 3) transport. */
#define STEAM_HAPTIC_PCM_CONFIG_SIZE 4
#define STEAM_HAPTIC_PCM_REPORT_SIZE 64
#define STEAM_HAPTIC_PCM_CHANNEL_SAMPLES 31

enum steam_haptic_pcm_op {
    STEAM_HAPTIC_PCM_OP_OFF = 1,
    STEAM_HAPTIC_PCM_OP_ON = 2
};

#define STEAM_HAPTIC_PCM_TARGET_BOTH 2
#define STEAM_HAPTIC_PCM_MODE_ULAW_4KHZ 9

/* Serialize verified upstream report layouts. Returns encoded length, or -1
 * for invalid arguments/capacity. No USB I/O or timing is performed here. */
int steam_feedback_encode_pulse(uint8_t *out, size_t capacity, int side,
                                uint16_t on_us, uint16_t off_us,
                                uint16_t repeat);
int steam_feedback_encode_rumble(uint8_t *out, size_t capacity,
                                 uint16_t left, uint16_t right);
int steam_feedback_encode_pcm_config(uint8_t *out, size_t capacity,
                                     int op, int target, int mode);
/* frames must be 0..31; the report always carries 31 bytes per channel and
 * pads unused samples with 0xFF silence. */
int steam_feedback_encode_pcm(uint8_t *out, size_t capacity,
                              const uint8_t *left_ulaw,
                              const uint8_t *right_ulaw, size_t frames);

#endif
