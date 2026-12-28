#define _POSIX_C_SOURCE 200809L
#include "game_hooks.h"
#include "bridge/wireless_ds4.h"
#include "game_hook_safety.h"
#include "sc2_profile.h"
#include "runtime_policy.h"

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void game_hooks_test_stop(void);

static atomic_ulong checks;
static atomic_int mock_remove_result;
static atomic_int mock_remove_calls;
static atomic_int mock_install_result = 1;
static atomic_int mock_publish_calls;

void ghostpad_status_log(const char *fmt, ...) { (void)fmt; }

void sc2_select_status(char *title, char *active, char *override_id) {
    strcpy(title, "TEST_GAME");
    strcpy(active, "TEST_PROFILE");
    override_id[0] = '\0';
}

static _Atomic int mock_left, mock_read_failure, mock_sequence, mock_large;
static _Atomic int mock_haptic_port, mock_pcm_data, mock_pcm_writes;
void sc2_haptic_game_rumble(uint16_t left, uint16_t right) { atomic_store(&mock_left,left); (void)right; }
int sc2_haptic_pcm_write(const uint8_t *left, const uint8_t *right, size_t frames) {
    (void)left; (void)right; (void)frames;
    atomic_fetch_add(&mock_pcm_writes, 1);
    return 0;
}
int pb_hooks_read_audio(pid_t pid, intptr_t args, unsigned slot,
                        void *buf, size_t capacity, size_t *out_len) {
    (void)pid; (void)args; (void)slot;
    if (out_len) *out_len = 0;
    if (!atomic_load(&mock_pcm_data)) return 0;
    size_t bytes = capacity < 48 ? capacity : 48;
    bytes -= bytes % 4;
    for (size_t f = 0; f < bytes / 4; f++) {
        int16_t sample = 1000;
        memcpy((uint8_t *)buf + f * 4, &sample, 2);
        memcpy((uint8_t *)buf + f * 4 + 2, &sample, 2);
    }
    if (out_len) *out_len = bytes;
    return 0;
}
void sc2_trigfx_clear(void) {}
void sc2_trigfx_enable(int on) { (void)on; }
void sc2_trigfx_set(int trigger, const uint8_t cmd[56]) { (void)trigger; (void)cmd; }
int sc2_status_haptics_available(void) { return 1; }
int sc2_gyro_is_moving(void) { return 0; }

int pb_hooks_install(int want_input, int want_vibe, int want_audio,
                     pid_t *out_pid, intptr_t *out_args, char *why, size_t why_n) {
    (void)want_input; (void)want_vibe; (void)want_audio;
    *out_pid = getpid(); *out_args = 1;
    snprintf(why, why_n, "host stub");
    return atomic_load(&mock_install_result);
}

int pb_hooks_publish(pid_t pid, intptr_t args, const PbPublishFrame *frame,
                     int enabled, int mode, int owner, int silence) {
    (void)pid; (void)args; (void)frame; (void)enabled; (void)mode; (void)owner; (void)silence;
    atomic_fetch_add(&mock_publish_calls,1);
    return 0;
}

int pb_hooks_read(pid_t pid, intptr_t args, PbStatus *status) {
    (void)pid; (void)args;
    if (atomic_load(&mock_read_failure)) return -1;
    memset(status, 0, sizeof(*status));
    status->vseq = atomic_load(&mock_sequence);
    status->vlarge = atomic_load(&mock_large);
    if (atomic_load(&mock_haptic_port)) {
        status->n_hap = 1;
        status->port_count = 1;
        status->ports[0].kind = 1;
        status->ports[0].api = 1;
        status->ports[0].fmt = 0;
        status->ports[0].ch = 2;
        status->ports[0].pcm = 0;
        status->ports[0].len = 256;
        status->ports[0].rate = 48000;
    }
    return 0;
}

int pb_hooks_set_silence(pid_t pid, intptr_t args, int on) {
    (void)pid; (void)args; (void)on;
    return 0;
}

int pb_hooks_remove(pid_t pid, intptr_t args) {
    (void)pid; (void)args;
    atomic_fetch_add_explicit(&mock_remove_calls, 1, memory_order_relaxed);
    return atomic_load_explicit(&mock_remove_result, memory_order_relaxed);
}

static void pause_ms(long ms) {
    struct timespec req = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&req, &req) != 0) {}
}

