// NNBuild: what this player does to the world, shown at once (zero ping):
// Blood's part of the match run ahead (glue/nnbahead.h, which says how it
// works). The runs themselves are in network.cpp: the state kept and taken
// back (netAheadSave / netAheadRestore), a run's inputs and its ticks
// (netAheadTick: ProcessFrame, blood.cpp). In a run nothing is heard or said:
// the sounds the game starts go to NNB_AheadHeard (sfx.cpp), its messages to
// NNB_AheadQuote (view.cpp), and the picture's own records are left alone
// (view.h).

#include "build.h"
#include "compat.h"
#include "common_game.h"
#include "actor.h"
#include "blood.h"
#include "db.h"
#include "globals.h"
#include "gameutil.h"
#include "network.h"
#include "player.h"
#include "sfx.h"
#include "view.h"
#include "nnbzeroping.h"

void viewAheadMessageShow(int nId);   // view.cpp

static bool Ahead_Save(void) { return netAheadSave(); }
static bool Ahead_Restore(void) { return netAheadRestore(); }
static int32_t Ahead_Tick(void) { return netAheadTickNow(); }
static int32_t Ahead_InputEnd(void) { return netAheadInputEnd(); }
static bool Ahead_RunTick(bool bMine) { return netAheadTick(bMine); }

static int Ahead_Me(void)
{
    return gMe && gMe->pSprite ? gMe->pSprite->index : -1;
}

// The player whose body sprite <i> is.
static int Ahead_PlayerOf(int i)
{
    if ((unsigned)i >= kMaxSprites || !IsPlayerSprite(&sprite[i]))
        return -1;
    int const p = playerSlotFromType(sprite[i].type);
    return (unsigned)p < kMaxPlayers && gPlayer[p].pSprite == &sprite[i] ? p : -1;
}

// An item to take, an enemy to hurt or a thing to push.
static bool Ahead_Nearby()
{
    int const nMe = Ahead_Me();
    if (nMe < 0)
        return false;
    spritetype const &at = sprite[nMe];
    for (int nStat : { kStatItem, kStatDude, kStatThing })
        for (int i = headspritestat[nStat]; i >= 0; i = nextspritestat[i])
            if (i != nMe && klabs(sprite[i].x - at.x) < 1280 && klabs(sprite[i].y - at.y) < 1280)
                return true;
    return false;
}

// The game's sprite pass, from where this player stands, the tick finished.
// (The angle it keeps for the picture stays the picture's.)
static void Ahead_Analyze(int smoothratio)
{
    spritetype const *const pSprite = gMe->pSprite;
    fix16_t const nCameraAng = gCameraAng;
    viewProcessSprites(pSprite->x, pSprite->y, gMe->zView, fix16_to_int(gMe->q16ang), smoothratio);
    gCameraAng = nCameraAng;
}

static bool Ahead_PlaySound(int num, int i, int32_t x, int32_t y, int32_t z, int sect) { return sfxPlayAhead(num, i, x, y, z, sect); }

static void Ahead_ShowQuote(int num) { viewAheadMessageShow(num); }

// Blood's owner of a sprite (a player's own is its slot).
static int Ahead_OwnerOf(int i) { return actSpriteOwnerToSpriteId(&sprite[i]); }

// Another player stood still in the run: only its death is shown from it.
static bool Ahead_MayShow(int i)
{
    if (!IsPlayerSprite(&sprite[i]))
        return true;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gPlayer[p].pSprite == &sprite[i])
            return gPlayer[p].pXSprite && gPlayer[p].pXSprite->health == 0;
    return true;
}

// What flies: a missile, or a thing thrown, as the match moves it on by the
// shooter's lag (weapon.cpp, WeaponCatchUp).
static bool Ahead_IsProjectile(int i)
{
    return sprite[i].statnum == kStatProjectile || (sprite[i].statnum == kStatThing && (xvel[i] | yvel[i] | zvel[i]));
}

// The game's own data of a sprite: its xsprite (health, state, what it does).
static uint64_t Ahead_SpriteHash(int i, uint64_t h)
{
    int const nXSprite = sprite[i].extra;
    if (nXSprite > 0 && nXSprite < kMaxXSprites)
        h = NNB_AheadHashBytes(&xsprite[nXSprite], sizeof(XSPRITE), h);
    return NNB_AheadHashBytes(&xvel[i], sizeof(xvel[i]), NNB_AheadHashBytes(&yvel[i], sizeof(yvel[i]), NNB_AheadHashBytes(&zvel[i], sizeof(zvel[i]), h)));
}

