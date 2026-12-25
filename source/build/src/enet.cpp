#include "compat.h" // for UNREFERENCED_PARAMETER
#include "build.h"
#include "mmulti.h"

// NNBuild: players in web browsers on enet, which Blood and Redneck Rampage
// play over (NETCODE.md §7d and §11). On a desktop host the game's socket also
// carries WebTransport and WebRTC (webnet.h), exactly as mmulti's does for
// Duke Nukem 3D and Shadow Warrior; the web build has no socket and talks to
// its host through the page (mmulti.cpp's web client). Native players are not
// affected: their datagrams pass through unchanged.
#if defined USE_WEBNET && !defined __EMSCRIPTEN__
# define ENET_SOCKET_HOOKS
#endif

#define ENET_IMPLEMENTATION
#include "enet.h"
#include "enet_webnet.h"

#include <chrono>

static uint64_t enet_webnet_clock_ms(void)
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

static void (*serverIdleCallback)(ENetHost *);

void enet_set_idle_callback(void (*callback)(ENetHost *))
{
    serverIdleCallback = callback;
}

static bool serverHasPeers(ENetHost const *host)
{
    // Include handshakes, queued players and pending disconnects. The
    // in-game roster may still be empty while a map is downloading.
    for (size_t i = 0; i < host->peerCount; ++i)
        if (host->peers[i].state != ENET_PEER_STATE_DISCONNECTED)
            return true;
    return false;
}

void enet_poll_server_idle(ENetHost *host)
{
    if (serverIdleCallback && host && !serverHasPeers(host))
        serverIdleCallback(host);
}

bool enet_server_still_idle(ENetHost *host)
{
    // Queue incoming events for the game while the updater is active.
    // A connect must be handled by the normal join path, exactly once.
    return enet_host_service(host, nullptr, 0) >= 0 && !serverHasPeers(host);
}

void enet_release_server_port(ENetHost *host)
{
    enet_webnet_detach();
    enet_socket_destroy(host->socket);
    host->socket = ENET_SOCKET_NULL;
}

// End all connections together. Do not let a large snapshot, a missing
// acknowledgement or a stream of unrelated packets hold shutdown open.
void enet_shutdown_server(ENetHost *host, unsigned int reason)
{
    if (!host)
        return;

    for (size_t i = 0; i < host->peerCount; ++i)
    {
        ENetPeer *peer = &host->peers[i];
        if (peer->state == ENET_PEER_STATE_CONNECTED || peer->state == ENET_PEER_STATE_DISCONNECT_LATER)
            enet_peer_disconnect(peer, reason);
    }
    enet_host_flush(host);
    uint64_t const start = enet_webnet_clock_ms();
    while (enet_webnet_clock_ms() - start < 400)
    {
        bool waiting = false;
        for (size_t i = 0; i < host->peerCount; ++i)
            waiting |= host->peers[i].state == ENET_PEER_STATE_DISCONNECTING;
        if (!waiting)
            break;

        ENetEvent event{};
        int const rc = enet_host_service(host, &event, 10);
        if (rc < 0)
            break;
        if (rc && event.type == ENET_EVENT_TYPE_RECEIVE)
            enet_packet_destroy(event.packet);
        else if (rc && event.type == ENET_EVENT_TYPE_CONNECT)
            enet_peer_disconnect_now(event.peer, reason);
    }
}

static size_t enet_webnet_gather(const ENetBuffer *buffers, size_t bufferCount, uint8_t *out, size_t capacity)
{
    size_t total = 0;
    for (size_t i = 0; i < bufferCount; ++i)
    {
        if (total + buffers[i].dataLength > capacity)
            return 0;
        memcpy(out + total, buffers[i].data, buffers[i].dataLength);
        total += buffers[i].dataLength;
    }
    return total;
}

#ifdef ENET_SOCKET_HOOKS
// ---- A desktop host --------------------------------------------------------
#include "webnet.h"

static ENetHost *webHost;         // the host whose socket also takes browser players
static ENetSocket webSocket = ENET_SOCKET_NULL;
static int webRunning;

static void enet_webnet_to_sockaddr(const ENetAddress *a, struct sockaddr_in6 *sin)
{
    memset(sin, 0, sizeof(*sin));
    sin->sin6_family = AF_INET6;
    sin->sin6_port = ENET_HOST_TO_NET_16(a->port);
    sin->sin6_addr = a->host;
    sin->sin6_scope_id = a->sin6_scope_id;
}

static void enet_webnet_from_sockaddr(const struct sockaddr_in6 *sin, ENetAddress *a)
{
    a->host = sin->sin6_addr;
    a->port = ENET_NET_TO_HOST_16(sin->sin6_port);
    a->sin6_scope_id = sin->sin6_scope_id;
}

static bool enet_webnet_same(const ENetAddress *a, const struct sockaddr_in6 *sin)
{
    return a->port == ENET_NET_TO_HOST_16(sin->sin6_port) && !memcmp(&a->host, &sin->sin6_addr, sizeof(a->host));
}

