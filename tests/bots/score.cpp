// Check the score probe without a server or any game assets.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "nnbscore.h"
#include <cassert>
#include <cstring>

uint32_t timerGetTicks() { return 1234; }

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
}
