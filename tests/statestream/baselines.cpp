// Exercise the real key, datagram and snapshot readers without a network.
#include "nnbstream.h"
#include "nnblatejoin.h"
#include "nnbrewindstate.h"
#include "enet.h"
#include "enet_budget.h"

#include <cassert>
#include <vector>

static nnb_streamhost_t host{};
static nnb_streamplayer_t client{};
using Body = std::vector<uint8_t>;

unsigned mmulti_netcopies() { return 0; }
uint32_t g_nnbStateLoads;
// miniz normally uses the engine's allocator.
void *_xmalloc(bsize_t n) { return malloc(n); }
void *_xrealloc(void *ptr, bsize_t n) { return realloc(ptr, n); }
void _xfree(void *ptr) { free(ptr); }

// Keep one client's key in flight over two rekeys, including ID wrap.
// The other client must still get snapshots at its regular cadence.
struct Match
{
    Body state, received[2];
    bool ready[2] = {};
    bool receiveSnapshots = false;
    int datagrams[2] = {};
    int tick = 0;
    bool there(int) { return true; }
    bool mayWrite() { return true; }
    char const *name(int p) { return p ? "slow" : "playing"; }
    int chunk() { return 1000; }
    int keyBudget(int p, int) { return ready[p] ? 16 : 0; }
    void say(int, char const *) {}
    void stream(int p, uint8_t const *data, int len)
    {
        ++datagrams[p];
        if (receiveSnapshots && !p)
            NNB_StreamPlayerDatagram(&client, data, len);
    }
    void send(int p, int id, uint8_t const *piece, int len, bool key)
    {
        assert(key && host.peer[p].sendId == id);
        assert(NNB_StateGet16(piece) * chunk() == (int)received[p].size());
        received[p].insert(received[p].end(), piece + NNB_RESYNC_PIECE_HEAD, piece + len);
    }

    uint8_t *write(int32_t *size, int32_t *at)
    {
        *at = ++tick;
        *size = NNB_STATE_HEAD + (int)state.size();
        auto *data = (uint8_t *)calloc(1, *size);
        memcpy(data, "NNBS", 4);
        NNB_StatePut16(data + 6, 1);
        NNB_StatePut32(data + 8, 23);
        NNB_StatePut16(data + 16, 3);
        memcpy(data + NNB_STATE_HEAD, state.data(), state.size());
        return data;
    }

    int deliver(int p, nnb_streamplayer_t &player, int now, bool delta, bool large = false)
    {
        auto &peer = host.peer[p];
        auto &data = received[p];
        assert(peer.sending && !peer.sent);
        ready[p] = true;
        for (int i = 0; i < 100 && !peer.sent; ++i)
            NNB_StreamHostPump(&host, 2, *this, now + i * 32);
        ready[p] = false;
        assert(peer.sent && peer.msgLen == (int)data.size());
        assert(!!(NNB_StateGet16(data.data() + 6) & NNB_STREAM_KEY_DELTA) == delta);
        assert(delta && !large ? data.size() < 500 : data.size() > 20000);
        char const *why = nullptr;
        int32_t answer, at;
        assert(NNB_StreamPlayerKey(&player, data.data(), data.size(), now, &at, &answer, &why));
        assert(!why && NNB_StreamHostAck(&host, p, answer, true));
        assert(!peer.sending && peer.holds && peer.heldId == data[32]);
        data.clear();
        return answer;
    }
};

static void checkPendingJoins()
{
    struct Admission { int slot, tick; bool gone; };
    nnb_pendingjoins_t<Admission, 5> joins;
    Admission next{};
    assert(!joins.take(1, next));
    assert(!joins.add({ -1, 5, false }));
    assert(!joins.add({ 5, 5, false }));
    // Reclaimed slots need not be announced in numerical order.
    assert(joins.add({ 4, 88, false }));
    assert(joins.add({ 2, 90, false }));
    assert(joins.add({ 3, 92, false }));
    assert(!joins.add({ 2, 93, false }));
    joins.find(2)->gone = true;  // the disconnect precedes the spawn
    assert(joins.readyEnd(80) == 80 && joins.readyEnd(101) == 88);
    assert(!joins.take(87, next));
    assert(joins.take(88, next) && next.slot == 4 && !next.gone);
    assert(!joins.find(4) && joins.readyEnd(101) == 90);
    assert(joins.take(93, next) && next.slot == 2 && next.gone);
    assert(joins.take(93, next) && next.slot == 3 && !next.gone);
    assert(!joins.take(93, next) && joins.readyEnd(101) == 101);
    assert(joins.add({ 2, 95, false }));
    assert(joins.take(95, next) && next.slot == 2 && !next.gone);
}

