// c++ -std=c++14 -Isource/glue tests/statestream/presentation.cpp -o /tmp/nnb-presentation
#include "nnbasync.h"
#include "nnbstreamtiming.h"
#include "nnbtickinput.h"
#include "nnbspawn.h"
#include "nnbsimclock.h"
#include "nnbspriteblend.h"
#include <cassert>
#include <initializer_list>
using fix16_t = int32_t;
#include "../../source/blood/src/controls.h"
#include "../../source/blood/src/movementaim.h"

// Exercise the real fractional game clock without linking a timer backend.
#define timer_h_
#define EDUKE32_STATIC_ASSERT(expr) static_assert(expr, #expr)
#include "../../source/build/include/clockticks.hpp"
#undef EDUKE32_STATIC_ASSERT
#undef timer_h_

// IOD2 sectors 14 and 160 share the edge x + y = 7008. Build accepts
// either sector there and stops a visibility ray just before its endpoint.
#define build_h_
static double sampledMs;
static double timerGetClockSampleMs() { return sampledMs; }

static void updatesector(int x, int y, int16_t *sector)
{
    if (x > 18000 && x < 20000 && y > 18000 && y < 22000)
    {
        *sector = x > 18432 ? 61 : 39;
        return;
    }
    if (x + y != 7008)
        *sector = x + y > 7008 ? 160 : 14;
}

static void updatesectorz(int x, int y, int, int16_t *sector)
{
    // Narrow end of the cinema lobby, with two walls at 45 degrees.
    if ((x >= 18176 && x <= 19072 && y > 42112 - abs(x - 18560)) ||
        (x >= 25144 && x <= 25654 && y >= 40708 && y <= 40770))
    {
        *sector = -1;
        return;
    }
    updatesector(x, y, sector);
}

static bool cansee(int ox, int oy, int, int16_t from, int x, int y, int, int16_t to)
{
    // The free edge of the cinema door when swung into the room.
    if (ox > 24000 && x > 24000 && (oy > 40780) != (y > 40780) &&
        ox + (x - ox) * (40780. - oy) / (y - oy) <= 25651.)
        return false;
    return x > 9000 && ((x + y != 7008 && x != 18432) || from == to);
}
#include "nnbpredictaim.h"
#undef build_h_

struct tspritetype { int32_t x, y, z; int16_t sectnum; };
struct vec3_t { int32_t x, y, z; };
static int const numsectors = 161;
static int g_nnbAhead;
static double frameMs;
static double timerGetFractionalTicks() { return frameMs; }
static int inside(int x, int, int) { return x < 9300; }
static int getflorzofslope(int, int, int) { return 0; }
static int getceilzofslope(int, int, int) { return -4096; }
#define build_h_
#include "nnbcontact.h"
#undef build_h_
#include "nnbflight.h"

static void testPlayerContact()
{
    // At 120 ms RTT the confirmed SW position was correct at tick 263.
    // The pending path had already run through the approaching opponent.
    nnb_predict_t pending{};
    NNB_PredictReset(&pending, 263);
    NNB_PredictAdvance(&pending, 272, [](int tick, nnb_predictat_t *at) {
        at->x = -1425 - (tick - 262) * 169;
        at->z = -14848;
    });
    assert(NNB_PredictContact(pending, 263, -2660, 0, -14848, -2832, 0, 512));
    assert(!NNB_PredictContact(pending, 272, -2660, 0, -14848, -2832, 0, 512));
    assert(!NNB_PredictContact(pending, 263, -2660, 0, 16384, -2832, 0, 512));
    assert(!NNB_PredictContact(pending, 263, INT32_MIN, 0, -14848, INT32_MAX, 0, 512));
    // A stationary body one unit beyond the last point needs no work.
    assert(!NNB_PredictContact(pending, 263, -3459, 0, -14848, -3459, 0, 512));
    assert(NNB_PredictContact(pending, 263, -3459, 0, -14848, -3460, 0, 512));
    // Check an intermediate point also, but ignore obsolete ring entries.
    assert(NNB_PredictContact(pending, 263, -1932, 0, -14848, -1932, 0, 128));
    pending.tick[265 & (NNB_PREDICT_RING - 1)] = 9;
    assert(!NNB_PredictContact(pending, 263, -1932, 0, -14848, -1932, 0, 128));

    // Blood. The client saw a player at (589,241) approaching (1237,512).
    // Two ticks of velocity placed the player at (865,355), already inside
    // the local player's clip square. Both clip distances were 48.
    int const space = 4 * (48 + 48) + 1;
    for (int sign : {-1, 1})
    {
        int dx = sign * 2 * 138;
        int dy = sign * 2 * 57;
        NNB_LimitContact(sign * (589 - 1237), sign * (241 - 512), space, dx, dy);
        assert(dx == sign * 263 && dy == sign * 114);
        // A body at the boundary can still slide sideways. A blocked
        // player has velocity even on an axis that did not move at all.
        dx = NNB_ContactStep(sign * 57, sign * 16, 3);
        dy = NNB_ContactStep(sign * 138, sign * 164, 3);
        assert(dx == sign * 48 && dy == sign * 96);
        NNB_LimitContact(-sign * 114, -sign * space, space, dx, dy);
        assert(dx == sign * 48 && dy == 0);
        assert(NNB_ContactStep(sign * 138, 0, 3) == 0);
        assert(NNB_ContactStep(sign * 138, -sign * 10, 3) == 0);
        assert(NNB_ContactStep(sign * 13, sign * 40, 2) == sign * 26);
        assert(NNB_ContactStep(sign * 138, sign * 2048, 3) == 0);
        dx = sign * 96;
        dy = sign * 53;
        NNB_LimitContact(sign * space, sign * 188, space, dx, dy);
        assert(dx == sign * 96 && dy == sign * 53); // moving away
    }
    assert(NNB_ContactStep(INT32_MIN, -31, 2) == -62);
    assert(NNB_ContactStep(INT32_MAX, INT64_MAX, 3) == 0);
    assert(NNB_ContactStep(INT32_MIN, INT64_MIN, 3) == 0);
}

static void testCameraContact()
{
    // One recorded Blood correction drew the eye (159,98) from an
    // opponent, while the legal walk was at (385,111). Translate both
    // X values to the test sector. Shorten only the correction.
    struct Player { int x, y, z, sectnum, clipdist, cstat; };
    // On IOD2 a player pushing the camera backed it up by a full tick
    // at once. The eye must follow the displayed body between ticks.
    {
        Player const approaching{9378, 2000, -1000, 14, 64, 1};
        vec3_t const old{9512, 2000, -2400}, pos{9378, 2000, -2400};
        nnb_viewpath_t const local{8920, 2000};
        nnb_drawgap_t view{};
        int previous = 9192;
        for (int ratio = 0; ratio <= 65536; ratio += 8192)
        {
            auto body = nnb_contact_t::at(approaching, pos, old, ratio);
            int x = 9280, y = 2000;
            local.clip(view, x, y, -2400, 14, [&](auto block) { block(body); });
            assert(x <= previous && previous - x <= 18);
            assert(body.x - x >= 320 && body.x - x <= 321);
            assert(y == 2000 && body.z == approaching.z);
            previous = x;
        }
        assert(approaching.x == 9378);
        assert(nnb_contact_t::at(approaching, pos, {INT32_MIN, 0, 0}, 0).x == approaching.x);
        assert(nnb_contact_t::at(approaching, pos, {9512, 2000, 12000}, 0).x == approaching.x);
    }

    Player const other{8854, 11070, -1000, 14, 48, 1};
    nnb_viewpath_t const path{9239, 11181};
    int x = 9013, y = 11168;
    nnb_drawgap_t gap{};
    gap.vx = 5; gap.vy = 7;
    path.clip(gap, x, y, -2000, 14, [&](auto block) { block(other); });
    assert(x == other.x + 240 && y == 11172);
    assert(gap.last[0] == x && gap.last[1] == y && !gap.vx && !gap.vy);

    // At 757/769 on the diagonal, the eye started at (385,85)
    // relative to the other player. The remaining offset was (-281,9).
    nnb_viewpath_t const diagonal{other.x + 385, other.y + 85};
    x = other.x + 104; y = other.y + 94;
    diagonal.clip(gap, x, y, -2000, 14, [&](auto block) { block(other); });
    assert(x == other.x + 240 && y == other.y + 89);

    // Independent floors, an invisible or nonblocking body, an open
    // path, and a wall that disallows the proposed point.
    for (int variant : {0, 1, 2, 3, 4, 5})
    {
        Player test = other;
        if (variant == 0) ++test.sectnum;
        if (variant == 1) test.z += 64 << 8;
        if (variant == 2) test.cstat |= 32768;
        if (variant == 3) test.cstat = 0;
        if (variant == 4) test.y -= 2000;
        if (variant == 5) test.x = 9190; // the correction would end at x >= 9300
        x = variant == 5 ? 9240 : 9013;
        y = 11168;
        int const target = x;
        nnb_viewpath_t const start{variant == 5 ? 9480 : path.x, path.y};
        start.clip(gap, x, y, -2000, 14, [&](auto block) { block(test); });
        assert(x == target && y == 11168);
    }

    // Clipping against the second player puts the new endpoint inside
    // the first player's square. The order of the list must not matter.
    for (int order : {0, 1})
    {
        Player const players[] = {{9180, 0, -1000, 14, 8, 1}, {9230, 0, -1000, 14, 8, 1}};
        x = 9240; y = 0;
        nnb_viewpath_t const start{9100, 0};
        start.clip(gap, x, y, -2000, 14, [&](auto block) { block(players[order]); block(players[1-order]); });
        assert(x == 9139 && y == 0);  // 40 / 140 in 16.16 rounds down one map unit
    }
    nnb_viewpath_t const still{x, y};
    still.clip(gap, x, y, -2000, 14, [](auto) { assert(false); });
    assert(NNB_ContactFraction(INT32_MAX, 0, -(int64_t)INT32_MAX, 0, 65536, 240) < 65536);

    // At 782/794 both pictures cleared the opponent. Between them
    // the camera moved 561 units in 10.73 ms, across the other body.
    // Replay the next seven pictures, translated into the test sector.
    struct Picture { int x, y, bodyX; double dt; };
    Picture const sequence[] = {
        {2823, 5353, 3054, 10.731}, {2843, 5353, 3060, 8.613},
        {2904, 5538, 3077, 34.282}, {2909, 5611, 3092, 5.525},
        {2919, 5676, 3110, 7.513}, {2933, 5678, 3110, 8.333},
        {2951, 5637, 3110, 8.335}
    };
    gap.eyeX = 2866 + 6220;
    gap.eyeY = 4794;
    for (auto const &p : sequence)
    {
        Player const body{p.bodyX + 6220, 5113, 3632, 14, 48, 1};
        x = p.x + 6220;
        y = p.y;
        gap.frameMs = p.dt;
        nnb_viewpath_t const start{x, y};
        start.clip(gap, x, y, -2000, 14, [&](auto block) { block(body); });
        assert(hypot(x - gap.eyeX, y - gap.eyeY) <= 12 * p.dt + 1);
        assert(abs(x - body.x) >= 240 || abs(y - body.y) >= 240);
        if (&p == sequence)
            assert(x == 2814 + 6220 && y == 4873);
        gap.eyeX = x;
        gap.eyeY = y;
    }
    assert(!gap.aroundPlayer && x == 2951 + 6220 && y == 5637);

    // On IOD2 the opponent advanced into the last picture by 15 units.
    // A correction then took the eye 187 units in 4.165 ms. Both the
    // previous eye and the new point were now inside the moving square.
    {
        struct Crossing { int x, y, bx, by; double ms; };
        Crossing const crossing[] = {
            {9203, -5378, 9300, -5514, 4.165}, {9224, -5401, 9293, -5498, 4.171},
            {9247, -5425, 9286, -5482, 4.175}, {9277, -5457, 9277, -5462, 5.419},
            {9314, -5498, 9220, -5332, 6.428}, {9332, -5519, 9220, -5332, 3.316},
            {9349, -5539, 9220, -5332, 3.106}, {9364, -5558, 9220, -5332, 2.981}
        };
        nnb_drawgap_t view{};
        view.eyeX = 9358 - 180;
        view.eyeY = -5273;
        view.aroundPlayer = true;
        for (auto const &f : crossing)
        {
            Player const body{f.bx - 180, f.by, -1000, 14, 64, 1};
            view.frameMs = f.ms;
            x = f.x - 180;
            y = f.y;
            nnb_viewpath_t const start{x, y};
            start.clip(view, x, y, -2000, 14, [&](auto block) { block(body); });
            assert(hypot(x - view.eyeX, y - view.eyeY) <= 12 * f.ms + 1);
            assert(y - body.y >= 256);
            assert(view.aroundPlayer && view.last[0] == x && view.last[1] == y);
            view.eyeX = x;
            view.eyeY = y;
        }

        // The last 120 units used to snap into place as soon as the
        // opponent left the range check. Finish even if they disconnect.
        view.eyeX = 9159;
        view.eyeY = -5985;
        view.frameMs = 4.14;
        for (int i = 0; i < 3; ++i)
        {
            x = 9059; y = -6051;
            nnb_viewpath_t const start{x, y};
            start.clip(view, x, y, -2000, 14, [](auto) {});
            assert(hypot(x - view.eyeX, y - view.eyeY) <= 51);
            view.eyeX = x;
            view.eyeY = y;
        }
        assert(!view.aroundPlayer && x == 9059 && y == -6051);
    }

    // A head-on charge in Fury at 180 ms RTT. The normal clearance
    // adjustment was legal but moved the eye 124 units in 7.137 ms.
    {
        Player const body{8860, 0, -1000, 14, 64, 1};
        nnb_drawgap_t view{};
        view.eyeX = body.x + 196;
        view.frameMs = 7.137;
        nnb_viewpath_t const walk{body.x + 421, 0};
        for (int i = 0; i < 3; ++i)
        {
            x = body.x + 102;
            y = 0;
            walk.clip(view, x, y, -2000, 14, [&](auto block) { block(body); });
            assert(x - view.eyeX <= 86 && x >= body.x + 256 && x <= body.x + 320 && y == 0);
            view.eyeX = x;
        }
        assert(x == body.x + 320 && !view.aroundPlayer);
    }

    // A movement larger than the frame budget can already have carried
    // the other player over the eye. Get clear progressively in either
    // direction, even when both centers coincide.
    for (int sign : {-1, 1})
    {
        Player const body{9145, 0, -1000, 14, 64, 1};
        nnb_drawgap_t view{};
        view.eyeX = body.x;
        view.frameMs = 4;
        for (int i = 0; i < 10; ++i)
        {
            x = body.x; y = sign * 400;
            nnb_viewpath_t const start{x, y};
            start.clip(view, x, y, -2000, 14, [&](auto block) { block(body); });
            int const step = sign * (y - view.eyeY);
            assert(x == body.x && step >= 0 && step <= 48);
            if (view.eyeY != sign * 400)
                assert(step > 0);
            view.eyeY = y;
        }
        assert(!view.aroundPlayer && y == sign * 400);
    }

    // An unfinished slide cannot carry over a teleport, and no
    // intermediate camera position can leave the test sector.
    for (bool teleport : {false, true})
    {
        nnb_drawgap_t view{};
        view.eyeX = teleport ? 9040 : 9390;
        view.frameMs = teleport ? -1 : 4;
        view.aroundPlayer = true;
        x = 9190; y = 0;
        nnb_viewpath_t const start{x, y};
        start.clip(view, x, y, -2000, 14, [](auto) {});
        assert(!view.aroundPlayer && x == 9190 && y == 0);
    }

    // The shortest unobstructed route goes via a pair of corners.
    // Do not get stuck alternating between them.
    for (int sign : {-1, 1})
    {
        int px = sign * 731, py = -595;
        for (int i = 0; i < 80; ++i)
        {
            x = -451 * sign; y = 565;
            if (!NNB_ContactSlide(px, py, 0, 0, 256, 4., x, y))
                break;
            assert(abs(x) >= 256 || abs(y) >= 256);
            assert(hypot(x - px, y - py) < 49);
            px = x; py = y;
        }
        assert(x == -451 * sign && y == 565 && hypot(x - px, y - py) <= 48);
    }
}

static void testRunningStop()
{
    // At 120 ms RTT the opponent in Duke moved from -1892 to -1720
    // between ticks 215 and 217. On 217 both endpoints were -1720.
    // Turn the run along Y to keep it inside this test's narrow sector.
    double const tick = 1000. / 30;
    nnb_spritemotion_t motion;
    frameMs = 1000.;
    motion.begin(true, 215, tick, 65536);
    nnb_contact_t body{9140, -1892, -256, 14, 64, 1};
    motion.follow(42, body);
    int last = body.y;
    for (double dt : { 5.2, 2.1, 4.2, 4.2, 5.7, 2.7 })
    {
        frameMs += dt;
        motion.begin(true, 217, tick, 0);
        body.y = -1720;
        motion.follow(42, body);
        assert(body.x == 9140 && (body.y > last || last == -1720) && body.y - last <= 8 * dt + 1);
        assert(body.y <= -1720);
        last = body.y;
        motion.camera(9140, last + 320, -2048, 14, 64);
        auto const point = motion.observed(42, 14, 9140, -1720, -256);
        assert(point.y == last);
        tspritetype mirror{9140, -1720, -256, 14};
        motion.follow(42, mirror);
        assert(mirror.y == last);
        assert(motion.observed(43, 14, 9140, -1720, -256).y == -1720);
    }
    assert(last == -1720);

    frameMs += 4;
    motion.begin(true, 219, tick, 0);
    assert(motion.observed(42, 13, 9140, -1500, -256).y == -1500);  // different sector
    assert(motion.observed(42, 14, 9140, 0, -256).y == 0);         // teleport
    assert(motion.observed(42, 14, 9140, -1500, 32).y == -1500);   // floor
    assert(motion.observed(42, 14, 9140, -1500, -4600).y == -1500);
    assert(motion.observed(42, 14, 9140, -1220, -256).y == -1412); // backstop
    g_nnbAhead = 1;
    assert(motion.observed(42, 14, 9140, -1500, -256).y == -1500);
    g_nnbAhead = 0;
    // The correction would put a retreating opponent inside our view.
    motion.camera(9140, -1900, -2048, 14, 64);
    assert(motion.observed(42, 14, 9140, -1500, -256).y >= -1516);
    // A trace and a speculative pass cannot keep a departed player alive.
    frameMs += 4;
    motion.begin(true, 221, tick, 0);
    assert(motion.observed(42, 14, 9140, -1500, -256).y == -1500);
    body.x = 8880;
    motion.follow(42, body);
    frameMs += 4;
    motion.begin(true, 222, tick, 0);
    assert(motion.observed(42, 14, 9140, -1720, -256).x == 9140);  // wall
    body.x = 9140;
    motion.follow(42, body);
    frameMs += 200;
    motion.begin(true, 224, tick, 0);
    assert(motion.observed(42, 14, 9140, -1500, -256).y == -1500);
    // Redneck's foot bob put the sprite below the floor. Trace the
    // horizontal path at eye height and preserve the original bob.
    body.z = 478;
    motion.follow(42, body, -2048);
    frameMs += 4;
    motion.begin(true, 226, tick, 0);
    body.y = -1548;
    motion.follow(42, body, -2048);
    assert(body.y == -1688 && body.z == 478);
}

