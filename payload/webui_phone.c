#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "webui_phone.h"
#include "webui_peer_policy.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define PHONE_SESSION_MS (60u * 60u * 1000u)

static pthread_mutex_t phone_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int listener;
    uint64_t generation;
    uint64_t started;
    unsigned code_id, port;
    uint32_t address, mask, paired_peer;
    char host[22];
    char token[WEBUI_TOKEN_HEX_LENGTH + 1];
    webui_pairing_t pairing;
} phone = {.listener = -1};

static int private_ipv4(uint32_t address) {
    unsigned first = ntohl(address) >> 24;
    return webui_peer_ipv4_is_lan(address) && first != 127;
}

static int usable_subnet(uint32_t address, uint32_t mask) {
    uint32_t inverse = ~ntohl(mask);
    uint32_t host = ntohl(address) & inverse;
    return private_ipv4(address) && mask && inverse > 1 &&
           (inverse & (inverse + 1)) == 0 && host && host != inverse;
}

static void stop_locked(void) {
    if (phone.listener < 0) return;
    shutdown(phone.listener, SHUT_RDWR);
    close(phone.listener);
    phone.listener = -1;
    ++phone.generation;
    webui_pairing_destroy(&phone.pairing);
    memset(phone.token, 0, sizeof(phone.token));
    phone.paired_peer = 0;
}

static int active_locked(uint64_t now) {
    /* Another thread can open a session after the caller sampled the clock.
     * An older observation must never close that newer session. */
    if (phone.listener >= 0 && now < phone.started) return 0;
    if (phone.listener >= 0 && now - phone.started >= PHONE_SESSION_MS) stop_locked();
    return phone.listener >= 0;
}

static int eligible_address(const struct ifaddrs *it) {
    if (!(it->ifa_flags & IFF_UP) || (it->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT)) ||
        !it->ifa_addr || !it->ifa_netmask || it->ifa_addr->sa_family != AF_INET ||
        it->ifa_netmask->sa_family != AF_INET) return 0;
    const struct sockaddr_in *ip = (const struct sockaddr_in *)it->ifa_addr;
    const struct sockaddr_in *net = (const struct sockaddr_in *)it->ifa_netmask;
    return usable_subnet(ip->sin_addr.s_addr, net->sin_addr.s_addr);
}

static int bind_private_locked(unsigned port) {
    struct ifaddrs *interfaces = NULL;
    if (!port || port > 65535 || getifaddrs(&interfaces) != 0) return -1;
    /* The order of getifaddrs is not a network preference. Revalidate
     * the live address and refresh its mask before trying alternatives. */
    if (phone.listener >= 0 && phone.port == port) {
        for (const struct ifaddrs *it = interfaces; it; it = it->ifa_next) {
            if (!eligible_address(it)) continue;
            const struct sockaddr_in *ip = (const struct sockaddr_in *)it->ifa_addr;
            if (ip->sin_addr.s_addr != phone.address) continue;
            phone.mask = ((const struct sockaddr_in *)it->ifa_netmask)->sin_addr.s_addr;
            freeifaddrs(interfaces);
            return phone.listener;
        }
    }
    int listener = -1;
    for (const struct ifaddrs *it = interfaces; it; it = it->ifa_next) {
        if (!eligible_address(it)) continue;
        const struct sockaddr_in *ip = (const struct sockaddr_in *)it->ifa_addr;
        const struct sockaddr_in *net = (const struct sockaddr_in *)it->ifa_netmask;
        char literal[INET_ADDRSTRLEN];
        if (!inet_ntop(AF_INET, &ip->sin_addr, literal, sizeof(literal))) continue;
        struct sockaddr_in bind_to = *ip;
        bind_to.sin_port = htons((uint16_t)port);
        int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
        if (fd < 0) continue;
        if (fd >= FD_SETSIZE || fcntl(fd, F_SETFL, O_NONBLOCK) != 0 ||
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) != 0 ||
            bind(fd, (struct sockaddr *)&bind_to, sizeof(bind_to)) != 0 || listen(fd, 4) != 0) {
            close(fd);
            continue;
        }
        listener = fd;
        phone.address = ip->sin_addr.s_addr;
        phone.mask = net->sin_addr.s_addr;
        snprintf(phone.host, sizeof(phone.host), "%s:%u", literal, port);
        break;
    }
    freeifaddrs(interfaces);
    return listener;
}