static void checkBarrierSilence()
{
    ENetHost host{};
    ENetPeer peer{};
    peer.host = &host;
    host.serviceTime = 20000;
    // Uninitialized clocks and load-time traffic both keep the long
    // timeout. A transport ACK counts even if no input is being sent.
    assert(!NNB_EnetBarrierSilent(&peer, 6000, 5000));
    peer.lastReceiveTime = 14001;
    assert(!NNB_EnetBarrierSilent(&peer, 6000, 5000));
    peer.lastReceiveTime = 13999;
    assert(!NNB_EnetBarrierSilent(&peer, 4999, 5000));
    assert(NNB_EnetBarrierSilent(&peer, 6000, 5000));
    host.serviceTime = 3000;
    peer.lastReceiveTime = UINT32_MAX - 3000;
    assert(NNB_EnetBarrierSilent(&peer, 6000, 5000));
    assert(!NNB_EnetBarrierSilent(&peer, 7000, 5000));
}

static void checkKeyBudget()
{
    ENetPeer peer{};
    auto &list = peer.outgoingReliableCommands.sentinel;
    list.next = list.previous = &list;
    assert(!NNB_EnetKeyBudget(&peer, 2, 1024));
    peer.state = ENET_PEER_STATE_CONNECTED;
    peer.channelCount = 2;
    peer.windowSize = 65536;
    peer.packetThrottle = ENET_PEER_PACKET_THROTTLE_SCALE;
    assert(NNB_EnetKeyBudget(&peer, 2, 1024) == 4); // no separate lane
    peer.channelCount = 3;
    int const packet = 1024 + 9;
    int const limit = 48 * 1024;
    assert(NNB_EnetKeyBudget(&peer, 2, 1024) == limit / packet);
    peer.reliableDataInTransit = limit - packet;
    assert(NNB_EnetKeyBudget(&peer, 2, 1024) == 1);
    ENetOutgoingCommand pending{};
    list.next = list.previous = &pending.outgoingCommandList;
    pending.outgoingCommandList.next = pending.outgoingCommandList.previous = &list;
    pending.fragmentLength = packet;
    assert(!NNB_EnetKeyBudget(&peer, 2, 1024));
    peer.reliableDataInTransit = 0;
    peer.packetThrottle /= 2;
    assert(NNB_EnetKeyBudget(&peer, 2, 1024) == limit / 2 / packet - 1);
    peer.packetThrottle = 0;
    assert(!NNB_EnetKeyBudget(&peer, 2, 1024));
    list.next = list.previous = &list;
    peer.reliableDataInTransit = 160;
    assert(NNB_EnetKeyBudget(&peer, 2, 1024) == 1);
}

