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
#include "sound.h"
#include "status.h"
#include "nnbnet.h"
#include "nnbzeroping.h"

static bool Ahead_Save(void) { return ExNet_AheadSave(); }
static bool Ahead_Restore(void) { return ExNet_AheadRestore(); }
static int32_t Ahead_Tick(void) { return ExNet_AheadTickNow(); }
static int32_t Ahead_InputEnd(void) { return ExNet_AheadInputEnd(); }
static bool Ahead_RunTick(bool mine) { return ExNet_AheadTick(mine); }

static int Ahead_Me(void)
{
    int const i = PlayerList[nLocalPlayer].nSprite;
    return (unsigned)i < (unsigned)kMaxSprites ? i : -1;
}

// A key that does something to the world (use, fire, an item) in this
// player's inputs not played yet; or a thing that lives near it (an item to
// take, an enemy to hurt).
static bool Ahead_Triggered(int32_t from, int32_t to)
{
    if (ExNet_AheadMine(from, to, kButtonOpen | kButtonFire))
        return true;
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
    if (sprite[i].statnum != 100)
        return true;
    for (int p = 0; p < kMaxPlayers; p++)
        if (PlayerList[p].nSprite == i)
            return PlayerList[p].nHealth <= 0;
    return false;
}

// What flies: a bullet (list 200), as the match moves it on by the shooter's
// lag (bullet.cpp, Bullet_CatchUp).
static bool Ahead_IsProjectile(int i) { return sprite[i].statnum == 200; }

static nnb_aheadgame_t const g_exAhead = {
    Ahead_Save, Ahead_Restore, Ahead_Tick, Ahead_InputEnd, Ahead_RunTick, Ahead_Me, Ahead_Triggered, Ahead_Analyze, Ahead_PlaySound,
    nullptr, nullptr, Ahead_MayShow, Ahead_IsProjectile, nullptr,
};

void ExNet_AheadFrame(void)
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
    NNB_AheadFrame(g_exAhead);
}
