// A stand-in for a game host, for testing the WebTransport transport alone.
//
//     echo_host <udp port> [--capture <file>]
//     echo_host --hashes
//
// It opens a real UDP socket, feeds every datagram to webnet_wt::input(), and
// sends every game datagram that a browser delivers straight back to it. A
// few datagrams are commands instead (they start with "NNB!"):
//
//     NNB!BURST <count> <size>   send that many datagrams of that size at once;
//                                each starts with "BRST" and its number
//     NNB!SIZE <size>            send one datagram of that size, to find the
//                                largest that fits
//     NNB!STATS                  send the counters back as text
//
// A datagram that is too large to send back is answered with "NNB!TOOBIG <size>".
//
// --capture writes every UDP datagram received to a file (two bytes of length,
// then the bytes), for fuzz.py to replay. --hashes prints the SHA-256 hashes
// of the certificates a host shows in the previous, the current and the next
// ten-day window, as a JSON array, and exits; a page needs them to connect.
// It also checks them against the table the web build is given
// (webnet_certs_hashes.inc) and fails when the two disagree.

#include "webnet.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <chrono>

#ifdef _WIN32
# include <winsock2.h>
# include <ws2tcpip.h>
# include <windows.h>
typedef SOCKET socket_t;
typedef int socklen_t_;
#else
# include <arpa/inet.h>
# include <errno.h>
# include <fcntl.h>
# include <netinet/in.h>
# include <poll.h>
# include <sys/socket.h>
# include <unistd.h>
typedef int socket_t;
typedef socklen_t socklen_t_;
#endif

#include "../../../source/build/src/webnet_certs_hashes.inc"

// For SHA-256 only. The header is C and makes a C++ compiler remark on it.
#if defined(__GNUC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wunused-parameter"
# pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "picotls/minicrypto.h"
#if defined(__GNUC__)
# pragma GCC diagnostic pop
#endif

static socket_t udp;
static FILE *capture;
static volatile sig_atomic_t stopping;

static struct
{
    unsigned long long received, taken, refused, sent, delivered, echoed, tooBig, bursts, closed;
} counters;

static uint64_t now_ms(void)
{
#ifdef _WIN32
    return GetTickCount();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
#endif
}

static uint64_t startMs;

static void log_line(int level, const char *text)
{
    static const char *const names[] = { "info", "warning", "error" };
    printf("[%8.3f] %s: %s\n", (double)(now_ms() - startMs) / 1000.0, names[level < 0 || level > 2 ? 2 : level], text);
    fflush(stdout);
}

static void udp_send(const sockaddr_in6 *to, const void *data, size_t size)
{
    // A full socket buffer loses the datagram, as it would for the game.
    if (sendto(udp, (const char *)data, (int)size, 0, (const sockaddr *)to, sizeof(*to)) >= 0)
        ++counters.sent;
}

static void closed(const sockaddr_in6 *)
{
    ++counters.closed;
}

static void deliver(const sockaddr_in6 *from, const void *data, size_t size)
{
    static uint8_t out[2048];
    auto const text = (const char *)data;
    unsigned count, length;
    char command[64];
    uint64_t const now = now_ms();

    ++counters.delivered;

    // Commands are short; copying one makes it a string that sscanf can read.
    size_t const n = size < sizeof(command) - 1 ? size : sizeof(command) - 1;
    memcpy(command, text, n);
    command[n] = 0;

    if (sscanf(command, "NNB!BURST %u %u", &count, &length) == 2 && count <= 100000 && length >= 8 && length <= sizeof(out))
    {
        ++counters.bursts;
        unsigned accepted = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            memcpy(out, "BRST", 4);
            out[4] = (uint8_t)i;
            out[5] = (uint8_t)(i >> 8);
            out[6] = (uint8_t)(i >> 16);
            out[7] = (uint8_t)(i >> 24);
            for (unsigned k = 8; k < length; ++k)
                out[k] = (uint8_t)(i + k);
            accepted += webnet_wt::send(from, out, length, now);
        }
        printf("[%8.3f] burst: %u of %u datagrams of %u bytes accepted, in %llu ms\n", (double)(now - startMs) / 1000.0, accepted,
               count, length, (unsigned long long)(now_ms() - now));
        fflush(stdout);
    }
    else if (sscanf(command, "NNB!SIZE %u", &length) == 1 && length <= sizeof(out))
    {
        for (unsigned k = 0; k < length; ++k)
            out[k] = (uint8_t)(k * 7 + length);
        bool const ok = webnet_wt::send(from, out, length, now);
        int const m = snprintf(command, sizeof(command), "NNB!SIZE-%s %u", ok ? "SENT" : "REFUSED", length);
        webnet_wt::send(from, command, (size_t)m, now);
    }
    else if (!strncmp(command, "NNB!STATS", 9))
    {
        char stats[256];
        int const m = snprintf(stats, sizeof(stats), "NNB!STATS received=%llu taken=%llu sent=%llu delivered=%llu echoed=%llu closed=%llu",
                               counters.received, counters.taken, counters.sent, counters.delivered, counters.echoed,
                               counters.closed);
        webnet_wt::send(from, stats, (size_t)m, now);
    }
    else if (webnet_wt::send(from, data, size, now))
        ++counters.echoed;
    else
    {
        ++counters.tooBig;
        int const m = snprintf(command, sizeof(command), "NNB!TOOBIG %u", (unsigned)size);
        webnet_wt::send(from, command, (size_t)m, now);
    }
}

static void on_signal(int)
{
    stopping = 1;
}

