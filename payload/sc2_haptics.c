/* sc2_haptics.c — Steam Controller (2026) haptic output
 * Report formats from Linux hid-steam.c (Ibex):
 *   0x81 pulse : side u8, on_us u16, off_us u16, repeat u16      (8 bytes)
 *   0x80 rumble: type u8, intensity u16, L{speed u16, gain u8}, R{...} (10 bytes)
 * Rumble has to be refreshed (hid-steam resends every 50 ms).
 *
 * Grip PCM output (third-party Steam Controller 2026 hardware reports, Valve
 * Puck 28DE:1304; also described in Linux hid-steam Ibex and community
 * protocol notes):
 *   0x86 config (4 bytes): [0x86, op, target, mode]; op 1=off, 2=on;
 *        target 2 = both grips; mode 9 = G.711 u-law 4 kHz (best for Puck
 *        28DE:1304; fixed mode 9 is used for Puck and wired initially).
 *   0x88 data (64 bytes): [0x88, 31, left[31], right[31]]; 31 samples per
 *        channel is 7.75 ms at 4 kHz, silence is 0xFF.
 * CRITICAL SAFETY: report 0x86 sent as a HID FEATURE report (SET_REPORT
 * type 3) is the controller factory reset. PCM has its own output-only
 * sender below (interrupt OUT, else control SET_REPORT type 2) and the legacy
 * path refuses 0x86/0x88 outright; neither path may ever use feature type 3
 * for these report IDs. */

#include "sc2_haptics.h"
#include "sc2_control.h"
#include "sc2_status.h"
#include "usb_helpers.h"
#include "steam_feedback.h"
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/ioctl.h>

#ifdef __PROSPERO__
void ghostpad_status_log(const char *fmt, ...);
#define LOG(...) ghostpad_status_log("[GC] " __VA_ARGS__)
#else
#define LOG(...) fprintf(stderr, __VA_ARGS__)
#endif

#define QN 8
#define AUTO_REPROBE_MS 200
#define EFFECT_START_WINDOW_MS 200
#define STOP_RETRY_MS 50
#define STOP_MAX_ROUNDS 3
#define STOP_RETRY_WINDOW_MS 200
#define ROUTE(via) (1u << (via))

/* PCM (0x86/0x88) pacing. 31 samples per channel at 4 kHz = 7.75 ms; the
 * controller plays at arrival pace, so reports are paced rather than burst. */
#define PCM_REPORT_FRAMES STEAM_HAPTIC_PCM_CHANNEL_SAMPLES
#define PCM_REPORT_INTERVAL_US 7750
#define PCM_START_WAIT_US 10000
#define PCM_IDLE_TIMEOUT_US 40000
#define PCM_CONFIG_RETRY_US 10000
#define PCM_CONFIG_MAX_ATTEMPTS 5u
#define PCM_DEADLINE_US 200000
enum {
    PCM_STATE_IDLE = 0,
    PCM_STATE_OFF_WAIT,   /* 0x86 off sent; waiting 10 ms before 0x86 on */
    PCM_STATE_ON_WAIT,    /* 0x86 on sent asynchronously; await completion */
    PCM_STATE_ACTIVE,     /* 0x86 on confirmed; streaming 0x88 reports */
    PCM_STATE_STOP_WAIT   /* 0x86 off sent to disable; await completion */
};
enum {
    PCM_SEND_FAILED = -1,
    PCM_SEND_PENDING = 0,
    PCM_SEND_SYNC = 1,
    PCM_SEND_NONE = 2
};

#ifdef SC2_HAPTICS_TEST
/* Host test hooks: deterministic PCM clock, control-output capture and an
 * opt-in asynchronous OUT mode for exercising completion/retry paths. */
static int64_t (*test_pcm_now_us)(void);
int sc2_haptics_test_ctrl_report(int fd, int iface, int type,
                                 const uint8_t *data, uint8_t len);
int sc2_haptics_test_out_pending(int fd);
void sc2_haptics_test_set_pcm_clock(int64_t (*now_us_fn)(void)) {
    test_pcm_now_us = now_us_fn;
}
#endif

static pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { uint8_t b[12]; uint8_t n; } q[QN];
static int q_head = 0, q_tail = 0;
static slot_registry_token_t q_owner;
static int q_owner_valid, q_closing;
static int last_method = -1;
static unsigned n_err_logs;
static unsigned n_pcm_err_logs;

/* PCM frame queue shared by the game-hook producer and the USB reader.
 * 32 reports (~248 ms) allows a single 512-frame capture block plus jitter.
 * Protected by q_lock; cleared with the session owner. */
static uint8_t pcm_left[SC2_PCM_QUEUE_FRAMES], pcm_right[SC2_PCM_QUEUE_FRAMES];
static unsigned pcm_head, pcm_count;
static uint64_t pcm_epoch;

static uint16_t r_left = 0, r_right = 0;
static int64_t  r_until = 0, r_next = 0;
static int      r_active = 0, r_stop_pending, r_queued_ms;
static uint64_t r_version;

static int token_equal(slot_registry_token_t a, slot_registry_token_t b) {
    return a.index == b.index && a.generation == b.generation;
}

static int is_owner_locked(slot_registry_token_t owner) {
    return q_owner_valid && token_equal(q_owner, owner);
}

static void clear_pcm_queue_locked(void) {
    pcm_head = pcm_count = 0;
    memset(pcm_left, 0, sizeof(pcm_left));
    memset(pcm_right, 0, sizeof(pcm_right));
    ++pcm_epoch;
}

static void clear_session_locked(void) {
    q_head = q_tail = 0;
    memset(q, 0, sizeof(q));
    r_left = r_right = 0;
    r_until = r_next = 0;
    r_active = r_stop_pending = r_queued_ms = 0;
    ++r_version;
    clear_pcm_queue_locked();
}

int sc2_haptic_session_claim(slot_registry_token_t owner) {
    if (owner.index >= SLOT_REGISTRY_MAX_SLOTS || owner.generation == 0)
        return 0;
    pthread_mutex_lock(&q_lock);
    int claimed = 0, fresh = 0;
    if (q_owner_valid) {
        claimed = token_equal(q_owner, owner);
    } else if (!q_closing) {
        clear_session_locked();
        q_owner = owner;
        q_owner_valid = 1;
        claimed = 1;
        fresh = 1;
    }
    pthread_mutex_unlock(&q_lock);
    /* Test transports selected by the portal must not outlive their session. */
    if (fresh) sc2_status_reset_haptic_method();
    return claimed;
}

