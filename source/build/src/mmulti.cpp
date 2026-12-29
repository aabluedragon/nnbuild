// mmulti: the network layer of Duke Nukem 3D, Shadow Warrior and Exhumed.
//
// It gives the game numbered player slots and, per slot, reliable messages
// that arrive in the order they were sent. Since release 1.0.7 it does that on
// enet (enet.h, the same library Blood and Redneck Rampage play over) instead
// of its own acknowledgement and resend scheme. What the game sees is
// unchanged (mmulti.h); see NETCODE.md section 1 for how slots, enet peers
// and the handshake fit together.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "build.h"
#include "nnbskin.h"
#include "../../glue/nnbbots.h"
#include "compat.h"
#include "../../glue/nnbzpfields.h"
#include "baselayer.h"
#include "renderlayer.h"
#include "mmulti.h"
#include "osd.h"
#include "enet.h"
#include "nnbspectator.h"
#include "enet_budget.h"
#include "enet_webnet.h"
#include "webnet.h"
#include "webnet_frag.h"

#include <chrono>
#include <deque>

#if !defined _WIN32 && !defined __EMSCRIPTEN__
#include <ifaddrs.h>   // local interfaces, for order-independent peer-to-peer
#endif

#ifdef KSFORBUILD
# define printf initprintf
#endif

#define MAXPLAYERS 16
// The largest message mmulti_getpacket hands out unless told otherwise.
#define MAXPAKSIZ 8192

// A clock in milliseconds that only goes forward.
static uint64_t net_clock_ms(void)
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int mmulti_portablesnapshot;

#ifdef __EMSCRIPTEN__
// ---- The web build ----------------------------------------------------------
// A web page cannot send UDP. The web build is only ever a player, and its one
// connection, to the host, is made and held by the page (platform/web/
// webnet-lib.js) as a WebTransport session or a WebRTC data channel. The host
// speaks both on its UDP port (webnet.h). enet's socket calls go through the
// functions below (enet.cpp, enet.h).
extern "C"
{
// kind: 0 picks one, 1 WebRTC, 2 WebTransport, 3 a WebSocket bridge used for tests.
void nnb_webnet_open(const char *host, int port, int kind, const unsigned char *rtcCertHash,
                     const unsigned char *wtCertHashes, int wtCertHashCount);
int nnb_webnet_state(void);
int nnb_webnet_send(const void *data, int size);
int nnb_webnet_recv(void *data, int capacity);   // one datagram, or 0
}

#include <time.h>
#include "webnet_certs_hashes.inc"

#include <emscripten.h>
#include "nnbwebwait.h"
#include "nnbwebjoin.h"

// The certificates a host shows a page (webnet.h): the one of the current
// 10-day window and, as clocks differ, those of the windows on either side.
void mmulti_webcerts(const unsigned char **rtcHash, const unsigned char **wtHashes, int *wtCount)
{
    int64_t const window = ((int64_t)time(NULL) - WEBNET_WT_CERT_BASE) / WEBNET_WT_CERT_PERIOD;
    int first = (int)window - 1, count = 3;
    if (first < 0) { count += first; first = 0; }
    if (first + count > WEBNET_WT_CERT_COUNT) count = WEBNET_WT_CERT_COUNT - first;
    if (count < 0) count = 0;
    *rtcHash = webnet_rtc_cert_sha256;
    *wtHashes = count ? webnet_wt_cert_sha256[first] : nullptr;
    *wtCount = count;
}

static char webHostSpec[256];            // the host's address as the player gave it
static int webKind = -1;                 // which kind of connection was asked for (/w<n>), -1 none
static uint16_t webNextNumber;
static webnet_frag_receiver *webPieces;  // made when the first cut-up datagram arrives
static int webHostKnown;                 // the host has said what kind of program it is, and it is ours

#ifdef __EMSCRIPTEN__
void mmulti_webrestart(const char *what, const char *value)
{
    EM_ASM({ Module['nnbRestart'](UTF8ToString($0), UTF8ToString($1)); }, what, value ? value : "");

    // The page is on its way out. Nothing more of the game may run.
    for (;;)
        nnb_webWait(1000);
}
#endif

bool g_webJoining;

void nnb_webJoinProgress(int percent, const char *download, bool loading)
{
    if (!g_webJoining)
        return;

    EM_ASM({
        if (Module['nnbJoinSync']) Module['nnbJoinSync']($0, $1 ? UTF8ToString($1) : '', !!$2);
    }, percent, download, loading);
}

void nnb_webJoinPlaying()
{
    g_webJoining = false;
    EM_ASM({ if (Module['nnbJoinTransport']) Module['nnbJoinTransport'](null); });
}