static void checkSlowJoin()
{
    Match game;
    nnb_streamplayer_t slow{};
    unsigned value = 457;
    for (int i = 0; i < 32000; ++i)
    {
        value = value * 1664525u + 1013904223u;
        game.state.push_back(value >> 24);
    }
    host.nextId = 254;
    host.hz = 10;
    host.kb = 48;
    NNB_StreamHostState(&host, 1, game, 1000);
    assert(!NNB_StreamHostState(&host, 1, game, 1100));
    assert(host.firstBytes && !game.datagrams[0]);
    int const written = game.tick;
    assert(!NNB_StreamHostState(&host, 1, game, 1200));
    assert(game.tick == written);
    game.ready[0] = true;
    NNB_StreamHostPump(&host, 1, game, 1200);
    assert(host.peer[0].msgNext == 16);
    NNB_StreamHostPump(&host, 1, game, 1201);
    assert(host.peer[0].msgNext == 16);
    NNB_StreamHostPump(&host, 1, game, 1206);
    assert(host.peer[0].msgNext == 19);
    game.deliver(0, client, 1240, false);
    assert(NNB_StreamHostState(&host, 2, game, 1300));
    assert(host.peer[1].sending && !host.peer[1].chargedBytes);
    assert(NNB_StreamHostState(&host, 2, game, 1400));
    assert(game.datagrams[0] == 2 && !game.datagrams[1]);
    for (int now : {6100, 11200})
    {
        ++game.state[0];
        host.lastKeyBytes = 30000;  // schedule a normal rekey
        assert(NNB_StreamHostState(&host, 2, game, now));
        game.deliver(0, client, now, true);
    }
    assert(host.key[0].id == 0 && host.key[1].id == 255);
    auto const initial = game.deliver(1, slow, 11201, false);
    assert(host.peer[1].heldId == 254);
    for (int now : {11500, 11800})
    {
        assert(NNB_StreamHostState(&host, 2, game, now));
        game.deliver(1, slow, now, true);
    }
    assert(host.peer[1].heldId == 0 && game.datagrams[1] > 0);
    assert(memcmp(NNB_StreamKeyBody(&slow.key), game.state.data(), game.state.size()) == 0);
    assert(NNB_StreamHostAck(&host, 1, initial, true));
    assert(host.peer[1].heldId == 0);
    assert(NNB_StreamHostAck(&host, 1, NNB_STREAM_ACK, false));
    assert(!host.peer[1].holds);
    // The second peer needs a fresh key. While it is still pending, an
    // unusually large change cannot fit the unreliable snapshot format.
    // The existing player should get a reliable update immediately.
    assert(NNB_StreamHostState(&host, 2, game, 12100));
    assert(host.peer[1].sending);
    for (int i = 0; i < 80000; i++)
    {
        value = value * 1664525u + 1013904223u;
        game.state.push_back(value >> 24);
    }
    assert(!NNB_StreamHostState(&host, 2, game, 12500));
    assert(host.peer[0].sending && host.peer[0].chargedBytes >= 80000);
    game.deliver(0, client, 12500, true, true);
    game.deliver(1, slow, 12500, false);
    assert(NNB_StreamHostState(&host, 2, game, 13600));
    game.deliver(1, slow, 13600, true, true);
    assert(memcmp(NNB_StreamKeyBody(&slow.key), game.state.data(), game.state.size()) == 0);
    assert(NNB_StreamNextDelta(&host, 0));
    NNB_StreamHostNewCount(&host);
    assert(!NNB_StreamNextDelta(&host, 0));
    assert(NNB_StreamHostAck(&host, 1, initial, true));
    assert(!host.peer[1].holds);
    NNB_StreamPlayerReset(&slow);
    NNB_StreamPlayerReset(&client);
    NNB_StreamHostReset(&host);
}

static void install(Body const &body, uint8_t id, uint8_t epoch, bool delta)
{
    auto &key = host.key[0];
    NNB_StreamKeyFree(&host.key[1]);
    host.key[1] = key;
    key = {};
    int32_t const len = (int32_t)body.size();
    uint8_t *state = (uint8_t *)malloc(NNB_STATE_HEAD + len);
    assert(state);
    memcpy(state + NNB_STATE_HEAD, body.data(), len);
    key = { state, len, len, id, NNB_StreamSum(body.data(), len), 1, id, epoch, true };
    int32_t size, tick, answer;
    char const *why = nullptr;
    auto msg = NNB_StreamKeyMessage(&host, delta ? &host.key[1] : nullptr, 1, 23, 3, &size);
    assert(msg && NNB_StreamPlayerKey(&client, msg, size, 1, &tick, &answer, &why));
    assert(tick == id && !why);
    assert(NNB_StreamResumeEpoch(&client) == epoch);
    if (!delta)
    {
        nnb_streamplayer_t legacy{};
        NNB_StatePut16(msg + 6, 0);
        assert(NNB_StreamPlayerKey(&legacy, msg, size, 1, &tick, &answer, &why));
        assert(NNB_StreamResumeEpoch(&legacy) == -1);
        NNB_StreamPlayerReset(&legacy);
    }
    free(msg);
}

