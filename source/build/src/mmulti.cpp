#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "build.h"
#include "compat.h"
#include "baselayer.h"
#include "renderlayer.h"
#include "mmulti.h"
#include "webnet.h"
#include "webnet_frag.h"

#include <chrono>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <unistd.h>
#include <netinet/in.h>
#ifndef __BEOS__
#include <arpa/inet.h>
#endif
#ifdef __sun
#include <sys/filio.h>
#endif
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netdb.h>
#include <ifaddrs.h>   // NNBuild: local-interface enumeration for order-independent P2P
#define SOCKET int
#define INVALID_HANDLE_VALUE (-1)
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
#define ioctlsocket ioctl
#define LPHOSTENT struct hostent *

#include <sys/time.h>
static int GetTickCount(void)
{
    struct timeval tv;
    int ti;
    if (gettimeofday(&tv,NULL) < 0) return 0;
    // tv is sec.usec, GTC gives msec
    ti = tv.tv_sec * 1000;
    ti += tv.tv_usec / 1000;
    return ti;
}
#endif

#ifdef KSFORBUILD
# include "compat.h"
# include "baselayer.h"
# define printf initprintf
#endif

#ifndef min
#define min(a,b) ((a)<(b)?(a):(b))
#endif

#define MAXPLAYERS 16
// Note that size is restricted by how much is allowed in a UDP packet.
// Larger packets let the reliable sender pack many ordered messages into one
// datagram. That matters for the late-join state snapshot (~270KB): the sender
// only advances past the oldest un-acked message, and a peer acks about once
// per frame, so throughput is (messages-per-packet x frame-rate). At 2048 only
// one ~1KB snapshot chunk fit per packet, capping the transfer near 40 KB/s
// (~7s). Room for several chunks per packet scales that up proportionally.
// This is the size of the buffers (the largest single message, and what is accepted
// when receiving). What is put on the wire is limited by NET_MAX_DATAGRAM below.
#define MAXPAKSIZ 8192
//#define MAXPAKSIZ 576

// The largest datagram dosendpackets() builds from several messages. A datagram
// larger than the path's MTU is cut into IP fragments, and many internet paths
// drop fragments altogether: one measured path lost every datagram above about
// 1400 bytes over IPv4 and IPv6, so a late-join snapshot packed into 8 KB
// datagrams never arrived there ("Timed out joining the game in progress"). 1200
// fits the smallest MTU an IPv6 path may have (1280) with room for the IP and
// UDP headers and for a tunnel's own header. A single message larger than this
// still goes out alone, in one datagram.
#define NET_MAX_DATAGRAM 1200

// A large transfer (snapshot, mod file) needs many datagrams. The first datagram
// of every call is built as before (oldest unacked messages first), which is all
// ordinary gameplay ever sends. The datagrams after it carry messages that were
// never sent yet at once, and repeat messages already sent at most this often,
// instead of putting the whole unacked window on the wire on every call.
#define NET_BULK_RESEND_MS 100


#define PAKRATE 250  //Packet rate/sec limit ... necessary?
int packetrate = PAKRATE;

// Max datagrams a single dosendpackets() call may emit to one peer. Normal
// gameplay has a tiny reliable window that fits in one packet, so this only
// matters for a large streamed payload (snapshot / mod file): it lets the whole
// unacked window go onto the wire each cycle instead of just the front packet,
// which otherwise capped bulk transfers at ~one packet per ack round-trip.
#define NET_MAX_PACKETS_PER_CALL 128
#define SIMMIS 0     //Release:0  Test:100 Packets per 256 missed.
#define SIMLAG 0     //Release:0  Test: 10 Packets to delay receipt
#if (SIMLAG != 0)
static int simlagcnt[MAXPLAYERS];
static char simlagfif[MAXPLAYERS][SIMLAG+1][MAXPAKSIZ+2];
#endif
#if ((SIMMIS != 0) || (SIMLAG != 0))
#pragma message("\n\nWARNING! INTENTIONAL PACKET LOSS SIMULATION IS ENABLED!\nREMEMBER TO CHANGE SIMMIS&SIMLAG to 0 before RELEASE!\n\n")
#endif

// A clock in milliseconds that only goes forward, for the browser transports.
static uint64_t net_clock_ms(void)
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

#ifdef __EMSCRIPTEN__
// ---- The web build ----------------------------------------------------------
// A web page cannot send UDP. The web build is only ever a player, and its one
// connection, to the host, is made and held by the page (platform/web/
// webnet-lib.js) as a WebTransport session or a WebRTC data channel. The host
// speaks both on its UDP port (webnet.h). Everything this file would put on a
// socket goes through these calls instead.
extern "C"
{
// kind: 0 picks one, 1 WebRTC, 2 WebTransport, 3 a WebSocket bridge used for tests.
void nnb_webnet_open(const char *host, int port, int kind, const unsigned char *rtcCertHash,
                     const unsigned char *wtCertHashes, int wtCertHashCount);
int nnb_webnet_send(const void *data, int size);
int nnb_webnet_recv(void *data, int capacity);   // one datagram, or 0
}

#include <time.h>
#include "webnet_certs_hashes.inc"

#include <emscripten.h>

static char webHostSpec[256];            // the host's address as the player gave it
static int webKind;                      // which kind of connection was asked for (/w<n>)
static uint16_t webNextNumber;
static webnet_frag_receiver *webPieces;  // made when the first cut-up datagram arrives
static int webHostKnown;                 // the host has said what kind of program it is, and it is ours
static uint64_t webLastHello;

// Nothing of the game is sent until the host has said that it is the same
// kind of program as this one, 32-bit or 64-bit (webnet_frag.h). Until then
// the question is repeated; the game's own layer keeps offering its first
// packet, so nothing is lost by dropping it here.
static int webclient_send(const char *buf, int len)
{
    if (!webHostKnown)
    {
        uint64_t const now = net_clock_ms();
        if (now - webLastHello >= 150)
        {
            uint8_t const hello = WEBNET_FRAG_HELLO;
            if (nnb_webnet_send(&hello, 1))
                webLastHello = now;
        }
        return 0;
    }

    return webnet_frag_send(&webNextNumber, buf, (size_t)len,
                            [](const uint8_t *out, size_t length) { nnb_webnet_send(out, (int)length); });
}

static int webclient_read(char *dabuf, int bufsiz)
{
    uint8_t raw[WEBNET_MAX_DATAGRAM + 64];

    for (;;)
    {
        int const size = nnb_webnet_recv(raw, sizeof(raw));
        if (size <= 0)
            return 0;

        int got = 0;
        auto const take = [&](const uint8_t *game, size_t length) {
            if ((int)length <= bufsiz)
            {
                memcpy(dabuf, game, length);
                got = (int)length;
            }
        };

        if (raw[0] == WEBNET_FRAG_HELLO)
        {
            if (size >= 2 && raw[1] != sizeof(void *))
            {
                if (EM_ASM_INT({ return Module['nnbCanRun']($0) ? 1 : 0; }, raw[1] * 8))
                {
                    // The host is the other kind of program. The page loads the
                    // other web build and comes back (platform/web/index.html).
                    printf("mmulti: the host is a %d-bit program; loading the %d-bit web build\n", raw[1] * 8, raw[1] * 8);
                    EM_ASM({ Module['nnbRestart']('bits', $0 == 8 ? '64' : '32'); }, raw[1]);
                    for (;;)
                        emscripten_sleep(1000);
                }
                // This browser cannot run the other build. It can still join
                // a match that has not started; a running one it cannot, and
                // gives up here, before it has taken a player's place.
                if (size >= 3 && raw[2])
                {
                    printf("mmulti: the match is running on a %d-bit host; this browser cannot join it\n", raw[1] * 8);
                    EM_ASM({ Module['nnbRestart']('menu', 'This browser cannot join a running match.'); });
                    for (;;)
                        emscripten_sleep(1000);
                }
            }
            if (size >= 2)
                webHostKnown = 1;
            continue;
        }

        if (raw[0] == WEBNET_FRAG_PIECE && !webPieces)
            webPieces = new webnet_frag_receiver();

        if (webPieces)
            webPieces->receive(raw, (size_t)size, take);
        else if (raw[0] == WEBNET_FRAG_WHOLE)
            take(raw + 1, (size_t)size - 1);

        if (got)
            return got;
    }
}

// Splits "a.b.c.d:port", "[v6]:port", "name:port", "name" or a bare IPv6
// address into the host and the port, and asks the page to connect.
static void webclient_open(const char *spec, int defaultPort)
{
    char host[256];
    int port = defaultPort;
    Bstrncpyz(host, spec, sizeof(host));

    if (host[0] == '[')
    {
        char *end = strchr(host, ']');
        if (end)
        {
            if (end[1] == ':')
                port = atoi(end + 2);
            *end = 0;
            memmove(host, host + 1, strlen(host));
        }
    }
    else
    {
        char *colon = strrchr(host, ':');
        if (colon && strchr(host, ':') == colon)   // exactly one colon: a port follows
        {
            port = atoi(colon + 1);
            *colon = 0;
        }
    }

    // The host shows the certificate for the current 10-day window; clocks
    // differ, so the page is given the windows on either side as well.
    int64_t const window = ((int64_t)time(NULL) - WEBNET_WT_CERT_BASE) / WEBNET_WT_CERT_PERIOD;
    int first = (int)window - 1, count = 3;
    if (first < 0) { count += first; first = 0; }
    if (first + count > WEBNET_WT_CERT_COUNT) count = WEBNET_WT_CERT_COUNT - first;
    if (count < 0) count = 0;

    nnb_webnet_open(host, port, webKind, webnet_rtc_cert_sha256,
                    count ? webnet_wt_cert_sha256[first] : nullptr, count);
}