static int webclient_read(char *dabuf, int bufsiz)
{
    if (g_webJoining && EM_ASM_INT({ return Module['nnbCancelJoin'] ? 1 : 0; }))
        mmulti_webrestart("menu", "");
    uint8_t raw[WEBNET_MAX_DATAGRAM + 64];

    for (;;)
    {
        int const size = nnb_webnet_recv(raw, sizeof(raw));
        if (size <= 0)
            return 0;

        int got = 0;
        auto const take = [&](const uint8_t *game, size_t length) {
            if (length && (int)length <= bufsiz)
            {
                memcpy(dabuf, game, length);
                got = (int)length;
            }
        };

        if (raw[0] == WEBNET_FRAG_HELLO)
        {
            if (size >= 2 && raw[1] != sizeof(void *) && mmulti_portablesnapshot)
                printf("mmulti: the host is a %d-bit program; this game's match reads the same here\n", raw[1] * 8);
            else if (size >= 2 && raw[1] != sizeof(void *))
            {
                if (EM_ASM_INT({ return Module['nnbCanRun']($0) ? 1 : 0; }, raw[1] * 8))
                {
                    // The host is the other kind of program. The page loads the
                    // other web build and comes back (platform/web/index.html).
                    printf("mmulti: the host is a %d-bit program; loading the %d-bit web build\n", raw[1] * 8, raw[1] * 8);
                    mmulti_webrestart("bits", raw[1] == 8 ? "64" : "32");
                }
                // This browser cannot run the other build. It can still join
                // a match that has not started; a running one it cannot, and
                // gives up here, before it has taken a player's place.
                if (size >= 3 && raw[2])
                {
                    printf("mmulti: the match is running on a %d-bit host; this browser cannot join it\n", raw[1] * 8);
                    mmulti_webrestart("menu", "This browser cannot join a running match.");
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
// address into the host and the port.
static void webclient_split(const char *spec, char *host, int hostsize, int *port)
{
    Bstrncpyz(host, spec, hostsize);

    if (host[0] == '[')
    {
        char *end = strchr(host, ']');
        if (end)
        {
            if (end[1] == ':')
                *port = atoi(end + 2);
            *end = 0;
            memmove(host, host + 1, strlen(host));
        }
    }
    else
    {
        char *colon = strrchr(host, ':');
        if (colon && strchr(host, ':') == colon)   // exactly one colon: a port follows
        {
            *port = atoi(colon + 1);
            *colon = 0;
        }
    }
}

// Asks the page to connect.
static void webclient_open(const char *spec, int defaultPort)
{
    char host[256];
    int port = defaultPort;
    webclient_split(spec, host, sizeof(host), &port);

    const unsigned char *rtc, *wt;
    int count;
    mmulti_webcerts(&rtc, &wt, &count);
    webHostKnown = 0;
    nnb_webnet_open(host, port, webKind < 0 ? 0 : webKind, rtc, wt, count);

    // The browser may need to try both WebTransport and WebRTC. Keep
    // yielding until one has delivered the host's greeting. Only then can
    // we check snapshot compatibility and start the game's ENet timeout.
    uint64_t const opened = net_clock_ms();
    while (nnb_webnet_state() == 1 && net_clock_ms() - opened < 20000)
    {
        if (EM_ASM_INT({ return Module['nnbCancelJoin'] ? 1 : 0; }))
            mmulti_webrestart("menu", "");
        nnb_webWait(8);
    }
    if (EM_ASM_INT({ return Module['nnbCancelJoin'] ? 1 : 0; }))
        mmulti_webrestart("menu", "");
    if (nnb_webnet_state() == 2)
        webclient_read(nullptr, 0);
    if (!webHostKnown)
        mmulti_webrestart("menu", "Could not connect to the server.");
    g_webJoining = true;
    nnb_webJoinProgress(-1);
}

// The page's connection as enet's socket (enet.cpp): one connection to the
// host, carrying whole enet datagrams.
void webclient_enet_open(const char *spec, int defaultPort, int kind)
{
    webKind = kind;
    webclient_open(spec, defaultPort);
}

int webclient_enet_send(const void *data, int size)
{
    return webnet_frag_send(&webNextNumber, data, (size_t)size,
                            [](const uint8_t *out, size_t length) { nnb_webnet_send(out, (int)length); });
}

int webclient_enet_read(void *data, int capacity)
{
    return webclient_read((char *)data, capacity);
}
#endif

// ---------------------------------------------------------------------------
// What every machine agrees on.
// ---------------------------------------------------------------------------

int networkmode = -1;
int myconnectindex, numplayers, mmulti_dedicated;
int connecthead, connectpoint2[NNB_MAX_SLOTS];
char syncstate = 0;
int natfree;   // -stun: a peer-to-peer player may come from another port than listed

#define NETPORT 0x5bd9

// ---------------------------------------------------------------------------
// The enet side.
//
// One enet host per program, bound to the game port. Each player slot is one
// enet peer. Reliable game messages use channel 0. Unsequenced snapshots
// use channel 1, with reliable stream keys on channel 2 when negotiated.
// The first byte of a reliable packet says what
// it is: MSG_GAME (the game's message follows) or MSG_CONTROL (mmulti's own:
// the host telling a player its slot).
//
// A player connecting puts CONNECT_MAGIC, the protocol number and, in
// peer-to-peer mode, its own slot into enet's connect data. A host refuses a
// different protocol number (DISC_VERSION), and the player reports it
// (mmulti_connecterror).
// ---------------------------------------------------------------------------

#define NET_PEERS     64     // enet peers: players, and connections still being let go
enum { NET_GAME, NET_SNAPSHOTS, NET_KEYS, NET_FILES, NET_CHANNELS };
// The largest datagram enet builds. A datagram larger than the path's MTU is
// cut into IP fragments, and many internet paths drop fragments altogether:
// one measured path lost every datagram above about 1400 bytes over IPv4 and
// IPv6. 1200 fits the smallest MTU an IPv6 path may have (1280) with room for
// the IP and UDP headers and a tunnel's own. enet cuts a larger message into
// pieces of this size itself. (The web build keeps to 1099: enet.h.)

enum { MSG_GAME = 0, MSG_CONTROL = 1 };
enum
{
    CTRL_ASSIGN = 0xab, // host -> player: [CTRL_ASSIGN][slot][slot count][protocol][dedicated]
    CTRL_QUEUE = 0xac,  // full host -> player: [CTRL_QUEUE][one-based place]. Ignored by older clients.
    CTRL_WAIT = 0xad,   // slot reserved, still waiting for the starting roster
};

#define CONNECT_MAGIC 0x4e42u   // "NB"
enum
{
    DISC_NONE = 0,
    DISC_VERSION = 0x4e420001,   // another protocol number
    DISC_BANNED,
    DISC_NOTOURS,                // not a player of this match
    DISC_DROPPED,                // the game dropped the player (mmulti_dropslot)
    DISC_CLOSED,                 // match in progress with no late join
    DISC_SHUTDOWN,               // clean server shutdown
};

// How long enet keeps a connection that has gone silent. The games decide
// for themselves much sooner (a host drops a player after 5 seconds of
// silence); this only has to be longer than any wait they allow, such as a
// host loading a level, so that a connection is never lost under them.
static uint32_t timeoutmin = 60000, timeoutmax = 120000;

static ENetHost *nethost;

// A message is put on the wire at once, unless the last datagrams went out less
// than 1000/packetrate ms ago; then it goes with the next mmulti_getpacket call
// (the "packetrate" console command).
int packetrate = 250;
static uint64_t lastflush;
static int myport = NETPORT, netready = 0;
static int enetstarted;
static int mmdebug;   // NNB_MMDEBUG: log connection events

// Per enet peer (index into nethost->peers).
enum { PEER_FREE = -3, PEER_IGNORE = -2, PEER_PENDING = -1 };   // or a slot number
static int peerslot[NET_PEERS];
static int peerclaim[NET_PEERS];     // the slot a peer-to-peer player says it has (0xff: none)
static int peerinflight[NET_PEERS];  // reliable messages handed to enet and not yet acknowledged
static uint64_t nextTicket, waitTicket[NET_PEERS];
static int lastPosition[NET_PEERS];

// Per slot.
static ENetPeer *slotpeer[MAXPLAYERS];                 // its connection (possibly still being made)
static char slotlive[MAXPLAYERS];                      // a player holds it (mmulti_slotconnected)
static char slotgone[MAXPLAYERS];                      // its connection has ended (mmulti_slotgone)
static uint8_t slotFileReply[MAXPLAYERS][6];           // one outstanding offer per connection
static bool slotHasReply[MAXPLAYERS];
static std::deque<ENetPacket *> slotin[MAXPLAYERS];    // arrived, not yet taken by the game
static std::deque<ENetPacket *> slotstream[MAXPLAYERS];   // ... on the lane that may lose some (mmulti_getstream)
enum { NET_STREAM_MAX = 256 };                          // of them kept for a game that does not take them
static std::deque<ENetPacket *> slotout[MAXPLAYERS];   // waiting for the connection to open
static uint64_t slotconnecttry[MAXPLAYERS];            // when a connection to it was last started
#define NET_SLOTOUT_MAX 8192

static uint64_t lastpendingtry, lastpunch, lastprobe;

static int peerindex(const ENetPeer *peer) { return (int)(peer - nethost->peers); }

// ---------------------------------------------------------------------------
// Addresses (IPv4 + IPv6). Every peer is held as an IPv6 socket address; IPv4
// peers as IPv4-mapped addresses (::ffff:a.b.c.d), as enet's dual-stack socket
// gives them. sin6_family == 0 marks an empty slot. The ban and display code
// that still thinks in 32-bit IPv4 goes through addr_get4() (the mapped IPv4,
// or 0 for a real IPv6 peer).
// ---------------------------------------------------------------------------
static struct sockaddr_in6 otheraddr[MAXPLAYERS];

static inline int addr_valid(const struct sockaddr_in6 *a) { return a->sin6_family != 0; }
static inline void addr_clear(struct sockaddr_in6 *a) { memset(a, 0, sizeof(*a)); }

static inline int addr_eq(const struct sockaddr_in6 *a, const struct sockaddr_in6 *b)
{
    return a->sin6_family && b->sin6_family && a->sin6_port == b->sin6_port
        && !memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr));
}
static inline int addr_eq_ip(const struct sockaddr_in6 *a, const struct sockaddr_in6 *b)
{
    return a->sin6_family && b->sin6_family
        && !memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr));
}

static void addr_set4(struct sockaddr_in6 *a, unsigned int ip4_netorder, unsigned short port_netorder)
{
    memset(a, 0, sizeof(*a));
    a->sin6_family = AF_INET6;
    a->sin6_port = port_netorder;
    a->sin6_addr.s6_addr[10] = 0xff;
    a->sin6_addr.s6_addr[11] = 0xff;
    memcpy(&a->sin6_addr.s6_addr[12], &ip4_netorder, 4);
}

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
        inet_ntop(AF_INET6, &a->sin6_addr, h, sizeof(h));
        Bsnprintf(out, outsize, "[%s]:%u", h, (unsigned)ntohs(a->sin6_port));
    }
}

static void addr_from_enet(const ENetAddress *e, struct sockaddr_in6 *a)
{
    memset(a, 0, sizeof(*a));
    a->sin6_family = AF_INET6;
    a->sin6_port = htons(e->port);
    memcpy(&a->sin6_addr, &e->host, sizeof(a->sin6_addr));
    a->sin6_scope_id = e->sin6_scope_id;
}

static void addr_to_enet(const struct sockaddr_in6 *a, ENetAddress *e)
{
    memset(e, 0, sizeof(*e));
    memcpy(&e->host, &a->sin6_addr, sizeof(e->host));
    e->port = ntohs(a->sin6_port);
    e->sin6_scope_id = (enet_uint16)a->sin6_scope_id;
}

// Resolve a peer spec into an IPv4-mapped-or-IPv6 endpoint. Accepts
// "a.b.c.d[:port]", "[ip:v6::addr][:port]", "host.name[:port]", and a bare
// IPv6 literal (colons, no brackets) with the default port.
static int resolve_peer(const char *spec, unsigned short defport_netorder, struct sockaddr_in6 *out)
{
#ifdef __EMSCRIPTEN__
    UNREFERENCED_PARAMETER(spec);
    UNREFERENCED_PARAMETER(defport_netorder);
    UNREFERENCED_PARAMETER(out);
    return 0;
#else
    char host[256] = "";
    char port[16] = "";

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
            Bstrncpyz(host, spec, sizeof(host));
    }

    // Windows answers no lookup before Winsock is started, and enet starts it
    // only in netinit, after the command line's addresses are looked up here:
    // a Windows player's "-net /n0 <host>" lost its host and the program waited
    // as a host itself (release 1.0.7). Start enet (Winsock) first.
    if (!enetstarted && enet_initialize() == 0)
        enetstarted = 1;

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
#endif
}

// Sends one datagram outside enet's connections from the game socket (a
// hole-punch, a message to the lobby, an answer to a probe). A web page can
// send nothing but its one connection.
static int net_sendraw(const struct sockaddr_in6 *dst, const void *buf, int len)
{
#ifdef __EMSCRIPTEN__
    UNREFERENCED_PARAMETER(dst);
    UNREFERENCED_PARAMETER(buf);
    UNREFERENCED_PARAMETER(len);
    return 0;
#else
    if (!nethost || !addr_valid(dst)) return 0;
    ENetAddress a;
    addr_to_enet(dst, &a);
    ENetBuffer b;
    b.data = const_cast<void *>(buf);
    b.dataLength = (size_t)len;
    return enet_socket_send(nethost->socket, &a, &b, 1) > 0;
#endif
}

// --clientport <port>: the UDP port of a player who joins, when the -net
// words have no /p (the same as /p<port> there). A host keeps its own port.
static int clientportasked;

void mmulti_setclientport(int port)
{
    clientportasked = (port > 1024 && port < 65535) ? port : 0;
    if (port && !clientportasked)
        LOG_F(WARNING, "--clientport %d: a port must be from 1025 to 65534", port);
}

int mmulti_clientport(void)
{
    return clientportasked;
}

// ---------------------------------------------------------------------------
// Players in web browsers (host side, webnet.h): enet.cpp's socket hooks
// carry them on enet's socket, as for Blood and Redneck Rampage.
// ---------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------
// Older programs.
//
// Releases up to 1.0.6 spoke mmulti's own protocol: a player opened with a
// 9-byte "0xaa" datagram and the host answered "0xab" with its slot. enet
// cannot read that, so such a player would wait for an answer forever. The
// host recognises it and answers in the old protocol with one message of the
// game's choosing (mmulti_setlegacyreject): one that makes the older program
// stop with "different version". The other way round, an older host never
// answers a new player's enet connection; the player finds out with the
// lobby's probe question (MMULTI_PROBE_*), which every release answers, and
// stops with mmulti_connecterror().
// ---------------------------------------------------------------------------

