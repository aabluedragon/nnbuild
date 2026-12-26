// NNBuild: what this player does to the world, shown at once (zero ping):
// Shadow Warrior's part of the match run ahead (glue/nnbahead.h, which says
// how it works). The state kept and taken back is the one a player of the
// match takes from the host (SW_NetAheadSave / SW_NetAheadRestore,
// latejoin.cpp); a tick of a run is the match's (SW_AheadMoveThings,
// player.cpp), with the inputs below. In a run nothing is heard or said
// (SW_NetResyncRerun, sounds.cpp), and nothing of this computer's own is
// changed (player.cpp).
//
// On a vehicle or a turret (a sector object) the view is the match's: the
// prediction does not follow it (predict.cpp). There it is the run's, the
// view this player's newest inputs give (SW_AheadView, drawscreen): the
// turret turns when the player turns it, with the world as the run has it.

#include "build.h"
#include "compat.h"
#include "names2.h"
#include "panel.h"
#include "nnbzeroping.h"
#include "game.h"
#include "tags.h"
#include "network.h"
#include "player.h"
#include "sprite.h"
#include "latejoin.h"
#include "demo.h"

bool Net_Async(void);                               // network.cpp
bool SW_PlayAheadSound(int num, int i, int x, int y, int z);   // sounds.cpp
extern SWBOOL QuitFlag;                              // game.cpp
void analyzesprites(int viewx, int viewy, int viewz, SWBOOL mirror);   // draw.cpp

// A player's input in the tick being run ahead: as far as this computer has
// the player's inputs (this player's own in the run, not in the run without
// it), none after them: standing, looking where its last input looked.
// Nothing in it that is not the game's: pausing, quitting.
void SW_NetAheadInput(int pnum, SW_PACKET *out)
{
    PLAYERp const pp = Player + pnum;
    int32_t const tick = (int32_t)movefifoplc;
    int32_t const end = (int32_t)pp->movefifoend;
    bool const own = pnum == myconnectindex;
    if ((own && g_nnbAhead != 1) || tick >= end)
    {
        int32_t const last = min(tick, end) - 1;
        SW_PACKET const &was = pp->inputfifo[(last >= 0 ? last : 0) & (MOVEFIFOSIZ - 1)];
        *out = {};
        out->q16ang = SW_InputAng(&was);
        out->q16horiz = was.q16horiz;
        return;
    }
    *out = pp->inputfifo[tick & (MOVEFIFOSIZ - 1)];
    out->bits &= ~(BIT(SK_PAUSE) | BIT(SK_QUIT_GAME) | BIT(SK_MESSAGE));
    if (own)
        SW_InputSetRewind(out, 0);
}

// Camera and controlled object at the two ends of the last predicted tick.
struct AheadView
{
    bool have;
    int x, y, z;
    fix16_t q16ang, q16horiz;
    short sect;
    bool onObject;
    SECTOR_OBJECT const *control;
    bool remote;
    int fixedAngle;
    int targetX, targetY;
    int bob;
};
static AheadView s_view[2];
static bool s_switching;

// A train can reach us before the server sees our next step. Start sampling
// while it approaches so both ends of that step include the moving floor.
static SECTOR_OBJECT const *Ahead_Train(PLAYERp pp)
{
    if (pp->sop_riding)
        return pp->sop_riding;
    if (pp->sop_control)
        return nullptr;
    for (auto const &so : SectorObject)
    {
        if (SO_EMPTY(&so) || !so.vel || TEST(so.flags, SOBJ_OPERATIONAL))
            continue;
        if (klabs(so.xmid - pp->posx) <= 4096 && klabs(so.ymid - pp->posy) <= 4096)
            return &so;
    }
    return nullptr;
}

static bool Ahead_WorldView()
{
    PLAYERp const pp = Player + myconnectindex;
    return (pp->sop_control && PredictionOn && NNB_ZpShown()) || ((NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) && Ahead_Train(pp));
}