// The same connection for enet, which Blood and Redneck Rampage play over
// (enet.cpp): it opens one connection to the host and sends and reads
// whole game datagrams, as mmulti does above.
void webclient_enet_open(const char *spec, int defaultPort, int kind)
{
    webKind = kind;
    webclient_open(spec, defaultPort);
}

int webclient_enet_send(const void *data, int size)
{
    return webclient_send((const char *)data, size);
}

int webclient_enet_read(void *data, int capacity)
{
    return webclient_read((char *)data, capacity);
}
#endif

int networkmode = -1;
int myconnectindex, numplayers;
int connecthead, connectpoint2[MAXPLAYERS];

static int tims, lastsendtims[MAXPLAYERS];
static char pakbuf[MAXPAKSIZ];
// A slot that was dropped, and when (GetTickCount). The host answers no
// handshake from that address for a moment: packets of the stream that was
// cut off may still be on their way to it, and would be taken by the new
// connection as its own (see NET_REJOIN_GRACE_MS).
static struct sockaddr_in6 droppedaddr[MAXPLAYERS];
static int droppedtims[MAXPLAYERS];
#define NET_REJOIN_GRACE_MS 1000
static int bulksentupto[MAXPLAYERS];  // messages below this index were sent at least once
static int bulkresendtims[MAXPLAYERS]; // when the datagrams after the first last repeated sent messages

#define FIFSIZ 512 //16384/40 = 6min:49sec
static int ipak[MAXPLAYERS][FIFSIZ], icnt0[MAXPLAYERS];
static int opak[MAXPLAYERS][FIFSIZ], ocnt0[MAXPLAYERS], ocnt1[MAXPLAYERS];

#define PAKMEMSIZ (4096 * 1024) // WHY??????
static char *pakmem;
static int pakmemi = 1;

#define NETPORT 0x5bd9
static SOCKET mysock = (SOCKET) INVALID_SOCKET;
static int mysock_v4only = 0;   // set when the dual-stack IPv6 socket was unavailable
static int myport = NETPORT, netready = 0;

// ---------------------------------------------------------------------------
// Peer addressing (IPv4 + IPv6). Every peer is stored as an IPv6 socket
// address; IPv4 peers are held as IPv4-mapped addresses (::ffff:a.b.c.d) so a
// single dual-stack socket carries both families. sin6_family == 0 marks an
// empty slot. The ban/natfree/display code that still thinks in 32-bit IPv4
// goes through addr_get4() (returns the mapped IPv4, or 0 for a real IPv6 peer).
// ---------------------------------------------------------------------------
static struct sockaddr_in6 otheraddr[MAXPLAYERS];
static struct sockaddr_in6 snatchaddr;

static inline int addr_valid(const struct sockaddr_in6 *a) { return a->sin6_family != 0; }
static inline void addr_clear(struct sockaddr_in6 *a) { memset(a, 0, sizeof(*a)); }

// Equal endpoint (address + port).
static inline int addr_eq(const struct sockaddr_in6 *a, const struct sockaddr_in6 *b)
{
    return a->sin6_family && b->sin6_family && a->sin6_port == b->sin6_port
        && !memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr));
}
// Equal address only (ignore port) - used by natfree when a peer's port drifts.
static inline int addr_eq_ip(const struct sockaddr_in6 *a, const struct sockaddr_in6 *b)
{
    return a->sin6_family && b->sin6_family
        && !memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr));
}

// Build an IPv4-mapped IPv6 endpoint from a network-order IPv4 addr + port.
static void addr_set4(struct sockaddr_in6 *a, unsigned int ip4_netorder, unsigned short port_netorder)
{
    memset(a, 0, sizeof(*a));
    a->sin6_family = AF_INET6;
    a->sin6_port = port_netorder;
    a->sin6_addr.s6_addr[10] = 0xff;
    a->sin6_addr.s6_addr[11] = 0xff;
    memcpy(&a->sin6_addr.s6_addr[12], &ip4_netorder, 4);
}

// Return the network-order IPv4 address if this is a v4-mapped endpoint, else 0.
static unsigned int addr_get4(const struct sockaddr_in6 *a)
{
    if (a->sin6_family == AF_INET6 && IN6_IS_ADDR_V4MAPPED(&a->sin6_addr))
    {
        unsigned int ip;
        memcpy(&ip, &a->sin6_addr.s6_addr[12], 4);
        return ip;
    }
    return 0;
}

// Format an endpoint as "a.b.c.d:port" (v4/mapped) or "[ipv6]:port".
static void addr_to_str(const struct sockaddr_in6 *a, char *out, int outsize)
{
    if (!a->sin6_family) { Bstrncpyz(out, "?:?", outsize); return; }
    unsigned int const ip4 = addr_get4(a);
    if (ip4)
        Bsnprintf(out, outsize, "%u.%u.%u.%u:%u",
                  ip4 & 255, (ip4 >> 8) & 255, (ip4 >> 16) & 255, (ip4 >> 24) & 255,
                  (unsigned)ntohs(a->sin6_port));
    else
    {
        char h[INET6_ADDRSTRLEN] = "";
        inet_ntop(AF_INET6, (void *)&a->sin6_addr, h, sizeof(h));
        Bsnprintf(out, outsize, "[%s]:%u", h, (unsigned)ntohs(a->sin6_port));
    }
}

// Send a datagram to an IPv6/mapped endpoint. Handles the v4-only fallback
// socket by unwrapping the mapped address into a sockaddr_in. Returns nonzero
// on success.
#if defined USE_WEBNET && !defined __EMSCRIPTEN__
// Set while this program hosts a match that players can join from a web
// browser (webnet.h).
static int webnetOn;
#endif

// Players in web browsers whose connections have ended (mmulti_slotgone).
static char slotgone[MAXPLAYERS];

// Whether a host takes players from web browsers at all (mmulti_allowwebplayers).
static int webplayersallowed = 1;

void mmulti_allowwebplayers(int allow)
{
    webplayersallowed = allow;
}

int mmulti_webplayersallowed(void)
{
#if defined USE_WEBNET && !defined __EMSCRIPTEN__
    return webplayersallowed;
#else
    return 0;
#endif
}

static int netsendto_udp(const struct sockaddr_in6 *dst, const char *buf, int len);

// Sends a game datagram to a player. A player in a web browser is reached
// through its transport; everyone else by UDP.
static int netsendto(const struct sockaddr_in6 *dst, const char *buf, int len)
{
#ifdef __EMSCRIPTEN__
    // The web build's one connection is to its host. Anything addressed
    // elsewhere (a lobby, a hole-punch) cannot be sent from a web page.
    if (!addr_eq(dst, &otheraddr[connecthead]) || myconnectindex == connecthead) return 0;
    return webclient_send(buf, len);
#else
# ifdef USE_WEBNET
    if (webnetOn && webnet_is_peer(dst))
        return webnet_send(dst, buf, (size_t)len, net_clock_ms());
# endif
    return netsendto_udp(dst, buf, len);
#endif
}

static int netsendto_udp(const struct sockaddr_in6 *dst, const char *buf, int len)
{
    if (mysock == (SOCKET)INVALID_SOCKET || !dst->sin6_family) return 0;
    if (mysock_v4only)
    {
        unsigned int const ip4 = addr_get4(dst);
        if (!ip4) return 0;   // can't reach a real IPv6 peer over a v4-only socket
        struct sockaddr_in s4;
        memset(&s4, 0, sizeof(s4));
        s4.sin_family = AF_INET;
        s4.sin_addr.s_addr = ip4;
        s4.sin_port = dst->sin6_port;
        return sendto(mysock, buf, len, 0, (struct sockaddr *)&s4, sizeof(s4)) != SOCKET_ERROR;
    }
    return sendto(mysock, buf, len, 0, (struct sockaddr *)dst, sizeof(*dst)) != SOCKET_ERROR;
}

