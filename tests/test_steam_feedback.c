#include "steam_feedback.h"

#include <stdio.h>
#include <string.h>

static int failures;
static int checks;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static void test_pulse_reports(void) {
    uint8_t report[STEAM_HAPTIC_PULSE_SIZE];
    memset(report, 0xaa, sizeof(report));
    CHECK(steam_feedback_encode_pulse(report, sizeof(report), STEAM_HAPTIC_LEFT,
                                      0x1234, 0xabcd, 0x0102) == 8);
    CHECK(report[0] == 0x81 && report[1] == 1); /* wire order swaps pads */
    CHECK(report[2] == 0x34 && report[3] == 0x12);
    CHECK(report[4] == 0xcd && report[5] == 0xab);
    CHECK(report[6] == 0x02 && report[7] == 0x01);
    CHECK(steam_feedback_encode_pulse(report, sizeof(report), STEAM_HAPTIC_RIGHT,
                                      1, 2, 3) == 8);
    CHECK(report[1] == 0);
    CHECK(steam_feedback_encode_pulse(report, sizeof(report), STEAM_HAPTIC_BOTH,
                                      1, 2, 3) == 8);
    CHECK(report[1] == 2);
    CHECK(steam_feedback_encode_pulse(report, sizeof(report) - 1, 0, 1, 2, 3) == -1);
    CHECK(steam_feedback_encode_pulse(report, sizeof(report), -1, 1, 2, 3) == -1);
    CHECK(steam_feedback_encode_pulse(report, sizeof(report), 3, 1, 2, 3) == -1);
    CHECK(steam_feedback_encode_pulse(NULL, sizeof(report), 0, 1, 2, 3) == -1);
}

static void test_rumble_reports(void) {
    uint8_t report[STEAM_HAPTIC_RUMBLE_SIZE];
    memset(report, 0xaa, sizeof(report));
    CHECK(steam_feedback_encode_rumble(report, sizeof(report), 0x1234, 0xabcd) == 10);
    CHECK(report[0] == 0x80 && report[1] == 0);
    CHECK(report[2] == 0 && report[3] == 0);
    CHECK(report[4] == 0x34 && report[5] == 0x12 && report[6] == 2);
    CHECK(report[7] == 0xcd && report[8] == 0xab && report[9] == 0);
    CHECK(steam_feedback_encode_rumble(report, sizeof(report) - 1, 1, 2) == -1);
    CHECK(steam_feedback_encode_rumble(NULL, sizeof(report), 1, 2) == -1);
}

static void test_pcm_reports(void) {
    uint8_t config[STEAM_HAPTIC_PCM_CONFIG_SIZE];
    memset(config, 0xaa, sizeof(config));
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config),
                                           STEAM_HAPTIC_PCM_OP_OFF,
                                           STEAM_HAPTIC_PCM_TARGET_BOTH,
                                           STEAM_HAPTIC_PCM_MODE_ULAW_4KHZ) == 4);
    CHECK(config[0] == 0x86 && config[1] == 1 && config[2] == 2 && config[3] == 9);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config),
                                           STEAM_HAPTIC_PCM_OP_ON,
                                           STEAM_HAPTIC_PCM_TARGET_BOTH,
                                           STEAM_HAPTIC_PCM_MODE_ULAW_4KHZ) == 4);
    CHECK(config[0] == 0x86 && config[1] == 2 && config[2] == 2 && config[3] == 9);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config) - 1, 1, 2, 9) == -1);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config), 0, 2, 9) == -1);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config), 3, 2, 9) == -1);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config), 1, -1, 9) == -1);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config), 1, 4, 9) == -1);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config), 1, 2, -1) == -1);
    CHECK(steam_feedback_encode_pcm_config(config, sizeof(config), 1, 2, 256) == -1);
    CHECK(steam_feedback_encode_pcm_config(NULL, sizeof(config), 1, 2, 9) == -1);

    uint8_t left[STEAM_HAPTIC_PCM_CHANNEL_SAMPLES];
    uint8_t right[STEAM_HAPTIC_PCM_CHANNEL_SAMPLES];
    for (unsigned i = 0; i < STEAM_HAPTIC_PCM_CHANNEL_SAMPLES; ++i) {
        left[i] = (uint8_t)(i + 1);
        right[i] = (uint8_t)(0x80 + i);
    }
    uint8_t report[STEAM_HAPTIC_PCM_REPORT_SIZE];
    memset(report, 0x00, sizeof(report));
    CHECK(steam_feedback_encode_pcm(report, sizeof(report), left, right,
                                    STEAM_HAPTIC_PCM_CHANNEL_SAMPLES) == 64);
    CHECK(report[0] == 0x88 && report[1] == 31);
    CHECK(memcmp(report + 2, left, 31) == 0);
    CHECK(memcmp(report + 33, right, 31) == 0);

    /* Short blocks keep the 31-byte channel layout and pad with 0xFF. */
    memset(report, 0x00, sizeof(report));
    CHECK(steam_feedback_encode_pcm(report, sizeof(report), left, right, 5) == 64);
    CHECK(report[0] == 0x88 && report[1] == 31);
    CHECK(memcmp(report + 2, left, 5) == 0);
    CHECK(memcmp(report + 33, right, 5) == 0);
    for (unsigned i = 5; i < 31; ++i) {
        CHECK(report[2 + i] == 0xff);
        CHECK(report[33 + i] == 0xff);
    }

    memset(report, 0x00, sizeof(report));
    CHECK(steam_feedback_encode_pcm(report, sizeof(report), left, right, 0) == 64);
    CHECK(report[0] == 0x88 && report[1] == 31);
    for (unsigned i = 2; i < sizeof(report); ++i) CHECK(report[i] == 0xff);

    CHECK(steam_feedback_encode_pcm(report, sizeof(report), left, right, 32) == -1);
    CHECK(steam_feedback_encode_pcm(report, sizeof(report) - 1, left, right, 31) == -1);
    CHECK(steam_feedback_encode_pcm(NULL, sizeof(report), left, right, 31) == -1);
    CHECK(steam_feedback_encode_pcm(report, sizeof(report), NULL, right, 31) == -1);
    CHECK(steam_feedback_encode_pcm(report, sizeof(report), left, NULL, 31) == -1);
}

int main(void) {
    test_pulse_reports();
    test_rumble_reports();
    test_pcm_reports();
    if (failures) {
        fprintf(stderr, "%d of %d Steam feedback checks failed\n", failures, checks);
        return 1;
    }
    printf("Steam feedback checks passed (%d checks)\n", checks);
    return 0;
}