static int write_malformed_settings(void) {
    FILE *file = fopen("build/game-hooks-settings/settings.ini", "w");
    int write_failed, close_result;
    if (!file) return -1;
    write_failed = fputs("GAME_INPUT=2\nGAME_VIBRATION=-1\nGAME_PRIORITY=1junk\n"
                         "GAME_PRIORITY=999999999999999999999999999999999999\n"
                         "GAME_AUDIO_HAPTICS=0\n", file) == EOF;
    close_result = fclose(file);
    return write_failed || close_result != 0 ? -1 : 0;
}

static void *settings_worker(void *arg) {
    intptr_t id = (intptr_t)arg;
    for (int i = 0; i < 250; i++) {
        game_hooks_set((i + (int)id) & 1, (i / 3 + (int)id) & 1, (i + (int)id) % 3);
        game_hooks_set_audio((i + (int)id) & 1);
        atomic_fetch_add_explicit(&checks, 2, memory_order_relaxed);
    }
    return NULL;
}

static void *pad_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 30000; i++) {
        ScePadData pad;
        memset(&pad, 0, sizeof(pad));
        pad.leftStick.x = (uint8_t)(i & 0xff);
        pad.leftStick.y = 128;
        pad.rightStick.x = 128;
        pad.rightStick.y = 128;
        pad.buttons = (uint32_t)(i & 0xffff);
        game_hooks_feed(&pad, i & 1);
        atomic_fetch_add_explicit(&checks, 1, memory_order_relaxed);
    }
    return NULL;
}

static void *observe_worker(void *arg) {
    (void)arg;
    char json[512];
    for (int i = 0; i < 30000; i++) {
        int n = game_hooks_json(json, sizeof(json));
        if (n <= 0 || !strstr(json, "\"audio\":") ||
            !strstr(json, "\"owner\":") || !strstr(json, "\"title\":"))
            return (void *)(intptr_t)1;
        (void)game_hooks_input_active();
        atomic_fetch_add_explicit(&checks, 1, memory_order_relaxed);
    }
    return NULL;
}