int sc2_haptic_session_is_owner(slot_registry_token_t owner) {
    pthread_mutex_lock(&q_lock);
    int result = is_owner_locked(owner);
    pthread_mutex_unlock(&q_lock);
    return result;
}

void sc2_haptic_session_abandon(slot_registry_token_t owner) {
    pthread_mutex_lock(&q_lock);
    if (is_owner_locked(owner)) {
        q_owner_valid = 0;
        memset(&q_owner, 0, sizeof(q_owner));
        clear_session_locked();
    }
    pthread_mutex_unlock(&q_lock);
}

static int64_t now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Microseconds are used only for PCM pacing so 7.75 ms reports and the 10 ms
 * start wait do not drift at millisecond granularity. */
static int64_t pcm_now_us(void) {
#ifdef SC2_HAPTICS_TEST
    if (test_pcm_now_us) return test_pcm_now_us();
#endif
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000000 + (int64_t)(ts.tv_nsec / 1000);
}

int sc2_haptic_pcm_write(const uint8_t *left_ulaw, const uint8_t *right_ulaw,
                         size_t frames) {
    if (!left_ulaw || !right_ulaw || frames == 0 ||
        frames > SC2_PCM_QUEUE_FRAMES || sc2_pause_is_active()) return -1;
    pthread_mutex_lock(&q_lock);
    int accepted = 0;
    if (q_owner_valid && frames <= (size_t)(SC2_PCM_QUEUE_FRAMES - pcm_count)) {
        unsigned tail = (pcm_head + pcm_count) % SC2_PCM_QUEUE_FRAMES;
        size_t first = (size_t)SC2_PCM_QUEUE_FRAMES - tail;
        if (first > frames) first = frames;
        memcpy(pcm_left + tail, left_ulaw, first);
        memcpy(pcm_right + tail, right_ulaw, first);
        if (frames > first) {
            memcpy(pcm_left, left_ulaw + first, frames - first);
            memcpy(pcm_right, right_ulaw + first, frames - first);
        }
        pcm_count += (unsigned)frames;
        accepted = 1;
    }
    pthread_mutex_unlock(&q_lock);
    return accepted ? 0 : -1;
}

static int push(const uint8_t *b, uint8_t n) {
    int accepted = 0;
    pthread_mutex_lock(&q_lock);
    int nx = (q_tail + 1) % QN;
    if (q_owner_valid && nx != q_head) {
        memcpy(q[q_tail].b, b, n);
        q[q_tail].n = n;
        q_tail = nx;
        accepted = 1;
    }
    pthread_mutex_unlock(&q_lock);
    if (accepted) sc2_status_haptic_queued();
    else sc2_status_haptic_dropped();
    return accepted ? 0 : -1;
}

int sc2_haptic_pulse(int pad, uint16_t on_us, uint16_t off_us, uint16_t count) {
    uint8_t b[STEAM_HAPTIC_PULSE_SIZE];
    int n = steam_feedback_encode_pulse(b, sizeof(b), pad, on_us, off_us, count);
    if (n <= 0) return -1;
    return push(b, (uint8_t)n);
}

int sc2_haptic_tick(void) { return sc2_haptic_pulse(SC2_PAD_BOTH, 0x190, 0, 1); }

static void set_rumble(uint16_t left, uint16_t right, int game) {
    pthread_mutex_lock(&q_lock);
    /* A game sample can finish after pause has queued its notification.
     * Recheck at the point where it would replace the motor levels. */
    if (game && (left || right) && sc2_pause_is_active()) {
        pthread_mutex_unlock(&q_lock);
        return;
    }
    /* Game cleanup only owns sustained levels. A pause/test notification
     * can have taken over between the last sample and this cleanup. */
    if (game && !left && !right && r_until != INT64_MAX) {
        pthread_mutex_unlock(&q_lock);
        return;
    }
    /* Repeated samples do not move the 50 ms refresh deadline. */
    if (q_owner_valid && (r_left != left || r_right != right ||
                          ((left || right) && r_until != INT64_MAX))) {
        ++r_version;
        r_left = left; r_right = right;
        r_queued_ms = 0;
        if (left || right) { r_until = INT64_MAX; r_active = 1; r_next = 0; }
        else {
            /* Preserve a zero even if a different level is queued before
             * the reader gets its next turn. Only the reader knows where
             * the previous report was actually accepted. */
            r_stop_pending = 1;
            r_until = 0;
        }
    }
    pthread_mutex_unlock(&q_lock);
}

void sc2_haptic_rumble_set(uint16_t left, uint16_t right) {
    set_rumble(left, right, 0);
}

void sc2_haptic_game_rumble(uint16_t left, uint16_t right) {
    set_rumble(left, right, 1);
}

int sc2_haptic_rumble_for(uint16_t left, uint16_t right, int ms) {
    if (ms <= 0 || !(left || right)) return -1;
    pthread_mutex_lock(&q_lock);
    int accepted = q_owner_valid;
    if (accepted) {
        r_left = left; r_right = right;
        ++r_version;
        /* Notifications can wait for a bounded stop round. Count their
         * duration from first dispatch, never from each refresh or retry. */
        r_queued_ms = ms;
        r_until = now_ms() + EFFECT_START_WINDOW_MS;
        r_next = 0; r_active = 1;
    }
    pthread_mutex_unlock(&q_lock);
    return accepted ? 0 : -1;
}

static int ctrl_report(int fd, int iface, int type, const uint8_t *b, uint8_t n) {
    /* 0x86 as a HID feature report is the controller factory reset. PCM has
     * its own output-only sender; keep every feature path away from both
     * PCM report IDs even if future code reaches this helper. */
    if (type == 3 && n > 0 && (b[0] == 0x86 || b[0] == 0x88)) {
        LOG("haptics: refusing PCM report 0x%02x as feature report\n",
            (unsigned)b[0]);
        return -EINVAL;
    }
    uint8_t buf[64]; memset(buf, 0, sizeof(buf)); memcpy(buf, b, n);
    uint16_t len = (type == 3) ? 64 : n;          /* feature reports are fixed-size */
    struct usb_ctl_request req; memset(&req, 0, sizeof(req));
    req.ucr_data = buf;
    req.ucr_request.bmRequestType = 0x21;
    req.ucr_request.bRequest      = 0x09;                  /* SET_REPORT */
    USETW(req.ucr_request.wValue,  (uint16_t)((type << 8) | b[0]));
    USETW(req.ucr_request.wIndex,  iface);
    USETW(req.ucr_request.wLength, len);
    return ioctl(fd, USB_DO_REQUEST, &req) == 0 ? 0 : -errno;
}

