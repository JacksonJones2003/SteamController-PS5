#include "sc2_haptics.h"
#include "sc2_control.h"
#include <errno.h>
#include <stdint.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_cond = PTHREAD_COND_INITIALIZER;
static int block_first_a = 1;
static int a_waiting;
static int release_a;
static _Atomic int start_stress;
static _Atomic int fake_method = 4;
static _Atomic int a_extra_reports;
static _Atomic int b_extra_reports;
static _Atomic int over_limit_extra_reports;
static _Atomic int negative_extra_reports;
static _Atomic int session_a_primary_reports;
static _Atomic int session_b_primary_reports;
static _Atomic int zero_rumble_stop_reports;
static int replenished_reports;
static int replenish_queue;
static uint8_t pulse_sides[8];
static unsigned pulse_sides_count;
static int checks;

/* PCM output capture: fd 30 is a successful OUT sink; fd 31 always fails so
 * the dedicated sender must fall back to control SET_REPORT type 2. */
#define PCM_REC_MAX 128
static uint8_t pcm_out[PCM_REC_MAX][64];
static uint32_t pcm_out_len[PCM_REC_MAX];
static int pcm_out_count;
static int pcm_fail_out;
static uint8_t pcm_ctrl[PCM_REC_MAX][64];
static uint32_t pcm_ctrl_len[PCM_REC_MAX];
static int pcm_ctrl_count;
static int pcm_ctrl_bad_type;
static int pcm_ctrl_fail;
static int64_t pcm_test_us;
static int pcm_pending_async;

static int64_t pcm_test_clock(void) { return pcm_test_us; }
extern void sc2_haptics_test_set_pcm_clock(int64_t (*now_us_fn)(void));

int sc2_haptics_test_out_pending(int fd) {
    return pcm_pending_async && fd == 30;
}

int sc2_haptics_test_ctrl_report(int fd, int iface, int type,
                                 const uint8_t *data, uint8_t len) {
    (void)fd;
    (void)iface;
    if (type != 2) pcm_ctrl_bad_type++;
    if (pcm_ctrl_count < PCM_REC_MAX && data && len <= 64) {
        memcpy(pcm_ctrl[pcm_ctrl_count], data, len);
        pcm_ctrl_len[pcm_ctrl_count] = len;
        pcm_ctrl_count++;
    }
    return pcm_ctrl_fail ? -EIO : 0;
}

static void pcm_reset_records(void) {
    memset(pcm_out, 0, sizeof(pcm_out));
    memset(pcm_out_len, 0, sizeof(pcm_out_len));
    memset(pcm_ctrl, 0, sizeof(pcm_ctrl));
    memset(pcm_ctrl_len, 0, sizeof(pcm_ctrl_len));
    pcm_out_count = 0;
    pcm_ctrl_count = 0;
    pcm_ctrl_bad_type = 0;
    pcm_fail_out = 0;
    pcm_ctrl_fail = 0;
    pcm_pending_async = 0;
    pcm_test_us = 1000000;
}

static int pcm_out_id_count(uint8_t id) {
    int count = 0;
    for (int i = 0; i < pcm_out_count; ++i)
        if (pcm_out_len[i] > 0 && pcm_out[i][0] == id) count++;
    return count;
}

static int pcm_ctrl_id_count(uint8_t id) {
    int count = 0;
    for (int i = 0; i < pcm_ctrl_count; ++i)
        if (pcm_ctrl_len[i] > 0 && pcm_ctrl[i][0] == id) count++;
    return count;
}

typedef struct {
    int fd;
    slot_registry_token_t owner;
    usb_resources_t resources;
} worker_t;

static void init_fake_resources(usb_resources_t *resources, int fd) {
    usb_resources_init(resources);
    resources->fd = fd;
}

#define CHECK(expr) do { \
    checks++; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s (A extra=%d, B extra=%d, refilled=%d)\n", \
                __FILE__, __LINE__, #expr, atomic_load(&a_extra_reports), \
                atomic_load(&b_extra_reports), replenished_reports); \
        exit(1); \
    } \
} while (0)

