#include "usb_helpers.h"
#include "sc2_haptics.h"
#include "sc2_control.h"
#include "sc2_status.h"

#include <time.h>
#include <unistd.h>
#include <stdarg.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;

#define CHECK(expression) do { \
    checks++; \
    if (!(expression)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expression); \
        exit(1); \
    } \
} while (0)

typedef struct {
    int fail_start_once;
    int fail_complete_once;
    int busy_completions;
    int fail_stop_once;
    int start_calls;
    int complete_calls;
    int stop_calls;
    int close_endpoint_calls;
    int uninit_calls;
    int close_fd_calls;
    uint8_t completed[4];
    int completion_count;
    int completion_status;
    struct usb_fs_endpoint *endpoint;
    const void *observed_buffer;
} fake_usb_t;

static fake_usb_t async_fake;
static int fake_start(int fd, void *configuration, void *opaque) {
    fake_usb_t *fake = opaque ? opaque : &async_fake;
    CHECK(fd == 42 && configuration != NULL);
    uint8_t endpoint = ((struct usb_fs_start *)configuration)->ep_index;
    CHECK(endpoint == 1 || endpoint == 2);
    fake->start_calls++;
    if (fake->endpoint && fake->endpoint->ppBuffer) fake->observed_buffer = fake->endpoint->ppBuffer[0];
    if (fake->fail_start_once) {
        fake->fail_start_once = 0;
        errno = EIO;
        return -1;
    }
    return 0;
}

static int fake_complete(int fd, void *configuration,
                         uint8_t *completed_endpoint_index, void *opaque) {
    fake_usb_t *fake = opaque ? opaque : &async_fake;
    CHECK(fd == 42 && configuration != NULL &&
          completed_endpoint_index != NULL);
    fake->complete_calls++;
    if(fake->endpoint)fake->endpoint->aFrames=1;
    if (fake->fail_complete_once) {
        fake->fail_complete_once = 0;
        errno = EIO;
        return -1;
    }
    if (fake->busy_completions > 0) {
        fake->busy_completions--;
        errno = EBUSY;
        return -1;
    }
    uint8_t endpoint = 1;
    if (fake->completion_count < 4)
        endpoint = fake->completed[fake->completion_count++];
    ((struct usb_fs_complete *)configuration)->ep_index = endpoint;
    *completed_endpoint_index = endpoint;
    if (fake->endpoint) fake->endpoint->status = fake->completion_status;
    return 0;
}

static int fake_stop(int fd, uint8_t endpoint, void *opaque) {
    fake_usb_t *fake = opaque ? opaque : &async_fake;
    CHECK(fd == 42 && endpoint == 1);
    fake->stop_calls++;
    if (fake->fail_stop_once) {
        fake->fail_stop_once = 0;
        errno = EIO;
        return -1;
    }
    return 0;
}

static int fake_close_endpoint(int fd, uint8_t endpoint, void *opaque) {
    fake_usb_t *fake = opaque;
    CHECK(fd == 42 && (endpoint == 1 || endpoint == 2));
    fake->close_endpoint_calls++;
    return 0;
}

static int fake_uninit(int fd, void *opaque) {
    fake_usb_t *fake = opaque;
    CHECK(fd == 42);
    fake->uninit_calls++;
    return 0;
}

static int fake_close_fd(int fd, void *opaque) {
    fake_usb_t *fake = opaque;
    CHECK(fd == 42);
    fake->close_fd_calls++;
    return 0;
}

static usb_session_ops_t make_ops(void) {
    usb_session_ops_t ops = {
        .start_transfer = fake_start,
        .complete_transfer = fake_complete,
        .resources = {
            .stop_transfer = fake_stop,
            .close_endpoint = fake_close_endpoint,
            .uninit_fs = fake_uninit,
            .close_fd = fake_close_fd
        }
    };
    return ops;
}

static void init_session(usb_resources_t *resources, int endpoints) {
    usb_resources_init(resources);
    CHECK(usb_resources_adopt_fd(resources, 42) == USB_RESOURCES_OK);
    CHECK(usb_resources_note_fs_init_attempt(resources) == USB_RESOURCES_OK);
    CHECK(usb_resources_note_fs_init_result(resources, 1) == USB_RESOURCES_OK);
    for (int i = 1; i <= endpoints; i++)
        CHECK(usb_resources_note_endpoint_open(resources, (uint8_t)i) ==
              USB_RESOURCES_OK);
}

