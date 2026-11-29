/* live_linux.c - AF_PACKET raw-socket capture.
 *
 * The whole implementation is behind __linux__ so the analyzer tool builds on
 * Windows (MinGW) too; there live_capture_available() simply reports false and
 * the CLI tells the user to use a pcap file instead.
 */

/* sigaction/sigemptyset are POSIX, not ISO C. Define the feature macro before
 * live_capture.h (and therefore before any glibc header) so strict -std=c11
 * builds on Linux can see them. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "live_capture.h"

#define LIVE_CAPTURE_BUFFER 2048u

#if defined(__linux__)
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;

static void on_stop_signal(int signo)
{
    (void)signo;
    stop_requested = 1;
}

int live_capture_available(void)
{
    return 1;
}

int live_capture_run(const char *iface, unsigned max_packets,
                     packet_callback callback, void *ctx)
{
    struct sockaddr_ll addr;
    struct sigaction action;
    struct sigaction old_int;
    struct sigaction old_term;
    uint8_t buffer[LIVE_CAPTURE_BUFFER];
    unsigned seen = 0u;
    int fd;
    int result = -1;

    if (callback == NULL) {
        return -1;
    }

    fd = socket(AF_PACKET, SOCK_RAW, htons((uint16_t)ETH_P_ALL));
    if (fd < 0) {
        return -1; /* usually EPERM: CAP_NET_RAW is required */
    }

    memset(&addr, 0, sizeof(addr));
    addr.sll_family = (unsigned short)AF_PACKET;
    addr.sll_protocol = htons((uint16_t)ETH_P_ALL);
    addr.sll_ifindex = iface == NULL ? 0 : (int)if_nametoindex(iface);
    if (iface != NULL && addr.sll_ifindex == 0) {
        (void)close(fd);
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        (void)close(fd);
        return -1;
    }

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_stop_signal;
    (void)sigemptyset(&action.sa_mask);
    stop_requested = 0;
    (void)sigaction(SIGINT, &action, &old_int);
    (void)sigaction(SIGTERM, &action, &old_term);

    for (;;) {
        ssize_t received =
            recvfrom(fd, buffer, sizeof(buffer), 0u, NULL, NULL);
        if (received < 0) {
            if (errno == EINTR && stop_requested == 0) {
                continue;
            }
            break;
        }
        if (received == 0) {
            continue;
        }
        callback(buffer, (size_t)received, ctx);
        ++seen;
        if (stop_requested != 0 ||
            (max_packets != 0u && seen >= max_packets)) {
            result = 0;
            break;
        }
    }

    (void)sigaction(SIGINT, &old_int, NULL);
    (void)sigaction(SIGTERM, &old_term, NULL);
    (void)close(fd);
    return result;
}

#else /* !__linux__ */

int live_capture_available(void)
{
    return 0;
}

int live_capture_run(const char *iface, unsigned max_packets,
                     packet_callback callback, void *ctx)
{
    (void)iface;
    (void)max_packets;
    (void)callback;
    (void)ctx;
    return -1;
}

#endif /* __linux__ */