// Resolve a peer spec into an IPv4-mapped-or-IPv6 endpoint. Accepts
// "a.b.c.d[:port]", "[ip:v6::addr][:port]", "host.name[:port]", and a bare
// IPv6 literal (colons, no brackets) with the default port. Returns nonzero on
// success, filling *out (family AF_INET6 always; v4 results are mapped).
static int resolve_peer(const char *spec, unsigned short defport_netorder, struct sockaddr_in6 *out)
{
    char host[256] = "";
    char port[16] = "";
    port[0] = 0;

    if (spec[0] == '[')   // bracketed IPv6: [addr]:port
    {
        const char *end = strchr(spec, ']');
        if (!end) return 0;
        int n = (int)(end - spec - 1);
        if (n <= 0 || n >= (int)sizeof(host)) return 0;
        memcpy(host, spec + 1, n); host[n] = 0;
        if (end[1] == ':') Bstrncpyz(port, end + 2, sizeof(port));
    }
    else
    {
        // Count colons: exactly one => host:port; more than one => bare IPv6.
        int colons = 0;
        const char *last = NULL;
        for (const char *p = spec; *p; p++)
            if (*p == ':') { colons++; last = p; }

        if (colons == 1)
        {
            int n = (int)(last - spec);
            if (n >= (int)sizeof(host)) n = sizeof(host) - 1;
            memcpy(host, spec, n); host[n] = 0;
            Bstrncpyz(port, last + 1, sizeof(port));
        }
        else
            Bstrncpyz(host, spec, sizeof(host));   // v4/hostname w/o port, or bare IPv6
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, port[0] ? port : NULL, &hints, &res) != 0 || !res)
        return 0;

    int ok = 0;
    // Prefer an IPv6 result, but accept the first if none is v6.
    struct addrinfo *pick = res, *ai;
    for (ai = res; ai; ai = ai->ai_next)
        if (ai->ai_family == AF_INET6) { pick = ai; break; }

    if (pick->ai_family == AF_INET6)
    {
        memcpy(out, pick->ai_addr, sizeof(struct sockaddr_in6));
        if (!port[0]) out->sin6_port = defport_netorder;
        ok = 1;
    }
    else if (pick->ai_family == AF_INET)
    {
        struct sockaddr_in *s4 = (struct sockaddr_in *)pick->ai_addr;
        addr_set4(out, s4->sin_addr.s_addr, port[0] ? s4->sin_port : defport_netorder);
        ok = 1;
    }
    freeaddrinfo(res);
    return ok;
}

#ifdef _WIN32
int wsainitialized = 0;
#endif

/*Addfaz NatFree Start*/
int natfree; //NatFree mode flag
int nfCurrentPlayer = 0; //Current NatFree player counter. Will only talk with one player at a time
int nfFinished = 0; //Flag that determines NatFree has found all players and set the correct port numbers [normal routines can then take place]
int HeardFrom[MAXPLAYERS]; //For connecthead
int HeardFrom2[MAXPLAYERS]; //For others

int nfCheckCP(int other)  //Check if target player is our current NatFree Player
{
    if (!natfree || nfFinished)
        return 1;
    else
        if (nfCurrentPlayer == other) return 1;

    return 0;
}

int nfCheckHF(int other)  //function to check if we've heard from a player
{
    if (HeardFrom[other] == 1)
        return 1;
    else
        return 0;
}

void nfIncCP()  //function to handle currentplayer increment
{
    if (natfree && !nfFinished)
    {
        nfCurrentPlayer++; //Increment player counter
        if (nfCurrentPlayer == myconnectindex) nfCurrentPlayer++; //Bypass my index
        if (nfCurrentPlayer >= numplayers)
        {
            nfFinished = 1; //Set NatFree finished flag. Perform non-natfree networking routines
            LOG_F(INFO, "natfree: all players accounted for.");
            return;
        }
    }
}
/*Addfaz NatFree End*/

#if defined USE_WEBNET && !defined __EMSCRIPTEN__
static void webnet_udp_out(const struct sockaddr_in6 *to, const void *data, size_t size)
{
    netsendto_udp(to, (const char *)data, (int)size);
}

static void webnet_log_out(int level, const char *text)
{
    if (level == WEBNET_LOG_ERROR) LOG_F(ERROR, "%s", text);
    else if (level == WEBNET_LOG_WARNING) LOG_F(WARNING, "%s", text);
    else LOG_F(INFO, "%s", text);
}
#endif

void netuninit()
{
#if defined USE_WEBNET && !defined __EMSCRIPTEN__
    if (webnetOn)
    {
        webnet_shutdown();
        webnetOn = 0;
    }
#endif
    if (mysock != (SOCKET)INVALID_HANDLE_VALUE) closesocket(mysock);
#ifdef _WIN32
    if (wsainitialized)
        WSACleanup();
#endif
}

static int set_socket_blockmode(SOCKET socket, int onOrOff)
{
#ifdef _WIN32
    u_long flags;
#else
    signed int flags;
#endif
    int rc = 0;

    /* set socket to be (non-)blocking. */

#ifdef _WIN32
    flags = (onOrOff) ? 0 : 1;
    rc = (ioctlsocket(socket, FIONBIO, &flags) == 0);
#else
    flags = fcntl(socket, F_GETFL, 0);
    if (flags != -1)
    {
        if (onOrOff)
            flags &= ~O_NONBLOCK;
        else
            flags |= O_NONBLOCK;
        rc = (fcntl(socket, F_SETFL, flags) == 0);
    }
#endif

    return(rc);
}

int netinit(int portnum)
{
#ifdef __EMSCRIPTEN__
    // No socket: the page holds the web build's connection.
    myport = portnum;
    return 1;
#endif
#ifdef _WIN32
    if (wsainitialized == 0)
    {
        WSADATA ws;

        if (WSAStartup(0x101,&ws) == SOCKET_ERROR) return(0);
        wsainitialized = 1;
    }
#endif

    // Try a dual-stack IPv6 socket first (carries both IPv4-mapped and native
    // IPv6 peers). Fall back to a plain IPv4 socket where IPv6 is unavailable.
    mysock_v4only = 0;
    mysock = socket(AF_INET6, SOCK_DGRAM, 0);
    if (mysock == INVALID_SOCKET)
    {
        mysock = socket(AF_INET, SOCK_DGRAM, 0);
        if (mysock == INVALID_SOCKET) return(0);
        mysock_v4only = 1;
    }
    else
    {
        int off = 0;   // IPV6_V6ONLY off => accept IPv4-mapped traffic too
        if (setsockopt(mysock, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&off, sizeof(off)) < 0)
        {
            // Some stacks refuse to disable v6-only; drop to an IPv4 socket so
            // at least IPv4 play keeps working.
            closesocket(mysock);
            mysock = socket(AF_INET, SOCK_DGRAM, 0);
            if (mysock == INVALID_SOCKET) return(0);
            mysock_v4only = 1;
        }
    }

    if (!set_socket_blockmode(mysock,0)) return(0);

    if (mysock_v4only)
    {
        struct sockaddr_in ip;
        memset(&ip, 0, sizeof(ip));
        ip.sin_family = AF_INET;
        ip.sin_addr.s_addr = INADDR_ANY;
        ip.sin_port = htons(portnum);
        if (bind(mysock,(struct sockaddr *)&ip,sizeof(ip)) == SOCKET_ERROR) return(0);
        myport = portnum;
        printf("mmulti: bound UDP port %d (IPv4 only)\n", portnum);
        return(1);
    }
    else
    {
        struct sockaddr_in6 ip;
        memset(&ip, 0, sizeof(ip));
        ip.sin6_family = AF_INET6;
        ip.sin6_addr = in6addr_any;
        ip.sin6_port = htons(portnum);
        if (bind(mysock,(struct sockaddr *)&ip,sizeof(ip)) == SOCKET_ERROR) return(0);
        myport = portnum;
        printf("mmulti: bound UDP port %d (IPv4+IPv6)\n", portnum);
        return(1);
    }
}

int netsend(int other, char *dabuf, int bufsiz)  //0:buffer full... can't send
{
    if (!addr_valid(&otheraddr[other])) return(0);

    /*Addfaz NatFree Start*/
    if (natfree && !nfFinished)
    {
        if (other == connecthead && !nfCheckHF(connecthead))
            return(0); //Only greet the connecthead if we've heard from them.

        if (myconnectindex != connecthead)
        {
            if (!nfCheckCP(other) && other != connecthead)
                return(0); //Only connect to currentplayer or connecthead
            else if (!nfCheckCP(other) && !nfCheckHF(other))
                return(0);
        }
    }
    /*Addfaz NatFree End*/

    return netsendto(&otheraddr[other], dabuf, bufsiz);
}

// Send a tiny packet from the game socket to addr ("a.b.c.d:port" or
// "[ipv6]:port") to open a NAT / stateful-firewall hole for that peer (used by
// the masterserver-assisted join, IPv4 and IPv6). The peer's mmulti ignores the
// payload (it isn't a valid game packet); the point is only that the datagram
// leaves through our NAT.
void mmulti_punchto_str(const char *addr)
{
    struct sockaddr_in6 a;
    if (!addr || !resolve_peer(addr, htons((unsigned short)NETPORT), &a)) return;
    static const char punch[5] = { 'N', 'B', 'P', 'H', 0 };
    netsendto(&a, punch, sizeof(punch));
}

// Send an arbitrary datagram from the game socket to addr (v4 or v6). Used to
// talk to the masterserver over the game port, so it learns our real game
// endpoint (v4 or v6) for hole-punching.
void mmulti_sendraw_str(const char *addr, const void *buf, int len)
{
    struct sockaddr_in6 a;
    if (!addr || !resolve_peer(addr, htons((unsigned short)NETPORT), &a)) return;
    netsendto(&a, (const char *)buf, len);
}