// Sends one UDP datagram from the game's socket, for the browser transports.
static void enet_webnet_udp_out(const struct sockaddr_in6 *to, const void *data, size_t size)
{
    if (webSocket == ENET_SOCKET_NULL)
        return;
    if (enet_socket_is_ipv4(webSocket))
    {
        // An IPv4-only socket (enet.h): only IPv4(-mapped) addresses reach anybody.
        if (!IN6_IS_ADDR_V4MAPPED(&to->sin6_addr))
            return;
        struct sockaddr_in to4;
        memset(&to4, 0, sizeof(to4));
        to4.sin_family = AF_INET;
        to4.sin_port = to->sin6_port;
        memcpy(&to4.sin_addr, &to->sin6_addr.s6_addr[12], 4);
        sendto(webSocket, (const char *)data, (int)size, 0, (const struct sockaddr *)&to4, sizeof(to4));
        return;
    }
    sendto(webSocket, (const char *)data, (int)size, 0, (const struct sockaddr *)to, sizeof(*to));
}

static void enet_webnet_log(int level, const char *text)
{
    if (level == WEBNET_LOG_ERROR) LOG_F(ERROR, "%s", text);
    else if (level == WEBNET_LOG_WARNING) LOG_F(WARNING, "%s", text);
    else LOG_F(INFO, "%s", text);
}

// The enet peer at this address, if it is connected.
static ENetPeer *enet_webnet_peer_at(const struct sockaddr_in6 *from)
{
    if (!webHost)
        return NULL;
    for (size_t i = 0; i < webHost->peerCount; ++i)
    {
        ENetPeer *peer = &webHost->peers[i];
        if (peer->state != ENET_PEER_STATE_DISCONNECTED && enet_webnet_same(&peer->address, from))
            return peer;
    }
    return NULL;
}

void enet_webnet_attach(ENetHost *host)
{
    if (!host || !mmulti_webplayersallowed())
        return;
    enet_webnet_detach();
    webHost = host;
    webSocket = host->socket;
    webRunning = 0;
    webnet_init(enet_webnet_udp_out, enet_webnet_log);
    LOG_F(INFO, "Players in web browsers can join on this port (WebTransport and WebRTC).");
}

void enet_webnet_detach(void)
{
    if (!webHost)
        return;
    webnet_shutdown();
    webHost = NULL;
    webSocket = ENET_SOCKET_NULL;
}

void enet_webnet_set_running(int running)
{
    webRunning = running;
}

int enet_socket_send_hook(ENetSocket socket, ENetAddress *address, ENetBuffer *buffers, size_t bufferCount)
{
    if (!webHost || socket != webSocket || !address)
        return ENET_SOCKET_HOOK_PASS;

    struct sockaddr_in6 to;
    enet_webnet_to_sockaddr(address, &to);
    if (!webnet_is_peer(&to))
        return ENET_SOCKET_HOOK_PASS;

    uint8_t datagram[ENET_PROTOCOL_MAXIMUM_MTU];
    size_t const size = enet_webnet_gather(buffers, bufferCount, datagram, sizeof(datagram));
    if (size)
        webnet_send(&to, datagram, size, enet_webnet_clock_ms());
    return (int)size;   // like UDP, a datagram that could not go is lost
}