/* Interrupt OUT on any opened FS endpoint index */
#ifdef SC2_HAPTICS_TEST
int sc2_haptics_test_send_out(int fd, int idx, const uint8_t *data, uint32_t len);
static int send_out_idx(sc2_haptic_io_t *io, usb_resources_t *resources,
                        const usb_session_ops_t *ops,
                        struct usb_fs_endpoint *eps, int idx,
                        const uint8_t *data, uint32_t len) {
    (void)ops;
    (void)eps;
    if (!resources) return -1;
    int r = sc2_haptics_test_send_out(resources->fd, idx, data, len);
    if (r == 0 && sc2_haptics_test_out_pending(resources->fd)) {
        if (usb_resources_note_transfer_start(resources, (uint8_t)idx) !=
            USB_RESOURCES_OK) return -EIO;
        io->pending |= UINT32_C(1) << idx;
    }
    return r;
}
#else
static int send_out_idx(sc2_haptic_io_t *io, usb_resources_t *resources,
                        const usb_session_ops_t *ops,
                        struct usb_fs_endpoint *eps, int idx,
                        const uint8_t *data, uint32_t len) {
    if (!resources || !ops || !eps || idx < 0 ||
        idx >= USB_RESOURCES_MAX_ENDPOINTS)
        return -EINVAL;
    int result = usb_begin_out(resources, ops, &eps[idx], (uint8_t)idx,
                               data, len, "SC2 haptic", NULL);
    uint32_t bit = UINT32_C(1) << idx;
    if (!result) io->pending |= bit;
    else if (resources->active_transfers & bit) {
        /* START may fail after submission and its compensating STOP can
         * also fail. Leave the buffer owned until session cleanup. */
        io->uncancelled |= bit;
        io->restart = 1;
    }
    return result;
}
#endif

/* -------------------------------------------------------------------------
 * PCM output (0x86 config / 0x88 u-law data), output-report paths only.
 * ------------------------------------------------------------------------- */

static int pcm_has_queued(void) {
    pthread_mutex_lock(&q_lock);
    int queued = pcm_count != 0;
    pthread_mutex_unlock(&q_lock);
    return queued;
}

static unsigned pcm_drop_owned(slot_registry_token_t owner) {
    pthread_mutex_lock(&q_lock);
    unsigned dropped = 0;
    if (is_owner_locked(owner)) {
        dropped = pcm_count;
        pcm_head = pcm_count = 0;
    }
    pthread_mutex_unlock(&q_lock);
    return dropped;
}

static void pcm_reset_io(sc2_haptic_io_t *io) {
    io->pcm_state = PCM_STATE_IDLE;
    io->pcm_pending = 0;
    io->pcm_idle = 0;
    io->pcm_attempts = 0;
    io->pcm_retry_op = 0;
    io->pcm_result = 0;
    io->pcm_deadline_us = 0;
    io->pcm_off_at_us = 0;
    io->pcm_next_us = 0;
    io->pcm_idle_at_us = 0;
    io->pcm_retry_at_us = 0;
    io->pcm_epoch = 0;
}

static void pcm_log_error(const uint8_t *b, uint8_t n, int error) {
    int should_log = 0;
    pthread_mutex_lock(&log_lock);
    if (n_pcm_err_logs < 10) {
        n_pcm_err_logs++;
        should_log = 1;
    }
    pthread_mutex_unlock(&log_lock);
    if (should_log)
        LOG("haptics: PCM report 0x%02x len %u failed (%d)\n",
            (unsigned)b[0], (unsigned)n, error);
}

/* Output-only control fallback: SET_REPORT type 2. Type 3 (feature) is never
 * used for PCM; report 0x86 via feature is the controller factory reset. */
static int pcm_ctrl_report(int fd, int iface, const uint8_t *b, uint8_t n) {
#ifdef SC2_HAPTICS_TEST
    return sc2_haptics_test_ctrl_report(fd, iface, 2, b, n);
#else
    return ctrl_report(fd, iface, 2, b, n);
#endif
}

/* Dedicated output-only sender for 0x86/0x88. Interrupt OUT is asynchronous;
 * when it succeeds the completion is tracked by pcm_pending and drained by
 * finish_output(). If interrupt OUT is unavailable or fails before owning the
 * endpoint, fall back to control SET_REPORT type 2. Never call send_report()
 * or the feature path here. */
static int pcm_send_report(sc2_haptic_io_t *io, usb_resources_t *resources,
                           const usb_session_ops_t *ops,
                           struct usb_fs_endpoint *eps, int out_opened,
                           int iface, const uint8_t *b, uint8_t n) {
    int r = -EIO;
    if (out_opened) {
        r = send_out_idx(io, resources, ops, eps, 1, b, n);
        if (r == 0 && (io->pending & ROUTE(1))) {
            io->pcm_pending = 1;
            io->pcm_result = 0;
            io->length = n;
            io->pcm_deadline_us = pcm_now_us() + PCM_DEADLINE_US;
            return PCM_SEND_PENDING;
        }
        if (r == 0) {
            io->pcm_result = 0;
            return PCM_SEND_SYNC;
        }
        /* An interrupt transfer may still own endpoint 1; do not issue a
         * second output on the same endpoint. */
        if (io->pending || io->uncancelled) {
            pcm_log_error(b, n, r);
            return PCM_SEND_FAILED;
        }
    }
    if (resources && resources->fd >= 0) {
        r = pcm_ctrl_report(resources->fd, iface, b, n);
        io->pcm_result = r;
        if (r == 0) return PCM_SEND_SYNC;
        pcm_log_error(b, n, r);
        return PCM_SEND_FAILED;
    }
    io->pcm_result = r;
    pcm_log_error(b, n, r);
    return PCM_SEND_FAILED;
}

static int pcm_send_config(sc2_haptic_io_t *io, usb_resources_t *resources,
                           const usb_session_ops_t *ops,
                           struct usb_fs_endpoint *eps, int out_opened,
                           int iface, int op) {
    uint8_t b[STEAM_HAPTIC_PCM_CONFIG_SIZE];
    int n = steam_feedback_encode_pcm_config(
        b, sizeof(b), op, STEAM_HAPTIC_PCM_TARGET_BOTH,
        STEAM_HAPTIC_PCM_MODE_ULAW_4KHZ);
    if (n != STEAM_HAPTIC_PCM_CONFIG_SIZE) return PCM_SEND_FAILED;
    return pcm_send_report(io, resources, ops, eps, out_opened, iface, b,
                           (uint8_t)n);
}

static void pcm_config_confirmed(sc2_haptic_io_t *io) {
    io->pcm_attempts = 0;
    io->pcm_retry_op = 0;
    io->pcm_retry_at_us = 0;
}