int sc2_haptics_test_send_out(int fd, int idx, const uint8_t *data, uint32_t len) {
    if (idx == 1 && (fd == 30 || fd == 31)) {
        if (fd == 31) return -EIO;
        if (pcm_out_count < PCM_REC_MAX && data && len <= 64) {
            memcpy(pcm_out[pcm_out_count], data, len);
            pcm_out_len[pcm_out_count] = len;
            pcm_out_count++;
        }
        return pcm_fail_out ? -EIO : 0;
    }
    if (fd == 20 && idx == 1) {
        replenished_reports++;
        /* A concurrent producer may replace each consumed command while USB
         * output is in progress. Stop after 64 so the old service fails fast
         * instead of hanging the test forever. */
        if (replenish_queue && replenished_reports < 64)
            sc2_haptic_pulse(SC2_PAD_RIGHT, 500, 100, 1);
        if (len == 8 && pulse_sides_count < sizeof(pulse_sides))
            pulse_sides[pulse_sides_count++] = data[1];
    }
    if (fd == 11 && idx == 1) atomic_fetch_add(&session_a_primary_reports, 1);
    if (fd == 12 && idx == 1) atomic_fetch_add(&session_b_primary_reports, 1);
    if (fd == 11 && idx == 1 && data && len == 10 && data[0] == 0x80 &&
        data[4] == 0 && data[5] == 0 && data[7] == 0 && data[8] == 0)
        atomic_fetch_add(&zero_rumble_stop_reports, 1);
    if (idx >= 2 && fd == 1) atomic_fetch_add(&a_extra_reports, 1);
    if (idx >= 2 && fd == 2) atomic_fetch_add(&b_extra_reports, 1);
    if (idx >= 2 && fd == 5) atomic_fetch_add(&over_limit_extra_reports, 1);
    if (idx >= 2 && fd == 6) atomic_fetch_add(&negative_extra_reports, 1);
    if (fd == 1 && idx == 1) {
        pthread_mutex_lock(&gate_lock);
        if (block_first_a) {
            block_first_a = 0;
            a_waiting = 1;
            pthread_cond_broadcast(&gate_cond);
            while (!release_a) pthread_cond_wait(&gate_cond, &gate_lock);
        }
        pthread_mutex_unlock(&gate_lock);
    }
    return 0;
}

int sc2_status_haptic_method(void) { return atomic_load(&fake_method); }
void sc2_status_reset_haptic_method(void) { atomic_store(&fake_method, 0); }
void sc2_status_haptic_queued(void) {}
void sc2_status_haptic_dropped(void) {}
void sc2_status_haptic_stop_unconfirmed(void) {}
void sc2_status_haptic_result(int via, int error, int stop) { (void)via; (void)error; (void)stop; }

static void *run_service(void *opaque) {
    worker_t *worker = opaque;
    sc2_haptic_service(&(sc2_haptic_io_t){0}, worker->owner, &worker->resources, NULL, NULL, 1, 0,
                       worker->fd == 1 ? 0 : 2);
    return NULL;
}

static void *enqueue_from_process_producer(void *opaque) {
    (void)opaque;
    /* Portal/game-hook producers target the sole active Steam session. */
    sc2_haptic_pulse(SC2_PAD_RIGHT, 500, 100, 1);
    return NULL;
}

static void *run_stress(void *opaque) {
    worker_t *worker = opaque;
    while (!atomic_load_explicit(&start_stress, memory_order_acquire))
        sched_yield();
    for (int i = 0; i < 2000; ++i) {
        sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
        sc2_haptic_service(&(sc2_haptic_io_t){0}, worker->owner, &worker->resources, NULL, NULL, 1, 0,
                           worker->fd == 3 ? 1 : 2);
    }
    return NULL;
}

static void pcm_service_once(sc2_haptic_io_t *io, slot_registry_token_t owner,
                             int fd, int out_opened) {
    usb_resources_t resources;
    init_fake_resources(&resources, fd);
    sc2_haptic_service(io, owner, &resources, NULL, NULL, out_opened, 0, 0);
}

