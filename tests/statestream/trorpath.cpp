// Regression tests for attack timing and projectile catch-up across direct
// and multi-hop YAX/TROR transitions. Close samples still snap at the portal.
// An ordinary sector change keeps normal easing.
#include "build.h"
#include "nnbzeroping.h"

#include <assert.h>
#include <initializer_list>

int16_t numsectors = 5;
static sectortype rooms[5]{};
sectortype *sector = rooms;
int32_t getceilzofslopeptr(usectorptr_t s, int32_t, int32_t) { return s->ceilingz; }
int32_t getflorzofslopeptr(usectorptr_t s, int32_t, int32_t) { return s->floorz; }
static spritetype spriteStorage[MAXSPRITES] = {};
spritetype *sprite = spriteStorage;
static spriteext_t extensions[MAXSPRITES];
static spritesmooth_t smoothing[MAXSPRITES];
spriteext_t *spriteext = extensions;
spritesmooth_t *spritesmooth = smoothing;
nnb_zeroping_t g_nnbZp = {};
int g_nnbAhead = 1, g_nnbZeroPing = NNB_ZPF_ALL, g_nnbZpMatch = 0;
nnb_ahead_t *g_nnbAheadState;

void updatesectorz(int32_t, int32_t, int32_t, int16_t *) {}
int32_t inside(int32_t, int32_t, int16_t) { return 1; }
static int32_t wallX = INT32_MAX;
int32_t cansee(int32_t, int32_t, int32_t, int16_t, int32_t x, int32_t, int32_t, int16_t, int32_t) { return x < wallX; }

static int const linkedA = 1, linkedB = 2;

uint32_t timerGetTicks(void) { return 100; }

// An attack can outlive its trigger and its last slice of prediction time.
// Use a synthetic game clock to make a one-frame stall reproducible without
// a slow machine or a particular map.
int16_t numwalls;
walltype *wall;
tspriteptr_t tsprite;
vec2_16_t tilesiz[MAXTILES];
char gotsector[bitmap_size(MAXSECTORS)];
int32_t spritesortcnt, maxspritesonscreen = MAXSPRITESONSCREEN;
uint32_t g_nnbStateLoads;
static double testClock;
double timerGetFractionalTicks(void) { return testClock; }
void timerUpdateClock(void) {}

static void checkDelayedAttack()
{
    auto &a = NNB_Ahead();
    static int32_t first, end, localTicks;
    static bool stall;
    nnb_aheadgame_t g = {};
    g.me = [] { return 0; };
    g.tick = [] { return first; };
    g.inputEnd = [] { return end; };
    g.runTick = [](bool mine) {
        if (mine)
            ++localTicks;
        else if (stall)
            testClock += 86;
        return true;
    };
    g.save = g.restore = [] { return true; };
    g.analyze = [](int) {};
    g.intent = [](int32_t, int32_t) { return 0; };
    g.catchingUp = [](int32_t, int32_t) { return false; };
    g.inputsSeen = []() -> uint32_t { return 1; };
    g.ticksPerSecond = 30;
    g_nnbAhead = 0;
    for (int i = 0; i < 2; ++i)
    {
        NNB_AheadReset();
        first = 508;
        end = 515;
        localTicks = 0;
        stall = i == 0;
        a.runFrom = 506;
        a.runTo = a.runInputEnd = 513;
        a.actionUntil = end + (stall ? 0 : 4);
        a.actionRuns = 1;
        a.avgMs = 6;
        a.spentMs = 0;
        a.spentSince = timerGetTicks();
        NNB_AheadFrame(g, NNBAheadPhase::AfterDraw);
        assert(a.half == !stall && !localTicks && a.actionRuns == 1);
        // Either the first part overran or a packet invalidated it before
        // the next picture. No attack was shown yet in either case.
        ++g_nnbStateLoads;
        NNB_AheadAfterPicture(g);
        assert(!a.half && a.deferredInputEnd == end && a.actionRuns == 1);
        stall = false;
        a.spentMs = 1000;
        first += 4;
        end += 4;
        NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
        assert(localTicks == end - first && !a.half && a.deferredInputEnd == -1);
        if (end == a.actionUntil)
            assert(a.actionRuns == 0);
        NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
        assert(localTicks == end - first);
    }

    // A 346 ms frame during a Duke RPG launch. The input clock advances
    // ten ticks, but the match is still just before the shot at tick 595.
    // The trigger at 592 is already outside the new simulation window.
    NNB_AheadReset();
    first = 586;
    end = 600;
    localTicks = 0;
    stall = true;
    a.runFrom = 582;
    a.runTo = a.runInputEnd = 594;
    a.actionUntil = 604;
    a.actionRuns = 4;
    a.avgMs = 6;
    a.spentMs = 0;
    a.spentSince = timerGetTicks();
    g.intent = [](int32_t from, int32_t to) -> int {
        return from <= 592 && to > 592 ? NNB_AHEAD_WHY_KEYS : 0;
    };
    NNB_AheadFrame(g, NNBAheadPhase::AfterDraw);
    assert(!a.half && a.deferredInputEnd == 600 && !localTicks);
    NNB_AheadAfterPicture(g);
    stall = false;
    first = 594;
    end = 610;
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    // The next packet would invalidate an unfinished comparison.
    assert(localTicks == end - first && !a.half && a.deferredInputEnd == -1);
    assert(a.actionRuns == 3);

    // At low frame rates the only draw before confirmation can occur
    // during catch-up. Only that draw can use the remaining launch pass.
    NNB_AheadReset();
    first = 115;
    end = 120;
    localTicks = 0;
    a.runFrom = 110;
    a.runTo = a.runInputEnd = 116;
    a.actionUntil = 124;
    a.actionRuns = 1;
    a.avgMs = 6;
    a.spentMs = 0;
    g.catchingUp = [](int32_t, int32_t) { return true; };
    NNB_AheadFrame(g, NNBAheadPhase::Input);
    assert(!localTicks && a.actionRuns == 1);
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    assert(localTicks == end - first && !a.half && !a.actionRuns);
    NNB_AheadAfterPicture(g);
    ++first;
    ++end;
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    assert(localTicks == end - first);
    g.catchingUp = [](int32_t, int32_t) { return false; };

    // At 30 Hz a dynamite launch can fall just beyond five predictions,
    // each two ticks apart. Keep predicting after a release even on a
    // tight budget, without running every tick or replenishing held fire.
    NNB_AheadReset();
    g.intent = [](int32_t from, int32_t to) {
        return (from < 367 && to > 364) || to > 380 ? int(NNB_AHEAD_WHY_KEYS) : 0;
    };
    first = 370;
    end = 377;
    a.runFrom = 368;
    a.runTo = a.runInputEnd = 374;
    a.actionUntil = 381;
    a.spentMs = 1000;
    localTicks = 0;
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    assert(!localTicks);
    ++end;
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    assert(localTicks == end - first && !a.actionRuns);
    assert(NNB_AheadRecentTrigger(g, 382));
    assert(!NNB_AheadRecentTrigger(g, 400));
    first = 394;
    end = 400;
    a.actionUntil = end;
    localTicks = 0;
    NNB_AheadAfterPicture(g);
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    assert(!localTicks && !a.actionRuns);

    NNB_AheadReset();
    a.game = nullptr;
    g_nnbAhead = 1;
}

int32_t yax_getneighborsect(int32_t x, int32_t y, int32_t sect, int32_t cf)
{
    (void)x;
    (void)y;
    if (cf == YAX_CEILING && sect == 0)
        return linkedA;
    if (cf == YAX_CEILING && sect == linkedA)
        return linkedB;
    if (cf == YAX_FLOOR && sect == linkedB)
        return linkedA;
    if (cf == YAX_FLOOR && sect == linkedA)
        return 0;
    if (sect == linkedB)
        return linkedA;
    return -1;
}