static unsigned char legacymsg[64];
static int legacylen;
static struct { struct sockaddr_in6 addr; uint64_t when; } legacyseen[8];
static uint64_t legacylogged;

void mmulti_setlegacyreject(const unsigned char *msg, int len)
{
    legacylen = (msg && len > 0 && len <= (int)sizeof(legacymsg)) ? len : 0;
    if (legacylen)
        memcpy(legacymsg, msg, legacylen);
}

// A datagram of the old protocol: [u16 offset of crc][int count]...[u16 crc16].
static int legacy_isdatagram(const uint8_t *data, int len)
{
    if (len < 9) return 0;
    int const crcofs = data[0] | (data[1] << 8);
    if (crcofs < 7 || crcofs + 2 != len) return 0;
    return getcrc16(data, crcofs) == (uint16_t)(data[crcofs] | (data[crcofs + 1] << 8));
}

static void legacy_put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void legacy_put32(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

// Answers an older player: "you are player 1 of 2", then the game's message as
// the first message of the host's stream. The older program takes both and
// reads the message as it reads any other from the host.
static void legacy_answer(const struct sockaddr_in6 *to)
{
    uint8_t p[128];
    int k = 2;
    legacy_put32(&p[k], -1); k += 4;
    p[k++] = 0xab;
    p[k++] = 1;
    p[k++] = 2;
    legacy_put16(&p[0], k);
    legacy_put16(&p[k], getcrc16(p, k)); k += 2;
    net_sendraw(to, p, k);

    k = 2;
    legacy_put32(&p[k], 0); k += 4;
    memset(&p[k], 0, 32); k += 32;
    legacy_put16(&p[k], legacylen); k += 2;
    legacy_put32(&p[k], 0); k += 4;
    memcpy(&p[k], legacymsg, legacylen); k += legacylen;
    legacy_put16(&p[k], 0); k += 2;
    legacy_put16(&p[0], k);
    legacy_put16(&p[k], getcrc16(p, k)); k += 2;
    net_sendraw(to, p, k);
}

// The player's side: what the probes found out about the host.
static uint8_t probenonce[4];
static int probelegacy, probeours;
static const char *connecterror;
static const char *hostClosed;
static uint64_t hostHeard, hostPoll;

const char *mmulti_connecterror(void)
{
    return connecterror;
}

static int queuePosition;
int mmulti_queueposition(void) { return queuePosition; }

static void net_queueposition(int position)
{
    if (position == queuePosition)
        return;
    queuePosition = position;
    char msg[100];
    if (position < 0)
    {
        Bstrcpy(msg, "Connected. Waiting for the host to start the match.");
        LOG_F(INFO, "%s", msg);
    }
    else if (position)
    {
        Bsnprintf(msg, sizeof(msg), "Server full. Waiting for a free slot. Queue position: %d", position);
        LOG_F(INFO, "%s", msg);
    }
#ifdef __EMSCRIPTEN__
    EM_ASM({ if (Module['nnbJoinQueue']) Module['nnbJoinQueue'](Math.max(0, $0), $0 < 0); }, position);
#else
    startwin_settitle(position ? msg : apptitle);
#endif
}

static int net_imhost(void) { return myconnectindex == connecthead; }

static int net_freeslots(void)
{
    int freeSlots = 0;
    for (int i = 1; i < numplayers; i++)
        if (!slotlive[i] && !nnbots::controls(i) && !addr_valid(&otheraddr[i])) freeSlots++;
    return freeSlots;
}

// Sees every datagram that arrives on the game socket before enet does.
// Returns 1 for one it has dealt with: those are not enet's.
static int ENET_CALLBACK net_intercept(ENetHost *host, void *event)
{
    UNREFERENCED_PARAMETER(event);
    const uint8_t *const data = host->receivedData;
    int const len = (int)host->receivedDataLength;
    struct sockaddr_in6 from;
    addr_from_enet(&host->receivedAddress, &from);

    if (len >= 4 && !memcmp(data, MMULTI_PROBE_QUERY, 4))
    {
        // "Are you there?" (mmulti.h). Only the host answers; no slot is used.
        // Eight bytes: the question of every release, answered as always.
        // Nine: the same from this release on, whose answer also carries the
        // protocol number (one byte more than the question).
        if (net_imhost() && (len == 8 || len == 9))
        {
            uint8_t reply[10];
            memcpy(reply, MMULTI_PROBE_REPLY, 4);
            memcpy(reply + 4, data + 4, 4);
            reply[8] = (uint8_t)net_freeslots();
            reply[9] = MMULTI_PROTOCOL;
            net_sendraw(&from, reply, len == 8 ? 9 : 10);
        }
        return 1;
    }

    if (len >= 4 && !memcmp(data, MMULTI_PROBE_REPLY, 4))
    {
        if (len >= 9 && !memcmp(data + 4, probenonce, 4))
        {
            if (len == 9) probelegacy++;
            else if (len == 10) probeours++;
        }
        return 1;
    }

    // Hole-punches ("NBPH") and the lobby's own messages ("NBMS") on the game port.
    if (len >= 4 && data[0] == 'N' && data[1] == 'B' && (!memcmp(data, "NBPH", 4) || !memcmp(data, "NBMS", 4)))
        return 1;

    // An older program's datagram (see above).
    if (net_imhost() && legacy_isdatagram(data, len))
    {
        int const count = (int)(data[2] | (data[3] << 8) | (data[4] << 16) | ((unsigned)data[5] << 24));
        uint64_t const now = net_clock_ms();
        int known = -1;
        for (int i = 0; i < (int)ARRAY_SIZE(legacyseen); i++)
            if (addr_eq(&legacyseen[i].addr, &from) && now - legacyseen[i].when < 60000)
                known = i;

        if (count == -1 && len == 9 && data[6] == 0xaa)
        {
            if (known < 0)
            {
                known = 0;
                for (int i = 1; i < (int)ARRAY_SIZE(legacyseen); i++)
                    if (legacyseen[i].when < legacyseen[known].when) known = i;
                legacyseen[known].addr = from;
            }
            legacyseen[known].when = now;
        }
        else if (count < 0 || known < 0)
            return 0;

        if (now - legacylogged >= 5000)
        {
            legacylogged = now;
            char abuf[80];
            addr_to_str(&from, abuf, sizeof(abuf));
            LOG_F(WARNING, "mmulti: %s runs an older version of NNBuild (before enet networking); %s",
                  abuf, legacylen ? "told it so" : "it cannot join");
        }
        if (legacylen)
            legacy_answer(&from);
        return 1;
    }

    return 0;
}

// ---------------------------------------------------------------------------
// Messages.
// ---------------------------------------------------------------------------

static void ENET_CALLBACK net_packet_freed(void *packet)
{
    intptr_t const idx = (intptr_t)((ENetPacket *)packet)->userData;
    if (idx >= 0 && idx < NET_PEERS && peerinflight[idx] > 0)
        peerinflight[idx]--;
}

// Gives enet a message for a connection that is open.
static void net_handover(ENetPeer *peer, ENetPacket *packet, bool key = false)
{
    int const idx = peerindex(peer);
    packet->userData = (void *)(intptr_t)idx;
    packet->freeCallback = net_packet_freed;
    peerinflight[idx]++;
    // ENet negotiates the smaller channel count. An older endpoint still
    // gets the identical bytes on the original reliable channel.
    int const channel = key && peer->channelCount > NET_KEYS ? NET_KEYS : NET_GAME;
    if (enet_peer_send(peer, channel, packet) < 0)
        enet_packet_destroy(packet);   // (the callback counts it off again)
}

static void net_clearqueue(std::deque<ENetPacket *> &q)
{
    for (ENetPacket *p : q)
        enet_packet_destroy(p);
    q.clear();
}

static void net_sendqueued(int slot)
{
    ENetPeer *const peer = slotpeer[slot];
    if (!peer || peer->state != ENET_PEER_STATE_CONNECTED)
        return;
    while (!slotout[slot].empty())
    {
        ENetPacket *const p = slotout[slot].front();
        slotout[slot].pop_front();
        net_handover(peer, p);
    }
}

static void net_flush(void)
{
    if (nethost)
        enet_host_flush(nethost);
}

static void net_peer_setup(ENetPeer *peer)
{
    enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, timeoutmin, timeoutmax);
    // enet slows a connection down when its round trip grows. The games send
    // little, and a late join's state or a mod file has to arrive in seconds
    // even on a line that loses and reorders packets: never slow down.
    enet_peer_throttle_configure(peer, ENET_PEER_PACKET_THROTTLE_INTERVAL, ENET_PEER_PACKET_THROTTLE_ACCELERATION, 0);
}

// Lets a connection go. Messages already given to enet still go out first
// (a kick's reason); nothing more is taken from it.
static void net_letgo(ENetPeer *peer, enet_uint32 why)
{
    if (!peer) return;
    peerslot[peerindex(peer)] = PEER_IGNORE;
    if (peer->state == ENET_PEER_STATE_CONNECTED)
    {
        enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, 3000, 5000);
        enet_peer_disconnect_later(peer, why);
    }
    else
        enet_peer_reset(peer);
}

// ---------------------------------------------------------------------------
// Taking players in.
// ---------------------------------------------------------------------------

static void net_slotlist(void)
{
    connecthead = 0;
    if (net_imhost())
        mmulti_dedicated = g_forceHeadless && networkmode == MMULTI_MODE_MS;
    for (int i = 0; i < numplayers - 1; i++) connectpoint2[i] = i + 1;
    connectpoint2[numplayers - 1] = -1;
}

