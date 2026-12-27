/* Host-only network changes. Synthetic interfaces, sockets bound to loopback. */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include <arpa/inet.h>
#include <assert.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static struct sockaddr_in local, mask, alternate;
static struct ifaddrs entry, other;
static struct ifaddrs *first = &entry;
static int unavailable, reject_bind, scans, binds;

static int enumerate(struct ifaddrs **out) {
    ++scans;
    if (unavailable) return -1;
    *out = first;
    return 0;
}
static void release_list(struct ifaddrs *list) { assert(list == first); }
static int bind_fixture(int fd, const struct sockaddr *addr, socklen_t len) {
    ++binds;
    assert(len == sizeof(local));
    struct sockaddr_in target;
    memcpy(&target, addr, sizeof(target));
    assert(target.sin_addr.s_addr == local.sin_addr.s_addr || target.sin_addr.s_addr == alternate.sin_addr.s_addr);
    if (reject_bind) return -1;
    target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    target.sin_port = 0;
    return bind(fd, (struct sockaddr *)&target, len);
}
#define getifaddrs enumerate
#define freeifaddrs release_list
#define bind bind_fixture
#include "../payload/webui_phone.c"
#undef getifaddrs
#undef freeifaddrs
#undef bind

int main(void) {
    local.sin_family = mask.sin_family = AF_INET;
    entry.ifa_flags = IFF_UP | IFF_RUNNING;
    entry.ifa_addr = (struct sockaddr *)&local;
    entry.ifa_netmask = (struct sockaddr *)&mask;
    mask.sin_addr.s_addr = inet_addr("255.255.255.0");
    local.sin_addr.s_addr = inet_addr("192.168.3.2");
    char code[WEBUI_PAIR_CODE_LENGTH+1];
    unsigned id;
    webui_phone_info_t info;
    assert(!webui_phone_start(8090,100,code,&id));
    webui_phone_info(100,&info);
    assert(info.enabled && !strcmp(info.host,"192.168.3.2:8090"));
    uint64_t generation;
    int live = webui_phone_listener(100,&generation);
    assert(live >= 0);
    webui_phone_peer_t old = {generation,inet_addr("192.168.3.21")};
    assert(webui_phone_peer_allowed(old,100));

    local.sin_addr.s_addr = inet_addr("10.2.3.4");
    assert(!webui_phone_start(8090,101,code,&id));
    webui_phone_info(101,&info);
    assert(info.enabled && !strcmp(info.host,"10.2.3.4:8090"));
    assert(scans==2 && binds==2 && !webui_phone_peer_allowed(old,101));
    assert(!close(live));
    live = webui_phone_listener(101,&generation);
    assert(live>=0 && generation!=old.generation);
    webui_phone_peer_t peer = {generation,inet_addr("10.2.3.130")};
    assert(webui_phone_peer_allowed(peer,101));

    /* An old clock sample cannot replace the new binding. */
    assert(webui_phone_start(8090,100,code,&id)!=0);
    assert(webui_phone_peer_allowed(peer,102));
    mask.sin_addr.s_addr = inet_addr("255.255.255.128");
    /* Enumeration order changed, but the active address is still valid. */
    alternate=local; alternate.sin_addr.s_addr=inet_addr("192.168.10.5");
    other=entry; other.ifa_addr=(struct sockaddr *)&alternate; other.ifa_next=&entry;
    first=&other;
    assert(!webui_phone_start(8090,103,code,&id));
    first=&entry;
    webui_phone_info(103,&info);
    assert(!strcmp(info.host,"10.2.3.4:8090"));
    assert(scans==3 && binds==2 && !webui_phone_peer_allowed(peer,103));
    assert(!close(live));
    live = webui_phone_listener(103,&peer.generation);
    assert(live>=0 && generation==peer.generation && !close(live));
    assert(!webui_phone_peer_allowed(peer,103));
    peer.peer=inet_addr("10.2.3.5");
    assert(webui_phone_peer_allowed(peer,103));

    unavailable=1;
    assert(webui_phone_start(8090,104,code,&id)!=0);
    webui_phone_info(104,&info);
    assert(!info.enabled && !info.host[0] && !webui_phone_peer_allowed(peer,104));
    unavailable=0;
    assert(!webui_phone_start(8090,105,code,&id));
    entry.ifa_flags=0;
    assert(webui_phone_start(8090,106,code,&id)!=0);
    assert(webui_phone_listener(106,&generation)<0);
    entry.ifa_flags=IFF_UP | IFF_RUNNING;
    assert(!webui_phone_start(8090,107,code,&id));
    local.sin_addr.s_addr=inet_addr("192.168.2.9");
    reject_bind=1;
    assert(webui_phone_start(8090,108,code,&id)!=0);
    assert(webui_phone_listener(108,&generation)<0);
    webui_phone_stop();
    puts("phone address, subnet change, rebind failure and recovery passed");
    return 0;
}