static void sendSnapshot(int tick, int base, Body const &body)
{
    auto const &key = host.key[base];
    int const raw = (int)body.size(), n = raw > key.raw ? raw : key.raw;
    Body runs(NNB_StreamDiffBound(n));
    int const zsize = NNB_StreamDiff(body.data(), raw, NNB_StreamKeyBody(&key), key.raw, runs.data());
    int32_t len;
    auto msg = NNB_StreamPack(runs.data(), zsize, NNB_STREAM_SNAP_HEAD, &len);
    assert(msg && len <= NNB_STREAM_FRAG);
    msg[0] = NNB_STREAM_VERSION;
    msg[1] = key.id;
    msg[2] = key.epoch;
    NNB_StatePut32(msg + 4, tick);
    NNB_StatePut32(msg + 8, raw);
    NNB_StatePut32(msg + 12, n);
    NNB_StatePut32(msg + 16, zsize);
    NNB_StreamPut64(msg + 20, NNB_StreamSum(body.data(), raw));
    NNB_StatePut32(msg + 28, len);
    Body packet(NNB_STREAM_FRAG_HEAD + len);
    NNB_StatePut16(packet.data(), tick);
    packet[3] = 1;
    memcpy(packet.data() + NNB_STREAM_FRAG_HEAD, msg, len);
    NNB_StreamPlayerDatagram(&client, packet.data(), (int)packet.size());
    free(msg);
}

static nnb_streamsnap_t *findSnapshot(int tick)
{
    for (auto &q : client.queue)
        if (q.msg && q.tick == tick)
            return &q;
    return nullptr;
}

// Redneck rendered ticks 203, 202, then 205. A packet poll between
// two pictures had loaded an older state without running the replay.
static void checkReplayStart()
{
    struct Player
    {
        int32_t at = 203;
        bool silent = false;
        int32_t tick() { return at; }
        int32_t hostEnd() { return 256; }
        void done(int32_t, int32_t, bool ok) { assert(ok); }
        void say(int, const char *) {}
        void quiet(bool on) { silent = on; }
        const char *take(const uint8_t *, int32_t, int32_t *tick)
        {
            at = *tick;
            return nullptr;
        }
    } player;
    nnb_resyncplayer_t sync{};
    NNB_ResyncPlayerSetup(&sync);
    auto apply = [&](nnb_streampass_t pass, uint32_t when) {
        return NNB_StreamPlayerTick(&client, &sync, player, when, pass);
    };
    using Pass = nnb_streampass_t;
    install(Body(150, 2), 1, 1, false);
    sendSnapshot(202, 0, Body(150, 3));
    assert(!apply(Pass::poll, 1000));
    assert(!apply(Pass::poll, 1005));
    assert(player.at == 203 && !player.silent && findSnapshot(202));
    assert(apply(Pass::beforeTick, 1010));
    assert(player.at == 202 && player.silent && sync.catchUpTo == 203);
    assert(!apply(Pass::beforeTick, 1010) && player.silent);
    ++player.at;
    assert(!apply(Pass::beforeTick, 1010) && !player.silent);

    // A newer, exact state can supersede the delayed one. A blocked
    // client can still jump forward without waiting for another input.
    sendSnapshot(203, 0, Body(150, 4));
    ++player.at;
    assert(!apply(Pass::poll, 1100));
    sendSnapshot(204, 0, Body(150, 5));
    assert(apply(Pass::poll, 1110));
    assert(!findSnapshot(203) && !player.silent && player.at == 204);
    sendSnapshot(240, 0, Body(150, 6));
    assert(apply(Pass::poll, 1200));
    assert(player.at == 240 && !player.silent && client.again == 1 && client.jumped == 1);
    NNB_StreamPlayerReset(&client);
    NNB_StreamHostReset(&host);
}

static void check(int tick, Body const &expected)
{
    auto q = findSnapshot(tick);
    assert(q);
    char const *why;
    bool lost;
    int32_t size;
    auto data = NNB_StreamPlayerOpen(&client, q, &size, &why, &lost);
    assert(data && !why && !lost && size == int(NNB_STATE_HEAD + expected.size()));
    assert(!memcmp(data + NNB_STATE_HEAD, expected.data(), expected.size()));
}

// A large state with enough repetition to make the two wire encodings
// noticeably different. Leave the second player's key in flight.
struct BusyMatch : Match
{
    nnb_streamplayer_t other{};

    explicit BusyMatch(int bytes = 26000)
    {
        host.hz = 10;
        host.kb = 48;
        state.resize(bytes);
        unsigned value = 12542;
        auto change = [&]() {
            for (auto &v : state)
            {
                value = value * 1664525u + 1013904223u;
                v = value >> 27;
            }
        };
        change();
        NNB_StreamHostState(&host, 2, *this, 1000);
        deliver(0, client, 1100, false);
        change();
    }

