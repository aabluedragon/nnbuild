// NNBuild: what this player does to the world, shown at once (zero ping):
// Redneck Rampage's part of the run ahead (glue/nnbahead.h, which says how it
// works). Most of it is Duke Nukem 3D's too (glue/nnbahead_eduke.h).
//
// A run is one or more of the game's own ticks (G_AheadTick: G_DoMoveThings
// without the demo, the records, the sync check and the prediction), from the
// match's state written as for the state stream and taken back in place
// (Net_AheadSave / Net_AheadRestore, net.cpp). In a run nothing is heard or
// said: the sounds the game starts go to NNB_AheadHeard (sounds.cpp), and its
// messages to NNB_AheadQuote (screentext.cpp).

#include "duke3d.h"
#include "net.h"
#include "matchdemo.h"

int S_PlayAheadSound(int num, int spriteNum, vec3_t const &pos, int sect);   // sounds.cpp

static void Ahead_Analyze(int smoothratio)
{
    G_DoSpriteAnimations(CAMERA(pos.x), CAMERA(pos.y), CAMERA(pos.z), fix16_to_int(CAMERA(q16ang)), smoothratio);
}

static bool Ahead_PlaySound(int num, int i, int32_t x, int32_t y, int32_t z, int sect)
{
    vec3_t const pos = { x, y, z };
    return S_PlayAheadSound(num, i, pos, sect) >= 0;
}

// Its view: the predicted place.
static vec3_t Ahead_ViewPos(void)
{
    return numplayers > 1 ? mypos : g_player[myconnectindex].ps->pos;
}

static bool Ahead_NotNow(void)
{
    auto const p = g_player[myconnectindex].ps;
    return g_forceHeadless || DEER || REALITY || !p || !(p->gm & MODE_GAME) || (p->gm & MODE_EOL) || RR_DemoWatching() || ud.recstat == 2
           || P_Spectates(myconnectindex);
}

// Dynamite flies as a projectile does (it is thrown, and bounces).
static bool Ahead_IsBomb(int i) { return sprite[i].picnum == HEAVYHBOMB; }
static bool Ahead_CanReach(int, vec3_t const &) { return true; }

#define NNB_AHEAD_KEYS                                                                                                                 \
    (BIT(SK_FIRE) | BIT(SK_OPEN) | BIT(SK_QUICK_KICK) | BIT(SK_INVENTORY) | BIT(SK_MEDKIT) | BIT(SK_HOLODUKE) | BIT(SK_JETPACK)      \
     | BIT(SK_STEROIDS) | BIT(SK_NIGHTVISION))
#define NNB_AHEAD_EXTKEYS 0

#include "nnbahead_eduke.h"