// An automatic vehicle follows its track with or without the player's
// input, so it can be identical in both passes. Draw the walls on *both*
// sides of its portals and the attached sprites at the rider's tick.
static void Ahead_RecordObject(SECTOR_OBJECT const &so)
{
    auto &a = NNB_Ahead();
    for (int j = 0; j < so.num_sectors && j < MAX_SO_SECTOR; ++j)
    {
        int const i = so.sector[j];
        if ((unsigned)i >= (unsigned)numsectors)
            continue;
        NNB_AheadTouchGeometry(a, i);
    }
    for (int i : so.sp_num)
    {
        if (i < 0)
            break;
        if ((unsigned)i < MAXSPRITES && sprite[i].statnum < MAXSTATUS && !(sprite[i].cstat & 32768))
        {
            NNB_AheadTouchSprite(a, i);
            NNB_AheadSetBit(a.attached, i);
        }
    }
}

static void Ahead_Record(int stage, bool without)
{
    if (without)
        return;
    PLAYERp const pp = Player + myconnectindex;
    if (s_switching)
        pRecordWeaponSwitch(pp, stage);
    AheadView &v = s_view[stage];
    v.have = true;
    v.x = pp->posx, v.y = pp->posy, v.z = pp->posz;
    v.q16ang = pp->q16ang, v.q16horiz = pp->q16horiz;
    v.sect = pp->cursectnum;
    auto const *train = (NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) ? Ahead_Train(pp) : nullptr;
    v.control = NNB_ZpShown() ? pp->sop_control : nullptr;
    if (train)
        Ahead_RecordObject(*train);
    // Compare passes can agree on individual walls, particularly around
    // the pivot of a turn. Move the entire vehicle and its attachments
    // together, including the point a remote camera is tracking.
    if (v.control && v.control != train)
        Ahead_RecordObject(*v.control);
    v.remote = v.control && pp->sop_remote && pp->remote_sprite;
    if (v.remote)
    {
        v.fixedAngle = TEST_BOOL1(pp->remote_sprite) ? pp->remote_sprite->ang : -1;
        v.targetX = pp->sop_remote->xmid;
        v.targetY = pp->sop_remote->ymid;
    }
    v.onObject = train || v.control;
    v.bob = pp->bob_amt + pp->bob_z;
}

// Movement in an SW_PACKET is already in map coordinates. Project it
// from the direction the car reached with the preceding inputs, instead
// of steering by a body the walking predictor deliberately leaves still.
fix16_t SW_AheadHeading(PLAYERp pp)
{
    auto const &a = NNB_Ahead();
    auto const &v = s_view[1];
    if (a.shown && v.have && v.control && v.control == pp->sop_control && a.runTo >= (int32_t)movefifoplc)
        return v.q16ang;
    return pp->q16ang;
}

void SW_AheadRemote(int x, int y, fix16_t &angle)
{
    auto const &v0 = s_view[0], &v1 = s_view[1];
    if (!v1.remote)
        return;
    int const s = v0.remote && v0.control == v1.control ? NNB_Ahead().smooth : 65536;
    angle = v1.fixedAngle >= 0 ? fix16_from_int(v1.fixedAngle)
        : GetQ16AngleFromVect(NNB_AheadBlend(v0.targetX, v1.targetX, s) - x, NNB_AheadBlend(v0.targetY, v1.targetY, s) - y);
}

// From the view of the run: on a vehicle or a turret that this player's
// newest inputs move.
SWBOOL SW_AheadView(int *x, int *y, int *z, fix16_t *q16ang, fix16_t *q16horiz, short *sect, int &bob)
{
    auto const &a = NNB_Ahead();
    AheadView const &v0 = s_view[0], &v1 = s_view[1];
    PLAYERp const pp = Player + myconnectindex;
    // Keep using the same clock through boarding and dismounting. When the
    // newest input steps off the car the match can still be ten ticks back
    // on board. Switching then plays the last part of the ride twice.
    if (!a.drawing || !v0.have || !v1.have || !(pp->sop_riding || (pp->sop_control && NNB_ZpShown()) || v0.onObject || v1.onObject))
        return FALSE;
    int const s = a.smooth;
    {
        static bool const log = getenv("NNB_AHEADLOG") && atoi(getenv("NNB_AHEADLOG")) > 0;
        static unsigned n;
        if (log && !(n++ % 60))
            LOG_F(INFO, "Run ahead: the view on sector object %d is the run's: %d units, %d degrees (of 2048) further, smooth %d", (int)(Player[myconnectindex].sop_control ? Player[myconnectindex].sop_control - SectorObject : -1),
                  (int)ksqrt((uint32_t)((v1.x - v0.x) * (v1.x - v0.x) + (v1.y - v0.y) * (v1.y - v0.y))), (int)(fix16_to_int((((v1.q16ang + fix16_from_int(1024) - v0.q16ang) & 0x7FFFFFF) - fix16_from_int(1024)))), s);
    }
    *x = NNB_AheadBlend(v0.x, v1.x, s);
    *y = NNB_AheadBlend(v0.y, v1.y, s);
    *z = NNB_AheadBlend(v0.z, v1.z, s);
    bob = NNB_AheadBlend(v0.bob, v1.bob, s);
    fix16_t const turn = ((v1.q16ang + fix16_from_int(1024) - v0.q16ang) & 0x7FFFFFF) - fix16_from_int(1024);
    *q16ang = NORM_Q16ANGLE(v0.q16ang + (fix16_t)NNB_AheadBlend(0, turn, s));
    *q16horiz = NNB_AheadBlend(v0.q16horiz, v1.q16horiz, s);
    *sect = v1.sect;
    updatesectorz(*x, *y, *z, sect);
    if (*sect < 0)
        *sect = v1.sect;
    NNB_AheadViewFromRun();
    return TRUE;
}