// The game registers these so mmulti can enforce the ban list when a player
// connects and report join attempts, without knowing the game's ban policy.
static int  (*mmulti_bancheck)(int ip);
static void (*mmulti_joinnotify)(int ip);
// Returns nonzero if a new connection from the address of a player already in
// the match is that player's program started again: the game drops the old
// slot, and mmulti keeps the new connection waiting until it has.
static int  (*mmulti_reconnectnotify)(int slot);

// A host whose match has started and takes no players in while it runs
// (no --latejoin) refuses new connections and says why, so the player is not
// left waiting for a match that will never take it (a player who timed out
// and started again, say).
static int joinclosed;

void mmulti_setclosed(int closed)
{
    joinclosed = closed;
}

void mmulti_setcallbacks(int (*bancheck)(int ip), void (*joinnotify)(int ip), int (*reconnectnotify)(int slot))
{
    mmulti_bancheck = bancheck;
    mmulti_joinnotify = joinnotify;
    mmulti_reconnectnotify = reconnectnotify;
}

int mmulti_markgone(int slot)
{
    // In the lobby a retried connection can still take the original place.
    // Once playing, the new process needs a roster and a fresh snapshot.
    if (!netready || networkmode != MMULTI_MODE_MS || (unsigned)slot >= MAXPLAYERS)
        return 0;
    slotgone[slot] = 1;
    return 1;
}

static void net_sendassignment(ENetPeer *peer, int slot)
{
    uint8_t assignment[] = { MSG_CONTROL, CTRL_ASSIGN, (uint8_t)slot, (uint8_t)numplayers,
                             MMULTI_PROTOCOL, (uint8_t)mmulti_dedicated };
    net_handover(peer, enet_packet_create(assignment, sizeof(assignment), ENET_PACKET_FLAG_RELIABLE));
}

// A connection that has come in (to the host, or to a peer-to-peer player
// from a player after it in the order) gets its slot. It stays waiting
// (PEER_PENDING) while there is none for it, and is asked again later.
static void net_tryassign(ENetPeer *peer)
{
    int const idx = peerindex(peer);
    struct sockaddr_in6 from;
    addr_from_enet(&peer->address, &from);
    char abuf[80];
    addr_to_str(&from, abuf, sizeof(abuf));

    if (net_imhost() && mmulti_bancheck && mmulti_bancheck((int)addr_get4(&from)))
    {
        net_letgo(peer, DISC_BANNED);
        return;
    }

    if (net_imhost() && joinclosed && networkmode == MMULTI_MODE_MS)
    {
        LOG_F(INFO, "mmulti: %s connected, but the match takes no players in while it runs", abuf);
        net_letgo(peer, DISC_CLOSED);
        return;
    }

    int slot = -1;
    if (networkmode == MMULTI_MODE_P2P)
    {
        // Every player's address is known from the start; the player names its
        // slot. With -stun the port may differ from the listed one (a router
        // changed it).
        int const claim = peerclaim[idx];
        if (claim < numplayers && claim != myconnectindex && addr_valid(&otheraddr[claim])
            && (addr_eq(&otheraddr[claim], &from) || (natfree && addr_eq_ip(&otheraddr[claim], &from))))
            slot = claim;
        for (int i = 0; slot < 0 && i < numplayers; i++)
            if (i != myconnectindex && addr_eq(&otheraddr[i], &from))
                slot = i;
        // The host also takes a player for a slot nobody was listed for
        // (/n1:<count>).
        for (int i = 1; slot < 0 && net_imhost() && i < numplayers; i++)
            if (!slotlive[i] && !nnbots::controls(i) && !addr_valid(&otheraddr[i]))
                slot = i;
        if (slot < 0)
        {
            if (!net_imhost())
            {
                LOG_F(WARNING, "mmulti: %s is not a player of this match", abuf);
                net_letgo(peer, DISC_NOTOURS);
            }
            return;
        }
    }
    else
    {
        // The slot this address already holds, if any, before a free one: a
        // slot freed meanwhile comes first in the list, and the same player
        // would then hold two.
        int sameslot = 0;
        for (int i = 1; i < numplayers; i++)
            if (slotlive[i] && addr_eq(&otheraddr[i], &from)) { sameslot = i; break; }

        for (int other = (sameslot ? sameslot : 1); other < numplayers; other++)
        {
            if (nnbots::controls(other) || (slotlive[other] && !addr_eq(&otheraddr[other], &from))) continue;
            slot = other;
            break;
        }
        // Keep reconnects to an occupied slot working. For everyone else,
        // admission is by arrival, even when ENet reuses a lower peer index.
        // A connected player with no slot is waiting, not an unreachable
        // host. Tell it once and again only when its position changes.
        if (!sameslot)
        {
            int place = 1;
            for (int i = 0; i < NET_PEERS; ++i)
                if (peerslot[i] == PEER_PENDING && waitTicket[i]
                    && (!waitTicket[idx] || waitTicket[i] < waitTicket[idx]))
                    ++place;
            if (slot < 0 || place > 1)
            {
                if (!waitTicket[idx])
                {
                    waitTicket[idx] = ++nextTicket;
                    // A closed tab must not hold up the queue for the
                    // much longer timeout allowed while loading a level.
                    enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, 5000, 10000);
                }
                if (lastPosition[idx] != place)
                {
                    uint8_t notice[] = { MSG_CONTROL, CTRL_QUEUE, (uint8_t)place };
                    ENetPacket *const p = enet_packet_create(notice, sizeof(notice), ENET_PACKET_FLAG_RELIABLE);
                    if (p)
                    {
                        net_handover(peer, p);
                        lastPosition[idx] = place;
                        net_flush();
                    }
                }
                return;
            }
        }
    }

    bool const wasNew = !addr_valid(&otheraddr[slot]);

    if (slotlive[slot] && slotpeer[slot] != peer)
    {
        // A player of the match connects again from the same address: its
        // program started again. The game drops the old slot first, if it
        // wants to; until then this connection waits.
        if (net_imhost() && mmulti_reconnectnotify && mmulti_reconnectnotify(slot))
            return;
        // Otherwise the new connection takes the slot over. The old one's
        // program is gone, and so is what was on its way.
        net_letgo(slotpeer[slot], DISC_DROPPED);
        slotpeer[slot] = NULL;
        net_clearqueue(slotin[slot]);
    }

    if (wasNew && net_imhost() && mmulti_joinnotify)
        mmulti_joinnotify((int)addr_get4(&from));

    if (waitTicket[idx])
        enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, timeoutmin, timeoutmax);
    NNB_ForgetSkin(slot);
    slotHasReply[slot] = false;
    slotpeer[slot] = peer;
    peerslot[idx] = slot;
    slotlive[slot] = 1;
    slotgone[slot] = 0;
    otheraddr[slot] = from;

    if (net_imhost() && networkmode == MMULTI_MODE_MS && !netready)
    {
        // A client starts its map/roster timers as soon as it receives
        // CTRL_ASSIGN. Keep it in the lobby until the host can answer.
        uint8_t wait[] = { MSG_CONTROL, CTRL_WAIT };
        net_handover(peer, enet_packet_create(wait, sizeof(wait), ENET_PACKET_FLAG_RELIABLE));
        enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, 5000, 10000);
    }
    else if (net_imhost())
        net_sendassignment(peer, slot);
    net_sendqueued(slot);
    net_flush();

    LOG_F(INFO, "mmulti: player %d connected! (%s)", slot, abuf);
}

// Starts a connection to a slot: a player to its host, or a peer-to-peer
// player to one before it in the order.
static void net_connect(int slot)
{
    if (!nethost || slotpeer[slot] || !addr_valid(&otheraddr[slot]))
        return;
    slotconnecttry[slot] = net_clock_ms();

    ENetAddress a;
#ifdef __EMSCRIPTEN__
    // The page connects by the text of the address (it may be a name only the
    // browser can look up).
    char host[256];
    int port = NETPORT;
    webclient_split(webHostSpec, host, sizeof(host), &port);
    enet_address_set_host(&a, host);
    a.port = (enet_uint16)port;
#else
    addr_to_enet(&otheraddr[slot], &a);
#endif
    enet_uint32 const claim = networkmode == MMULTI_MODE_P2P ? (enet_uint32)myconnectindex : 0xffu;
    ENetPeer *const peer = enet_host_connect(nethost, &a, NET_CHANNELS,
                                             (CONNECT_MAGIC << 16) | (MMULTI_PROTOCOL << 8) | claim);
    if (!peer)
        return;
    // (Its throttle is set once it is open: the host checks that its answer
    // carries the same values the connection request did.)
    enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, timeoutmin, timeoutmax);
    NNB_ForgetSkin(slot);
    slotHasReply[slot] = false;
    slotpeer[slot] = peer;
    peerslot[peerindex(peer)] = slot;
    net_flush();
}