static int print_hashes(void)
{
    long long const now = (long long)time(nullptr);
    uint8_t printed[3][32];
    int count = 0, wrong = 0;

    // The windows before and after today's as well: the page's clock and the host's need not agree.
    printf("[");
    for (int step = -1; step <= 1; ++step)
    {
        long long const when = now + step * (long long)WEBNET_WT_CERT_PERIOD;
        webnet_blob const cert = webnet_cert_wt(when);
        if (cert.size == 0)
            continue;

        uint8_t hash[32];
        ptls_calc_hash(&ptls_minicrypto_sha256, hash, cert.data, cert.size);

        // With the built-in certificates the table must say the same. (With
        // run.sh's throwaway certificate there is one hash for all three windows.)
        long long const window = (when - WEBNET_WT_CERT_BASE) / WEBNET_WT_CERT_PERIOD;
#ifndef WT_TEST_CERTS
        if (when >= WEBNET_WT_CERT_BASE && window < WEBNET_WT_CERT_COUNT && memcmp(hash, webnet_wt_cert_sha256[window], 32))
        {
            fprintf(stderr, "window %lld: the certificate does not have the hash in webnet_certs_hashes.inc\n", window);
            ++wrong;
        }
#else
        (void)window;
#endif

        bool repeated = false;
        for (int i = 0; i < count; ++i)
            repeated |= !memcmp(printed[i], hash, 32);
        if (repeated)
            continue;
        memcpy(printed[count], hash, 32);

        printf("%s\"", count ? ", " : "");
        for (int i = 0; i < 32; ++i)
            printf("%02x", hash[i]);
        printf("\"");
        ++count;
    }
    printf("]\n");
    return wrong ? 1 : 0;
}

int main(int argc, char **argv)
{
    (void)webnet_rtc_cert_sha256;
    (void)webnet_wt_cert_sha256;

    if (argc >= 2 && !strcmp(argv[1], "--hashes"))
        return print_hashes();
    if (argc < 2 || atoi(argv[1]) <= 0)
    {
        fprintf(stderr, "usage: %s <udp port> [--capture <file>]\n       %s --hashes\n", argv[0], argv[0]);
        return 2;
    }
    int const port = atoi(argv[1]);
    if (argc >= 4 && !strcmp(argv[2], "--capture"))
        capture = fopen(argv[3], "wb");

#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

    // One socket for IPv4 and IPv6, as the game has: IPv4 peers show up as ::ffff:a.b.c.d.
    udp = socket(AF_INET6, SOCK_DGRAM, 0);
    int const off = 0;
    setsockopt(udp, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&off, sizeof(off));
    int const bufferSize = 1 << 20;
    setsockopt(udp, SOL_SOCKET, SO_RCVBUF, (const char *)&bufferSize, sizeof(bufferSize));
    setsockopt(udp, SOL_SOCKET, SO_SNDBUF, (const char *)&bufferSize, sizeof(bufferSize));

    sockaddr_in6 local;
    memset(&local, 0, sizeof(local));
    local.sin6_family = AF_INET6;
    local.sin6_port = htons((uint16_t)port);
    if (bind(udp, (const sockaddr *)&local, sizeof(local)) != 0)
    {
        fprintf(stderr, "cannot bind UDP port %d\n", port);
        return 1;
    }

#ifdef _WIN32
    u_long nonBlocking = 1;
    ioctlsocket(udp, FIONBIO, &nonBlocking);
#else
    fcntl(udp, F_SETFL, fcntl(udp, F_GETFL, 0) | O_NONBLOCK);
#endif

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    startMs = now_ms();
    webnet_host_io const io = { udp_send, deliver, closed, log_line };
    webnet_wt::init(io);
    // The time of day, to the millisecond, lets summary.py line this log up
    // with what the pages report. (Whole seconds would be up to a second off.)
    long long const startedAt = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    printf("[%8.3f] listening on UDP port %d, started at %lld\n", 0.0, port, startedAt);
    fflush(stdout);

    while (!stopping)
    {
        // Wait up to 5 ms for a datagram, then take all that are there.
#ifdef _WIN32
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(udp, &readable);
        timeval wait = { 0, 5000 };
        select(0, &readable, nullptr, nullptr, &wait);
#else
        pollfd waiting = { udp, POLLIN, 0 };
        poll(&waiting, 1, 5);
#endif

        for (;;)
        {
            static uint8_t datagram[65536];
            sockaddr_in6 from;
            socklen_t_ fromSize = sizeof(from);
            auto const size = recvfrom(udp, (char *)datagram, sizeof(datagram), 0, (sockaddr *)&from, &fromSize);
            if (size < 0)
                break;

            ++counters.received;
            if (capture && size <= 0xffff)
            {
                uint8_t const head[2] = { (uint8_t)(size >> 8), (uint8_t)size };
                fwrite(head, 1, 2, capture);
                fwrite(datagram, 1, (size_t)size, capture);
            }

            if (webnet_wt::input(&from, datagram, (size_t)size, now_ms()))
                ++counters.taken;
            else
                ++counters.refused;
        }

        webnet_wt::tick(now_ms());
    }

    webnet_wt::shutdown();
    if (capture)
        fclose(capture);
    printf("[%8.3f] stopped: received=%llu taken=%llu refused=%llu sent=%llu delivered=%llu echoed=%llu toobig=%llu bursts=%llu "
           "closed=%llu\n",
           (double)(now_ms() - startMs) / 1000.0, counters.received, counters.taken, counters.refused, counters.sent,
           counters.delivered, counters.echoed, counters.tooBig, counters.bursts, counters.closed);
    return 0;
}
