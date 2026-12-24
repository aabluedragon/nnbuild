// Regression test for projectile catch-up across direct and multi-hop
// YAX/TROR transitions. The close samples must still snap at the portal, and
// an ordinary non-YAX sector change must keep normal easing.
#include "build.h"
#include "nnbzeroping.h"

#include <assert.h>

int16_t numsectors = 5;
static spritetype spriteStorage[MAXSPRITES] = {};
spritetype *sprite = spriteStorage;
nnb_zeroping_t g_nnbZp = {};

static int const linkedA = 1, linkedB = 2;

uint32_t timerGetTicks(void) { return 100; }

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

int main()
{
    sprite[3].picnum = 42;
    nnb_zppoint_t portal[2] = { { 100, 100, 1000, 1, 0 }, { 101, 100, 1001, 2, 0 } };
    NNB_ZpCatchUpPath(3, 5, portal, 2, 100);
    assert(g_nnbZp.catchup[0].pathCount == 2);
    assert(g_nnbZp.catchup[0].path[1].snap == 1);
    nnb_zppoint_t const beforePortal = NNB_ZpPathSample(g_nnbZp.catchup[0].path, 2, 32768);
    assert(beforePortal.sect == linkedA);
    assert(beforePortal.x == portal[0].x);

    sprite[4].picnum = 43;
    nnb_zppoint_t ordinary[2] = { { 100, 100, 1000, 3, 0 }, { 300, 100, 1001, 4, 0 } };
    NNB_ZpCatchUpPath(4, 6, ordinary, 2, 100);
    assert(g_nnbZp.catchup[1].pathCount == 2);
    assert(g_nnbZp.catchup[1].path[1].snap == 0);
    nnb_zppoint_t const betweenOrdinary = NNB_ZpPathSample(g_nnbZp.catchup[1].path, 2, 32768);
    assert(betweenOrdinary.sect == ordinary[1].sect);
    assert(betweenOrdinary.x == 200);

    // A projectile can cross two stacked sectors in one move step. The end
    // sectors are not direct YAX neighbors, but the linked-room chain marks
    // the coordinate-frame change as a snap.
    sprite[5].picnum = 44;
    nnb_zppoint_t multiHop[2] = { { 100, 100, 1000, 0, 0 }, { 101, 100, 1001, 2, 0 } };
    NNB_ZpCatchUpPath(5, 7, multiHop, 2, 100);
    assert(g_nnbZp.catchup[2].pathCount == 2);
    assert(g_nnbZp.catchup[2].path[1].snap == 1);
}
