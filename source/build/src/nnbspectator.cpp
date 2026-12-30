// An independent audience on the game's existing ENet socket. Spectators
// consume only an initial world and the authoritative ticks that follow it.
// They never acquire a game index, take part in barriers or send game inputs.
#include "compat.h"
#include "baselayer.h"
#include "log.h"
#include "mmulti.h"
#include "osd.h"
#include "timer.h"
#include "enet.h"
#include "enet_budget.h"
#include "lz4.h"
#include "nnbspectator.h"
#include "nnbendpoint.h"
#include "../../glue/nnbpacket.h"
#include "../../glue/nnbround.h"
#include <deque>
#include <algorithm>

namespace
{
constexpr uint32_t kConnect = 0x4e530101; // NS, protocol 1, watch
constexpr uint32_t kFull = 0x4e530102, kProtected = 0x4e530103, kStalled = 0x4e530104;
constexpr size_t kMaxInputs = 4096, kMaxRoster = 16384, kMaxState = 64 << 20;
constexpr int kGame = 32, kMap = 256;
constexpr char kRequest[] = "nnb:spectate:";
using Frame = nnb_spectator_frame;

struct Viewer
{
    ENetPeer *peer;
    bool ready = false, requested = false;
    bool wantsResults = false, sentResult = false;
    uint32_t lastClock = 0;
    double nextRequest = 0;
    explicit Viewer(ENetPeer *p) : peer(p) {}
};

struct Audience
{
    std::vector<Viewer> viewers;
    bool cut = true, playing = false, inTick = false;
    int tick = 0, rate = 0;
    nnb_spec_bytes roster;
    std::string map;
    double lastState = -1000;
};
Audience audience;
int serverPort;

static auto viewer(ENetPeer const *peer) -> std::vector<Viewer>::iterator
{
    auto &list = audience.viewers;
    return std::find_if(list.begin(), list.end(), [peer](Viewer const &v) { return v.peer == peer; });
}

static bool sendBytes(ENetPeer *peer, const void *bytes, size_t count)
{
    ENetPacket *p = enet_packet_create(const_cast<void *>(bytes), count, ENET_PACKET_FLAG_RELIABLE);
    if (!p)
        return false;
    if (enet_peer_send(peer, 0, p) == 0)
        return true;
    enet_packet_destroy(p);
    return false;
}

// A slow viewer must never hold up a match or cause an unbounded send queue.
static bool deliver(Viewer &v, const void *bytes, size_t count)
{
    if (v.peer->state != ENET_PEER_STATE_CONNECTED)
        return false;
    if (NNB_EnetPeerUnacked(v.peer) < (4u << 20) && sendBytes(v.peer, bytes, count))
        return true;
    enet_peer_disconnect(v.peer, kStalled);
    return false;
}
}

const char *(*g_nnbOpenLocalClient)(int port, NNB_LocalClient role);
void (*g_nnbPollLocalClient)();
NNB_LocalClient g_nnbServerClient;

const char *NNB_LocalClientLog(NNB_LocalClient role, const char *fallback)
{
    if (role == NNB_LocalClient::Player)
        return "nnbuild-player.log";
    if (role == NNB_LocalClient::Spectator)
        return "nnbuild-spectator.log";
    return fallback;
}

void NNB_SpectatorListen(ENetHost const *host)
{
    serverPort = host->address.port;
}

static int openLocalClient(osdcmdptr_t cmd)
{
    if (cmd->numparms)
        return OSDCMD_SHOWHELP;
    auto const role = !Bstrcasecmp(cmd->name, "play") ? NNB_LocalClient::Player : NNB_LocalClient::Spectator;
    const char *why = nullptr;
    if (!g_forceHeadless || !g_nnbOpenLocalClient)
        why = "use this command on a native dedicated server";
    else if (!serverPort)
        why = "the server is not listening yet";
    else
        why = g_nnbOpenLocalClient(serverPort, role);
    if (why)
        OSD_Printf("Cannot %s: %s.\n", cmd->name, why);
    return OSDCMD_OK;
}

void NNB_RegisterLocalClientCommands()
{
    OSD_RegisterFunction("play", "play: join this server as a player in a separate window", openLocalClient);
    OSD_RegisterFunction("spectate", "spectate: open this server in a separate spectator window", openLocalClient);
}

void NNB_SpectatorReset()
{
    serverPort = 0;
    audience = Audience();
}
int NNB_SpectatorCount() { return (int)audience.viewers.size(); }

