// Exercise the real key, datagram and snapshot readers without a network.
#include "nnbstream.h"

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

int main()
{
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