static void net_event(ENetEvent *ev)
{
    ENetPeer *const peer = ev->peer;
    int const idx = peerindex(peer);
    int const slot = peerslot[idx];
    if (mmdebug && ev->type != ENET_EVENT_TYPE_RECEIVE)
        LOG_F(INFO, "mmdbg event %d peer %d slot %d data %08x", (int)ev->type, idx, slot, (unsigned)ev->data);

    switch (ev->type)
    {
    case ENET_EVENT_TYPE_CONNECT:
        if (slot >= 0 && slotpeer[slot] == peer)
        {
            // One this program started.
            net_peer_setup(peer);
            if (networkmode == MMULTI_MODE_P2P || !(slot == connecthead && !net_imhost()))
                slotlive[slot] = 1;
            net_sendqueued(slot);
            net_flush();
            break;
        }

        peerinflight[idx] = 0;
        if ((ev->data >> 16) != CONNECT_MAGIC)
        {
            peerslot[idx] = PEER_IGNORE;
            enet_peer_disconnect(peer, DISC_NOTOURS);
            break;
        }
        if (((ev->data >> 8) & 0xff) != MMULTI_PROTOCOL)
        {
            char abuf[80];
            struct sockaddr_in6 from;
            addr_from_enet(&peer->address, &from);
            addr_to_str(&from, abuf, sizeof(abuf));
            LOG_F(WARNING, "mmulti: %s runs another version of NNBuild (protocol %u, this is %d)",
                  abuf, (unsigned)((ev->data >> 8) & 0xff), MMULTI_PROTOCOL);
            peerslot[idx] = PEER_IGNORE;
            enet_peer_disconnect(peer, DISC_VERSION);
            break;
        }
        if (!net_imhost() && networkmode != MMULTI_MODE_P2P)
        {
            // A player in a host-and-players match takes no connections.
            peerslot[idx] = PEER_IGNORE;
            enet_peer_disconnect(peer, DISC_NOTOURS);
            break;
        }
        net_peer_setup(peer);
        peerclaim[idx] = (int)(ev->data & 0xff);
        waitTicket[idx] = 0;
        lastPosition[idx] = 0;
        peerslot[idx] = PEER_PENDING;
        net_tryassign(peer);
        break;

    case ENET_EVENT_TYPE_DISCONNECT:
    case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
        if (slot >= 0 && slotpeer[slot] == peer)
        {
            slotpeer[slot] = NULL;
            if (!net_imhost() && networkmode == MMULTI_MODE_MS && slot == connecthead && !netready)
            {
                // The host did not take this player (yet). It tries again,
                // unless the host runs another version.
                slotlive[slot] = 0;
                if (queuePosition && ev->type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT && !connecterror)
                    connecterror = "Lost connection to the server.";
                net_queueposition(0);
                if (ev->data == DISC_VERSION && !connecterror)
                    connecterror = "The server runs another version of NNBuild.";
                if (ev->data == DISC_BANNED && !connecterror)
                    connecterror = "You are banned from this server.";
                if (ev->data == DISC_SHUTDOWN && !connecterror)
                    connecterror = "The server has shut down.";
                if (ev->data == DISC_CLOSED && !connecterror)
                    connecterror = "The match on this server has started, and it takes no players in while it runs.";
            }
            else if (!netready && net_imhost() && networkmode == MMULTI_MODE_MS)
            {
                // There is no game roster to retire this player yet. A
                // lobby must count only peers still here towards its start.
                mmulti_dropslot(slot);
            }
            else if (!slotlive[slot])
                ;   // a peer-to-peer player not there yet: tried again
            else
            {
                // The game lets the player go when it sees this, or when its
                // silence lasts; the slot stays the player's until then.
                slotgone[slot] = 1;
                if (!net_imhost() && networkmode == MMULTI_MODE_MS && slot == connecthead)
                {
                    if (ev->type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT)
                        hostClosed = "Lost connection to the server.";
                    else if (ev->data == DISC_SHUTDOWN)
                        hostClosed = "The server has shut down.";
                    else if (ev->data == DISC_NONE)
                        hostClosed = "The server closed the connection.";
                }
                net_clearqueue(slotout[slot]);
                char abuf[80];
                addr_to_str(&otheraddr[slot], abuf, sizeof(abuf));
                LOG_F(INFO, "mmulti: the connection with player %d (%s) has ended%s", slot, abuf,
                      ev->type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT ? " (no answer)" : "");
            }
        }
        peerslot[idx] = PEER_FREE;
        peerinflight[idx] = 0;
        break;

    case ENET_EVENT_TYPE_RECEIVE:
    {
        ENetPacket *const p = ev->packet;
        if (slot < 0 || slotpeer[slot] != peer || p->dataLength < 1)
        {
            enet_packet_destroy(p);
            break;
        }
        if (slot == connecthead && networkmode == MMULTI_MODE_MS)
            hostHeard = net_clock_ms();
        if (ev->channelID == NET_SNAPSHOTS)
        {
            // The lane that may lose some: whole datagrams, in any order.
            if (slotstream[slot].size() >= NET_STREAM_MAX)
            {
                enet_packet_destroy(slotstream[slot].front());
                slotstream[slot].pop_front();
            }
            slotstream[slot].push_back(p);
            break;
        }
        if (ev->channelID == NET_FILES)
        {
            if (net_imhost() && p->dataLength == sizeof(slotFileReply[slot]))
            {
                memcpy(slotFileReply[slot], p->data, sizeof(slotFileReply[slot]));
                slotHasReply[slot] = true;
            }
            enet_packet_destroy(p);
            break;
        }
        if (ev->channelID == NET_KEYS && (net_imhost() || slot != connecthead || p->data[0] != MSG_GAME))
        {
            enet_packet_destroy(p);
            break;
        }
        if (p->data[0] == MSG_GAME)
        {
            slotin[slot].push_back(p);
            break;
        }
        if (p->data[0] == MSG_CONTROL && p->dataLength == 2 && p->data[1] == CTRL_WAIT &&
            !netready && networkmode == MMULTI_MODE_MS && !net_imhost() && slot == connecthead)
            net_queueposition(-1);
        if (p->data[0] == MSG_CONTROL && p->dataLength == 3 && p->data[1] == CTRL_QUEUE
            && !netready && networkmode == MMULTI_MODE_MS && !net_imhost() && slot == connecthead
            && p->data[2] > 0 && p->data[2] <= NET_PEERS)
            net_queueposition(p->data[2]);
        if (p->data[0] == MSG_CONTROL && p->dataLength == 6 && p->data[1] == CTRL_ASSIGN && p->data[4] == MMULTI_PROTOCOL
            && !net_imhost() && slot == connecthead)
        {
            // The host has given this player its slot. A match may use every
            // slot: MAXPLAYERS of them, numbered from 0.
            int const mine = p->data[2], count = p->data[3];
            if (mine < count && count <= MAXPLAYERS && mine != connecthead)
            {
                myconnectindex = mine;
                numplayers = count;
                mmulti_dedicated = p->data[5] != 0;
                net_slotlist();
                addr_from_enet(&peer->address, &otheraddr[connecthead]);
                slotlive[connecthead] = 1;
                netready = 1;
                net_queueposition(0);
                LOG_F(INFO, "mmulti: the host took this player in as player %d of %d", mine, count);
            }
        }
        enet_packet_destroy(p);
        break;
    }

    default:
        break;
    }
}

// The periodic part: connecting, punching, probing, and asking again for the
// slot of connections that wait for one.
static void net_periodic(void)
{
    uint64_t const now = net_clock_ms();

    if (net_imhost() && now - lastpendingtry >= 250)
    {
        lastpendingtry = now;
        for (int i = 0; i < (int)nethost->peerCount && i < NET_PEERS; i++)
            if (peerslot[i] == PEER_PENDING && nethost->peers[i].state == ENET_PEER_STATE_CONNECTED)
                net_tryassign(&nethost->peers[i]);
    }

    if (networkmode == MMULTI_MODE_MS)
    {
        if (!net_imhost() && !netready)
        {
            if (!slotpeer[connecthead] && now - slotconnecttry[connecthead] >= 1000)
                net_connect(connecthead);

#ifndef __EMSCRIPTEN__
            // Is the host an older release? Ask as the lobby does, both ways.
            if (!queuePosition && now - lastprobe >= 500)
            {
                lastprobe = now;
                uint8_t q[9];
                memcpy(q, MMULTI_PROBE_QUERY, 4);
                memcpy(q + 4, probenonce, 4);
                q[8] = MMULTI_PROTOCOL;
                net_sendraw(&otheraddr[connecthead], q, 8);
                net_sendraw(&otheraddr[connecthead], q, 9);
            }
            bool const connected = slotpeer[connecthead] && slotpeer[connecthead]->state == ENET_PEER_STATE_CONNECTED;
            if (!connected && !probeours && probelegacy >= 6 && !connecterror)
            {
                LOG_F(ERROR, "mmulti: the host answers as a release before 1.0.7 (without enet networking)");
                connecterror = "The server runs an older version of NNBuild.";
            }
#endif
        }
    }
    else if (networkmode == MMULTI_MODE_P2P)
    {
        // Each player connects to those before it in the order, and opens its
        // router for those after it.
        for (int i = 0; i < myconnectindex; i++)
            if (!slotpeer[i] && addr_valid(&otheraddr[i]) && now - slotconnecttry[i] >= 1000)
                net_connect(i);
        if (now - lastpunch >= 1000)
        {
            lastpunch = now;
            static const char punch[5] = { 'N', 'B', 'P', 'H', 0 };
            for (int i = myconnectindex + 1; i < numplayers; i++)
                if (!slotlive[i] && addr_valid(&otheraddr[i]))
                    net_sendraw(&otheraddr[i], punch, sizeof(punch));
        }
    }
}

static void net_service(void)
{
    if (!nethost)
        return;

    // Whoever joins once the host has its players joins a running match.
    enet_webnet_set_running(netready != 0);

    ENetEvent ev;
    while (enet_host_service(nethost, &ev, 0) > 0)
    {
        if (net_imhost() && networkmode == MMULTI_MODE_MS)
        {
            // Apply bans before the two roles diverge. net_tryassign also
            // checks an address again if a waiting player gets a slot later.
            if (ev.type == ENET_EVENT_TYPE_CONNECT && mmulti_bancheck)
            {
                struct sockaddr_in6 from;
                addr_from_enet(&ev.peer->address, &from);
                if (mmulti_bancheck((int)addr_get4(&from)))
                {
                    net_letgo(ev.peer, DISC_BANNED);
                    continue;
                }
            }
            if (NNB_SpectatorEvent(ev, numplayers - (g_forceHeadless != 0)))
                continue;
        }
        net_event(&ev);
    }

    net_periodic();
    if (net_imhost() && networkmode == MMULTI_MODE_MS)
        enet_poll_server_idle(nethost);
}