/* One config attempt: increments the retry budget and records its deadline. */
static int pcm_config_attempt(sc2_haptic_io_t *io, usb_resources_t *resources,
                              const usb_session_ops_t *ops,
                              struct usb_fs_endpoint *eps, int out_opened,
                              int iface, int op, int64_t now) {
    io->pcm_attempts++;
    io->pcm_retry_at_us = now + PCM_CONFIG_RETRY_US;
    io->pcm_result = 0;
    int r = pcm_send_config(io, resources, ops, eps, out_opened, iface, op);
    if (r == PCM_SEND_PENDING) {
        io->pcm_retry_op = 0;
        return PCM_SEND_PENDING;
    }
    if (r < 0) {
        /* Sync failure: retry_op carries the failed operation. Async
         * completions instead arrive later through pcm_result. */
        io->pcm_retry_op = (uint8_t)op;
        io->pcm_result = 0;
        return PCM_SEND_FAILED;
    }
    pcm_config_confirmed(io);
    return PCM_SEND_SYNC;
}

static int pcm_retry_exhausted(const sc2_haptic_io_t *io) {
    return io->pcm_attempts >= PCM_CONFIG_MAX_ATTEMPTS;
}

static void pcm_abandon_io(sc2_haptic_io_t *io) {
    io->pcm_attempts = 0;
    io->pcm_retry_op = 0;
    io->pcm_retry_at_us = 0;
    io->pcm_result = 0;
}

/* Take up to 31 queued frames, pad the rest with 0xFF silence and send one
 * 0x88 report. Frames are consumed even on a send failure: this is a live
 * stream and replaying stale audio would only add latency. */
static int pcm_send_data(sc2_haptic_io_t *io, slot_registry_token_t owner,
                         usb_resources_t *resources,
                         const usb_session_ops_t *ops,
                         struct usb_fs_endpoint *eps, int out_opened, int iface) {
    uint8_t left[PCM_REPORT_FRAMES], right[PCM_REPORT_FRAMES];
    uint8_t report[STEAM_HAPTIC_PCM_REPORT_SIZE];
    size_t frames = 0;
    pthread_mutex_lock(&q_lock);
    if (is_owner_locked(owner) && pcm_count) {
        frames = pcm_count < (unsigned)PCM_REPORT_FRAMES
                     ? (size_t)pcm_count : (size_t)PCM_REPORT_FRAMES;
        for (size_t i = 0; i < frames; ++i) {
            unsigned at = (pcm_head + (unsigned)i) % SC2_PCM_QUEUE_FRAMES;
            left[i] = pcm_left[at];
            right[i] = pcm_right[at];
        }
        pcm_head = (pcm_head + (unsigned)frames) % SC2_PCM_QUEUE_FRAMES;
        pcm_count -= (unsigned)frames;
    }
    pthread_mutex_unlock(&q_lock);
    if (!frames) return PCM_SEND_NONE;
    if (steam_feedback_encode_pcm(report, sizeof(report), left, right, frames) !=
        STEAM_HAPTIC_PCM_REPORT_SIZE) return PCM_SEND_FAILED;
    return pcm_send_report(io, resources, ops, eps, out_opened, iface, report,
                           (uint8_t)STEAM_HAPTIC_PCM_REPORT_SIZE);
}

/* Send 0x86 off for inactivity/pause. Returns 1 when PCM still owns the call
 * (pending, retrying, or new frames arrived), 0 when legacy may run. */
static int pcm_stop_off(sc2_haptic_io_t *io, slot_registry_token_t owner,
                        usb_resources_t *resources,
                        const usb_session_ops_t *ops,
                        struct usb_fs_endpoint *eps, int out_opened, int iface,
                        int64_t now) {
    if (io->pcm_pending) return 1;
    if (io->pcm_retry_op == STEAM_HAPTIC_PCM_OP_OFF) {
        if (pcm_retry_exhausted(io)) {
            pcm_drop_owned(owner);
            pcm_reset_io(io);
            LOG("haptics: PCM disable failed; falling back\n");
            return pcm_has_queued() ? 1 : 0;
        }
        if (now < io->pcm_retry_at_us) return 1;
    } else if (io->pcm_attempts) {
        pcm_abandon_io(io);
    }
    int r = pcm_config_attempt(io, resources, ops, eps, out_opened, iface,
                               STEAM_HAPTIC_PCM_OP_OFF, now);
    if (r == PCM_SEND_PENDING) {
        io->pcm_state = PCM_STATE_STOP_WAIT;
        return 1;
    }
    if (r < 0) {
        if (pcm_retry_exhausted(io)) {
            pcm_drop_owned(owner);
            pcm_reset_io(io);
            LOG("haptics: PCM disable failed; falling back\n");
            return pcm_has_queued() ? 1 : 0;
        }
        return 1;
    }
    pcm_reset_io(io);
    return pcm_has_queued() ? 1 : 0;
}

/* Advance PCM start/pacing/stop state. Returns nonzero while PCM owns output
 * (so 0x80/0x81 are suppressed), 0 when legacy haptics may run. Called only
 * after finish_output() has drained any in-flight report. */