int netread(int *other, char *dabuf, int bufsiz)  //0:no packets in buffer
{
    int i;
    int bytes;

#ifdef __EMSCRIPTEN__
    bytes = webclient_read(dabuf, bufsiz);
    if (bytes <= 0)
        return 0;
    snatchaddr = otheraddr[connecthead];   // everything comes from the host
#else
    for (;;)
    {
# ifdef USE_WEBNET
        // Game datagrams that players in web browsers sent come out of their
        // transports, already unwrapped.
        if (webnetOn)
        {
            webnet_tick(net_clock_ms());
            // Once the host has its players, whoever joins joins a running match.
            webnet_set_running(netready != 0);

            struct sockaddr_in6 ended;
            while (webnet_next_closed(&ended))
                for (i=0;i<MAXPLAYERS;i++)
                    if (addr_eq(&otheraddr[i], &ended)) slotgone[i] = 1;

            bytes = webnet_receive(&snatchaddr, dabuf, (size_t)bufsiz);
            if (bytes > 0)
                break;
        }
# endif

        struct sockaddr_storage from;
        socklen_t fromlen = sizeof(from);

        bytes = recvfrom(mysock, dabuf, bufsiz, 0, (struct sockaddr *)&from, &fromlen);
        if (bytes <= 0)
            return 0;
#if (SIMMIS > 0)
        if ((wrand()&255) < SIMMIS) return(0);
#endif

        // Normalize the sender into an IPv6/mapped endpoint (snatchaddr).
        if (from.ss_family == AF_INET6)
            memcpy(&snatchaddr, &from, sizeof(struct sockaddr_in6));
        else if (from.ss_family == AF_INET)
        {
            struct sockaddr_in *s4 = (struct sockaddr_in *)&from;
            addr_set4(&snatchaddr, s4->sin_addr.s_addr, s4->sin_port);
        }
        else
            return(0);

# ifdef USE_WEBNET
        // The same port also carries the browser transports' own traffic
        // (STUN, DTLS, QUIC). It comes from a browser player's address, or from
        // an address nobody has yet; never from a native player's.
        if (webnetOn)
        {
            int native = 0;
            if (!webnet_is_peer(&snatchaddr))
                for (i=0;i<MAXPLAYERS;i++)
                    if (addr_eq(&otheraddr[i], &snatchaddr)) { native = 1; break; }
            if (!native && webnet_input(&snatchaddr, dabuf, (size_t)bytes, net_clock_ms()))
                continue;
        }
# endif
        break;
    }
#endif

    (*other) = myconnectindex;
    for (i=0;i<MAXPLAYERS;i++)
        if (addr_eq(&otheraddr[i], &snatchaddr))
            {(*other) = i; break; }

    /*Addfaz NatFree Start*/
    if (natfree && !nfFinished)
    {
        if (!nfCheckHF((*other))) //Check if have heard from this player already
        {
            if (addr_eq_ip(&otheraddr[nfCurrentPlayer], &snatchaddr)) //Check IP Matches
            {
                if (!nfCheckHF(nfCurrentPlayer) && !HeardFrom2[nfCurrentPlayer])
                {
                    if (otheraddr[nfCurrentPlayer].sin6_port != snatchaddr.sin6_port) //If Port numbers do not match
                    {
                        LOG_F(INFO, "natfree: port number for player %d changed from %d to %d.",nfCurrentPlayer,
                              (int)ntohs(otheraddr[nfCurrentPlayer].sin6_port),(int)ntohs(snatchaddr.sin6_port));
                        otheraddr[nfCurrentPlayer].sin6_port = snatchaddr.sin6_port; //Correct the port number
                    }
                }
                (*other) = nfCurrentPlayer; //Set pointer
                if (!nfCheckHF(nfCurrentPlayer) && myconnectindex != connecthead)
                {
                    HeardFrom[nfCurrentPlayer] = 1;
                }
            }
        }
        else
        {
            HeardFrom[i] = 1;
            HeardFrom2[i] = 1;
        }
    }
    /*Addfaz NatFree Endt*/

#if (SIMLAG > 1)
    i = simlagcnt[*other]%(SIMLAG+1);
    *(short *)&simlagfif[*other][i][0] = bytes; memcpy(&simlagfif[*other][i][2],dabuf,bytes);
    simlagcnt[*other]++; if (simlagcnt[*other] < SIMLAG+1) return(0);
    i = simlagcnt[*other]%(SIMLAG+1);
    bytes = *(short *)&simlagfif[*other][i][0]; memcpy(dabuf,&simlagfif[*other][i][2],bytes);
#endif

    return bytes;
}

int isvalidipaddress(const char *st)
{
    int i, bcnt, num;

    bcnt = 0; num = 0;
    for (i=0;st[i];i++)
    {
        if (st[i] == '.') { bcnt++; num = 0; continue; }
        if (st[i] == ':')
        {
            if (bcnt != 3) return(0);
            num = 0;
            for (i++;st[i];i++)
            {
                if ((st[i] >= '0') && (st[i] <= '9'))
                    { num = num*10+st[i]-'0'; if (num >= 65536) return(0); }
                else return(0);
            }
            return(1);
        }
        if ((st[i] >= '0') && (st[i] <= '9'))
            { num = num*10+st[i]-'0'; if (num >= 256) return(0); }

    }
    return(bcnt == 3);
}

//---------------------------------- Obsolete variables&functions ----------------------------------
char syncstate = 0;
void mmulti_setpackettimeout(int datimeoutcount, int daresendagaincount) { UNREFERENCED_PARAMETER(datimeoutcount); UNREFERENCED_PARAMETER(daresendagaincount); }
void mmulti_generic(int other, unsigned char *bufptr, int messleng, int command)
{
    UNREFERENCED_PARAMETER(other);
    UNREFERENCED_PARAMETER(bufptr);
    UNREFERENCED_PARAMETER(messleng);
    UNREFERENCED_PARAMETER(command);
}
void mmulti_flushpackets() {}
void mmulti_sendlogon() {}
void mmulti_sendlogoff() {}
//--------------------------------------------------------------------------------------------------

void mmulti_uninitmultiplayers()
{
    netuninit();
    DO_FREE_AND_NULL(pakmem);
}

static void initmultiplayers_reset(void)
{
    int i;

    initcrc16();
    memset(icnt0,0,sizeof(icnt0));
    memset(ocnt0,0,sizeof(ocnt0));
    memset(ocnt1,0,sizeof(ocnt1));
    memset(ipak,0,sizeof(ipak));
    //memset(opak,0,sizeof(opak)); //Don't need to init opak
    //memset(pakmem,0,sizeof(pakmem)); //Don't need to init pakmem
#if (SIMLAG > 1)
    memset(simlagcnt,0,sizeof(simlagcnt));
#endif

    lastsendtims[0] = GetTickCount();
    for (i=1;i<MAXPLAYERS;i++) lastsendtims[i] = lastsendtims[0];
    numplayers = 1; myconnectindex = 0;

    memset(otheraddr,0,sizeof(otheraddr));
}

// Multiplayer command line summary. Assume myconnectindex always = 0 for 192.168.1.2
//
// /n0 (mast/slav) 2 player:               3 player:
// 192.168.1.2     game /n0                game /n0:3
// 192.168.1.100   game /n0 192.168.1.2    game /n0 192.168.1.2
// 192.168.1.4                             game /n0 192.168.1.2
//
// /n1 (peer-peer) 2 player:               3 player:
// 192.168.1.2     game /n1 192.168.1.100  game /n1 192.168.1.100 192.168.1.4
// 192.168.1.100   game 192.168.1.2 /n1    game 192.168.1.2 /n1 192.168.1.4
// 192.168.1.4                             game 192.168.1.2 192.168.1.100 /n1
//
// NNBuild: the above legacy form (list the OTHER peers, /n1 marks your slot by
// position) still works. But you may instead list EVERY player's address - including
// your own - after /n1 in ANY order; mmulti sorts them canonically so all participants
// derive the same slot ordering, and auto-detects which one is the local machine. That
// is, all three players can just run:  game /n1 192.168.1.2 192.168.1.100 192.168.1.4

// Canonical ordering of endpoints (address bytes, then port) so a sorted roster is the
// same on every participant regardless of the order the addresses were typed.
static int nnb_addr_cmp(const void *pa, const void *pb)
{
    const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)pa, *b = (const struct sockaddr_in6 *)pb;
    int const c = memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr));
    if (c) return c;
    return (int)ntohs(a->sin6_port) - (int)ntohs(b->sin6_port);
}

// Is <a> this machine on our listen port? (loopback for same-box testing, or one of the
// local interface addresses for LAN). Lets us find "self" in an order-independent roster.
static int nnb_addr_is_local(const struct sockaddr_in6 *a, int listenPort)
{
    if ((int)ntohs(a->sin6_port) != listenPort) return 0;
    if (IN6_IS_ADDR_LOOPBACK(&a->sin6_addr)) return 1;
    unsigned int const ip4 = addr_get4(a);
    if (ip4 == htonl(INADDR_LOOPBACK)) return 1;
#ifndef _WIN32
    struct ifaddrs *ifa = NULL;
    int found = 0;
    if (getifaddrs(&ifa) == 0)
    {
        for (struct ifaddrs *p = ifa; p && !found; p = p->ifa_next)
        {
            if (!p->ifa_addr) continue;
            if (ip4 && p->ifa_addr->sa_family == AF_INET)
                found = (((struct sockaddr_in *)p->ifa_addr)->sin_addr.s_addr == ip4);
            else if (!ip4 && p->ifa_addr->sa_family == AF_INET6)
                found = !memcmp(&((struct sockaddr_in6 *)p->ifa_addr)->sin6_addr, &a->sin6_addr, sizeof(a->sin6_addr));
        }
        freeifaddrs(ifa);
    }
    return found;
#else
    return 0;
#endif
}