// ---------------------------------------------------------------------------
// Starting.
// ---------------------------------------------------------------------------

static int netinit(int portnum, int anyport)
{
    if (!enetstarted)
    {
        if (enet_initialize() != 0)
        {
            LOG_F(ERROR, "mmulti: enet could not start");
            return 0;
        }
        enetstarted = 1;
    }

    myport = portnum;
    mmdebug = getenv("NNB_MMDEBUG") != NULL;
#ifdef __EMSCRIPTEN__
    // No socket: the page holds the web build's connection.
    UNREFERENCED_PARAMETER(anyport);
    nethost = enet_host_create(NULL, NET_PEERS, NET_CHANNELS, 0, 0);
#else
    ENetAddress a;
    memset(&a, 0, sizeof(a));
    a.host = ENET_HOST_ANY;
    a.port = (enet_uint16)portnum;
    nethost = enet_host_create(nnbots::local ? nullptr : &a, NET_PEERS, NET_CHANNELS, 0, 0);
    if (!nethost && anyport)
    {
        // A player can play from any port. (A host and a peer-to-peer
        // player cannot: the others have their port.)
        LOG_F(WARNING, "mmulti: UDP port %d is taken; using another", portnum);
        nethost = enet_host_create(NULL, NET_PEERS, NET_CHANNELS, 0, 0);
        if (nethost)
        {
            ENetAddress bound;
            if (enet_socket_get_address(nethost->socket, &bound) == 0)
                myport = bound.port;
        }
    }
#endif
    if (!nethost)
    {
        LOG_F(ERROR, "mmulti: could not open UDP port %d", portnum);
        return 0;
    }

#ifndef __EMSCRIPTEN__
    // (The peers took enet's default when the host was made: a connection's
    // datagrams must never be larger than what the host reads.)
    nethost->mtu = MMULTI_MTU;
    for (size_t i = 0; i < nethost->peerCount; i++)
        nethost->peers[i].mtu = MMULTI_MTU;
#endif
    nethost->checksum = enet_crc32;
    enet_host_set_intercept(nethost, net_intercept);

    for (int i = 0; i < NET_PEERS; i++)
    {
        peerslot[i] = PEER_FREE;
        peerclaim[i] = 0xff;
        peerinflight[i] = 0;
    }

    uint32_t const r = (uint32_t)(net_clock_ms() * 2654435761u) ^ (uint32_t)(uintptr_t)&nethost ^ (uint32_t)rand();
    probenonce[0] = (uint8_t)r; probenonce[1] = (uint8_t)(r >> 8);
    probenonce[2] = (uint8_t)(r >> 16); probenonce[3] = (uint8_t)(r >> 24);

    if (nnbots::local)
        LOG_F(INFO, "Local match with %d bot(s)", nnbots::count);
    else
        LOG_F(INFO, "mmulti: bound UDP port %d (enet, %s)", myport,
              enet_socket_is_ipv4(nethost->socket) ? "IPv4 only" : "IPv4+IPv6");
    return 1;
}

static void netuninit(void)
{
    if (!nethost)
        return;
    if (queuePosition && (unsigned)connecthead < MAXPLAYERS && slotpeer[connecthead])
        enet_peer_disconnect_now(slotpeer[connecthead], DISC_NONE);
    net_queueposition(0);
    enet_host_flush(nethost);
    NNB_SpectatorReset();
    enet_webnet_detach();
    for (int i = 0; i < MAXPLAYERS; i++)
    {
        net_clearqueue(slotin[i]);
        net_clearqueue(slotstream[i]);
        net_clearqueue(slotout[i]);
        slotpeer[i] = NULL;
    }
    enet_host_destroy(nethost);
    nethost = NULL;
    nnbots::leave();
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
void mmulti_generic(int other, unsigned char *bufptr, int messleng, int command)
{
    UNREFERENCED_PARAMETER(other);
    UNREFERENCED_PARAMETER(bufptr);
    UNREFERENCED_PARAMETER(messleng);
    UNREFERENCED_PARAMETER(command);
}
void mmulti_sendlogon() {}
void mmulti_sendlogoff() {}
// NatFree (-stun) once picked one peer at a time to greet; enet connects to
// all of them at once, and a peer-to-peer player's port may differ when natfree is set.
int nfCheckCP(int other) { UNREFERENCED_PARAMETER(other); return 1; }
int nfCheckHF(int other) { UNREFERENCED_PARAMETER(other); return 1; }
void nfIncCP(void) {}
//--------------------------------------------------------------------------------------------------

// How long (milliseconds) a silent connection is kept before enet gives up on
// it; the second number is unused. 0 keeps the default (60 s).
void mmulti_setpackettimeout(int datimeoutcount, int daresendagaincount)
{
    UNREFERENCED_PARAMETER(daresendagaincount);
    timeoutmin = datimeoutcount > 0 ? (uint32_t)datimeoutcount : 60000;
    timeoutmax = timeoutmin * 2;
    if (!nethost)
        return;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (slotpeer[i])
            enet_peer_timeout(slotpeer[i], ENET_PEER_TIMEOUT_LIMIT, timeoutmin, timeoutmax);
}

void mmulti_flushpackets(void)
{
    net_flush();
}

int mmulti_endhost(void)
{
    if (!nethost || networkmode != MMULTI_MODE_MS || !net_imhost())
        return 0;
    enet_shutdown_server(nethost, DISC_SHUTDOWN);
    return 1;
}

const char *mmulti_hostclosed(int playing, int joining)
{
    if (!nethost || !netready || net_imhost() || networkmode != MMULTI_MODE_MS)
        return nullptr;
#ifdef __EMSCRIPTEN__
    if (!hostClosed && nnb_webnet_state() == 3)
        return "Lost connection to the server.";
#endif
    // A staged client has no player to receive a removal packet yet.
    // A dropped connection ends its transfer immediately. In the match
    // the game still needs to read the host's specific kick/ban reason.
    if (joining && !hostClosed && slotgone[connecthead])
        return "The server closed the connection.";
    // Keep ENet's longer timeout for level loads and joins. During play
    // either ticks or snapshots keep arriving even on an idle player.
    // Don't charge the server for time this client didn't pump events
    // (suspended tab, changing renderer, loading a level).
    if (!playing || joining)
        hostPoll = 0;
    else if (!hostClosed)
    {
        uint64_t const now = net_clock_ms();
        if (!hostPoll || now - hostPoll > 1000)
            hostHeard = now;
        hostPoll = now;
        if (now - hostHeard >= 8000)
            hostClosed = "Lost connection to the server.";
    }
    return hostClosed;
}

void mmulti_uninitmultiplayers()
{
    netuninit();
    OSD_ClearMessages();
}

static void initmultiplayers_reset(void)
{
    initcrc16();
    netuninit();
    OSD_ClearMessages();
    for (int i = 0; i < MAXPLAYERS; i++)
    {
        slotlive[i] = slotgone[i] = 0;
        slotHasReply[i] = false;
        slotconnecttry[i] = 0;
        addr_clear(&otheraddr[i]);
    }
    numplayers = 1; myconnectindex = 0; mmulti_dedicated = 0;
    netready = 0;
    joinclosed = 0;
    probelegacy = probeours = 0;
    connecterror = hostClosed = NULL;
    hostHeard = hostPoll = 0;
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
#if !defined _WIN32 && !defined __EMSCRIPTEN__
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
    NNB_ResetSkins();
    int i, j, daindex, portnum = NETPORT;
    struct sockaddr_in6 roster[MAXPLAYERS];   // NNBuild: all listed addresses, for order-independent P2P
    int rosterCnt = 0;
    int slotsAsked = 0;   // /n1:<count>

    initmultiplayers_reset();
    networkmode = -1; daindex = 0;

    // go looking for the port, if specified
    int portgiven = 0;
    for (i=0;i<argc;i++)
    {
        if (argv[i][0] != '-' && argv[i][0] != '/') continue;
        if ((argv[i][1] == 'p' || argv[i][1] == 'P') && argv[i][2])
        {
            char *p;
            j = strtol(argv[i]+2, &p, 10);
            if (!(*p) && j > 1024 && j<65535) { portnum = j; portgiven = 1; }

            printf("mmulti: Using port %d\n", portnum);
        }
    }
    myport = portnum;

    for (i=0;i<argc;i++)
    {
        if ((argv[i][0] == '-') || (argv[i][0] == '/'))
        {
            // NNBuild: -clientport <port> among the -net words (Duke and Shadow
            // Warrior give mmulti every word after -net), also --clientport=<port>.
            {
                char const *w = argv[i];
                while (*w == '-') w++;
                if (!Bstrncasecmp(w, "clientport", 10) && (w[10] == 0 || w[10] == '='))
                {
                    if (w[10] == '=')
                        mmulti_setclientport(atoi(w + 11));
                    else if (i + 1 < argc)
                        mmulti_setclientport(atoi(argv[++i]));
                    continue;
                }
            }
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
                        slotsAsked = numplayers;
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
            int const resolved = resolve_peer(argv[i], htons((unsigned short)NETPORT), &pa);
#endif
            if (resolved)
            {
                if (rosterCnt < MAXPLAYERS) roster[rosterCnt++] = pa;   // for order-independent P2P below
                if ((networkmode == MMULTI_MODE_P2P) && (daindex == myconnectindex)) daindex++;
                if (daindex < MAXPLAYERS)
                {
                    otheraddr[daindex] = pa;
                    char abuf[80];
                    addr_to_str(&pa, abuf, sizeof(abuf));
                    printf("mmulti: Player %d at %s (%s)\n", daindex, abuf, argv[i]);
                }
                daindex++;
            }
            else printf("mmulti: Failed resolving %s\n", argv[i]);
        }
    }
    if ((networkmode == -1) && (daindex)) { numplayers = 2; networkmode = MMULTI_MODE_MS; } //an IP w/o /n# defaults to /n0
    if ((numplayers >= 2) && (daindex) && (networkmode == MMULTI_MODE_MS)) myconnectindex = 1;
    // --clientport: a player who lists a host (or its peers) and gave no /p.
    if (clientportasked && daindex && !portgiven)
    {
        portnum = myport = clientportasked;
        printf("mmulti: Using port %d (--clientport)\n", portnum);
    }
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
            // Every player is in the list, this one too: as many slots as
            // addresses (the legacy count above has this player twice), or
            // the number /n1:<count> asked for.
            numplayers = max(rosterCnt, slotsAsked);
            if (numplayers > MAXPLAYERS) numplayers = MAXPLAYERS;
            for (int r = rosterCnt; r < MAXPLAYERS; r++)
                addr_clear(&otheraddr[r]);
            for (int r = 0; r < rosterCnt && r < MAXPLAYERS; r++)
            {
                if (r == self) { addr_clear(&otheraddr[r]); continue; }
                otheraddr[r] = roster[r];
                char abuf[80]; addr_to_str(&roster[r], abuf, sizeof(abuf));
                printf("mmulti: (sorted) player %d at %s\n", r, abuf);
            }
            printf("mmulti: order-independent P2P: %d players, I am player %d\n", numplayers, myconnectindex);
        }
    }

    net_slotlist();

    if (numplayers < 2)
        return 0;

    if (nnbots::count && (networkmode != MMULTI_MODE_MS || !net_imhost()))
    {
        printf("Only the host can add bots to a match.\n");
        nnbots::limit(0);
    }
    else nnbots::limit(numplayers);

    // The game socket. A player in a host-and-players match may take another
    // port when its own is taken; everyone else must have the one given.
    if (!netinit(portnum, networkmode == MMULTI_MODE_MS && myconnectindex != connecthead))
        return 0;

