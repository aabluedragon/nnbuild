// Standalone test of the download status used by the multiplayer loading screens.
#include "nnbxfer.h"
#include "nnbloadprogress.h"
#include <cassert>
#include <cstring>

static void checkSlowDisplay()
{
    uint32_t now = UINT32_MAX - 25;
    nnb_loadprogress_t progress{ now - 50, 50 };
    auto ticks = [&] { return now; };
    int pictures = 0, last = -1;
    auto draw = [&](int percent) {
        assert(percent > last && percent <= 100);
        ++pictures;
        last = percent;
        now += 75; // Slower than the progress update interval, across wrap.
    };
    progress.update(1, 0, ticks, draw);
    for (int tile = 1; tile <= 3000; ++tile)
        progress.update(tile, 4000, ticks, draw);
    assert(pictures == 1 && last == 0);
    now += 50;
    progress.update(3001, 4000, ticks, draw);
    assert(pictures == 2 && last == 75);
    now += 50;
    progress.update(3002, 4000, ticks, draw);
    assert(pictures == 2);
    progress.update(4000, 4000, ticks, draw);
    assert(pictures == 3 && last == 100);
    puts("PASS slow loading display, skipped percentages and clock wrap");
}

int main()
{
    checkSlowDisplay();
    nnb_xferin_t incoming{};
    nnb_xferoffer_t offer{};
    offer.id = 1;
    offer.size = 1024 * 1024;
    uint32_t const start = UINT32_MAX - 200;
    char status[96] = {};
    assert(!NNB_XferProgress(&incoming, status, sizeof(status), start));
    assert(NNB_XferInBegin(&incoming, &offer, "danzig01.map", start));

    auto check = [&](int32_t received, uint32_t elapsed, char const *expected)
    {
        incoming.offset = received;
        assert(NNB_XferProgress(&incoming, status, sizeof(status), start + elapsed));
        assert(!strcmp(status, expected));
        puts(status);
    };

    check(0, 0, "danzig01.map 0%");
    check(256 * 1024, 100, "danzig01.map 25%");
    check(256 * 1024, 500, "danzig01.map 25% 512 KiB/s ETA 2s");
    check(offer.size - 1, 2000, "danzig01.map 99% 512 KiB/s ETA 1s");
    check(256, 2000, "danzig01.map 0% 128 B/s ETA 8190s");

    NNB_XferInClear(&incoming);
    assert(!NNB_XferProgress(&incoming, status, sizeof(status), start + 2100));
}
