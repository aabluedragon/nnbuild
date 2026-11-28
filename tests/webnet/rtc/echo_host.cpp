// A stand-in for the game, to test webnet_rtc.cpp against a real browser.
//
//   echo_host <udp port> [--record <file>] [--plain]
//
// Opens the UDP port, hands every datagram to webnet_rtc::input(), and sends
// each game datagram that comes out of it straight back to its sender. A
// datagram that starts with "NNB-BURST <count> <size>" is answered with that
// many datagrams of that size instead, sent in one go (see burst()). Everything
// the transport logs goes to standard output.
//
//   --record  writes every UDP datagram received to a file, one line each: the
//             clock (as in the log), the sender's port, and the datagram in
//             hex (nothing, for an empty one). fuzz.py replays them.
//   --plain   (test builds only) SCTP without DTLS around it, for sctp_check.py

#include "webnet.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#ifdef _WIN32
# include <winsock2.h>
# include <ws2tcpip.h>
# include <windows.h>
typedef int socklen_t;
#else
# include <arpa/inet.h>
# include <netinet/in.h>
# include <poll.h>
# include <sys/socket.h>
# include <time.h>
# include <unistd.h>
typedef int SOCKET;
#endif

#ifdef WEBNET_RTC_TEST_HOOKS
namespace webnet_rtc { void test_plain_sctp(bool on); }
#endif

namespace
{

SOCKET udp;
FILE *record;
volatile sig_atomic_t stop;

struct datagram_t
{
    sockaddr_in6 from;
    std::string data;
};
std::vector<datagram_t> inbox;   // what the transport handed over during the current input()

unsigned long udpIn, udpOut, udpNotOurs, gameIn, gameOut;

uint64_t clock_ms(void)
{
#ifdef _WIN32
    return GetTickCount();
#else
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
#endif
}

void io_udp_send(const sockaddr_in6 *to, const void *data, size_t size)
{
    ++udpOut;
    sendto(udp, (const char *)data, (int)size, 0, (const sockaddr *)to, sizeof(*to));
}

// Kept for after input() returns, as the game's own inbox does.
void io_deliver(const sockaddr_in6 *from, const void *data, size_t size)
{
    ++gameIn;
    inbox.push_back({ *from, std::string((const char *)data, size) });
}

void io_closed(const sockaddr_in6 *peer)
{
    printf("[%8llu] closed: port %u\n", (unsigned long long)clock_ms(), ntohs(peer->sin6_port));
    fflush(stdout);
}

void io_log(int level, const char *text)
{
    static const char *const names[] = { "info", "warning", "error" };
    printf("[%8llu] %s: %s\n", (unsigned long long)clock_ms(), names[level < 0 || level > 2 ? 2 : level], text);
    fflush(stdout);
}

// Sends `count` datagrams of `size` bytes as fast as the loop goes. Each starts
// with 'B', its number and the count; the rest is a pattern the page checks.
void burst(const sockaddr_in6 &to, unsigned count, unsigned size)
{
    unsigned char out[WEBNET_MAX_DATAGRAM];
    if (size < 9 || size > sizeof(out) || count > 100000)
        return;

    unsigned sent = 0;
    for (unsigned i = 0; i < count; ++i)
    {
        out[0] = 'B';
        out[1] = (unsigned char)(i >> 24), out[2] = (unsigned char)(i >> 16), out[3] = (unsigned char)(i >> 8), out[4] = (unsigned char)i;
        out[5] = (unsigned char)(count >> 24), out[6] = (unsigned char)(count >> 16), out[7] = (unsigned char)(count >> 8), out[8] = (unsigned char)count;
        for (unsigned k = 9; k < size; ++k)
            out[k] = (unsigned char)(i * 31 + k * 7);
        if (webnet_rtc::send(&to, out, size, clock_ms()))
            ++sent, ++gameOut;
    }
    printf("[%8llu] burst: %u datagrams of %u bytes handed to the transport\n", (unsigned long long)clock_ms(), sent, size);
    fflush(stdout);
}

void answer(const datagram_t &d)
{
    unsigned count, size;
    if (d.data.size() < 64 && sscanf(d.data.c_str(), "NNB-BURST %u %u", &count, &size) == 2)
        burst(d.from, count, size);
    else if (webnet_rtc::send(&d.from, d.data.data(), d.data.size(), clock_ms()))
        ++gameOut;
}

void on_signal(int)
{
    stop = 1;
}

} // namespace

