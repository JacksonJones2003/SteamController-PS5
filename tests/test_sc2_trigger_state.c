/* Host tests for the adaptive-trigger state reported by the game hooks. */
#include "sc2_trigger_state.h"

#include <stdio.h>
#include <string.h>

static int checks;

#define CHECK(expr) do { \
    checks++; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

static int32_t state(uint32_t mode, const uint8_t *p, uint8_t travel, int32_t prev)
{
    return sc2_trigger_effect_state(mode, p, travel, prev);
}

int main(void)
{
    uint8_t p[11];
    memset(p, 0, sizeof(p));

    /* Off and unknown modes report off. */
    CHECK(state(TFX_OFF, p, 255, 0) == SC2_TRIGGER_STATE_OFF);
    CHECK(state(99, p, 255, 0) == SC2_TRIGGER_STATE_OFF);

    /* Feedback: standby below the requested position, active at/above it. */
    p[0] = 4; p[1] = 6;
    CHECK(state(TFX_FEEDBACK, p, 0, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);
    CHECK(state(TFX_FEEDBACK, p, 95, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);
    CHECK(state(TFX_FEEDBACK, p, 96, 0) == SC2_TRIGGER_STATE_FEEDBACK_ACTIVE);
    CHECK(state(TFX_FEEDBACK, p, 255, 0) == SC2_TRIGGER_STATE_FEEDBACK_ACTIVE);
    p[1] = 0;
    CHECK(state(TFX_FEEDBACK, p, 255, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);

    /* Weapon: standby below start, pulling between start and end, fired at end.
     * A fired shot stays fired through a partial release until it falls below
     * the start position; a new pull can then fire again. */
    p[0] = 2; p[1] = 7; p[2] = 6;
    CHECK(state(TFX_WEAPON, p, 63, 0) == SC2_TRIGGER_STATE_WEAPON_STANDBY);
    CHECK(state(TFX_WEAPON, p, 64, 0) == SC2_TRIGGER_STATE_WEAPON_PULLING);
    CHECK(state(TFX_WEAPON, p, 223, 4) == SC2_TRIGGER_STATE_WEAPON_PULLING);
    CHECK(state(TFX_WEAPON, p, 224, 4) == SC2_TRIGGER_STATE_WEAPON_FIRED);
    CHECK(state(TFX_WEAPON, p, 100, SC2_TRIGGER_STATE_WEAPON_FIRED) == SC2_TRIGGER_STATE_WEAPON_FIRED);
    CHECK(state(TFX_WEAPON, p, 63, SC2_TRIGGER_STATE_WEAPON_FIRED) == SC2_TRIGGER_STATE_WEAPON_STANDBY);
    CHECK(state(TFX_WEAPON, p, 100, SC2_TRIGGER_STATE_WEAPON_STANDBY) == SC2_TRIGGER_STATE_WEAPON_PULLING);
    /* End position 9 clamps to 254, not 288. */
    p[0] = 0; p[1] = 9;
    CHECK(state(TFX_WEAPON, p, 253, 0) == SC2_TRIGGER_STATE_WEAPON_PULLING);
    CHECK(state(TFX_WEAPON, p, 254, 0) == SC2_TRIGGER_STATE_WEAPON_FIRED);
    CHECK(state(TFX_WEAPON, p, 255, 0) == SC2_TRIGGER_STATE_WEAPON_FIRED);
    /* Start position 0 means the weapon is already past its start at rest. */
    p[0] = 0; p[1] = 1;
    CHECK(state(TFX_WEAPON, p, 0, 0) == SC2_TRIGGER_STATE_WEAPON_PULLING);
    CHECK(state(TFX_WEAPON, p, 1, 0) == SC2_TRIGGER_STATE_WEAPON_PULLING);
    CHECK(state(TFX_WEAPON, p, 32, 0) == SC2_TRIGGER_STATE_WEAPON_FIRED);

    /* Vibration: standby until position with non-zero amplitude/frequency. */
    p[0] = 3; p[1] = 4; p[2] = 5;
    CHECK(state(TFX_VIBRATION, p, 63, 0) == SC2_TRIGGER_STATE_VIBRATION_STANDBY);
    CHECK(state(TFX_VIBRATION, p, 64, 0) == SC2_TRIGGER_STATE_VIBRATION_ACTIVE);
    p[1] = 0;
    CHECK(state(TFX_VIBRATION, p, 255, 0) == SC2_TRIGGER_STATE_VIBRATION_STANDBY);

    /* Multiple-position feedback: strength of the zone. */
    memset(p, 0, sizeof(p));
    p[5] = 3;
    CHECK(state(TFX_MULTI_FEEDBACK, p, 127, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);
    CHECK(state(TFX_MULTI_FEEDBACK, p, 128, 0) == SC2_TRIGGER_STATE_FEEDBACK_ACTIVE);
    CHECK(state(TFX_MULTI_FEEDBACK, p, 255, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);

    /* Slope feedback: active in [start, end). */
    memset(p, 0, sizeof(p));
    p[0] = 2; p[1] = 5;
    CHECK(state(TFX_SLOPE, p, 31, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);
    CHECK(state(TFX_SLOPE, p, 32, 0) == SC2_TRIGGER_STATE_FEEDBACK_ACTIVE);
    CHECK(state(TFX_SLOPE, p, 64, 0) == SC2_TRIGGER_STATE_FEEDBACK_ACTIVE);
    CHECK(state(TFX_SLOPE, p, 159, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);
    CHECK(state(TFX_SLOPE, p, 160, 0) == SC2_TRIGGER_STATE_FEEDBACK_STANDBY);

    /* Multiple-position vibration: frequency and amplitude of the zone. */
    memset(p, 0, sizeof(p));
    p[0] = 5;
    p[1 + 4] = 2;
    CHECK(state(TFX_MULTI_VIBRATION, p, 95, 0) == SC2_TRIGGER_STATE_VIBRATION_STANDBY);
    CHECK(state(TFX_MULTI_VIBRATION, p, 96, 0) == SC2_TRIGGER_STATE_VIBRATION_ACTIVE);
    CHECK(state(TFX_MULTI_VIBRATION, p, 128, 0) == SC2_TRIGGER_STATE_VIBRATION_STANDBY);
    p[0] = 0;
    CHECK(state(TFX_MULTI_VIBRATION, p, 96, 0) == SC2_TRIGGER_STATE_VIBRATION_STANDBY);

    /* A full Astro-Bot-like two-step pull: stage one stays pulling until the
     * break point, then reports fired. */
    memset(p, 0, sizeof(p));
    p[0] = 3; p[1] = 7; p[2] = 8;
    int32_t s = SC2_TRIGGER_STATE_WEAPON_STANDBY;
    for (int t = 0; t <= 255; t += 16) {
        s = state(TFX_WEAPON, p, (uint8_t)t, s);
        if (t < 96) CHECK(s == SC2_TRIGGER_STATE_WEAPON_STANDBY);
        else if (t < 224) CHECK(s == SC2_TRIGGER_STATE_WEAPON_PULLING);
        else CHECK(s == SC2_TRIGGER_STATE_WEAPON_FIRED);
    }

    printf("test_sc2_trigger_state: %d checks passed\n", checks);
    return 0;
}