static int pcm_service(sc2_haptic_io_t *io, slot_registry_token_t owner,
                       usb_resources_t *resources,
                       const usb_session_ops_t *ops,
                       struct usb_fs_endpoint *eps, int out_opened, int iface) {
    pthread_mutex_lock(&q_lock);
    uint64_t epoch = pcm_epoch;
    int owner_ok = is_owner_locked(owner);
    unsigned queued = pcm_count;
    pthread_mutex_unlock(&q_lock);
    if (!owner_ok) return 0;

    /* Session claim/release/abandon resets the epoch and drops queued data;
     * never keep streaming state from a previous owner token. */
    if (io->pcm_state != PCM_STATE_IDLE && io->pcm_epoch != epoch)
        pcm_reset_io(io);

    int pause = sc2_pause_is_active();
    if (io->pcm_state == PCM_STATE_IDLE && queued == 0 && !pause) return 0;
    int64_t now = pcm_now_us();

    if (pause) {
        pcm_drop_owned(owner);
        if (io->pcm_state == PCM_STATE_IDLE) {
            pcm_abandon_io(io);
            return 0;
        }
        if (io->pcm_state == PCM_STATE_OFF_WAIT) {
            /* 0x86 off already completed; on was never sent. */
            pcm_reset_io(io);
            return 0;
        }
        if (io->pcm_state != PCM_STATE_STOP_WAIT)
            return pcm_stop_off(io, owner, resources, ops, eps, out_opened,
                                iface, now);
    }

    int r;
    switch (io->pcm_state) {
    case PCM_STATE_IDLE:
        if (queued == 0) return 0;
        io->pcm_epoch = epoch;
        if (io->pcm_retry_op == STEAM_HAPTIC_PCM_OP_OFF) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                return 0;
            }
            if (now < io->pcm_retry_at_us) return 1;
        } else if (io->pcm_attempts) {
            pcm_abandon_io(io);
        }
        r = pcm_config_attempt(io, resources, ops, eps, out_opened, iface,
                               STEAM_HAPTIC_PCM_OP_OFF, now);
        if (r == PCM_SEND_PENDING) {
            io->pcm_state = PCM_STATE_OFF_WAIT;
            io->pcm_off_at_us = now;
            return 1;
        }
        if (r < 0) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                LOG("haptics: PCM start failed; falling back\n");
                return 0;
            }
            return 1;
        }
        io->pcm_state = PCM_STATE_OFF_WAIT;
        io->pcm_off_at_us = now;
        return 1;

    case PCM_STATE_OFF_WAIT:
        if (io->pcm_pending) return 1;
        if (io->pcm_result != 0) {
            /* Async 0x86 off completed with an error. */
            io->pcm_result = 0;
            io->pcm_retry_op = STEAM_HAPTIC_PCM_OP_OFF;
        }
        if (io->pcm_retry_op == STEAM_HAPTIC_PCM_OP_OFF) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                LOG("haptics: PCM start failed; falling back\n");
                return 0;
            }
            if (now < io->pcm_retry_at_us) return 1;
            r = pcm_config_attempt(io, resources, ops, eps, out_opened, iface,
                                   STEAM_HAPTIC_PCM_OP_OFF, now);
            if (r == PCM_SEND_PENDING) {
                io->pcm_off_at_us = now;
                return 1;
            }
            if (r < 0) {
                if (pcm_retry_exhausted(io)) {
                    pcm_drop_owned(owner);
                    pcm_reset_io(io);
                    LOG("haptics: PCM start failed; falling back\n");
                    return 0;
                }
                return 1;
            }
            io->pcm_off_at_us = now;
            return 1;
        }
        if (io->pcm_retry_op == 0) pcm_config_confirmed(io);
        if (now - io->pcm_off_at_us < PCM_START_WAIT_US) return 1;
        if (io->pcm_retry_op == STEAM_HAPTIC_PCM_OP_ON) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                LOG("haptics: PCM start failed; falling back\n");
                return 0;
            }
            if (now < io->pcm_retry_at_us) return 1;
        }
        r = pcm_config_attempt(io, resources, ops, eps, out_opened, iface,
                               STEAM_HAPTIC_PCM_OP_ON, now);
        if (r == PCM_SEND_PENDING) {
            io->pcm_state = PCM_STATE_ON_WAIT;
            return 1;
        }
        if (r < 0) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                LOG("haptics: PCM start failed; falling back\n");
                return 0;
            }
            return 1;
        }
        io->pcm_state = PCM_STATE_ACTIVE;
        io->pcm_next_us = now;
        io->pcm_idle = 0;
        io->pcm_idle_at_us = 0;
        return 1;

    case PCM_STATE_ON_WAIT:
        if (io->pcm_pending) return 1;
        if (io->pcm_result != 0) {
            /* Async 0x86 on completed with an error. */
            io->pcm_result = 0;
            io->pcm_retry_op = STEAM_HAPTIC_PCM_OP_ON;
        }
        if (io->pcm_retry_op == STEAM_HAPTIC_PCM_OP_ON) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                LOG("haptics: PCM start failed; falling back\n");
                return 0;
            }
            if (now < io->pcm_retry_at_us) return 1;
            r = pcm_config_attempt(io, resources, ops, eps, out_opened, iface,
                                   STEAM_HAPTIC_PCM_OP_ON, now);
            if (r == PCM_SEND_PENDING) return 1;
            if (r < 0) {
                if (pcm_retry_exhausted(io)) {
                    pcm_drop_owned(owner);
                    pcm_reset_io(io);
                    LOG("haptics: PCM start failed; falling back\n");
                    return 0;
                }
                return 1;
            }
        }
        pcm_config_confirmed(io);
        io->pcm_state = PCM_STATE_ACTIVE;
        io->pcm_next_us = now;
        io->pcm_idle = 0;
        io->pcm_idle_at_us = 0;
        return 1;

    case PCM_STATE_ACTIVE:
        if (queued == 0) {
            if (pcm_has_queued()) {
                io->pcm_idle = 0;
                return 1;
            }
            if (!io->pcm_idle) {
                io->pcm_idle = 1;
                io->pcm_idle_at_us = now;
                return 1;
            }
            if (now - io->pcm_idle_at_us < PCM_IDLE_TIMEOUT_US) return 1;
            return pcm_stop_off(io, owner, resources, ops, eps, out_opened,
                                iface, now);
        }
        io->pcm_idle = 0;
        io->pcm_idle_at_us = 0;
        io->pcm_retry_op = 0;
        io->pcm_attempts = 0;
        io->pcm_retry_at_us = 0;
        if (now < io->pcm_next_us) return 1;
        r = pcm_send_data(io, owner, resources, ops, eps, out_opened, iface);
        if (r == PCM_SEND_NONE) return 1;
        {
            int64_t base = io->pcm_next_us;
            if (now - base > PCM_REPORT_INTERVAL_US) base = now;
            io->pcm_next_us = base + PCM_REPORT_INTERVAL_US;
        }
        if (!pcm_has_queued()) {
            io->pcm_idle = 1;
            io->pcm_idle_at_us = now;
        }
        return 1;

    case PCM_STATE_STOP_WAIT:
        if (io->pcm_pending) return 1;
        if (io->pcm_result != 0) {
            /* Async 0x86 off completed with an error. */
            io->pcm_result = 0;
            io->pcm_retry_op = STEAM_HAPTIC_PCM_OP_OFF;
        }
        if (io->pcm_retry_op == STEAM_HAPTIC_PCM_OP_OFF) {
            if (pcm_retry_exhausted(io)) {
                pcm_drop_owned(owner);
                pcm_reset_io(io);
                LOG("haptics: PCM disable failed; falling back\n");
                return pcm_has_queued() ? 1 : 0;
            }
            if (now < io->pcm_retry_at_us) return 1;
            r = pcm_config_attempt(io, resources, ops, eps, out_opened, iface,
                                   STEAM_HAPTIC_PCM_OP_OFF, now);
            if (r == PCM_SEND_PENDING) return 1;
            if (r < 0) {
                if (pcm_retry_exhausted(io)) {
                    pcm_drop_owned(owner);
                    pcm_reset_io(io);
                    LOG("haptics: PCM disable failed; falling back\n");
                    return pcm_has_queued() ? 1 : 0;
                }
                return 1;
            }
        }
        pcm_reset_io(io);
        if (sc2_pause_is_active()) return 0;
        return pcm_has_queued() ? 1 : 0;

    default:
        pcm_reset_io(io);
        return 0;
    }
}

