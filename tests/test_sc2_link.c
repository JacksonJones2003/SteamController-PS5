/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "controller_sc2.h"
#include "sc2_status.h"
#include "vda_bind_policy.h"
#include <stdio.h>
#include <assert.h>

void (*sc2_notify_fn)(const char *msg);
void sc2_menu_request_close(void){}
void sc2_menu_toggle(void){}
int sc2_menu_filter(uint32_t *mask){(void)mask;return 0;}
void sc2_haptic_rumble_set(uint16_t a,uint16_t b){(void)a;(void)b;}
int sc2_haptic_rumble_for(uint16_t a,uint16_t b,int t){(void)a;(void)b;(void)t;return 0;}
int sc2_haptic_pulse(int p,uint16_t a,uint16_t b,uint16_t n){(void)p;(void)a;(void)b;(void)n;return 0;}
static sc2_profile_t g_profile;
void sc2_active_get_versioned(sc2_profile_t *p,uint32_t *g){*p=g_profile;*g=1;}

static void put_s16(uint8_t *p, int16_t value) {
    uint16_t raw = (uint16_t)value;
    p[0] = (uint8_t)raw;
    p[1] = (uint8_t)(raw >> 8);
}

int main(void) {
    vda_ps_replay_t ps = {0};
    assert(!vda_ps_replay(&ps,1,1,0,1,0) && ps.pending);
    assert(!vda_ps_replay(&ps,0,0,1,0,120) && !ps.pending);
    assert(!vda_ps_replay(&ps,1,0,1,0,121));
    assert(!vda_ps_replay(&ps,1,1,0,1,130));
    assert(vda_ps_replay(&ps,1,0,1,0,140));
    assert(!vda_ps_replay(&ps,0,0,1,0,142) && !ps.until);
    assert(!vda_ps_replay(&ps,1,0,1,0,145));
    sc2_input_state_t state;
    sc2_input_state_reset(&state);
    ScePadData pad = { .buttons = SCE_PAD_BUTTON_PS };
    sc2_status_snapshot_t snap;
    int link = 1;
    const uint8_t lost[] = {0x79,1}, wake[] = {0x79,2}, short_input[] = {0x42};
    const uint8_t valid[30] = {0x42};
    for (int i=0; i<2; ++i) {
        assert(sc2_handle_packet(lost,sizeof(lost),&pad,&link,&state)==1);
        assert(!link && !pad.buttons && pad.leftStick.x==128);
    }
    assert(sc2_handle_packet(short_input,sizeof(short_input),&pad,&link,&state)==1);
    sc2_status_snapshot(&snap);
    assert(!link && !snap.live_connected && !pad.buttons);
    assert(!sc2_handle_packet(wake,sizeof(wake),&pad,&link,&state) && !link);
    assert(sc2_handle_packet(valid,sizeof(valid),&pad,&link,&state)==1 && link);
    g_profile.lpad = PAD_SWIPE;
    g_profile.rpad = PAD_OFF;
    g_profile.deadzone = 9;
    uint8_t swipe[30] = {0x42};
    swipe[5] = 0x02; /* left pad touched */
    put_s16(swipe + 18, 10000);
    put_s16(swipe + 20, 0);
    sc2_input_state_reset(&state);
    link = 1;
    /* The first report after a reset establishes the profile boundary and is
     * deliberately neutral; prime it before starting the gesture. */
    assert(sc2_handle_packet(valid, sizeof(valid), &pad, &link, &state) == 1);
    assert(sc2_handle_packet(swipe, sizeof(swipe), &pad, &link, &state) == 1);
    assert(link && pad.leftStick.x == 128 && pad.leftStick.y == 128);
    put_s16(swipe + 18, 20000);
    assert(sc2_handle_packet(swipe, sizeof(swipe), &pad, &link, &state) == 1);
    assert(pad.leftStick.x > 128 && pad.leftStick.x < 255 && pad.leftStick.y == 128);
    swipe[5] = 0;
    assert(sc2_handle_packet(swipe, sizeof(swipe), &pad, &link, &state) == 1);
    assert(pad.leftStick.x == 128 && pad.leftStick.y == 128);
    puts("SC2 disconnect, validated wake, and relative swipe passed");
    return 0;
}
