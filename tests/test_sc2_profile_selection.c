#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "sc2_binding.h"
#include "runtime_control.h"
#include "sc2_profile.h"
#include "game_list.h"
#include "gc_types.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_cond = PTHREAD_COND_INITIALIZER;
static int block_old_commit;
static int old_commit_waiting;
static int release_old_commit;
static int override_done;
static int checks;

#define CHECK(condition) do { \
    checks++; \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

int gc_game_name(const char *id, char *out, size_t outsz) {
    (void)id;
    if (outsz) out[0] = '\0';
    return 0;
}

void sc2_profile_test_poll(void);
static int running_app, title_error;
int sceLncUtilGetAppIdOfRunningBigApp(void) { return running_app; }
int sceLncUtilGetAppTitleId(uint32_t app_id, char *title_id) {
    if (title_error) return -1;
    snprintf(title_id, 32, "PPSA%05u", app_id == 4 ? 1u : app_id);
    return 0;
}

void sc2_profile_test_before_commit(const char *id, uint32_t generation) {
    (void)generation;
    pthread_mutex_lock(&gate_lock);
    if (block_old_commit && strcmp(id, "old") == 0) {
        block_old_commit = 0;
        old_commit_waiting = 1;
        pthread_cond_broadcast(&gate_cond);
        while (!release_old_commit)
            pthread_cond_wait(&gate_cond, &gate_lock);
    }
    pthread_mutex_unlock(&gate_lock);
}

static void *reload_selection(void *opaque) {
    (void)opaque;
    sc2_select_reload();
    return NULL;
}

static void *select_new_override(void *opaque) {
    (void)opaque;
    sc2_select_override("new");
    pthread_mutex_lock(&gate_lock);
    override_done = 1;
    pthread_cond_broadcast(&gate_cond);
    pthread_mutex_unlock(&gate_lock);
    return NULL;
}

static char notice[256];
static void capture_notice(const char *text) {
    snprintf(notice,sizeof(notice),"%s",text);
}