/* A failed OUT can complete several input cycles after submission.
 * Never retry a superseded motor level or an expired timed effect. */
static int current_report(const sc2_haptic_io_t *io) {
    if (io->uncancelled && !io->stopping) return 0;
    pthread_mutex_lock(&q_lock);
    int current = !io->motor ? q_owner_valid : io->motor_version == r_version &&
        (io->stopping || (r_active && now_ms() < r_until));
    pthread_mutex_unlock(&q_lock);
    return current;
}

static void record_output(sc2_haptic_io_t *io, int via, int result) {
    int transfer = result;
    if (io->stopping) {
        /* Auto can also send a best-effort control zero when OUT fails.
         * It cannot acknowledge an earlier successful interrupt report. */
        if (!result && (io->uncancelled ||
                        (io->stop_routes && !(io->stop_routes & ROUTE(via)))))
            result = -EIO;
        if (!result) {
            io->stop_routes &= ~ROUTE(via);
            /* Broadcast also addresses the primary interrupt endpoint. */
            if (via == 4) io->stop_routes &= ~ROUTE(1);
            io->stop_required = io->stop_routes != 0;
        } else {
            io->retry_stop_at = now_ms() + STOP_RETRY_MS;
        }
    } else if (io->motor) {
        if (!result) {
            io->stop_routes |= ROUTE(via);
            /* A confirmed replacement can retire its own stop, never
             * a newer producer's request or another route's debt. */
            pthread_mutex_lock(&q_lock);
            if (r_version == io->motor_version && io->stop_routes == ROUTE(via))
                r_stop_pending = 0;
            pthread_mutex_unlock(&q_lock);
            io->dual_failures = 0;
            io->retry_motor_at = 0;
        } else if (via == 2 && io->probe_out_at) {
            /* Neither Auto path works. Allow one immediate fresh OUT probe,
             * then pace changing samples at 10/20/40 ms. Never sleep on IN. */
            io->probe_out_at = 0;
            if (io->dual_failures < 4) ++io->dual_failures;
            if (io->dual_failures > 1)
                io->retry_motor_at = now_ms() + (10 << (io->dual_failures - 2));
        }
    }
    io->result = result;
    int stop = io->stopping ? (io->stop_required || result ? -1 : 1) : 0;
    /* A successful fallback is still a successful transfer, even when
     * it cannot acknowledge a different route or a pending cancellation. */
    sc2_status_haptic_result(via, transfer, stop);
}

/* A method selected in the portal applies to new effects. Zero every
 * confirmed destination of this effect even if the preference changed.
 * Finish synchronous reports before the shared OUT deadline. */
static int output_method(sc2_haptic_io_t *io, int selected, int64_t at) {
    if (io->stopping) {
        unsigned todo = io->stop_routes & ~io->attempted_routes;
        if (!io->attempted_routes || !todo) {
            if (!io->stop_rounds) io->retry_stop_until = now_ms() + STOP_RETRY_WINDOW_MS;
            ++io->stop_rounds;
            io->attempted_routes = 0;
            todo = io->stop_routes;
        }
        if (!todo) return selected;
        int via = (todo & ROUTE(2)) ? 2 : (todo & ROUTE(3)) ? 3 :
                  (todo & ROUTE(4)) ? 4 : 1;
        io->attempted_routes |= ROUTE(via);
        return via == 1 && selected == 0 ? 0 : via;
    }
    if (!selected && io->motor && !io->stopping && at < io->probe_out_at)
        return 2;
    return selected;
}

static int send_report(sc2_haptic_io_t *io, usb_resources_t *resources,
                       const usb_session_ops_t *ops,
                       struct usb_fs_endpoint *eps, int out_opened, int iface,
                       int n_extra, int selected, int64_t at, const uint8_t *b, uint8_t n) {
    /* PCM reports must go through pcm_send_report(): output-only, method 3
     * feature fallback included, and 0x86 via feature is the factory reset. */
    if (n > 0 && (b[0] == 0x86 || b[0] == 0x88)) {
        LOG("haptics: refusing legacy send of PCM report 0x%02x\n",
            (unsigned)b[0]);
        return -EINVAL;
    }
    /* Use the same Auto deadline snapshot as the stop decision. */
    int m = output_method(io, selected, at), r = -1, used = 0;
    if ((m == 0 || m == 1) && out_opened) { r = send_out_idx(io, resources, ops, eps, 1, b, n); used = 1; }
    if (m == 4) {
        used = 4;
        r = out_opened ? send_out_idx(io, resources, ops, eps, 1, b, n) : -1;
        int failed = out_opened && r ? r : 0;
        for (int k = 0; k < n_extra; k++) {
            int rk = send_out_idx(io, resources, ops, eps, 2 + k, b, n);
            LOG("haptics: broadcast OUT index %d → %d\n", 2 + k, rk);
            if (rk == 0) r = 0;
            else failed = rk;
        }
        /* Broadcast probes may find any working endpoint. A final stop
         * needs acknowledgement from every destination we addressed. */
        if (io->stopping && failed) r = failed;
    }
    if (io->pending) {
        io->deadline = now_ms() + 200;
        io->method = m;
        io->result = io->stopping ? r : -EIO;
        io->length = n;
        memcpy(io->bytes, b, n);
        return 0;
    }
    if (m == 0 && out_opened && r && io->motor && !io->stopping)
        io->probe_out_at = now_ms() + AUTO_REPROBE_MS;
    if (selected == 2 && io->motor && !io->stopping) io->probe_out_at = 0;
    if (r != 0 && resources && resources->fd >= 0 &&
        (m == 0 || m == 2) && current_report(io)) {
        if (used == 1) sc2_status_haptic_result(1, r, io->stopping ? -1 : 0);
        r = ctrl_report(resources->fd, iface, 2, b, n);
        used = 2;
    }
    if (r != 0 && resources && resources->fd >= 0 && m == 3) {
        r = ctrl_report(resources->fd, iface, 3, b, n); used = 3;
    }
    int transfer = r;
    record_output(io, used, transfer);
    r = io->result;
    pthread_mutex_lock(&log_lock);
    int should_log = m != last_method || r != 0;
    if (should_log && r != 0) {
        if (n_err_logs >= 10) should_log = 0;
        else n_err_logs++;
    }
    last_method = m;
    pthread_mutex_unlock(&log_lock);
    if (should_log)
        LOG("haptics: method %d, sent via %d (OUT ep %s), report 0x%02x len %u, transfer %d, overall %d\n",
            m, used, out_opened ? "open" : "closed", b[0], n, transfer, r);
    return r;
}

