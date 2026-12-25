// Exercise the real key, datagram and snapshot readers without a network.
#include "nnbstream.h"
#include "nnbrewindstate.h"

#include <cassert>
#include <vector>

static nnb_streamhost_t host{};
static nnb_streamplayer_t client{};
using Body = std::vector<uint8_t>;

static void install(Body const &body, uint8_t id, uint8_t epoch, bool delta)
{
    auto &key = host.key[0];
    NNB_StreamKeyFree(&host.key[1]);
    host.key[1] = key;
    key = {};
    int32_t const len = (int32_t)body.size();
    assert(NNB_StreamKeySet(&key, body.data(), len, id, NNB_StreamSum(body.data(), len), id, epoch, 1));
    int32_t size, tick, answer;
    char const *why = nullptr;
    auto msg = NNB_StreamKeyMessage(&host, delta ? &host.key[1] : nullptr, 1, 23, 3, &size);
    assert(msg && NNB_StreamPlayerKey(&client, msg, size, 1, &tick, &answer, &why));
    assert(tick == id && !why);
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

int main()
{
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
