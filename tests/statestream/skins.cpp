// Skin data is optional and never conveys a file path or a sender slot.
#include "nnbskinwire.h"

#include <cassert>
#include <cstdio>
#include <initializer_list>

int main()
{
    using Wire = nnb_skinwire_t;
    Wire host, viewer;
    uint8_t offer[Wire::offerSize], reply[Wire::replySize];
    constexpr uint32_t first = UINT32_MAX - 1000;
    assert(!viewer.enabled(first));
    assert(!viewer.reply(reply, sizeof(reply), 1));
    assert(!host.offer(offer, sizeof(offer) - 1, true, 0, 0, first));

    // The host can report its own local pack without any packets to itself.
    int n = host.offer(offer, sizeof(offer), true, 0, 54321, first);
    assert(n == 10 && viewer.receive(offer, n, first) && viewer.enabled(first));
    assert(viewer.get(0, first) == 54321);
    assert(!viewer.reply(reply, sizeof(reply) - 1, 123));
    assert(viewer.reply(reply, sizeof(reply), 123) == sizeof(reply));
    host.accept(-1, reply, sizeof(reply), true, first);
    host.accept(Wire::slots, reply, sizeof(reply), true, first);
    host.accept(1, reply, sizeof(reply), false, first);
    for (unsigned len = 0; len < sizeof(reply); ++len)
        host.accept(2, reply, len, true, first);
    for (int i = 0; i < Wire::slots; ++i)
        assert(!host.get(i, first));
    host.accept(3, reply, sizeof(reply), true, first);
    assert(host.get(3, first) == 123 && !host.get(2, first));

    for (int i = 0; i < Wire::slots; ++i)
    {
        assert(viewer.reply(reply, sizeof(reply), 0xabcdef00u + i) == sizeof(reply));
        host.accept(i, reply, sizeof(reply), true, first);
    }
    // A spectator host suppresses its slot even when it has a pack on disk.
    n = host.offer(offer, sizeof(offer), true, 0, 0, first);
    assert(n == Wire::offerSize - 4 && viewer.receive(offer, n, first));
    assert(!viewer.get(0, first));
    n = host.offer(offer, sizeof(offer), true, 0, 17, first);
    assert(n == sizeof(offer) && viewer.receive(offer, n, first));
    // Slot 16 requires the extra mask byte. No bit beyond it is valid.
    assert(offer[2] == 2 && offer[6] == 1);
    for (uint8_t bad : { 0, 2, 3, 255 })
    {
        offer[6] = bad;
        assert(!viewer.receive(offer, n, first));
    }
    offer[6] = 1;
    assert(viewer.get(0, first) == 17);
    for (int i = 1; i < Wire::slots; ++i)
        assert(viewer.get(i, first + 2000) == 0xabcdef00u + i);

    // Partial, invalid and older messages may neither commit a partial list
    // nor extend the lifetime of the last valid one.
    for (int len = -1; len < n; ++len)
        assert(!viewer.receive(offer, len, first + 100));
    assert(!viewer.receive(offer, n + 1, first + 100));
    for (int pos = 0; pos <= 3; ++pos)
    {
        offer[pos] ^= 0x80;
        assert(!viewer.receive(offer, n, first + 100));
        offer[pos] ^= 0x80;
    }
    offer[3] = 0;
    assert(!viewer.receive(offer, n, first + 100));
    assert(viewer.enabled(first + Wire::timeoutMs - 1));
    assert(!viewer.enabled(first + Wire::timeoutMs));
    assert(!viewer.get(8, first + Wire::timeoutMs));
    assert(!viewer.get(Wire::slots, first));
    assert(!viewer.get(-1, first));

    host.clear(3);
    assert(!host.get(3, first));
    n = host.offer(offer, sizeof(offer), false, 0, 17, first + 1000);
    assert(n == 6 && viewer.receive(offer, n, first + 1000));
    assert(!viewer.enabled(first + 1000));
    assert(!viewer.reply(reply, sizeof(reply), 123));
    assert(!viewer.get(0, first + 1000));
    assert(host.offer(offer, sizeof(offer), true, 0, 0, first + 1000) == 6);
    // Native enemies need only the stable ID, independent of which
    // characters the viewer has or whether custom packs are allowed.
    uint32_t const lastEnemy = Wire::enemyKey(Wire::maxEnemies);
    assert(!Wire::enemyKey(0) && !Wire::enemyKey(Wire::maxEnemies+1));
    assert(!Wire::enemyId(lastEnemy+1) && !Wire::enemyId(Wire::packKey(lastEnemy)));
    assert(Wire::packKey(123) == 123);
    assert(viewer.reply(reply, sizeof(reply), lastEnemy) == sizeof(reply));
    host.accept(16, reply, sizeof(reply), false, first);
    n = host.offer(offer, sizeof(offer), false, 0, Wire::enemyKey(1), first);
    assert(n == 15 && viewer.receive(offer, n, first) && !viewer.enabled(first));
    assert(Wire::enemyId(viewer.get(0, first)) == 1 && viewer.get(16, first) == lastEnemy);
    Wire::put(offer + 7, 42);
    assert(!viewer.receive(offer, n, first));
    assert(viewer.get(16, first) == lastEnemy && !viewer.get(16, first + Wire::timeoutMs));
    assert(viewer.reply(reply, sizeof(reply), 0) == sizeof(reply));
    host.accept(16, reply, sizeof(reply), false, first);
    assert(host.offer(offer, sizeof(offer), false, 0, 0, first) == 6);
    puts("PASS skin policy, native actors, slots, malformed tails, disconnect and timer rollover");
}
