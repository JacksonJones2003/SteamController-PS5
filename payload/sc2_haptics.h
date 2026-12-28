#pragma once
#include <stddef.h>
#include <stdint.h>
#include <dev/usb/usb.h>
#include <dev/usb/usb_ioctl.h>
#include "slot_registry.h"
#include "usb_session.h"

/* Steam Controller (2026) haptics. Process-wide producers may queue output;
 * only the USB reader that owns the generation-tagged SC2 session may drain it. */
enum { SC2_PAD_LEFT = 0, SC2_PAD_RIGHT = 1, SC2_PAD_BOTH = 2 };

/* 0 = queued, -1 = rejected (no owner, queue full or encode failure). */
int sc2_haptic_pulse(int pad, uint16_t on_us, uint16_t off_us, uint16_t count);
int sc2_haptic_tick(void);                        /* short UI click, both sides */
/* Nonzero notification, positive duration starting at first dispatch.
 * Drop if not started within 200 ms or superseded by newer demand. */
int sc2_haptic_rumble_for(uint16_t left, uint16_t right, int ms);
/* Game cleanup (0,0) stops only sustained levels, never a timed effect. */
void sc2_haptic_game_rumble(uint16_t left, uint16_t right);
/* Explicit 0,0 stops all rumble, including pending notifications. */
void sc2_haptic_rumble_set(uint16_t left, uint16_t right);

/* Steam Controller 2026 grip PCM output (0x88 stereo u-law, 4 kHz, fixed
 * mode 9 for Puck and wired initially). Caller supplies ready 4 kHz u-law
 * frames already split per channel; no
 * resampling or u-law encoding is done here. sc2_haptic_service() drains the
 * queue in 31-frame (7.75 ms) reports and runs the 0x86 off -> 10 ms -> on
 * start sequence. 0x86/0x88 are sent only as OUTPUT reports (interrupt OUT or
 * control SET_REPORT type 2), never as HID feature reports (0x86 via feature
 * is the controller factory reset). While PCM is active, 0x80/0x81 output is
 * suppressed; after 40 ms without queued frames the service sends 0x86 off
 * and resumes legacy haptics.
 * Returns 0 when every frame was queued, -1 when there is no session owner,
 * the arguments are invalid, the queue cannot hold the whole block, or the
 * session is paused. Blocks up to SC2_PCM_QUEUE_FRAMES are accepted. */
#define SC2_PCM_QUEUE_FRAMES (32u * 31u)
int sc2_haptic_pcm_write(const uint8_t *left_ulaw, const uint8_t *right_ulaw,
                         size_t frames);

/* Only one Steam Controller 2026 reader may own haptic output at a time.
 * The reader claims its generation-tagged slot token only after a validated
 * active input frame; idle discovery owns no lease. It releases at teardown.
 * This is a deliberate single-session support limit until every shared Steam
 * subsystem has an explicit multi-session contract. */
int sc2_haptic_session_claim(slot_registry_token_t owner);
int sc2_haptic_session_is_owner(slot_registry_token_t owner);
void sc2_haptic_session_abandon(slot_registry_token_t owner);

/* USB thread: send at most one queued pulse plus a due rumble refresh/stop
 * through its tracked session, then return to input processing. This bounds
 * queue work, not the duration of the underlying USB calls. */
#define SC2_HAP_MAX_OUT 6
/* eps[1] = own interface's interrupt OUT (when out_opened);
 * eps[2 .. 2+n_extra-1] = other interfaces' OUTs (broadcast test, method 4). */
/* Decode the DualShock-4-style remote setting returned by
 * scePadVirtualDeviceGetRemoteSetting: [3] large motor, [4] small motor.
 * PS4 games fill these; PS5-native haptics are delivered as DualSense haptic
 * audio and leave them at zero. Returns 0 on a readable buffer. */
int sc2_haptic_remote_values(const uint8_t *setting, size_t length,
                             uint16_t *left, uint16_t *right);

/* One logical OUT report in flight, including optional broadcast endpoints.
 * Private to one USB reader and initialized to zero for each session. */
typedef struct {
    uint32_t pending;
    int64_t deadline, probe_out_at, retry_stop_at, retry_stop_until;
    int64_t retry_motor_at;
    unsigned dual_failures;
    /* Successful motor destinations still owed a zero. Pulses never
     * consume this state. Attempt each route before retrying a failure. */
    unsigned stop_routes, attempted_routes, stop_rounds;
    uint32_t uncancelled;
    uint8_t bytes[12], length;
    int method, result, restart;
    uint64_t motor_version;
    int motor, stopping, stop_required, pulse_turn;
    /* PCM (0x86/0x88) config/pacing state. Zero is idle; sc2_haptic_service()
     * owns these fields and retains them across calls for one USB reader. */
    uint8_t pcm_state, pcm_pending, pcm_idle, pcm_attempts, pcm_retry_op;
    int pcm_result;
    int64_t pcm_deadline_us, pcm_off_at_us, pcm_next_us;
    int64_t pcm_idle_at_us, pcm_retry_at_us;
    uint64_t pcm_epoch;
} sc2_haptic_io_t;

void sc2_haptic_service(sc2_haptic_io_t *io, slot_registry_token_t owner,
                        usb_resources_t *resources,
                        const usb_session_ops_t *ops,
                        struct usb_fs_endpoint *eps, int out_opened,
                        int iface, int n_extra);
/* Drop queued/session rumble state and send a final rumble stop before the
 * caller cleans up the initialized USB session. Use the same io as service.
 * False means no ownership or a required stop could not be confirmed. */
int sc2_haptic_session_release(sc2_haptic_io_t *io, slot_registry_token_t owner,
                               usb_resources_t *resources,
                               const usb_session_ops_t *ops,
                               struct usb_fs_endpoint *eps, int out_opened,
                               int iface, int n_extra);