    ~BusyMatch()
    {
        NNB_StreamPlayerReset(&other);
        NNB_StreamPlayerReset(&client);
        NNB_StreamHostReset(&host);
    }
};

// Two players receive the same ticks with different compression. At
// 48 KB/s the smaller one can afford its next update sooner.
static void checkMixedRates()
{
    BusyMatch game;
    game.deliver(1, game.other, 1100, false);
    auto &legacy = host.peer[1];
    legacy.canDeflate = legacy.canReuse = false;
    assert(NNB_StreamHostState(&host, 2, game, 1200));
    int const small = game.datagrams[0], large = game.datagrams[1];
    assert(small && small < large);
    assert(host.peer[0].chargedBytes < legacy.chargedBytes);
    assert(!NNB_StreamHostState(&host, 2, game, 1300));
    assert(NNB_StreamHostState(&host, 2, game, 1720));
    assert(game.datagrams[0] > small && game.datagrams[1] == large);
    assert(NNB_StreamHostState(&host, 2, game, 1970));
    assert(game.datagrams[1] > large);
    NNB_StreamHostNewcomer(&host, 1);
    assert(!legacy.updates.started && !legacy.chargedBytes);
    // Invalidate the current baseline. A fresh key starts a fresh
    // budget even when the previous update was large.
    auto &first = host.peer[0];
    int const ack = NNB_STREAM_ACK | (host.epoch << 8) | first.heldId;
    assert(NNB_StreamHostAck(&host, 0, ack, false));
    assert(!first.holds && first.chargedBytes);
    NNB_StreamHostState(&host, 2, game, 2100);
    game.deliver(0, client, 2120, false);
    assert(!first.updates.started && !first.chargedBytes);
    assert(NNB_StreamHostState(&host, 2, game, 2220));
    NNB_StreamHostHeard(&host, 1);
    assert(NNB_StreamHostFeeds(&host, game, 1));
    NNB_StreamHostNewCount(&host);
    assert(!first.updates.started && !first.chargedBytes);
    // The async player has not resumed. A player that never used
    // async inputs still receives the level's first key as usual.
    assert(NNB_StreamHostFeeds(&host, game, 0));
    assert(!NNB_StreamHostFeeds(&host, game, 1));
    NNB_StreamHostHeard(&host, 0);
    NNB_StreamHostNewCount(&host);
    auto const epoch = host.epoch;
    assert(!NNB_StreamHostPump(&host, 2, game, 2250));
    assert(host.key[0].have && epoch == host.epoch);
    assert(!NNB_StreamHostFeeds(&host, game, 1));
    NNB_StreamHostHeard(&host, 1);
    assert(NNB_StreamHostFeeds(&host, game, 1));
}

// A legacy packet exceeds the fragment limit while a compressed one
// still fits. Whichever player occupies slot zero, only the legacy peer
// should need the separate reliable transfer.
static void checkMixedOversize(int old)
{
    BusyMatch game(53000);
    game.deliver(1, game.other, 1100, false);
    auto &legacy = host.peer[old];
    auto &current = host.peer[1 - old];
    legacy.canDeflate = legacy.canReuse = false;
    assert(NNB_StreamHostState(&host, 2, game, 2200));
    assert(!game.datagrams[old] && game.datagrams[1 - old]);
    assert(legacy.sending && !legacy.offered);
    assert(current.offered);
}

static void checkStaggeredKeys()
{
    BusyMatch game;
    assert(NNB_StreamHostState(&host, 2, game, 1200));
    // The second peer gets its first update a little later. Both peers
    // should get the same reusable snapshot on the next key change.
    game.deliver(1, game.other, 1380, false);
    assert(NNB_StreamHostState(&host, 2, game, 1400));
    auto &first = host.peer[0];
    auto &second = host.peer[1];
    assert(first.updates.lastMs == 1200 && second.updates.lastMs == 1400);
    assert(NNB_StreamHostState(&host, 2, game, 1720));
    assert(first.offered && second.offered);
    assert(!first.updates.earlyMs && second.updates.earlyMs);
    assert(first.chargedBytes == second.chargedBytes);
    int const written = game.tick;
    assert(!NNB_StreamHostState(&host, 2, game, 1820));
    assert(written == game.tick);
    int const ack = NNB_STREAM_ACK | NNB_STREAM_FEATURES | (host.epoch << 8) | first.sendId;
    assert(NNB_StreamHostAck(&host, 0, ack, true));
    // Losing the other offer costs a reliable retry only on that link.
    uint32_t const cost = first.chargedBytes;
    game.deliver(1, game.other, 1720 + NNB_STREAM_REUSE_MS, true, true);
    assert(second.chargedBytes > cost && first.chargedBytes == cost);
    int const before = game.datagrams[1];
    assert(NNB_StreamHostState(&host, 2, game, 2250));
    assert(game.datagrams[1] == before);
}