int main(int argc, char **argv)
{
    int port = 0;
    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--record") && i + 1 < argc)
            record = fopen(argv[++i], "w");
#ifdef WEBNET_RTC_TEST_HOOKS
        else if (!strcmp(argv[i], "--plain"))
            webnet_rtc::test_plain_sctp(true);
#endif
        else
            port = atoi(argv[i]);
    }
    if (port <= 0)
    {
        fprintf(stderr, "usage: echo_host <udp port> [--record <file>] [--plain]\n");
        return 2;
    }

#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

    // One socket for IPv4 and IPv6, as the game has: IPv4 senders show up as
    // ::ffff:a.b.c.d.
    udp = socket(AF_INET6, SOCK_DGRAM, 0);
    int off = 0, big = 1 << 20;
    setsockopt(udp, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&off, sizeof(off));
    setsockopt(udp, SOL_SOCKET, SO_RCVBUF, (const char *)&big, sizeof(big));
    sockaddr_in6 local;
    memset(&local, 0, sizeof(local));
    local.sin6_family = AF_INET6;
    local.sin6_port = htons((unsigned short)port);
    if (bind(udp, (const sockaddr *)&local, sizeof(local)) != 0)
    {
        fprintf(stderr, "cannot bind UDP port %d\n", port);
        return 1;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    webnet_host_io const io = { io_udp_send, io_deliver, io_closed, io_log };
    webnet_rtc::init(io);
    printf("[%8llu] echo host on UDP port %d\n", (unsigned long long)clock_ms(), port);
    fflush(stdout);

    static char buffer[65536];
    uint64_t lastTick = 0;
    while (!stop)
    {
        // Wait up to 5 ms for a datagram, then take all that are there.
#ifdef _WIN32
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(udp, &readable);
        timeval wait = { 0, 5000 };
        bool const any = select(0, &readable, nullptr, nullptr, &wait) > 0;
#else
        pollfd wait = { udp, POLLIN, 0 };
        bool const any = poll(&wait, 1, 5) > 0;
#endif
        for (int n = 0; any && n < 1000; ++n)
        {
            sockaddr_in6 from;
            socklen_t fromSize = sizeof(from);
#ifdef _WIN32
            u_long available = 0;
            if (ioctlsocket(udp, FIONREAD, &available) != 0 || available == 0)
                break;
            int const size = recvfrom(udp, buffer, sizeof(buffer), 0, (sockaddr *)&from, &fromSize);
#else
            int const size = (int)recvfrom(udp, buffer, sizeof(buffer), MSG_DONTWAIT, (sockaddr *)&from, &fromSize);
#endif
            if (size < 0)
                break;

            ++udpIn;
            if (record)
            {
                fprintf(record, "%llu %u ", (unsigned long long)clock_ms(), ntohs(from.sin6_port));
                for (int i = 0; i < size; ++i)
                    fprintf(record, "%02x", (unsigned char)buffer[i]);
                fputc('\n', record);
            }

            if (!webnet_rtc::input(&from, buffer, (size_t)size, clock_ms()))
                ++udpNotOurs;
            for (size_t i = 0; i < inbox.size(); ++i)
                answer(inbox[i]);
            inbox.clear();
        }

        uint64_t const now = clock_ms();
        if (now != lastTick)
        {
            lastTick = now;
            webnet_rtc::tick(now);
        }
    }

    webnet_rtc::shutdown();
    if (record)
        fclose(record);
    printf("[%8llu] stopped: %lu UDP datagrams in (%lu not ours), %lu out; %lu game datagrams in, %lu out\n",
           (unsigned long long)clock_ms(), udpIn, udpNotOurs, udpOut, gameIn, gameOut);
    return 0;
}