int enet_socket_receive_hook(ENetSocket socket, ENetAddress *address, ENetBuffer *buffers, size_t bufferCount)
{
    if (!webHost || socket != webSocket || bufferCount != 1)
        return ENET_SOCKET_HOOK_PASS;

    uint64_t const now = enet_webnet_clock_ms();
    webnet_tick(now);
    // Whoever joins now joins a running match; the page asks before it joins
    // (webnet_frag.h), so that a browser of the wrong kind can give up.
    webnet_set_running(webRunning != 0);

    // A player whose browser closed its connection leaves at once, as one who
    // quits does, instead of after the silence time-out.
    struct sockaddr_in6 ended;
    while (webnet_next_closed(&ended))
    {
        ENetPeer *peer = enet_webnet_peer_at(&ended);
        if (peer && peer->state >= ENET_PEER_STATE_CONNECTION_SUCCEEDED && peer->state < ENET_PEER_STATE_ZOMBIE)
        {
            peer->eventData = 0;
            enet_protocol_dispatch_state(webHost, peer, ENET_PEER_STATE_ZOMBIE);
        }
    }

    for (;;)
    {
        struct sockaddr_in6 from;

        // Game datagrams that players in web browsers sent, already unwrapped.
        int bytes = webnet_receive(&from, buffers[0].data, buffers[0].dataLength);
        if (bytes > 0)
        {
            if (address)
                enet_webnet_from_sockaddr(&from, address);
            return bytes;
        }

        struct sockaddr_storage raw;
        socklen_t rawLength = sizeof(raw);
        bytes = recvfrom(socket, (char *)buffers[0].data, (int)buffers[0].dataLength, 0, (struct sockaddr *)&raw, &rawLength);
        if (bytes < 0)
        {
#ifdef _WIN32
            int const error = WSAGetLastError();
            return (error == WSAEWOULDBLOCK || error == WSAECONNRESET || error == WSAEMSGSIZE) ? 0 : -1;
#else
            return (errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
#endif
        }
        if (bytes == 0)
            return 0;

        if (raw.ss_family == AF_INET6)
            memcpy(&from, &raw, sizeof(from));
        else if (raw.ss_family == AF_INET)
        {
            // Not with the dual-stack socket enet opens, but keep it right.
            struct sockaddr_in const *s4 = (struct sockaddr_in const *)&raw;
            memset(&from, 0, sizeof(from));
            from.sin6_family = AF_INET6;
            from.sin6_port = s4->sin_port;
            from.sin6_addr.s6_addr[10] = 0xff;
            from.sin6_addr.s6_addr[11] = 0xff;
            memcpy(&from.sin6_addr.s6_addr[12], &s4->sin_addr, 4);
        }
        else
            continue;

        // The same port also carries the browser transports' own traffic
        // (STUN, DTLS, QUIC). It comes from a browser player's address, or from
        // an address nobody has yet; never from a native player's.
        bool const native = !webnet_is_peer(&from) && enet_webnet_peer_at(&from) != NULL;
        if (!native && webnet_input(&from, buffers[0].data, (size_t)bytes, now))
            continue;   // the transport's; it may have produced a game datagram (above)

        if (address)
            enet_webnet_from_sockaddr(&from, address);
        return bytes;
    }
}

#else
void enet_webnet_attach(ENetHost *host) { UNREFERENCED_PARAMETER(host); }
void enet_webnet_detach(void) { }
void enet_webnet_set_running(int running) { UNREFERENCED_PARAMETER(running); }
#endif

#ifdef __EMSCRIPTEN__
// ---- The web build -----------------------------------------------------------
// One connection, to the host, made by the page (mmulti.cpp's web client, over
// platform/web/webnet-lib.js). Every datagram enet sends goes to the host, and
// every one that comes back is the host's.
#include <emscripten.h>
#include "nnbwebwait.h"

void webclient_enet_open(const char *spec, int defaultPort, int kind);   // mmulti.cpp
int webclient_enet_send(const void *data, int size);
int webclient_enet_read(void *data, int capacity);

static char webHostName[256];     // the host as the player gave it
static ENetAddress webHostAddress;
static int webOpen;

extern "C" {

void enet_web_set_host(ENetAddress *address, const char *name)
{
    Bstrncpyz(webHostName, name ? name : "", sizeof(webHostName));
    // The address is only a name for the one peer: the page connects by name.
    memset(address, 0, sizeof(*address));
    ((uint32_t *)&address->host.s6_addr)[2] = ENET_HOST_TO_NET_32(0xffff);
    ((uint32_t *)&address->host.s6_addr)[3] = ENET_HOST_TO_NET_32(0x7f000001);
}

void enet_web_prepare(ENetAddress *address)
{
    if (webOpen || !address || !webHostName[0])
        return;
    // The kind of connection: 0 whichever works, 1 WebRTC, 2 WebTransport,
    // 3 a WebSocket bridge for tests (the page's ?net=).
    int const kind = EM_ASM_INT({ return Module['nnbNetKind'] | 0; });
    webHostAddress = *address;
    webclient_enet_open(webHostName, address->port, kind);
    webOpen = 1;
}

int enet_web_send(ENetAddress *address, ENetBuffer *buffers, size_t bufferCount)
{
    if (!address || !webOpen)
        return 0;

    uint8_t datagram[ENET_PROTOCOL_MAXIMUM_MTU];
    size_t const size = enet_webnet_gather(buffers, bufferCount, datagram, sizeof(datagram));
    if (size)
        webclient_enet_send(datagram, (int)size);
    return (int)size;   // like UDP: a datagram the connection could not take is lost
}

int enet_web_receive(ENetAddress *address, ENetBuffer *buffers, size_t bufferCount)
{
    if (!webOpen || bufferCount != 1)
        return 0;
    int const bytes = webclient_enet_read(buffers[0].data, (int)buffers[0].dataLength);
    if (bytes > 0 && address)
        *address = webHostAddress;
    return bytes > 0 ? bytes : 0;
}

// Datagrams only arrive between the browser's turns, so a wait gives it one.
// The answer is always "something may have come": enet then reads, and
// comes back here until its time is up.
int enet_web_wait(enet_uint32 *condition, enet_uint64 timeout)
{
    nnb_webWait(timeout > 2 ? 2 : (unsigned)timeout);
    *condition = ENET_SOCKET_WAIT_RECEIVE;
    return 0;
}

}
#endif
