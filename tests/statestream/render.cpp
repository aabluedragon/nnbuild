// See README.md for the headless build command.
#include <cassert>
#include <cstring>

#include "osdbind.h"
#include "build.h"
#include "tilepacker.h"
#include "smostindex.h"
#include "bunchorder.h"
#include "spanhistory.h"
#include "glbindings.h"

static void testBindings()
{
    BuildGLBindings cache = {};
    assert(cache.bindTexture(0, GL_TEXTURE_2D, 1));
    // Texture name 1 and GL_TRUE were sharing an entry. Enabling or
    // disabling texturing must not replace the name bound on this unit.
    cache.units[0].enabled = 1;
    assert(!cache.bindTexture(0, GL_TEXTURE_2D, 1));
    assert(cache.bindTexture(1, GL_TEXTURE_2D, 1));
    assert(cache.bindTexture(1, GL_TEXTURE_3D, 9));
    assert(!cache.bindTexture(1, GL_TEXTURE_2D, 1));
    assert(!cache.units[1].enabled);

    // A vertex buffer changed while working on a second texture unit
    // stays changed when switching back to the first texture.
    assert(cache.bindBuffer(GL_ARRAY_BUFFER, 1));
    assert(cache.bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 1));
    assert(cache.bindTexture(2, GL_TEXTURE_2D, 5));
    assert(cache.bindBuffer(GL_ARRAY_BUFFER, 2));
    assert(!cache.bindTexture(0, GL_TEXTURE_2D, 1));
    assert(cache.bindBuffer(GL_ARRAY_BUFFER, 1));
    assert(!cache.bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 1));

    cache.forgetTexture(1);
    assert(cache.bindTexture(0, GL_TEXTURE_2D, 1));
    assert(cache.bindTexture(1, GL_TEXTURE_2D, 1));
    assert(!cache.bindTexture(1, GL_TEXTURE_3D, 9));
    assert(!cache.bindBuffer(GL_ARRAY_BUFFER, 1));
    cache.forgetBuffer(1);
    assert(cache.bindBuffer(GL_ARRAY_BUFFER, 1));
    assert(cache.bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 1));
    assert(!cache.bindTexture(0, GL_TEXTURE_2D, 1));
    assert(cache.bindTexture(0, GL_TEXTURE_2D, 0));
    assert(cache.bindTexture(0, GL_TEXTURE_2D, 1));
    assert(cache.bindTexture(16, GL_TEXTURE_2D, 1));
}

template<typename X>
static void testBunchHistory()
{
    using History = BunchOrderHistory<X, 8>;
    History history;
    typename History::Scan scans[] = {
        {4, 6, 8, 8, -1, 0, 7}, {4, 1, 2, 1, -1, 2, 15}, {1, 6, 8, 6, 3, 5, 6}, {8, 6, 8, 2, -1, 6, 12}
    };
    int16_t first[] = {0, 1, 2}, last[] = {0, 1, 3};
    auto const scan = [&](int i) { return scans[i]; };
    auto const append = [&](int previous, int count, int end)
    {
        history.append(previous, count, end, first, last, scan);
    };
    auto const record = [&]
    {
        history.begin(true, 21, 17);
        append(0, 2, 2);
        assert(history.select(2, [] { return 1; }) == 1);
        // Drawing bunch 1 uncovers two scans in one new bunch. The
        // renderer replaces the chosen bunch with this one and pops it.
        append(2, 3, 4);
        assert(history.select(2, [] { return 0; }) == 0);
    };

    record();
    int searches = 0;
    auto const find = [&] { ++searches; return 0; };
    history.begin(false, 21, 17);
    append(0, 2, 2);
    assert(history.select(2, find) == 1);
    append(2, 3, 4);
    assert(history.select(2, find) == 0);
    assert(searches == 0);

    // A replay can be consumed only once.
    history.begin(false, 21, 17);
    append(0, 2, 2);
    assert(history.select(2, find) == 0 && searches == 1);
    // The next visibility pass shares its first choice. An opened door
    // changes the second comparison, which must be replaced for drawing.
    history.begin(true, 21, 17);
    append(0, 2, 2);
    assert(history.select(2, find) == 1 && searches == 1);
    ++scans[3].bx;
    append(2, 3, 4);
    assert(history.select(2, [&] { ++searches; return 1; }) == 1 && searches == 2);
    history.begin(false, 21, 17);
    append(0, 2, 2);
    assert(history.select(2, find) == 1);
    append(2, 3, 4);
    assert(history.select(2, find) == 1 && searches == 2);
    --scans[3].bx;
    for (int change = 0; change < 10; ++change)
    {
        record();
        history.begin(false, 21 + (change == 0), 17 + (change == 1));
        if (change == 2) ++scans[0].ax;
        if (change == 3) ++scans[1].right;
        if (change == 4) ++scans[0].next;
        if (change == 5) ++first[0];
        append(0, 2, change == 6 ? 9 : 2);
        searches = 0;
        assert(history.select(2, find) == (change >= 7 ? 1 : 0));
        if (change == 7) --last[2];
        if (change == 8) --scans[3].by;
        append(2, 3, change == 9 ? 3 : 4);
        // Once the inputs diverge all subsequent choices must be fresh.
        int const before = searches;
        assert(history.select(2, find) == 0 && searches == before + 1);
    }
}