#ifdef __EMSCRIPTEN__
    if (webKind >= 0)
        EM_ASM({ Module['nnbNetKind'] = $0; }, webKind);
#else
    // A host also takes players who join from a web browser, on the same port.
    if (networkmode == MMULTI_MODE_MS && net_imhost() && !nnbots::local)
    {
        NNB_SpectatorListen(nethost);
        if (mmulti_webplayersallowed())
        {
            enet_webnet_attach(nethost);
            printf("mmulti: players can also join from a web browser (WebRTC and WebTransport)\n");
        }
    }
#endif

    return 1;
}

static int minlatejoinplayers = 0;

// Allow the session to begin once minplayers (including the local machine)
// are connected; remaining slots may be taken while the game is already
// running and be integrated by the game via a late-join mechanism.
void mmulti_allowlatejoin(int minplayers)
{
    minlatejoinplayers = minplayers;
}

// The fourth channel is negotiated by ENet. A peer with just the old
// channels gets the original pushed file stream and sends no file replies.
int mmulti_filechannel(int slot)
{
    return (unsigned)slot < MAXPLAYERS && slotpeer[slot] && slotpeer[slot]->channelCount > NET_FILES;
}

void mmulti_filereply(uint8_t type, uint32_t id, uint8_t answer)
{
    if (!mmulti_filechannel(connecthead))
        return;
    uint8_t buf[6] = { type };
    B_BUF32(buf+1, id);
    buf[5] = answer;
    auto *p = enet_packet_create(buf, sizeof(buf), ENET_PACKET_FLAG_RELIABLE);
    if (p && enet_peer_send(slotpeer[connecthead], NET_FILES, p) < 0)
        enet_packet_destroy(p);
}

int mmulti_takefilereply(int slot, uint8_t *reply)
{
    if ((unsigned)slot >= MAXPLAYERS || !slotHasReply[slot])
        return 0;
    slotHasReply[slot] = false;
    memcpy(reply, slotFileReply[slot], sizeof(slotFileReply[slot]));
    return 1;
}

int mmulti_slotconnected(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS)
        return 0;
    if (slot == myconnectindex)
        return 1;
    return slotlive[slot];
}

// A slot whose messages mmulti_getpacket also hands out even though it isn't
// in the connect list yet (a late joiner during the state transfer). -1 disables.
static int mmulti_extraslot = -1;

void mmulti_setextraslot(int slot)
{
    mmulti_extraslot = slot;
}

// Messages given to a slot and not yet acknowledged by it.
static int net_slotwindow(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS || !nethost) return 0;
    int win = (int)slotout[slot].size();
    if (slotpeer[slot])
        win += peerinflight[peerindex(slotpeer[slot])];
    return win;
}

// Debug: one line with a slot's connection.
void mmulti_logslotstate(int slot, const char *why)
{
    if ((unsigned)slot >= MAXPLAYERS) return;
    ENetPeer *const peer = slotpeer[slot];
    LOG_F(INFO, "mmdbg %s slot %d: live=%d gone=%d peer=%s state=%d rtt=%u inflight=%d waiting=%d unread=%d lost=%u",
          why, slot, slotlive[slot], slotgone[slot], peer ? "yes" : "no", peer ? (int)peer->state : -1,
          peer ? (unsigned)peer->roundTripTime : 0u, peer && nethost ? peerinflight[peerindex(peer)] : 0,
          (int)slotout[slot].size(), (int)slotin[slot].size(), peer ? (unsigned)peer->totalPacketsLost : 0u);
}

// Largest number of messages queued and not yet acknowledged for any peer we
// talk to (connected peers plus a pending late joiner). Callers streaming a
// large payload use it to keep a bounded number in flight.
// How many small reliable packets this program has sent again before their
// time-out (enet.h: enet_protocol_send_reliable_copies), for logs. Every
// game's connections count, also those of the games that talk to enet
// themselves.
unsigned mmulti_netcopies(void) { return enet_nnb_copies_sent; }

// The round trip time to a player in milliseconds, as enet measures it (0 if
// there is no connection to it).
static ENetPeer const *net_connectedPeer(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS || !nethost)
        return nullptr;
    ENetPeer const *const peer = slotpeer[slot];
    return peer && peer->state == ENET_PEER_STATE_CONNECTED ? peer : nullptr;
}

int mmulti_barriersilent(int slot, uint32_t waited, uint32_t timeout)
{
    return NNB_EnetBarrierSilent(net_connectedPeer(slot), waited, timeout);
}

int mmulti_slotrtt(int slot)
{
    ENetPeer const *const peer = net_connectedPeer(slot);
    return peer ? (int)peer->roundTripTime : 0;
}

int mmulti_slotjoinrtt(int slot)
{
    ENetPeer const *const peer = net_connectedPeer(slot);
    return peer ? (int)peer->joinRoundTripTime : -1;
}

int mmulti_keybudget(int slot, int chunk)
{
    return NNB_EnetKeyBudget(net_connectedPeer(slot), NET_KEYS, chunk);
}

int mmulti_slotwindow(int slot)
{
    return ((unsigned)slot < MAXMULTIPLAYERS && slot != myconnectindex) ? net_slotwindow(slot) : 0;
}

int mmulti_getoutputcirclesize(void)
{
    int maxwin = 0;
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (i != myconnectindex)
            maxwin = max(maxwin, net_slotwindow(i));
        if ((networkmode == MMULTI_MODE_MS) && (myconnectindex != connecthead)) break;
    }
    if ((mmulti_extraslot >= 0) && (mmulti_extraslot != myconnectindex))
        maxwin = max(maxwin, net_slotwindow(mmulti_extraslot));
    return maxwin;
}

int mmulti_connectlist_set(unsigned int mask, int maxslots)
{
    int last = -1, count = 0;
    connecthead = -1;
    for (int i = 0; i < maxslots && i < NNB_MAX_SLOTS && i < 32; i++)
    {
        if (!(mask & (1u << i)))
            continue;
        if (last < 0)
            connecthead = i;
        else
            connectpoint2[last] = i;
        last = i;
        count++;
    }
    if (last >= 0)
        connectpoint2[last] = -1;
    return count;
}

int mmulti_drainoutput(int limit, unsigned int stallms, void (*pump)(void))
{
    int pending = mmulti_getoutputcirclesize();
    if (pending <= limit)
        return 1;

    uint32_t lastProgress = timerGetTicks();
    while (pending > limit)
    {
        int other;
        mmulti_getpacket(&other, NULL);   // sends, and takes in acknowledgements
        if (pump)
            pump();
        else
            handleevents();
        int const remaining = mmulti_getoutputcirclesize();
        uint32_t const now = timerGetTicks();
        if (remaining < pending)
            lastProgress = now;
        else if (now - lastProgress > stallms)
            return 0;
        pending = remaining;
    }
    return 1;
}

// The peer's IPv4 address (network order) for the IPv4-oriented ban/display
// helpers. Returns 0 for a real IPv6 peer.
int mmulti_getslotip(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS)
        return 0;
    return (int)addr_get4(&otheraddr[slot]);
}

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

int mmulti_slotgone(int slot)
{
    return (unsigned)slot < MAXPLAYERS && slotgone[slot];
}

// Fully sever a slot (kick/ban, a player who left). What was already given to
// enet for it still goes out (a kick's reason); nothing more comes from it, and
// whoever connects next starts afresh.
void mmulti_dropslot(int slot)
{
    if ((unsigned)slot >= MAXPLAYERS)
        return;
    if (slot == mmulti_extraslot)
        mmulti_extraslot = -1;
    if (nethost && slotpeer[slot])
    {
        net_flush();
        net_letgo(slotpeer[slot], DISC_DROPPED);
        net_flush();
    }
    slotpeer[slot] = NULL;
    NNB_ForgetSkin(slot);
    net_clearqueue(slotin[slot]);
    net_clearqueue(slotstream[slot]);
    net_clearqueue(slotout[slot]);
    slotlive[slot] = 0;
    slotgone[slot] = 0;
    slotconnecttry[slot] = 0;
    addr_clear(&otheraddr[slot]);
}