int sc2_haptic_remote_values(const uint8_t *setting, size_t length,
                             uint16_t *left, uint16_t *right) {
    if (!setting || length < 5 || !left || !right) return -1;
    *left = (uint16_t)setting[3] << 8;
    *right = (uint16_t)setting[4] << 8;
    return 0;
}

/* PCM OUT completion. Deliberately separate from the legacy motor/stop route
 * machinery: PCM never claims a stop route and must never fall back to a
 * feature report. On timeout it retires the endpoint so cleanup can restart. */
static int finish_pcm_output(sc2_haptic_io_t *io, usb_resources_t *resources,
                             const usb_session_ops_t *ops,
                             struct usb_fs_endpoint *eps) {
    int64_t now = pcm_now_us();
    int expired = now >= io->pcm_deadline_us;
    int result;
    if (usb_resources_take_completion(resources, 1) == USB_RESOURCES_OK) {
        result = usb_out_result(resources, &eps[1], io->length);
    } else if (expired) {
        usb_session_note_error(resources, ETIMEDOUT);
        if (usb_session_stop_transfer(resources, ops, 1, NULL) != USB_SESSION_OK)
            io->uncancelled |= ROUTE(1);
        io->restart = 1; /* cleanup retries any failed STOP */
        result = -ETIMEDOUT;
    } else {
        return 1;
    }
    io->pending &= ~ROUTE(1);
    io->pcm_pending = 0;
    io->pcm_result = result;
    io->pcm_deadline_us = 0;
    return expired ? 1 : 0;
}

/* No polling here. The regular IN loop records other completions even
 * when they arrive first. All endpoints share one absolute deadline. */
static int finish_output(sc2_haptic_io_t *io, usb_resources_t *resources,
                         const usb_session_ops_t *ops, struct usb_fs_endpoint *eps,
                         int iface) {
    if (io->pcm_pending) return finish_pcm_output(io, resources, ops, eps);
    if (!io->pending) return 0;
    int expired = now_ms() >= io->deadline;
    for (int i = 1; i <= 1 + SC2_HAP_MAX_OUT; ++i) {
        uint32_t bit = UINT32_C(1) << i;
        if (!(io->pending & bit)) continue;
        int result;
        if (usb_resources_take_completion(resources, i) == USB_RESOURCES_OK) {
            result = usb_out_result(resources, &eps[i], io->length);
        } else if (expired) {
            usb_session_note_error(resources, ETIMEDOUT);
            if (usb_session_stop_transfer(resources, ops, i, NULL) != USB_SESSION_OK)
                io->uncancelled |= bit;
            io->restart = 1; /* cleanup retries any failed STOP */
            result = -ETIMEDOUT;
        } else continue;
        if (io->stopping ? result != 0 : io->result != 0) io->result = result;
        io->pending &= ~bit;
    }
    if (io->pending) return 1;
    int via = io->method == 4 ? 4 : 1;
    /* Back off even when the failed report has already been superseded.
     * Service encodes the newest live demand below, never the stale bytes. */
    if (io->method == 0 && io->motor && !io->stopping && io->result)
        io->probe_out_at = now_ms() + AUTO_REPROBE_MS;
    if (io->method == 0 && io->result && !expired && current_report(io)) {
        sc2_status_haptic_result(1, io->result, io->stopping ? -1 : 0);
        via = 2;
        io->result = ctrl_report(resources->fd, iface, 2, io->bytes, io->length);
    }
    record_output(io, via, io->result);
    return expired || via == 2;
}

/* A round covers every outstanding route. Limit the start of new rounds
 * without truncating the current one or extending the shutdown budget. */
static int stop_work_left(const sc2_haptic_io_t *io, int64_t now) {
    return io->stop_required && ((io->stop_routes & ~io->attempted_routes) ||
        (io->stop_rounds < STOP_MAX_ROUNDS && now < io->retry_stop_until));
}

void sc2_haptic_service(sc2_haptic_io_t *io, slot_registry_token_t owner,
                        usb_resources_t *resources,
                        const usb_session_ops_t *ops,
                        struct usb_fs_endpoint *eps, int out_opened,
                        int iface, int n_extra) {
    if (!resources || resources->fd < 0) return;
    if (n_extra < 0) n_extra = 0;
    if (n_extra > SC2_HAP_MAX_OUT) n_extra = SC2_HAP_MAX_OUT;
    if (!io || !sc2_haptic_session_is_owner(owner)) return;
    if (finish_output(io, resources, ops, eps, iface)) return;
    /* While PCM owns the grips, 0x80 rumble and 0x81 pulses are suppressed.
     * When it is idle or just disabled this returns 0 and legacy runs. */
    if (pcm_service(io, owner, resources, ops, eps, out_opened, iface)) return;

    /* Give a queued pulse the next slot after a motor update, even if
     * producers change the levels every frame. Stops always win. */
    uint8_t b[12];
    int64_t t = now_ms();
    int send = 0;
    uint16_t left = 0, right = 0;
    int method = sc2_status_haptic_method();
    pthread_mutex_lock(&q_lock);
    if (!is_owner_locked(owner)) { pthread_mutex_unlock(&q_lock); return; }
    int next_route = method ? method : (out_opened && t >= io->probe_out_at ? 1 : 2);
    int untried = (io->stop_routes & ~io->attempted_routes) != 0;
    int draining = io->stop_rounds && stop_work_left(io, t);
    /* A new level may supersede a failed stop on its own route. It cannot
     * cancel the other destinations of an already started stop round. */
    int replace = draining && r_active && t < r_until && !untried &&
                  io->stop_routes == ROUTE(next_route);
    int crossing = r_stop_pending && r_active && t < r_until &&
                   (io->stop_routes & ~ROUTE(next_route));
    if (crossing && !draining) {
        /* Start the zero round before sending a pulse or the new demand.
         * Keep r_active so a still-live replacement can follow it. */
        send = 1;
    } else if (draining && !replace) {
        if (r_active && t >= r_until) r_active = 0;
        send = untried || t >= io->retry_stop_at;
    } else if (r_active && t >= r_until) {
        r_active = 0;
        send = 1;
    } else if (r_active && t >= r_next && (method || t >= io->retry_motor_at) &&
               (replace || !(io->pulse_turn && q_head != q_tail))) {
        if (r_queued_ms) {
            r_until = t + r_queued_ms;
            r_queued_ms = 0;
        }
        left = r_left; right = r_right;
        r_next = t + 50;
        send = 1;
    }
    if (send) {
        io->motor_version = r_version;
        io->motor = 1;
        io->stopping = !left && !right;
        /* A click or a paced retry can defer a level past the OUT
         * deadline. Re-evaluate the stop on the next reader turn. */
        if (io->stopping) r_stop_pending = 0;
        else {
            io->stop_required = 1;
            io->stop_rounds = io->attempted_routes = 0;
            io->retry_stop_at = 0;
        }
        io->pulse_turn = 1;
    }
    pthread_mutex_unlock(&q_lock);
    if (send) {
        steam_feedback_encode_rumble(b, sizeof(b), left, right);
        send_report(io, resources, ops, eps, out_opened, iface, n_extra, method, t, b,
                    STEAM_HAPTIC_RUMBLE_SIZE);
        if (io->pending || io->restart || now_ms() - t >= 2) return;
    }
    uint8_t n = 0;
    pthread_mutex_lock(&q_lock);
    /* Keep a pulse off OUT until every owed stop has had its turn,
     * including the bounded wait between rounds. */
    if (is_owner_locked(owner) && q_head != q_tail &&
        !(io->stop_rounds && stop_work_left(io, now_ms())) &&
        (!r_active || now_ms() < r_until)) {
        memcpy(b, q[q_head].b, q[q_head].n); n = q[q_head].n;
        q_head = (q_head + 1) % QN;
        io->motor = io->stopping = io->pulse_turn = 0;
    }
    pthread_mutex_unlock(&q_lock);
    if (n) send_report(io, resources, ops, eps, out_opened, iface, n_extra, method, t, b, n);
}