// The others' inputs come with the host's ticks: the sum of their counts.
static uint32_t Ahead_InputsSeen(void)
{
    uint32_t n = 0;
    for (int p = 0; p < kMaxPlayers; p++)
        if (p != myconnectindex)
            n += (uint32_t)gNetFifoHead[p];
    return n;
}

// Blood's stacked rooms can be translated by CheckLink. Even two nearby
// endpoints can be on opposite sides of such a link.
static int Ahead_LinkedRooms(int16_t from, int cf, nnb_zppoint_t const &point, nnb_zplink_t *transform)
{
    bool const down = cf == YAX_FLOOR;
    int const link = down ? gUpperLink[from] : gLowerLink[from];
    if ((unsigned)link >= MAXSPRITES || (unsigned)sprite[link].owner >= MAXSPRITES)
        return -1;
    auto const &a = sprite[link], &b = sprite[a.owner];
    if ((unsigned)b.sectnum >= (unsigned)numsectors)
        return -1;
    if (!transform || (point.sect != from && point.sect != b.sectnum))
        return b.sectnum;
    // Mirror CheckLink(spritetype*) without moving a simulation sprite.
    transform->dx = b.x - a.x;
    transform->dy = b.y - a.y;
    int const x = point.sect == from ? point.x : point.x - transform->dx;
    int const y = point.sect == from ? point.y : point.y - transform->dy;
    int const tx = x + transform->dx, ty = y + transform->dy;
    transform->entryZ = a.type == (down ? kMarkerUpLink : kMarkerLowLink) ? a.z
        : down ? getflorzofslope(from, x, y) : getceilzofslope(from, x, y);
    transform->exitZ = b.type == (down ? kMarkerLowLink : kMarkerUpLink) ? b.z
        : down ? getceilzofslope(b.sectnum, tx, ty) : getflorzofslope(b.sectnum, tx, ty);
    return b.sectnum;
}

static nnb_aheadgame_t const g_blAhead = {
    Ahead_Save, Ahead_Restore, Ahead_Tick, Ahead_InputEnd, Ahead_RunTick, Ahead_Me, netAheadIntent, Ahead_Nearby, Ahead_Analyze, Ahead_PlaySound,
    Ahead_ShowQuote, Ahead_OwnerOf, Ahead_MayShow, Ahead_IsProjectile, Ahead_SpriteHash, nullptr, Ahead_PlayerOf, Ahead_InputsSeen,
    nullptr, kTicsPerSec, Ahead_LinkedRooms, nullptr, nullptr,
    [](int32_t tick, int32_t end) {
        return NNB_StreamCatchingUp(tick, gNetFifoHead[connecthead], end, gNetLag.jitter);
    },
    nullptr,
};

// Right after a picture (the main loop): the second part of a run.
void netAheadAfterPicture(void) { NNB_AheadAfterPicture(g_blAhead); }

// gib.cpp: sprite <nSprite> is a piece of <nFrom> (glue/nnbahead.h, NNB_AheadCause).
void netAheadCause(int nSprite, int nFrom) { NNB_AheadCause(nSprite, nFrom); }
// Around a callback of sprite <nSprite>'s own (eventq.cpp, seq.cpp): what it
// makes is of that sprite's making (a fireball's flames, glue/nnbzeroping.h).
int netAheadCauseBegin(int nSprite) { return NNB_ZpCauseBegin(nSprite); }
void netAheadCauseEnd(int nWas) { NNB_ZpCauseEnd(nWas); }

// Once a picture, before it is drawn (viewDrawScreen).
void netAheadFrame(bool beforeDraw)
{
    if (netAheadNotNow())
    {
        NNB_AheadReset();
        return;
    }
    if (gPaused || netAheadHold())
    {
        NNB_AheadHold();
        return;
    }
    NNB_AheadFrame(g_blAhead, beforeDraw ? NNBAheadPhase::BeforeDraw : NNBAheadPhase::Input);
}