// Where this player's view was drawn last (drawscreen).
static int s_viewX, s_viewY, s_viewZ;
void SW_AheadViewDrawn(int x, int y, int z) { s_viewX = x, s_viewY = y, s_viewZ = z; }

static bool Ahead_Save(void) { return SW_NetAheadSave(); }
static bool Ahead_Restore(void) { return SW_NetAheadRestore(); }
static int32_t Ahead_Tick(void) { return (int32_t)movefifoplc; }
static int32_t Ahead_InputEnd(void) { return (int32_t)Player[myconnectindex].movefifoend; }
static bool Ahead_RunTick(bool) { return SW_AheadMoveThings(); }

static int Ahead_Me(void)
{
    int const i = Player[myconnectindex].PlayerSprite;
    return (unsigned)i < MAXSPRITES && sprite[i].statnum != MAXSTATUS ? i : -1;
}

// The player whose body sprite <i> is.
static int Ahead_PlayerOf(int i)
{
    if ((unsigned)i >= MAXSPRITES || !User[i] || !User[i]->PlayerP)
        return -1;
    int const p = (int)(User[i]->PlayerP - Player);
    return (unsigned)p < MAX_SW_PLAYERS && Player[p].PlayerSprite == i ? p : -1;
}

// The vehicle or turret can also move the player's view.
static int Ahead_Intent(int32_t from, int32_t to)
{
    PLAYERp const pp = Player + myconnectindex;
    if (pp->sop_control)
        return NNB_AHEAD_WHY_KEYS;
    uint32_t const keys = BIT(SK_SHOOT) | BIT(SK_OPERATE) | BIT(SK_SPACE_BAR) | BIT(SK_INV_USE) | SK_INV_HOTKEY_MASK;
    bool moving = false;
    for (int32_t t = from; t < to; t++)
    {
        auto const &in = pp->inputfifo[t & (MOVEFIFOSIZ - 1)];
        if ((uint32_t)in.bits & keys)
            return NNB_AHEAD_WHY_KEYS;
        if (in.vel || in.svel || (in.bits & (BIT(SK_JUMP) | BIT(SK_CRAWL))))
            moving = true;
    }
    return moving ? NNB_AHEAD_WHY_MOVE : 0;
}

static bool Ahead_Nearby()
{
    PLAYERp const pp = Player + myconnectindex;
    for (int stat : { STAT_ITEM, STAT_ENEMY, STAT_ENEMY_SKIP4 })
        for (int i = headspritestat[stat]; i >= 0; i = nextspritestat[i])
            if (klabs(sprite[i].x - pp->posx) < 1280 && klabs(sprite[i].y - pp->posy) < 1280)
                return true;
    return false;
}

static void Ahead_Analyze(int ratio)
{
    int const keep = smoothratio;
    smoothratio = ratio;
    analyzesprites(s_viewX, s_viewY, s_viewZ, FALSE);
    smoothratio = keep;
}

static bool Ahead_PlaySound(int num, int i, int32_t x, int32_t y, int32_t z, int) { return SW_PlayAheadSound(num, i, x, y, z); }