int initmultiplayersparms(int argc, const char * const *argv)
{
    int i, j, daindex, portnum = NETPORT;
    char *st;
    struct sockaddr_in6 roster[MAXPLAYERS];   // NNBuild: all listed addresses, for order-independent P2P
    int rosterCnt = 0;

    pakmem = (char *)Xmalloc(PAKMEMSIZ);
    initmultiplayers_reset();
    networkmode = -1; daindex = 0;

//    if (!argv) return 0;
    // go looking for the port, if specified
    for (i=0;i<argc;i++)
    {
        if (argv[i][0] != '-' && argv[i][0] != '/') continue;
        if ((argv[i][1] == 'p' || argv[i][1] == 'P') && argv[i][2])
        {
            char *p;
            j = strtol(argv[i]+2, &p, 10);
            if (!(*p) && j > 1024 && j<65535) portnum = j;

            printf("mmulti: Using port %d\n", portnum);
        }
    }

    netinit(portnum);

    for (i=0;i<argc;i++)
    {
        //if (((argv[i][0] == '/') || (argv[i][0] == '-')) &&
        //    ((argv[i][1] == 'N') || (argv[i][1] == 'n')) &&
        //    ((argv[i][2] == 'E') || (argv[i][2] == 'e')) &&
        //    ((argv[i][3] == 'T') || (argv[i][3] == 't')) &&
        //     (!argv[i][4]))
        //   { foundnet = 1; continue; }
        //if (!foundnet) continue;

        if ((argv[i][0] == '-') || (argv[i][0] == '/'))
        {
            if ((argv[i][1] == 'N') || (argv[i][1] == 'n') || (argv[i][1] == 'I') || (argv[i][1] == 'i'))
            {
                numplayers = 2;
                if (argv[i][2] == '0')
                {
                    networkmode = MMULTI_MODE_MS;
                    if ((argv[i][3] == ':') && (argv[i][4] >= '0') && (argv[i][4] <= '9'))
                    {
                        numplayers = (argv[i][4]-'0');
                        if ((argv[i][5] >= '0') && (argv[i][5] <= '9')) numplayers = numplayers*10+(argv[i][5]-'0');
                        printf("mmulti: %d-player game\n", numplayers);
                    }
                    printf("mmulti: Master-slave mode\n");
                }
                else if (argv[i][2] == '1')
                {
                    networkmode = MMULTI_MODE_P2P;
                    myconnectindex = daindex; daindex++;
                    // Optional /n1:<count> declares total slots so a host can
                    // leave room for late joiners.
                    if ((argv[i][3] == ':') && (argv[i][4] >= '0') && (argv[i][4] <= '9'))
                    {
                        numplayers = (argv[i][4]-'0');
                        if ((argv[i][5] >= '0') && (argv[i][5] <= '9')) numplayers = numplayers*10+(argv[i][5]-'0');
                        printf("mmulti: %d-player game\n", numplayers);
                    }
                    printf("mmulti: Peer-to-peer mode\n");
                }
                continue;
            }
            else if ((argv[i][1] == 'P') || (argv[i][1] == 'p')) continue;
            // /w<n>: which kind of connection the web build makes to its host
            // (0 picks one, 1 WebRTC, 2 WebTransport). Other builds ignore it.
            else if ((argv[i][1] == 'W') || (argv[i][1] == 'w'))
            {
#ifdef __EMSCRIPTEN__
                webKind = atoi(argv[i]+2);
#endif
                continue;
            }
        }

        st = strdup(argv[i]); if (!st) break;
        {
            struct sockaddr_in6 pa;
#ifdef __EMSCRIPTEN__
            // The page connects by the text of the address (it may be a name
            // that only the browser can look up). Here an address only has to
            // stand for "the host".
            int const resolved = 1;
            addr_set4(&pa, htonl(0x7f000002), htons((unsigned short)NETPORT));
            if (daindex == 0)
                Bstrncpyz(webHostSpec, argv[i], sizeof(webHostSpec));
#else
            int const resolved = resolve_peer(st, htons((unsigned short)NETPORT), &pa);
#endif
            if (resolved)
            {
                if (rosterCnt < MAXPLAYERS) roster[rosterCnt++] = pa;   // for order-independent P2P below
                if ((networkmode == MMULTI_MODE_P2P) && (daindex == myconnectindex)) daindex++;
                otheraddr[daindex] = pa;
                char abuf[80];
                addr_to_str(&pa, abuf, sizeof(abuf));
                printf("mmulti: Player %d at %s (%s)\n", daindex, abuf, argv[i]);
                daindex++;
            }
            else printf("mmulti: Failed resolving %s\n", argv[i]);
        }
        free(st);
    }
    if ((networkmode == -1) && (daindex)) { numplayers = 2; networkmode = MMULTI_MODE_MS; } //an IP w/o /n# defaults to /n0
    if ((numplayers >= 2) && (daindex) && (networkmode == MMULTI_MODE_MS)) myconnectindex = 1;
    if (daindex > numplayers) numplayers = daindex;

    // The per-slot tables hold MAXPLAYERS entries, so a larger count (/n0:20)
    // would write past them.
    if (numplayers > MAXPLAYERS)
    {
        printf("mmulti: %d slots asked for; a match has at most %d\n", numplayers, MAXPLAYERS);
        numplayers = MAXPLAYERS;
    }

    // NNBuild: order-independent P2P. If the local machine's own address is among the
    // listed ones, the participant listed the full roster (any order) rather than the
    // legacy "peers only, /n1 marks my slot" form. Sort the roster canonically so every
    // participant agrees on the slot ordering, and take our own slot from where we land.
    if (networkmode == MMULTI_MODE_P2P && rosterCnt >= 2)
    {
        int self = -1;
        for (int r = 0; r < rosterCnt; r++)
            if (nnb_addr_is_local(&roster[r], portnum)) { self = r; break; }
        if (self >= 0)
        {
            qsort(roster, rosterCnt, sizeof(roster[0]), nnb_addr_cmp);
            self = -1;
            for (int r = 0; r < rosterCnt; r++)
                if (nnb_addr_is_local(&roster[r], portnum)) { self = r; break; }
            myconnectindex = self;
            if (rosterCnt > numplayers) numplayers = rosterCnt;
            for (int r = 0; r < rosterCnt; r++)
            {
                if (r == self) { addr_clear(&otheraddr[r]); continue; }
                otheraddr[r] = roster[r];
                char abuf[80]; addr_to_str(&roster[r], abuf, sizeof(abuf));
                printf("mmulti: (sorted) player %d at %s\n", r, abuf);
            }
            printf("mmulti: order-independent P2P: %d players, I am player %d\n", numplayers, myconnectindex);
        }
    }

    //for(i=0;i<numplayers;i++)
    //   printf("Player %d: %d.%d.%d.%d:%d\n",i,otherip[i]&255,(otherip[i]>>8)&255,(otherip[i]>>16)&255,((unsigned int)otherip[i])>>24,ntohs(otherport[i]));

    connecthead = 0;
    for (i=0;i<numplayers-1;i++) connectpoint2[i] = i+1;
    connectpoint2[numplayers-1] = -1;

#ifdef __EMSCRIPTEN__
    if (myconnectindex != connecthead && webHostSpec[0])
        webclient_open(webHostSpec, NETPORT);
#elif defined USE_WEBNET
    // A host also takes players who join from a web browser, on the same port.
    if (webplayersallowed && networkmode == MMULTI_MODE_MS && myconnectindex == connecthead && numplayers >= 2
        && mysock != (SOCKET)INVALID_SOCKET)
    {
        webnet_init(webnet_udp_out, webnet_log_out);
        webnetOn = 1;
        printf("mmulti: players can also join from a web browser (WebRTC and WebTransport)\n");
    }
#endif

    return (numplayers >= 2);
}

static int minlatejoinplayers = 0;

// Allow the session to begin once minplayers (including the local machine)
// are connected; remaining slots may complete the 0xaa/0xab handshake while
// the game is already running (see mmulti_getpacket) and be integrated by
// the game via a late-join mechanism.
void mmulti_allowlatejoin(int minplayers)
{
    minlatejoinplayers = minplayers;
}

int mmulti_slotconnected(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS)
        return 0;
    if (slot == myconnectindex)
        return 1;
    return addr_valid(&otheraddr[slot]);
}

// A slot that mmulti_getpacket should also service even though it isn't in the
// connect list yet (see mmulti_setextraslot). -1 disables.
static int mmulti_extraslot = -1;

void mmulti_setextraslot(int slot)
{
    mmulti_extraslot = slot;
}

