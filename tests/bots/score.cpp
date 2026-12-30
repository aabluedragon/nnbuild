// Check the score probe without a server or any game assets.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "nnbscore.h"
#include <cassert>
#include <cstring>

uint32_t timerGetTicks() { return 1234; }

// Exercise the real wire format without loading any skin files.
static nnb_skinwire_t guestSkins{};
int NNB_OfferSkins(uint8_t *data, int room, int host, bool)
{
    nnb_skinwire_t skins{};
    return skins.offer(data, room, true, host, 9876, timerGetTicks());
}

int NNB_ReceiveSkins(uint8_t const *data, int size, uint8_t *reply, int room, int)
{
    assert(guestSkins.receive(data, size, timerGetTicks()));
    return guestSkins.reply(reply, room, 123);
}

int main()
{
    for (int dedicated : {0, 1})
    for (int count : {0, 2, 16})
    {
        nnbots::count = count;
        nnb_ping_t host{}, client{};
        uint8_t packet[8 + 2 * NNB_SCORE_MAXSLOTS], reply[6];
        assert(NNB_PingOf(&host, 0) == NNB_PING_UNKNOWN);
        if (count) assert(NNB_PingOf(&host, count) == NNB_PING_BOT);
        int const n = NNB_PingMakeProbe(&host, 5, NNB_SCORE_MAXSLOTS, dedicated, packet);
        assert(n == sizeof(packet));
        nnbots::leave();
        assert(NNB_PingReceive(&client, packet, n, 0, 0, reply) == sizeof(reply));
        assert(NNB_PingHostHeadless(&client, 0, 0) == dedicated);
        char value[12];
        for (int slot = 1; slot < NNB_SCORE_MAXSLOTS; ++slot)
        {
            assert(!nnbots::controls(slot));
            int const ping = NNB_PingOf(&client, slot);
            assert(!strcmp(NNB_PingText(ping, value), slot <= count ? "BOT" : "0"));
        }
        // A subsequent probe from a host without bots, including a
        // previous version, only uses the host bit.
        packet[6] = dedicated;
        assert(NNB_PingReceive(&client, packet, n, 0, 0, reply) == sizeof(reply));
        assert(NNB_PingOf(&client, 1) == 0);
    }

    // Timed matches alternate a clock and a legacy-compatible probe.
    // A client should keep counting between probes with either roster.
    for (bool skins : {false, true})
    {
        nnb_ping_t host{}, client{};
        uint8_t timed[NNB_PROBE_ROOM], plain[NNB_PROBE_ROOM], reply[NNB_ECHO_ROOM];
        nnbround::Standings board;
        board.player("Playing", 3);
        assert(!nnbround::update(timerGetTicks() - 1150, {600, 20}, board));
        host.lastProbe = timerGetTicks(); // first clock goes out immediately
        int const n = NNB_PingSkinProbe(&host, 5, NNB_SCORE_MAXSLOTS, true, 0, timed, skins);
        host.lastProbe = 0;
        int const m = NNB_PingSkinProbe(&host, 5, NNB_SCORE_MAXSLOTS, true, 0, plain, skins);
        int const base = 8 + 2 * NNB_SCORE_MAXSLOTS;
        assert(m >= base && n > m && n <= NNB_PROBE_ROOM);
        assert(!memcmp(timed + base, "RT", 2));
        if (skins) assert(!memcmp(plain + base, "SK", 2));
        else assert(m == base);
        nnbround::reset();
        assert(NNB_PingSkinReply(&client, timed, n, 0, 1, reply) == (skins ? NNB_ECHO_ROOM : 6));
        assert(nnbround::clockAt(timerGetTicks()).left == 598850);
        assert(NNB_PingSkinReply(&client, plain, m, 0, 1, reply) == (skins ? NNB_ECHO_ROOM : 6));
        assert(nnbround::clockAt(timerGetTicks() + 1000).left == 597850);
        if (skins) assert(guestSkins.get(0, timerGetTicks()) == 9876);
        nnbots::leave();
        assert(!nnbround::clockAt(timerGetTicks()).total);
    }

    // A round result must fit alongside the roster. Shadow Warrior uses
    // the same probe without a roster. Old clients read just the pings.
    for (bool skins : {false, true})
    {
        nnb_ping_t host{}, client{};
        uint8_t packet[NNB_PROBE_ROOM], reply[NNB_ECHO_ROOM];
        host.lastProbe = timerGetTicks();
        nnbround::Standings board;
        board.player("Winner", 10);
        assert(!nnbround::update(timerGetTicks(), {0, 10}, board));
        int const n = NNB_PingSkinProbe(&host, 5, NNB_SCORE_MAXSLOTS, false, 0, packet, skins);
        assert(n > 8 + 2 * NNB_SCORE_MAXSLOTS && n <= NNB_PROBE_ROOM);
        nnbround::reset();
        assert(NNB_PingReceive(&client, packet, n, 0, 0, reply) == 6);
        assert(!nnbround::intermission());
        assert(NNB_PingSkinReply(&client, packet, n, 0, 1, reply) == (skins ? NNB_ECHO_ROOM : 6));
        assert(nnbround::intermission() && !strcmp(nnbround::result.rows[0].name, "Winner"));
        if (skins) assert(guestSkins.get(0, timerGetTicks()) == 9876);
        nnbots::leave();
        assert(!nnbround::intermission());
    }
}
