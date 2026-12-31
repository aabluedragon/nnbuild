// NNBuild: what this player does to the world, shown at once (zero ping):
// Duke Nukem 3D and Ion Fury's part of the run ahead (glue/nnbahead.h, which
// says how it works). What Redneck Rampage does the same is in
// glue/nnbahead_eduke.h.
//
// A run is one or more of the game's own ticks (G_AheadTick: G_DoMoveThings
// without what is not the game's: no demo, no records, no host events, no
// prediction), from the match's state written as for the state stream and
// taken back in place (Net_AheadSave / Net_AheadRestore, oldnet.cpp). In a
// run, nothing is heard or seen: Net_InPredictableState and
// Net_CanPresentEffect say no to everything, and the sounds the game starts
// go to NNB_AheadHeard (sounds.cpp).

#include "duke3d.h"
#include "conlabels.h"
#include "net_predict.h"
#include "oldnet.h"

int S_PlayAheadSound(int num, int spriteNum, vec3_t const &pos, int sect);   // sounds.cpp

static void Ahead_Analyze(int smoothratio)
{
    G_DoSpriteAnimations(ud.camerapos.x, ud.camerapos.y, ud.camerapos.z, fix16_to_int(ud.cameraq16ang), smoothratio);
}

static bool Ahead_PlaySound(int num, int i, int32_t x, int32_t y, int32_t z, int sect)
{
    vec3_t const pos = { x, y, z };
    return S_PlayAheadSound(num, i, pos, sect) >= 0;
}

// Its view: the predicted place.
static vec3_t Ahead_ViewPos(void)
{
    auto const p = g_player[myconnectindex].ps;
    return numplayers > 1 && originalPlayer ? predictedPlayer.pos : p->pos;
}

static bool Ahead_NotNow(void)
{
    return g_forceHeadless || g_netLateJoiner == 1 || g_netLateJoiner == 3 || !(ud.gm & MODE_GAME) || g_nnbDemoMode == NNB_DEMOMODE_PLAY
           || ud.recstat == 2;
}

static bool Ahead_IsBomb(int i) { return !FURY && sprite[i].picnum == HEAVYHBOMB; }

// Duke64 increments the projectile's own counter once per steering step,
// including the steps played by the host before sending a snapshot.
static int Ahead_GuidedAge(int i)
{
    return A_GuidedMissile(i) ? Gv_GetVarByLabel("COUNT", 0, i, 0) : 0;
}

static int Ahead_OwnerOf(int i)
{
    auto const &s = sprite[i];
    // User actors own themselves. The spawn parent survives in ActorData
    // even when a snapshot installs a light without a local spawn callback.
    if (s.owner == i && actor[i].htpicnum == RPG && s.picnum == C_MissileLightTile())
        return actor[i].htowner;
    return s.owner;
}

static bool Ahead_CanReach(int i, vec3_t const &at)
{
    if (!FURY)
        return true;

    // Fury runs even small decorations as actors. Use the same distance
    // measure as its scripts, allowing two steps beyond retrieval range
    // (724) between checks. Large solid sprites can touch us sooner.
    // Fire and Use always request prediction regardless of distance.
    auto const &s = sprite[i];
    int const distance = FindDistance2D(s.x - at.x, s.y - at.y);
    int const contact = 256 + (s.clipdist << 2);
    if (distance >= ((s.cstat & CSTAT_SPRITE_BLOCK) ? max(896, contact) : 896))
        return false;
    // The scripts mark switches (dryers, bathroom fixtures, etc.). They
    // react to Use or a hit, not a walk past them. Pushable props use
    // physical contact, unlike items collected from retrieval distance.
    if (s.cstat & CSTAT_SPRITE_BLOCK && Gv_GetVarByLabel("actor_moveable", 0, i, myconnectindex) == 1)
        return distance < contact;
    if ((s.cstat & (CSTAT_SPRITE_INVISIBLE | CSTAT_SPRITE_BLOCK)) == CSTAT_SPRITE_INVISIBLE)
        return false;
    return Gv_GetVarByLabel("actor_switch", 0, i, myconnectindex) != 1;
}

#define NNB_AHEAD_EXTKEYS EXTBIT_ALTFIRE

#include "nnbahead_eduke.h"