static void pcm_check_data(uint32_t len, const uint8_t *report,
                           const uint8_t *left, const uint8_t *right,
                           unsigned frames) {
    CHECK(len == 64);
    CHECK(report[0] == 0x88 && report[1] == 31);
    for (unsigned i = 0; i < 31; ++i) {
        uint8_t want_l = i < frames ? left[i] : 0xff;
        uint8_t want_r = i < frames ? right[i] : 0xff;
        CHECK(report[2 + i] == want_l);
        CHECK(report[33 + i] == want_r);
    }
}

static void pcm_tests(void) {
    const slot_registry_token_t owner = {.index = 2, .generation = 7};
    const slot_registry_token_t other = {.index = 3, .generation = 9};
    uint8_t l31[31], r31[31];
    for (int i = 0; i < 31; ++i) {
        l31[i] = (uint8_t)(i + 1);
        r31[i] = (uint8_t)(0x40 + i);
    }
    sc2_haptics_test_set_pcm_clock(pcm_test_clock);

    /* No owner: PCM writes are rejected and invalid arguments never enqueue. */
    pcm_reset_records();
    atomic_store(&fake_method, 3);
    CHECK(!sc2_haptic_session_is_owner(owner));
    CHECK(sc2_haptic_pcm_write(l31, r31, 1) == -1);
    pcm_service_once(&(sc2_haptic_io_t){0}, owner, 30, 1);
    CHECK(pcm_out_count == 0 && pcm_ctrl_count == 0);

    /* Start sequence, 7.75 ms pacing, silence padding, idle timeout, fallback.
     * fake_method=3 proves PCM bypasses the legacy feature-report method. */
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 3);
    CHECK(sc2_haptic_pcm_write(NULL, r31, 1) == -1);
    CHECK(sc2_haptic_pcm_write(l31, NULL, 1) == -1);
    CHECK(sc2_haptic_pcm_write(l31, r31, 0) == -1);
    CHECK(sc2_haptic_pcm_write(l31, r31, SC2_PCM_QUEUE_FRAMES + 1u) == -1);

    uint8_t l65[65], r65[65];
    for (int i = 0; i < 65; ++i) {
        l65[i] = (uint8_t)(i + 1);
        r65[i] = (uint8_t)(0x40 + i);
    }
    CHECK(sc2_haptic_pcm_write(l65, r65, 65) == 0);
    sc2_haptic_io_t io = {0};
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 1);
    CHECK(pcm_out_len[0] == 4 && pcm_out[0][0] == 0x86 &&
          pcm_out[0][1] == 1 && pcm_out[0][2] == 2 && pcm_out[0][3] == 9);
    CHECK(pcm_ctrl_count == 0 && pcm_ctrl_bad_type == 0);
    pcm_test_us += 9999;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 1);                 /* 10 ms wait is not over */
    pcm_test_us += 1;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 2);
    CHECK(pcm_out_len[1] == 4 && pcm_out[1][0] == 0x86 &&
          pcm_out[1][1] == 2 && pcm_out[1][2] == 2 && pcm_out[1][3] == 9);
    pcm_service_once(&io, owner, 30, 1);       /* first report immediately */
    CHECK(pcm_out_count == 3);
    pcm_check_data(pcm_out_len[2], pcm_out[2], l65, r65, 31);
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 3);                 /* not before 7.75 ms */
    pcm_test_us += 7749;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 3);
    pcm_test_us += 1;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 4);
    pcm_check_data(pcm_out_len[3], pcm_out[3], l65 + 31, r65 + 31, 31);
    pcm_test_us += 7750;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 5);
    pcm_check_data(pcm_out_len[4], pcm_out[4], l65 + 62, r65 + 62, 3);
    CHECK(pcm_out_id_count(0x80) == 0 && pcm_out_id_count(0x81) == 0);
    CHECK(pcm_ctrl_count == 0 && pcm_ctrl_bad_type == 0);

    /* Last 0x88 was sent at pcm_test_us. 40 ms of inactivity sends 0x86 off
     * and returns to legacy haptics. */
    pcm_test_us += 39999;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 5);
    pcm_test_us += 1;
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 6);
    CHECK(pcm_out_len[5] == 4 && pcm_out[5][0] == 0x86 &&
          pcm_out[5][1] == 1 && pcm_out[5][2] == 2 && pcm_out[5][3] == 9);
    CHECK(pcm_out_id_count(0x80) == 0 && pcm_out_id_count(0x81) == 0);
    atomic_store(&fake_method, 1);
    CHECK(sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1) == 0);
    pcm_service_once(&io, owner, 30, 1);
    CHECK(pcm_out_count == 7);
    CHECK(pcm_out_len[6] == 8 && pcm_out[6][0] == 0x81 && pcm_out[6][1] == 1);
    sc2_haptic_session_abandon(owner);

    /* While PCM is active, a queued 0x81 pulse and 0x80 rumble are suppressed;
     * only 0x86/0x88 are emitted. */
    pcm_reset_records();
    pcm_test_us = 2000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 1);
    uint8_t l62[62], r62[62];
    for (int i = 0; i < 62; ++i) {
        l62[i] = (uint8_t)(i + 1);
        r62[i] = (uint8_t)(0x40 + i);
    }
    CHECK(sc2_haptic_pcm_write(l62, r62, 62) == 0);
    sc2_haptic_io_t io_suppress = {0};
    pcm_service_once(&io_suppress, owner, 30, 1);
    pcm_test_us += 10000;
    pcm_service_once(&io_suppress, owner, 30, 1);
    pcm_service_once(&io_suppress, owner, 30, 1);
    CHECK(pcm_out_count == 3 && pcm_out_id_count(0x88) == 1);
    CHECK(sc2_haptic_pulse(SC2_PAD_LEFT, 500, 100, 1) == 0);
    sc2_haptic_rumble_set(0x4000, 0x4000);
    pcm_test_us += 1000;
    pcm_service_once(&io_suppress, owner, 30, 1);
    CHECK(pcm_out_count == 3);                 /* legacy output suppressed */
    pcm_test_us += 6750;
    pcm_service_once(&io_suppress, owner, 30, 1);
    CHECK(pcm_out_count == 4 && pcm_out[3][0] == 0x88);
    CHECK(pcm_out_id_count(0x80) == 0 && pcm_out_id_count(0x81) == 0);
    CHECK(pcm_ctrl_count == 0 && pcm_ctrl_bad_type == 0);
    sc2_haptic_session_abandon(owner);

    /* Pause disables PCM, drops queued frames, and still lets the legacy
     * notification path run. */
    pcm_reset_records();
    pcm_test_us = 3000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 1);
    CHECK(sc2_haptic_pcm_write(l62, r62, 62) == 0);
    sc2_haptic_io_t io_pause = {0};
    pcm_service_once(&io_pause, owner, 30, 1);
    pcm_test_us += 10000;
    pcm_service_once(&io_pause, owner, 30, 1);
    pcm_service_once(&io_pause, owner, 30, 1);
    CHECK(pcm_out_count == 3 && pcm_out_id_count(0x88) == 1);
    CHECK(sc2_pause_exchange(1) == 0);
    CHECK(sc2_haptic_pcm_write(l62, r62, 31) == -1);
    pcm_service_once(&io_pause, owner, 30, 1);
    CHECK(pcm_out_count == 4);
    CHECK(pcm_out_len[3] == 4 && pcm_out[3][0] == 0x86 &&
          pcm_out[3][1] == 1 && pcm_out[3][2] == 2 && pcm_out[3][3] == 9);
    CHECK(sc2_haptic_rumble_for(0x8000, 0x8000, 450) == 0);
    pcm_service_once(&io_pause, owner, 30, 1);
    CHECK(pcm_out_count == 5 && pcm_out_len[4] == 10 && pcm_out[4][0] == 0x80);
    CHECK(pcm_out_id_count(0x88) == 1);         /* queued PCM frame dropped */
    CHECK(sc2_pause_exchange(0) == 1);
    sc2_haptic_session_abandon(owner);

    /* Release disables PCM before any legacy cleanup, with fake_method=3 still
     * proving 0x86 never goes through the feature transport. */
    pcm_reset_records();
    pcm_test_us = 4000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 3);
    CHECK(sc2_haptic_pcm_write(l31, r31, 31) == 0);
    sc2_haptic_io_t io_release = {0};
    pcm_service_once(&io_release, owner, 30, 1);
    pcm_test_us += 10000;
    pcm_service_once(&io_release, owner, 30, 1);
    pcm_service_once(&io_release, owner, 30, 1);
    CHECK(pcm_out_count == 3 && pcm_out_id_count(0x88) == 1);
    usb_resources_t release_resources;
    init_fake_resources(&release_resources, 30);
    CHECK(sc2_haptic_session_release(&io_release, owner, &release_resources, NULL, NULL,
                                     1, 0, 0));
    CHECK(pcm_out_count == 4);
    CHECK(pcm_out_len[3] == 4 && pcm_out[3][0] == 0x86 &&
          pcm_out[3][1] == 1 && pcm_out[3][2] == 2 && pcm_out[3][3] == 9);
    CHECK(pcm_out_id_count(0x80) == 0 && pcm_out_id_count(0x81) == 0);
    CHECK(pcm_ctrl_count == 0 && pcm_ctrl_bad_type == 0);
    CHECK(!sc2_haptic_session_is_owner(owner));
    CHECK(sc2_haptic_pcm_write(l31, r31, 31) == -1);

    /* Release without a transport cannot confirm the PCM disable. */
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 3);
    CHECK(sc2_haptic_pcm_write(l31, r31, 31) == 0);
    sc2_haptic_io_t io_no_transport = {0};
    pcm_service_once(&io_no_transport, owner, 30, 1);
    pcm_test_us += 10000;
    pcm_service_once(&io_no_transport, owner, 30, 1);
    pcm_service_once(&io_no_transport, owner, 30, 1);
    CHECK(!sc2_haptic_session_release(&io_no_transport, owner, NULL, NULL, NULL,
                                      1, 0, 0));
    CHECK(!sc2_haptic_session_is_owner(owner));

    /* OUT failure falls back to control SET_REPORT type 2 only; fd 31 fails
     * every OUT, and no type-3 feature report may ever appear. */
    pcm_reset_records();
    pcm_test_us = 5000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 3);
    CHECK(sc2_haptic_pcm_write(l31, r31, 31) == 0);
    sc2_haptic_io_t io_ctrl = {0};
    pcm_service_once(&io_ctrl, owner, 31, 1);
    CHECK(pcm_out_count == 0);
    CHECK(pcm_ctrl_count == 1);
    CHECK(pcm_ctrl_len[0] == 4 && pcm_ctrl[0][0] == 0x86 &&
          pcm_ctrl[0][1] == 1 && pcm_ctrl[0][2] == 2 && pcm_ctrl[0][3] == 9);
    pcm_test_us += 10000;
    pcm_service_once(&io_ctrl, owner, 31, 1);
    CHECK(pcm_ctrl_count == 2 && pcm_ctrl_id_count(0x86) == 2);
    CHECK(pcm_ctrl[1][1] == 2 && pcm_ctrl[1][2] == 2 && pcm_ctrl[1][3] == 9);
    pcm_service_once(&io_ctrl, owner, 31, 1);
    CHECK(pcm_ctrl_count == 3);
    pcm_check_data(pcm_ctrl_len[2], pcm_ctrl[2], l31, r31, 31);
    CHECK(pcm_ctrl_bad_type == 0);
    usb_resources_t ctrl_resources;
    init_fake_resources(&ctrl_resources, 31);
    CHECK(sc2_haptic_session_release(&io_ctrl, owner, &ctrl_resources, NULL, NULL,
                                     0, 0, 0));
    CHECK(pcm_ctrl_id_count(0x86) == 3);
    CHECK(pcm_ctrl_bad_type == 0);

    /* Queue capacity, ownership, abandon clearing, and 512-frame capture
     * blocks (the game-hook producer's maximum single write). */
    pcm_reset_records();
    pcm_test_us = 6000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 1);
    int accepted = 0;
    while (accepted < 1000 && sc2_haptic_pcm_write(l31, r31, 31) == 0)
        accepted++;
    CHECK(accepted == (int)(SC2_PCM_QUEUE_FRAMES / 31));
    CHECK(sc2_haptic_pcm_write(l31, r31, 1) == -1);
    pcm_service_once(&(sc2_haptic_io_t){0}, other, 30, 1);
    CHECK(pcm_out_count == 0);                 /* non-owner cannot drain */
    sc2_haptic_io_t io_queue = {0};
    pcm_service_once(&io_queue, owner, 30, 1);
    CHECK(pcm_out_count == 1 && pcm_out[0][0] == 0x86);
    CHECK(sc2_haptic_pcm_write(l31, r31, 1) == -1);
    sc2_haptic_session_abandon(owner);
    CHECK(sc2_haptic_pcm_write(l31, r31, 1) == -1);
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 1);
    int before = pcm_out_count;
    pcm_service_once(&(sc2_haptic_io_t){0}, owner, 30, 1);
    CHECK(pcm_out_count == before);            /* abandon discarded old queue */

    uint8_t block_l[512], block_r[512];
    for (int i = 0; i < 512; ++i) {
        block_l[i] = (uint8_t)(i & 0xff);
        block_r[i] = (uint8_t)((i * 3) & 0xff);
    }
    CHECK(sc2_haptic_pcm_write(block_l, block_r, 512) == 0);
    CHECK(sc2_haptic_pcm_write(block_l, block_r, SC2_PCM_QUEUE_FRAMES - 512u) == 0);
    CHECK(sc2_haptic_pcm_write(block_l, block_r, 1) == -1);
    sc2_haptic_session_abandon(owner);

    /* Claim/abandon resets a retained io's PCM state too (epoch mismatch). */
    pcm_reset_records();
    pcm_test_us = 7000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 3);
    CHECK(sc2_haptic_pcm_write(l31, r31, 31) == 0);
    sc2_haptic_io_t io_reused = {0};
    pcm_service_once(&io_reused, owner, 30, 1);
    pcm_test_us += 10000;
    pcm_service_once(&io_reused, owner, 30, 1);
    pcm_service_once(&io_reused, owner, 30, 1);
    CHECK(pcm_out_count == 3 && pcm_out_id_count(0x88) == 1);
    sc2_haptic_session_abandon(owner);
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 1);
    before = pcm_out_count;
    pcm_service_once(&io_reused, owner, 30, 1);
    CHECK(pcm_out_count == before);
    CHECK(io_reused.pcm_state == 0);
    sc2_haptic_session_abandon(owner);

    /* Asynchronous interrupt OUT: next report waits for the previous
     * completion, and the 10 ms start wait is measured from the off write. */
    pcm_reset_records();
    pcm_test_us = 8000000;
    CHECK(sc2_haptic_session_claim(owner));
    atomic_store(&fake_method, 3);
    CHECK(sc2_haptic_pcm_write(l31, r31, 31) == 0);
    usb_resources_t async_res;
    init_fake_resources(&async_res, 30);
    async_res.fs_initialized = 1;
    async_res.opened_endpoints = UINT32_C(1) << 1;
    void *async_buf = NULL;
    uint32_t async_len = 0;
    struct usb_fs_endpoint async_eps[2] = {0};
    async_eps[1].ppBuffer = &async_buf;
    async_eps[1].pLength = &async_len;
    async_eps[1].nFrames = 1;
    async_eps[1].aFrames = 1;
    async_eps[1].status = 0;
    sc2_haptic_io_t io_async = {0};
    pcm_pending_async = 1;

    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 1 && pcm_out[0][0] == 0x86 && pcm_out[0][1] == 1);
    CHECK(io_async.pending == (UINT32_C(1) << 1));
    CHECK(async_res.active_transfers == (UINT32_C(1) << 1));
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 1);                 /* waits for OUT completion */
    CHECK(io_async.pending == (UINT32_C(1) << 1));
    async_len = 4;
    async_buf = pcm_out[0];
    CHECK(usb_resources_note_transfer_complete(&async_res, 1) == 0);
    pcm_test_us += 10000;
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 2 && pcm_out[1][0] == 0x86 && pcm_out[1][1] == 2);
    CHECK(io_async.pending == (UINT32_C(1) << 1)); /* on is in flight */
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 2);
    async_len = 4;
    async_buf = pcm_out[1];
    CHECK(usb_resources_note_transfer_complete(&async_res, 1) == 0);
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 2);                 /* on confirmed -> active */
    CHECK(io_async.pending == 0);
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 3 && pcm_out[2][0] == 0x88);
    pcm_check_data(pcm_out_len[2], pcm_out[2], l31, r31, 31);
    CHECK(io_async.pending == (UINT32_C(1) << 1)); /* data in flight */
    async_len = 64;
    async_buf = pcm_out[2];
    CHECK(usb_resources_note_transfer_complete(&async_res, 1) == 0);
    pcm_test_us += 100;
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 3);                 /* data completion drained */
    CHECK(io_async.pending == 0);
    pcm_test_us += 39900;
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(pcm_out_count == 4 && pcm_out[3][0] == 0x86 && pcm_out[3][1] == 1);
    CHECK(io_async.pending == (UINT32_C(1) << 1)); /* final off in flight */
    async_len = 4;
    async_buf = pcm_out[3];
    CHECK(usb_resources_note_transfer_complete(&async_res, 1) == 0);
    pcm_pending_async = 0;
    sc2_haptic_service(&io_async, owner, &async_res, NULL, async_eps, 1, 0, 0);
    CHECK(io_async.pending == 0 && pcm_out_count == 4);
    CHECK(sc2_haptic_session_release(&io_async, owner, &async_res, NULL, async_eps,
                                     1, 0, 0));
    CHECK(pcm_out_count == 4);

    sc2_haptics_test_set_pcm_clock(NULL);
}