static void checkLaunch()
{
    auto &a = NNB_Ahead();
    nnb_aheadgame_t game = {};
    game.isProjectile = [](int i) { return sprite[i].statnum == 4; };
    game.ticksPerSecond = 40;
    a.game = &game;
    a.runId = 1;
    a.runTick = 50;
    a.smooth = 65536;
    a.pictureTime = 500;
    for (int i = 10; i < 13; ++i)
    {
        NNB_AheadSpawned(i);
        sprite[i].statnum = 4;
        sprite[i].picnum = 2102;
        NNB_AheadFired(i);
        NNB_AheadLaunch(a, i);
        auto &f = a.flight[i-10];
        assert(f.launch.ordinal == i - 10);
        for (int n = 0; n < 6; ++n)
        {
            f.pose(n).x = 750 + n * 600;
            f.pose(n).sectnum = n < 3 ? 1 : 2;
        }
        f.count = 6;
        tspritetype t = {};
        assert(NNB_AheadFlightPose(a, i-9, t));
        assert(t.x == 750 && t.owner == i);
    }
    // A replay can change sprite numbers. Keep the visual age through
    // confirmation, even when a stacked-room transition lies between samples.
    auto &f = a.flight[0];
    f.confirmed = a.held[22] = 50;
    f.matchOwner = 22;
    f.advance = 4;
    NNB_AheadStartFlights(a, 51);
    assert(a.numFlights == 1 && f.owner == 22);
    tspritetype t = {};
    a.pictureTime = 537.5;
    assert(NNB_AheadFlightPose(a, 1, t) && t.owner == 22 && t.x == 1650);
    a.pictureTime = 562.5;
    assert(NNB_AheadFlightPose(a, 1, t) && t.sectnum == 1 && t.x == 1950);
    a.pictureTime = 575;
    assert(NNB_AheadFlightPose(a, 1, t) && t.sectnum == 2 && t.x == 2550);

    // A held datagram replaces two rows with stand-ins. There is a whole
    // replay between the first visible launch and its replacement.
    a.numFlights = 0;
    auto &feedback = NNB_FireFeedback();
    assert(NNB_FirePressed(feedback, 55, 1, 4));
    assert(NNB_FirePreview(feedback, 4, 4, 100));
    a.runTick = 58;
    sprite[15].statnum = 4;
    sprite[15].picnum = 2605;
    NNB_AheadSpawned(15);
    NNB_AheadFired(15);
    NNB_AheadLaunch(a, 15, 55);
    auto &delayed = a.flight[0];
    delayed.count = 2;
    delayed.pose(0).x = 0;
    delayed.pose(1).x = 320;
    delayed.pose(0).sectnum = delayed.pose(1).sectnum = 3;
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 0);
    feedback.postponed = true;
    NNB_AheadStartFlights(a, 59);
    assert(a.numFlights == 1 && delayed.waiting);
    a.pictureTime += 50;
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 640);
    NNB_AheadStartFlights(a, 61);
    a.runTick = 63;
    NNB_AheadSpawned(15);
    NNB_AheadFired(15);
    NNB_AheadLaunch(a, 15, 55);
    assert(a.numFlights == 1 && !delayed.waiting && delayed.launch.retimed);
    assert(delayed.launch.started == 575 && delayed.launch.tick == 63);
    delayed.count = 2;
    a.pictureTime += 25;
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 960);
    wallX = 980;
    a.pictureTime += 10;
    for (int frame = 0; frame < 8; ++frame, a.pictureTime += 8.33)
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == wallX - 1);
    wallX = INT32_MAX;

    // Before the hitscan preview has even registered its tile, the
    // environment pass must not emit a second copy of this player's smoke.
    NNB_AheadSpawned(30);
    NNB_AheadSpawned(31);
    sprite[30].owner = 1;
    sprite[31].owner = 30;
    sprite[31].picnum = 2329;
    assert(NNB_AheadOrigin(a, 31, 1, NNB_ZPF_ALL));
    NNB_AheadHitscanImpact(30, 31);
    assert(!NNB_AheadOrigin(a, 31, 1, NNB_ZPF_ALL));
    NNB_AheadSpawned(31);
    assert(NNB_AheadOrigin(a, 31, 1, NNB_ZPF_ALL));
    a.game = nullptr;
}

static void checkSkippedMovement()
{
    auto &a = NNB_Ahead();
    a.runFrom = 330;
    NNB_AheadReset();
    nnb_aheadgame_t game = {};
    game.ticksPerSecond = 40;
    a.game = &game;
    a.smooth = 3 * 65536;
    a.shown = true;
    a.numFlights = 1;
    for (int delay = 1; delay <= 4; ++delay)
    {
        // The first pictures use the launch vector alone. The following
        // run supplies the actual movement samples at exactly this phase.
        auto &f = a.flight[0];
        f = {};
        f.launch.started = 1000.;
        f.launch.initialWait = (int16_t)delay;
        f.step = { { 480, 0, 0 }, delay };
        f.confirmed = -1;
        f.count = delay + 1;
        for (int k = 0; k < f.count; ++k)
        {
            f.pose(k).x = 750;
            f.pose(k).sectnum = 3;
        }
        tspritetype t = {};
        a.pictureTime = f.launch.started + (delay - 0.25) * 25;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 750);
        a.pictureTime += 12.5;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 870);
        auto next = f.pose(delay);
        next.x += 480;
        NNB_AheadAppendPose(f, next, delay + 1);
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 870);
        a.pictureTime += 12.5;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1110);

        // A wall closer than one step can stop this extrapolation even
        // before the next sprite update supplies a movement sample.
        --f.count;
        wallX = 980;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == wallX - 1);
        a.pictureTime += 6.25;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == wallX - 1);
        wallX = INT32_MAX;

        // The global interpolation clock is allowed to be a tick behind.
        // Reading the raw clock and then clamping its start time would
        // make the next picture go backwards, even in an empty corridor.
        a.smooth = 65536;
        a.pictureTime = 1000. + (delay + 0.75) * 25;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1110);
        a.pictureTime += 6.25;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1230);
        a.pictureTime += 100.;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1710);
        NNB_AheadAppendPose(f, next, delay + 1);
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1710);
        a.smooth = 3 * 65536;
    }
    // Duke's RPG moves on every tick. The next run can supply the same
    // first sample again under heavy lag. Its new blend must not pull
    // the rocket back to the end of that sample.
    auto &rocket = a.flight[0];
    rocket = {};
    rocket.launch.started = 1000.;
    rocket.confirmed = -1;
    rocket.count = 2;
    rocket.pose(0).sectnum = rocket.pose(1).sectnum = 3;
    rocket.pose(1).x = 320;
    a.pictureTime = 1037.5;
    tspritetype t = {};
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 480);
    a.smooth = 65536;
    a.pictureTime += 6.25;
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 560);
    NNB_AheadReset();
    a.game = nullptr;
}

