// Standalone test of the download status used by the multiplayer loading screens.
#include "nnbxfer.h"
#include "nnbloadprogress.h"
#include <cassert>
#include <cstring>

static void checkHotCache()
{
    // At multiplayer level changes a fully cached map can finish before
    // the next scheduled redraw. Still show an intermediate measurement.
    nnb_loadprogress_t progress{ 0, 80, true };
    auto ticks = [] { return 80u; };
    int pictures = 0;
    auto draw = [&](int percent) {
        assert(percent == pictures * 50);
        ++pictures;
    };
    for (int tile = 0; tile <= 2048; ++tile)
        progress.update(tile, 2048, ticks, draw, tile == 2048);
    progress.update(2048, 2048, ticks, draw, true);
    assert(pictures == 3);
    puts("PASS multiplayer loading progress on a hot cache");
}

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
    progress.update(4000, 4000, ticks, draw, true);
    progress.update(4000, 4000, ticks, draw, true);
    assert(pictures == 3 && last == 100);
    puts("PASS slow loading display, skipped percentages and clock wrap");
}

// Transfers can run during live play. Never leave a stale or completed
// download visible after cancellation, invalid data or a failed publish.
static int received, reports;
static void report(const char *file, int32_t done, int32_t total, uint32_t started)
{
    ++reports;
    if (file)
    {
        assert(!strcmp(file, "Game server - meter.map") && total == 4 && started == 80);
        received = done;
    }
    else
        received = -1;
}

static void checkReports()
{
    nnb_xferin_t incoming{};
    nnb_xferoffer_t offer{};
    offer.id = 4;
    offer.size = 4;
    uint8_t bytes[4] = {1, 2, 3, 4};
    auto chunk = [&](int offset) {
        uint8_t packet[NNB_XFER_CHUNK_HEAD + 2];
        NNB_XferPackChunkHead(0, offer.id, offset, packet);
        memcpy(packet + NNB_XFER_CHUNK_HEAD, bytes + offset, 2);
        return NNB_XferInChunk(&incoming, packet, sizeof(packet));
    };
    // Only operate on a private destination within the test directory.
    char target[96];
    NNB_XferTempName("progress", target, sizeof(target));
    assert(!Bmkdir(target, 0700));
    char path[BMAX_PATH];
    Bsnprintf(path, sizeof(path), "%s/meter.map", target);
    auto begin = [&] {
        assert(NNB_XferInBegin(&incoming, &offer, path, 80, report));
        assert(received == 0);
        assert(chunk(0) == 0 && received == 2);
    };
    begin();
    NNB_XferInClear(&incoming);
    assert(received == -1 && reports == 3);
    begin();
    assert(chunk(2) == -1 && received == -1 && reports == 6);
    offer.crc = Bcrc32(bytes, sizeof(bytes), 0);
    begin();
    assert(chunk(2) == 1 && received == 4 && reports == 9);
    assert(!remove(path));

    // Blood's map footer can straddle two packets. Check the game data
    // itself in addition to the complete file, before publishing anything.
    uint8_t map[11] = {1, 2, 3, 4, 5, 6, 7};
    offer.kind = NNB_XFER_ASK;
    offer.size = sizeof(map);
    offer.bundleSize = sizeof(map) - 4;
    offer.bundleCrc = Bcrc32(map, offer.bundleSize, 0);
    B_BUF32(map + offer.bundleSize, offer.bundleCrc);
    offer.crc = Bcrc32(map, sizeof(map), 0);
    for (int split = 1; split < offer.size; ++split)
    {
        assert(NNB_XferInBegin(&incoming, &offer, path, 90));
        assert(NNB_XferInWrite(&incoming, 0, map, split) == 0);
        assert(NNB_XferInWrite(&incoming, split, map + split, offer.size - split) == 1);
        assert(!remove(path));
    }
    ++offer.bundleCrc;
    assert(NNB_XferInBegin(&incoming, &offer, path, 90));
    assert(NNB_XferInWrite(&incoming, 0, map, sizeof(map)) == -1);
    assert(!buildvfs_exists(path));
#ifdef _WIN32
    assert(!_rmdir(target));
#else
    assert(!rmdir(target));
#endif
    puts("PASS download progress, cancellation, checksum failure and completion");
}

int main()
{
    initcrc32table();
    // Chunks begin immediately after the (unaligned) wire header.
    alignas(8) uint8_t bytes[NNB_XFER_CHUNK_HEAD + 9]{};
    auto *payload = bytes + NNB_XFER_CHUNK_HEAD;
    memcpy(payload, "123456789", 9);
    for (int i = 0; i <= 9; ++i)
        assert(Bcrc32(payload+i, 9-i, Bcrc32(payload, i, 0)) == 0xcbf43926u);
    checkReports();
    checkSlowDisplay();
    checkHotCache();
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

    check(0, 0, "Game server - danzig01.map 0%");
    check(256 * 1024, 100, "Game server - danzig01.map 25%");
    check(256 * 1024, 500, "Game server - danzig01.map 25% 512 KiB/s ETA 2s");
    check(offer.size - 1, 2000, "Game server - danzig01.map 99% 512 KiB/s ETA 1s");
    check(256, 2000, "Game server - danzig01.map 0% 128 B/s ETA 8190s");

    incoming.catalogue = true;
    check(0, 0, "Checking NukemNet - danzig01.map");
    incoming.archiveSize = 128 * 1024;
    incoming.received = 64 * 1024;
    check(0, 500, "NukemNet - danzig01.map 50% 128 KiB/s ETA 1s");
    incoming.catalogue = false;
    check(0, 0, "Game server - danzig01.map 0%");
    Bstrcpy(incoming.path, "netcache/key/some-extremely-long-multiplayer-map-revision-012.map");
    char shortLine[64];
    incoming.offset = 256 * 1024;
    assert(NNB_XferProgress(&incoming, shortLine, sizeof(shortLine), start + 500));
    assert(!strncmp(shortLine, "Game server - some-", 19));
    assert(strstr(shortLine, "...012.map 25% 512 KiB/s ETA 2s"));
    assert(NNB_XferProgress(&incoming, status, sizeof(status), start + 500));
    assert(strstr(status, "multiplayer-map-revision-012.map 25%"));
    NNB_XferInClear(&incoming);
    assert(!NNB_XferProgress(&incoming, status, sizeof(status), start + 2100));
}