int webui_phone_start(unsigned port, uint64_t now, char code[WEBUI_PAIR_CODE_LENGTH + 1],
                      unsigned *code_id) {
    if (!code_id || !code) return -1;
    pthread_mutex_lock(&phone_lock);
    if (!active_locked(now) && phone.listener >= 0) {
        pthread_mutex_unlock(&phone_lock);
        return -1; /* Stale clock sample. */
    }
    /* Every explicit request takes a fresh network snapshot, even if the
     * listener can be reused. A failed refresh retires the old endpoint. */
    int fd = bind_private_locked(port);
    int result = -1;
    if (fd >= 0 && fd == phone.listener) {
        result = webui_pairing_refresh(&phone.pairing, now, code);
        if (result != 0) stop_locked();
    } else {
        stop_locked();
        if (fd >= 0) {
            result = webui_pairing_init(&phone.pairing, now, code);
            if (result == 0) {
                phone.listener = fd;
                ++phone.generation;
            } else close(fd);
        }
    }
    if (result == 0) {
        /* Generation follows the socket duplicated by select(). Its peers
         * are checked against the current mask and new credentials. */
        phone.port = port;
        phone.started = now;
        *code_id = ++phone.code_id;
        phone.paired_peer = 0;
        memset(phone.token, 0, sizeof(phone.token));
    }
    pthread_mutex_unlock(&phone_lock);
    return result;
}

void webui_phone_stop(void) {
    pthread_mutex_lock(&phone_lock);
    stop_locked();
    pthread_mutex_unlock(&phone_lock);
}

void webui_phone_info(uint64_t now, webui_phone_info_t *info) {
    memset(info, 0, sizeof(*info));
    pthread_mutex_lock(&phone_lock);
    if (active_locked(now)) {
        info->enabled = 1;
        info->paired = phone.paired_peer != 0;
        info->code_id = phone.code_id;
        /* All reads, refreshes and redemptions here hold phone_lock.
         * A display query never consumes or extends a pairing attempt. */
        uint64_t age = now - phone.started;
        if (phone.pairing.active && !info->paired && age < WEBUI_PAIR_TTL_MS)
            info->code_ms = WEBUI_PAIR_TTL_MS - (unsigned)age;
        memcpy(info->host, phone.host, sizeof(info->host));
    }
    pthread_mutex_unlock(&phone_lock);
}

int webui_phone_listener(uint64_t now, uint64_t *generation) {
    pthread_mutex_lock(&phone_lock);
    int fd = active_locked(now) ? dup(phone.listener) : -1;
    if (fd >= FD_SETSIZE) { close(fd); fd = -1; }
    *generation = phone.generation;
    pthread_mutex_unlock(&phone_lock);
    return fd;
}

static int peer_locked(webui_phone_peer_t peer, uint64_t now) {
    return active_locked(now) && peer.generation == phone.generation &&
           usable_subnet(peer.peer, phone.mask) &&
           (peer.peer & phone.mask) == (phone.address & phone.mask);
}

int webui_phone_peer_allowed(webui_phone_peer_t peer, uint64_t now) {
    pthread_mutex_lock(&phone_lock);
    int ok = peer_locked(peer, now);
    pthread_mutex_unlock(&phone_lock);
    return ok;
}

int webui_phone_host_matches(webui_phone_peer_t peer, const char *host, uint64_t now) {
    pthread_mutex_lock(&phone_lock);
    int ok = peer_locked(peer, now) && !strcmp(host, phone.host);
    pthread_mutex_unlock(&phone_lock);
    return ok;
}

int webui_phone_authorized(webui_phone_peer_t peer, const char *authorization, uint64_t now) {
    pthread_mutex_lock(&phone_lock);
    int ok = peer_locked(peer, now) && phone.paired_peer == peer.peer &&
             webui_auth_matches(authorization, phone.token);
    pthread_mutex_unlock(&phone_lock);
    return ok;
}

int webui_phone_pair(webui_phone_peer_t peer, const char *code, uint64_t now,
                      char token[WEBUI_TOKEN_HEX_LENGTH + 1]) {
    pthread_mutex_lock(&phone_lock);
    int ok = peer_locked(peer, now) && !phone.paired_peer &&
             webui_pairing_redeem(&phone.pairing, code, now) &&
             webui_auth_session_token(phone.token, NULL) == 0;
    if (ok) {
        phone.paired_peer = peer.peer;
        memcpy(token, phone.token, sizeof(phone.token));
    }
    pthread_mutex_unlock(&phone_lock);
    return ok;
}
