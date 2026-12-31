// No game assets or system clock required.
#include "nnbround.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

using namespace nnbround;

static void checkHud()
{
    assert(!Clock{}.layout(1024, 768).scoreTop);
    assert(!(Clock{0, 1000}.layout(1024, 768).unit));
    for (int h : {200, 240, 400, 480, 600, 720, 768, 1080, 1152, 1440, 2160})
    for (int w : {h * 4 / 3, h * 16 / 10, h * 16 / 9, h * 21 / 9})
    for (uint32_t ms : {1u, 59000u, 3599000u, 3599001u, 3600000u, 36000000u, 86400000u})
    {
        Clock const clock{ms, 86400000u};
        auto const panel = clock.layout(w, h);
        assert(panel.unit >= 1 && panel.x > w / 2 && panel.x + panel.width < w);
        int const chars = ms > 35999000 ? 8 : ms > 3599000 ? 7 : 5;
        assert(panel.width >= (19 + 8 * chars) * panel.unit);
        int const firstRow = panel.scoreTop * h / 200;
        assert(panel.y + 13 * panel.unit < firstRow);
        assert(firstRow - (panel.y + 13 * panel.unit) <= panel.unit + (h + 199) / 200);
    }
}

int main()
{
    checkHud();
    Standings empty;
    Standings tied;
    tied.player("^10Alpha", -1);
    tied.player("Bravo", -2);
    tied.player("Charlie", -1);
    tied.player("Delta", -1);
    tied.player("Echo", -1);
    Limits const time{10, 0};

    // A server can be empty, including across clock wrap. The first
    // competitor gets a full round. A tie must not be decided by slot.
    assert(!update(0, time, empty));
    assert(!update(50000, time, tied));
    assert(!update(51000, time, empty));
    uint32_t const start = UINT32_MAX-4000;
    assert(!update(start, time, tied));
    assert(!update(start+9999, time, tied) && !result.count);
    uint32_t const end = start+10000;
    assert(!update(end, time, tied));
    assert(!result.byFrags && !result.teams && result.count == 3 && result.tied == 4);
    assert(result.rows[0].score == -1 && !strcmp(result.rows[0].name, "Alpha"));
    assert(!strcmp(result.rows[1].name, "Charlie"));
    // The limit can be reached in the same millisecond as a regular probe.
    assert(probeDue(end, end));
    uint8_t bytes[maxWire+2] = {};
    assert(!write(bytes, maxWire-1, end));
    assert(write(bytes, maxWire, end) && !probeDue(end+990, end) && probeDue(end+1000, end));
    int const n = write(bytes, maxWire, end+2000);
    assert(n > 0 && n <= maxWire);
    bytes[n] = 'S'; bytes[n+1] = 'K';
    // The result is immutable even after the winner leaves or loses points.
    tied.rows[0].score = -5;
    assert(!update(end+2000, time, tied));
    assert(result.rows[0].score == -1);
    assert(!update(end+displayMs-1, time, empty));
    assert(update(end+displayMs, time, empty));
    assert(!update(end+displayMs+1, time, empty));
    assert(!write(bytes, maxWire, end+displayMs));

    reset();
    for (int i = 0; i < n; ++i)
        assert(!read(bytes, i, 300) && !result.count);
    bytes[5] = 1; // contradicts the equal top two scores
    assert(!read(bytes, n, 300) && !result.count);
    bytes[5] = 4;
    assert(read(bytes, n+2, 300) == n);
    assert(result.tied == 4 && result.rows[0].score == -1 && result.left(300) == 6000);
    assert(read(bytes, n, 1300) == n && result.left(1300) == 5000);
    // A faster probe corrects a delayed first packet. Reordering cannot
    // put time back on the clock, even after the panel has disappeared.
    uint8_t faster[maxWire];
    memcpy(faster, bytes, n);
    faster[6] = 1000 & 255;
    faster[7] = 1000 >> 8;
    assert(read(faster, n, 1400) == n && result.left(1400) == 1000);
    assert(read(bytes, n, 2399) == n && result.left(2399) == 1);
    assert(read(bytes, n, 2400) == n && !result.left(2400));
    reset();
    assert(!result.count && !read(bytes+n, 2, 1));
    for (int i : {2, 3, 4, 5, 7})
    {
        auto const original = bytes[i];
        bytes[i] = 255;
        assert(!read(bytes, n, 300) && !result.count);
        bytes[i] = original;
    }

    // Some games aggregate individual team scores. Others publish a
    // total on every member. Both must produce the same winner.
    for (int total = 0; total <= 1; ++total)
    {
        reset();
        Standings teams(true);
        teams.team(0, total ? 9 : 6, total, "Blue");
        teams.team(0, total ? 9 : 3, total, "Blue");
        teams.team(1, 8, total, "Red");
        assert(teams.count == 2 && teams.rows[0].score == 9);
        assert(!update(1000, {60,10}, teams) && !result.count);
        teams.rows[1].score = 10;
        assert(!update(1100, {60,10}, teams));
        assert(result.teams && result.byFrags && result.tied == 1);
        assert(!strcmp(result.rows[0].name, "Red Team"));
        assert(result.rows[0].score == 10 && result.rows[1].score == 9);
    }

    reset();
    Standings full;
    for (int i = 0; i < NNB_MAX_SLOTS; ++i)
        full.player("abcdefghijklmnopqrstuvwxyz", 20);
    assert(!update(123, {0,0}, full) && !result.count);
    assert(!update(234, {0,20}, full) && result.tied == NNB_MAX_SLOTS);
    assert(write(bytes, maxWire, 234) == maxWire);
    reset();
    assert(read(bytes, maxWire, 0) == maxWire && result.tied == NNB_MAX_SLOTS);
    assert(result.left(displayMs-1) == 1);

    // A late join must not restart the clock, and a negative score is
    // still eligible. In particular there is no zero-frag ghost winner.
    reset();
    Standings behind;
    behind.player(" ^7Solo ", -1);
    assert(!update(0, {6, 2}, behind));
    behind.player("Late", -2);
    assert(!update(5999, {6, 2}, behind) && !intermission());
    assert(!update(6000, {6, 2}, behind) && intermission());
    assert(result.tied == 1 && !result.byFrags && result.rows[0].score == -1);
    assert(!strcmp(result.rows[0].name, "Solo"));

    // A real ten-minute round, even across timer wrap. Admission of a
    // late joiner may defer a map switch but cannot extend the match.
    reset();
    assert(setLimit(true, "10"));
    assert(!update(start, options, behind));
    assert(clockAt(start).left == 600000);
    assert(probeDue(start, start));
    int const first = write(bytes, maxWire, start);
    assert(first > 0);
    assert(probeDue(start+1000, start));
    assert(!write(bytes, maxWire, start+1000)); // roster for older peers
    assert(probeDue(start+2000, start+1000));
    assert(write(faster, maxWire, start+2000) == first);
    assert(!update(start+599999, options, behind, false) && !intermission());
    assert(clockAt(start+599999).left == 1);
    assert(!update(start+600000, options, behind, false) && intermission());
    assert(!clockAt(start+600000).total);
    assert(!update(start+620000, options, behind, false));
    assert(update(start+620000, options, behind));
    assert(!update(start+620001, options, behind));

    reset();
    for (int i = 0; i < first; ++i)
        assert(!read(bytes, i, 123) && !clockAt(123).left);
    assert(read(faster, first, 123) == first && clockAt(123).left == 598000);
    assert(read(bytes, first, 500) == first && clockAt(500).left == 598000-377);
    assert(clockAt(598123).left == 0);
    assert(read(bytes, first, 598124) == first && !clockAt(598124).left);
    reset();
    bytes[first-1] = 255;
    assert(!read(bytes, first, 1) && !clockAt(1).total);
    assert(!update(0, {0, 20}, behind) && !clockAt(1).total);
}
