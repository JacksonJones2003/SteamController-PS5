/* SPDX-License-Identifier: GPL-3.0-or-later
 * Adaptive-trigger state reported to a game by scePadGetTriggerEffectState.
 *
 * The Steam Controller has no trigger force motor, but some PS5 games (Astro
 * Bot's Twin-Frog Gloves/map boost) check the state the requested effect is in
 * before acting on L2/R2. This maps the game's 56-byte trigger command and the
 * current trigger travel to the DualSense states observed on hardware:
 *   -1 intercepted, 0 off,
 *    1/2 feedback standby/active,
 *    3/4/5 weapon standby/pulling/fired,
 *    6/7 vibration standby/active.
 *
 * `p` is the command's 11-byte parameter block at offset 8 (positions 0-9,
 * strengths/amplitudes 0-8). The weapon "fired" state latches until the
 * trigger returns below its start position, so a late poll after a partial
 * release still reports the shot.
 */
#pragma once

#include <stdint.h>

#include "sc2_trigfx.h"

enum {
    SC2_TRIGGER_STATE_INTERCEPTED  = -1,
    SC2_TRIGGER_STATE_OFF          = 0,
    SC2_TRIGGER_STATE_FEEDBACK_STANDBY = 1,
    SC2_TRIGGER_STATE_FEEDBACK_ACTIVE  = 2,
    SC2_TRIGGER_STATE_WEAPON_STANDBY   = 3,
    SC2_TRIGGER_STATE_WEAPON_PULLING   = 4,
    SC2_TRIGGER_STATE_WEAPON_FIRED     = 5,
    SC2_TRIGGER_STATE_VIBRATION_STANDBY = 6,
    SC2_TRIGGER_STATE_VIBRATION_ACTIVE  = 7,
};

static inline int32_t sc2_trigger_effect_state(uint32_t mode, const uint8_t *p,
                                               uint8_t travel, int32_t previous)
{
    const unsigned pos = travel == 0 ? 0u : travel == 255 ? 9u : 1u + travel / 32u;
    switch (mode) {
    case TFX_FEEDBACK:
        return p[1] != 0 && pos >= p[0]
                   ? SC2_TRIGGER_STATE_FEEDBACK_ACTIVE
                   : SC2_TRIGGER_STATE_FEEDBACK_STANDBY;
    case TFX_WEAPON: {
        if (travel < (unsigned)p[0] * 32u)
            return SC2_TRIGGER_STATE_WEAPON_STANDBY;
        const unsigned end = p[1] * 32u < 254u ? p[1] * 32u : 254u;
        return previous == SC2_TRIGGER_STATE_WEAPON_FIRED || travel >= end
                   ? SC2_TRIGGER_STATE_WEAPON_FIRED
                   : SC2_TRIGGER_STATE_WEAPON_PULLING;
    }
    case TFX_VIBRATION:
        return p[1] != 0 && p[2] != 0 && pos >= p[0]
                   ? SC2_TRIGGER_STATE_VIBRATION_ACTIVE
                   : SC2_TRIGGER_STATE_VIBRATION_STANDBY;
    case TFX_MULTI_FEEDBACK:
        return p[pos] != 0 ? SC2_TRIGGER_STATE_FEEDBACK_ACTIVE
                           : SC2_TRIGGER_STATE_FEEDBACK_STANDBY;
    case TFX_SLOPE:
        return pos >= p[0] && pos < p[1]
                   ? SC2_TRIGGER_STATE_FEEDBACK_ACTIVE
                   : SC2_TRIGGER_STATE_FEEDBACK_STANDBY;
    case TFX_MULTI_VIBRATION:
        return p[0] != 0 && p[1 + pos] != 0
                   ? SC2_TRIGGER_STATE_VIBRATION_ACTIVE
                   : SC2_TRIGGER_STATE_VIBRATION_STANDBY;
    default:
        return SC2_TRIGGER_STATE_OFF;
    }
}