// Largest number of unacked reliable packets currently queued for any peer we
// service (connected peers plus a pending late joiner). Callers streaming a
// large payload use this to throttle so the 512-entry per-peer ring (opak)
// never overflows and the 256-wide ack window is never exceeded - otherwise a
// still-unacked slot gets reused and packets are silently lost. Returns 0 when
// nothing is in flight.
// Debug: one line with a slot's reliable-stream counters.
void mmulti_logslotstate(int slot, const char *why)
{
    if ((unsigned)slot >= MAXPLAYERS) return;
    int have = 0, firsthole = -1;
    for (int i = icnt0[slot]; i < icnt0[slot] + FIFSIZ; i++)
        if (ipak[slot][i&(FIFSIZ-1)]) have++;
        else if (firsthole < 0) firsthole = i;
    int unacked = 0;
    for (int i = ocnt0[slot]; i < ocnt1[slot]; i++)
        if (opak[slot][i&(FIFSIZ-1)]) unacked++;
    LOG_F(INFO, "mmdbg %s slot %d: icnt0=%d held=%d ocnt0=%d ocnt1=%d unacked=%d bulk=%d pakmemi=%d",
          why, slot, icnt0[slot], have, ocnt0[slot], ocnt1[slot], unacked, bulksentupto[slot], pakmemi);
}

int mmulti_getoutputcirclesize(void)
{
    int maxwin = 0;
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (i != myconnectindex)
        {
            int const win = ocnt1[i] - ocnt0[i];
            if (win > maxwin) maxwin = win;
        }
        if ((networkmode == MMULTI_MODE_MS) && (myconnectindex != connecthead)) break;
    }
    if ((mmulti_extraslot >= 0) && (mmulti_extraslot != myconnectindex))
    {
        int const win = ocnt1[mmulti_extraslot] - ocnt0[mmulti_extraslot];
        if (win > maxwin) maxwin = win;
    }
    return maxwin;
}

// The game registers these so mmulti can enforce the ban list at the
// transport handshake and report join attempts, without mmulti needing to
// know about the game's ban policy or player naming.
static int  (*mmulti_bancheck)(int ip);
static void (*mmulti_joinnotify)(int ip);
// Returns nonzero if a fresh handshake arriving on an already-connected slot is
// a reconnect (the client restarted): the game drops the stale slot and mmulti
// withholds the 0xab so the client keeps handshaking until it can rejoin clean.
static int  (*mmulti_reconnectnotify)(int slot);

void mmulti_setcallbacks(int (*bancheck)(int ip), void (*joinnotify)(int ip), int (*reconnectnotify)(int slot))
{
    mmulti_bancheck = bancheck;
    mmulti_joinnotify = joinnotify;
    mmulti_reconnectnotify = reconnectnotify;
}

// The peer's IPv4 address (network order) for the IPv4-oriented ban/display
// helpers. Returns 0 for a real IPv6 peer (they can't be represented as a
// 32-bit IPv4; ban-by-name still works, and the address display uses
// mmulti_getslotaddrstr).
int mmulti_getslotip(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS)
        return 0;
    return (int)addr_get4(&otheraddr[slot]);
}

// Full textual address of a slot ("a.b.c.d:port" or "[ipv6]:port"), for logs
// and the connected-players display. Empty string for an unoccupied slot.
void mmulti_getslotaddrstr(int slot, char *out, int outsize)
{
    if (outsize <= 0) return;
    if ((unsigned)slot >= MAXPLAYERS || !addr_valid(&otheraddr[slot])) { out[0] = 0; return; }
    addr_to_str(&otheraddr[slot], out, outsize);
}

// The UDP port this instance is bound to (for advertising to a masterserver).
int mmulti_getport(void)
{
    return myport;
}

// Fully sever a slot at the transport level (used by kick/ban and by the game
// when it drops a departed player). Clearing the address stops us sending to
// them and makes their packets fall through as an unknown peer. We ALSO reset
// this slot's reliable-delivery sequencing to its initial state, so a client
// that later reconnects into the slot starts from a clean sequence instead of
// clashing with the previous occupant's stale ack/packet counters (which made
// the master silently reject the reconnecting client's packets).
int mmulti_slotgone(int slot)
{
    return (unsigned)slot < MAXPLAYERS && slotgone[slot];
}

void mmulti_dropslot(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS)
        return;
    if (slot == mmulti_extraslot)
        mmulti_extraslot = -1;
#if defined USE_WEBNET && !defined __EMSCRIPTEN__
    if (webnetOn && addr_valid(&otheraddr[slot]))
        webnet_drop(&otheraddr[slot]);
#endif
    slotgone[slot] = 0;
    droppedaddr[slot] = otheraddr[slot];
    droppedtims[slot] = GetTickCount();
    addr_clear(&otheraddr[slot]);

    icnt0[slot] = 0;
    ocnt0[slot] = 0;
    ocnt1[slot] = 0;
    bulksentupto[slot] = 0;
    bulkresendtims[slot] = 0;
    Bmemset(ipak[slot], 0, sizeof(ipak[slot]));
    lastsendtims[slot] = GetTickCount();
#if (SIMLAG > 1)
    simlagcnt[slot] = 0;
#endif
    HeardFrom[slot] = 0;
    HeardFrom2[slot] = 0;
}

int initmultiplayerscycle(void)
{
    int i, k;
//    extern int totalclock;

    handleevents();
    idle();

    mmulti_getpacket(&i,0);

    tims = GetTickCount();
    if (myconnectindex == connecthead) //Player 0 only
    {
        if (minlatejoinplayers > 0)
        {
            k = 1;
            for (i=numplayers-1;i>0;i--)
                if (addr_valid(&otheraddr[i])) k++;
            if (k >= minlatejoinplayers)
            {
                netready = 1;
                return 0;
            }
        }
        for (i=numplayers-1;i>0;i--)
            if (!addr_valid(&otheraddr[i])) break;
        if (!i)
        {
            nfIncCP(); //Addfaz NatFree
            netready = 1; //Player 0 is ready
            return 0;
        }
    }
    else
    {
        if (netready) return 0;
        if (tims < lastsendtims[connecthead]) lastsendtims[connecthead] = tims;
        if (tims >= lastsendtims[connecthead]+250) //1000/PAKRATE)
        {
            lastsendtims[connecthead] = tims;

            //   short crc16ofs;       //offset of crc16
            //   int icnt0;           //-1 (special packet for MMULTI.C's player collection)
            //   ...
            //   unsigned short crc16; //CRC16 of everything except crc16
            k = 2;
            *(int *)&pakbuf[k] = -1; k += 4;
            pakbuf[k++] = 0xaa;
            *(unsigned short *)&pakbuf[0] = (unsigned short)k;
            *(unsigned short *)&pakbuf[k] = getcrc16(pakbuf,k); k += 2;
            netsend(connecthead,pakbuf,k);
        }
    }

    return 1;
}

void mmulti_initmultiplayers(int argc, const char * const *argv, char damultioption, char dacomrateoption, char dapriority)
{
    UNREFERENCED_PARAMETER(damultioption);
    UNREFERENCED_PARAMETER(dacomrateoption);
    UNREFERENCED_PARAMETER(dapriority);

    if (initmultiplayersparms(argc,argv))
    {
#if 0
        int i, j, k, otims;
        //Console code seems to crash Win98 upon quitting game
        //it's not necessary and it's not portable anyway
        char tbuf[1024];
        unsigned int u;
        HANDLE hconsout;
        AllocConsole();
        SetConsoleTitle("Multiplayer status...");
        hconsout = GetStdHandle(STD_OUTPUT_HANDLE);
        otims = 0;
#endif
        while (initmultiplayerscycle())
        {
#if 0
            if ((tims < otims) || (tims > otims+100))
            {
                otims = tims;
                sprintf(tbuf,"\rWait for players (%d/%d): ",myconnectindex,numplayers);
                for (i=0;i<numplayers;i++)
                {
                    if (i == myconnectindex) { strcat(tbuf,"<me> "); continue; }
                    if (!otherip[i]) { strcat(tbuf,"?.?.?.?:? "); continue; }
                    sprintf(&tbuf[strlen(tbuf)],"%d.%d.%d.%d:%04x ",otherip[i]&255,(otherip[i]>>8)&255,(otherip[i]>>16)&255,(((unsigned int)otherip[i])>>24),otherport[i]);
                }
                WriteConsole(hconsout,tbuf,strlen(tbuf),&u,0);
            }
        }
        FreeConsole();
#else
        }
#endif
    }
    netready = 1;
}

// The most that is packed into one datagram for this player. A browser
// connection carries a little less than a UDP packet (webnet_frag.h).
static int net_max_datagram(int other)
{
#ifdef __EMSCRIPTEN__
    UNREFERENCED_PARAMETER(other);
    return WEBNET_GAME_DATAGRAM;
#else
# ifdef USE_WEBNET
    if (webnetOn && webnet_is_peer(&otheraddr[other]))
        return WEBNET_GAME_DATAGRAM;
# else
    UNREFERENCED_PARAMETER(other);
# endif
    return NET_MAX_DATAGRAM;
#endif
}