/* Only after input has been neutralized. Use one budget across all endpoints
 * and both reports. Consume recorded completions before polling, and leave
 * unrelated IN completions with the session. */
static void drain_output(sc2_haptic_io_t *io, usb_resources_t *resources,
                         const usb_session_ops_t *ops, struct usb_fs_endpoint *eps,
                         int iface, int64_t deadline) {
    if (!io->pending) return;
    if (io->deadline > deadline) io->deadline = deadline;
    if (io->pcm_pending) {
        /* Reuse the same millisecond budget as legacy cleanup while PCM
         * deadlines are kept in microseconds. */
        int64_t left_ms = deadline - now_ms();
        if (left_ms < 0) left_ms = 0;
        int64_t pcm_limit = pcm_now_us() + left_ms * 1000;
        if (io->pcm_deadline_us > pcm_limit) io->pcm_deadline_us = pcm_limit;
    }
    for (unsigned poll = 0; io->pending; ++poll) {
        if (poll >= 64) {
            io->deadline = 0;
            if (io->pcm_pending) io->pcm_deadline_us = 0;
        }
        finish_output(io, resources, ops, eps, iface);
        if (!io->pending) break;
        struct usb_fs_complete packet = {0};
        uint8_t which;
        int result = usb_session_complete_any_transfer(resources, ops, &packet, &which, NULL);
        if (result == USB_SESSION_OK || result == USB_SESSION_CANCELLED_COMPLETION) continue;
        if (result == USB_SESSION_BAD_STATE ||
            (errno != EBUSY && errno != EAGAIN && errno != EWOULDBLOCK && errno != ETIMEDOUT))
            io->deadline = 0;
        else usleep(5000);
    }
}

int sc2_haptic_session_release(sc2_haptic_io_t *io, slot_registry_token_t owner,
                               usb_resources_t *resources, const usb_session_ops_t *ops,
                               struct usb_fs_endpoint *eps, int out_opened,
                               int iface, int n_extra) {
    pthread_mutex_lock(&q_lock);
    if (!io || !is_owner_locked(owner)) {
        pthread_mutex_unlock(&q_lock);
        return 0;
    }
    int stop = r_active;
    int pcm_disable = io->pcm_state != PCM_STATE_IDLE || pcm_count != 0;
    q_closing = 1;
    q_owner_valid = 0;
    memset(&q_owner, 0, sizeof(q_owner));
    clear_session_locked();
    uint64_t version = r_version;
    pthread_mutex_unlock(&q_lock);

    int ok = !stop && !io->stop_required && !io->pending && !io->uncancelled &&
             !pcm_disable;
    if (resources && resources->fd >= 0) {
        int64_t deadline = now_ms() + 200;
        drain_output(io, resources, ops, eps, iface, deadline);
        int pcm_off_ok = 1;
        if (pcm_disable) {
            /* PCM must be off before the final rumble stop/cleanup. Use the
             * output-only sender: 0x86 as a feature report is the factory
             * reset, so release must never route this through send_report or
             * type 3. */
            pcm_reset_io(io);
            int pr = pcm_send_config(io, resources, ops, eps, out_opened, iface,
                                     STEAM_HAPTIC_PCM_OP_OFF);
            if (pr == PCM_SEND_PENDING) {
                drain_output(io, resources, ops, eps, iface, deadline);
                if (io->pcm_pending) pcm_off_ok = 0;
                pr = io->pcm_result;
            }
            if (pr != 0 && pr != PCM_SEND_SYNC) pcm_off_ok = 0;
            pcm_reset_io(io);
        }
        if (stop || io->stop_required) {
            uint8_t report[STEAM_HAPTIC_RUMBLE_SIZE];
            int n = steam_feedback_encode_rumble(report, sizeof(report), 0, 0);
            io->motor = io->stopping = io->stop_required = 1;
            io->motor_version = version;
            if (n_extra < 0) n_extra = 0;
            if (n_extra > SC2_HAP_MAX_OUT) n_extra = SC2_HAP_MAX_OUT;
            if (n > 0) {
                io->attempted_routes = 0;
                do {
                    send_report(io, resources, ops, eps, out_opened, iface, n_extra,
                                sc2_status_haptic_method(), now_ms(), report, (uint8_t)n);
                    drain_output(io, resources, ops, eps, iface, deadline);
                } while ((io->stop_routes & ~io->attempted_routes) && now_ms() < deadline);
            }
        }
        /* A control zero cannot acknowledge an older OUT that failed
         * cancellation. Its buffer still belongs to session cleanup. */
        ok = !io->stop_required && !io->pending && !io->uncancelled &&
             pcm_off_ok;
    }
    if (!ok && (stop || io->stop_required || pcm_disable))
        sc2_status_haptic_stop_unconfirmed();
    pthread_mutex_lock(&q_lock);
    q_closing = 0;
    pthread_mutex_unlock(&q_lock);
    return ok;
}