bool NNB_SpectatorEvent(ENetEvent const &event, int limit, bool passwordProtected)
{
    auto &list = audience.viewers;
    auto it = viewer(event.peer);
    if (event.type == ENET_EVENT_TYPE_CONNECT)
    {
        if (it != list.end())
            list.erase(it);  // ENet reused a peer that was reset locally.
        if (event.data != kConnect)
            return false;
        if (NNB_SpectatorCount() >= limit || passwordProtected)
        {
            enet_peer_disconnect_now(event.peer, passwordProtected ? kProtected : kFull);
            return true;
        }
        event.peer->data = nullptr;
        enet_peer_timeout(event.peer, ENET_PEER_TIMEOUT_LIMIT, 4000, 10000);
        list.emplace_back(event.peer);
        // A server can be waiting at a barrier with no ticks at all.
        uint8_t const wait = Frame::Waiting;
        deliver(list.back(), &wait, 1);
        LOG_F(INFO, "Spectator connected (%d/%d).", NNB_SpectatorCount(), limit);
        return true;
    }
    if (it == list.end())
        return false;
    if (event.type == ENET_EVENT_TYPE_RECEIVE)
    {
        // Results are opt-in. Older viewers only understand world and input
        // frames, and older hosts ignore the extra one-byte subscription.
        if (event.packet->dataLength == 1)
        {
            if (event.packet->data[0] == Frame::World) it->requested = true;
            if (event.packet->data[0] == Frame::Round) it->wantsResults = true;
        }
        enet_packet_destroy(event.packet);
    }
    else if (event.type == ENET_EVENT_TYPE_DISCONNECT || event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT)
    {
        list.erase(it);
        LOG_F(INFO, "Spectator disconnected (%d/%d).", NNB_SpectatorCount(), limit);
        if (list.empty())
            audience = Audience();  // the server socket is still open
    }
    return true;
}

void NNB_BroadcastPlayers(ENetHost *host, uint8_t channel, ENetPacket *packet)
{
    if (!NNB_SpectatorHosting())
    {
        enet_host_broadcast(host, channel, packet);
        return;
    }
    for (size_t i = 0; i < host->peerCount; ++i)
    {
        ENetPeer *p = host->peers + i;
        if (p->state == ENET_PEER_STATE_CONNECTED && viewer(p) == audience.viewers.end())
            enet_peer_send(p, channel, packet);
    }
    if (!packet->referenceCount)
        enet_packet_destroy(packet);
}

void NNB_SpectatorCut() { audience.cut = true; }

void NNB_SpectatorIdle()
{
    audience.inTick = false;
    if (!audience.playing)
        return;
    for (Viewer &v : audience.viewers)
    {
        uint8_t const wait = Frame::Waiting;
        deliver(v, &wait, 1);
        v.ready = false;
    }
    audience.playing = false;
    audience.cut = true;
}

bool NNB_SpectatorBegin(int tick, int rate, nnb_spec_bytes const &roster, std::string const &map)
{
    auto &a = audience;
    if (a.cut || !a.playing || tick != a.tick + 1 || rate != a.rate || roster != a.roster || map != a.map)
    {
        for (auto &v : a.viewers)
            v.ready = false;
        a.roster = roster;
        a.map = map;
        a.rate = rate;
        a.cut = false;
    }
    a.tick = tick;
    a.inTick = a.playing = true;
    // Coalesce joins on the same tick. A client asking for a refresh never
    // causes state reloads for any of the other spectators.
    double const now = timerGetFractionalTicks();
    bool needed = false;
    for (Viewer &v : a.viewers)
    {
        if (v.requested && now >= v.nextRequest)
            v.ready = false;
        needed |= !v.ready;
    }
    return needed && now - a.lastState >= 200;
}

void NNB_SpectatorState(const char *game, const uint8_t *state, int32_t size)
{
    auto &a = audience;
    a.lastState = timerGetFractionalTicks();
    if (!state || size <= 0 || size > (int)kMaxState || a.roster.size() > kMaxRoster)
        return;
    nnb_spec_bytes packet(1 + 1 + 2 + 4 + kGame + kMap + a.roster.size() + LZ4_compressBound(size));
    auto w = NNB_Writer(packet.data(), (int)packet.size());
    NNB_Put8(&w, Frame::World);
    NNB_Put8(&w, a.rate);
    NNB_Put16(&w, (uint16_t)a.roster.size());
    NNB_Put32(&w, size);
    NNB_PutText(&w, game, kGame);
    NNB_PutText(&w, a.map.c_str(), kMap);
    NNB_PutBytes(&w, a.roster.data(), (int)a.roster.size());
    int const packed = LZ4_compress_default((const char *)state, (char *)w.buf + w.len, size, w.cap - w.len);
    if (!w.ok || !packed)
        return;
    for (Viewer &v : a.viewers)
        if (!v.ready)
        {
            v.ready = deliver(v, packet.data(), w.len + packed);
            v.sentResult = false;
            v.lastClock = 0;
            v.requested = false;
            v.nextRequest = a.lastState + 1500;
        }
}