static unsigned ctrl_count;
static int ctrl_type, ctrl_level, fail_ctrl;
int sc2_test_ioctl(int fd, unsigned long request, ...) {
    CHECK(fd==42 && request==USB_DO_REQUEST);
    va_list args;
    va_start(args,request);
    struct usb_ctl_request *control=va_arg(args,struct usb_ctl_request *);
    va_end(args);
    const uint8_t *bytes=control->ucr_data;
    ctrl_type=control->ucr_request.wValue>>8;
    ctrl_level=bytes[4] | (bytes[5]<<8);
    ctrl_count++;
    if (fail_ctrl) { errno=EIO; return -1; }
    return 0;
}

/* Model real interrupt completions, including the interval after the IN
 * owner sees an OUT completion and before haptics consumes it. */
static void feedback_cases(void) {
    usb_session_ops_t ops=make_ops();
    slot_registry_token_t owner={.generation=7};
    usb_resources_t u;
    struct usb_fs_endpoint eps[2]={0};
    for (int varying=0; varying<=1; varying++) {
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        sc2_status_set_haptic_method(1);
        sc2_haptic_io_t io={0};
        unsigned pulses=0, motors=0;
        for (int i=0;i<32;i++) {
            if (!(i%8)) CHECK(sc2_haptic_tick()==0);
            sc2_haptic_rumble_set(1234+varying*i,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            if (io.pending) {
                if (io.bytes[0]==0x81) pulses++; else motors++;
                eps[1].aFrames=1;
                CHECK(usb_resources_note_transfer_complete(&u,1)==0);
            }
            if (i%8==1) CHECK(pulses==(unsigned)i/8+1);
        }
        CHECK(pulses==4 && motors>0);
        if (!varying) CHECK(motors<28);
        sc2_haptic_session_abandon(owner);
    }
    for (int mode=0;mode<5;mode++) {
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        sc2_status_set_haptic_method(mode>=3?0:1);
        sc2_haptic_io_t io={0};
        async_fake=(fake_usb_t){.endpoint=&eps[1],.completed={1,1,1}};
        sc2_haptic_rumble_set(0x4000,0);
        sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
        CHECK(io.pending==2 && async_fake.start_calls==1);
        if (mode!=1) {
            eps[1].aFrames=1;
            eps[1].status=mode>=3 ? EPIPE : 0;
            CHECK(usb_resources_note_transfer_complete(&u,1)==0);
        }
        if (mode>=2) {
            ctrl_count=0;
            if (mode!=4) sc2_haptic_rumble_set(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            if (mode==4) {
                CHECK(ctrl_count==1 && !io.pending); /* current fallback still works */
            } else {
                CHECK(!ctrl_count && io.pending==2 && !io.bytes[4] && !io.bytes[5]);
            }
        }
        CHECK(sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
        CHECK(!u.active_transfers && !u.completed_transfers);
        if (mode==4) {
            /* Only control accepted the rumble. Stop on that route. */
            CHECK(async_fake.start_calls==1 && ctrl_count==2 && ctrl_type==2 && ctrl_level==0);
        } else {
            CHECK(async_fake.start_calls==2);
            const uint8_t *last=eps[1].ppBuffer[0];
            CHECK(last[0]==0x80 && !last[4] && !last[5] && !last[7] && !last[8]);
        }
        CHECK(!sc2_haptic_session_is_owner(owner));
    }
    /* A pending zero is not success until its completion is consumed.
     * Both failed completion and a retired endpoint must be visible. */
    for (int timeout=0;timeout<=1;timeout++) {
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        sc2_status_set_haptic_method(1);
        sc2_haptic_io_t io={0};
        async_fake=(fake_usb_t){.endpoint=&eps[1],.completed={1,1},.completion_status=EPIPE};
        sc2_haptic_rumble_set(123,0);
        sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
        eps[1].aFrames=1;
        CHECK(usb_resources_note_transfer_complete(&u,1)==0);
        sc2_haptic_rumble_set(0,0);
        sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
        if (timeout) io.deadline=0;
        CHECK(!sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
        CHECK(!sc2_haptic_session_is_owner(owner) && !u.active_transfers);
        if (timeout) CHECK(async_fake.stop_calls==1 && u.retired_transfers==2);
        else CHECK(async_fake.complete_calls==2);
    }
    /* Closing must not try an old pulse on the control interface. */
    init_session(&u,1);
    CHECK(sc2_haptic_session_claim(owner));
    sc2_haptic_io_t io={0};
    async_fake=(fake_usb_t){.endpoint=&eps[1],.completed={1},.completion_status=EPIPE};
    ctrl_count=0;
    CHECK(sc2_haptic_tick()==0);
    sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
    CHECK(sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
    CHECK(!ctrl_count && !u.active_transfers);
}

static void feedback_recovery(void) {
    usb_session_ops_t ops=make_ops();
    slot_registry_token_t owner={.generation=9};
    usb_resources_t u;
    struct usb_fs_endpoint eps[2]={0};
    enum { STREAM, CANCEL, RETRY, WINDOW, SUPERSEDE, SWITCH, BOTH, LIMIT, AUTO_STOP, START_CANCEL };
    for (int scenario=STREAM;scenario<=START_CANCEL;scenario++) {
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        int automatic=scenario==STREAM || scenario==CANCEL || scenario==AUTO_STOP || scenario==START_CANCEL;
        sc2_status_set_haptic_method(automatic ? 0 : 1);
        sc2_haptic_io_t io={0};
        async_fake=(fake_usb_t){.endpoint=&eps[1],.completed={1,1,1,1}};
        ctrl_count=0;
        if (scenario==START_CANCEL)
            async_fake.fail_start_once=async_fake.fail_stop_once=1;
        sc2_haptic_rumble_set(123,0);
        sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
        if (scenario==START_CANCEL) {
            CHECK(u.active_transfers==2 && async_fake.stop_calls==1 && io.restart && !ctrl_count);
            CHECK(!sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
            continue;
        }
        CHECK(io.pending==2);
        if (scenario==CANCEL) {
            /* Failed cancellation must remain visible even after control STOP. */
            io.deadline=0;
            async_fake.fail_stop_once=1;
            CHECK(!sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
            CHECK(u.active_transfers==2 && async_fake.stop_calls==1 && ctrl_count==1 && !ctrl_level);
            sc2_status_snapshot_t status;
            sc2_status_snapshot(&status);
            CHECK(io.stop_required && status.haptic_last_stop==-1 && status.haptic_last_err==0);
            continue;
        }
        eps[1].aFrames=1;
        eps[1].status=scenario==STREAM ? EPIPE : 0;
        CHECK(usb_resources_note_transfer_complete(&u,1)==0);
        if (scenario==STREAM) {
            /* The held OUT failed while a newer level was waiting. */
            for (int level=124;level<=128;level++) {
                sc2_haptic_rumble_set(level,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(!io.pending && ctrl_level==level && ctrl_type==2);
            }
            CHECK(ctrl_count==5 && async_fake.start_calls==1);
            io.probe_out_at=0; /* next fresh demand can test OUT again */
            sc2_haptic_rumble_set(129,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(io.pending==2 && io.bytes[4]==129);
        } else if (scenario==RETRY || scenario==WINDOW || scenario==SUPERSEDE || scenario==LIMIT || scenario==AUTO_STOP) {
            sc2_haptic_rumble_set(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(io.pending && io.stopping);
            eps[1].aFrames=1;
            eps[1].status=EPIPE;
            CHECK(usb_resources_note_transfer_complete(&u,1)==0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(!io.pending && io.stop_required);
            if (scenario==SUPERSEDE) sc2_haptic_rumble_set(222,0);
            if (scenario==AUTO_STOP) CHECK(ctrl_count==1 && !ctrl_level);
            CHECK(io.retry_stop_at>0);
            io.retry_stop_at=0; /* advance the deadline without sleeping */
            if (scenario==WINDOW) {
                /* A late service tick may not start a fresh retry round. */
                CHECK(io.retry_stop_until>0);
                io.retry_stop_until=0;
                CHECK(sc2_haptic_tick()==0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.stop_required && io.pending && io.bytes[0]==0x81);
                CHECK(sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
                continue;
            }
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(io.pending && io.stopping==(scenario!=SUPERSEDE));
            CHECK(io.bytes[4]==(scenario==SUPERSEDE ? 222 : 0));
            if (scenario==LIMIT) {
                for (int i=0;i<8;i++) {
                    if (io.pending) {
                        eps[1].aFrames=1;
                        eps[1].status=EPIPE;
                        CHECK(usb_resources_note_transfer_complete(&u,1)==0);
                    }
                    io.retry_stop_at=0;
                    sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                }
                CHECK(io.stop_required && !io.pending && async_fake.start_calls==4);
            }
        } else {
            /* Changing the setting cannot redirect a previously owed stop.
             * If both routes actually delivered, both need acknowledgement. */
            sc2_status_set_haptic_method(3);
            if (scenario==BOTH) {
                sc2_haptic_rumble_set(255,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(ctrl_count==1 && ctrl_type==3 && ctrl_level==255);
            }
        }
        CHECK(usb_resources_note_endpoint_open(&u,0)==0);
        CHECK(usb_resources_note_transfer_start(&u,0)==0);
        CHECK(sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
        CHECK(u.active_transfers==1);
        if (scenario==STREAM) CHECK(ctrl_count==6 && !ctrl_level && ctrl_type==2);
        if (scenario==SWITCH || scenario==BOTH) {
            CHECK(async_fake.start_calls==2 && !io.bytes[4] && !io.bytes[5]);
            CHECK(scenario==SWITCH ? ctrl_count==0 : ctrl_count==2 && !ctrl_level && ctrl_type==3);
        }
    }
}

static void mark_out(usb_resources_t *u, struct usb_fs_endpoint *eps, int status) {
    eps[1].aFrames=1;
    eps[1].status=status;
    CHECK(usb_resources_note_transfer_complete(u,1)==0);
}

static int64_t test_ms=1000;
int sc2_test_clock(clockid_t id, struct timespec *ts) {
    (void)id;
    ts->tv_sec=test_ms/1000;
    ts->tv_nsec=(test_ms%1000)*1000000;
    return 0;
}

static void feedback_boundaries(void) {
    usb_session_ops_t ops=make_ops();
    slot_registry_token_t owner={.generation=85};
    enum { LOG_STOP, CROSS, DEFER, SAME, WAIT, CANCEL, STALE, PAUSE, EXPLICIT };
    for (int scenario=LOG_STOP;scenario<=EXPLICIT;scenario++) {
        usb_resources_t u;
        struct usb_fs_endpoint eps[2]={0};
        sc2_haptic_io_t io={0};
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        async_fake=(fake_usb_t){.endpoint=&eps[1]};
        ctrl_count=fail_ctrl=0;
        sc2_status_set_haptic_method(scenario>=WAIT?2:0);
        sc2_haptic_rumble_set(123,0);
        sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
        if (scenario==LOG_STOP) {
            mark_out(&u,eps,0);
            async_fake.fail_start_once=1;
            sc2_haptic_rumble_set(0,0);
            FILE *capture=tmpfile();
            int original=dup(STDERR_FILENO);
            CHECK(capture && original>=0 && dup2(fileno(capture),STDERR_FILENO)>=0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            fflush(stderr);
            CHECK(dup2(original,STDERR_FILENO)>=0);
            close(original);
            rewind(capture);
            char line[256];
            CHECK(fgets(line,sizeof(line),capture));
            fclose(capture);
            CHECK(ctrl_count==1 && !ctrl_level && io.result==-EIO);
            CHECK(strstr(line,"via 2") && strstr(line,"transfer 0") && strstr(line,"overall -"));
        } else if (scenario==CROSS || scenario==DEFER || scenario==SAME) {
            mark_out(&u,eps,EPIPE);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(ctrl_level==123);
            test_ms+=scenario==CROSS?200:199;
            sc2_haptic_rumble_set(0,0);
            if (scenario!=SAME) CHECK(!sc2_haptic_tick());
            sc2_haptic_rumble_set(3000,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            if (scenario==DEFER) {
                /* A click at 199 ms defers the level past the OUT reprobe. */
                CHECK(ctrl_level==123 && io.pending && io.bytes[0]==0x81);
                mark_out(&u,eps,0);
                test_ms+=4;
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(!ctrl_level && !io.stop_routes && !io.pending);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.pending && (io.bytes[4] | io.bytes[5]<<8)==3000);
                mark_out(&u,eps,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.stop_routes==(1u<<1));
            } else if (scenario==CROSS) {
                CHECK(!ctrl_level && !io.stop_routes && io.pending && io.bytes[0]==0x81);
                mark_out(&u,eps,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.pending && (io.bytes[4] | io.bytes[5]<<8)==3000);
            } else CHECK(ctrl_level==3000 && ctrl_count==2);
        } else if (scenario==PAUSE || scenario==EXPLICIT) {
            CHECK(ctrl_level==123);
            sc2_haptic_game_rumble(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(!ctrl_level);
            sc2_haptic_game_rumble(123,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(sc2_pause_exchange(1)==0);
            sc2_haptic_rumble_set(0,0);
            CHECK(!sc2_haptic_rumble_for(0x8000,0x8000,450));
            /* Game read started before pause and completed after the cue. */
            sc2_haptic_game_rumble(0x2000,0);
            sc2_haptic_game_rumble(0,0);
            if (scenario==EXPLICIT) sc2_haptic_rumble_set(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(ctrl_level==(scenario==PAUSE?0x8000:0));
            test_ms+=50;
            sc2_haptic_game_rumble(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(ctrl_level==(scenario==PAUSE?0x8000:0));
            test_ms+=400;
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(!ctrl_level);
            CHECK(sc2_pause_exchange(0)==1);
        } else {
            fail_ctrl=1;
            sc2_haptic_rumble_set(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            sc2_status_set_haptic_method(1);
            CHECK(!sc2_haptic_rumble_for(0x8000,0,120));
            int first=-1,last=-1,zero=-1;
            for (int ms=16;ms<=288;ms+=16) {
                test_ms+=16;
                if (scenario==CANCEL && ms==48) sc2_haptic_rumble_set(0,0);
                if (scenario==STALE && ms<224) continue;
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                if (!io.pending) continue;
                if (io.stopping) zero=ms;
                else {
                    CHECK(io.bytes[5]==0x80);
                    if (first<0) first=ms;
                    last=ms;
                }
                mark_out(&u,eps,0);
            }
            /* At 272 ms the first zero goes to control, then OUT. */
            if (scenario==WAIT) CHECK(first==144 && last==208 && zero==288);
            else CHECK(first<0);
        }
        sc2_haptic_session_abandon(owner);
        async_fake=(fake_usb_t){0}; /* Drop borrowed endpoint and frame pointers. */
    }
    fail_ctrl=0;
}

static void feedback_edges(void) {
    usb_session_ops_t ops=make_ops();
    slot_registry_token_t owner={.generation=10};
    enum { SHORT, PULSE, REVERSE, ROUND, MIXED, EXHAUST };
    for (int scenario=SHORT;scenario<=EXHAUST;scenario++) {
        usb_resources_t u;
        struct usb_fs_endpoint eps[2]={0};
        sc2_haptic_io_t io={0};
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        async_fake=(fake_usb_t){.endpoint=&eps[1],.completed={1,1,1,1}};
        ctrl_count=fail_ctrl=0;
        if (scenario==SHORT) {
            sc2_status_set_haptic_method(0);
            sc2_haptic_rumble_set(123,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            mark_out(&u,eps,EPIPE);
            fail_ctrl=1;
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(!io.pending && ctrl_count==1 && io.result!=0);
            CHECK(sc2_haptic_rumble_for(0x8000,0,120)==0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(io.pending && io.bytes[5]==0x80 && ctrl_count==1);
            CHECK(sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
            continue;
        }
        /* Establish two or three confirmed destinations, in either order. */
        int routes[]={2,3,1};
        if (scenario==REVERSE) { routes[0]=1; routes[2]=2; }
        int three=scenario==ROUND || scenario==EXHAUST;
        for (int i=0;i<3;i++) {
            if (i==1 && !three) continue;
            sc2_status_set_haptic_method(routes[i]);
            sc2_haptic_rumble_set(100+i,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            if (routes[i]==1) mark_out(&u,eps,0);
        }
        ctrl_count=0;
        if (scenario==MIXED) {
            fail_ctrl=1;
            CHECK(!sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
            sc2_status_snapshot_t snapshot;
            sc2_status_snapshot(&snapshot);
            CHECK(snapshot.haptic_last_err==0 && snapshot.haptic_last_via==1);
            CHECK(snapshot.haptic_last_stop==-1);
            continue;
        }
        CHECK(sc2_haptic_tick()==0);
        sc2_haptic_rumble_set(0,0);
        sc2_status_set_haptic_method(1);
        int rounds=scenario==EXHAUST ? 3 : three ? 2 : 1;
        for (int round=0;round<rounds;round++) {
            fail_ctrl=scenario==EXHAUST || (three && !round);
            io.retry_stop_at=0;
            ctrl_count=0;
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(ctrl_count==1 && ctrl_type==2 && !ctrl_level && !io.pending);
            if (three) {
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(ctrl_count==2 && ctrl_type==3 && !ctrl_level && !io.pending);
            }
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(io.pending && io.stopping && io.bytes[0]==0x80);
            mark_out(&u,eps,fail_ctrl ? EPIPE : 0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            if (round+1<rounds) CHECK(!io.pending && io.stop_required);
        }
        CHECK(io.pending && io.bytes[0]==0x81 && !io.motor);
        CHECK(!!io.stop_required==(scenario==EXHAUST));
        fail_ctrl=0;
        CHECK(sc2_haptic_session_release(&io,owner,&u,&ops,eps,1,0,0));
        sc2_status_snapshot_t snapshot;
        sc2_status_snapshot(&snapshot);
        CHECK(snapshot.haptic_last_stop==1);
    }
    fail_ctrl=0;
    /* Losing the transport before cleanup cannot preserve a previous
     * session's confirmed stop, or invent an extra USB transfer. */
    sc2_status_snapshot_t before,after;
    sc2_status_snapshot(&before);
    CHECK(sc2_haptic_session_claim(owner));
    sc2_haptic_rumble_set(33,0);
    CHECK(!sc2_haptic_session_release(&(sc2_haptic_io_t){0},owner,NULL,NULL,NULL,0,0,0));
    sc2_status_snapshot(&after);
    CHECK(after.haptic_last_stop==-1 && after.haptic_sent==before.haptic_sent &&
          after.haptic_failed==before.haptic_failed);
}

static void feedback_interleave(void) {
    usb_session_ops_t ops=make_ops();
    slot_registry_token_t owner={.generation=77};
    for (int scenario=0;scenario<3;scenario++) {
        usb_resources_t u;
        struct usb_fs_endpoint eps[2]={0};
        sc2_haptic_io_t io={0};
        init_session(&u,1);
        CHECK(sc2_haptic_session_claim(owner));
        async_fake=(fake_usb_t){.endpoint=&eps[1],.completed={1,1,1,1}};
        ctrl_count=fail_ctrl=0;
        sc2_status_set_haptic_method(0);
        if (scenario==2) {
            /* Changing levels must not bypass repeated dual-failure backoff. */
            fail_ctrl=1;
            for (int i=0;i<30;i++) {
                sc2_haptic_rumble_set(1000+i,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                if (io.pending) mark_out(&u,eps,EPIPE);
                if (i==3) {
                    CHECK(io.dual_failures==2 && io.retry_motor_at>0);
                    io.retry_motor_at=INT64_MAX; /* freeze between probes */
                }
            }
            CHECK(async_fake.start_calls==2 && ctrl_count==2);
            for (int retry=3;retry<=5;retry++) {
                io.retry_motor_at=0;
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.pending && (io.bytes[4] | io.bytes[5]<<8)==1029);
                mark_out(&u,eps,EPIPE);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.dual_failures==(retry<4 ? 3u : 4u) && io.retry_motor_at>0);
                sc2_haptic_rumble_set(1028,0);
                sc2_haptic_rumble_set(1029,0);
            }
            fail_ctrl=0;
            sc2_haptic_rumble_set(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            CHECK(io.pending && io.stopping);
        } else {
            sc2_haptic_rumble_set(123,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            mark_out(&u,eps,0);
            if (!scenario) {
                sc2_haptic_rumble_set(124,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                mark_out(&u,eps,EPIPE);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(ctrl_level==124 && !sc2_haptic_tick());
            }
            sc2_status_snapshot_t before,after;
            sc2_status_snapshot(&before);
            sc2_haptic_rumble_set(0,0);
            sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
            if (!scenario) {
                CHECK(!io.pending && !ctrl_level && ctrl_count==2);
                sc2_haptic_rumble_set(3000,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.pending && io.stopping && io.bytes[0]==0x80);
                mark_out(&u,eps,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(io.pending && io.bytes[0]==0x81);
                mark_out(&u,eps,0);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                CHECK(ctrl_level==3000);
            } else {
                CHECK(io.pending && io.stopping);
                mark_out(&u,eps,EPIPE);
                sc2_haptic_service(&io,owner,&u,&ops,eps,1,0,0);
                sc2_status_snapshot(&after);
                CHECK(io.stop_required && after.haptic_last_stop==-1);
                CHECK(after.haptic_last_via==2 && after.haptic_last_err==0);
                CHECK(after.haptic_failed==before.haptic_failed+1 && after.haptic_sent==before.haptic_sent+2);
            }
        }
        sc2_haptic_session_abandon(owner);
    }
}

int main(void) {
    usb_resources_t resources;
    usb_session_ops_t ops = make_ops();
    struct usb_fs_endpoint endpoints[3] = {0};
    const uint8_t report[] = {0x80, 1, 2, 3};
    fake_usb_t fake = {0};
    init_session(&resources, 2);
    fake.endpoint = &endpoints[1];
    /* OUT does not call COMPLETE. The input owner consumes IN immediately,
     * then preserves the eventual OUT completion until its owner takes it. */
    CHECK(usb_begin_out(&resources,&ops,&endpoints[1],1,report,sizeof(report),"async",&fake)==0);
    CHECK(fake.complete_calls==0 && resources.active_transfers==2);
    CHECK(usb_resources_note_endpoint_open(&resources,0)==0);
    CHECK(usb_resources_note_transfer_start(&resources,0)==0);
    struct usb_fs_complete packet={0};
    uint8_t which=0;
    fake.completed[0]=0;
    fake.completed[1]=1;
    CHECK(usb_session_complete_transfer(&resources,&ops,0,&packet,&which,&fake)==USB_SESSION_OK);
    CHECK(which==0 && resources.active_transfers==2);
    CHECK(usb_resources_note_transfer_start(&resources,0)==0);
    CHECK(usb_session_complete_transfer(&resources,&ops,0,&packet,&which,&fake)==USB_SESSION_COMPLETED_OTHER);
    CHECK(which==1 && usb_resources_take_completion(&resources,1)==USB_RESOURCES_OK);
    CHECK(usb_out_result(&resources,&endpoints[1],sizeof(report))==0);
    CHECK(fake.complete_calls==2 && resources.active_transfers==1);
    fake=(fake_usb_t){.endpoint=&endpoints[1]};
    init_session(&resources, 2);
    sc2_haptic_io_t io = {0};
    slot_registry_token_t owner = {.generation=1};
    CHECK(sc2_haptic_session_claim(owner));
    sc2_status_set_haptic_method(4);
    CHECK(sc2_haptic_tick()==0);
    sc2_haptic_service(&io,owner,&resources,&ops,endpoints,1,0,1);
    CHECK(io.pending==6 && async_fake.start_calls==2 && !async_fake.complete_calls);
    CHECK(sc2_haptic_tick()==0);
    sc2_haptic_service(&io,owner,&resources,&ops,endpoints,1,0,1);
    CHECK(io.pending==6 && async_fake.start_calls==2 && !async_fake.complete_calls);
    endpoints[2].aFrames=1;
    CHECK(usb_resources_note_transfer_complete(&resources,2)==0);
    sc2_haptic_service(&io,owner,&resources,&ops,endpoints,1,0,1);
    CHECK(io.pending==2 && !async_fake.complete_calls);
    endpoints[1].aFrames=1;
    CHECK(usb_resources_note_transfer_complete(&resources,1)==0);
    sc2_status_set_haptic_method(1);
    sc2_haptic_service(&io,owner,&resources,&ops,endpoints,1,0,1);
    sc2_status_snapshot_t snapshot;
    sc2_status_snapshot(&snapshot);
    CHECK(snapshot.haptic_sent==1 && snapshot.haptic_last_via==4);
    CHECK(io.pending==2 && async_fake.start_calls==3 && !async_fake.complete_calls);
    io.deadline=0;
    async_fake.fail_stop_once=1;
    sc2_haptic_service(&io,owner,&resources,&ops,endpoints,1,0,1);
    sc2_status_snapshot(&snapshot);
    CHECK(snapshot.haptic_failed==1 && io.restart && resources.active_transfers==2);
    CHECK(!async_fake.complete_calls && async_fake.stop_calls==1);
    sc2_haptic_session_abandon(owner);
    init_session(&resources, 2);
    fake.completed[0] = 2;
    fake.completed[1] = 1;
    fake.completion_count = 0;
    struct usb_fs_start extra_start = {.ep_index = 2};
    CHECK(usb_session_start_transfer(&resources, &ops, 2, &extra_start,
                                     &fake) == 0);
    CHECK(usb_send_out(&resources, &ops, &endpoints[1], 1, report,
                       sizeof(report), "two-endpoint", 0, 3, &fake) == 0);
    CHECK(fake.complete_calls == 2);
    CHECK(resources.active_transfers == 0);
    CHECK(fake.stop_calls == 0);

    fake = (fake_usb_t){ .fail_complete_once = 1, .fail_stop_once = 1, .endpoint = &endpoints[1] };
    init_session(&resources, 1);
    CHECK(usb_send_out(&resources, &ops, &endpoints[1], 1, report,
                       sizeof(report), "stop-retry", 0, 2, &fake) == -EIO);
    CHECK(fake.observed_buffer != report); /* The caller may return immediately. */
    CHECK(resources.active_transfers == (UINT32_C(1) << 1));
    CHECK(fake.start_calls == 1 && fake.stop_calls == 1);
    CHECK(usb_send_out(&resources, &ops, &endpoints[1], 1, report,
                       sizeof(report), "owned-transfer", 0, 2, &fake) == -EBUSY);
    CHECK(fake.start_calls == 1 && fake.stop_calls == 1);
    CHECK(endpoints[1].ppBuffer[0] == fake.observed_buffer);
    CHECK(memcmp(fake.observed_buffer, report, sizeof(report)) == 0);
    CHECK(endpoints[1].pLength[0] == sizeof(report));
    endpoints[1].aFrames = 1;
    CHECK(usb_completed_frame_valid(&endpoints[1], 64));
    endpoints[1].status = EPIPE;
    CHECK(!usb_completed_frame_valid(&endpoints[1], 64));
    endpoints[1].status = 0; endpoints[1].aFrames = 0;
    CHECK(!usb_completed_frame_valid(&endpoints[1], 64));
    endpoints[1].aFrames = 1; endpoints[1].pLength[0] = 65;
    CHECK(!usb_completed_frame_valid(&endpoints[1], 64));
    CHECK(usb_session_cleanup(&resources, &ops, &fake) == 0);
    CHECK(fake.stop_calls == 2 && resources.fd == -1);

    fake = (fake_usb_t){ .fail_start_once = 1, .endpoint = &endpoints[1] };
    init_session(&resources, 1);
    CHECK(usb_send_out(&resources, &ops, &endpoints[1], 1, report,
                       sizeof(report), "start-stop", 0, 2, &fake) == -EIO);
    CHECK(resources.active_transfers == 0 && fake.stop_calls == 1);
    CHECK(usb_session_cleanup(&resources, &ops, &fake) == 0);

    fake = (fake_usb_t){ .endpoint=&endpoints[1], .completed={1}, .completion_status=INT_MAX };
    init_session(&resources,1);
    CHECK(usb_send_out(&resources,&ops,&endpoints[1],1,report,
                       sizeof(report),"invalid-status",0,2,&fake)==-EPROTO);
    CHECK(resources.protocol_errors==1 && resources.active_transfers==0);
    CHECK(usb_session_cleanup(&resources,&ops,&fake)==0);
    feedback_boundaries();
    feedback_cases();
    feedback_recovery();
    feedback_edges();
    feedback_interleave();
    printf("USB OUT session checks passed (%d checks)\n", checks);
    return 0;
}
