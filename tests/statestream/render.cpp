// See README.md for the headless build command.
#include <cassert>
#include <cstring>

#include "osdbind.h"
#include "build.h"
#include "tilepacker.h"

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

int main()
{
    testBind();
    testTileSheets();
}