void dosendpackets(int other)  //Host to send intially, client to send to others once heard from host.
{
    int i, j, k;

    if (!addr_valid(&otheraddr[other])) return;

    //Packet format:
    //   short crc16ofs;       //offset of crc16
    //   int icnt0;           //earliest unacked packet
    //   char ibits[32];       //ack status of packets icnt0<=i<icnt0+256
    //   while (short leng)    //leng: !=0 for packet, 0 for no more packets
    //   {
    //      int ocnt;         //index of following packet data
    //      char pak[leng];    //actual packet data :)
    //   }
    //   unsigned short crc16; //CRC16 of everything except crc16


    tims = GetTickCount();
    if (tims < lastsendtims[other]) lastsendtims[other] = tims;
    if (tims < lastsendtims[other]+1000/packetrate) return;
    lastsendtims[other] = tims;

    while ((ocnt0[other] < ocnt1[other]) && (!opak[other][ocnt0[other]&(FIFSIZ-1)])) ocnt0[other]++;

    // Emit successive datagrams covering the whole unacked window, each carrying
    // the ack bitmap header, until the window is exhausted or the per-call cap is
    // hit. For ordinary gameplay the window fits in one packet, so this runs
    // exactly once (unchanged behavior); only a large transfer sends several.
    int sendfrom = ocnt0[other];
    int packets = 0;
    // (the indexes start again when a slot is dropped and taken by another player)
    if (bulksentupto[other] < ocnt0[other] || bulksentupto[other] > ocnt1[other])
        bulksentupto[other] = ocnt0[other];
    int const resendbulk = (tims < bulkresendtims[other]) || (tims >= bulkresendtims[other]+NET_BULK_RESEND_MS);
    enum { HEADERSIZ = 2+4+32 };
    int const maxDatagram = net_max_datagram(other);
    do
    {
        k = 2;
        *(int *)&pakbuf[k] = icnt0[other]; k += 4;
        memset(&pakbuf[k],0,32);
        for (i=icnt0[other];i<icnt0[other]+256;i++)
            if (ipak[other][i&(FIFSIZ-1)])
                pakbuf[((i-icnt0[other])>>3)+k] |= (1<<((i-icnt0[other])&7));
        k += 32;

        for (i=sendfrom;i<ocnt1[other];i++)
        {
            int const offset = opak[other][i&(FIFSIZ-1)];
            if (!offset) continue; // packet already acked
            j = *(short *)&pakmem[offset];
            if (k+6+j+4 > (int)sizeof(pakbuf))
                break;
            // Keep the datagram under the path MTU, unless this message alone is larger.
            if (k > HEADERSIZ && k+6+j+4 > maxDatagram)
                break;

            *(unsigned short *)&pakbuf[k] = (unsigned short)j; k += 2;
            *(int *)&pakbuf[k] = i; k += 4;
            memcpy(&pakbuf[k],&pakmem[offset+2],j); k += j;
        }

        *(unsigned short *)&pakbuf[k] = 0; k += 2;
        *(unsigned short *)&pakbuf[0] = (unsigned short)k;
        *(unsigned short *)&pakbuf[k] = getcrc16(pakbuf,k); k += 2;

        /*Addfaz NatFree Start*/
        if (nfCheckCP(other) || !natfree) //Clients only if heard from host
            netsend(other,pakbuf,k);
        /*Addfaz NatFree End*/

        packets++;
        sendfrom = i;   // next datagram continues after what this one packed
        // Between two repeats of a large transfer, go on with what was never sent.
        if (!resendbulk && sendfrom < bulksentupto[other])
            sendfrom = bulksentupto[other];
    }
    while (sendfrom < ocnt1[other] && packets < NET_MAX_PACKETS_PER_CALL);

    if (sendfrom > bulksentupto[other])
        bulksentupto[other] = min(sendfrom, ocnt1[other]);
    if (resendbulk && packets > 1)
        bulkresendtims[other] = tims;
}

void mmulti_sendpacket(int other, unsigned char *bufptr, int messleng)
{
//    int i, j;

    if (numplayers < 2) return;

    // WHY???????????????
    if (pakmemi+messleng+2 > PAKMEMSIZ) pakmemi = 1;
    opak[other][ocnt1[other]&(FIFSIZ-1)] = pakmemi;
    *(short *)&pakmem[pakmemi] = messleng;
    memcpy(&pakmem[pakmemi+2],bufptr,messleng); pakmemi += messleng+2;
    ocnt1[other]++;

    //printf("Send: "); for(i=0;i<messleng;i++) printf("%02x ",bufptr[i]); printf("\n");

    dosendpackets(other);
}

//passing bufptr == 0 enables receive&sending raw packets but does not return any received packets
//(used as hack for player collection)
int mmulti_getpacket(int *retother, unsigned char *bufptr)
{
    return mmulti_getpacket_sized(retother, bufptr, MAXPAKSIZ);
}