static void checkRetimedMovement()
{
    // At 40 Hz, the same star fired one tick later can go from waiting
    // one tick for its first movement to waiting two. The phase can
    // also change in the opposite direction, or change more than once.
    auto &a = NNB_Ahead();
    nnb_aheadgame_t game = {};
    game.isProjectile = [](int i) { return sprite[i].statnum == 4; };
    game.ticksPerSecond = 40;
    game.launchStep = [](int i) { return nnb_aheadstep_t{ { 480, 0, 0 }, i % 10 }; };
    a.game = &game;
    for (int first = 1; first <= 4; ++first)
    for (int next = 1; next <= 4; ++next)
    {
        a.runFrom = 400;
        NNB_AheadReset();
        a.shown = true;
        a.smooth = 65536;
        auto replay = [&](int tick, int i) {
            ++a.runId;
            a.runTick = tick;
            NNB_AheadSpawned(i);
            sprite[i].statnum = 4;
            sprite[i].picnum = 2102;
            NNB_AheadFired(i);
            auto *f = NNB_AheadLaunch(a, i);
            assert(a.numFlights == 1 && f && !f->waiting);
            f->count = f->step.moveAfter + 4;
            for (int k = 0; k < f->count; ++k)
            {
                f->pose(k) = {};
                f->pose(k).sectnum = 3;
                f->pose(k).x = 750 + max(0, k - f->step.moveAfter) * 480;
            }
        };
        tspritetype t = {};
        replay(410, 20 + first);
        a.pictureTime = 1000.;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 750);
        a.pictureTime += (first + 0.75) * 25;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1110);
        NNB_AheadDelayedTrigger(410);
        NNB_AheadStartFlights(a, 411);
        replay(411, 30 + next);
        a.pictureTime += 6.25;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1230);
        NNB_AheadStartFlights(a, 411);
        replay(411, 30 + next);
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1230);
        NNB_AheadDelayedTrigger(411);
        NNB_AheadStartFlights(a, 412);
        replay(412, 40 + first);
        a.pictureTime += 12.5;
        assert(NNB_AheadFlightPose(a, 1, t) && t.x == 1470);
    }
    NNB_AheadReset();
    a.game = nullptr;
}

static void checkDelayedVolley()
{
    // Blood can receive several stand-ins for a held button. Reproduce
    // the 337 -> 338 -> (no launch) -> 343 replay with three simultaneous
    // missiles so ordinal matching is also exercised for Shadow Warrior.
    auto &a = NNB_Ahead();
    a.runFrom = 330;
    NNB_AheadReset();
    nnb_aheadgame_t game = {};
    game.isProjectile = [](int i) { return sprite[i].statnum == 4; };
    game.ticksPerSecond = 30;
    a.game = &game;
    a.shown = true;
    a.pictureTime = 500.;
    auto volley = [&](int tick, int firstSprite) {
        a.runTick = tick;
        ++a.runId;
        for (int j = 0; j < 3; ++j)
        {
            int const i = firstSprite + j;
            sprite[i].statnum = 4;
            sprite[i].picnum = 3281;
            NNB_AheadSpawned(i);
            NNB_AheadFired(i);
            auto *f = NNB_AheadLaunch(a, i);
            assert(f && !f->waiting && f->launch.ordinal == j);
            f->count = 2;
            for (int k = 0; k < 2; ++k)
            {
                f->pose(k) = {};
                f->pose(k).sectnum = 3;
                f->pose(k).x = k * 320;
            }
        }
    };
    tspritetype t = {};
    volley(337, 100);
    for (int i = 1; i <= 3; ++i)
        assert(NNB_AheadFlightPose(a, i, t) && t.x == 0);
    NNB_AheadDelayedTrigger(338);
    assert(!a.flight[0].waiting);
    NNB_AheadDelayedTrigger(335);
    NNB_AheadStartFlights(a, 336);
    volley(338, 106);
    assert(a.numFlights == 3);
    NNB_AheadDelayedTrigger(337);
    NNB_AheadStartFlights(a, 339);
    NNB_AheadBindFlights(a);
    assert(a.numTs[1] == 3);
    a.pictureTime = 600.;
    for (int i = 1; i <= 3; ++i)
        assert(NNB_AheadFlightPose(a, i, t) && t.x == 960);
    NNB_AheadStartFlights(a, 341);
    volley(343, 109);
    assert(a.numFlights == 3);
    a.pictureTime = 700.;
    for (int i = 1; i <= 3; ++i)
        assert(NNB_AheadFlightPose(a, i, t) && t.x == 1920 && t.owner == 108 + i);
    // A subsequent volley of the same weapon starts fresh.
    volley(344, 112);
    assert(a.numFlights == 6);
    for (int i = 4; i <= 6; ++i)
        assert(NNB_AheadFlightPose(a, i, t) && t.x == 0);
    NNB_AheadDelayedTrigger(344);
    NNB_AheadStartFlights(a, 344 + NNB_AHEAD_CARRY + 1);
    assert(!a.numFlights);
    NNB_AheadReset();
    a.game = nullptr;
}

static void checkSnapshotFlight()
{
    auto &a = NNB_Ahead();
    a.runFrom = 0;
    NNB_AheadReset();
    g_nnbAhead = 0;
    nnb_aheadgame_t g = {};
    g.isProjectile = [](int i) { return sprite[i].statnum == 4; };
    g.me = [] { return 1; };
    g.tick = [] { return 107; };
    g.inputEnd = [] { return 106; };
    g.catchingUp = [](int32_t, int32_t) { return false; };
    g.ticksPerSecond = 30;
    a.game = &g;
    a.runFrom = 99;
    a.runTo = a.runInputEnd = 104;
    a.numFlights = 1;
    a.shown = true;
    auto &f = a.flight[0];
    f = {};
    f.launch = { 100, 2605, 0, 1000., 97, false, 0, {} };
    f.owner = 54;
    f.confirmed = f.matchOwner = -1;
    f.count = 4;
    for (int n = 0; n < f.count; ++n)
    {
        f.pose(n).x = n * 320;
        f.pose(n).sectnum = 3;
        f.pose(n).statnum = 4;
    }

    // The preview has three steps. Seven ticks into the flight the
    // snapshot contains four extra steps of lag compensation, leaving
    // eight steps to fill. No local match tick saw the launch itself.
    auto &m = sprite[f.owner];
    m.x = 11 * 320;
    m.statnum = 4;
    m.sectnum = 3;
    m.picnum = 2605;
    m.owner = 1;
    // Blood's napalm fragments have the same owner, status and tile as
    // a shot. A child created just before the next trigger must never
    // inherit that trigger's trajectory or spend its ledger entry.
    sprite[55] = m;
    a.firedAt[55].match = false;
    a.bornPic[55] = 2605;
    NNB_AheadSeeMade(a, 55, 99, 1);
    assert(f.confirmed < 0 && a.held[55] < 0);
    sprite[55].statnum = MAXSTATUS;
    NNB_AheadSeeMatch(a, 106);
    assert(f.confirmed < 0);
    ++g_nnbStateLoads;
    m.owner = 2;
    NNB_AheadSeeMatch(a, 106);
    assert(f.confirmed < 0);
    ++g_nnbStateLoads;
    m.owner = 1;
    m.picnum = 2102;
    NNB_AheadSeeMatch(a, 106);
    assert(f.confirmed < 0);
    m.picnum = 2605;
    m.sectnum = 4;
    assert(NNB_AheadSnapshotAdvance(f, 7, 30) == 0);
    m.sectnum = 3;
    ++g_nnbStateLoads;
    NNB_AheadFrame(g, NNBAheadPhase::BeforeDraw);
    assert(a.numFlights == 1 && a.numHeld == 1 && f.confirmed == 100);
    assert(f.matchOwner == 54 && f.advance == 4 && f.count == 12);
    // The match's rocket must not appear beside the predicted one.
    tspritetype drawn[2] = {};
    drawn[0].owner = 54;
    drawn[1].owner = 55;
    tsprite = drawn;
    spritesortcnt = 2;
    NNB_AheadHideTsprites();
    assert(spritesortcnt == 1 && tsprite[0].owner == 55);
    spritesortcnt = 0;
    tsprite = nullptr;

    tspritetype t = {};
    a.pictureTime = 1300.;
    assert(NNB_AheadFlightPose(a, 1, t) && abs(t.x - 9 * 320) <= 1);
    // A long wait reaches the extrapolation limit. Once samples resume,
    // one more frame can only move the rocket one frame's distance.
    a.pictureTime = 1850.;
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 19 * 320);
    m.x = 20 * 320;
    NNB_AheadSeeMatch(a, 115);
    assert(a.numHeld == 1 && f.count == 21);
    a.pictureTime += 1000. / 30;
    assert(NNB_AheadFlightPose(a, 1, t) && abs(t.x - 20 * 320) <= 1);
    NNB_AheadReset();

    // The trigger and confirmation can also both occur between draws.
    // Keep the muzzle pose and use the game's directional tile before
    // the first prediction has had a chance to sample its appearance.
    a.runFrom = 100;
    a.matchTickNow = 106;
    NNB_AheadSpawned(54);
    m.x = 17;
    m.xrepeat = m.yrepeat = 16;
    NNB_AheadFired(54);
    a.movedOnMs[54] = 133;
    m.x += 5 * 320;
    NNB_AheadSeeMatch(a, 106);
    assert(a.numFlights == 1 && a.numHeld == 1 && f.confirmed == 106);
    assert(f.needsAppearance && f.count == 6 && f.advance == 4);
    tsprite = drawn;
    spritesortcnt = 0;
    renderAddTSpriteFromSprite(54);
    NNB_AheadHideTsprites();
    assert(spritesortcnt == 1);
    drawn[0].picnum = 2611;
    a.pictureTime = 2000.;
    nnb_zpcull_t cull;
    NNB_AheadAddTsprites(cull);
    cull.apply();
    assert(spritesortcnt == 1 && drawn[0].x == 17 && drawn[0].picnum == 2611);

    ++a.runId;
    a.runTick = 107;
    g_nnbAhead = 1;
    g.analyze = [](int) { tsprite[0].picnum = 2611; };
    NNB_AheadStartFlights(a, 107);
    m.x += 320;
    NNB_AheadSampleFlights(a);
    assert(!f.needsAppearance && f.count == 7);
    a.pictureTime += 50.;
    // Gap interpolation rounds down to the next whole map unit.
    assert(NNB_AheadFlightPose(a, 1, t) && abs(t.x - 497) <= 1 && t.picnum == 2611);
    g_nnbAhead = 0;
    NNB_AheadHideTsprites();
    assert(!spritesortcnt);
    // Reusing the slot for a different sprite must clear the old origin.
    a.matchTickNow = 108;
    NNB_AheadSpawned(54);
    assert(!a.firedAt[54].match && a.held[54] < 0);
    tsprite = nullptr;
    NNB_AheadReset();
    a.game = nullptr;
    g_nnbAhead = 1;
}