int main(void) {
    sc2_profile_t old_profile, new_profile, active;
    char title[SC2_ID_MAX + 1], selected[SC2_ID_MAX + 1];
    char override_id[SC2_ID_MAX + 1];
    pthread_t stale, update;

    sc2_profile_default(&old_profile);
    sc2_profile_default(&new_profile);
    old_profile.map[IN_A] = SCE_PAD_BUTTON_CROSS;
    new_profile.map[IN_A] = SCE_PAD_BUTTON_CIRCLE;
    snprintf(old_profile.name, sizeof(old_profile.name), "Old profile");
    snprintf(new_profile.name, sizeof(new_profile.name), "New profile");
    CHECK(sc2_store_save("old", &old_profile) == 0);
    CHECK(sc2_store_save("new", &new_profile) == 0);

    sc2_select_override("old");
    sc2_active_get(&active);
    CHECK(active.map[IN_A] == SCE_PAD_BUTTON_CROSS);

    pthread_mutex_lock(&gate_lock);
    block_old_commit = 1;
    pthread_mutex_unlock(&gate_lock);
    CHECK(pthread_create(&stale, NULL, reload_selection, NULL) == 0);
    pthread_mutex_lock(&gate_lock);
    while (!old_commit_waiting)
        pthread_cond_wait(&gate_cond, &gate_lock);
    pthread_mutex_unlock(&gate_lock);

    CHECK(pthread_create(&update, NULL, select_new_override, NULL) == 0);
    pthread_mutex_lock(&gate_lock);
    while (!override_done)
        pthread_cond_wait(&gate_cond, &gate_lock);
    release_old_commit = 1;
    pthread_cond_broadcast(&gate_cond);
    pthread_mutex_unlock(&gate_lock);
    CHECK(pthread_join(stale, NULL) == 0);
    CHECK(pthread_join(update, NULL) == 0);

    sc2_active_get(&active);
    sc2_select_status(title, selected, override_id);
    CHECK(active.map[IN_A] == SCE_PAD_BUTTON_CIRCLE);
    CHECK(strcmp(selected, "new") == 0);
    CHECK(strcmp(override_id, "new") == 0);


    new_profile.toggle[IN_A] = 1;
    CHECK(sc2_store_save("new", &new_profile)==0);
    sc2_select_reload();
    uint32_t first,after;
    sc2_active_get_versioned(&active, &first);
    sc2_bind_state_t bs;
    sc2_bind_reset(&bs);
    sc2_bind_eval(&bs,&active,first,0,0,0,1);
    sc2_bind_eval(&bs,&active,first,1u<<IN_A,0,0,10);
    unsigned latched=sc2_bind_eval(&bs,&active,first,0,0,0,20);
    CHECK(latched==SCE_PAD_BUTTON_CIRCLE);
    old_profile.deadzone=17;
    CHECK(sc2_store_save("old", &old_profile)==0);
    sc2_select_reload();
    sc2_active_get_versioned(&active, &after);
    unsigned boundary=sc2_bind_eval(&bs,&active,after,0,0,0,30);
    int neutral=bs.neutral_report;
    unsigned next=sc2_bind_eval(&bs,&active,after,0,0,0,40);
    CHECK(first==after && boundary==latched && !neutral && next==latched);
    /* Switching titles must release a toggle even if the override is locked. */
    running_app=1;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active, &after);
    CHECK(sc2_bind_eval(&bs,&active,after,1u<<IN_A,0,0,50)==0 && bs.neutral_report);
    CHECK(sc2_bind_eval(&bs,&active,after,0,0,0,60)==0);
    CHECK(sc2_store_save("default",&old_profile)==0);
    CHECK(sc2_store_delete("new")==0);
    sc2_select_reload();
    sc2_active_get(&active);
    sc2_select_status(title,selected,override_id);
    CHECK(!strcmp(selected,"default") && !override_id[0]);
    CHECK(active.deadzone == old_profile.deadzone);
    sc2_select_reload();
    sc2_active_get(&active);
    CHECK(active.deadzone == old_profile.deadzone);
    CHECK(sc2_store_save("default",&new_profile)==0);
    sc2_select_reload();
    sc2_active_get_versioned(&active,&first);
    sc2_bind_eval(&bs,&active,first,0,0,0,70);
    sc2_bind_eval(&bs,&active,first,1u<<IN_A,0,0,80);
    CHECK(sc2_bind_eval(&bs,&active,first,0,0,0,90)==SCE_PAD_BUTTON_CIRCLE);
    /* One failed ID lookup for the same app is not a game boundary. */
    title_error=1;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&after);
    CHECK(after==first);
    title_error=0;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&after);
    CHECK(after==first && sc2_bind_eval(&bs,&active,after,0,0,0,95)==latched);
    /* A relaunch can replace the app between polls without changing the title. */
    running_app=4;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&after);
    CHECK(after!=first);
    CHECK(sc2_bind_eval(&bs,&active,after,0,0,0,96)==0 && bs.neutral_report);
    CHECK(sc2_bind_eval(&bs,&active,after,0,0,0,97)==0 && !bs.neutral_report);
    first=after;
    sc2_profile_test_poll();
    sc2_select_reload();
    sc2_active_get_versioned(&active,&after);
    CHECK(first==after);
    running_app=0;
    sc2_profile_test_poll();
    running_app=2;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&after);
    CHECK(first!=after);
    CHECK(sc2_bind_eval(&bs,&active,after,0,0,0,100)==0 && bs.neutral_report);
    CHECK(sc2_bind_eval(&bs,&active,after,0,0,0,110)==0);
    first=after;
    title_error=1;
    sc2_profile_test_poll();
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&after);
    CHECK(first!=after); /* no indefinite stale title */
    title_error=0;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&first);
    running_app=3; title_error=1;
    sc2_profile_test_poll();
    sc2_active_get_versioned(&active,&after);
    CHECK(first!=after); /* app change is conclusive even without its ID */
    /* A damaged locked file can recover without changing the preference. */
    sc2_notify_fn=capture_notice;
    sc2_select_override("old");
    FILE *broken=fopen(SC2_DIR "/old.ini","w");
    CHECK(broken && fputs("name=partial",broken)>=0 && !fclose(broken));
    sc2_select_reload();
    sc2_select_status(title,selected,override_id);
    CHECK(!strcmp(selected,"default") && !strcmp(override_id,"old"));
    char applied[48];
    CHECK(sc2_select_snapshot(title,selected,override_id,applied,sizeof(applied))==1);
    CHECK(!strcmp(applied,new_profile.name));
    CHECK(strstr(notice,"unavailable") && !strstr(notice,"profile locked"));
    CHECK(!sc2_store_save("old",&old_profile));
    sc2_select_reload();
    sc2_select_status(title,selected,override_id);
    CHECK(!strcmp(selected,"old") && !strcmp(override_id,"old") && strstr(notice,"profile locked"));
    CHECK(!sc2_select_snapshot(title,selected,override_id,applied,sizeof(applied)));
    CHECK(!strcmp(applied,old_profile.name));
    sc2_notify_fn=NULL;

    /* No parent for the relative test store at startup. Restore storage
     * and save a game profile without starting the watcher a second time. */
    sc2_select_override("");
    char sandbox[]="build/start-XXXXXX";
    CHECK(mkdtemp(sandbox) && !chdir(sandbox));
    running_app=7; title_error=0;
    sc2_select_start();
    CHECK(!mkdir("build",0700));
    CHECK(sc2_store_recover_default(1)==SC2_DEFAULT_CREATED);
    CHECK(!sc2_store_save("PPSA00007",&new_profile));
    sc2_select_reload();
    for(unsigned i=0;i<150;++i) {
        sc2_select_status(title,selected,override_id);
        if(!strcmp(selected,"PPSA00007")) break;
        runtime_sleep_ms(20);
    }
    runtime_request_stop();
    CHECK(!sc2_select_stop());
    CHECK(!strcmp(title,"PPSA00007") && !strcmp(selected,title) && !override_id[0]);
    sc2_active_get(&active);
    CHECK(!strcmp(active.name,new_profile.name));
    CHECK(!sc2_store_delete("PPSA00007") && !unlink(SC2_DIR "/default.ini"));
    CHECK(!rmdir(SC2_DIR) && !rmdir("build") && !chdir("../..") && !rmdir(sandbox));
    printf("Steam profile selection concurrency: %d checks passed\n", checks);
    return 0;
}