int mmulti_getpacket_sized(int *retother, unsigned char *bufptr, int capacity)
{
    int i, j, k, ic0, crc16ofs, messleng, other;

    if (numplayers < 2) return(0);

    if (netready)
    {
        for (i=connecthead;i>=0;i=connectpoint2[i])
        {
            if (i != myconnectindex) dosendpackets(i);
            if ((networkmode == MMULTI_MODE_MS) && (myconnectindex != connecthead)) break; //slaves in M/S mode only send to master
        }
        // Keep acks/retransmits flowing to a late joiner that isn't in the
        // connect list yet, so the reliable state transfer actually completes.
        if ((mmulti_extraslot >= 0) && (mmulti_extraslot != myconnectindex))
            dosendpackets(mmulti_extraslot);
    }

    while (int const received = netread(&other, pakbuf, sizeof(pakbuf)))
    {
        //Packet format:
        //   short crc16ofs;       //offset of crc16
        //   int icnt0;           //earliest unacked packet
        //   char ibits[32];       //ack status of packets icnt0<=i<icnt0+256
        //   while (short leng)    //leng: !=0 for packet, 0 for no more packets
        //   {
        //      int ocnt;         //index of following packet data
        //      char pak[leng];    //actual packet data :)
        //   }
        //   unsigned short crc16; //CRC16 of everything except crc16

        // A player asking "are you there?" before joining (see mmulti.h). Only
        // the host answers. This touches no player slot.
        if (received == 8 && !memcmp(pakbuf, MMULTI_PROBE_QUERY, 4))
        {
            if (myconnectindex == connecthead)
            {
                int freeSlots = 0;
                for (i = 1; i < numplayers; i++)
                    if (!addr_valid(&otheraddr[i])) freeSlots++;

                char reply[9];
                memcpy(reply, MMULTI_PROBE_REPLY, 4);
                memcpy(reply + 4, pakbuf + 4, 4);
                reply[8] = (char)freeSlots;
                netsendto(&snatchaddr, reply, sizeof(reply));
            }
            continue;
        }

        if (received < 9)
            continue;
        k = 0;
        crc16ofs = (int)(*(unsigned short *)&pakbuf[k]); k += 2;

        //printf("Recv: "); for(i=0;i<crc16ofs+2;i++) printf("%02x ",pakbuf[i]); printf("\n");

        if (crc16ofs >= 7 && crc16ofs + 2 == received &&
            getcrc16(pakbuf, crc16ofs) == (*(unsigned short *)&pakbuf[crc16ofs]))
        {
            ic0 = *(int *)&pakbuf[k]; k += 4;
            if (ic0 == -1)
            {
                //Slave sends 0xaa to Master at mmulti_initmultiplayers() and waits for 0xab response
                //Master responds to slave with 0xab whenever it receives a 0xaa - even if during game!
                if ((pakbuf[k] == 0xaa) && (myconnectindex == connecthead))
                {
                    // Reject handshakes from banned addresses outright.
                    if (mmulti_bancheck && mmulti_bancheck((int)addr_get4(&snatchaddr)))
                        continue;

                    // Just dropped: not yet (it keeps asking).
                    int recent = 0;
                    for (i=1;i<numplayers;i++)
                        if (addr_valid(&droppedaddr[i]) && addr_eq(&droppedaddr[i], &snatchaddr)
                            && (unsigned)(GetTickCount() - droppedtims[i]) < NET_REJOIN_GRACE_MS)
                            recent = 1;
                    if (recent)
                        continue;

                    // The slot this address already holds, if any, before a
                    // free one: a slot freed meanwhile comes first in the
                    // list, and the same player would then hold two.
                    int sameslot = 0;
                    for (i=1;i<numplayers;i++)
                        if (addr_valid(&otheraddr[i]) && addr_eq(&otheraddr[i], &snatchaddr)) { sameslot = i; break; }

                    for (other=(sameslot ? sameslot : 1);other<numplayers;other++)
                    {
                        //Only send to others asking for a response
                        if (addr_valid(&otheraddr[other]) && !addr_eq(&otheraddr[other], &snatchaddr)) continue;

                        bool const wasNew = !addr_valid(&otheraddr[other]);
                        otheraddr[other] = snatchaddr;
                        slotgone[other] = 0;

                        // A fresh handshake on a slot that is already a live
                        // in-game player means that client restarted. Let the
                        // game drop the stale slot; withhold the 0xab so the
                        // client keeps handshaking and is re-admitted cleanly
                        // (with reset sequence counters) once the drop completes.
                        if (!wasNew && mmulti_reconnectnotify && mmulti_reconnectnotify(other))
                            break;

                        if (wasNew && mmulti_joinnotify)
                            mmulti_joinnotify((int)addr_get4(&snatchaddr));

                        //   short crc16ofs;       //offset of crc16
                        //   int icnt0;           //-1 (special packet for MMULTI.C's player collection)
                        //   ...
                        //   unsigned short crc16; //CRC16 of everything except crc16
                        k = 2;
                        *(int *)&pakbuf[k] = -1; k += 4;
                        pakbuf[k++] = 0xab;
                        pakbuf[k++] = (char)other;
                        pakbuf[k++] = (char)numplayers;
                        *(unsigned short *)&pakbuf[0] = (unsigned short)k;
                        *(unsigned short *)&pakbuf[k] = getcrc16(pakbuf,k); k += 2;

                        /*Addfaz NatFree Start*/
                        if (natfree && !nfCheckHF(other))
                        {
                            LOG_F(INFO, "natfree: heard from player %d", other);
                            HeardFrom[other] = 1;
                            HeardFrom2[other] = 1;
                            nfIncCP();
                        }
                        else
                        {
                            char abuf[80];
                            addr_to_str(&otheraddr[other], abuf, sizeof(abuf));
                            LOG_F(INFO, "mmulti: player %d connected! (%s)", other, abuf);
                        }
                        /*Addfaz NatFree End*/

                        netsend(other,pakbuf,k);
                        break;
                    }
                }
                else if ((pakbuf[k] == 0xab) && (myconnectindex != connecthead) && crc16ofs >= 9)
                {
                    // A match may use every slot: MAXPLAYERS slots, numbered from 0.
                    // This check used to refuse a slot count of MAXPLAYERS, so nobody
                    // could join a 16-slot host: its answer was dropped here, unseen.
                    if (((unsigned int)pakbuf[k+1] < (unsigned int)pakbuf[k+2]) &&
                            ((unsigned int)pakbuf[k+2] <= (unsigned int)MAXPLAYERS))
                    {
                        myconnectindex = (int)pakbuf[k+1];
                        numplayers = (int)pakbuf[k+2];

                        connecthead = 0;
                        for (i=0;i<numplayers-1;i++) connectpoint2[i] = i+1;
                        connectpoint2[numplayers-1] = -1;

                        otheraddr[connecthead] = snatchaddr;
                        netready = 1;

                        /*Addfaz NatFree Start*/
                        if (natfree)
                        {
                            LOG_F(INFO, "natfree: heard from player %d (head).", connecthead);
                            HeardFrom[connecthead] = 1;
                            HeardFrom2[connecthead] = 1;
                            nfIncCP();
                        }
                        /*Addfaz NatFree End*/
                    }
                }
            }
            // A player takes nothing from the host's stream before the host
            // has answered its handshake: what comes before is left over
            // from an earlier connection from this address (a game started
            // again on the same port), and would be taken for the new one's.
            else if (ic0 >= 0 && other != myconnectindex && crc16ofs >= k + 34
                     && (netready || networkmode != MMULTI_MODE_MS || myconnectindex == connecthead))
            {
                // Clamp the peer's acknowledged-count to what we've actually
                // sent. A peer can never have received more packets than we
                // transmitted, so ic0 > ocnt1 can only be a stale/duplicate
                // packet from a previous connection on this slot (e.g. a client
                // that restarted on the same slot mid-game). Honoring such an
                // ack would fast-forward our send cursor past packets the peer
                // never got, permanently deadlocking the reliable stream.
                if (ic0 > ocnt1[other]) ic0 = ocnt1[other];
                if (ocnt0[other] < ic0) ocnt0[other] = ic0;
                // Only messages still waiting for an ack (from ocnt0 on). An
                // older datagram (delayed or reordered on the way) carries an
                // older ic0, and its bits below ocnt0 name messages that were
                // acked long ago. Their ring slots (i & (FIFSIZ-1)) may hold a
                // newer message by now, i + FIFSIZ, once more than FIFSIZ
                // messages have been sent since ic0: a late join snapshot of
                // over 512 pieces. Clearing them marked that newer message as
                // received: it was never sent again, and the joiner waited for
                // it until it gave up ("no data from host").
                for (i=max(ic0,ocnt0[other]);i<min(ic0+256,ocnt1[other]);i++)
                    if (pakbuf[((i-ic0)>>3)+k]&(1<<((i-ic0)&7)))
                        opak[other][i&(FIFSIZ-1)] = 0;
                k += 32;

                messleng = (int)(*(unsigned short *)&pakbuf[k]); k += 2;
                while (messleng && messleng <= crc16ofs - k - 6)
                {
                    j = *(int *)&pakbuf[k]; k += 4;
                    if (j >= icnt0[other] && j - icnt0[other] < FIFSIZ && !ipak[other][j&(FIFSIZ-1)])
                    {
                        if (pakmemi+messleng+2 > PAKMEMSIZ) pakmemi = 1;
                        ipak[other][j&(FIFSIZ-1)] = pakmemi;
                        *(short *)&pakmem[pakmemi] = messleng;
                        memcpy(&pakmem[pakmemi+2],&pakbuf[k],messleng); pakmemi += messleng+2;
                    }
                    k += messleng;
                    messleng = (int)(*(unsigned short *)&pakbuf[k]); k += 2;
                }
            }
        }
    }

    //Return next valid packet from any player
    if (!bufptr) return(0);
    for (i=connecthead;i>=0;i=connectpoint2[i])
    {
        if (i != myconnectindex)
        {
            j = ipak[i][icnt0[i]&(FIFSIZ-1)];
            if (j)
            {
                messleng = *(short *)&pakmem[j];
                *retother = i; ipak[i][icnt0[i]&(FIFSIZ-1)] = 0; icnt0[i]++;
                if (messleng > capacity)
                    continue;
                memcpy(bufptr, &pakmem[j + 2], messleng);
                //printf("Recv: "); for(i=0;i<messleng;i++) printf("%02x ",bufptr[i]); printf("\n");

                /*Addfaz NatFree Start*/
                if (natfree && !HeardFrom2[nfCurrentPlayer] && i == nfCurrentPlayer)
                {
                    LOG_F(INFO, "natfree: heard from player %d.", i);
                    HeardFrom2[nfCurrentPlayer] = 1;
                    HeardFrom[nfCurrentPlayer] = 1;
                    nfIncCP();
                }
                /*Addfaz NatFree End*/

                return(messleng);
            }
        }
        if ((networkmode == MMULTI_MODE_MS) && (myconnectindex != connecthead)) break; //slaves in M/S mode only send to master
    }

    // Also deliver ordered packets from a late joiner not yet in the connect
    // list, so the host can hear it (readiness, name, GUID) during the transfer.
    if ((mmulti_extraslot >= 0) && (mmulti_extraslot != myconnectindex))
    {
        i = mmulti_extraslot;
        j = ipak[i][icnt0[i]&(FIFSIZ-1)];
        if (j)
        {
            messleng = *(short *)&pakmem[j];
            *retother = i; ipak[i][icnt0[i]&(FIFSIZ-1)] = 0; icnt0[i]++;
            if (messleng > capacity)
                return 0;
            memcpy(bufptr, &pakmem[j + 2], messleng);
            return(messleng);
        }
    }

    return(0);
}

int getexternaladdress(char *buffer, const char *host, int port)
{
    int bytes_sent, i=0, j=0;
    struct sockaddr_in dest_addr;
    struct hostent *h;
    const char *req = "GET / HTTP/1.0\r\n\r\n";
    const char *text = "Current IP Address: ";
    char tempbuf[1024], ipaddr[32];

    memset(buffer, 0, sizeof(ipaddr));

#ifdef _WIN32
    if (wsainitialized == 0)
    {
        WSADATA ws;

        if (WSAStartup(0x101,&ws) == SOCKET_ERROR)
        {
            LOG_F(ERROR, "mmulti: Winsock error in getexternaladdress() (%d)",errno);
            return(0);
        }
        wsainitialized = 1;
    }
#endif

    if ((h=gethostbyname(host)) == NULL)
    {
        LOG_F(ERROR, "mmulti: gethostbyname() error in getexternaladdress() (%d)", h_errno);
        return(0);
    }

    dest_addr.sin_addr.s_addr = ((struct in_addr *)(h->h_addr))->s_addr;
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(port);

    memset(&(dest_addr.sin_zero), '\0', 8);

    mysock = socket(PF_INET, SOCK_STREAM, 0);

    if (mysock == INVALID_SOCKET)
    {
        LOG_F(ERROR, "mmulti: socket() error in getexternaladdress() (%d)", errno);
        return(0);
    }

    if (connect(mysock, (struct sockaddr *)&dest_addr, sizeof(struct sockaddr)) == SOCKET_ERROR)
    {
        LOG_F(ERROR, "mmulti: connect() error in getexternaladdress() (%d)", errno);
        return(0);
    }

    bytes_sent = send(mysock, req, strlen(req), 0);
    if (bytes_sent == SOCKET_ERROR)
    {
        LOG_F(ERROR, "mmulti: send() error in getexternaladdress() (%d)", errno);
        return(0);
    }

    // LOG_F(INFO, "mmulti: sent %d bytes", bytes_sent);
    recv(mysock, (char *)&tempbuf, sizeof(tempbuf), 0);
    closesocket(mysock);
    j = Bstrlen(text);
    for (i=Bstrlen(tempbuf);i>0;i--)
        if (!Bstrncmp(&tempbuf[i], text, j))
        {
            i += j;
            j = 0;
            while (isdigit(tempbuf[i]) || (tempbuf[i] == '.'))
            {
                ipaddr[j] = tempbuf[i];
                i++, j++;
            }
            ipaddr[j++] = '\0';
            break;
        }
    Bmemcpy(buffer,&ipaddr,j);
    return(1);
}