static void checkGuidedFlight()
{
    auto &a = NNB_Ahead();
    nnb_aheadgame_t game = {};
    game.me = [] { return 1; };
    game.tick = [] { return 107; };
    game.isProjectile = [](int i) { return sprite[i].statnum == 4; };
    game.ticksPerSecond = 30;
    game.guidedAge = [](int) { return 5; };
    a.game = &game;
    a.runFrom = 100;
    a.matchTickNow = 106;
    g_nnbAhead = 0;
    int const i = 56;
    auto &m = sprite[i];
    m.owner = 1;
    m.picnum = 2605;
    m.sectnum = 3;
    m.statnum = 4;
    NNB_AheadSpawned(i);
    NNB_AheadFired(i);
    // No prediction ran before confirmation. The line from the muzzle
    // to the endpoint would erase every intermediate turn.
    nnb_zppoint_t const path[] = {
        {320, 64, 0, 3, 0}, {640, -64, 0, 3, 0}, {960, 64, 0, 3, 0},
        {1280, -64, 0, 3, 0}, {1600, 0, 0, 3, 0}
    };
    m.x = 1600;
    NNB_FfMoved(i, 2605, 1, true, 106, 0, 0, 0, 4, 0, 30, path, 5);
    NNB_AheadSeeMatch(a, 106);
    auto &f = a.flight[0];
    assert(a.numFlights == 1 && f.guided && f.count == 6 && f.advance == 4 && !a.numGuidedPaths);
    for (int n = 0; n < 5; ++n)
        assert(f.pose(n+1).y == path[n].y);
    tspritetype t = {};
    a.pictureTime = 1000.;
    assert(NNB_AheadFlightPose(a, 1, t) && !t.x && !t.y);
    a.pictureTime = 1050.;
    assert(NNB_AheadFlightPose(a, 1, t) && t.x == 480 && !t.y);
    // Change the forecast at the same age. Preserve the scripted turn,
    // easing only the correction. A second draw of this frame is identical.
    for (int n = 0; n < f.count; ++n)
        f.pose(n).y += 200;
    a.pictureTime += 10.;
    assert(NNB_AheadFlightPose(a, 1, t) && abs(t.x - 576) <= 1 && abs(t.y + 39) < 8);
    int const shown = t.y;
    assert(NNB_AheadFlightPose(a, 1, t) && t.y == shown);
    // A browser draw can finish a fraction of a tick after the latest
    // forecast. Don't stop at step five or lose that time on confirmation.
    f.confirmed = -1;
    a.smooth = 65536;
    a.pictureTime = 1175.;
    assert(NNB_AheadFlightPose(a, 1, t) && t.y == 216);
    assert(f.launch.started == 1000.);
    f.confirmed = f.launch.tick;
    // The correction would put the rocket on the other side of a wall.
    // Use the new path immediately and drop the offset for later draws.
    auto next = f.pose(5);
    next.x += 320;
    NNB_AheadAppendPose(f, next, 6);
    for (int n = 0; n < f.count; ++n)
        f.pose(n).x -= 200;
    wallX = 1700;
    a.pictureTime = 1185.;
    assert(NNB_AheadFlightPose(a, 1, t) && abs(t.x - 1576) <= 1 && !f.launch.picture.offset.x);
    wallX = INT32_MAX;
    a.pictureTime = 1190.;
    assert(NNB_AheadFlightPose(a, 1, t) && abs(t.x - 1624) <= 1);
    NNB_AheadReset();

    // The full snapshot skipped the launch. The rocket has turned
    // perpendicular to its launch vector, so a tangent gives zero lead.
    a.runFrom = 100;
    a.numFlights = 1;
    f = {};
    f.owner = i;
    f.launch = { 100, 2605, 0, 1000., 97, false, 0, {} };
    f.guided = true;
    f.confirmed = f.matchOwner = -1;
    f.count = 2;
    f.pose(0).sectnum = f.pose(1).sectnum = 3;
    f.pose(1).x = 320;
    f.pose(1).statnum = 4;
    m.x = 320;
    m.y = 2400;
    game.guidedAge = [](int) { return 11; };
    ++g_nnbStateLoads;
    NNB_AheadSeeMatch(a, 106);
    assert(f.advance == 4 && f.count == 12 && f.pose(11).y == 2400);
    m.statnum = MAXSTATUS;
    NNB_AheadReset();
    a.game = nullptr;
    g_nnbAhead = 1;
}

static void checkPickupView()
{
    auto &view = NNB_Ahead().pickupView;
    vec3_t const item{ 6000, 0, 0 }, player{ 5500, 0, -(38 << 8) };
    view = {};
    assert(!view.reached(player, item));
    view = { { 4800, 0, player.z }, {}, true };
    assert(!view.reached(player, item));  // simulation arrived before the eased body
    view.pos = player;
    assert(view.reached(player, item));
    view.pos.z -= 10 << 8;
    assert(!view.reached(player, item));
    view.pos = { 4500, 0, player.z };
    view.car = { 0, -1, { 200, 0 }, {} };
    walltype point{};
    wall = &point;
    numwalls = 1;
    point.x = 1200;
    assert(view.reached(player, item));   // rider and pickup travelled together
    wall = nullptr;
    numwalls = 0;
    NNB_AheadReset();
    assert(!view.valid);
}