static void testFlight()
{
    // At 60 fps the picture clock wraps twice with no new world tick.
    // The following tick catches up by two. A Fury grenade went backward
    // on each wrap and leapt three times its usual step afterwards.
    double const tick = 1000. / 30;
    // Recorded on a playing Blood host. The second sample saturated
    // at a full tick, then the third moved a falling chunk 1787 units
    // in just 5.56 ms. The same picture clock works on both peers.
    {
        nnb_spritemotion_t debris;
        auto fall = [&](int32_t frame, double ms, int ratio, int z0, int z1) {
            frameMs = ms;
            debris.begin(true, frame, tick, ratio);
            return z0 + ((z1 - z0) * debris.flight(ratio) >> 16);
        };
        int const a = fall(432, 355.071, 44805, -28314, -26312);
        int const b = fall(433, 420.156, 65536, -26312, -24196);
        int const c = fall(434, 425.713, 52623, -24196, -21970);
        int const d = fall(435, 440.953, 17008, -21970, -19637);
        assert(b > a && c - b > 250 && c - b < 500 && d > c);
        assert((c - b) / 5.557 < 1.5 * (d - c) / 15.240);
    }
    int const frames[] = {41,41,41,41,42,42,44,44,45,45,46,46};
    nnb_spritemotion_t motion;
    double previous = 0;
    double previousPlayer = 0;
    for (int i = 0; i < 12; ++i)
    {
        frameMs = 1000 + i * tick / 2;
        int const raw = i % 2 ? 41143 : 8373;
        motion.begin(true, frames[i], tick, raw);
        int const ratio = motion.flight(raw);
        double const position = frames[i] + ratio / 65536.;
        int const body = motion.player(raw, 14, {9195, -2047, -2048}, {9131, -2047, -2048});
        double const remote = frames[i] + body / 65536.;
        assert(remote > previousPlayer);
        previousPlayer = remote;
        if (i)
            assert(position > previous + 0.34 && position < previous + 0.66);
        previous = position;
        g_nnbAhead = 1;
        motion.begin(true, 2000, tick, 65536);
        assert(motion.flight(65536) == 65536);
        g_nnbAhead = 0;
    }
    // No motion crosses a level reset, pause or single-player switch.
    motion.begin(true, 0, tick, 1000);
    assert(motion.flight(1000) == 1000);
    frameMs += 500;
    motion.begin(true, 1, tick, 24000);
    assert(motion.flight(24000) == 24000);
    motion.begin(false, 1, tick, 42000);
    assert(motion.flight(42000) == 42000);
    motion.begin(true, 1, tick, 8192);
    assert(motion.flight(8192) == 8192);
    // The local clock wrapped during a graphics stall without another
    // world step. The previous extrapolated position remains a lower bound.
    frameMs += tick * 2.5;
    motion.begin(true, 1, tick, 65536);
    int const reached = motion.flight(65536);
    assert(reached > 65536);
    frameMs += 180;
    motion.begin(true, 1, tick, 0);
    assert(motion.flight(0) == reached);
    frameMs += 180;
    motion.begin(true, 2, tick, 0);
    assert(motion.flight(0) + 65536 == reached);
    motion.delta = 65536;
    // A fast opponent goes at most 96 units past the confirmed endpoint.
    assert(motion.player(65536, 14, {9195, -2047, -2048}, {8939, -2047, -2048}) == 65536 + 24576);
    assert(motion.player(10000, 14, {9195, -2047, -2048}, {7000, -2047, -2048}) == 10000);
    // Two Blood players running along the same line. At tick 650 the
    // other body was 289 units away, but interpolation left only 172.
    nnb_spritemotion_t contact;
    contact.begin(true, 650, tick, 25601);
    contact.camera(7941, 0, -14364, 14, 48);
    vec3_t const other{8230, 0, -8880}, old{8038, 0, -8880};
    int const ratio = contact.player(25601, 14, other, old);
    assert(ratio == 65536 - 65536 / 192);
    assert(old.x + ((other.x - old.x) * ratio >> 16) - 7941 == 288);
    assert(contact.player(25601, 13, other, old) == 25601);
    assert(contact.player(25601, 14, old, other) == 25601); // movement away from eye
    assert(contact.player(25601, 14, {8230, 0, 4096}, {8038, 0, 4096}) == 25601);
    assert(contact.player(25601, 14, other, {0, 0, -8880}) == 25601); // teleport
    assert(contact.flight(25601) == 25601);
    g_nnbAhead = 1;
    assert(contact.player(25601, 14, other, old) == 25601);
    g_nnbAhead = 0;
    for (int sign : {-1, 1})
    {
        // Diagonal contact. The Y axis must still separate the players,
        // even though their X positions were almost the same on screen.
        contact.camera(-1591, -5865 * sign, -14364, 14, 48);
        int const r = contact.player(459, 14, {-1672, -6163 * sign, -8880}, {-1585, -5992 * sign, -8880});
        assert(r == 65536 - 10 * 65536 / 171);
        contact.camera(INT32_MIN, 0, -14364, 14, 48);
        assert(contact.player(25601, 14, other, old) == 25601);
    }
    contact.camera(7941, 0, -14364, 14, 48);
    contact.begin(false, 651, tick, 25601);
    contact.camera(7941, 0, -14364, 14, 48);
    assert(contact.player(25601, 14, other, old) == 25601);

    tspritetype const t{9195, -2047, -2048, 14};
    assert(NNB_FlightRatio(t, 9150, -2047, -2048, 98304) == 98304);
    assert(NNB_FlightRatio(t, 8900, -2047, -2048, 98304) == 65536);
    // The first short extension fits, but the end of the range hits
    // the wall. Hold on both frames instead of backing up on the second.
    assert(NNB_FlightRatio(t, 8900, -2047, -2048, 66000) == 65536);
    assert(NNB_FlightRatio(t, 9050, -2047, -2048, -32768) == 0);
    auto vertical = t;
    vertical.z = -100;
    assert(NNB_FlightRatio(vertical, 9150, -2047, -1000, 98304) == 65536);
    vertical.z = -4000;
    assert(NNB_FlightRatio(vertical, 9150, -2047, -3000, 98304) == 65536);
    assert(NNB_FlightRatio(t, 9150, -2047, -2048, 270000, 2) == 270000);
    assert(NNB_FlightRatio(t, INT32_MIN, 0, 0, 150000, 1) == 131072);
}

static void testCameraArc()
{
    for (int sign : { -1, 1 })
    {
        nnb_cameraarc_t arc;
        int x = 12000, y = 1000;
        arc.draw(1, 0, { 180, -72. * sign, 32768 }, x, y, 0, 160);
        arc.draw(2, 1, { 192, -32. * sign, 32768 }, x, y, 0, 160);
        assert(x == 12000 && y == 1000);  // one change could be a collision
        arc.draw(3, 2, { 200, 0, 0 }, x, y, 0, 160);
        assert(x == 12000 && y == 1000);
        arc.draw(3, 3, { 200, 0, 32768 }, x, y, 0, 160);
        assert(x == 12000 && y == 1000 - 4 * sign);
        y = 1000;
        arc.draw(3, 3, { 200, 0, 65536 }, x, y, 0, 160);
        assert(x == 12000 && y == 1000);

        // Never bend across a wall or out of the current sector.
        int wall = 8000, edge = 7008 - x + sign;
        arc.draw(3, 3, { 200, 0, 32768 }, wall, y, 0, 160);
        arc.draw(3, 3, { 200, 0, 32768 }, x, edge, 0, sign > 0 ? 160 : 14);
        assert(wall == 8000 && y == 1000 && x == 12000 && edge == 7008 - x + sign);

        // A bend smaller than half a map unit can still move the view
        // across an integer boundary in the interpolated step.
        auto small = arc;
        small.draw(4, 3, { 200, 5. * sign, 16384 }, x, y, 0, 160);
        assert(x == 12000 && y == 1000 - sign);
        y = 1000;

        for (auto step : { nnb_camerastep_t{ 0, 0, 32768 }, { 200, 0, 32768 },
                           { 192, -36. * sign, 32768 }, { 0, 200. * sign, 32768 } })
        {
            auto copy = arc;
            copy.draw(4, 3, step, x, y, 0, 160);
            assert(x == 12000 && y == 1000);
        }
        arc.draw(5, 3, { 192, 36. * sign, 32768 }, x, y, 0, 160);
        assert(x == 12000 && y == 1000);  // a skipped tick
    }
}

static void testCameraDoor()
{
    // Duke E1L1. The server is still in the doorway. A delayed correction
    // sees the swing door edge between the new prediction and the last eye.
    // Exercise both an initial obstruction and one partway through a blend.
    for (bool midway : {false, true})
    {
        nnb_drawgap_t view{};
        int32_t x = 25856, y = 40025, z = 81, yaw = 0, pitch = 0;
        int16_t room = 142;
        nnb_confirmedplayer_t body{421, 3, 25637, 41307, -1701};
        sampledMs = 1000;
        NNB_PredictDrawGap(view, 430, 33, x, y, z, yaw, pitch, room, false, 0, body);
        if (midway)
        {
            sampledMs += 8;
            x = 25628; y = 40935; z = -1549;
            ++body.tick;
            NNB_PredictDrawGap(view, 431, 33, x, y, z, yaw, pitch, room, false, 0, body);
            assert(view.duration > 0 && y == 40025);
        }
        for (int i = 0; i < 36; ++i)
        {
            int32_t const lastX = x, lastY = y;
            sampledMs += 8;
            x = 25607; y = 40935; z = -1494;
            int const aim = yaw = (1496 - i * 19) << 16;
            body.tick = 422 + i / 4;
            NNB_PredictDrawGap(view, 431 + i / 4, 33, x, y, z, yaw, pitch, room, false, 0, body);
            assert(yaw == aim);
            assert(hypot(x - lastX, y - lastY) < 100);
            assert(cansee(25607, 40935, -1494, 142, x, y, z, room));
            assert(cansee(lastX, lastY, z, room, x, y, z, room));
        }
        assert(x == 25607 && y == 40935 && z == -1494);
    }

    // Halfway through recovery the eye can land inside the door.
    // Simply shortening the offset would cross it from the previous eye.
    {
        nnb_drawgap_t view{};
        int32_t x = 25711, y = 40742, z = -333, yaw = 0, pitch = 0;
        int16_t room = 142;
        sampledMs = 9058.2;
        NNB_PredictDrawGap(view, 432, 33, x, y, z, yaw, pitch, room, false, 0,
                           {423, 3, 25538, 40935, -1701});
        view.startMs = sampledMs - 125;
        view.duration = 250;
        view.offset[0] = 753;
        view.offset[1] = -387;
        view.offset[2] = 1715;
        view.previous[0] = 25335;
        view.previous[1] = 40935;
        view.previous[2] = -1190;
        sampledMs += 8.4;
        x = 25312; y = 40935; z = -1124;
        NNB_PredictDrawGap(view, 433, 33, x, y, z, yaw, pitch, room, false, 0,
                           {424, 3, 25538, 40935, -1701});
        assert(room >= 0 && x > 25654 && hypot(x - 25711, y - 40742) < 80);
        assert(view.startMs == 8933.2 && view.duration == 250);
    }

    // The correction itself can carry the eye outside the lobby. Clip
    // it at the diagonal wall without swinging toward the opposite wall.
    {
        nnb_drawgap_t view{};
        int32_t x = 18519, y = 42069, z = 1839, yaw = 0, pitch = 0;
        int16_t room = 106;
        sampledMs = 1700;
        NNB_PredictDrawGap(view, 622, 33, x, y, z, yaw, pitch, room, false, 0,
                           {612, 1, 19034, 39845, -1701});
        view.startMs = sampledMs;
        view.duration = 250;
        view.offset[0] = 126;
        view.offset[1] = 971;
        view.previous[0] = 18393;
        view.previous[1] = 41098;
        x = 18342; y = 41177; z = 103;
        sampledMs += 8;
        NNB_PredictDrawGap(view, 623, 33, x, y, z, yaw, pitch, room, false, 0,
                           {613, 1, 19035, 39845, -1701});
        assert(hypot(x - 18519, y - 42069) < 100 && y <= 42112 - abs(x - 18560));
        assert(room >= 0 && view.startMs == 1700 && view.duration == 250);
    }

    // A discarded sub-tick correction in the lobby: the player didn't
    // move, but the rendered position changed 328 units in 8 ms.
    {
        nnb_drawgap_t view{};
        int32_t x = 18204, y = 41753, z = 1301, yaw = 0, pitch = 0;
        int16_t room = 131;
        nnb_confirmedplayer_t const body{614, 1, 19034, 39845, -1701};
        sampledMs = 2000;
        NNB_PredictDrawGap(view, 624, 33, x, y, z, yaw, pitch, room, true, 0, body);
        sampledMs += 8;
        x = 18353; y = 41461; z = 731; yaw = 712 << 16;
        NNB_PredictDrawGap(view, 624, 33, x, y, z, yaw, pitch, room, true, 0, body);
        assert(view.duration > 0 && x == 18204 && y == 41753 && yaw == (712 << 16));
    }

    // Closed across every possible ray. Never slide the view through
    // the door or hold it on the far side after the correction.
    {
        nnb_drawgap_t view{};
        int32_t x = 24640, y = 40550, z = 0, yaw = 0, pitch = 0;
        int16_t room = 142;
        nnb_confirmedplayer_t const body{614, 1, x, 41190, 0};
        sampledMs = 2200;
        NNB_PredictDrawGap(view, 624, 33, x, y, z, yaw, pitch, room, false, 0, body);
        sampledMs += 8;
        y = 41190;
        NNB_PredictDrawGap(view, 624, 33, x, y, z, yaw, pitch, room, false, 0, body);
        assert(!view.duration && x == 24640 && y == 41190);
    }

    // A fast stride rounded to the next whole unit, an ordinary longer
    // frame, a teleported body and a player change must all stay immediate.
    for (int variant : {0, 1, 2, 3})
    {
        nnb_drawgap_t view{};
        int32_t x = 15770, y = 20113, z = 0, yaw = 0, pitch = 0;
        int16_t room = 142;
        nnb_confirmedplayer_t body{614, 1, x, y, z};
        sampledMs = 2300;
        NNB_PredictDrawGap(view, 624, 33, x, y, z, yaw, pitch, room, false, 0, body);
        sampledMs += variant == 1 ? 33 : 10;
        int const target = x + (variant == 0 ? 157 : 320);
        x = target;
        if (variant == 2) body.x += 1200;
        if (variant == 3) ++body.sprite;
        ++body.tick;
        NNB_PredictDrawGap(view, 625, 33, x, y, z, yaw, pitch, room, false, 0, body, {517, 0});
        assert(!view.duration && x == target);
    }
}

