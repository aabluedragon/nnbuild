// Regression tests for attack timing and projectile catch-up across direct
// and multi-hop YAX/TROR transitions. Close samples still snap at the portal.
// An ordinary sector change keeps normal easing.
#include "build.h"
#include "nnbzeroping.h"

#include <assert.h>

int16_t numsectors = 5;
static sectortype rooms[5]{};
sectortype *sector = rooms;
int32_t getceilzofslopeptr(usectorptr_t s, int32_t, int32_t) { return s->ceilingz; }
int32_t getflorzofslopeptr(usectorptr_t s, int32_t, int32_t) { return s->floorz; }
static spritetype spriteStorage[MAXSPRITES] = {};
spritetype *sprite = spriteStorage;
nnb_zeroping_t g_nnbZp = {};
int g_nnbAhead = 1, g_nnbZeroPing = NNB_ZPF_ALL, g_nnbZpMatch = NNB_ZPF_ALL;
nnb_ahead_t *g_nnbAheadState;

void updatesectorz(int32_t, int32_t, int32_t, int16_t *) {}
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

static void checkComparisonBudget()
{
    auto &a = NNB_Ahead();
    assert(!NNB_AheadRetryAction(a, 0));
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
    assert(NNB_AheadRetryAction(a, 22) && NNB_AheadRetryAction(a, 24));
    assert(!NNB_AheadRetryAction(a, 21));
    assert(!NNB_AheadRetryAction(a, 22 + NNB_AHEAD_CARRY));
    a.actionUntil = 21;
    assert(!NNB_AheadRetryAction(a, 23));
    a.halfInputEnd = 22;
    a.deferredInputEnd = -1;
    a.half = a.haveWithout = true;
    NNB_AheadDiscardHalf(a);
    assert(!a.half && !a.haveWithout && a.splitInterrupted && a.deferredInputEnd == -1);
    a.splitInterrupted = false;
    a.actionUntil = -1;
    a.deferredInputEnd = -1;
    assert(!NNB_AheadRetryAction(a, 23));
    game.worldView = [] { return true; };
    assert(!budget(23));
    game.worldView = nullptr;
    assert(!budget(21 + NNB_AHEAD_CARRY) && !budget(20));
    a.runInputEnd = -1;
    a.avgMs = 0;
}

int main()
{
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
    checkLaunch();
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
    rooms[1].floorz = 2048;  // no shared plane
    assert(!NNB_ZpLinkSample(vertical[0], vertical[1], 32768, down));
    rooms[1].floorz = 1024;

    // Blood's E1M1 mortuary uses paired link sprites and translated rooms.
    g_nnbZp.linkedRooms = [](nnb_zppoint_t const &from, nnb_zppoint_t const &to, nnb_zplink_t *link) {
        if (link) *link = { 512, 512, -8192, -12288 };
        return from.sect == 3 && to.sect == 4;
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
    nnb_zppoint_t sample;
    assert(NNB_ZpLinkSample({9700,39628,-8192,3,0}, room[1], 32768, sample));
    assert(sample.sect == 4 && sample.z == -13371);
    // No transform for an unrelated teleport. Never project its offset.
    t.x = 8100, t.y = 900, t.z = 1001, t.sectnum = 2;
    NNB_AheadPose(t, 100, 100, 1000, 1, 98304);
    assert(t.x == 8100 && t.y == 900 && t.z == 1001 && t.sectnum == 2);
}