// A respawn marker can be predicted for several seconds after the pickup.
// On release, only movement relative to its car should be eased away.
static void checkTrainHandover()
{
    auto &a = NNB_Ahead();
    NNB_AheadReset();
    NNB_ZpReset();
    walltype points[2] = {};
    wall = points;
    numwalls = 2;
    wall[0].x = 100;
    wall[0].y = 200;
    wall[1].x = 1100;
    wall[1].y = 200;
    nnb_aheadgame_t g = {};
    g.train = [](int sect) {
        return sect == 1 ? nnb_carframe_t{ 0, 1, { 100, 200 }, { 1000, 0 } } : nnb_carframe_t{};
    };
    a.game = &g;
    constexpr int marker = 75;
    auto &m = sprite[marker];
    m = {};
    m.sectnum = m.statnum = 1;
    m.picnum = 3190;
    m.x = 400;
    m.y = 250;
    auto release = [&](vec3_t pos, nnb_carframe_t car) {
        a.runFrom = 100;
        a.touchedSprite[marker] = 100;
        a.numTouched = 1;
        a.endSprite[marker] = { pos, car, 1, 3190, 0, 0 };
        NNB_AheadLetGo(a, 100 + NNB_AHEAD_KEEP_TICKS + 1);
        assert(!a.numTouched);
    };
    release({ 1936, 250, 0 }, { 0, -1, { 1636, 200 }, {} });
    assert(!g_nnbZp.numCatch); // six steps at 256 units, stationary on the car
    nnb_carframe_t const bend{ 0, 1, { 5000, 7000 }, { 0, 1000 } };
    release({ 4950, 7300, 0 }, bend);
    assert(!g_nnbZp.numCatch);
    release({ 4950, 7340, 20 }, bend);
    auto const &offset = g_nnbZp.catchup[0];
    assert(g_nnbZp.numCatch == 1 && offset.dx == 40 && !offset.dy && offset.dz == 20);
    NNB_ZpReset();
    m.sectnum = 2; // no train in the new sector, even though the old car uses wall zero
    release({ 480, 250, 0 }, bend);
    assert(g_nnbZp.numCatch == 1 && offset.dx == 80 && !offset.dy && !offset.dz);
    m = {};
    a.game = nullptr;
    wall = nullptr;
    numwalls = 0;
    NNB_AheadReset();
    NNB_ZpReset();
}

// The train turns between muzzle time, the next simulated pose and the
// visible frame. Blending world samples first would launch this rocket
// thousands of units away and make it reverse at confirmation.
static void checkTrainLaunch()
{
    auto &a = NNB_Ahead();
    NNB_AheadReset();
    nnb_aheadgame_t g = {};
    g.ticksPerSecond = 30;
    a.game = &g;
    auto &f = a.flight[0];
    f = {};
    f.launch = { 100, 2605, 0, -1., 97, false, 0, {} };
    f.owner = 28;
    f.matchOwner = f.confirmed = -1;
    walltype points[2] = {};
    wall = points;
    numwalls = 2;
    wall[0].x = -20;
    wall[0].y = 1200;
    wall[1].x = -1020;
    wall[1].y = 1200;
    nnb_ahead_t::firedat_t origin = { 1000, -40, 100, 11, 3, false,
                                        { 0, 1, { 1000, -72 }, { 1000, 0 } } };
    tspritetype sample{};
    sample.sectnum = 3;
    sample.x = 4968;
    sample.y = 7320;
    sample.z = 100;
    NNB_AheadMuzzlePose(f, origin, sample);
    NNB_AheadAppendPose(f, sample, 1, { 0, 1, { 5000, 7000 }, { 0, 1000 } });
    tspritetype drawn{};
    a.pictureTime = 500.;
    assert(NNB_AheadFlightPose(a, 1, drawn));
    assert(drawn.x == -20 && drawn.y == 1168);
    a.pictureTime += 50. / 3.;
    assert(NNB_AheadFlightPose(a, 1, drawn));
    assert(abs(drawn.x + 180) <= 1 && drawn.y == 1168);
    f.confirmed = 100;
    wall[0].x += 640;
    wall[1].x += 640;
    a.pictureTime += 50. / 3.;
    assert(NNB_AheadFlightPose(a, 1, drawn));
    assert(abs(drawn.x - 300) <= 1 && drawn.y == 1168);
    // The local path and the authoritative world never move for drawing.
    assert(f.pose(0).x == 1000 && f.pose(1).x == 4968 && f.pose(1).y == 7320);
    numwalls = 0;
    wall = nullptr;
    f = {};
    a.game = nullptr;
    NNB_AheadReset();
}

static void checkTrainImpact()
{
    auto &a = NNB_Ahead();
    NNB_AheadReset();
    NNB_ZpReset();
    nnb_aheadgame_t g = {};
    g.train = [](int sect) {
        return sect == 1 ? nnb_carframe_t{ 0, 1, { wall[0].x, wall[0].y }, { 1000, 0 } } : nnb_carframe_t{};
    };
    a.game = &g;
    g_nnbAhead = 0;
    walltype points[2] = {};
    wall = points;
    numwalls = 2;
    wall[1].x = 1000;
    sprite[MAXSPRITES - 1].statnum = MAXSTATUS;
    tspritetype drawn[2] = {};
    tsprite = drawn;
    gotsector[0] = 6;

    nnb_zpimpact_t puff = {};
    puff.x = 200;
    puff.y = 50;
    puff.z = 100;
    puff.zvel = -1000;
    puff.picnum = 2329;
    puff.frames = 4;
    puff.msPerFrame = 100;
    puff.sect = 1; // on the car
    NNB_ZpImpact(puff);
    puff.sect = 2; // on the tunnel wall
    NNB_ZpImpact(puff);
    for (auto &i : g_nnbZp.impact)
        if (i.start)
            i.start -= 50;
    for (int dx : { 1500, 1800, 1550 })
    {
        // A 90 degree bend and a changing render fraction. Each draw
        // starts from the trace, even if the interpolation runs back.
        wall[0].x = wall[1].x = dx;
        wall[1].y = 1000;
        spritesortcnt = 0;
        NNB_ZpAddTsprites();
        assert(spritesortcnt == 2);
        assert(drawn[0].x == dx - 50 && drawn[0].y == 200 && drawn[0].z == 50);
        assert(drawn[1].x == 200 && drawn[1].y == 50 && drawn[1].z == 50);
    }
    gotsector[0] = 0;
    numwalls = spritesortcnt = 0;
    wall = nullptr;
    tsprite = nullptr;
    a.game = nullptr;
    NNB_ZpReset();
    NNB_AheadReset();
}