static void testCameraEdge()
{
    // At a fresh Duke spawn the movement tick has not set the cached
    // heights yet. On an elevator they may still describe a previous floor.
    {
        struct Player { int truecz, truefz, spritebridge; } player{0, 0, 0};
        struct Body { int ceilingz, floorz; } body{-40960, 0};
        assert(NNB_ClampPlayerViewZ(0, player, body, false, 1024) == 0);
        player.truecz = -40960;
        assert(NNB_ClampPlayerViewZ(2400, player, body, true, 1024) == 2400);
        assert(NNB_ClampPlayerViewZ(2400, player, body, false, 1024) == -1024);
        assert(NNB_ClampPlayerViewZ(-40960, player, body, false, 1024) == -39936);
        player.spritebridge = 1;
        assert(NNB_ClampPlayerViewZ(-40960, player, body, false, 1024) == -40960);
    }

    // Base Fury on IOD2. A correction at tick 793 moved the predicted
    // player by (-187,140). Four pictures later, drawing was delayed by
    // 71 ms after reading input. Replay the two clocks on the same poses.
    {
        struct Sample { double when, drawn; int x, y; };
        Sample const poses[] = {
            {661.591, 677.516, 9765, 3909}, {667.783, 683.694, 9759, 3909},
            {676.122, 692.065, 9753, 3908}, {684.452, 771.734, 9765, 3910},
            {759.280, 775.184, 9593, 3908},
        };
        nnb_predictease_t correction{-187, 140, 0, 0, 0, 0, poses[0].when};
        nnb_predictease_t late = correction;
        late.lastMs = poses[0].drawn;
        int32_t shown[5], previous[5];
        for (int i = 0; i < 5; ++i)
        {
            auto const &p = poses[i];
            sampledMs = p.when;
            frameMs = p.drawn;
            int16_t room = 160;
            int32_t y = p.y, z = -40421;
            previous[i] = shown[i] = p.x;
            NNB_PredictEaseCamera(&correction, timerGetClockSampleMs(), &shown[i], &y, &z, &room);
            y = p.y;
            NNB_PredictEaseCamera(&late, timerGetFractionalTicks(), &previous[i], &y, &z, &room);
        }
        assert(previous[3] - previous[2] == 140 && previous[4] - previous[3] == -169);
        assert(shown[3] - shown[2] == 26 && shown[4] - shown[3] == -55);
        assert(previous[4] == shown[4]);
    }

    int32_t x = 9195, y = -2047, z = -34511, yaw = 0, pitch = 0;
    int16_t sector = 14;
    nnb_predictease_t ease{-17, -123, -849, 0, 0, 0, 1000};
    NNB_PredictEaseCamera(&ease, 1000, &x, &y, &z, &sector);
    assert(x == 9178 && y == -2170 && z == -35360 && sector == 160);

    nnb_drawgap_t gap{};
    sampledMs = 1000;
    NNB_PredictDrawGap(gap, 650, 33, x, y, z, yaw, pitch, sector);
    x = 9195; y = -2047; z = -34511; sector = 14;
    sampledMs = 1005;
    NNB_PredictDrawGap(gap, 653, 33, x, y, z, yaw, pitch, sector);
    assert(x == 9178 && y == -2170 && z == -35360 && sector == 160);
    sampledMs = 20;
    NNB_PredictDrawGap(gap, 1, 33, x, y, z, yaw, pitch, sector);
    assert(!gap.duration && gap.tick == 1 && x == 9178);

    // Blood E1M1. At x=18432 the target is classified as sector 39
    // even when starting the search in 61. The visibility ray ends in
    // 61. A rejected correction used to jump 1913 units on this frame.
    {
        nnb_drawgap_t path{};
        int32_t px = 18513, py = 19080, pz = -8238, pa = 0, ph = 0;
        int16_t room = 61;
        sampledMs = 2000;
        NNB_PredictDrawGap(path, 852, 33, px, py, pz, pa, ph, room, false, 0, { 844 });
        auto show = [&](int32_t tick, double at, int32_t a, int32_t b, int32_t c) {
            px = a; py = b; pz = c; room = 61; sampledMs = 2060 + at;
            NNB_PredictDrawGap(path, tick, 33, px, py, pz, pa, ph, room, false, 0, { 854 });
        };
        show(854, 0, 19007, 20944, -8224);
        show(855, 14.815, 18956, 20961, -8220);
        assert(px == 18467 && py == 19116 && pz == -8233);
        show(855, 23.147, 18914, 20976, -8216);
        assert(px == 18433 && py == 19158 && room == 61 && path.duration > 0);
        show(855, 31.474, 18873, 20991, -8212);
        assert(px == 18401 && py == 19209 && room == 39);
        show(861, 260, 18200, 20000, -8212);
        assert(px == 18200 && py == 20000);

        nnb_predictease_t correction{-482, -1819, -13, 0, 0, 0, 2500};
        px = 18914; py = 20976; pz = -8216; room = 61;
        NNB_PredictEaseCamera(&correction, 2500, &px, &py, &pz, &room);
        assert(px == 18433 && py == 19158 && pz == -8229 && room == 61);
    }

    // In a second E1M1 run the server replaced nine ticks behind the
    // player. Both the old view and the new walk still travelled left.
    auto recover = [](nnb_camerastep_t step, int32_t origin, int32_t target, int prediction, int recovery) {
        nnb_drawgap_t path{};
        int16_t room = 61;
        int32_t px = origin + 415, py = 18625, pz = -8197, pa = 0, ph = 0;
        sampledMs = 346.706;
        NNB_PredictDrawGap(path, 870, 1000. / 30, px, py, pz, pa, ph, room, false, 0, { 862 });
        px = origin; pz = -8215; sampledMs = 426.662;
        NNB_PredictDrawGap(path, 872, 1000. / 30, px, py, pz, pa, ph, room, false, 0, { 862 });
        px = target; py = 20677; pz = -8216; sampledMs = 430.399;
        NNB_PredictDrawGap(path, prediction, 1000. / 30, px, py, pz, pa, ph, room, false, recovery,
                           { 871 }, step);
        assert(py == 18625 && path.duration > 0);
        return px;
    };
    assert(recover({-149, 2}, 18455, 19067, 873, 0) == 18438);
    assert(recover({-149, 2}, 18455, 19067, 872, 0) == 18438); // same prediction tick
    assert(recover({0, 0}, 18455, 19067, 873, 0) == 18455);
    assert(recover({149, 2}, 18455, 19067, 873, 0) == 18455); // reversed
    assert(recover({-149, 2}, 9010, 9800, 873, 0) == 9010);  // blocked
    assert(recover({-149, 2}, 18455, 22551, 873, 0) == 18455); // correction limit
    assert(recover({-149, 2}, 18455, 19067, 873, 3) == 18455); // deliberate recovery
    assert(recover({-520, 0}, 18455, 19067, 873, 0) == 18455);

    // Blood, tick 858. The correction moved 310 units in 8.46 ms,
    // with neither axis over 256. Leave short and slower moves alone.
    for (int variant : {0, 1, 2})
    {
        gap = {};
        sampledMs = 390.791;
        x = 16550; y = 32085; z = -24118;
        NNB_PredictDrawGap(gap, 860, 33, x, y, z, yaw, pitch, sector, false, 0, { 850 });
        sampledMs = 397.076;
        x = 16522; y = 32094; z = -24104;
        NNB_PredictDrawGap(gap, 860, 33, x, y, z, yaw, pitch, sector, false, 0, { 850 });
        sampledMs = variant == 1 ? 424.076 : 405.531;
        x = variant == 2 ? 16552 : 16705;
        y = 32345; z = -24100;
        NNB_PredictDrawGap(gap, 861, 33, x, y, z, yaw, pitch, sector, false, 0, { 858 }, {-170, 18});
        if (!variant)
            assert(gap.duration > 0 && x <= 16522 && x > 16458 && y < 32130);
        else
            assert(!gap.duration && y == 32345);
    }

    // PowerSlave when the last partial step was predicted at 713 and
    // the host caught up without leaving the same standing position.
    for (int variant : {0, 1, 2, 3})
    {
        gap = {};
        sampledMs = 5200.3658;
        x = 30272; y = 21222; z = 0;
        nnb_confirmedplayer_t body{ 712, 42, x, y, z };
        NNB_PredictDrawGap(gap, 712, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        sampledMs = 5217.1142;
        x = 30068; y = 21201;
        NNB_PredictDrawGap(gap, 713, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        sampledMs = 5293.0467;
        body.tick = 715;
        if (variant == 1) ++body.sprite;
        if (variant == 2) ++body.x;
        x = body.x; y = body.y;
        NNB_PredictDrawGap(gap, variant == 3 ? 716 : 715, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        if (!variant)
            assert(gap.duration > 0 && x == 30068 && y == 21201);
        else
            assert(!gap.duration && x == body.x && y == body.y);
    }

    // PowerSlave after a render pause, 722/722 to 725/724 (server/input).
    // Only 56.44 ms of input elapsed, but the client showed three entire
    // confirmed steps in one go. Keep the current aim while catching up.
    for (int variant : {0, 1, 2, 3, 4})
    {
        gap = {};
        sampledMs = 55.1575;
        x = 30330; y = 21007; z = 0;
        nnb_confirmedplayer_t body{ 722, 42, 30119, 20677, z };
        NNB_PredictDrawGap(gap, 722, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, body);
        sampledMs = 71.8225;
        x = 30177; y = 20768;
        NNB_PredictDrawGap(gap, 722, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, body);
        sampledMs = variant == 1 ? 180. : 128.2658;
        body = { 725, 42, 29875, 19601, 0 };
        x = 29884; y = 19665;
        if (variant == 2) ++body.sprite;
        if (variant == 3) { body.x -= 2048; x -= 2048; }
        if (variant == 4) { ++sampledMs; body.tick = 724; }
        int const targetX = x, targetY = y;
        int const newAim = yaw = 180 << 16;
        NNB_PredictDrawGap(gap, 725, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, body);
        assert(yaw == newAim);
        if (!variant)
        {
            assert(gap.duration > 99 && gap.duration < 101 && targetX < x && x < 30177 && targetY < y && y < 20768);
            sampledMs += 101;
            x = targetX; y = targetY;
            NNB_PredictDrawGap(gap, 725, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, body);
            assert(x == targetX && y == targetY);
        }
        else
            assert(gap.duration == 0 && x == targetX && y == targetY);
    }

    // One prediction is left at 700/701. Its step continues forward
    // even though two confirmed ticks retracted the prior partial step.
    for (int variant : {0, 1, 2, 3})
    {
        gap = {};
        sampledMs = 612.302;
        x = 30262; y = 21658; z = 0;
        nnb_confirmedplayer_t body{ 698, 42, x, y, z };
        NNB_PredictDrawGap(gap, 698, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        sampledMs = 629.016;
        x = 30134; y = 21548;
        NNB_PredictDrawGap(gap, 699, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        sampledMs = 686.782;
        x = 30237; y = 21632;
        body.tick = 700;
        if (variant == 1) ++body.x;
        if (variant == 2) ++body.sprite;
        nnb_camerastep_t const step = variant == 3 ? nnb_camerastep_t{368,377} : nnb_camerastep_t{-368,-377};
        NNB_PredictDrawGap(gap, 701, 33, x, y, z, yaw, pitch, sector, false, 0, body, step);
        if (!variant)
            assert(gap.duration > 0 && x < 30134 && y < 21548);
        else
            assert(gap.duration == 0 && x == 30237 && y == 21632);
    }

    // Blood after a delayed frame. Prediction advances just one tick
    // while a host state replaces nine. The old view had been travelling
    // in the opposite direction. Keep the new look live through recovery.
    for (int advance : {1, 9})
    {
        gap = {};
        sampledMs = 1000;
        x = 19976; y = 19246; z = -8180;
        yaw = 0; pitch = 0;
        NNB_PredictDrawGap(gap, 666, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, { 658 });
        sampledMs += 8.33;
        x = 21311; y = 19055; z = -8178;
        yaw = 12 << 16; pitch = 4 << 16;
        NNB_PredictDrawGap(gap, 667, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, { 658 + advance });
        assert(yaw == (12 << 16) && pitch == (4 << 16));
        if (advance == 1)
            assert(!gap.duration && x == 21311 && y == 19055);
        else
        {
            assert(gap.duration == 250. && x == 19976 && y == 19246);
            for (int i = 1; i <= 25; ++i)
            {
                int32_t const previousX = x;
                sampledMs += 10;
                x = 21311; y = 19055; z = -8178;
                yaw += 1024;
                NNB_PredictDrawGap(gap, 667 + i/3, 1000. / 30., x, y, z, yaw, pitch, sector, true, 0, { 667 + i/3 });
                assert(x > previousX && x - previousX <= 81 && yaw == (12 << 16) + 1024 * i);
            }
            assert(x == 21311 && y == 19055);
        }
    }

    // A snapshot without a position jump, a long frame with normal
    // travel, a teleport and a correction through a wall all bypass it.
    for (int target : {10100, 10500, 15000, 11000})
    {
        gap = {};
        sampledMs = 1500;
        x = target == 11000 ? 8900 : 10000;
        NNB_PredictDrawGap(gap, 777, 33, x, y, z, yaw, pitch, sector, false, 0, { 769 });
        sampledMs += target == 10500 ? 80. : 8.;
        x = target;
        NNB_PredictDrawGap(gap, 778, 33, x, y, z, yaw, pitch, sector, false, 0, { 778 });
        assert(!gap.duration && x == target);
    }

    // At 853/861 in Blood the player moved by (275,12), but the
    // rebuilt prediction moved (1356,-241) in under 7 ms. Distinguish
    // that from an actual teleport, new player or change of elevation.
    for (int variant : {0, 1, 2, 3})
    {
        gap = {};
        sampledMs = 1800;
        x = 16113; y = 18919; z = 8022;
        NNB_PredictDrawGap(gap, 861, 33, x, y, z, yaw, pitch, sector, false, 0,
                           { 853, 11, 16846, 18625, 0 });
        sampledMs += 6.96;
        x = 17469; y = 18678; z = 1347;
        nnb_confirmedplayer_t body{ 854, 11, 17121, 18637, 0 };
        if (variant == 1) body.x += 1300;
        if (variant == 2) ++body.sprite;
        if (variant == 3) body.z -= 100 << 8;
        NNB_PredictDrawGap(gap, 862, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        if (variant)
        {
            assert(!gap.duration && x == 17469 && y == 18678);
            continue;
        }
        assert(gap.duration && x == 16113 && y == 18919);
        double const start = sampledMs;
        for (int i = 1; i <= 25; ++i)
        {
            sampledMs += 10;
            x = 17469; y = 18678; z = 1347;
            NNB_PredictDrawGap(gap, 862 + i / 3, 33, x, y, z, yaw, pitch, sector, false, 0, body);
            assert(gap.startMs == start);
        }
        assert(x == 17469 && y == 18678 && z == 1347);
    }

    // Discard a bridge already in progress if the next frame is a
    // different player or an actual instantaneous move. The previous
    // player's speed must not be used by a later correction either.
    for (int variant : {0, 1, 2, 3})
    {
        gap = {};
        sampledMs = 1900;
        x = 16000; y = 18200; z = 0;
        nnb_confirmedplayer_t body{ 851, 11, x, y, z };
        NNB_PredictDrawGap(gap, 860, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        sampledMs += 8;
        x += 1300;
        ++body.tick;
        NNB_PredictDrawGap(gap, 861, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        assert(gap.duration > 0 && x == 16000);
        sampledMs += 8;
        x = 17300;
        ++body.tick;
        if (variant == 0) ++body.sprite;
        if (variant == 1) x = body.x = 19100;
        if (variant == 2) z = body.z = 100 << 8;
        if (variant == 3) { ++body.sprite; body.tick += 9; x += 1200; }
        int32_t const actualX = x;
        NNB_PredictDrawGap(gap, 862, 33, x, y, z, yaw, pitch, sector, false, 0, body);
        assert(!gap.duration && x == actualX && z == body.z && gap.vx == 0);
    }

    gap = {};
    x = 9178; y = -2170; z = -35360; yaw = pitch = 0; sector = 160;

    // Two packets in Aftershock took the client from predicted tick 601
    // to 606, then 616. A position correction must not hold back the
    // 12.27 and 13.56 degrees of mouse motion that crossed those frames.
    gap = {};
    sampledMs = 2000;
    NNB_PredictDrawGap(gap, 601, 33, x, y, z, yaw, pitch, sector);
    int32_t const first = 4574720, second = 5056512;
    yaw = first;
    pitch = -123456;
    sampledMs = 2076;
    NNB_PredictDrawGap(gap, 606, 33, x, y, z, yaw, pitch, sector, false);
    assert(yaw == first && pitch == -123456);
    yaw += second;
    sampledMs = 2183;
    NNB_PredictDrawGap(gap, 616, 33, x, y, z, yaw, pitch, sector, false);
    assert(yaw == first + second && pitch == -123456);
    sampledMs = 2190;
    NNB_PredictDrawGap(gap, 617, 33, x, y, z, yaw, pitch, sector);
    assert(yaw == first + second && pitch == -123456);

    // On IOD2 the first view's calculation paused for 73.86 ms. The next
    // three local ticks were sampled 78.7 ms later, though the two pictures
    // finished only 4.9 ms apart. They must not accrue a 25 degree offset.
    gap = {};
    sampledMs = 3000;
    yaw = 85272188;
    NNB_PredictDrawGap(gap, 647, 1000. / 30., x, y, z, yaw, pitch, sector);
    yaw -= 25LL * (2048 << 16) / 360;
    int32_t const expected = yaw;
    sampledMs += 78.7;
    NNB_PredictDrawGap(gap, 650, 1000. / 30., x, y, z, yaw, pitch, sector);
    assert(yaw == expected && gap.duration == 0.);

    // A solid wall still cancels a correction.
    ease.ex = -200;
    NNB_PredictEaseCamera(&ease, 1000, &x, &y, &z, &sector);
    assert(!NNB_PredictEasing(&ease) && x == 9178 && y == -2170);

    // A later Fury trace moved 130 units in 74.99 ms and then repeated
    // exactly the same position for 3.67 ms while two inputs arrived.
    // Translate the route by 5000 to keep it inside this fixture's room.
    // Exercise a simultaneous turn across zero in either direction.
    for (int sign : {-1, 1})
    {
        gap = {};
        sampledMs = 4000;
        x = 9688;
        yaw = -sign * (8 << 16) & 0x7ffffff;
        NNB_PredictDrawGap(gap, 1048, 1000. / 30., x, y, z, yaw, pitch, sector);
        sampledMs += 74.99;
        x = 9558;
        yaw = sign * (112 << 16);
        NNB_PredictDrawGap(gap, 1049, 1000. / 30., x, y, z, yaw, pitch, sector);
        sampledMs += 3.67;
        x = 9410;
        yaw = sign * (232 << 16);
        NNB_PredictDrawGap(gap, 1051, 1000. / 30., x, y, z, yaw, pitch, sector);
        assert(x == 9552 && sign * yaw > (117 << 16) && sign * yaw < (118 << 16));
        int32_t const lastYaw = yaw;
        sampledMs += 4;
        x = 9700;
        yaw = 0;
        NNB_PredictDrawGap(gap, 1054, 1000. / 30., x, y, z, yaw, pitch, sector);
        assert(x == 9552 && yaw == lastYaw);
    }
}

struct Input { int movement, buttons; };
struct Movement
{
    enum { aimAxes = 0 };
    static int get(Input const &row, int) { return row.movement; }
    static void set(Input &row, int, int value) { row.movement = value; }
};

static void testResume()
{
    static uint8_t message[11];
    static int ranges;
    nnb_asyncresume_t link{ 7, 42, [](uint8_t *data, int size) {
        assert(size == 10 && data[0] == 42);
        memcpy(message, data, size);
        ++ranges;
    }};
    Input ring[256]{};
    int rows = 0, reads = 0;
    int made = 248;
    auto read = [&](int tick) -> Input & {
        ++reads;
        return ring[tick & 255];
    };
    auto send = [&](int tick, Input &input) {
        assert(tick == 4430 + rows++ && !input.movement && !input.buttons);
        input.buttons = -1;
    };
    nnb_asyncowed_t owed{};
    owed.haveAim = true;
    owed.v[0] = -500;
    owed.sampled[0] = 9000;
    owed.sampled[1] = UINT32_MAX-127;
    owed.heldFire = owed.newFire = 1;
    // The host has sent 140 seconds of ticks. Wait for the world to catch
    // up before advancing the input counter through the wrapped ring.
    assert(NNB_AsyncCatchUp(&owed, 1, made, 244, 4430, 256, read, send, Movement{}, 5, link));
    assert(!ranges && !reads && !rows && made == 248);
    assert(NNB_AsyncCatchUp(&owed, 1, made, 4428, 4430, 256, read, send, Movement{}, 5, link));
    assert(ranges == 1 && reads == 7 && rows == 5 && made == 4435);
    assert(!owed.v[0] && !owed.heldFire && !owed.newFire && !owed.recovering && !owed.starting);
    assert(owed.sampled[0] == 9000 && owed.sampled[1] == UINT32_MAX-127);
    assert(read(4434).buttons == -1);
    assert(!NNB_AsyncCatchUp(&owed, 1, made, 4430, 4432, 256, read, send, Movement{}, 5, link));
    assert(ranges == 1 && rows == 5 && made == 4435);

    nnb_asyncin_t host{};
    nnb_asyncbase_t base{};
    NNB_AsyncInReset(&host);
    NNB_AsyncBaseReset(&base);
    host.next = 248;
    base.lastFire = 1;
    auto accept = [&](int end, int epoch, int n) {
        return NNB_AsyncAcceptResume(host, base, end, epoch, NNB_ReaderAt(message, n, 1));
    };
    for (int n = 0; n < 10; ++n)
        assert(!accept(4432, 7, n));
    assert(!accept(4432, 7, 11) && !accept(4432, 6, 10) && !accept(4429, 7, 10));
    assert(host.next == 248 && base.lastFire);
    assert(accept(4432, 7, 10) && !accept(4432, 7, 10));
    assert(host.next == 4430 && !base.lastFire && !NNB_AsyncStandInHolds(&host));
    assert(NNB_AsyncArrived(&host, 4432) == 4430);

    // Unmodified host. Every input still goes over the wire, in order.
    made = 248;
    int sent = made;
    auto count = [&](int tick, Input &in) {
        assert(tick == sent++ && !in.movement && !in.buttons);
    };
    for (int i = 0; i < 80 && made < 4435; ++i)
        NNB_AsyncCatchUp(&owed, 1, made, 4428, 4430, 256, read, count, Movement{}, 5);
    assert(made == 4435 && sent == made && ranges == 1);

    // A follow-up update after a slow frame can skip a dozen ticks. Use
    // normal input packets, but restore the lead now, without a clock slew.
    NNB_AsyncCatchUp(&owed, 1, made, 4444, 4445, 256, read, count, Movement{}, 4, link);
    assert(made == 4449 && sent == made && ranges == 1);

    // No flash on normal updates, including across timer wrap. Estimate
    // progress from the net reduction, since more ticks keep coming.
    nnb_catchupprogress_t progress{};
    progress.observe(4428, 248, 4430, UINT32_MAX-99);
    assert(!progress.visible(199));
    progress.observe(4445, 2260, 4451, 600);
    assert(progress.visible(600) && progress.peak == 4182 && progress.left == 2191);
    progress.transfer(42, 4, 20, 601);
    progress.transfer(42, 12, 20, 720);
    assert(progress.key.done == 12 && progress.key.total == 20 && progress.key.started == 601);
    progress.transfer(43, 1, 20, 830);
    assert(progress.key.started == 830 && progress.key.done == 1);
    assert(!progress.visible(1601));
    progress.observe(4460, 4461, 4462, 850);
    assert(!progress.visible(850) && !progress.peak && !progress.key.total);
}

struct Aim
{
    enum { aimAxes = 2 };
    int32_t axis[2]{};
    static int32_t get(Aim const &row, int k) { assert((unsigned)k < aimAxes); return row.axis[k]; }
    static void set(Aim &row, int k, int32_t value) { assert((unsigned)k < aimAxes); row.axis[k] = value; }
};

struct Walk
{
    enum { aimAxes = 2 };
    int32_t axis[4]{};
    static int32_t get(Walk const &row, int k) { return row.axis[k]; }
    static void set(Walk &row, int k, int32_t value) { row.axis[k] = value; }
};

static void testLateMovement()
{
    struct Narrow : Walk
    {
        static void set(Walk &row, int k, int32_t value)
        {
            row.axis[k] = k >= aimAxes ? NNB_AsyncClamp16(value) : value;
        }
    };
    for (int sign : {-1, 1})
    {
        // Held Blood turn at ticks 771..776. Small differences in device
        // sampling must not turn a steady walk into a straight line.
        nnb_asyncbase_t history{};
        int tick = 771;
        for (int yaw : {3015792, 3015793, 3015201, 3014666, 3014666, 3014715})
            NNB_AsyncObserveInput(&history, tick++, Walk{{sign * yaw, 0, sign * 2048, 0}}, Walk{});
        Walk standIn{};
        NNB_AsyncStandInMade(&history, tick, 4, standIn, Walk{}, 2, 1);
        assert(standIn.axis[0] == sign * 3014715);
        for (int change : {3090000, -3090000, 0})
        {
            NNB_AsyncObserveInput(&history, tick++, Walk{{sign * change, 0, 0, 0}}, Walk{});
            standIn = {};
            NNB_AsyncStandInMade(&history, tick, 4, standIn, Walk{}, 2, 1);
            assert(!standIn.axis[0]);
        }

        // At tick 817 ten delayed steps landed on a single input. On a
        // release, unlimited decay kept pushing for another 25 ticks.
        for (int fresh : {0, 2048})
        {
            history.owed[2] = sign * 20480;
            nnb_asyncowed_t owed{};
            Walk intent{{0, 0, sign * 2048, 0}};
            for (int sample = 0; sample < 10; ++sample)
            {
                Walk host{};
                NNB_AsyncOwedMade(&owed, 4, &host, true, intent, Walk{});
                assert(host.axis[2] == 0);
            }
            int total = 0;
            for (int sample = 0; sample < 10; ++sample)
            {
                Walk raw{{0, 0, sign * fresh, 0}};
                Walk actual = raw, prediction = raw;
                NNB_AsyncTakeCarry(&history, 4, actual, Walk{});
                NNB_AsyncOwedMade(&owed, 4, &prediction, false, raw, Walk{});
                assert(actual.axis[2] == prediction.axis[2]);
                int const correction = sign * actual.axis[2] - fresh;
                assert(correction >= 0 && correction <= 3414);
                total += correction;
                assert(total + sign * history.owed[2] == 20480);
                assert(owed.v[2] == history.owed[2]);
            }
            assert(total == 20480 && !owed.v[2]);
        }

        // Seventeen late inputs at 937..953 in Blood were stored in
        // a 16-bit field. The client kept predicting the missing 2049
        // units after release, since the host never accounted for them.
        NNB_AsyncBaseReset(&history);
        for (int tick = 937; tick <= 953; ++tick)
        {
            Walk stopped{};
            NNB_AsyncStandInMade(&history, tick, 4, stopped, Narrow{}, 2, tick - 921);
            Walk late{{0, 0, sign * 2048, 0}};
            NNB_AsyncObserveInput(&history, tick, late, Narrow{});
            NNB_AsyncCarryLate(&history, tick, 4, late, Narrow{});
        }
        assert(history.owed[2] == sign * 34816);
        int applied = 0;
        for (int tick = 954; tick < 970; ++tick)
        {
            Walk stopped{};
            NNB_AsyncTakeCarry(&history, 4, stopped, Narrow{});
            applied += stopped.axis[2];
            assert(applied + history.owed[2] == sign * 34816);
        }
        assert(applied == sign * 34816 && !history.owed[2]);

        // A release inside IOD's timed door arrived with 117 delayed
        // commands. The first 15 ticks had already repeated a held walk.
        // Repay the difference, including when a long run of neutral
        // stand-ins has crossed the end of the history buffer.
        for (int gap : {117, 280})
        {
            NNB_AsyncBaseReset(&history);
            for (int tick = 0; tick < gap; ++tick)
            {
                Walk row{{0, 0, tick < NNB_ASYNC_HOLD_TICKS ? sign * 2560 : 0, 0}};
                NNB_AsyncStandInMade(&history, tick, 4, row, Walk{}, 2, tick + 1);
            }
            for (int tick = 0; tick < gap; ++tick)
            {
                Walk late{{0, 0, tick < 9 ? sign * 2560 : 0, 0}};
                NNB_AsyncObserveInput(&history, tick, late, Walk{});
                NNB_AsyncCarryLate(&history, tick, 4, late, Walk{});
            }
            assert(history.owed[2] == sign * (9 - NNB_ASYNC_HOLD_TICKS) * 2560);
            // Releasing an analog stick may end with one tiny sample.
            history.walk.observe(sign, 0);
            history.owed[2] = sign * 43 * 2560;
            for (int j = 0; j < 43; ++j)
            {
                Walk row{};
                NNB_AsyncTakeCarry(&history, 4, row, Walk{});
                assert(std::abs(row.axis[2]) <= 2 * 2560);
            }
            assert(!history.owed[2]);
        }

        // A host correction arrived after the next local row had been
        // made. Count only the part that fits, even near a field limit.
        nnb_asyncowed_t pending{};
        pending.walk.observe(0, sign * 2048);
        pending.v[2] = sign * 1024;
        Walk mine{{0, 0, sign * 10240, 0}}, host{}, next{{0, 0, sign * 32000, 0}};
        NNB_AsyncOwedHostRow(&pending, 4, &mine, host, &next, Narrow{});
        assert(next.axis[2] == (sign > 0 ? INT16_MAX : INT16_MIN));
        assert(next.axis[2] + pending.v[2] == sign * (32000 + 10240 + 1024));
        Walk full{{0, 0, 0, sign > 0 ? INT32_MAX : INT32_MIN}};
        assert(pending.walk.apply(full, 3, sign * 2048, Walk{}) == sign * 2048);
    }
}

static void testMovementDuringLoss()
{
    // Tick 723 was a 5 ms click. The release arrived after the stand-in
    // for tick 729, long enough for a second real pistol shot. Only a
    // trigger still down in the next actual input should be repeated.
    nnb_asyncbase_t fire{};
    Walk input{};
    NNB_AsyncObserveInput(&fire, 723, input, Walk{}, 4);
    for (int tick = 724; tick <= 729; ++tick)
    {
        NNB_AsyncStandInMade(&fire, tick, 4, input, Walk{}, 2, tick - 723);
        assert(fire.pressedFire == 4 && NNB_AsyncUnheldFire(fire, tick - 723) == 4);
    }
    NNB_AsyncObserveInput(&fire, 724, input, Walk{}, 0);
    assert(!fire.pressedFire && !fire.lastFire);
    NNB_AsyncObserveInput(&fire, 725, input, Walk{}, 4);
    NNB_AsyncObserveInput(&fire, 726, input, Walk{}, 4 | 64);
    assert(fire.pressedFire == 64 && (fire.lastFire & ~fire.pressedFire) == 4);
    NNB_AsyncObserveInput(&fire, 727, input, Walk{}, 4 | 64);
    assert(!fire.pressedFire && fire.lastFire == (4 | 64));
    assert(!NNB_AsyncUnheldFire(fire, 1));
    assert(NNB_AsyncUnheldFire(fire, 2) == 64);
    assert(NNB_AsyncUnheldFire(fire, 3) == (4 | 64));
    NNB_AsyncBaseReset(&fire);
    assert(!fire.pressedFire && !fire.lastFire);

    // At 5 fps inputs 763 and 764 were sampled four milliseconds apart.
    // Repeating the short click for ticks 765..768 fired the pistol twice.
    NNB_AsyncObserveInput(&fire, 763, input, Walk{}, 4);
    NNB_AsyncObserveInput(&fire, 764, input, Walk{}, 4);
    for (int tick = 765; tick <= 768; ++tick)
        assert(NNB_AsyncUnheldFire(fire, tick - 764) == (tick == 765 ? 0u : 4u));
    for (int i = 1; i <= NNB_ASYNC_HOLD_TICKS; ++i)
        NNB_AsyncObserveInput(&fire, 764 + i, input, Walk{}, 4);
    for (int i = 1; i <= NNB_ASYNC_HOLD_TICKS; ++i)
        assert(!NNB_AsyncUnheldFire(fire, i));
    NNB_AsyncBaseReset(&fire);
    NNB_AsyncObserveInput(&fire, 0, input, Walk{}, 4);
    assert(NNB_AsyncUnheldFire(fire, 1) == 4);

    // Tick 902 fired on time. Tick 903 sampled the same click 2 ms
    // later, but arrived with its release when the host was on tick 913.
    // The trigger was already used. A newly pressed second trigger in a
    // late packet still fires, even if its release is in the same batch.
    NNB_AsyncBaseReset(&fire);
    NNB_AsyncObserveInput(&fire, 902, input, Walk{}, 4);
    assert(fire.pressedFire == 4);
    for (int tick = 903; tick < 913; ++tick)
        assert(NNB_AsyncUnheldFire(fire, tick - 902) == 4);
    uint32_t carried = 0;
    for (int tick = 903; tick < 913; ++tick)
    {
        NNB_AsyncObserveInput(&fire, tick, input, Walk{}, tick == 903 ? 4 : 0);
        carried |= fire.pressedFire;
    }
    assert(!carried);
    NNB_AsyncObserveInput(&fire, 913, input, Walk{}, 4);
    NNB_AsyncObserveInput(&fire, 914, input, Walk{}, 4 | 64);
    carried |= fire.pressedFire;
    NNB_AsyncObserveInput(&fire, 915, input, Walk{}, 0);
    assert((carried | fire.pressedFire) == 64);

    // IOD2, base Fury. Between ticks 605 and 620, repeating (-1588,-2009)
    // accumulated more movement than fits in a 16-bit input. The first
    // correction after the outage moved the view 1483 units in 8.3 ms.
    int const walk[][2] = {
        {727,2454}, {266,2545}, {-204,2551}, {-668,2471}, {-1109,2307},
        {-1513,2065}, {-1865,1753}, {-2155,1382}, {-2372,965}, {-2508,514},
        {-2560,47}, {-2525,-423}, {-2405,-878}, {-2204,-1303}, {-1929,-1684},
        {-1588,-2009}, {-1193,-2265}, {-759,-2446}, {-298,-2543}, {172,-2555},
        {637,-2480}, {1080,-2321}, {1486,-2084}, {1843,-1777}, {2137,-1410},
        {2359,-995}, {2501,-546}, {2558,-79}, {2529,391}, {2415,847}, {2219,1275}
    };
    nnb_asyncbase_t history;
    for (int sign : {-1, 1})
    {
        NNB_AsyncBaseReset(&history);
        auto real = [&](int tick) { return Walk{{0, 0, walk[tick-590][0], sign * walk[tick-590][1]}}; };
        for (int tick = 590; tick <= 605; ++tick)
            NNB_AsyncObserveInput(&history, tick, real(tick), Walk{});
        int32_t sums[2]{};
        for (int tick = 606; tick <= 620; ++tick)
        {
            Walk row = real(605);
            // A late packet may have reset the missing-packet counter.
            NNB_AsyncStandInMade(&history, tick, 4, row, Walk{}, 2, tick == 611 ? 1 : tick - 605);
            NNB_AsyncCarryLate(&history, tick, 4, real(tick), Walk{});
            for (int k : {2, 3})
            {
                int32_t const difference = real(tick).axis[k] - row.axis[k];
                assert(std::abs(difference) <= 3);
                sums[k-2] += difference;
                assert(history.owed[k] == sums[k-2]);
            }
        }
        Walk idle{};
        NNB_AsyncStandInMade(&history, 621, 4, idle, Walk{}, 2, 16);
        assert(!idle.axis[2] && !idle.axis[3]);
        // A release, a single change of direction, a speed change or a
        // gap in the input history cannot establish a continuing turn.
        for (int tick : {606, 607, 608, 610})
        {
            Walk input = tick == 606 ? Walk{} : real(tick);
            NNB_AsyncObserveInput(&history, tick, input, Walk{});
            Walk row = input;
            NNB_AsyncStandInMade(&history, tick + 1, 4, row, Walk{}, 2, 1);
            assert(row.axis[2] == input.axis[2] && row.axis[3] == input.axis[3]);
        }
        for (int tick = 611; tick <= 615; ++tick)
            NNB_AsyncObserveInput(&history, tick, real(tick), Walk{});
        Walk slow = real(616);
        slow.axis[2] /= 2;
        NNB_AsyncObserveInput(&history, 616, slow, Walk{});
        Walk row = slow;
        NNB_AsyncStandInMade(&history, 617, 4, row, Walk{}, 2, 1);
        assert(row.axis[2] == slow.axis[2] && row.axis[3] == slow.axis[3]);
    }
}

static void testScriptedLook()
{
    // RR joined at tick 125 with a 90 degree offset. Four updates arrived
    // together by the next picture. Releasing all four in a single tick
    // turned the view by nearly seven degrees in under four milliseconds.
    for (int sign : {-1, 1})
    {
        int const unit = sign * 65536, step = 128 << 16;
        double const tick = 1000. / 30;
        nnb_scriptedlook_t look;
        assert(look.draw(512 * unit, 100, tick, step) == 512 * unit);
        assert(look.draw(162 * unit, 103.14, tick, step) == 512 * unit);
        int32_t previous = 512 * unit;
        for (int i = 1; i <= 45; ++i)
        {
            double const dt = 3.692;
            int32_t const current = look.draw(i < 4 ? 162 * unit : 0, 103.14 + i * dt, tick, step);
            assert((previous - current) * sign >= 0);
            assert(abs(previous - current) <= step * dt / tick + 1);
            previous = current;
        }
        assert(previous == 0);
        assert(look.draw(152 * unit, 300, tick, 152 << 16) == 0);
        assert(abs(look.draw(152 * unit, 300 + tick / 2, tick, 152 << 16) - 76 * unit) <= 1);
        assert(look.draw(152 * unit, 335, tick, 152 << 16) == 152 * unit);
        assert(look.draw(512 * unit, 600, tick, step) == 512 * unit);
        assert(look.draw(0, 45, tick, step) == 0);
    }
}

static void testMousePreview()
{
    for (int sign : {-1, 1})
    {
        // PowerSlave integrates 11 angle units per 120 Hz control poll
        // at a full run. Two 240 Hz pictures should each turn by 5.5.
        // Crossing angle zero or picking up a mouse delta between polls
        // must not lose a step or count the mouse twice.
        int32_t const turn = sign * (11 << 16);
        int32_t const stick = -sign * (3 << 16);
        int32_t const motion = NNB_MouseFixed(sign * 120, 32);
        nnb_pollaim_t poll{turn, stick, true};
        int32_t prior = 0;
        for (int sample = 1; sample <= 4; ++sample)
        {
            for (int ratio : {0, 32768})
            {
                int32_t az = sample * turn + (sample > 1 ? motion : 0);
                int32_t el = (92 << 16) + sample * stick;
                bool const pending = sample == 1 && ratio == 32768;
                poll.draw(ratio, pending ? motion : 0, az, el);
                int32_t const expected = sample == 1 && !ratio ? 0 : turn / 2;
                assert(NNB_AimDifference(az, prior) == expected + (pending ? motion : 0));
                assert(el == (92 << 16) + (sample - 1) * stick + (ratio ? stick / 2 : 0));
                prior = az;
            }
        }
        poll = {};
        int32_t az = 9, el = 12;
        poll.draw(0, motion, az, el);
        assert(az == 9 && el == 12);

        int32_t x = sign * 2, y = -sign * 6;
        NNB_FilterMouse(x, y, 2, 3);
        assert(!x && y == -sign * 4);
        x = sign * 611;
        y = -sign * 105;
        NNB_FilterMouse(x, y, 5, 2);
        assert(x == sign * 606 && y == -sign * 50);

        // The last tick partly turned by key, partly by mouse. Include a
        // half-circle crossing and a sample larger than a turn. In the next
        // picture every count is visible, even with no free input rows.
        for (int count : {0, 100, 32767, 65536, 131071})
        {
            nnb_drawaim_t view{};
            int32_t const key = sign * (54 << 16);
            int32_t const mouse = NNB_MouseFixed(sign * count, 32);
            int32_t const tilt = NNB_MouseFixed(-sign * 701, 64);
            int32_t const queued = NNB_MouseFixed(sign * 6000, 32);
            int32_t const pitch = -sign * 90111;
            view.fromYaw = 1957 << 16;
            view.toYaw = (view.fromYaw + key + mouse) & 0x7ffffff;
            view.fromPitch = 100 << 16;
            view.toPitch = view.fromPitch + tilt + 11713;
            for (int ratio : {0, 1, 25936, 65535, 65536})
            {
                int32_t yaw = view.fromYaw + NNB_AimFraction(NNB_AimDifference(view.toYaw, view.fromYaw), ratio);
                int32_t horiz = view.fromPitch + NNB_AimFraction(view.toPitch - view.fromPitch, ratio);
                NNB_PreviewMouse(view, ratio, mouse, tilt, queued, pitch, yaw, horiz);
                assert(!NNB_AimDifference(yaw, view.fromYaw + NNB_AimFraction(key, ratio) + mouse + queued));
                assert(horiz == view.fromPitch + NNB_AimFraction(11713, ratio) + tilt + pitch);
            }
        }
    }

    // The preview at the lead limit must match every frame as the same
    // four pending ticks are subsequently consumed, including remainders.
    nnb_tickmouse_t mouse;
    int32_t x = -8713, y = 131, heading = 0, horizon = 0;
    for (int i = 0; i < 4; ++i)
    {
        mouse.sample(x, y, 4 * i, 16, 4);
        nnb_drawaim_t view{};
        view.fromYaw = heading;
        view.fromPitch = horizon;
        view.toYaw = heading += NNB_MouseFixed(x, 32);
        view.toPitch = horizon += NNB_MouseFixed(y, 64);
        int32_t yaw = view.fromYaw + NNB_MouseFixed(x, 32) / 2;
        int32_t pitch = view.fromPitch + NNB_MouseFixed(y, 64) / 2;
        NNB_PreviewMouse(view, 32768, NNB_MouseFixed(mouse.lastX, 32), NNB_MouseFixed(mouse.lastY, 64),
                         NNB_MouseFixed(mouse.x, 32), NNB_MouseFixed(mouse.y, 64), yaw, pitch);
        assert(yaw == NNB_MouseFixed(-8713, 32) && pitch == NNB_MouseFixed(131, 64));
        x = y = 0;
    }
}

static void testCircleTurn()
{
    // A 250 Hz mouse can alternate between zero, one or several reports
    // per frame. A steady sweep should look steady even at low speed.
    for (int sign : {-1, 1})
    for (int rate : {113, 600, 1060})
    for (int fps : {60, 120, 144, 240})
    {
        nnb_mouseturn_t polled, peeked;
        int32_t yaw = 0, pending = 0, last = 0, lastShown = 0;
        double rough = 0., smooth = 0.;
        for (int frame = 0; frame <= fps * 2; ++frame)
        {
            double const now = frame * 1000. / fps;
            int const reports = frame * 250 / fps;
            int const counts = reports * rate / 250;
            int const delta = sign * NNB_MouseFixed(20 * counts, 32) - yaw;
            yaw += delta;
            polled.add(delta);
            pending += delta;
            if (frame % 4 == 0)
            {
                peeked.add(pending);
                pending = 0;
            }
            auto underwater = peeked;
            int32_t shown = yaw, other = yaw, scaled = yaw - (yaw >> 3);
            polled.draw(now, shown);
            peeked.draw(now, other, pending);
            underwater.draw(now, scaled, pending, .875);
            assert(shown == other);
            int32_t const lag = NNB_AimDifference(yaw, shown);
            assert(abs(NNB_AimDifference(yaw - (yaw >> 3), scaled) - (lag - (lag >> 3))) <= 1);
            assert(sign * NNB_AimDifference(shown, lastShown) >= 0);
            assert(sign * NNB_AimDifference(yaw, shown) >= 0);
            assert(sign * NNB_AimDifference(yaw, shown) <= (4 << 16));
            if (!last)
                assert(!NNB_AimDifference(yaw, shown));
            if (frame > fps / 4)
            {
                double const ideal = sign * NNB_MouseFixed(rate * 20, 32) / double(fps);
                rough += std::fabs(NNB_AimDifference(yaw, last) - ideal);
                smooth += std::fabs(NNB_AimDifference(shown, lastShown) - ideal);
            }
            last = yaw;
            lastShown = shown;
        }
        assert(smooth < rough / 2);
        auto reverse = polled, flick = polled, stalled = polled;
        int32_t caughtUp = yaw + sign * 23271;
        stalled.add(caughtUp - yaw);
        stalled.draw(2120., caughtUp);
        assert(!NNB_AimDifference(yaw + sign * 23271, caughtUp));
        int32_t shot = yaw + sign * (160 << 16);
        flick.add(shot - yaw);
        flick.draw(2008., shot);
        assert(!NNB_AimDifference(yaw + sign * (160 << 16), shot));
        int32_t shown = yaw;
        polled.draw(2020., shown);
        assert(!NNB_AimDifference(yaw, shown));
        reverse.add(-sign * 65536);
        yaw -= sign * 65536;
        shown = yaw;
        reverse.draw(2008., shown);
        assert(!NNB_AimDifference(yaw, shown));
    }
}

// Compare the middle frame of each triple with the line through its
// neighbours. The movement underneath the turn is continuously interpolated,
// even when the mouse only delivers a report every two to four pictures.
static void testBatchedMouseTurns()
{
    for (int sign : {-1, 1})
    for (int fps : {60, 75, 90, 120, 144, 165, 240})
    for (int hz : {60, 125, 250, 1000})
    for (bool vary : {false, true})
    {
        nnb_mouseturn_t mouse{};
        int32_t input = -sign * (12 << 16), shown = input, lastStep = 0;
        double const nominal = NNB_MouseFixed(20 * 1350, 32) / double(fps);
        double total = 0.;
        int samples = 0;
        for (int i = 1; i <= 3 * fps; ++i)
        {
            double const seconds = (i * hz / fps) / double(hz);
            int const counts = int(1350. * seconds + (vary ? 50. * std::sin(9. * seconds) : 0.));
            int32_t const yaw = sign * (NNB_MouseFixed(20 * counts, 32) - (12 << 16));
            mouse.add(yaw - input);
            input = yaw;
            int32_t next = input;
            mouse.draw(i * 1000. / fps, next);
            int32_t const step = sign * NNB_AimDifference(next, shown);
            int32_t const held = sign * NNB_AimDifference(input, next);
            assert(step >= 0 && held >= 0 && held <= (32 << 16));
            if (i > fps / 2)
            {
                double const error = .5 * (step - lastStep) / nominal;
                total += error * error;
                ++samples;
            }
            shown = next;
            lastStep = step;
        }
        assert(total < samples * .07 * .07);

        // A wider buffer must never absorb a flick or move the endpoint.
        auto flick = mouse;
        int32_t end = input + sign * (160 << 16);
        flick.add(end - input);
        flick.draw(3005., end);
        assert(!NNB_AimDifference(input + sign * (160 << 16), end));
        end = input;
        mouse.draw(3050., end);
        assert(!NNB_AimDifference(input, end));
    }
}

static void testSmoothedReports()
{
    // At 60 reports/s with cl_mousesmooth, half the motion arrives
    // steadily from the previous poll and half arrives in one picture.
    // At 120 FPS that makes the incoming steps alternate 1:3. At 240
    // FPS the larger step is five times the size of the smaller ones.
    for (int sign : {-1, 1})
    for (int period : {2, 3, 4})
    {
        nnb_mouseturn_t mouse;
        int32_t const advance = sign * (14 << 16);
        int32_t input = 0, lastShown = 0;
        double error = 0.;
        for (int i = 1; i <= 180 * period; ++i)
        {
            int32_t const delta = advance / (2 * period) + (i % period == 0 ? advance / 2 : 0);
            mouse.add(delta);
            input += delta;
            int32_t shown = input;
            mouse.draw(i * 1000. / (60 * period), shown);
            if (i > 60 * period)
            {
                double const speed = double(NNB_AimDifference(shown, lastShown)) * period / advance;
                assert(speed > 0.);
                error += std::fabs(speed - 1.);
            }
            lastShown = shown;
        }
        assert(error < .05 * 120 * period);
    }
}

static void testMouseTilt()
{
    for (bool invert : {false, true})
    for (int sign : {-1, 1})
    {
        int32_t const unit = 1 << 16;
        int32_t const direction = invert ? -sign : sign;
        nnb_tickmouse_t mouse;
        int32_t previous = 0, pending = 0;
        int clock = 0;
        // A 60 Hz device on a 240 Hz display. Peek and poll alternate,
        // with no new counts in the other three frames of each group.
        for (int i = 1; i <= 192; ++i)
        {
            if (i % 4 == 0)
                pending += sign * 64;
            if (i % 8 == 0)
            {
                int32_t x = 0, y = pending;
                mouse.sample(x, y, clock, clock+4, 4);
                pending = 0;
                clock += 4;
            }
            int32_t const target = direction * (i / 4) * unit;
            int32_t pitch = target;
            mouse.tilt.drawPitch(i * 1000. / 240., pitch, -50 * unit, 50 * unit, NNB_MouseFixed(pending, 64), invert);
            assert(direction * (target - pitch) >= 0);
            if (i > 120)
                assert(direction * (pitch - previous) > 0);
            previous = pitch;
        }
        assert(mouse.tilt.remaining > 0.);
        int32_t pitch = direction * 50 * unit;
        mouse.tilt.add(sign * 8 * unit);
        mouse.tilt.drawPitch(810., pitch, -50 * unit, 50 * unit, 0, invert);
        assert(pitch == direction * 50 * unit && !mouse.tilt.remaining);
        pitch -= direction * unit;
        mouse.tilt.add(-sign * unit);
        mouse.tilt.drawPitch(815., pitch, -50 * unit, 50 * unit, 0, invert);
        assert(pitch == direction * 49 * unit);
    }
}

// A steady hand can move a single count every five or more pictures.
// Check the angle on the pictures in between, not just the total turn.
static void testSparseMouseTurns()
{
    for (int sign : {-1, 1})
    for (int rate : {10, 15, 20, 28, 36, 57, 113})
    for (int hz : {125, 250, 1000})
    for (int fps : {60, 120, 144, 240})
    {
        nnb_mouseturn_t mouse{};
        int32_t const start = -sign * (12 << 16); // cross the angle wrap
        int32_t previous = start, input = start;
        double const ideal = NNB_MouseFixed(20 * rate, 32) / double(fps);
        double error = 0.;
        for (int i = 0; i <= 3 * fps; ++i)
        {
            int const reports = i * hz / fps;
            int const counts = reports * rate / hz;
            int32_t const yaw = start + sign * NNB_MouseFixed(20 * counts, 32);
            mouse.add(yaw - input);
            int32_t drawn = yaw;
            mouse.draw(i * 1000. / fps, drawn);
            if (input == start)
                assert(!NNB_AimDifference(yaw, drawn));
            int32_t const step = sign * NNB_AimDifference(drawn, previous);
            assert(step >= 0 && sign * NNB_AimDifference(yaw, drawn) >= 0);
            if (i > fps)
            {
                assert(step > 0);
                error += std::fabs(step - ideal);
            }
            input = yaw;
            previous = drawn;
        }
        assert(error < 2 * fps * ideal * .15);
        // A stop between reports must finish at the exact input angle.
        for (int i = 1; i <= 7; ++i)
        {
            int32_t drawn = input;
            mouse.draw(3000. + 16 * i, drawn);
            assert(sign * NNB_AimDifference(drawn, previous) >= 0);
            assert(sign * NNB_AimDifference(input, drawn) >= 0);
            previous = drawn;
        }
        assert(!NNB_AimDifference(input, previous));
    }

    // Slow down and speed up without ever stopping. The next count
    // can take longer than either of the preceding two intervals.
    for (int fps : {60, 120, 144, 240})
    for (int hz : {125, 250, 1000})
    for (int rate : {20, 28, 40, 57})
    {
        nnb_mouseturn_t turn{};
        int32_t input = 0, previous = 0;
        for (int i = 0; i <= 6 * fps; ++i)
        {
            double const t = (i * hz / fps) / double(hz);
            int const counts = int(rate * t + 2. * std::sin(5. * t));  // rate +/- 10 counts/s
            int32_t const yaw = NNB_MouseFixed(20 * counts, 32);
            turn.add(yaw - input);
            int32_t drawn = yaw;
            turn.draw(i * 1000. / fps, drawn);
            assert(NNB_AimDifference(yaw, drawn) >= 0);
            if (i >= fps)
                assert(NNB_AimDifference(drawn, previous) > 0);
            input = yaw;
            previous = drawn;
        }
    }

    // At 57 counts/s the occasional empty 60 Hz report still falls
    // inside a steady sweep. Shift the device clock relative to vsync.
    {
        nnb_mouseturn_t turn;
        int32_t input = 0, previous = 0;
        for (int i = 0; i <= 3 * 165; ++i)
        {
            int const reports = (i * 60 + 66) / 165;  // 0.4 report ahead
            int32_t const yaw = NNB_MouseFixed(20 * (reports * 57 / 60), 32);
            turn.add(yaw - input);
            input = yaw;
            int32_t shown = input;
            turn.draw(i * 1000. / 165., shown);
            assert(shown <= input && (i <= 165 || shown > previous));
            previous = shown;
        }
    }

    // At 60 Hz a missed refresh can deliver two reports with the same
    // display timestamp. Keep turning through the following empty frames.
    nnb_mouseturn_t mouse{};
    int32_t const count = NNB_MouseFixed(20, 32);
    int32_t input = 0, previous = 0;
    auto frame = [&](double t, int32_t amount) {
        input += amount;
        mouse.add(amount);
        int32_t drawn = input;
        mouse.draw(t, drawn);
        assert(drawn >= previous && drawn <= input);
        int32_t const step = drawn - previous;
        previous = drawn;
        return step;
    };
    for (int i = 0; i <= 60; ++i)
        frame(i * 1000. / 60., i % 2 ? 0 : count);
    frame(1042., count);
    frame(1042., count);
    int32_t const afterLateFrame = frame(1050., 0);
    int32_t const beforeNextReport = frame(1066., 0);
    assert(afterLateFrame > 0 && beforeNextReport > 0);
    frame(1083., count);
    frame(1200., count);
    assert(previous == input); // fresh start after a long frame
    frame(1208., 160 << 16);
    assert(previous == input); // flick on the very next report

    // One count every four frames, followed by a missed refresh and
    // a short frame. A long picture must not spend the entire tail.
    mouse = {};
    previous = input = 0;
    for (int i = 0; i <= 80; ++i)
        frame(7. * i, i % 4 ? 0 : count);
    for (int ms : {7, 14, 21, 35, 37, 41})
    {
        int const step = frame(560. + ms, 0);
        assert(step > 0);
    }
    frame(602., 0); // 1.5 * 28 ms after the final count
    assert(previous == input);
}

static void testBrowserClock()
{
    constexpr uint64_t rate = 1200000;
    for (int hz : {60, 120, 144, 240})
    {
        nnb_browserclock_t browser;
        uint64_t last = rate;
        nnb_clockslew_t slew;
        slew.start(40000, rate);
        int64_t paid = 0;
        for (int i = 1; i <= hz; ++i)
        {
            double const ms = 1000. + i * 1000. / hz;
            uint64_t const expected = rate + i * rate / hz;
            // Alternating cheap and expensive polls within each picture.
            uint64_t const now = expected + rate / hz / (i % 2 ? 10 : 2);
            uint64_t const sample = browser.sample(now, last, rate, ms);
            assert(sample + 1 >= expected && sample <= expected + 1);
            assert(browser.sample(now + 500, sample, rate, ms) == sample);
            paid += slew.advance(sample - last);
            last = sample;
        }
        assert(last == 2 * rate && paid == 40000);
    }

    nnb_browserclock_t browser;
    // Missing or hidden page, clock mismatch, missed refreshes, and a
    // return from the timeout partway through the next animation frame.
    assert(browser.sample(rate, 0, rate, 0) == rate);
    assert(browser.sample(rate, 0, rate, 1001.) == rate);
    assert(browser.sample(rate, 0, rate, 975.) == rate);
    assert(browser.sample(rate, rate - 100, rate, 995.) == rate - 100);
    assert(browser.sample(rate * 2, rate, rate, 1995.) == rate * 2 - 6000);
    assert(browser.sample(rate, rate + 1, rate, 995.) == rate);

    // A normal frame followed by a callback delivered 21 ms late. More
    // input polls on that picture must not advance the interpolation.
    uint64_t const ms = rate / 1000;
    assert(browser.sample(rate, rate - 16 * ms, rate, 1000.) == rate);
    uint64_t const late = rate + 16 * ms;
    assert(browser.sample(late + 21 * ms, rate, rate, 1016.) == late);
    assert(browser.sample(late + 31 * ms, late, rate, 1016.) == late);
    uint64_t const timeout = late + 46 * ms;
    assert(browser.sample(timeout, late, rate, 1016.) == late);
    assert(browser.sample(timeout + ms, late, rate, 1016.) == late + ms);
    assert(browser.sample(timeout + 2 * ms, late + ms, rate, 1048.) == late + 32 * ms);
    assert(browser.sample(timeout + 3 * ms, late + 32 * ms, rate, 0.) == timeout + 3 * ms);

    // At 30 Hz the browser can deliver every callback 14 ms after
    // the compositor stamp. A timeout between frames must keep time
    // moving without consuming any part of the next frame.
    uint64_t last = 0;
    for (int i = 0; i < 60; ++i)
    {
        uint64_t const frame = 2 * rate + i * (rate / 30), delivery = frame + 14 * ms;
        double const stamp = frame * 1000. / rate;
        auto const current = browser.sample(delivery, last, rate, stamp);
        assert(current + 1 >= frame && current <= frame + 1);
        last = browser.sample(delivery + 29 * ms, current, rate, stamp);
        assert(last > current && last < frame + rate / 30);
    }
    assert(browser.sample(5 * rate, last, rate, 3967.) == 5 * rate);
    // Both callbacks are late on resume. The first is stale, but the
    // second timestamp has advanced and can be used again.
    assert(browser.sample(5 * rate + 28 * ms, 5 * rate, rate, 5000.) == 5 * rate + 28 * ms);
    assert(browser.sample(5 * rate + 61 * ms, 5 * rate + 28 * ms, rate, 5033.) == 5 * rate + 33 * ms);
}

static void testClockSlew()
{
    constexpr int64_t rate = 1200000; // 120 Hz engine timer, 10000 units per tick
    // A real base Fury frame lasted 87.45 ms. A five-tick lead correction
    // instantly added 166.67 ms to it, then the view replayed 52.73 degrees.
    nnb_clockslew_t slew;
    slew.start(-20 * 10000, rate);
    assert(slew.applied == 0);
    assert(slew.advance(104940) == -20988);
    assert(slew.advance(rate) == -179012);
    assert(!slew.change);
    // A one-tick correction is gradual. Thousands of sub-microsecond
    // polls must pay exactly the same total amount as a single late frame.
    for (int sign : {-1, 1})
    {
        slew.start(sign * 40000, rate);
        assert(slew.advance(rate / 4) == sign * 13333);
        int64_t total = 0;
        for (int i = 0; i < 300000; ++i)
        {
            int64_t const taken = slew.advance(1);
            assert(taken == 0 || taken == sign);
            total += taken;
        }
        assert(total == sign * 13333);
        assert(slew.advance(rate / 4) == sign * 13334);
        assert(!slew.change && slew.advance(rate) == 0);

        // Very stale reports can contribute at most 200 ms. The next
        // report can then reflect recovery instead of an old outage.
        slew.start(sign * 127 * 40000, rate);
        total = 0;
        for (int i = 0; i < 200; ++i)
        {
            int64_t const taken = slew.advance(rate / 100);
            assert(taken <= rate / 800 && taken >= -rate / 500);
            total += taken;
        }
        assert(total == sign * rate / 5 && !slew.change);
    }
}

static void testFrameInput()
{
    // Recorded while turning in Ion Fury. At the early check the camera
    // was 0.60 ticks into the turn. After preparing the picture it was at
    // 2.14. Drawing with a clamped ratio of one held 12 degrees back.
    ClockTicks previous(2452);
    ClockTicks picture(2454, 26004);
    int predicted = 0;
    auto publish = [&] {
        int const count = NNB_InputBatch((int32_t)(picture - previous), 4, 4, 120).rows;
        predicted += count;
        previous += count * 4;
    };
    assert(!NNB_RefreshViewInput(picture, previous, 4, publish));
    picture = ClockTicks(2460, 36477);
    assert(NNB_RefreshViewInput(picture, previous, 4, publish));
    assert(predicted == 2 && (picture - previous).toScale16() / 4 == 9119);
    picture = ClockTicks(2461, 20421);
    assert(!NNB_RefreshViewInput(picture, previous, 4, publish));
    assert(predicted == 2);

    // Recorded in Blood after a delayed frame. The two clocks compare
    // equal even though the next input is still 18002/65536 ticks away.
    // Keep the entire turn until its row, then consume it once.
    ClockTicks const now(1957, 144), next(1957, 18146);
    assert(now == next && (int32_t)(now - next) == -1);
    GINPUT local{};
    local.q16turn = 1691648;
    ClockTicks deadline = next;
    int rows = 0;
    for (auto const &sample : {now, next, next + 1})
    {
        int const due = NNB_InputBatch((int32_t)(sample - deadline), 0, 4, 120).rows;
        if (sample.toScale16() < next.toScale16())
            assert(!due && local.q16turn == 1691648);
        if (due)
        {
            assert(due == 1 && sample.toScale16() == next.toScale16());
            auto const sent = ctrlNetworkSample(local, due);
            assert(sent.q16turn == 1691648);
            deadline += 4;
            ++rows;
        }
    }
    assert(rows == 1 && local.q16turn == 0);

    // The same clocks on a relative mouse path: only one of the next
    // two ticks is due. Truncating each absolute time defers half a turn.
    for (int sign : {-1, 1})
    {
        nnb_tickmouse_t mouse;
        int32_t dx = sign * 118, dy = -sign * 93;
        mouse.sample(dx, dy, next - 8, now, 4);
        assert(dx == sign * 118 && dy == -sign * 93 && !mouse.x && !mouse.y);
    }

    // PowerSlave integrates velocity at 120 Hz. Four 30 Hz inputs
    // in the same picture still need four distinct points on the turn.
    nnb_velocityhistory_t velocities;
    int32_t x = 0, y = 0;
    uint32_t const first = UINT32_MAX - 16;
    for (int i = 0; i < 36; ++i)
        velocities.add(first + i, -100 - i, 50 + 2 * i);
    assert(!velocities.read(first + 3, x, y) && !x && !y);
    for (int i = 4; i < 36; i += 4)
    {
        assert(velocities.read(first + i, x, y));
        assert(x == -100 - i && y == 50 + 2 * i);
    }
    // At poll 35 even the last due input belongs to poll 32. The next
    // row must advance four polls, not one.
    assert(x == -132 && y == 114);
    velocities.add(first + 36, -136, 122);
    assert(velocities.read(first + 36, x, y) && x == -136 && y == 122);
    velocities.add(41, 12, 14);
    assert(!velocities.read(first + 32, x, y));
    assert(velocities.read(41, x, y) && x == 12 && y == 14);

    // A suspension three polls into a turn used to integrate seven
    // polls by the next deadline (13.54 degrees instead of 7.74).
    for (uint32_t completed = 0; completed < 4; ++completed)
    {
        nnb_velocityhistory_t history;
        uint32_t const deadline = 1; // wrap between polls
        assert(history.pollsUntil(deadline, 4) == 4);
        history.add(deadline - 4 + completed, 0, 0);
        assert(completed + history.pollsUntil(deadline, 4) == 4);
        history.add(deadline, 0, 0);
        assert(history.pollsUntil(deadline, 4) == 4);
        assert(history.pollsUntil(deadline - 1, 4) == 4);
    }

    // At 30 Hz, six inputs were outstanding after a slow Fury picture.
    // Spending the frame budget on the first world tick left five rows
    // to be mistaken for a correction. SW has 40 Hz input on the same
    // 120 Hz clock. The batch also needs to survive clock wrap.
    for (uint32_t next : { 1132u, UINT32_MAX - 9 })
    {
        assert(!NNB_InputBatch(next - 1, next, 4, 120).rows);
        assert(NNB_InputBatch(next, next, 4, 120).rows == 1);
        assert(NNB_InputBatch(next + 21, next, 4, 120).rows == 6);
        assert(NNB_InputBatch(next + 6, next, 3, 120).rows == 3);
        for (int step : {3, 4})
        {
            auto const limit = NNB_InputBatch(next + 30, next, step, 120);
            assert(limit.rows == 1 + 30 / step && !limit.restart);
            auto const resume = NNB_InputBatch(next + 31, next, step, 120);
            assert(resume.rows == 1 && resume.restart);
        }
    }

    for (int sign : {-1, 1})
    {
        // SW published the full change from 7475540 to 17368650 on
        // the first tick of three. Repeat across the angle wrap, too.
        for (int start : { 7475540, 0x7ffffff - 7475540 })
        {
            int angle = start;
            int const end = (start + sign * (17368650 - 7475540)) & 0x7ffffff;
            for (int rows = 3; rows; --rows)
            {
                int const next = NNB_NextInputAngle(angle, end, rows);
                int const delta = sign * NNB_AimDifference(next, angle);
                assert(delta >= 3297703 && delta <= 3297704);
                angle = next;
            }
            assert(angle == end);
        }

        for (int count : {1, 32767, 32768, 65536, 131071})
            for (int divisor : {32, 64, 128})
                assert(NNB_MouseFixed(sign * count, divisor) == sign * count * (65536 / divisor));
        // SW's 120 Hz clock runs three tics per game tick. A 180 ms
        // interruption used to cap a 270-count burst at one tick's turn.
        int32_t const burst = NNB_MouseFixed(sign * 5400, 32);
        auto turn = [](int velocity) { return NNB_ScaleInput(velocity, 12 * 5 * 3, 4 * 32); };
        assert(turn(burst) == 9 * turn(burst / 9));
        assert(sign * turn(burst) > turn(100 << 16));
        assert(turn(NNB_MouseFixed(sign * 131071, 32)) == sign * 131071 * 2880);
        assert(NNB_ScaleInput(sign * 65534, 24 * 65536, 32767) == sign * 48 * 65536);

        // PowerSlave can collect eleven 120 Hz turns before the three
        // 30 Hz inputs due after a long frame. The camera must see them
        // all, including the signed remainder, as each input is sent.
        int32_t const angle = sign * (11 * (11 << 16) + 1);
        int32_t pending = angle, sent = 0;
        for (int due = 3; due; --due)
        {
            int32_t const share = NNB_TakeInputShare(pending, due);
            assert(abs(share - angle / 3) <= 1);
            sent += share;
            assert(sent + pending == angle);
        }
        assert(!pending);
    }

    // A held turn on a SW client spanned an 84 ms frame followed by a
    // 3 ms frame. The first draw must take the delayed part immediately.
    nnb_liveinputclock_t live;
    assert(!live.refreshDue(100) && live.sample(100) == 0.);
    assert(live.sample(107) == 7. && !live.refreshDue(108));
    assert(live.refreshDue(184) && live.sample(184) == 77.);
    assert(!live.refreshDue(184.5) && live.sample(187) == 3.);
    assert(live.sample(0) == 0. && live.sample(5) == 5.);
    assert(live.sample(105, 25) == 100. && live.sample(5105, 25) == 25.);
    assert(live.sample(5108, 25) == 3.);
    live.observeTurn(true, false);
    assert(live.takeHeldTurn() && !live.takeHeldTurn());
    live.observeTurn(true, true);
    live.observeTurn(true, false);
    assert(!live.takeHeldTurn()); // the earlier mouse delta is still due
    live.observeTurn(true, false);
    live.observeTurn(false, false);
    assert(!live.takeHeldTurn()); // released

    // Resuming after three quarters of an interval previously added
    // an entire turn to the amount already visible in the camera.
    live = {};
    assert(live.sampleClient(0, 0, 3, 120) == 0.);
    assert(live.sampleClient(18.75, 9 * 16384, 3, 120) == 18.75);
    assert(live.sampleClient(369, 0, 3, 120) == 6.25);
    assert(live.sampleClient(387.75, 9 * 16384, 3, 120) == 18.75);
    // Three more ticks became due during the device poll.
    assert(live.sampleClient(1045, 9 * 65536, 3, 120) == 81.25);
    live = {};
    assert(live.sampleClient(0, 0, 4, 120) == 0.);
    assert(live.sampleClient(25, -65536, 4, 120) == 25.);
    assert(live.sampleClient(325, 35 * 65536, 4, 120) == 1000. / 120.);

    // Recorded SW polls. 91.2% of the turn was already visible before
    // the interruption, and the next poll finished 5.1% past its deadline.
    // The old fixed 25 ms restart changed a 6.7 degree step to 12.49.
    live = {};
    assert(live.sampleClient(228563310.133, 179299, 3, 120) == 0.);
    double const elapsed = live.sampleClient(228563902.207, 10027, 3, 120);
    assert(elapsed > 3.47 && elapsed < 3.48);
    int32_t const from = 47738313, before = 50016565;
    int32_t const resumed = before + int32_t(2580480 * (elapsed / 25.));
    int32_t const packet = NNB_NextInputAngle(from, resumed, 1, 10027, 3);
    double const degrees = (packet - from) * 180. / (1024 << 16);
    assert(degrees > 6.7 && degrees < 6.8);

    // At 30 Hz a 91.67 ms frame followed by an 8.33 ms frame covers
    // 2.75 and 0.25 ticks of steering. Each of the three rows must turn
    // by the same angle. The view always includes the full amount.
    for (int sign : {-1, 1})
    {
        int32_t const tick = sign * 46 * 65536;
        GINPUT pending{};
        auto const elapsed = ClockTicks(107, 16384) - ClockTicks(100, 16384);
        auto const due = NNB_InputBatch((int32_t)elapsed, 0, 4, 120);
        assert(due.rows == 2 && !due.restart);
        int32_t const total = tick * 11 / 4;
        int32_t const liveTurn = due.remainder(total, elapsed.toScale16(), 4);
        pending.q16turn = total - liveTurn;
        int32_t const first = ctrlNetworkSample(pending, 2).q16turn;
        int32_t const second = ctrlNetworkSample(pending, 1).q16turn;
        assert(first == tick && second == tick && first + second + liveTurn == total);
        pending.q16turn = liveTurn + tick / 4;
        assert(ctrlNetworkSample(pending, 1).q16turn == tick);
        auto const single = NNB_InputBatch(4, 4, 4, 120);
        assert(single.remainder(tick, 0, 4) == 0);
        assert(single.remainder(9 * tick / 8, 32768, 4) == tick / 8);
        assert(!NNB_InputBatch(44, 0, 4, 120).remainder(tick, 44 << 16, 4));
        assert(!NNB_InputBatch(0, 1, 4, 120).remainder(tick, -1, 4));

        // SW sends absolute angles including across angle zero. A 40 Hz
        // client sampled at 4.75 ticks must publish four equal turns.
        int32_t const velocity = sign * 40 * 65536;
        uint32_t const mask = (2048u << 16) - 1;
        int32_t const begin = (-sign * 60 * 65536) & mask;
        int32_t const goal = (begin + velocity * 19 / 4) & mask;
        int32_t previous = begin;
        for (int rows = 4; rows; --rows)
        {
            int64_t const overdue = (rows - 1) * (3 << 16) + (9 << 14);
            int32_t const next = NNB_NextInputAngle(previous, goal, rows, overdue, 3);
            assert(NNB_AimDifference(next, previous) == velocity);
            previous = next;
        }
        assert(NNB_AimDifference(goal, previous) == velocity * 3 / 4);
        assert(NNB_NextInputAngle(previous, goal, 1) == goal);

        // A poll crossed a deadline after the batch was fixed at four
        // rows. The live view had reached 5.0 ticks. Previously the
        // client charged 1.25 turns per row and then sent a stationary
        // step. Even if the predicted body reverts, use local endpoints.
        nnb_packetheading_t packet;
        int32_t const end = (begin + velocity * 5) & mask;
        packet.observe(begin, goal);
        packet.observe(goal, end);
        for (int rows = 4; rows; --rows)
        {
            assert((uint32_t)packet.from == ((begin + (4 - rows) * velocity) & mask));
            int32_t const start = packet.from;
            int32_t const out = packet.take(rows, rows * (3 << 16), 3);
            assert(NNB_AimDifference(out, start) == velocity);
            packet.observe(end, end);
        }
        assert(packet.take(1, 0, 3) == end);
        packet.observe(begin, goal); // a scripted turn reset the camera
        assert(packet.from == begin && packet.take(1, 0, 3) == goal);
    }

    for (int count = 1; count <= 16; ++count)
    {
        nnb_tickmouse_t mouse;
        int32_t dx = 501, dy = -400;
        uint32_t clock = UINT32_MAX - 5;
        int totalX = 0, totalY = 0;
        for (int i = 0; i < count; ++i)
        {
            mouse.sample(dx, dy, clock + 4*i, clock + 4*count, 4);
            assert(dx >= 501/count && dx <= 501/count+1);
            assert(dy <= -400/count && dy >= -400/count-1);
            totalX += dx;
            totalY += dy;
            dx = dy = 0;
        }
        assert(totalX == 501 && totalY == -400 && !mouse.x && !mouse.y);
        dx = 31;
        mouse.sample(dx, dy, 0, 8, 4);
        assert(dx == 15);
        dx = -5;
        mouse.sample(dx, dy, 4, 8, 4);
        assert(dx == 11);
        mouse.sample(dx, dy, 8, 24, 4);
        dx = 0;
        mouse.sample(dx, dy, 100, 104, 4);
        assert(dx == 9 && !dy);
        // A 430 ms interruption after half the sample has been sent.
        // Resetting the input clock must preserve the other 5.81 degrees.
        dx = 2115;
        mouse.sample(dx, dy, 1200, 1208, 4);
        assert(dx == 1057);
        dx = 12574;
        mouse.sample(dx, dy, 1268, 1272, 4);
        assert(dx == 12574 + 1058);
        mouse.sample(dx, dy, 1272, 1280, 4);
        dx = 0;
        mouse.sample(dx, dy, 0, 4, 4);
        assert(!dx && !dy);
        assert(!mouse.turn.taken && !mouse.turn.remaining);

        GINPUT pending{};
        pending.q16turn = -381233;
        pending.q16mlook = 227001;
        pending.forward = 2048;
        pending.strafe = -1024;
        pending.buttonFlags.shoot = pending.syncFlags.run = 1;
        pending.keyFlags.nextWeapon = pending.keyFlags.action = 1;
        pending.newWeapon = 5;
        pending.useFlags.useMedKit = 1;
        int32_t turn = 0, look = 0;
        for (int i = 0; i < count; ++i)
        {
            GINPUT const row = ctrlNetworkSample(pending, count - i);
            assert(row.forward == 2048 && row.strafe == -1024 && row.buttonFlags.shoot && row.syncFlags.run);
            assert(row.keyFlags.nextWeapon == (i == 0) && row.keyFlags.action == (i == 0));
            assert(row.useFlags.useMedKit == (i == 0) && row.newWeapon == (i == 0 ? 5 : 0));
            turn += row.q16turn;
            look += row.q16mlook;
            assert(turn + pending.q16turn == -381233 && look + pending.q16mlook == 227001);
        }
        assert(turn == -381233 && look == 227001);
        GINPUT const again = ctrlNetworkSample(pending, 1);
        assert(!again.q16turn && !again.q16mlook && !again.keyFlags.word && !again.newWeapon);
    }
}

static void testAimDuringBurst()
{
    // IOD2: the host replaces tick 447 and sends ticks 448 and 449 in
    // the same read. There is no unconfirmed row left until tick 450.
    // Every camera sample must keep the original turn, exactly once.
    int const u = 1 << 16;
    for (int sign : {-1, 1})
    {
        Aim ring[8]{};
        auto read = [&](int t) -> Aim & { return ring[t & 7]; };
        nnb_asyncowed_t owed{};
        nnb_drawaim_t camera{};
        int32_t made = 447, received = 447;
        auto input = [&](Aim raw) {
            Aim &row = read(made);
            if (made >= received)
                row = raw;
            NNB_AsyncOwedMade(&owed, 2, &row, made < received, raw, Aim{});
            ++made;
        };
        auto confirm = [&](Aim server) {
            NNB_AsyncOwedHostRow(&owed, 2, received < made ? &read(received) : nullptr, server,
                                 received + 1 < made ? &read(received + 1) : nullptr, Aim{});
            read(received++) = server;
        };
        double now = 100;
        auto draw = [&](int ratio, int expect) {
            int yaw = 0, pitch = 0;
            for (int t = 447; t < made - 1; ++t)
            {
                yaw += read(t).axis[0];
                pitch += read(t).axis[1];
            }
            auto const &last = read(made - 1);
            int a = yaw + NNB_AimFraction(last.axis[0], ratio);
            int h = pitch + NNB_AimFraction(last.axis[1], ratio);
            NNB_PredictDrawAim(camera, made, now, ratio, yaw, yaw + last.axis[0], pitch, pitch + last.axis[1],
                               a, h, NNB_AsyncAimAt(owed, made, made, received, 8, read, Aim{}));
            assert(a == sign * expect * u && h == -sign * expect * u / 2);
            now += 10;
        };
        auto turn = [=](int n) { return Aim{{sign * n * u, -sign * n * u / 2}}; };
        input(turn(120));
        draw(32768, 60);
        confirm(turn(8));
        confirm(turn(6));
        confirm(turn(4));
        draw(49152, 90); // not yet predicted through the two newest host rows
        input(turn(12));
        input(turn(0));
        draw(32768, 132);
        input(turn(16));
        draw(0, 132);
        draw(32768, 140);
        draw(65536, 148);
        input(turn(0));
        confirm(turn(24));
        draw(32768, 148); // debt moved into the newest prediction row
        confirm(turn(106));
        draw(65536, 148);
        assert(!owed.v[0] && !owed.v[1]);
        // A state load skips a tick in which the host projected a turn.
        // The client had already released the key and had no local input.
        confirm(turn(20));
        NNB_AsyncCatchUp(&owed, 2, made, received, received, 8, read,
                         [](int, Aim in) { assert(!in.axis[0] && !in.axis[1]); }, Aim{});
        draw(65536, 148);
        input(turn(0));
        draw(32768, 148);
        confirm(turn(-20));
        draw(65536, 148);
        assert(!owed.v[0] && !owed.v[1]);
        NNB_AsyncOwedReset(&owed);
        assert(!owed.haveAim);

        // The carried angle plus this tick's turn crosses half a circle.
        // The Build interpolator takes the shortest arc for the combined
        // value. Correcting only by a fraction of the carry goes backwards.
        camera = {};
        int const carried = sign * 1000 * u, fresh = sign * 64 * u;
        nnb_asyncaim_t projected{};
        projected.carried[0] = carried;
        for (int fraction = 0; fraction <= 65536; fraction += 2048)
        {
            int angle = NNB_AimFraction(NNB_AimDifference(carried + fresh, 0), fraction);
            int pitch = 0;
            NNB_PredictDrawAim(camera, 1, now, fraction, 0, carried + fresh, 0, 0, angle, pitch, projected);
            assert(NNB_AimDifference(angle, carried + NNB_AimFraction(fresh, fraction)) == 0);
            now += 1;
        }
    }
}

static void testBloodMovementAim()
{
    // Recorded after a 520 ms presentation stall. The host replaced an
    // earlier turn after the copy had already consumed it. Extending the
    // copy from 585 applied another 80.4 degrees to movement at tick 587.
    for (int sign : {1, -1})
    {
        BloodMovementAim aim;
        int const angle = 95987565;
        int const raw = sign * 2511308;
        int const first = sign * 2488633, next = sign * 32492365;
        for (int i = 585; i < 591; ++i)
            aim.record(i, raw);
        aim.prepare(585, 591, 2 * raw - first - next,
                    [&](int i) { return i == 585 ? first : i == 586 ? next : raw; });
        assert(aim.heading(585, angle) == angle);
        assert(aim.heading(586, angle + first) == angle + raw);
        assert(aim.heading(587, angle + first + next) == angle + 2 * raw);
        // A replay starts at the corrected simulation angle. Include a
        // scripted turn, but apply each user input only once.
        int const script = 128 << 16;
        aim.prepare(586, 591, 0, [&](int i) { return i == 586 ? next : raw; });
        assert(aim.heading(586, angle + 2 * raw - next) == angle + raw);
        assert(aim.heading(587, angle + 2 * raw + script) == angle + 2 * raw + script);
        // A burst of host stand-ins with no turn, including FIFO wrap.
        for (int i = 254; i < 260; ++i)
            aim.record(i, raw);
        aim.prepare(254, 260, 6 * raw, [](int) { return 0; });
        for (int i = 254; i < 260; ++i)
            assert(NNB_AimDifference(aim.heading(i, 0), 0) == (i - 254) * raw);
        assert(aim.heading(260, 42) == 42);
        aim.prepare(254, 254, raw, [](int) { return 0; });
        assert(aim.heading(256, 42) == 42);
    }
}

static void testAimBetweenFrames()
{
    // Duke, tick 595. The host replaced a 64 degree predicted turn with
    // 1.47 degrees between two draws. The old pose must still end at the
    // same angle until the replay consumes the replacement.
    for (int sign : {-1, 1})
    {
        Aim ring[8]{};
        auto read = [&](int t) -> Aim & { return ring[t & 7]; };
        auto turn = [=](int n) { return Aim{{sign * n, -sign * (n / 4)}}; };
        nnb_asyncowed_t owed{};
        nnb_poseaim_t pose{};
        auto capture = [&](int tick, int received) {
            NNB_AsyncCaptureAim(pose, owed, tick, tick, received, 8, read, Aim{});
        };
        // Cross zero in the running unsigned total in both directions.
        owed.sampled[0] = (uint32_t)(-sign * 5000000);
        auto sample = [&](int tick, Aim raw) {
            read(tick) = raw;
            NNB_AsyncOwedMade(&owed, 2, &read(tick), false, raw, Aim{});
        };
        auto const carry = turn(19795424), raw = turn(4091904), server = turn(549052);
        for (int k = 0; k < 2; ++k)
            owed.v[k] = carry.axis[k];
        sample(595, raw);
        capture(596, 595);
        auto const predicted = read(595);
        NNB_AsyncOwedHostRow(&owed, 2, &read(595), server, (Aim *)nullptr, Aim{});
        read(595) = server;
        capture(596, 596);
        for (int k = 0; k < 2; ++k)
        {
            assert(pose.aim.pending[k] == 0);
            assert(pose.aim.carried[k] == carry.axis[k]);
        }
        nnb_drawaim_t camera{};
        for (int fraction = 0; fraction <= 65536; fraction += 2048)
        {
            int yaw = NNB_AimFraction(predicted.axis[0], fraction);
            int pitch = NNB_AimFraction(predicted.axis[1], fraction);
            NNB_PredictDrawAim(camera, 596, 100 + fraction / 2048, fraction, 0, predicted.axis[0],
                               0, predicted.axis[1], yaw, pitch, pose.aim);
            assert(yaw == carry.axis[0] + NNB_AimFraction(raw.axis[0], fraction));
            assert(pitch == carry.axis[1] + NNB_AimFraction(raw.axis[1], fraction));
        }

        // The next predicted tick repays the turn. Until replay starts
        // from the game this payment is already in the preceding pose.
        auto const next = turn(2164992);
        sample(596, next);
        capture(597, 596);
        for (int k = 0; k < 2; ++k)
        {
            assert(pose.aim.pending[k] == server.axis[k] - predicted.axis[k]);
            assert(pose.aim.pending[k] + pose.aim.carried[k] == 0);
        }
        // A correction can coincide with the next walking sample. Compare
        // the endpoint that drives forward movement before and after replay.
        auto const once = (uint32_t)predicted.axis[0] + next.axis[0];
        auto const repaid = (uint32_t)predicted.axis[0] + read(596).axis[0];
        assert(NNB_AimDifference(pose.aim.heading(repaid), once) == 0);
        pose = {};
        capture(597, 596);
        assert(NNB_AimDifference(pose.aim.heading(server.axis[0] + read(596).axis[0]), once) == 0);
        for (int k = 0; k < 2; ++k)
        {
            assert(pose.aim.pending[k] == 0);
            assert(pose.aim.carried[k] == predicted.axis[k] - server.axis[k]);
        }
    }
}

int main()
{
    testResume();
    testMovementDuringLoss();
    testLateMovement();
    testAimDuringBurst();
    testAimBetweenFrames();
    testBloodMovementAim();
    testCameraArc();
    testCameraDoor();
    testCameraEdge();
    testPlayerContact();
    testCameraContact();
    testRunningStop();
    testFlight();
    testFrameInput();
    testBrowserClock();
    testClockSlew();
    testMousePreview();
    testSparseMouseTurns();
    testCircleTurn();
    testBatchedMouseTurns();
    testSmoothedReports();
    testMouseTilt();
    testScriptedLook();

    // Two changes to the same Fury grenade within one 120 ms fade. At the
    // second update the offset is relative to the raw path, not additive.
    nnb_spriteoffset_t effect{};
    int32_t dx = 0, dy = 54, dz = -741;
    assert(NNB_SpriteBlend(effect, 1000, true, dx, dy, dz));
    dx = 0; dy = 51; dz = 3740;
    assert(NNB_SpriteBlend(effect, 1066.6, true, dx, dy, dz));
    assert(dx == 0 && dy == 51 && dz == 3740);
    dx = 0; dy = 25; dz = 1870;
    assert(!NNB_SpriteBlend(effect, 1126.6, true, dx, dy, dz));
    assert(dx == 0 && dy == 25 && dz == 1870);
    assert(!NNB_SpriteBlend(effect, 1187, false, dx, dy, dz));
    assert(dx == 0 && dy == 0 && dz == 0);
    dx = 5000;
    assert(!NNB_SpriteBlend(effect, 1200, true, dx, dy, dz));
    assert(dx == 0);

    // Four Blood world ticks arrived together after a 90 ms gap. The next
    // two 60 Hz pictures must not both show the older position.
    nnb_simclock_t world = NNB_SIMCLOCK_INIT;
    double const tick = 1000.0 / 30;
    assert(NNB_SimClockRatio(&world, tick, 0) == 65536);
    NNB_SimClockTick(&world, tick, 1000);
    for (int i = 0; i < 4; ++i)
        NNB_SimClockTick(&world, tick, 1090);
    assert(world.tickMs <= 1090);
    assert(NNB_SimClockRatio(&world, tick, 1090 + tick * 0.5) >= 32767);
    assert(NNB_SimClockRatio(&world, tick, 1200) == 65536);
    NNB_SimClockTick(&world, tick, 1300);
    assert(NNB_SimClockRatio(&world, tick, 1300) == 0);
    // A single missing Blood packet left the clock 29 ms behind. Both
    // pictures then used the same endpoint for several subsequent ticks.
    NNB_SimClockTick(&world, tick, 1300 + 2 * tick);
    for (int i = 2; i < 10; ++i)
    {
        double const start = 1300 + i * tick;
        int const a = NNB_SimClockRatio(&world, tick, start + tick / 6);
        int const b = NNB_SimClockRatio(&world, tick, start + tick * 2 / 3);
        assert(b - a >= 32767);
        NNB_SimClockTick(&world, tick, start + tick);
    }

    // Keep an unoccupied random start, search past occupied and absent
    // slots across the end of the list, and terminate even on a full map.
    int probes = 0;
    assert(NNB_FindSpawn(6, 8, [](int) { return true; }) == 6);
    assert(NNB_FindSpawn(6, 8, [](int i) { return i == 1; }) == 1);
    assert(NNB_FindSpawn(6, 8, [&](int) { ++probes; return false; }) == 6);
    assert(probes == 8);
    assert(NNB_FindSpawn(0, 0, [&](int) { ++probes; return true; }) == 0 && probes == 8);

    // One expensive write used to delay correction of a known disagreement
    // by up to 30 ticks in Ion Fury. Bring forward one ordinary snapshot.
    for (uint32_t start : { 0u, 6000u, UINT32_MAX-119 })
    {
        nnb_streamwrite_t stream{};
        assert(stream.due(start, 100, 100, 0, 0));
        stream.wrote(start, 100, 0, 897);
        assert(!stream.due(start + 99, 100, 1000, 1, 898));
        assert(!stream.due(start + 120, 100, 1000, 0, 898));
        assert(!stream.due(start + 120, 100, 1000, 1, 896));
        assert(stream.due(start + 120, 100, 1000, 1, 898));
        stream.wrote(start + 120, 1000, 1, 902);
        assert(stream.earlyMs == 880);
        // Further reports cannot bypass the limits or pile up more work.
        assert(!stream.due(start + 1119, 100, 300, 2, 914));
        assert(stream.due(start + 1120, 100, 300, 2, 914));
        stream.wrote(start + 1120, 300, 2, 932);
        assert(stream.earlyMs == 180);
        assert(!stream.due(start + 1599, 100, 300, 3, 934));
        assert(stream.due(start + 1600, 100, 300, 3, 934));
        stream.wrote(start + 1600, 300, 3, 946);
        assert(stream.earlyMs == 0);
        // Three subsequent writes at 120, 1120, 1600 ms. Both the
        // original 1000 ms interval and two 300 ms intervals were paid.
        assert(!stream.due(start + 1700, 100, 300, 3, 946));
        assert(stream.due(start + 1700, 100, 300, 4, 946));
    }

    // Recorded base Fury join under load. A single slow snapshot used to
    // suppress most later snapshots for another 15 seconds.
    double gap = NNB_StreamNextLoadGap(0, 0, 1000, 313.28);
    assert(gap == 1000);
    gap = NNB_StreamNextLoadGap(gap, 1000, 2000, 5.03);
    assert(gap < 200);
    gap = NNB_StreamNextLoadGap(gap, 2000, 3000, 6.24);
    assert(gap < 140);
    // A genuinely slow client still observes the 5% budget, including
    // across wrap of the millisecond clock.
    gap = NNB_StreamNextLoadGap(400, UINT32_MAX-199, 200, 20);
    assert(gap > 399.99 && gap < 400.01);
    assert(NNB_StreamNextLoadGap(100, 1000, 1100, 10) == 120);
    assert(NNB_StreamBudgetGap(15, NNB_STREAM_BUDGET) == 100);
    assert(!NNB_StreamCatchingUp(100, 100));
    assert(!NNB_StreamCatchingUp(100, 103));
    assert(NNB_StreamCatchingUp(100, 104));
    assert(NNB_StreamCatchingUp(100, 120));
    assert(!NNB_StreamCatchingUp(100, 0));
    assert(!NNB_StreamCatchingUp(100, 120, 110, 10));
    assert(!NNB_StreamCatchingUp(100, 120, 113, 10));
    assert(NNB_StreamCatchingUp(100, 120, 114, 10));
    assert(!NNB_StreamCatchingUp(100, 103, 116, 10));
    assert(NNB_StreamBudgetGap(500, NNB_STREAM_BUDGET) == 1000);
    assert(!NNB_StreamFrameDue(7.99, false));
    assert(NNB_StreamFrameDue(8, false));
    assert(!NNB_StreamFrameDue(90, true));
    assert(NNB_StreamFrameDue(90, false));

    // A replay rewrites the middle of an already displayed turn by 19 degrees.
    // The following tick still shows a fresh quarter-turn mouse input immediately.
    nnb_drawaim_t aim{};
    int const unit = 65536;
    int32_t yaw = 10 * unit, pitch = 15 * unit;
    NNB_PredictDrawAim(aim, 50, 1000, unit / 2, 0, 20 * unit, 10 * unit, 20 * unit, yaw, pitch);
    yaw = 118 * unit; pitch = 25 * unit;
    NNB_PredictDrawAim(aim, 50, 1005, unit / 2, 108 * unit, 128 * unit, 20 * unit, 30 * unit, yaw, pitch);
    assert(yaw == 10 * unit && pitch == 15 * unit);
    yaw = 384 * unit; pitch = 30 * unit;
    NNB_PredictDrawAim(aim, 51, 1010, unit / 2, 128 * unit, 640 * unit, 30 * unit, 30 * unit, yaw, pitch);
    assert(yaw >= 276 * unit && yaw < 278 * unit && pitch >= 20 * unit);
    for (int i = 1; i < 200; ++i)
    {
        yaw = 384 * unit; pitch = 30 * unit;
        NNB_PredictDrawAim(aim, 51, 1010 + i * 5, unit / 2, 128 * unit, 640 * unit, 30 * unit, 30 * unit, yaw, pitch);
    }
    assert(yaw == 384 * unit && pitch == 30 * unit);
    assert(NNB_AimDifference(2 * unit, 2047 * unit) == 3 * unit);
    yaw = 2047 * unit;
    NNB_PredictDrawAim(aim, 70, 2010, unit, yaw, yaw, 0, 0, yaw, pitch);
    yaw = 2 * unit;
    NNB_PredictDrawAim(aim, 71, 2015, unit, yaw, yaw, 0, 0, yaw, pitch);
    assert(NNB_AimDifference(yaw, 2047 * unit) == 0);
    yaw = 1000 * unit;
    NNB_PredictDrawAim(aim, 72, 2020, unit, yaw, yaw, 0, 0, yaw, pitch);
    assert(yaw == 1000 * unit);

    // Blood reads the mouse between ticks. Replaying a tick overwrote that
    // live value while a held turn continued, taking 5.6 degrees back.
    nnb_liveaim_t live{};
    yaw = 2045 * unit; pitch = 5 * unit;
    NNB_PredictLiveAim(live, 1000, yaw, pitch);
    NNB_PredictAimInput(live, 2045 * unit, 3 * unit, 5 * unit, 8 * unit);
    yaw = 3 * unit; pitch = 8 * unit;
    NNB_PredictLiveAim(live, 1005, yaw, pitch);
    assert(yaw == 3 * unit && pitch == 8 * unit);
    NNB_PredictAimInput(live, 3 * unit, 10 * unit, 8 * unit, 9 * unit);
    // Prediction reset the heading and pitch between the input poll and draw.
    yaw = 2026 * unit; pitch = 7 * unit;
    NNB_PredictLiveAim(live, 1010, yaw, pitch);
    assert(NNB_AimDifference(yaw, 10 * unit) == 0 && pitch == 9 * unit);
    // A new mouse flick is still rendered in full on the next picture.
    NNB_PredictAimInput(live, 2026 * unit, 78 * unit, 7 * unit, 27 * unit);
    yaw = 78 * unit; pitch = 27 * unit;
    NNB_PredictLiveAim(live, 1015, yaw, pitch);
    assert(yaw > 109 * unit && yaw <= 110 * unit && pitch > 28 * unit);

    // PowerSlave's body stayed at x=30858 when eight blocked inputs began
    // moving again. The entire 1952-unit change belongs to the same tick.
    nnb_predictview_t blocked{624, {30858, 23063, -247552}, {30858, 23063, -247552}};
    nnb_predictview_t released{624, {29150, 23063, -247552}, {28906, 23063, -247552}};
    int32_t changed[3]{};
    assert(NNB_PredictViewDelta(&blocked, &released, 65536, changed));
    assert(changed[0] == 1952 && changed[1] == 0 && changed[2] == 0);
    released.tick++;
    assert(NNB_PredictViewDelta(&blocked, &released, 65536, changed) && changed[0] == 1708);
    released.tick++;
    assert(!NNB_PredictViewDelta(&blocked, &released, 65536, changed));

    // A stationary Fury camera received a 480-unit correction. Its first
    // 4.5 ms frame used to move 30 units before the player had even moved.
    nnb_predictease_t ease{};
    int32_t const before[] = {4480, -549, 0}, after[] = {4000, -549, 0};
    int32_t x = after[0], y = after[1], z = 0;
    NNB_PredictEase(&ease, 1000, before, after, 1024, 16384, &x, &y, &z);
    assert(x == before[0]);
    int32_t previous = x;
    for (int i = 1; i <= 80; ++i)
    {
        x = after[0];
        NNB_PredictEase(&ease, 1000 + 4.5 * i, nullptr, nullptr, 0, 0, &x, &y, &z);
        assert(x <= previous && x >= after[0]);
        if (i == 1) assert(previous - x <= 5);
        previous = x;
    }
    assert(x == after[0]);
    NNB_PredictEaseStop(&ease);
    assert(ease.ex == 0 && ease.vx == 0);

    NNB_PredictEase(&ease, 1500, before, after, 1024, 16384, &x, &y, &z);
    NNB_PredictEase(&ease, 1520, nullptr, nullptr, 0, 0, &x, &y, &z);
    double const speed = ease.vx;
    assert(speed < 0);
    NNB_PredictEase(&ease, 1520, after, before, 1024, 16384, &x, &y, &z);
    assert(ease.vx == speed);
    int32_t const portal[] = {20000, after[1], 0};
    NNB_PredictEase(&ease, 1521, before, portal, 1024, 16384, &x, &y, &z);
    assert(ease.ex == 0 && ease.vx == 0);

    nnb_drawfraction_t frame;
    assert(NNB_PredictDrawRatio(frame, 645, 100, 60000) == 60000);
    assert(NNB_PredictDrawRatio(frame, 656, 104, 12000) == 12000);
    assert(NNB_PredictDrawRatio(frame, 656, 104, 11000) == 12000);
    assert(NNB_PredictDrawRatio(frame, 656, 108, 2000) == 65536);
    assert(NNB_PredictDrawRatio(frame, 656, 112, 32000) == 65536);
    assert(NNB_PredictDrawRatio(frame, 657, 116, 2000) == 2000);

    // PowerSlave after a render pause. The host advanced to 672
    // while the same local input was 38% complete. Comparing only the
    // shared endpoint moved the eye 215 units in 2.59 ms.
    {
        nnb_predictview_t const oldView{671, {31556, 21198, 0}, {31425, 21349, 0}};
        nnb_predictview_t const newView{672, {31425, 21349, 0}, {31275, 21481, 0}};
        nnb_drawfraction_t sample;
        int32_t shift[3];
        NNB_PredictDrawRatio(sample, 671, 2760, 19931);
        assert(!sample.sameInput(671));
        auto normal = sample;
        int const ratio = NNB_PredictDrawRatio(sample, 672, 2760, 25246);
        assert(sample.sameInput(672) && !sample.sameInput(671));
        assert(NNB_PredictViewDelta(&oldView, &newView, ratio, shift, sample.sameInput(672)));
        assert(shift[0] == 138 && shift[1] == -144 && shift[2] == 0);
        nnb_predictease_t correction{};
        assert(NNB_PredictEaseChange(&correction, 2.59, &oldView, &newView, ratio, 1024, 16384, sample.sameInput(672)));
        assert(correction.ex == 138 && correction.ey == -144);
        // A second view of the same sample still uses the same interval.
        NNB_PredictDrawRatio(sample, 672, 2760, 28000);
        assert(sample.sameInput(672));
        NNB_PredictDrawRatio(sample, 672, 2764, 2000);
        assert(!sample.sameInput(672));
        NNB_PredictDrawRatio(normal, 672, 2764, 25246);
        assert(!normal.sameInput(672));
        assert(NNB_PredictViewDelta(&oldView, &newView, ratio, shift, normal.sameInput(672)));
        assert(shift[0] == 0 && shift[1] == 0);
        NNB_PredictDrawRatio(normal, 675, 2764, 35000);
        assert(!normal.sameInput(675));
    }

    nnb_asyncowed_t owed{};
    Input ring[32]{};
    int next = 645, sent = 0;
    auto read = [&](int t) -> Input & { return ring[t % 32]; };
    auto send = [&](int t, Input const &in) {
        assert(t == 645 + sent++ && in.movement == 4 && in.buttons == 0);
    };
    for (int t = next; t < 667; ++t)
    {
        read(t) = {4, 1};
        NNB_AsyncOwedHostRow(&owed, 1, (Input const *)nullptr, read(t), (Input *)nullptr, Movement{});
    }
    NNB_AsyncCatchUp(&owed, 1, next, 667, 667, 32, read, send, Movement{});
    assert(sent == 16 && next == 661);
    NNB_AsyncCatchUp(&owed, 1, next, 690, 667, 32, read, send, Movement{});
    assert(sent == 22 && next == 667 && owed.v[0] == 0);
    NNB_AsyncCatchUp(&owed, 1, next, 655, 667, 32, read, send, Movement{});
    assert(sent == 22);
    assert(read(666).buttons == 1);

    // During a join the host may get a second ahead without the client
    // having run a tick yet. Its ordered rows are enough to consume the
    // backlog in bounded batches. Do not steal a normal short input batch.
    for (int t = next; t < 698; ++t)
    {
        read(t) = {4, 1};
        NNB_AsyncOwedHostRow(&owed, 1, (Input const *)nullptr, read(t), (Input *)nullptr, Movement{});
    }
    NNB_AsyncCatchUp(&owed, 1, next, 667, 674, 32, read, send, Movement{});
    assert(next == 667 && sent == 22);
    NNB_AsyncCatchUp(&owed, 1, next, 667, 698, 32, read, send, Movement{});
    assert(next == 683 && sent == 38);
    NNB_AsyncCatchUp(&owed, 1, next, 667, 698, 32, read, send, Movement{});
    assert(next == 698 && sent == 53 && owed.v[0] == 0);

    // A very old tick shares a ring slot with a newer host input. Never
    // send the newer movement or its one-shot buttons for the old tick.
    next = 0;
    for (auto &row : ring)
        row = {7, 1};
    int rows = 0;
    auto verifyWrap = [&](int tick, Input const &in) {
        assert(tick == rows && in.movement == (tick < 8 ? 0 : 7) && in.buttons == 0);
        ++rows;
    };
    NNB_AsyncCatchUp(&owed, 1, next, 10, 40, 32, read, verifyWrap, Movement{});
    assert(next == 10 && rows == 10 && read(0).movement == 7);

    // At 220 ms a newly joined client ticking at 30 Hz can otherwise
    // spend several seconds having every real input arrive late. The
    // first sample must be fresh. No copied turns, shots or movement.
    {
        assert(NNB_AsyncInitialLead(-1, 30) == 0);
        assert(NNB_AsyncInitialLead(0, 30) == 2);
        assert(NNB_AsyncInitialLead(1, 40) == 2);
        assert(NNB_AsyncInitialLead(500, 30) == 0);
        assert(NNB_AsyncInitialLead(350, 40) == 12);
        nnb_asyncowed_t first{};
        int made = 448, count = 0;
        auto neutral = [&](int t, Input &in) {
            assert(t == 448 + count && in.movement == 0 && in.buttons == 0);
            in.buttons = -1;  // test a game-specific neutral sentinel
            ++count;
        };
        int const lead = NNB_AsyncInitialLead(220, 30);
        NNB_AsyncCatchUp(&first, 1, made, 448, 448, 32, read, neutral, Movement{}, lead);
        assert(count == 9 && made == 457 && read(456).buttons == -1 && read(456).movement == 0);
        NNB_AsyncCatchUp(&first, 1, made, 452, 455, 32, read, neutral, Movement{}, lead);
        assert(count == 9 && made == 457); // never pad a running match
        NNB_AsyncOwedReset(&first);
        made = 0;
        NNB_AsyncCatchUp(&first, 1, made, 0, 0, 32, read, neutral, Movement{}, lead);
        assert(made == 0); // level start

        // A slow baseline can arrive after more than two batches.
        // Neither the catch-up rows nor the normal samples interleaved
        // with them should abandon or restart the initial lead.
        Input longRing[128]{};
        auto entry = [&](int t) -> Input & { return longRing[t % 128]; };
        count = 0;
        made = 448;
        for (int i = 0; i < 2; ++i)
        {
            NNB_AsyncCatchUp(&first, 1, made, 448, 487, 128, entry, neutral, Movement{}, lead);
            assert(first.starting && count == i * 17 + 16);
            NNB_AsyncOwedMade(&first, 1, &entry(made++), true, Input{}, Movement{});
            ++count;
        }
        NNB_AsyncCatchUp(&first, 1, made, 452, 487, 128, entry, neutral, Movement{}, lead);
        assert(!first.starting && made == 487 + lead && count == 48);
        NNB_AsyncCatchUp(&first, 1, made, 461, 490, 128, entry, neutral, Movement{}, lead);
        assert(!first.starting && made == 487 + lead && count == 48);
    }

    nnb_asyncbase_t history{};
    NNB_AsyncBaseReset(&history);
    Aim turn{{-60, 12}}, standIn{};
    NNB_AsyncObserveAim(&history, 2, turn, Aim{});
    NNB_AsyncStandInMade(&history, 0, 2, standIn, Aim{}, 2, 1);
    assert(standIn.axis[0] == 0 && standIn.axis[1] == 0); // One mouse flick.
    turn.axis[1] = 0;
    for (int i = 0; i < 10; ++i)
        NNB_AsyncObserveAim(&history, 2, turn, Aim{});
    for (int missing = 1; missing <= 8; ++missing)
    {
        standIn = {};
        NNB_AsyncStandInMade(&history, missing, 2, standIn, Aim{}, 2, missing);
        assert(standIn.axis[0] == turn.axis[0] && standIn.axis[1] == 0);
        NNB_AsyncCarryLate(&history, missing, 2, turn, Aim{});
        assert(history.owed[0] == 0 && history.owed[1] == 0);
    }
    standIn = {};
    NNB_AsyncStandInMade(&history, 9, 2, standIn, Aim{}, 2, 9);
    assert(standIn.axis[0] == 0);
    NNB_AsyncCarryLate(&history, 9, 2, turn, Aim{});
    assert(history.owed[0] == turn.axis[0]);
    // A longer outage can exceed the held-turn horizon. The remaining six
    // turns are conserved, without folding all six into the next input.
    history.owed[0] = -360;
    int repaid = 0;
    for (int tick = 0; tick < 32; ++tick)
    {
        Aim fresh = turn;
        NNB_AsyncTakeCarry(&history, 2, fresh, Aim{});
        assert(fresh.axis[0] <= -60 && fresh.axis[0] >= -105);
        repaid += fresh.axis[0] - turn.axis[0];
    }
    assert(repaid == -360 && history.owed[0] == 0);
    Aim flick{{-2048,0}};
    NNB_AsyncTakeCarry(&history, 2, flick, Aim{});
    assert(flick.axis[0] == -2048);
    nnb_asyncowed_t aimDebt{};
    Aim ours{{-360,0}}, host{}, following = turn;
    NNB_AsyncOwedHostRow(&aimDebt, 2, &ours, host, &following, Aim{});
    assert(following.axis[0] == -420 && aimDebt.v[0] == 0);
    // Release during the outage. Every confirmed host turn and the
    // remaining prediction together must equal the heading at release.
    history.owed[0] = ours.axis[0];
    int confirmed = 0;
    for (int tick = 0; tick < 64; ++tick)
    {
        Aim next{};
        host = tick == 0 ? turn : Aim{};
        NNB_AsyncTakeCarry(&history, 2, host, Aim{});
        confirmed += host.axis[0];
        NNB_AsyncOwedHostRow(&aimDebt, 2, &following, host, &next, Aim{});
        assert(confirmed + next.axis[0] == -420 && aimDebt.v[0] == 0);
        following = next;
    }
    assert(confirmed == -420);
    // No next row yet when the host packet arrives.
    host = {};
    NNB_AsyncOwedHostRow(&aimDebt, 2, &ours, host, (Aim *)nullptr, Aim{});
    following = {};
    NNB_AsyncOwedMade(&aimDebt, 2, &following, false, Aim{}, Aim{});
    assert(following.axis[0] == -360 && aimDebt.v[0] == 0);
    NNB_AsyncObserveAim(&history, 1, Aim{{60, 0}}, Aim{});
    NNB_AsyncStandInMade(&history, 10, 1, standIn, Aim{}, 1, 1);
    assert(standIn.axis[0] == 0);
}
