/* sc2_haptics.c — Steam Controller (2026) haptic output
 * Report formats from Linux hid-steam.c (Ibex):
 *   0x81 pulse : side u8, on_us u16, off_us u16, repeat u16      (8 bytes)
 *   0x80 rumble: type u8, intensity u16, L{speed u16, gain u8}, R{...} (10 bytes)
 * Rumble has to be refreshed (hid-steam resends every 50 ms). */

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
static pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { uint8_t b[12]; uint8_t n; } q[QN];
static int q_head = 0, q_tail = 0;
static slot_registry_token_t q_owner;
static int q_owner_valid, q_closing;
static int last_method = -1;
static unsigned n_err_logs;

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

static void clear_session_locked(void) {
    q_head = q_tail = 0;
    memset(q, 0, sizeof(q));
    r_left = r_right = 0;
    r_until = r_next = 0;
    r_active = r_stop_pending = r_queued_ms = 0;
    ++r_version;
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
    (void)io;
    (void)ops;
    (void)eps;
    if (!resources) return -1;
    return sc2_haptics_test_send_out(resources->fd, idx, data, len);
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

/* No polling here. The regular IN loop records other completions even
 * when they arrive first. All endpoints share one absolute deadline. */
static int finish_output(sc2_haptic_io_t *io, usb_resources_t *resources,
                         const usb_session_ops_t *ops, struct usb_fs_endpoint *eps,
                         int iface) {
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
    for (unsigned poll = 0; io->pending; ++poll) {
        if (poll >= 64) io->deadline = 0;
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
    q_closing = 1;
    q_owner_valid = 0;
    memset(&q_owner, 0, sizeof(q_owner));
    clear_session_locked();
    uint64_t version = r_version;
    pthread_mutex_unlock(&q_lock);

    int ok = !stop && !io->stop_required && !io->pending && !io->uncancelled;
    if (resources && resources->fd >= 0) {
        int64_t deadline = now_ms() + 200;
        drain_output(io, resources, ops, eps, iface, deadline);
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
        ok = !io->stop_required && !io->pending && !io->uncancelled;
    }
    if (!ok && (stop || io->stop_required)) sc2_status_haptic_stop_unconfirmed();
    pthread_mutex_lock(&q_lock);
    q_closing = 0;
    pthread_mutex_unlock(&q_lock);
    return ok;
}
