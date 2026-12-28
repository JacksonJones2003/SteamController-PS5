#include "sc2_pcm.h"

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

static void put_s16(uint8_t *p, int16_t v) { memcpy(p, &v, sizeof(v)); }
static void put_f32(uint8_t *p, float v) { memcpy(p, &v, sizeof(v)); }

static void test_ulaw_basics(void) {
    CHECK(sc2_pcm_ulaw_from_s16(0) == 0xff);
    CHECK(sc2_pcm_ulaw_from_s16(32767) == 0x80);
    CHECK(sc2_pcm_ulaw_from_s16(-32768) == 0x00);
    CHECK(sc2_pcm_ulaw_from_s16(1) == sc2_pcm_ulaw_from_s16(0));
}

static void test_48k_stereo_s16(void) {
    sc2_pcm_t pcm;
    uint8_t data[240 * 4];
    uint8_t l[32], r[32];
    for (size_t i = 0; i < 12; i++) { put_s16(data + i * 4, 0); put_s16(data + i * 4 + 2, 0); }
    CHECK(sc2_pcm_configure(&pcm, 48000, 2, 0) == 0);
    CHECK(sc2_pcm_feed(&pcm, data, 12, l, r, sizeof(l)) == 1);
    CHECK(l[0] == 0xff && r[0] == 0xff);
    for (size_t i = 0; i < 240; i++) { put_s16(data + i * 4, 32767); put_s16(data + i * 4 + 2, -32768); }
    CHECK(sc2_pcm_feed(&pcm, data, 12, l, r, sizeof(l)) == 1);
    CHECK(l[0] == 0x80 && r[0] == 0x00);
    CHECK(sc2_pcm_feed(&pcm, data, 239, l, r, sizeof(l)) == 19);
    CHECK(sc2_pcm_feed(&pcm, data, 1, l, r, sizeof(l)) == 1);
}

static void test_partial_and_mono(void) {
    sc2_pcm_t pcm;
    uint8_t mono[12 * 2];
    uint8_t l[8], r[8];
    for (size_t i = 0; i < 12; i++) put_s16(mono + i * 2, 1000);
    CHECK(sc2_pcm_configure(&pcm, 48000, 1, 0) == 0);
    CHECK(sc2_pcm_feed(&pcm, mono, 6, l, r, sizeof(l)) == 0);
    CHECK(sc2_pcm_feed(&pcm, mono + 6 * 2, 6, l, r, sizeof(l)) == 1);
    CHECK(l[0] == r[0]);
    CHECK(l[0] != 0xff);
}

static void test_float(void) {
    sc2_pcm_t pcm;
    uint8_t data[12 * 8];
    uint8_t l[8], r[8];
    for (size_t i = 0; i < 12; i++) { put_f32(data + i * 8, 1.0f); put_f32(data + i * 8 + 4, -1.0f); }
    CHECK(sc2_pcm_configure(&pcm, 48000, 2, 1) == 0);
    CHECK(sc2_pcm_feed(&pcm, data, 12, l, r, sizeof(l)) == 1);
    CHECK(l[0] == 0x80 && r[0] == 0x00);
    for (size_t i = 0; i < 12; i++) { put_f32(data + i * 8, 0.0f); put_f32(data + i * 8 + 4, 0.0f); }
    CHECK(sc2_pcm_feed(&pcm, data, 12, l, r, sizeof(l)) == 1);
    CHECK(l[0] == 0xff && r[0] == 0xff);
}

static void test_bounds(void) {
    sc2_pcm_t pcm;
    uint8_t data[24 * 4], l[1], r[1];
    memset(data, 0, sizeof(data));
    CHECK(sc2_pcm_configure(&pcm, 48000, 2, 0) == 0);
    CHECK(sc2_pcm_feed(&pcm, data, 24, l, r, 1) == -1);
    CHECK(sc2_pcm_configure(&pcm, 48000, 0, 0) == -1);
    CHECK(sc2_pcm_configure(&pcm, 48000, 2, 2) == -1);
    CHECK(sc2_pcm_feed(&pcm, NULL, 0, l, r, 1) == -1);
    CHECK(sc2_pcm_configure(&pcm, 4000, 2, 0) == 0);
    memset(data, 0, sizeof(data));
    CHECK(sc2_pcm_feed(&pcm, data, 1, l, r, 1) == 1);
}

int main(void) {
    test_ulaw_basics();
    test_48k_stereo_s16();
    test_partial_and_mono();
    test_float();
    test_bounds();
    if (failures) {
        fprintf(stderr, "%d of %d SC2 PCM checks failed\n", failures, checks);
        return 1;
    }
    printf("SC2 PCM checks passed (%d checks)\n", checks);
    return 0;
}
