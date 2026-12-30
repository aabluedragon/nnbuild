// NNBuild: what this player does to the world, shown at once (zero ping):
// PowerSlave's (Exhumed's) part of the match run ahead (glue/nnbahead.h, which
// says how it works). The runs themselves are in nnbnet.cpp: the state kept
// and taken back (ExNet_AheadSave / ExNet_AheadRestore), a run's inputs and
// its ticks (ExNet_AheadTick: GameMoveAhead, exhumed.cpp). In a run nothing
// is heard or said: the sounds the game starts go to NNB_AheadHeard
// (sound.cpp), its messages nowhere (status.cpp).

#include "compat.h"
#include "build.h"
#include "engine.h"
#include "exhumed.h"
#include "input.h"
#include "player.h"
#include "names.h"
#include "sound.h"
#include "status.h"
#include "nnbnet.h"
#include "light.h"
#include "runlist.h"
#include "snake.h"
#include "nnbzeroping.h"

static bool Ahead_Save(void) { return ExNet_AheadSave(); }
static bool Ahead_Restore(void) { return ExNet_AheadRestore(); }
static int32_t Ahead_Tick(void) { return ExNet_AheadTickNow(); }
static int32_t Ahead_InputEnd(void) { return ExNet_AheadInputEnd(); }
static bool Ahead_RunTick(bool mine)
{
    if (!ExNet_AheadTick(mine))
        return false;
    if (mine)
        SoundPredictSnakes(ExNet_AheadTickNow());
    return true;
}

static int Ahead_Me(void)
{
    int const i = PlayerList[nLocalPlayer].nSprite;
    return (unsigned)i < (unsigned)kMaxSprites ? i : -1;
}

static bool Ahead_Nearby()
{
    int const me = Ahead_Me();
    if (me < 0)
        return false;
    spritetype const &at = sprite[me];
    for (int i = 0; i < kMaxSprites; i++)
        if (i != me && sprite[i].statnum > 0 && sprite[i].statnum < MAXSTATUS && sprite[i].statnum != 100 && sprite[i].lotag > 0
            && klabs(sprite[i].x - at.x) < 1280 && klabs(sprite[i].y - at.y) < 1280)
            return true;
    return false;
}

static void Ahead_Analyze(int smoothratio) { View_AheadAnalyze(smoothratio); }

static bool Ahead_PlaySound(int num, int i, int32_t x, int32_t y, int32_t z, int sect) { return ExSound_PlayAhead(num, i, x, y, z, sect); }

// Another player stood still in the run: only its death is shown from it.
// (Players are of list 100; a player's double under water too.)
static bool Ahead_MayShow(int i)
{
    // The local floor marker is part of the player view. Showing the
    // comparison run's copy here can put a second circle in front of it.
    if (i == nPlayerFloorSprite[nLocalPlayer] && sprite[i].statnum == 0 && sprite[i].picnum == kTile3571 + PlayerColourIndex(nLocalPlayer))
        return false;
    if (sprite[i].statnum != 100)
        return true;
    for (int p = 0; p < kMaxPlayers; p++)
        if (PlayerList[p].nSprite == i)
            return PlayerList[p].nHealth <= 0;
    return false;
}

// What flies: a bullet (list 200), as the match moves it on by the shooter's
// lag (bullet.cpp, Bullet_CatchUp); a thrown grenade (201, grenade.cpp) and
// the cobra staff's snake (202, snake.cpp). (Those two were left to the
// match: drawn a round trip late, and a step a tick, as the match draws.)
static bool Ahead_IsProjectile(int i) { return sprite[i].statnum >= 200 && sprite[i].statnum <= 202; }
// Whose a sprite is: its owner, but for the snake's sprites, whose owner is a
// record of the run list (snake.cpp, BuildSnake): the player who fired it.
static int Ahead_OwnerOf(int i)
{
    int const o = sprite[i].owner;
    // Chunks belong to a run record. Their source sprite is recorded
    // explicitly by the death sequence.
    if ((unsigned)o < kMaxRuns && RunData[o].nRef == kRunCreatureChunk && RunData[o].nVal == i)
        return -1;
    if (sprite[i].statnum == 202 && (unsigned)o < kMaxRuns && RunData[o].nRef == kRunSnake)
    {
        int const nSnake = RunData[o].nVal >> 8;
        if (nSnake >= 0 && nSnake < kMaxSnakes && (unsigned)nSnakePlayer[nSnake] < kMaxPlayers)
            return PlayerList[nSnakePlayer[nSnake]].nSprite;
    }
    return o;
}

static uint32_t Ahead_InputsSeen(void) { return ExNet_AheadSeen(); }
static void Ahead_ShowTint(int r, int g, int b) { TintPalette(r, g, b); }

// A tint of the screen (TintPalette, light.cpp), which is no part of the
// state of the match: in a run, kept to be given once (NNB_AheadTint); in a
// tick of the match, true when a run gave it already.
bool ExNet_AheadTint(int r, int g, int b)
{
    if (g_nnbAhead)
    {
        NNB_AheadTint(r, g, b);
        return true;
    }
    return g_exSimDepth && NNB_AheadTintedBefore(r, g, b, ExNet_PresentationTick());
}

static nnb_aheadgame_t const g_exAhead = {
    Ahead_Save, Ahead_Restore, Ahead_Tick, Ahead_InputEnd, Ahead_RunTick, Ahead_Me, ExNet_AheadIntent, Ahead_Nearby, Ahead_Analyze, Ahead_PlaySound,
    nullptr, Ahead_OwnerOf, Ahead_MayShow, Ahead_IsProjectile, nullptr, nullptr, nullptr, Ahead_InputsSeen, Ahead_ShowTint,
    30, nullptr, nullptr, nullptr,
    [](int32_t tick, int32_t) { return NNB_StreamCatchingUp(tick, (int32_t)ExNet_AheadSeen()); },
    nullptr,
};

// Right after a picture (the main loop): the second part of a run.
void ExNet_AheadAfterPicture(void) { NNB_AheadAfterPicture(g_exAhead); }

void ExNet_AheadFrame(bool beforeDraw)
{
    if (ExNet_AheadNotNow())
    {
        NNB_AheadReset();
        return;
    }
    if (ExNet_AheadHold())
    {
        NNB_AheadHold();
        return;
    }
    NNB_AheadFrame(g_exAhead, beforeDraw ? NNBAheadPhase::BeforeDraw : NNBAheadPhase::Input);
}