static void checkTrails()
{
    auto &a = NNB_Ahead();
    NNB_AheadReset();
    g_nnbAhead = 0;
    nnb_aheadgame_t g = {};
    g.ticksPerSecond = 30;
    a.game = &g;
    a.shown = true;
    a.pictureTime = 1050.;
    a.numFlights = 1;
    auto &f = a.flight[0];
    f = {};
    f.launch = { 100, 2605, 0, 1000., 97, false, 0, {} };
    f.owner = 54;
    f.matchOwner = f.confirmed = -1;
    f.count = 4;
    for (int n = 0; n < f.count; ++n)
    {
        f.pose(n).x = n * 320;
        f.pose(n).sectnum = 3;
        f.pose(n).statnum = 4;
    }

    tspritetype drawn[48] = {};
    tsprite = drawn;
    bitmap_set(gotsector, 3);
    // A snapshot can include more than 32 smoke pieces ahead of the
    // attached light in draw order. None may fall off the renderer's list.
    {
        spritesortcnt = 41;
        for (int j = 0; j < spritesortcnt; ++j)
        {
            drawn[j].owner = 200 + j;
            sprite[200 + j].owner = 54;
        }
        drawn[40].picnum = 3845;
        nnb_zpcull_t cull;
        cull.alignTrail = [](nnb_zpcull_t &, nnb_zptrail_t const &, int16_t *pieces, int count) {
            assert(count == 41 && tsprite[pieces[40]].picnum == 3845);
            tsprite[pieces[40]].x = 100;
        };
        cull.trail(-1, 54, { 2605, { 100, 0, 0 }, { 320, 0, 0 }, -1, 0., -1 }, 320, 0, 0);
        assert(drawn[40].x == 100);
        for (int j = 0; j < spritesortcnt; ++j)
            sprite[200 + j].owner = 0;
    }
    a.numTs[1] = 4;
    for (int k = 0; k < a.numTs[1]; ++k)
    {
        auto &e = a.ts[1][k];
        e = {};
        e.made = true;
        e.born = 100;
        e.owner = e.t.owner = 54 + k;
        e.t.sectnum = 3;
        e.t.x = k == 1 ? 320 : 640;
        e.by = k == 3 ? 77 : 54;
    }
    a.ts[1][0].flight = 1;
    // The displayed rocket outlives its last scripted effect when the
    // authoritative state reaches the wall first. The game must still get
    // the visible head (including its sector) even with no child to align.
    {
        a.numTs[1] = 1;
        spritesortcnt = 1;
        drawn[0].owner = 54; // the match can use the same slot for a different object
        NNB_ZpAddTsprites([](nnb_zpcull_t &, nnb_zptrail_t const &route, int16_t *, int count) {
            assert(count == 0 && route.flight == 0 && route.head == 1);
            assert(tsprite[route.head].sectnum == 3 && tsprite[route.head].x == route.tip.x);
            tsprite[spritesortcnt++] = tsprite[route.head];
        }, [](nnb_zpcull_t const &cull, int count) {
            assert(count == 1 && spritesortcnt == 3 && !cull.isHidden(0));
            tsprite[0].x = -1000;
        });
        assert(spritesortcnt == 3 && drawn[0].x == -1000 && drawn[1].x == drawn[2].x);
        a.numTs[1] = 4;
    }
    auto draw = [&](int parent) {
        // The match and the predicted world both own slot 54 before
        // confirmation. Afterwards the same missile has match slot 80.
        spritesortcnt = 1;
        sprite[90].owner = parent;
        drawn[0].owner = 90;
        drawn[0].x = 640;
        nnb_zpcull_t cull;
        NNB_AheadAddTsprites(cull);
        cull.apply();
    };
    auto visible = [&](int owner) {
        for (int i = 0; i < spritesortcnt; ++i)
            if (drawn[i].owner == owner)
                return true;
        return false;
    };
    draw(54);
    assert(spritesortcnt == 4 && visible(54) && visible(55) && !visible(56) && visible(57) && visible(90));
    f.confirmed = a.held[80] = 100;
    f.matchOwner = 80;
    draw(80);
    assert(spritesortcnt == 3 && visible(54) && visible(55) && !visible(56) && visible(57) && !visible(90));
    // Both puffs reappear once the displayed tip crosses them.
    a.pictureTime += 30.;
    draw(80);
    assert(spritesortcnt == 5 && visible(56) && visible(90));
    // On a slow draw the local impact can already be visible while the
    // server still has the last guided missile light. Retire that light
    // without removing its smoke or another missile's light.
    {
        f.guided = f.ended = f.missing = true;
        a.pictureTime += 40.;
        a.numTs[1] = 2;
        spritesortcnt = 3;
        drawn[0].owner = 90;
        drawn[1].owner = 91;
        drawn[2].owner = 92;
        drawn[2].picnum = 1890;
        drawn[2].x = f.pose(f.count - 1).x + 80; // explosion beyond the last airborne sample
        drawn[0].picnum = drawn[1].picnum = 3845;
        sprite[90].owner = sprite[92].owner = 80;
        sprite[91].owner = 81;
        NNB_ZpAddTsprites([](nnb_zpcull_t &cull, nnb_zptrail_t const &route, int16_t *pieces, int count) {
            assert(route.flight == 0 && route.head < 0 && count == 3);
            for (int j = 0; j < count; ++j)
                if (tsprite[pieces[j]].picnum == 3845)
                    cull.hide(pieces[j]);
        });
        assert(!visible(90) && visible(91) && visible(92) && visible(55) && !visible(54));
        sprite[91].owner = sprite[92].owner = 0;
        f.guided = f.ended = f.missing = false;
        a.pictureTime -= 40.;
        a.numTs[1] = 4;
    }
    // A snapshot loaded the same effect with a different vertical age.
    // Only the predicted puff is drawn. Preserve a coincident effect from
    // another parent even if the snapshot happened to reuse this slot.
    auto &e = a.ts[1][2];
    e.owner = e.t.owner = 90;
    e.by = 80;
    e.pic = sprite[90].picnum = 2329;
    sprite[90].statnum = e.t.statnum;
    sprite[90].x = 640;
    sprite[90].sectnum = 3;
    sprite[90].z = -300;
    draw(80);
    assert(spritesortcnt == 4 && visible(90));
    draw(81);
    assert(spritesortcnt == 5);
    e.owner = e.t.owner = 56;
    e.by = 54;
    // Test a negative vertical direction and a stacked-room discontinuity.
    f.pose(2).z = -2048;
    f.pose(3).z = -4096;
    f.pose(3).x = f.pose(2).x;
    a.ts[1][2].t.z = -4096;
    draw(80);
    assert(!visible(56) && visible(55) && visible(90));
    f.pose(2).sectnum = linkedA;
    f.pose(3).sectnum = linkedB;
    bitmap_set(gotsector, linkedA);
    bitmap_set(gotsector, linkedB);
    draw(80);
    assert(visible(56) && visible(90));
    spritesortcnt = 0;
    tsprite = nullptr;
    NNB_AheadReset();
    a.game = nullptr;
    g_nnbAhead = 1;
}

static void checkComparisonBudget()
{
    auto &a = NNB_Ahead();
    assert(!NNB_AheadRetryAction(a, 0, 0));
    nnb_aheadgame_t game = {};
    game.ticksPerSecond = 40;
    game.intent = [](int32_t t, int32_t) -> int {
        return t == 20 || t == 21 ? NNB_AHEAD_WHY_KEYS : 0;
    };
    a.runInputEnd = 19;
    a.avgMs = 12;
    a.deferredInputEnd = -1;
    auto budget = [&](int32_t end, bool split = false, bool use = false) {
        return NNB_AheadComparisonBudget(a, game, end, split, use);
    };
    assert(budget(20, true) == 12 && budget(20) == 50);
    assert(!budget(20, false, true));
    assert(!budget(21) && !budget(22, true) && !budget(23));
    a.runInputEnd = 21;
    assert(budget(22) == 50 && budget(22, true) == 50);
    a.deferredInputEnd = 22;
    assert(!budget(22));
    a.actionUntil = 22;
    assert(NNB_AheadRetryAction(a, 20, 22) && NNB_AheadRetryAction(a, 23, 24));
    assert(!NNB_AheadRetryAction(a, 20, 21));
    assert(!NNB_AheadRetryAction(a, 22, 22 + NNB_AHEAD_CARRY));
    assert(NNB_AheadRetryAction(a, 21, 22 + NNB_AHEAD_CARRY));
    assert(!NNB_AheadRetryAction(a, 21, 22 + NNB_AHEAD_MAXTICKS));
    assert(!NNB_AheadRetryAction(a, 0, 22 + NNB_AHEAD_CARRY));
    a.actionUntil = 21;
    assert(!NNB_AheadRetryAction(a, 21, 23));
    a.halfInputEnd = 22;
    a.deferredInputEnd = -1;
    a.half = a.haveWithout = true;
    NNB_AheadDiscardHalf(a);
    assert(!a.half && !a.haveWithout && a.splitInterrupted && a.deferredInputEnd == -1);
    a.splitInterrupted = false;
    a.actionUntil = -1;
    a.deferredInputEnd = -1;
    assert(!NNB_AheadRetryAction(a, 21, 23));
    game.worldView = [] { return true; };
    assert(!budget(23));
    game.worldView = nullptr;
    assert(!budget(21 + NNB_AHEAD_CARRY) && !budget(20));
    a.runInputEnd = -1;
    a.avgMs = 0;
}