// Another player stood still in the run: only its death is shown from it.
static bool Ahead_MayShow(int i)
{
    if (sprite[i].statnum < STAT_PLAYER0 || sprite[i].statnum > STAT_PLAYER_UNDER0 + MAX_SW_PLAYERS_REG)
        return true;
    short p;
    TRAVERSE_CONNECT(p)
        if (Player[p].PlayerSprite == i || Player[p].PlayerUnderSprite == i)
            return TEST(Player[p].Flags, PF_DEAD) != 0;
    return true;
}

// What flies (a missile, as the match moves it on by the shooter's lag,
// weapon.cpp) and a sticky bomb that stuck.
static bool Ahead_IsProjectile(int i)
{
    int const stat = sprite[i].statnum;
    return ((stat == STAT_MISSILE || stat == STAT_MISSILE_SKIP4) && sprite[i].xvel > 0) || stat == STAT_MINE_STUCK;
}

// The game's own of a sprite that tells it changed: its health, what it does.
static uint64_t Ahead_SpriteHash(int i, uint64_t h)
{
    USERp const u = User[i];
    if (!u)
        return h;
    // Hash only defined bytes. The padding around the pointers and after
    // WaitTics in a temporary struct varied between the two runs.
    intptr_t const own[] = { (intptr_t)u->Health, (intptr_t)u->Flags, (intptr_t)u->Flags2,
                             (intptr_t)u->State, (intptr_t)u->ActorActionFunc, (intptr_t)u->WaitTics };
    return NNB_AheadHashBytes(&own, sizeof(own), h);
}

// The others' inputs come with the host's ticks: the sum of their counts.
static uint32_t Ahead_InputsSeen(void)
{
    uint32_t n = 0;
    for (int p = 0; p < MAX_SW_PLAYERS; p++)
        if (p != myconnectindex)
            n += Player[p].movefifoend;
    return n;
}

static nnb_aheadstep_t Ahead_LaunchStep(int i)
{
    auto const *u = User[i];
    if (!u || (sprite[i].statnum != STAT_MISSILE && sprite[i].statnum != STAT_MISSILE_SKIP4))
        return {};
    // WeaponOperate creates missiles after SpriteControl. A star created
    // on a movement tick waits for the entire next skip cycle. Its velocity
    // comes from move_missile, which integrates change * numtics / 8.
    int const delay = sprite[i].statnum == STAT_MISSILE_SKIP4 ? 4 - MoveSkip4 : 2 - MoveSkip2;
    return { { (u->xchange * synctics) >> 3, (u->ychange * synctics) >> 3, (u->zchange * synctics) >> 3 }, delay };
}

static nnb_aheadgame_t const g_swAhead = {
    Ahead_Save, Ahead_Restore, Ahead_Tick, Ahead_InputEnd, Ahead_RunTick, Ahead_Me, Ahead_Intent, Ahead_Nearby, Ahead_Analyze, Ahead_PlaySound,
    nullptr, nullptr, Ahead_MayShow, Ahead_IsProjectile, Ahead_SpriteHash, Ahead_Record, Ahead_PlayerOf, Ahead_InputsSeen,
    nullptr, 120 / synctics, nullptr, Ahead_LaunchStep, Ahead_WorldView,
    [](int32_t tick, int32_t end) {
        return NNB_StreamCatchingUp(tick, Player[connecthead].movefifoend, end, g_lag.jitter);
    },
    nullptr,
};

// Right after a picture (the main loop): the second part of a run.
void SW_NetAheadAfterPicture(void) { NNB_AheadAfterPicture(g_swAhead); }

void SW_NetAheadFrame(void)
{
    PLAYERp const pp = Player + myconnectindex;
    if (!CommEnabled || numplayers < 2 || myconnectindex == connecthead || !Net_Async()
        || SW_DemoWatching() || ExitLevel || QuitFlag || PedanticMode || PlayerSpectates(pp) || Ahead_Me() < 0)
    {
        NNB_AheadReset();
        s_view[0].have = s_view[1].have = false;
        return;
    }
    if (GamePaused || SW_NetResyncQuiet())
    {
        NNB_AheadHold();
        return;
    }
    s_switching = pWeaponSwitchPending(pp);
    NNB_AheadFrame(g_swAhead, NNBAheadPhase::BeforeDraw, s_switching || (PredictionOn && pp->sop_control && NNB_ZpShown()));
}