bool NNB_SpectatorCheckDue()
{
    return audience.inTick && audience.rate > 0 && audience.tick % audience.rate == 0;
}

void NNB_SpectatorInputs(nnb_spec_bytes const &inputs, uint32_t check)
{
    if (!audience.inTick)
        return;
    audience.inTick = false;
    uint8_t packet[5 + kMaxInputs];
    auto w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, Frame::Inputs);
    NNB_Put32(&w, check);
    if (!inputs.empty() && !NNB_PutBytes(&w, inputs.data(), (int)inputs.size()))
    {
        NNB_SpectatorCut();
        return;
    }
    for (Viewer &v : audience.viewers)
    {
        if (!v.ready) continue;
        v.ready = deliver(v, packet, w.len);
        if (!v.ready || !v.wantsResults) continue;
        uint32_t const now = timerGetTicks();
        bool const final = nnbround::intermission();
        if (!final) v.sentResult = false;
        if (final ? v.sentResult : v.lastClock && now - v.lastClock < 2000) continue;
        uint8_t bytes[1 + nnbround::maxWire] = {Frame::Round};
        int const n = nnbround::write(bytes + 1, nnbround::maxWire, now, true);
        if (!final) v.lastClock = now;
        if (n)
        {
            v.ready = deliver(v, bytes, 1 + n);
            v.sentResult = final && v.ready;
        }
    }
}

// Viewer. No network-supplied filename is opened and nothing is saved.
namespace
{
ENetHost *client = nullptr;
ENetPeer *hostPeer = nullptr;
double started = 0;
bool initialized = false, accepted = false, synchronized = false;
std::deque<Frame> queue;

static bool receiveFrame(const ENetPacket *p)
{
    if (p->dataLength < 1 || p->dataLength > (8 << 20))
        return false;
    auto r = NNB_Reader(p->data, (int)p->dataLength);
    Frame f;
    int const type = NNB_Get8(&r);
    if (type == Frame::Waiting)
    {
        if (NNB_ReadLeft(&r))
            return false;
        synchronized = false;
        queue.clear();
    }
    else if (type == Frame::World)
    {
        f.type = Frame::World;
        f.rate = NNB_Get8(&r);
        unsigned const roster = NNB_Get16(&r), raw = NNB_Get32(&r);
        char game[kGame], map[kMap];
        if (!NNB_GetText(&r, game, sizeof(game)) || !NNB_GetText(&r, map, sizeof(map)) ||
            !*game || !f.rate || f.rate > 240 || !roster || roster > kMaxRoster || !raw || raw > kMaxState)
            return false;
        f.game = game;
        f.map = map;
        if (f.game.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != std::string::npos ||
            f.map.find_first_of("\\/:\r\n") != std::string::npos || f.map.find("..") != std::string::npos)
            return false;
        f.roster.resize(roster);
        if (!NNB_GetBytes(&r, f.roster.data(), (int)roster) || !NNB_ReadLeft(&r))
            return false;
        queue.clear();
        f.bytes.resize(raw);
        if (LZ4_decompress_safe((const char *)r.buf + r.pos, (char *)f.bytes.data(), NNB_ReadLeft(&r), (int)raw) != (int)raw)
            return false;
        synchronized = true;
    }
    else if (type == Frame::Round)
    {
        f.type = Frame::Round;
        if (NNB_ReadLeft(&r) > nnbround::maxWire || queue.size() >= 512)
            return false;
        if (!synchronized)
            return true;
        f.bytes.assign(r.buf + r.pos, r.buf + r.len);
    }
    else if (type == Frame::Inputs)
    {
        f.type = Frame::Inputs;
        f.check = NNB_Get32(&r);
        if (!r.ok || NNB_ReadLeft(&r) > (int)kMaxInputs || queue.size() >= 512)
            return false;
        if (!synchronized)
            return true;
        f.bytes.assign(r.buf + r.pos, r.buf + r.len);
    }
    else
        return false;
    accepted = true;
    queue.emplace_back(std::move(f));
    return true;
}
}