static void checkPredictedDestruction()
{
    g_nnbAhead = 0;
    NNB_AheadReset();
    auto &a = NNB_Ahead();
    nnb_aheadgame_t g = {};
    g.me = [] { return 0; };
    g.analyze = [](int) {};
    a.game = &g;
    tspritetype pictures[4] = {};
    tsprite = pictures;
    constexpr int victim = 186, piece = 187;
    sprite[victim].picnum = 907;
    sprite[victim].statnum = 4;
    sprite[victim].owner = sprite[piece].owner = -1;
    a.runFrom = 122;
    a.runTick = 132;
    a.haveWithout = false;
    ++a.runId;
    g_nnbAhead = 2;
    NNB_AheadDestroyed(victim, 0);
    g_nnbAhead = 1;
    NNB_AheadDestroyed(victim, 1);
    NNB_AheadDestroyed(0, 0);
    assert(!a.numTouched);

    // Both runs contain the rocket. Its local impact should still draw
    // pieces immediately, without a difference in the two input streams.
    NNB_AheadDestroyed(victim, 0);
    assert(a.numTouched == 1);
    NNB_ZpSpawn(piece);
    sprite[piece].statnum = 5;
    NNB_AheadCause(piece, victim);
    sprite[victim].statnum = MAXSTATUS;
    NNB_AheadRecord(a, 1, NNB_ZPF_ENVIRONMENT);
    assert(NNB_AheadBit(a.hide, victim));
    assert(a.numTs[1] == 1 && a.ts[1][0].t.owner == piece);

    // A replay from a delayed snapshot misses the rocket. Don't flash
    // the intact prop back in the gap before the match reaches the hit.
    ++a.runId;
    sprite[victim].statnum = 4;
    sprite[piece].statnum = MAXSTATUS;
    a.runFrom = 125;
    a.runTick = 135;
    NNB_AheadRecord(a, 1, NNB_ZPF_ENVIRONMENT);
    assert(NNB_AheadBit(a.hide, victim) && !a.numTs[1]);
    // An authoritative rejection must still be able to restore the prop.
    a.runFrom = 133;
    NNB_AheadRecord(a, 1, NNB_ZPF_ENVIRONMENT);
    assert(a.numTs[1] == 1 && a.ts[1][0].t.owner == victim);
    sprite[victim] = sprite[piece] = {};
    tsprite = nullptr;
    a.game = nullptr;
    g_nnbAhead = 0;
    NNB_AheadReset();
    g_nnbAhead = 1;
}

static void checkRecycledBreakable()
{
    g_nnbAhead = 0;
    NNB_AheadReset();
    auto &a = NNB_Ahead();
    nnb_aheadgame_t g = {};
    g.me = [] { return 0; };
    a.game = &g;
    a.runFrom = 100;
    a.runTick = 106;
    a.haveWithout = true;
    constexpr int lamp = 184, debris = 185;
    sprite[lamp].picnum = 4816;
    sprite[lamp].statnum = 2;
    sprite[debris].statnum = MAXSTATUS;
    sprite[lamp].owner = sprite[debris].owner = -1;

    // Absent input leaves the lamp alive. Both runs allocate something
    // unrelated in an empty slot. Neither owns that new effect.
    ++a.runId;
    g_nnbAhead = 2;
    NNB_ZpSpawn(debris);
    sprite[debris].statnum = 4;
    NNB_AheadNoteWithout(a, 1);
    ++a.runId;
    g_nnbAhead = 1;
    NNB_ZpSpawn(debris);
    NNB_ZpSpawn(lamp);
    sprite[lamp].picnum = 3201;
    sprite[lamp].statnum = 4;
    NNB_AheadRecord(a, 1, NNB_ZPF_ENVIRONMENT);
    assert(NNB_AheadBit(a.hide, lamp) && !NNB_AheadBit(a.ours, lamp));
    assert(!NNB_AheadBit(a.hide, debris) && a.numTouched == 1);
    // A real allocation releases the old occupant even before the next
    // prediction pass. Do not lose the new object's first frame.
    g_nnbAhead = 0;
    NNB_ZpSpawn(lamp);
    assert(!NNB_AheadBit(a.hide, lamp) && !a.numTouched);
    sprite[lamp] = sprite[debris] = {};
    a.game = nullptr;
    NNB_AheadReset();
    g_nnbAhead = 1;
}

static void checkZeroPingFields()
{
    int const all = NNB_ZPF_HITSCAN | NNB_ZPF_PROJECTILES | NNB_ZPF_ENVIRONMENT;
    for (auto word : { "all", "On", "true", "YES", "full", "hitscan+projectiles,environment" })
        assert(NNB_ZpFieldsParse(word) == all);
    for (auto word : { "off", "False", "no", "none" })
        assert(NNB_ZpFieldsParse(word) == 0);
    assert(NNB_ZpFieldsParse("hitscan") == NNB_ZPF_HITSCAN);
    assert(NNB_ZpFieldsParse("projectiles+env") == NNB_ZPF_MATCH);
    assert(NNB_ZpFieldsParse("--net") < 0);
    assert(NNB_ZpFieldsParse(nullptr) < 0);

    // The host sends only the two shared bits. A player can still opt out.
    g_nnbZeroPing = NNB_ZpFieldsParse("on");
    auto const stamp = NNB_ZpMatchStamp();
    assert(stamp == 3);
    NNB_ZpMatchPlayed(stamp);
    assert(NNB_ZpShown() == all);
    g_nnbZeroPing = 0;
    assert(!NNB_ZpShown() && !NNB_ZpMatchStamp());
    g_nnbZeroPing = NNB_ZPF_HITSCAN;
    assert(!NNB_ZpMatchStamp());
    NNB_ZpMatchPlayed(0);
    assert(NNB_ZpShown() == NNB_ZPF_HITSCAN);
    g_nnbZeroPing = NNB_ZPF_ALL;
    NNB_ZpMatchPlayed(stamp);
}