int initmultiplayerscycle(void)
{
    int i, k;

    handleevents();
    idle();

#ifdef __EMSCRIPTEN__
    if (queuePosition && EM_ASM_INT({ return Module['nnbCancelJoin'] ? 1 : 0; }))
    {
        netuninit();
        mmulti_webrestart("menu", "");
    }
#endif
    mmulti_getpacket(&i,0);

    if (myconnectindex == connecthead) //Player 0 only
    {
        k = 1;
        for (i=numplayers-1;i>0;i--)
            if (slotlive[i] || nnbots::controls(i)) k++;
        if (k >= numplayers || (minlatejoinplayers > 0 && k >= minlatejoinplayers))
        {
            if (!netready && networkmode == MMULTI_MODE_MS)
            {
                for (i = 1; i < numplayers; ++i)
                    if (ENetPeer *peer = slotpeer[i])
                    {
                        enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, timeoutmin, timeoutmax);
                        net_sendassignment(peer, i);
                    }
                net_flush();
            }
            netready = 1;
            return 0;
        }
    }
    else if (netready)
        return 0;

    return 1;
}

void mmulti_initmultiplayers(int argc, const char * const *argv, char damultioption, char dacomrateoption, char dapriority)
{
    UNREFERENCED_PARAMETER(damultioption);
    UNREFERENCED_PARAMETER(dacomrateoption);
    UNREFERENCED_PARAMETER(dapriority);

    if (initmultiplayersparms(argc,argv))
    {
        while (initmultiplayerscycle())
        {
        }
    }
    netready = 1;
}

static void net_sendreliable(int other, const unsigned char *bufptr, int messleng, bool key)
{
    if (numplayers < 2 || !nethost) return;
    if ((unsigned)other >= MAXPLAYERS || other == myconnectindex || messleng < 0) return;

    ENetPeer *const peer = slotpeer[other];
    bool const open = peer && peer->state == ENET_PEER_STATE_CONNECTED
                      && (peerslot[peerindex(peer)] == other) && (slotlive[other] || !net_imhost());
    // A connection that is still being made, or a peer-to-peer player who has
    // not connected yet, gets it once it is open. Anyone else gets nothing:
    // no player holds that slot.
    if (!open && !peer && !(networkmode == MMULTI_MODE_P2P && addr_valid(&otheraddr[other])))
        return;
    if (!open && slotout[other].size() >= NET_SLOTOUT_MAX)
        return;

    ENetPacket *const p = enet_packet_create(NULL, (size_t)messleng + 1, ENET_PACKET_FLAG_RELIABLE);
    if (!p) return;
    p->data[0] = MSG_GAME;
    memcpy(p->data + 1, bufptr, messleng);

    if (open)
    {
        net_handover(peer, p, key);
        uint64_t const now = net_clock_ms();
        if (packetrate <= 0 || now - lastflush >= (uint64_t)(1000 / max(packetrate, 1)))
        {
            lastflush = now;
            net_flush();
        }
    }
    else
        slotout[other].push_back(p);
}

void mmulti_sendpacket(int other, unsigned char *bufptr, int messleng)
{
    net_sendreliable(other, bufptr, messleng, false);
}

void mmulti_sendkey(int other, const unsigned char *bufptr, int messleng)
{
    net_sendreliable(other, bufptr, messleng, true);
}

// --staterate (glue/netargs.h), for every game: how many times a second a
// host sends the state of the match (glue/nnbstream.h). 0: not given; < 0: none.
int g_nnbStateRate = 0;
int g_nnbStateKb = 0;     // --statekb: KB a second to one player at most (0: not given)
int g_nnbNoLagComp = 0;   // --nolagcomp: a host takes no player's shots back in time (glue/nnbrewind.h)
int  g_nnbDemoMode = NNB_DEMOMODE_NONE;   // demos (glue/nnbdemo.h)
char g_nnbDemoRecord[1024], g_nnbDemoPlay[1024];
volatile int g_nnbDemoStopSignal = 0;   // (NNB_DemoOnSignal)
int g_nnbZeroPing = NNB_ZPF_ALL;  // --zeroping defaults to all three predictions in every game
int g_nnbZpMatch = 0;     // the match's projectiles and environment (NNB_ZPF_MATCH), as the host stamps them in the inputs
// Set while the match is run ahead of itself on this computer, to show what
// this player does to the world at once (glue/nnbahead.h): 1 the run, 2 the
// run without this player's inputs. Nothing the game does then may leave the
// game's state: no sound, no message, no network, no records.
int g_nnbAhead = 0;

// The second lane (enet's channel 1): a datagram that goes once and may get
// lost, for what is sent again and again anyway (the state stream,
// glue/nnbstream.h). Not kept in order, not sent again, not held back by a
// message of the first lane that is waiting for its acknowledgement. At most
// MMULTI_STREAM_MAX bytes: one datagram on every kind of connection (a
// browser's carries 1099).
void mmulti_sendstream(int other, const unsigned char *bufptr, int messleng)
{
    if (numplayers < 2 || !nethost) return;
    if ((unsigned)other >= MAXPLAYERS || other == myconnectindex || messleng <= 0 || messleng > MMULTI_STREAM_MAX) return;

    ENetPeer *const peer = slotpeer[other];
    if (!peer || peer->state != ENET_PEER_STATE_CONNECTED || peerslot[peerindex(peer)] != other
        || !(slotlive[other] || !net_imhost()))
        return;
    ENetPacket *const p = enet_packet_create(NULL, (size_t)messleng, ENET_PACKET_FLAG_UNSEQUENCED);
    if (!p) return;
    memcpy(p->data, bufptr, messleng);
    if (enet_peer_send(peer, NET_SNAPSHOTS, p) < 0)
        enet_packet_destroy(p);
}

// The next datagram of that lane, if any: its size, 0 when there is none.
// One larger than <capacity> is dropped.
int mmulti_getstream(int *retother, unsigned char *bufptr, int capacity)
{
    if (numplayers < 2 || !bufptr) return 0;
    for (int i=connecthead;i>=0;i=connectpoint2[i])
    {
        if (i != myconnectindex)
            while (!slotstream[i].empty())
            {
                ENetPacket *const p = slotstream[i].front();
                slotstream[i].pop_front();
                int const len = (int)p->dataLength;
                if (len > 0 && len <= capacity)
                {
                    memcpy(bufptr, p->data, len);
                    enet_packet_destroy(p);
                    *retother = i;
                    return len;
                }
                enet_packet_destroy(p);
            }
        if ((networkmode == MMULTI_MODE_MS) && (myconnectindex != connecthead)) break; //slaves in M/S mode only hear the master
    }
    return 0;
}

//passing bufptr == 0 enables receive&sending raw packets but does not return any received packets
//(used as hack for player collection)
int mmulti_getpacket(int *retother, unsigned char *bufptr)
{
    return mmulti_getpacket_sized(retother, bufptr, MAXPAKSIZ);
}

// The next message of a slot, if any. Returns its size, -1 when it was larger
// than capacity (it is then dropped), 0 when there is none.
static int net_take(int slot, unsigned char *bufptr, int capacity)
{
    if (slotin[slot].empty())
        return 0;
    ENetPacket *const p = slotin[slot].front();
    slotin[slot].pop_front();
    int const messleng = (int)p->dataLength - 1;
    if (messleng > capacity)
    {
        enet_packet_destroy(p);
        return -1;
    }
    memcpy(bufptr, p->data + 1, messleng);
    enet_packet_destroy(p);
    return messleng;
}

int mmulti_getpacket_sized(int *retother, unsigned char *bufptr, int capacity)
{
    net_service();

    if (numplayers < 2) return(0);

    if (!bufptr) return(0);

    //Return next valid packet from any player
    for (int i=connecthead;i>=0;i=connectpoint2[i])
    {
        if (i != myconnectindex)
        {
            int const got = net_take(i, bufptr, capacity);
            if (got != 0)
            {
                *retother = i;
                if (got > 0)
                    return got;
                continue;
            }
        }
        if ((networkmode == MMULTI_MODE_MS) && (myconnectindex != connecthead)) break; //slaves in M/S mode only hear the master
    }

    // Also deliver ordered packets from a late joiner not yet in the connect
    // list, so the host can hear it (readiness, name, GUID) during the transfer.
    if ((mmulti_extraslot >= 0) && (mmulti_extraslot != myconnectindex))
    {
        int const got = net_take(mmulti_extraslot, bufptr, capacity);
        if (got != 0)
            *retother = mmulti_extraslot;
        if (got > 0)
            return got;
    }

    return(0);
}

// Open a NAT / stateful-firewall hole toward addr ("a.b.c.d:port" or
// "[ipv6]:port") with a tiny datagram from the game socket (the lobby-assisted
// join, IPv4 and IPv6). The other side ignores it; the point is only that the
// datagram leaves through our router.
void mmulti_punchto_str(const char *addr)
{
    struct sockaddr_in6 a;
    if (!addr || !resolve_peer(addr, htons((unsigned short)NETPORT), &a)) return;
    static const char punch[5] = { 'N', 'B', 'P', 'H', 0 };
    net_sendraw(&a, punch, sizeof(punch));
}

// Send an arbitrary datagram from the game socket to addr (v4 or v6). Used to
// talk to the masterserver over the game port, so it learns our real game
// endpoint for hole-punching.
void mmulti_sendraw_str(const char *addr, const void *buf, int len)
{
    struct sockaddr_in6 a;
    if (!addr || !resolve_peer(addr, htons((unsigned short)NETPORT), &a)) return;
    net_sendraw(&a, buf, len);
}