const char *NNB_SpectatorAddress(const char *path)
{
    constexpr auto n = sizeof(kRequest) - 1;
    return path && !strncmp(path, kRequest, n) ? path + n : nullptr;
}

bool NNB_SpectatorPending() { return NNB_SpectatorAddress(g_nnbDemoPlay) != nullptr; }

char g_spectatorLabel[24] = "SPECTATOR OFF";
static bool s_spectate = false;
bool NNB_SpectatorSelected() { return s_spectate; }
void NNB_ToggleSpectator()
{
    s_spectate = !s_spectate;
    Bstrcpy(g_spectatorLabel, s_spectate ? "SPECTATOR ON" : "SPECTATOR OFF");
}

const char *NNB_SpectatorRequest(const char *endpoint, bool fromStartup)
{
    char host[256];
    int port = 23513;
    if (!endpoint || !NNB_ParseEndpoint(endpoint, host, sizeof(host), port))
        return "use a server address like host:23513";
    if (numplayers > 1 || g_forceHeadless || g_nnbDemoMode == NNB_DEMOMODE_PLAY)
        return "leave the current match first";
#ifdef __EMSCRIPTEN__
    if (!fromStartup)
        mmulti_webrestart("spectate", endpoint);
#else
    (void)fromStartup;
#endif
    Bsnprintf(g_nnbDemoPlay, sizeof(g_nnbDemoPlay), "%s%s", kRequest, endpoint);
    return nullptr;
}

const char *NNB_SpectatorConnect(const char *endpoint, bool mmulti)
{
    char host[256];
    int port = 23513;
    if (!NNB_ParseEndpoint(endpoint, host, sizeof(host), port))
        return "invalid spectator address";
    if (enet_initialize() != 0)
        return "network initialization failed";
    initialized = true;
    ENetAddress address = {};
    if (enet_address_set_host(&address, host) < 0)
        return "could not resolve server address";
    address.port = (enet_uint16)port;
    client = enet_host_create(nullptr, 1, 1, 0, 0);
    if (!client)
        return "could not open spectator socket";
    if (mmulti)
    {
        client->checksum = enet_crc32;
        client->mtu = client->peers[0].mtu = MMULTI_MTU;
    }
    client->maximumPacketSize = 8 << 20;
    client->maximumWaitingData = 12 << 20;
    mmulti_portablesnapshot = 1;
    hostPeer = enet_host_connect(client, &address, 1, kConnect);
    if (!hostPeer)
        return "could not connect to the server";
    started = timerGetFractionalTicks();
    accepted = synchronized = false;
    LOG_F(INFO, "Spectating %s:%d.", host, port);
    return nullptr;
}

const char *NNB_SpectatorPoll()
{
    ENetEvent ev;
    int rc = 0;
    for (int i = 0; i < 128 && (rc = enet_host_service(client, &ev, 0)) > 0; ++i)
    {
        if (ev.type == ENET_EVENT_TYPE_CONNECT)
        {
            uint8_t const request = Frame::Round;
            sendBytes(ev.peer, &request, 1);
        }
        if (ev.type == ENET_EVENT_TYPE_RECEIVE)
        {
            bool const valid = receiveFrame(ev.packet);
            enet_packet_destroy(ev.packet);
            if (!valid)
                return "server sent incompatible spectator data";
        }
        if (ev.type == ENET_EVENT_TYPE_DISCONNECT || ev.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT)
        {
            hostPeer = nullptr;
            switch (ev.data)
            {
                case kFull: return "all spectator slots are in use";
                case kProtected: return "spectating is disabled for private matches";
                case kStalled: return "spectator connection fell too far behind";
                default: return accepted ? "server disconnected" : "server did not accept a spectator";
            }
        }
    }
    if (rc < 0)
        return "spectator connection lost";
    if (!accepted && timerGetFractionalTicks() - started > 20000)
        return "spectator connection timed out";
    return nullptr;
}

int NNB_SpectatorQueued() { return (int)queue.size(); }
nnb_spectator_frame NNB_SpectatorNext()
{
    Frame f = std::move(queue.front());
    queue.pop_front();
    return f;
}

void NNB_SpectatorResync()
{
    uint8_t const request = Frame::World;
    sendBytes(hostPeer, &request, 1);
    synchronized = false;
    queue.clear();
}

void NNB_SpectatorClose()
{
    if (client) nnbround::reset();
    if (hostPeer)
        enet_peer_disconnect_now(hostPeer, 0);
    if (client)
        enet_host_destroy(client);
    if (initialized)
        enet_deinitialize();
    initialized = false;
    client = nullptr;
    hostPeer = nullptr;
    queue.clear();
}