int main(void) {
    const slot_registry_token_t session_a = {.index = 0, .generation = 1};
    const slot_registry_token_t session_b = {.index = 1, .generation = 1};
    atomic_store(&fake_method, 4);
    CHECK(sc2_haptic_session_claim(session_a));
    CHECK(sc2_status_haptic_method() == 0);   /* portal test transport is session-scoped */
    atomic_store(&fake_method, 4);
    CHECK(sc2_haptic_session_claim(session_a));
    CHECK(!sc2_haptic_session_claim(session_b));
    CHECK(sc2_haptic_session_is_owner(session_a));
    CHECK(!sc2_haptic_session_is_owner(session_b));

    sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
    sc2_haptic_pulse(SC2_PAD_RIGHT, 400, 100, 1);

    worker_t first = {.fd = 1, .owner = session_a};
    worker_t second = {.fd = 2, .owner = session_a};
    init_fake_resources(&first.resources, first.fd);
    init_fake_resources(&second.resources, second.fd);
    pthread_t a, b;
    CHECK(pthread_create(&a, NULL, run_service, &first) == 0);
    pthread_mutex_lock(&gate_lock);
    while (!a_waiting) pthread_cond_wait(&gate_cond, &gate_lock);
    pthread_mutex_unlock(&gate_lock);

    CHECK(pthread_create(&b, NULL, run_service, &second) == 0);
    CHECK(pthread_join(b, NULL) == 0);
    pthread_mutex_lock(&gate_lock);
    release_a = 1;
    pthread_cond_broadcast(&gate_cond);
    pthread_mutex_unlock(&gate_lock);
    CHECK(pthread_join(a, NULL) == 0);

    atomic_store(&fake_method, 0);
    worker_t stress[2] = {
        {.fd = 3, .owner = session_a},
        {.fd = 4, .owner = session_a}
    };
    init_fake_resources(&stress[0].resources, stress[0].fd);
    init_fake_resources(&stress[1].resources, stress[1].fd);
    CHECK(pthread_create(&a, NULL, run_stress, &stress[0]) == 0);
    CHECK(pthread_create(&b, NULL, run_stress, &stress[1]) == 0);
    atomic_store_explicit(&start_stress, 1, memory_order_release);
    CHECK(pthread_join(a, NULL) == 0);
    CHECK(pthread_join(b, NULL) == 0);

    /* Two concurrent service calls share one owner in this stress harness.
     * Their extra-OUT route counts must still remain call-local. */
    CHECK(atomic_load(&a_extra_reports) == 0);
    CHECK(atomic_load(&b_extra_reports) == 2);

    atomic_store(&fake_method, 4);
    sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
    usb_resources_t one_call;
    init_fake_resources(&one_call, 5);
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, 100);
    CHECK(atomic_load(&over_limit_extra_reports) == SC2_HAP_MAX_OUT);
    sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
    init_fake_resources(&one_call, 6);
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, -10);
    CHECK(atomic_load(&negative_extra_reports) == 0);

    /* A non-owner service call must not drain the sole owner's queue. */
    atomic_store(&fake_method, 0);
    CHECK(pthread_create(&a, NULL, enqueue_from_process_producer, NULL) == 0);
    CHECK(pthread_join(a, NULL) == 0);
    init_fake_resources(&one_call, 12);
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_b, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(atomic_load(&session_b_primary_reports) == 0);
    CHECK(atomic_load(&session_a_primary_reports) == 0);
    init_fake_resources(&one_call, 11);
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(atomic_load(&session_a_primary_reports) == 1);

    /* Teardown clears queued output and rumble before another generation can
     * claim the sole SC2 haptic session. A stale token cannot release B. */
    sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
    sc2_haptic_rumble_set(0x4000, 0x4000);
    init_fake_resources(&one_call, 11);
    CHECK(sc2_haptic_session_release(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL,
                                     1, 0, 0));
    CHECK(atomic_load(&zero_rumble_stop_reports) == 1);
    CHECK(!sc2_haptic_session_is_owner(session_a));
    CHECK(sc2_haptic_session_claim(session_b));
    sc2_haptic_session_abandon(session_a);
    CHECK(sc2_haptic_session_is_owner(session_b));
    init_fake_resources(&one_call, 12);
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_b, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(atomic_load(&session_b_primary_reports) == 0);
    init_fake_resources(&one_call, -1);
    CHECK(sc2_haptic_session_release(&(sc2_haptic_io_t){0}, session_b, &one_call, NULL, NULL,
                                     0, 0, 0));

    /* The USB reader must regain control even if a producer refills the queue
     * during every output. Pending pulses stay ordered across input cycles. */
    CHECK(sc2_haptic_session_claim(session_a));
    init_fake_resources(&one_call, 20);
    sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
    replenish_queue = 1;
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(replenished_reports == 1);
    CHECK(pulse_sides_count == 1 && pulse_sides[0] == 1); /* Wire left. */
    replenish_queue = 0;
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(replenished_reports == 2);
    CHECK(pulse_sides_count == 2 && pulse_sides[1] == 0); /* Wire right. */
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(replenished_reports == 2);

    /* A bounded pulse batch must still service a rumble stop in the same
     * input cycle, rather than starving it behind the remaining pulses. */
    sc2_haptic_pulse(SC2_PAD_LEFT, 400, 100, 1);
    sc2_haptic_pulse(SC2_PAD_RIGHT, 400, 100, 1);
    sc2_haptic_rumble_set(0x4000, 0x4000);
    sc2_haptic_rumble_set(0, 0);
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(replenished_reports == 4);
    CHECK(pulse_sides_count == 3 && pulse_sides[2] == 1);
    CHECK(sc2_haptic_session_release(&(sc2_haptic_io_t){0}, session_a, &one_call, NULL, NULL,
                                     1, 0, 0));
    CHECK(sc2_haptic_session_claim(session_b));
    sc2_haptic_service(&(sc2_haptic_io_t){0}, session_b, &one_call, NULL, NULL, 1, 0, 0);
    CHECK(replenished_reports == 4); /* Old-generation pulse was discarded. */
    sc2_haptic_session_abandon(session_b);

    /* DS4-style remote setting: large motor byte 3, small motor byte 4. */
    uint8_t remote[8] = {0};
    uint16_t remote_left = 0, remote_right = 0;
    remote[3] = 200; remote[4] = 50;
    CHECK(sc2_haptic_remote_values(remote, sizeof(remote), &remote_left,
                                   &remote_right) == 0);
    CHECK(remote_left == (uint16_t)(200u << 8) &&
          remote_right == (uint16_t)(50u << 8));
    CHECK(sc2_haptic_remote_values(remote, 4, &remote_left, &remote_right) == -1);
    CHECK(sc2_haptic_remote_values(NULL, sizeof(remote), &remote_left,
                                   &remote_right) == -1);

    pcm_tests();
    printf("sc2 haptic queue: %d checks passed, 4,000 concurrent service reports\n", checks);
    return 0;
}