static void testBunchOrder()
{
    // Repeat the original exhaustive second pass as a reference. Include
    // disjoint spans, collinear walls and cycles, not just sortable depths.
    unsigned seed = 59;
    for (int pass = 0; pass < 4096; ++pass)
    {
        int const count = 1 + pass % 64;
        signed char relation[64][64];
        for (int i = 0; i < count; ++i)
            for (int j = 0; j < count; ++j)
            {
                seed = seed * 1664525u + 1013904223u;
                relation[i][j] = pass < 64 ? -1 : int(seed >> 28) - 14;
            }
        bool seen[64] = {true};
        int reference = 0, calls = 0;
        for (int round = 0; round < 2; ++round)
            for (int i = 1; i < count; ++i)
            {
                if (seen[i])
                    continue;
                ++calls;
                int const order = relation[i][reference];
                if (order < 0)
                    continue;
                seen[i] = true;
                if (order == 0)
                {
                    reference = i;
                    if (round)
                        i = 0;
                }
            }

        char checked[64];
        int compared = 0;
        int const next = closestBunch(count, checked, [&](int a, int b) {
            ++compared;
            return relation[a][b];
        });
        assert(next == reference && compared <= calls);
        if (pass < 64)
            assert(compared == count - 1);
    }
}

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

template<typename T>
static void testClipSpan()
{
    T actual[96], expected[96];
    int16_t edge[96];
    for (int count = 0; count <= 83; ++count)
        for (int offset = 0; offset < 8; ++offset)
            for (int upper = 0; upper < 2; ++upper)
            {
                for (int j = 0; j < 96; ++j)
                {
                    edge[j] = int16_t((j * 17037 + 31) & 65535);
                    actual[j] = expected[j] = T((j * 11413) % 120000 - 60000);
                }
                for (int j = 0; j < count; ++j)
                {
                    T &v = expected[offset + j];
                    if (upper ? edge[3 + j] > v : edge[3 + j] < v)
                        v = edge[3 + j];
                }
                if (upper)
                    clipSavedSpan<true>(actual + offset, edge + 3, count);
                else
                    clipSavedSpan<false>(actual + offset, edge + 3, count);
                assert(!memcmp(expected, actual, sizeof(actual)));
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

static void testSpanHistory()
{
    using History = SpanHistory<int, 3>;
    History history;
    float x[] = {0, 4, 4, 0}, y[] = {0, 0, 3, 3};
    History::Edge const floor = {0, 2, 4, 3, 1};
    History::Edge const query = {0, 0, 2, 0, History::Query};
    History::Edge const ceiling = {0, 2, 4, 3, 0};
    int rebuilt = 0;
    auto restore = [&](History::Step const *steps, int count) {
        assert(steps[0].edge.dir == 1);
        rebuilt += count;
    };

    history.begin(x, y, 4, true);
    history.append(floor);
    history.emit(17);
    history.append(query, true);
    history.append(ceiling);
    history.emit(18);
    history.end();
    assert(!history.match(floor, restore)); // portal layers cannot consume it
    history.begin(x, y, 4, false);
    auto const *step = history.match(floor, restore);
    assert(step && step->count == 1 && history[step->first] == 17);
    assert(history.match(query, restore)->count == 1);
    assert(!history.match(floor, restore)); // same coordinates, other direction
    assert(rebuilt == 2);
    assert(!history.match(ceiling, restore));
    history.end();

    // A changed suffix must replace its old strips, retaining the prefix.
    history.begin(x, y, 4, true);
    assert(history.match(floor, restore));
    assert(!history.match(ceiling, restore));
    assert(rebuilt == 3);
    history.append(ceiling);
    history.emit(19);
    history.emit(20);
    history.end();
    history.begin(x, y, 4, false);
    assert(history.match(floor, restore));
    step = history.match(ceiling, restore);
    assert(step && step->count == 2 && history[step->first + 1] == 20);
    assert(!history.match(query, restore) && rebuilt == 5);
    history.end();

    // Changing the viewport, overflowing either array, or ending a pass
    // must never leave a partially recorded strip available for replay.
    x[0] = 1;
    history.begin(x, y, 4, true);
    assert(!history.match(floor, restore));
    history.append(floor);
    for (int i = 0; i < 4; ++i)
        history.emit(i);
    history.end();
    history.begin(x, y, 4, true);
    assert(!history.match(floor, restore));
    for (int i = 0; i < 4; ++i)
        history.append(query);
    history.end();
    history.begin(x, y, 4, false);
    assert(!history.match(query, restore) && rebuilt == 5);
    history.begin(x, y, 4, true);
    history.append(ceiling);
    history.end();
    history.begin(x, y, 4, false);
    assert(!history.empty(floor) && history.empty(ceiling));
    assert(history.match(ceiling, restore)->count == 0);
    assert(!history.empty(ceiling));
}

int main()
{
    testSpanHistory();
    testBindings();
    testBunchOrder();
    testBunchHistory<int16_t>();
    testBunchHistory<float>();
    testBind();
    testTileSheets();
    testClipSpan<int16_t>();
    testClipSpan<int32_t>();
    testVisibleSpans();
}