int main()
{
    checkZeroPingFields();
    // Both ahead passes can preview the same shot several times between
    // network ticks. Only the match tick belongs in the rewind trace.
#if defined(_WIN32)
    _putenv_s("NNB_REWINDLOG", "1");
#else
    setenv("NNB_REWINDLOG", "1", 1);
#endif
    g_nnbAhead = 0;
    assert(NNB_LogMatchShot());
    g_nnbAhead = 2;
    assert(!NNB_LogMatchShot());
    g_nnbAhead = 1;
    assert(!NNB_LogMatchShot());

    checkComparisonBudget();
    checkDelayedAttack();
    checkPredictedDestruction();
    checkRecycledBreakable();
    checkLaunch();
    checkSkippedMovement();
    checkRetimedMovement();
    checkDelayedVolley();
    checkSnapshotFlight();
    checkGuidedFlight();
    checkPickupView();
    checkTrainHandover();
    checkTrainLaunch();
    checkTrainImpact();
    checkTrails();
    sprite[3].picnum = 42;
    nnb_zppoint_t portal[2] = { { 100, 100, 1000, 1, 0 }, { 101, 100, 1001, 2, 0 } };
    NNB_ZpCatchUpPath(3, 5, portal, 2, 100);
    assert(g_nnbZp.catchup[0].pathCount == 2);
    assert(g_nnbZp.catchup[0].path[1].snap == 1);
    nnb_zppoint_t const beforePortal = NNB_ZpPathSample(g_nnbZp.catchup[0].path, 2, 32768);
    assert(beforePortal.sect == linkedA);
    assert(beforePortal.x == portal[0].x);
    auto const crossed = NNB_ZpPathSample(g_nnbZp.catchup[0].path, 2, 65536);
    assert(crossed.sect == linkedB && crossed.x == portal[1].x);

    sprite[4].picnum = 43;
    nnb_zppoint_t ordinary[2] = { { 100, 100, 1000, 3, 0 }, { 300, 100, 1001, 4, 0 } };
    NNB_ZpCatchUpPath(4, 6, ordinary, 2, 100);
    assert(g_nnbZp.catchup[1].pathCount == 2);
    assert(g_nnbZp.catchup[1].path[1].snap == 0);
    nnb_zppoint_t const betweenOrdinary = NNB_ZpPathSample(g_nnbZp.catchup[1].path, 2, 32768);
    assert(betweenOrdinary.sect == ordinary[1].sect);
    assert(betweenOrdinary.x == 200);
    // At 2 units/ms the remote missile is already 200 units ahead. Its
    // picture should cover this gap continuously and meet the moving target.
    for (int ms = 0; ms <= 100; ++ms)
    {
        nnb_zppoint_t const target = { 300 + 2 * ms, 100, 1001, 4, 0 };
        auto const point = NNB_ZpCatchPose(g_nnbZp.catchup[1], target, ms);
        assert(abs(point.x - (100 + 4 * ms)) <= 1);
    }

    // A projectile can cross two stacked sectors in one move step. The end
    // sectors are not direct YAX neighbors, but the linked-room chain marks
    // the coordinate-frame change as a snap.
    sprite[5].picnum = 44;
    nnb_zppoint_t multiHop[2] = { { 100, 100, 1000, 0, 0 }, { 101, 100, 1001, 2, 0 } };
    NNB_ZpCatchUpPath(5, 7, multiHop, 2, 100);
    assert(g_nnbZp.catchup[2].pathCount == 2);
    assert(g_nnbZp.catchup[2].path[1].snap == 1);

    // Connected YAX planes use a single coordinate system. A real
    // upward step can cross both floors and must show the middle room.
    rooms[0].ceilingz = rooms[1].floorz = 1024;
    rooms[1].ceilingz = rooms[2].floorz = 0;
    nnb_zppoint_t const vertical[] = { {0, 0, 1536, 0, 0}, {400, 0, -512, 2, 1} };
    auto mid = NNB_ZpPathSample(vertical, 2, 32768);
    assert(mid.x == 200 && mid.z == 512 && mid.sect == 1);
    assert(NNB_ZpPathSample(vertical, 2, 8192).sect == 0);
    assert(NNB_ZpPathSample(vertical, 2, 57344).sect == 2);
    nnb_zppoint_t down;
    assert(NNB_ZpLinkSample(vertical[1], vertical[0], 32768, down));
    assert(down.x == 200 && down.z == 512 && down.sect == 1);
    tspritetype a = {}, b = {};
    a.z = 1536;
    b.x = 400;
    b.z = -512;
    assert(NNB_AheadClearFlight(a, b) && b.sectnum == 2 && b.x == 400 && b.z == -512);
    a.sectnum = b.sectnum;
    assert(NNB_AheadClearFlight(b, a) && a.sectnum == 0 && a.z == 1536);
    rooms[1].floorz = 2048;  // no shared plane
    assert(!NNB_ZpLinkSample(vertical[0], vertical[1], 32768, down));
    rooms[1].floorz = 1024;

    // Blood's E1M1 mortuary uses paired link sprites and translated rooms.
    g_nnbZp.linkedRooms = [](int16_t from, int cf, nnb_zppoint_t const &, nnb_zplink_t *link) {
        if (link) *link = { 512, 512, -8192, -12288 };
        return from == 3 && cf == YAX_CEILING ? 4 : -1;
    };
    NNB_ZpCatchUpPath(6, 8, ordinary, 2, 100);
    auto const &linked = g_nnbZp.catchup[3];
    assert(linked.path[1].snap);
    assert(NNB_ZpCatchPose(linked, ordinary[1], 49).sect == 3);
    assert(NNB_ZpCatchPose(linked, ordinary[1], 50).sect == 4);
    assert(NNB_ZpCatchPose(linked, ordinary[1], 100).x == ordinary[1].x);
    nnb_zppoint_t const room[] = { {9700,39628,-7520,3,0}, {10212,39542,-14454,4,1} };
    auto lower = NNB_ZpPathSample(room, 2, 8192);
    assert(lower.sect == 3 && lower.x == 9700 && lower.y == 39553);
    auto upper = NNB_ZpPathSample(room, 2, 32768);
    assert(upper.sect == 4 && upper.x == 10212 && upper.y == 39841 && upper.z == -13035);
    tspritetype t = {};
    t.x = room[1].x, t.y = room[1].y, t.z = room[1].z, t.sectnum = room[1].sect;
    NNB_AheadPose(t, room[0].x, room[0].y, room[0].z, room[0].sect, 32768);
    assert(t.sectnum == upper.sect && t.x == upper.x && t.y == upper.y && t.z == upper.z);

    // The next input can arrive after the rocket has cleared the link.
    // Carry the 598-unit step, not the 86-unit coordinate difference.
    t.x = room[1].x, t.y = room[1].y, t.z = room[1].z, t.sectnum = room[1].sect;
    NNB_AheadPose(t, room[0].x, room[0].y, room[0].z, room[0].sect, 98304);
    assert(t.sectnum == 4 && t.x == 10212 && t.y == 39243 && t.z == -15873);
    // Both samples are still below the ceiling. At this point on the
    // visual clock, extrapolating one more step crosses into room 4.
    a.x = 9700, a.y = 39628, a.z = -7520, a.sectnum = 3;
    b.x = 9700, b.y = 39030, b.z = -10358, b.sectnum = 3;
    auto blocked = b;
    wallX = 10000;
    assert(!NNB_AheadClearFlight(a, blocked)); // wall in the destination
    wallX = INT32_MAX;
    assert(NNB_AheadClearFlight(a, b));
    assert(b.sectnum == 4 && b.x == 10212 && b.y == 39542 && b.z == -14454);
    nnb_zppoint_t sample;
    assert(NNB_ZpLinkSample({9700,39628,-8192,3,0}, room[1], 32768, sample));
    assert(sample.sect == 4 && sample.z == -13371);
    // No transform for an unrelated teleport. Never project its offset.
    t.x = 8100, t.y = 900, t.z = 1001, t.sectnum = 2;
    NNB_AheadPose(t, 100, 100, 1000, 1, 98304);
    assert(t.x == 8100 && t.y == 900 && t.z == 1001 && t.sectnum == 2);
}