// Keep a reliable backup in flight even after the host sees the ACK
// for the corresponding datagrams. The next offer may overtake it.
struct DelayedKey : Match
{
    nnb_resyncplayer_t incoming{};
    int warnings = 0, replies = 0;
    bool accepted = false;
    void send(int p, int id, uint8_t const *piece, int len, bool key)
    {
        assert(key && p == 0);
        uint8_t packet[1 + NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
        packet[0] = id;
        memcpy(packet + 1, piece, len);
        NNB_ResyncPlayerPiece(&incoming, packet, 1 + len);
    }
    void say(int, char const *) { ++warnings; }
    void done(int32_t, int32_t, bool ok) { ++replies; accepted = ok; }

    void queueSmallKey(bool delta)
    {
        uint8_t piece[NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX]{};
        int32_t bytes;
        auto *m = NNB_StreamKeyMessage(&host, delta ? &host.key[1] : nullptr, 1, 23, 3, &bytes);
        assert(m && bytes <= NNB_RESYNC_PIECE_MAX);
        NNB_StatePut16(piece + 2, 1);
        NNB_StatePut16(piece + 4, bytes);
        memcpy(piece + NNB_RESYNC_PIECE_HEAD, m, bytes);
        send(0, m[32], piece, NNB_RESYNC_PIECE_HEAD + bytes, true);
        free(m);
    }
};

static void checkKeyAge()
{
    DelayedKey old, missing, next;
    install(Body(128, 1), 12, 4, false);
    old.queueSmallKey(false);
    install(Body(128, 2), 13, 4, true);
    NNB_StreamPlayerRun(&client, &old.incoming, old, 1000);
    assert(!old.replies && !old.warnings && client.key.id == 13);

    // A genuinely newer key whose base is missing must still ask for
    // repair. A lower tick at the start of the next level must be accepted.
    missing.queueSmallKey(true);
    nnb_streamplayer_t newcomer{};
    NNB_StreamPlayerRun(&newcomer, &missing.incoming, missing, 1100);
    assert(missing.replies == 1 && !missing.accepted && missing.warnings == 1);
    NNB_StreamPlayerReset(&newcomer);
    NNB_StreamPlayerNewCount(&client);
    host.key[0].epoch = 5;
    host.key[0].tick = 1;
    next.queueSmallKey(false);
    NNB_StreamPlayerRun(&client, &next.incoming, next, 1200);
    assert(next.replies == 1 && next.accepted && !next.warnings && !client.waitKey);
    assert(client.key.epoch == 5 && client.key.tick == 1);
    NNB_StreamPlayerReset(&client);
    NNB_StreamHostReset(&host);
}

static void checkSnapshotReuse()
{
    Match game;
    DelayedKey late;
    late.ready[0] = true;
    host.nextId = 255;
    host.hz = 10;
    unsigned value = 123;
    auto change = [&]() {
        game.state.resize(26000);
        for (auto &v : game.state)
        {
            value = 1664525u * value + 1013904223u;
            v = value >> 26; // compressible by DEFLATE, above the key threshold with LZ4
        }
    };
    change();
    NNB_StreamHostState(&host, 1, game, 1000);
    game.deliver(0, client, 1100, false);
    auto &peer = host.peer[0];
    assert(peer.canReuse && peer.canDeflate && peer.heldId == 255);
    game.receiveSnapshots = true;
    for (int pass = 0; pass < 4; ++pass)
    {
        int now = 4000 + 3000 * pass;
        change();
        host.lastKeyBytes = 30000;
        if (pass == 2) game.receiveSnapshots = false;  // total datagram loss
        if (pass == 3)
        {
            peer.canReuse = peer.canDeflate = false; // legacy endpoint
            game.receiveSnapshots = true;
        }
        assert(NNB_StreamHostState(&host, 1, game, now));
        assert(peer.sending && peer.offered == (pass < 3));
        game.ready[0] = true;
        NNB_StreamHostPump(&host, 1, game, now + 50);
        if (pass < 3)
            assert(!peer.msgNext && peer.chargedBytes && peer.chargedBytes < (uint32_t)peer.msgLen);
        else
            assert(peer.msgNext && peer.chargedBytes > (uint32_t)peer.msgLen);
        if (pass < 2)
        {
            check(game.tick, game.state);
            assert(findSnapshot(game.tick)->msg[3] == (NNB_STREAM_DEFLATE | NNB_STREAM_REUSE));
            assert(NNB_StreamRetainSnapshot(&client, findSnapshot(game.tick), now + 60));
            assert(client.key.id == pass && client.previous.id == (uint8_t)(pass - 1));
            assert(client.key.sum == host.key[0].sum);
            if (!pass)
            {
                for (int i = 0; i < 10 && !peer.sent; ++i)
                    NNB_StreamHostPump(&host, 1, late, now + NNB_STREAM_REUSE_MS + 32 * i);
                assert(peer.sent && late.incoming.got && late.incoming.got == late.incoming.total);
                int ack = NNB_STREAM_ACK | NNB_STREAM_FEATURES | (client.key.epoch << 8) | client.key.id;
                assert(NNB_StreamHostAck(&host, 0, ack, true));
                assert(!peer.sending && peer.heldId == 0 && !peer.msg);
                continue;
            }
            // The older reliable key is now obsolete. It must not move
            // the client back, reject the current key or trigger a resend.
            uint32_t const keys = client.keys;
            NNB_StreamPlayerRun(&client, &late.incoming, late, now + 80);
            assert(!late.incoming.data && !late.replies && !late.warnings);
            assert(client.keys == keys && client.key.id == pass && client.key.sum == host.key[0].sum);
            // The snapshot's ACK was late. The ordinary reliable key must
            // be acknowledged without applying its difference a second time.
        }
        if (pass == 3)
        {
            check(game.tick, game.state);
            assert(!findSnapshot(game.tick)->msg[3]);
        }
        game.deliver(0, client, now + NNB_STREAM_REUSE_MS, true, true);
        assert(peer.heldId == pass && client.key.id == pass);
        assert(!memcmp(NNB_StreamKeyBody(&client.key), game.state.data(), game.state.size()));
        if (pass == 2)
        {
            assert(!findSnapshot(game.tick));
            NNB_StreamQueueKey(&client);
            check(game.tick, game.state);
            NNB_StreamPlayerDropQueue(&client);
            NNB_StreamPlayerFloor(&client, game.tick);
            NNB_StreamQueueKey(&client);
            assert(!findSnapshot(game.tick));
        }
    }
    NNB_StreamPlayerReset(&client);
    NNB_StreamHostReset(&host);
}

static void checkSkippedShots()
{
    nnb_rewind_t server, local;
    NNB_RewindReset(&server);
    NNB_RewindReset(&local);
    for (int tick = 0; tick < 68; ++tick)
    {
        // The client has seen none of the last 22 ticks. Include stationary
        // and moving players, sector changes, a teleport and a new life.
        NNB_RewindRecord(&server, 1, tick, tick * 196, -11 * tick, -35000, 0, true, 1024);
        NNB_RewindRecord(&server, 3, tick, 21, 33, 99, 2, true, 1024);
        NNB_RewindRecord(&server, 5, tick, tick < 59 ? 71 : 9182, 0, 0, 1, true, 1024);
        NNB_RewindRecord(&server, 8, tick, tick * tick, -10000, 0, 2, tick != 62, 1024);
        NNB_RewindRecord(&server, 9, tick, INT32_MIN + tick, INT32_MAX - tick, tick & 1 ? 156000 : -250000,
                         tick % 3, tick < 65, 1024);
        NNB_RewindRecord(&server, 15, tick, -800 * tick, 1024 * tick, tick & 1 ? INT32_MIN : INT32_MAX,
                         tick % 3, true, 1024);
        if (tick == 45)
            local = server;
    }

    nnb_statewriter_t w;
    NNB_StateBegin(&w);
    NNB_RewindWriteHistory(&w, server, 68);
    assert(w.ok && w.sections == 1 && w.size < 512);
    nnb_state_t state = {};
    state.body = w.body;
    state.size = w.size;
    // Older hosts omit RPOS. A bad count, truncated bytes or an invalid
    // sector must also leave every local slot alone.
    auto invalid = [&](int sectors) {
        nnb_rewind_t const before = local;
        assert(!NNB_RewindReadHistory(&state, local, 68, sectors));
        assert(!memcmp(&before, &local, sizeof(local)));
    };
    invalid(3);
    state.sections = w.sections;
    state.body[8] = 255;
    invalid(3);
    state.body[8] = 0;
    invalid(2);
    for (int n = 0; n < w.size - 8; ++n)
    {
        NNB_StatePut32(w.body + 4, n);
        invalid(3);
    }
    NNB_StatePut32(w.body + 4, w.size - 8);
    assert(NNB_RewindReadHistory(&state, local, 68, 3));
    for (int p = 0; p < NNB_REWIND_PLAYERS; ++p)
        for (int age = 1; age <= NNB_REWIND_WINDOW; ++age)
        {
            auto a = NNB_RewindAt(&server, p, 68 - age);
            auto b = NNB_RewindAt(&local, p, 68 - age);
            assert((a == nullptr) == (b == nullptr));
            if (a)
                assert(a->x == b->x && a->y == b->y && a->z == b->z && a->sect == b->sect);
        }
    free(w.body - NNB_STATE_HEAD);
}

static void checkSparseChanges()
{
    for (int n : { 1, 3, 7, 8, 31, 32, 33, 127, 128, 129, 16383, 16384, 16385, 65539 })
    {
        Body key(n), changes(NNB_ResyncZeroBound(n));
        for (int i = 0; i < n; ++i)
            key[i] = (uint8_t)(i * 13 + 19);
        for (int stride : { 1, 2, 3, 4, 5, 8, 9, 17, 32, 128, 16384 })
        {
            Body state = key, copy = key;
            for (int i = stride / 2; i < n; i += stride)
                ++state[i];
            int const len = NNB_ResyncZeroPackXor(key.data(), state.data(), n, changes.data());
            assert(len > 0 && len <= (int)changes.size());
            uint64_t sum = NNB_StreamSum(key.data(), n);
            assert(NNB_StreamXor(changes.data(), len, copy.data(), n, &sum));
            assert(copy == state && sum == NNB_StreamSum(state.data(), n));
            assert(NNB_ResyncZeroUnpackXor(changes.data(), len, copy.data(), n, true) && copy == key);
        }
    }
}

int main()
{
    checkReplayStart();
    checkSparseChanges();
    checkKeyBudget();
    checkPendingJoins();
    checkBarrierSilence();
    checkSlowJoin();
    checkMixedRates();
    checkStaggeredKeys();
    checkMixedOversize(0);
    checkMixedOversize(1);
    checkSnapshotReuse();
    checkKeyAge();
    checkSkippedShots();
    Body a(499, 7), b(60, 9), c(1200, 3);
    Body first(70, 18), second(600, 19);
    first[20] = 90;
    second[590] = 30;
    install(a, 254, 1, false);
    sendSnapshot(1, 0, first);
    check(1, first);
    // Both the queued and in-flight snapshots are still based on A while
    // its replacement B is being acknowledged. Alternate bases, including
    // bodies that grow and shrink between reads.
    install(b, 255, 1, true);
    check(1, first);
    sendSnapshot(2, 1, second);
    check(2, second);
    sendSnapshot(3, 0, first);
    check(3, first);
    check(2, second);
    // Rotate while the old snapshot is applied. IDs can wrap.
    install(c, 0, 1, true);
    assert(!findSnapshot(1) && !findSnapshot(2));
    check(3, first);
    sendSnapshot(4, 0, second);
    check(4, second);
    check(3, first);
    NNB_StreamPlayerNewCount(&client);
    assert(NNB_StreamResumeEpoch(&client) == -1);
    sendSnapshot(5, 0, first);
    assert(!findSnapshot(5));
    install(a, 1, 2, false);
    sendSnapshot(6, 1, first);
    assert(!findSnapshot(6));
    sendSnapshot(7, 0, first);
    check(7, first);
    NNB_StreamPlayerReset(&client);
    NNB_StreamHostReset(&host);
}
