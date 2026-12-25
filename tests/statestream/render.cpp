// See README.md for the headless build command.
#include <cassert>
#include <cstring>

#include "osdbind.h"
#include "build.h"
#include "tilepacker.h"
#include "smostindex.h"

static void testBind()
{
    const char *args[] = { "J", "NoRepeat", "vidmode", "1280", "720", "32", "0" };
    osdfuncparm_t cmd = { 7, "bind", args, nullptr };
    char text[sizeof("vidmode 1280 720 32 0")];
    int repeat;
    assert(OSD_BindCommand(&cmd, text, repeat));
    assert(!repeat && !strcmp(text, "vidmode 1280 720 32 0"));
    char shortText[sizeof(text)-1];
    assert(!OSD_BindCommand(&cmd, shortText, repeat));
    cmd.numparms = 2;
    assert(!OSD_BindCommand(&cmd, text, repeat));
    cmd.numparms = 6;
    cmd.parms++;
    assert(OSD_BindCommand(&cmd, text, repeat));
    assert(repeat && !strcmp(text, "vidmode 1280 720 32 0"));
}

static void testTileSheets()
{
    // One tile used to underflow the heap builder's starting index.
    tilepacker_initTilesheet(0, 4, 4);
    tilepacker_addTile(0, 4, 4);
    assert(tilepacker_pack(0));

    // Use every slot across sheets, including the last pair of tree nodes.
    // Tile 1 needs a second sheet. It must survive the rejection queue.
    tilepacker_initTilesheet(1, 256, 128);
    tilepacker_addTile(1, 257, 1);
    for (unsigned i = 2; i < MAXPACKEDTILES; ++i)
        tilepacker_addTile(i, 1, 1);
    assert(!tilepacker_pack(1));
    assert(!tilepacker_isTilePacked(1));
    tilepacker_initTilesheet(2, 257, 1);
    assert(tilepacker_pack(2));

    bool used[128][256] = {};
    Tile t;
    assert(tilepacker_getTile(1, &t) && t.tilesheetID == 2 && t.rect.width == 257);
    for (unsigned i = 2; i < MAXPACKEDTILES; ++i)
    {
        assert(tilepacker_getTile(i, &t) && t.tilesheetID == 1);
        assert(t.rect.u < 256 && t.rect.v < 128 && t.rect.width == 1 && t.rect.height == 1);
        assert(!used[t.rect.v][t.rect.u]);
        used[t.rect.v][t.rect.u] = true;
    }
}

static void testVisibleSpans()
{
    constexpr int n = 1025;
    SmostIndex<n> index;
    int32_t walls[n], x1[n], x2[n], y1[n], y2[n];
    unsigned seed = 5523;
    auto coord = [&]() {
        seed = 1664525u * seed + 1013904223u;
        return int((seed >> 8) % 1600) - 160;
    };
    for (int i = 0; i < n; ++i)
    {
        walls[i] = (i * 13) % n / 2;  // two saved spans per portal
        x1[i] = coord();
        x2[i] = x1[i] + (i % 79);
        y1[i] = coord() * 2048;
        y2[i] = coord() * 2048;
    }

    // Alternate small direct scans and large indexed scans as can happen
    // in successive views, mirrors, or stacked rooms. Keep pixel-exact
    // checks on both sides and compare the entire ordered clip list.
    int const counts[] = { n, 0, 1, 63, 64, 65, 512, n, 6, 319 };
    for (int count : counts)
    {
        index.build(1280, 200, count, walls, x1, x2, y1, y2);
        for (int q = 0; q < 512; ++q)
        {
            int const left = coord(), right = left + q % 320;
            int const depth = q % 3 == 0 ? INT32_MAX : coord() * 2048;
            auto spans = index.overlap(left, right, depth);
            auto visible = [&](int i) {
                int const w = walls[i];
                return x1[w] <= right && x2[w] >= left && (y1[w] < depth || y2[w] < depth);
            };
            int check = count;
            for (int i; (i = spans.next()) >= 0;)
            {
                assert(i < check && i < count);
                if (!visible(i)) continue;
                while (--check >= 0 && !visible(check)) {}
                assert(check == i);
            }
            while (--check >= 0) assert(!visible(check));
        }
    }
}

int main()
{
    testBind();
    testTileSheets();
    testVisibleSpans();
}