int main(void) {
    pthread_t settings[2], pad, observer;
    void *result = NULL;
    char too_small[3];

    mkdir("build/game-hooks-settings", 0700);
    /* Local-UI toggle: direct HID conflicts, disable persists, invalid policy
     * fails closed. Worker start/stop is exercised by the existing flow. */
    {
        char message[192];
        runtime_policy_t policy;
        FILE *file = fopen(RUNTIME_POLICY_PATH, "w");
        if (!file) return 1;
        fputs("ENABLE_WEBUI=1\nENABLE_DIRECT_HID=1\n", file);
        if (fclose(file) != 0) return 1;
        if (game_hooks_set_runtime_enabled(1, message, sizeof(message)) != -1 ||
            !strstr(message, "ENABLE_DIRECT_HID")) return 1;
        file = fopen(RUNTIME_POLICY_PATH, "w");
        assert(file);
        fputs("ENABLE_WEBUI=1\nENABLE_GAME_HOOKS=1\n", file);
        assert(fclose(file)==0);
        assert(mkdir(RUNTIME_POLICY_PATH ".tmp",0700)==0);
        int failed = game_hooks_set_runtime_enabled(0,message,sizeof(message));
        assert(rmdir(RUNTIME_POLICY_PATH ".tmp")==0);
        assert(failed < 0 && strstr(message,"not saved"));
        assert(runtime_policy_load_file(RUNTIME_POLICY_PATH,&policy)==0 && policy.enable_game_hooks);
        assert(game_hooks_set_runtime_enabled(0,message,sizeof(message))==0);
        assert(runtime_policy_update(RUNTIME_BRIDGE,1)==0);
        assert(runtime_policy_update(RUNTIME_HANDOFF,1)==0);
        assert(runtime_policy_load_file(RUNTIME_POLICY_PATH,&policy)==0);
        assert(!policy.enable_game_hooks && policy.enable_bridge_probe && policy.enable_ds_handoff);
        assert(runtime_policy_update(RUNTIME_HOOKS,1)==0);
        assert(runtime_policy_update(RUNTIME_BRIDGE,0)==0);
        assert(runtime_policy_load_file(RUNTIME_POLICY_PATH,&policy)==0);
        assert(policy.enable_game_hooks && !policy.enable_bridge_probe && policy.enable_ds_handoff);
        runtime_policy_set_boot_backend(1);
        assert(runtime_policy_update(RUNTIME_BRIDGE,1)<0);
        runtime_policy_set_boot_backend(0);
        file = fopen(RUNTIME_POLICY_PATH, "w");
        if (!file) return 1;
        fputs("ENABLE_WEBUI=1\n", file);
        if (fclose(file) != 0) return 1;
        if (game_hooks_set_runtime_enabled(0, message, sizeof(message)) != 0 ||
            runtime_policy_load_file(RUNTIME_POLICY_PATH, &policy) != 0 ||
            policy.enable_game_hooks != 0) return 1;
        file = fopen(RUNTIME_POLICY_PATH, "w");
        if (!file) return 1;
        fputs("BOGUS=1\n", file);
        if (fclose(file) != 0) return 1;
        if (game_hooks_set_runtime_enabled(1, message, sizeof(message)) != -1) return 1;
        file = fopen(RUNTIME_POLICY_PATH, "w");
        if (!file) return 1;
        fputs("ENABLE_WEBUI=1\n", file);
        if (fclose(file) != 0) return 1;
        atomic_fetch_add_explicit(&checks, 8, memory_order_relaxed);
    }
    if (write_malformed_settings() != 0) return 1;
    if (game_hooks_json(NULL, sizeof(too_small)) != -1 ||
        game_hooks_json(too_small, sizeof(too_small)) != -1)
        return 1;
    atomic_store(&mock_install_result,PB_HOOKS_INSTALL_PENDING);
    atomic_store(&mock_remove_result,PB_HOOKS_REMOVE_RETRY);
    game_hooks_start();
    char routing[768];
    assert(game_hooks_json(routing,sizeof(routing))>0 && strstr(routing,"\"feedback\":0"));
    char initial_json[512];
    if (game_hooks_json(initial_json, sizeof(initial_json)) <= 0 ||
        !strstr(initial_json, "\"audio\":0") ||
        !strstr(initial_json, "\"mode\":2") ||
        !strstr(initial_json, "\"input\":0") ||
        !strstr(initial_json, "\"vibration\":0")) {
        fprintf(stderr, "FAIL malformed persisted game-hook settings were accepted: %s\n",
                initial_json);
        game_hooks_test_stop();
        return 1;
    }
    atomic_fetch_add_explicit(&checks, 4, memory_order_relaxed);
    if(game_hooks_set(1,0,2)!=0)return 1;
    for(int i=0;i<150 && !atomic_load(&mock_remove_calls);++i)pause_ms(20);
    if(!atomic_load(&mock_remove_calls)||atomic_load(&mock_publish_calls)!=0||game_hooks_input_active()) {
        fprintf(stderr,"FAIL pending install: rollback calls=%d publish calls=%d active=%d\n",atomic_load(&mock_remove_calls),atomic_load(&mock_publish_calls),game_hooks_input_active());
        game_hooks_stop();return 1;
    }
    atomic_fetch_add(&checks,3);
    atomic_store(&mock_install_result,1);atomic_store(&mock_remove_result,0);
    if (pthread_create(&settings[0], NULL, settings_worker, (void *)(intptr_t)0) != 0 ||
        pthread_create(&settings[1], NULL, settings_worker, (void *)(intptr_t)1) != 0 ||
        pthread_create(&pad, NULL, pad_worker, NULL) != 0 ||
        pthread_create(&observer, NULL, observe_worker, NULL) != 0)
        return 1;
    for (int i = 0; i < 2; i++)
        if (pthread_join(settings[i], NULL) != 0) return 1;
    if (pthread_join(pad, NULL) != 0 || pthread_join(observer, &result) != 0 || result != NULL)
        return 1;

    /* A reserved temp path simulates failed persistence without truncating old data. */
    char before[512], after[512];
    game_hooks_json(before,sizeof(before));
    mkdir("build/game-hooks-settings/settings.ini.tmp",0700);
    if (game_hooks_configure(1,1,0,1) == 0) return 1;
    game_hooks_json(after,sizeof(after));
    /* Worker statistics vary, so compare settings fields individually. */
    const char *fields[] = {"\"input\":", "\"vibration\":", "\"audio\":", "\"mode\":"};
    for(unsigned j=0;j<4;++j) {
        const char *a=strstr(before,fields[j]), *b=strstr(after,fields[j]);
        if(!a||!b||a[strlen(fields[j])] != b[strlen(fields[j])])return 1;
        atomic_fetch_add(&checks,1);
    }
    rmdir("build/game-hooks-settings/settings.ini.tmp");
    /* Let the hook worker pass its load delay and execute the install/read path. */
    pause_ms(1750);
    game_hooks_set(1, 0, 2);
    char json[512];
    int hooked = 0;
    for (int i = 0; i < 150; i++) {
        if (game_hooks_json(json, sizeof(json)) > 0 &&
            strstr(json, "TEST_GAME") && strstr(json, "\"state\":2")) {
            hooked = 1;
            break;
        }
        pause_ms(20);
    }
    if (!hooked) {
        fprintf(stderr, "FAIL test worker did not install mock game hook: %s\n", json);
        game_hooks_test_stop();
        return 1;
    }

    assert(game_hooks_configure(0,1,2,0)==0);
    ScePadData connected={0};
    game_hooks_feed(&connected,1);
    for(int i=0;i<200 && game_hooks_feedback().source!=FEEDBACK_GAME;i++)pause_ms(20);
    assert(game_hooks_feedback().source==FEEDBACK_GAME && game_hooks_feedback().attached);
    game_hooks_classic_rumble(999,0);
    assert(atomic_load(&mock_left)!=999);
    atomic_store(&mock_read_failure,1);
    for(int i=0;i<100 && game_hooks_feedback().source==FEEDBACK_GAME;i++)pause_ms(10);
    game_hooks_classic_available(1);
    game_hooks_classic_rumble(123,0);
    assert(game_hooks_feedback().source==FEEDBACK_CLASSIC && atomic_load(&mock_left)==123);
    atomic_store(&mock_read_failure,0);
    for(int i=0;i<100 && game_hooks_feedback().source!=FEEDBACK_GAME;i++)pause_ms(10);
    assert(game_hooks_feedback().source==FEEDBACK_GAME && !atomic_load(&mock_left));

    /* Recover only the freshly read motor level, even when vseq did not
     * advance while the source was unreadable. */
    atomic_store(&mock_large,32);
    atomic_store(&mock_sequence,42);
    for(int i=0;i<100 && atomic_load(&mock_left)!=8192;i++)pause_ms(10);
    assert(atomic_load(&mock_left)==8192);
    for(int level=16;level>=0;level-=16) {
        atomic_store(&mock_read_failure,1);
        for(int i=0;i<100 && game_hooks_feedback().source==FEEDBACK_GAME;i++)pause_ms(10);
        assert(game_hooks_feedback().source!=FEEDBACK_GAME && !atomic_load(&mock_left));
        atomic_store(&mock_large,level);
        atomic_store(&mock_read_failure,0);
        for(int i=0;i<100 && (game_hooks_feedback().source!=FEEDBACK_GAME ||
            atomic_load(&mock_left)!=level*256);i++)pause_ms(10);
        assert(game_hooks_feedback().source==FEEDBACK_GAME && atomic_load(&mock_left)==level*256);
    }

    /* A haptic port with raw audio must reach the SC2 PCM writer. */
    atomic_store(&mock_haptic_port, 1);
    atomic_store(&mock_pcm_data, 1);
    atomic_store(&mock_pcm_writes, 0);
    if (game_hooks_set_audio(1) != 0) return 1;
    for (int i = 0; i < 100 && !atomic_load(&mock_pcm_writes); i++) pause_ms(10);
    if (!atomic_load(&mock_pcm_writes)) {
        fprintf(stderr, "FAIL raw haptic port did not reach sc2_haptic_pcm_write\n");
        game_hooks_test_stop();
        return 1;
    }
    atomic_fetch_add(&checks, 1);
    atomic_store(&mock_pcm_data, 0);
    atomic_store(&mock_haptic_port, 0);
    if (game_hooks_set_audio(0) != 0) return 1;

    /* A permanent target write failure must not make payload shutdown hang. */
    atomic_store_explicit(&mock_remove_calls, 0, memory_order_relaxed);
    atomic_store_explicit(&mock_remove_result, PB_HOOKS_REMOVE_RETRY,
                          memory_order_relaxed);
    int stop_result = game_hooks_stop();
    assert(game_hooks_feedback().source!=FEEDBACK_GAME && !game_hooks_feedback().attached);
    int remove_calls = atomic_load_explicit(&mock_remove_calls, memory_order_relaxed);
    if (stop_result != GAME_HOOKS_STOP_ROLLBACK_PENDING ||
        remove_calls != GAME_HOOK_SHUTDOWN_ROLLBACK_ATTEMPTS) {
        fprintf(stderr, "FAIL bounded hook rollback: stop=%d remove_calls=%d\n",
                stop_result, remove_calls);
        return 1;
    }
    printf("test_game_hooks: concurrent access and bounded shutdown rollback passed (%lu checks)\n",
           atomic_load_explicit(&checks, memory_order_relaxed));
    return 0;
}
