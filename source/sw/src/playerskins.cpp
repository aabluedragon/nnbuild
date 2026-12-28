// Shadow Warrior native player appearances. These are renderer choices.
// No enemy is spawned and none of the player's collision data is modified.
#include "build.h"
#include "nnbskin.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "pal.h"
#include "player.h"
#include "network.h"
#include "weapon.h"

namespace {
using Pose = NNB_SkinPose;

// IDs are part of the player-skin packet and demo. The local menu is a
// filtered view, so adding a pack or using the demo GRP cannot shift them.
enum Skin { Wang, Ninja, GirlNinja, Coolie, Ghost, Ripper, Ripper2, Babe,
            Wash, Car, Mechanic, Sailor, Hornet, Eel, Bunny, Guardian };
struct Body
{
    char const *name;
    int stand, run, stride, death, last, aspect;
};

constexpr Body actors[] = {
    {},
    { "Ninja",       NINJA_RUN_R0, NINJA_RUN_R0, 4, NINJA_DIE, 4226, 100 },
    { "Girl Ninja",  GIRLNINJA_RUN_R0, GIRLNINJA_RUN_R0, 4, GIRLNINJA_DIE, GIRLNINJA_DEAD, 119 },
    { "Coolie",      COOLIE_RUN_R0, COOLIE_RUN_R0, 4, COOLIE_DIE, 4267, 100 },
    { "Coolie Ghost", COOLG_RUN_R0, COOLG_RUN_R0, 4, 4307, 4312, 100 },
    { "Ripper",      RIPPER_JUMP_R0, RIPPER_RUN_R0, 4, RIPPER_DIE, RIPPER_DEAD, 100 },
    { "Ripper 2",    RIPPER2_JUMP_R0 + 3, RIPPER2_RUN_R0, 4, RIPPER2_DIE, RIPPER2_DEAD, 100 },
    { "Babe",        TOILETGIRL_R0, TOILETGIRL_R0, 2, 0, 0, 119 },
    { "Wash Babe",   WASHGIRL_R0, WASHGIRL_R0, 2, 0, 0, 117 },
    { "Car Babe",    CARGIRL_R0, CARGIRL_R0, 2, 0, 0, 116 },
    { "Mechanic",    MECHANICGIRL_R0, MECHANICGIRL_R0, 2, 0, 0, 104 },
    { "Sailor",      SAILORGIRL_R0, SAILORGIRL_R0, 2, 0, 0, 108 },
    { "Hornet",      HORNET_RUN_R0, HORNET_RUN_R0, 2, HORNET_DIE, HORNET_DEAD, 116 },
    { "Eel",         EEL_RUN_R0, EEL_RUN_R0, 3, EEL_DIE, EEL_DEAD, 130 },
    { "Bunny",       BUNNY_RUN_R0, BUNNY_RUN_R0, 5, BUNNY_DIE, BUNNY_DEAD, 100 },
    { "Guardian",    GORO_STAND_R0, GORO_RUN_R0, 4, GORO_DIE, GORO_DEAD, 100 },
};

bool civilian(int id) { return id >= Babe && id <= Sailor; }

bool visible(int id)
{
    return id > 0 && (unsigned)id < ARRAY_SIZE(actors) &&
           (!(gs.ParentalLock || Global_PLock) || !civilian(id));
}

// Return the actor's actual view of this pose. The assets are not all
// laid out like the constants in names2.h: in particular the ninja's
// last three Uzi views end just before the swimming strip, and the Girl
// Ninja's five crouches are every third picture, not five consecutive ones.
int picture(int id, Pose pose, int direction, int frame)
{
    auto const &a = actors[id];
    bool const low = pose == Pose::Crouch || pose == Pose::Crawl || pose == Pose::CrouchFire;
    bool const attack = pose == Pose::Fire || pose == Pose::Melee || pose == Pose::CrouchFire || pose == Pose::Throw;
    bool const air = pose == Pose::Jump || pose == Pose::Fall;
    if (civilian(id))
        return a.stand + (attack ? 2 + (id == Sailor ? 0 : frame % 2) :
                          pose == Pose::Crouch || pose == Pose::Pain ? 1 :
                          pose == Pose::Run || pose == Pose::Crawl || pose == Pose::Swim ? frame % 2 : 0);

    if (pose == Pose::Dead) return a.last;
    if (pose == Pose::Dying)
        return a.death + min((frame * (a.last - a.death + 1)) / 9, a.last - a.death);
    switch (id)
    {
        case Ninja:
            if (low) return NINJA_CRAWL_R0 + direction * 4 +
                            (pose == Pose::Crouch ? 0 : pose == Pose::CrouchFire ? 1 + frame % 2 : frame % 4);
            if (pose == Pose::Swim) return NINJA_SWIM_R0 + direction * 4 + frame % 4;
            if (pose == Pose::Climb) return NINJA_CLIMB_R0 + direction * 4 + frame % 4;
            if (pose == Pose::Pain) return NINJA_PAIN_R0;
            if (air) return NINJA_JUMP_R0 + direction * 4 + (pose == Pose::Fall ? 2 : 1);
            // As with the Uzi, the last two views of the throw are
            // absent. Beyond the three available views is a death strip.
            if ((pose == Pose::Throw || pose == Pose::Melee) && direction < 3)
                return NINJA_THROW_R0 + direction * NINJA_THROW_FRAMES + frame % NINJA_THROW_FRAMES;
            if (attack && direction < 3) return NINJA_FIRE_R0 + direction * 2 + frame % 2;
            if (attack) return NINJA_RUN_R0 + direction * 4;
            break;
        case GirlNinja:
            if (low) return GIRLNINJA_CRAWL_R0 + direction * 3 + (pose == Pose::CrouchFire ? 2 : 1);
            if (pose == Pose::Pain) return GIRLNINJA_PAIN_R0 + direction;
            if (pose == Pose::Melee) return GIRLNINJA_STAB_R0 + direction;
            if (pose == Pose::Throw)
                return GIRLNINJA_THROW_R0 + direction * GIRLNINJA_THROW_FRAMES + frame % GIRLNINJA_THROW_FRAMES;
            if (attack) return GIRLNINJA_FIRE_R0 + direction * 2 + frame % 2;
            if (air) return GIRLNINJA_JUMP_R0 + direction * 4 + (pose == Pose::Fall ? 2 : 1);
            break;
        case Coolie:
            if (attack || pose == Pose::Pain) return COOLIE_CHARGE_R0 + direction * 4 + frame % 4;
            break;
        case Ghost:
            if (attack && direction < 3) return COOLG_FIRE_R0 + direction * 3 + frame % 3;
            if (pose == Pose::Pain) return COOLG_PAIN_R0;
            break;
        case Guardian:
            // As in s_GoroChop and s_GoroSpell, only the front and
            // side views have weapon strips. Use run art for the rear.
            if (direction < 3)
            {
                if (pose == Pose::Melee)
                    return GORO_CHOP_R0 + direction * GORO_CHOP_FRAMES + frame % GORO_CHOP_FRAMES;
                if (attack) return GORO_SPELL_R0 + direction * GORO_SPELL_FRAMES + frame % GORO_SPELL_FRAMES;
                if (pose == Pose::Stand || pose == Pose::Pain || pose == Pose::Crouch)
                    return GORO_STAND_R0 + direction * GORO_CHOP_FRAMES;
            }
            break;
        case Ripper:
            if (attack) return RIPPER_SWIPE_R0 + direction * 4 + frame % 4;
            if (air || low || pose == Pose::Stand) return RIPPER_JUMP_R0 + direction * 2 + int(air);
            break;
        case Ripper2:
            if (attack) return RIPPER2_SWIPE_R0 + direction * 4 + frame % 4;
            if (air || low || pose == Pose::Stand)
                return RIPPER2_JUMP_R0 + direction * 4 + (pose == Pose::Jump ? 1 : pose == Pose::Fall ? 2 : low ? 0 : 3);
            break;
        case Eel:
            if (attack && direction < 4) return EEL_FIRE_R0 + direction * EEL_FIRE_FRAMES + frame % EEL_FIRE_FRAMES;
            break;
        case Bunny:
            if (attack) return BUNNY_SWIPE_R0 + frame % BUNNY_SWIPE_FRAMES;
            break;
    }
    bool const still = pose == Pose::Stand || pose == Pose::Crouch;
    return a.run + direction * a.stride + (still && id != Hornet ? 0 : frame % a.stride);
}

char const *available(int id)
{
    if (!visible(id)) return nullptr;
    // The full and shareware groups contain different strips. A single
    // valid base tile does not guarantee a walk, attack or final corpse.
    for (int d = 0; d < 5; ++d)
        for (auto pose : { Pose::Stand, Pose::Run, Pose::Fire, Pose::Crouch, Pose::CrouchFire,
                           Pose::Crawl, Pose::Jump, Pose::Fall, Pose::Swim, Pose::Climb,
                           Pose::Throw, Pose::Melee, Pose::Pain, Pose::Dying, Pose::Dead })
            for (int f = 0; f <= 8; ++f)
                if (!NNB_SkinArt(picture(id, pose, d, f)))
                    return nullptr;
    return actors[id].name;
}

struct Corpse { int sprite, slot, id; };
Corpse bodies[MAX_LOWANGS_QUEUE];

void draw(tspriteptr_t t, int slot, int id, Pose pose, int direction, int frame, bool flip)
{
    if (!visible(id) || !NNB_EnemyName(id)[0]) return;
    bool const dead = pose == Pose::Dead || pose == Pose::Dying;
    int const tile = dead && civilian(id) ? NNB_FallingFrame(actors[id].stand, frame) : picture(id, pose, direction, frame);
    if (!NNB_SkinArt(tile)) return;
    // Lo Wang's own standing height is the reference even during a
    // short crouch or a long horizontal death frame. Keep the proportions
    // used by SetupGirlNinja etc., not the player's anisotropic repeats.
    int const height = tilesiz[PLAYER_NINJA_STAND_R0].y * t->yrepeat;
    // Bound broadside wings, tails and large claw swipes as well as
    // the front view. A flying creature keeps the same scale on landing.
    int const ref = max((int)tilesiz[actors[id].stand].y,
                        id == Ripper ? 90 : id == Ripper2 ? 100 : id == Ghost ? 67 :
                        id == Hornet ? 48 : id == Eel ? 92 : id == Bunny ? 34 : 1);
    int yr = (height + ref / 2) / ref;
    int xr = (yr * actors[id].aspect + 50) / 100;
    bool const low = pose == Pose::Crouch || pose == Pose::Crawl || pose == Pose::CrouchFire || pose == Pose::Swim;
    if (low && id != Ninja && !(id == GirlNinja && pose != Pose::CrouchFire && pose != Pose::Swim))
        yr = min(yr, height * 3 / (5 * tilesiz[tile].y));
    if (dead && civilian(id))
    {
        // The fall turns the picture through 90 degrees. Exchange the
        // width and height corrections with it and foreshorten the body.
        int const shift = (xr - yr) * frame * frame / 64;
        xr -= shift;
        yr = (yr + shift) * (24 - frame) / 24;
    }
    if (dead || (pose == Pose::Pain && (id == Ninja || id == Ghost))) flip = false;
    int foot = t->z;
    if (!dead && (unsigned)slot < ARRAY_SIZE(Player) && t->owner == Player[slot].PlayerSprite)
    {
        auto const &player = Player[slot];
        // The network smoother follows eye Z. Ducking lowers the eye by
        // 22 units, but the feet do not move. Use the actual support Z,
        // including bridges, without pulling a jump or a swim to the floor.
        if (!TEST(player.Flags, PF_JUMPING | PF_FALLING | PF_FLYING | PF_SWIMMING | PF_DIVING | PF_CLIMBING)
            && !player.sop_riding && !player.sop_control && !player.WadeDepth
            && klabs(player.loz - foot) <= Z(30))
            foot = player.loz;
    }
    if (pose == Pose::Dead && (unsigned)t->sectnum < (unsigned)numsectors)
    {
        int const floor = getflorzofslope(t->sectnum, t->x, t->y);
        // Keep bodies on bridges, moving platforms and stacked rooms.
        if (klabs(foot - floor) < Z(24)) foot = floor;
    }
    // Eel's original DoEelDeath uses a single drawing throughout its
    // fall. Ease flying actors down instead of snapping to the floor.
    if (!low && (id == Ghost || id == Eel || id == Hornet))
        foot -= (height * (dead ? 64 - frame * frame : 64)) / 128;
    // Player team and sector tints take precedence over natural colours.
    int const pal = (CommEnabled && gNet.TeamPlay) || t->pal < PALETTE_PLAYER0 || t->pal > PALETTE_PLAYER15
                  ? t->pal : 0;
    NNB_PlaceEnemy(t, slot, id, pose, tile, xr, yr, foot, flip, pal);
}
} // namespace

void SW_ConfigureEnemySkins()
{
    NNB_ConfigureEnemies(ARRAY_SIZE(actors) - 1, available);
}

int SW_EnemyPreview(int id, int frame, int *pal)
{
    if (!visible(id) || !NNB_EnemyName(id)[0]) return -1;
    *pal = 0;
    return picture(id, Pose::Run, civilian(id) ? 0 : 1, frame);
}

void SW_ClearSkinBodies()
{
    Bmemset(bodies, 0, sizeof(bodies));
}

void SW_RememberSkinBody(int queue, int body, USERp player)
{
    if ((unsigned)queue >= ARRAY_SIZE(bodies)) return;
    int const slot = player && player->PlayerP ? int(player->PlayerP - Player) : -1;
    bodies[queue] = {body, slot, SW_PlayerEnemy(slot)};
}

void SW_DrawSkinBody(tspriteptr_t t)
{
    for (int q = 0; q < MAX_LOWANGS_QUEUE; ++q)
        if (bodies[q].id && bodies[q].sprite == t->owner && LoWangsQueue[q] == t->owner)
        {
            SW_CrossplayScalePlayerTSprite(t);
            draw(t, bodies[q].slot, bodies[q].id, Pose::Dead, 0, 8, false);
            return;
        }
}

void SW_DrawEnemySkin(tspriteptr_t t, USERp u, int id, int slot, int viewx, int viewy)
{
    PLAYERp const p = u->PlayerP;
    // A detached, kickable head is a different object, never a full body.
    if (!visible(id) || !p || TEST(p->Flags, PF_DEAD_HEAD)) return;
    int const pic = t->picnum;
    int const rotation = ((t->ang + 3072 + 128 - getangle(t->x-viewx, t->y-viewy)) & 2047) >> 8;
    int const d = rotation > 4 ? 8-rotation : rotation;
    bool const flip = !civilian(id) && (id == GirlNinja ? rotation > 0 && rotation < 4 : rotation > 4);
    int frame = (int(totalclock) / 10) & 0x7fff;
    Pose pose = Pose::Stand;
    if ((unsigned)(pic - PLAYER_NINJA_DIE) <= 8 || TEST(p->Flags, PF_DEAD))
    {
        frame = clamp(pic - PLAYER_NINJA_DIE, 0, 8);
        pose = frame == 8 ? Pose::Dead : Pose::Dying;
    }
    else
    {
        bool const moving = p->xvect || p->yvect;
        bool const melee = pic >= PLAYER_NINJA_SWORD_R0 && pic < PLAYER_NINJA_KICK_R0 + 5 * PLAYER_NINJA_KICK_FRAMES;
        bool const fire = melee || TEST_SYNC_KEY(p, SK_SHOOT) || TEST(u->Flags2, SPR2_VIS_SHADING) ||
                          (!TEST(p->Flags, PF_FLYING) && (unsigned)(pic - PLAYER_NINJA_SHOOT_R0) < 5);
        // The original player uses a punch for both a throw and an
        // actual punch. Ninjas have separate throwing art, including the
        // rear views for Girl Ninja. Pick it using the synced weapon.
        bool const throwing = (u->WeaponNum == WPN_STAR || u->WeaponNum == WPN_MINE) &&
                              (id == Ninja || id == GirlNinja);
        if (civilian(id))
            frame = (unsigned)totalclock / (fire ? 8 : 60);
        else if (fire && !throwing && !melee && (id == Ninja || id == GirlNinja))
            frame = (unsigned)totalclock / (id == Ninja ? 8 : 14);
        if (TEST(p->Flags, PF_CRAWLING))
            pose = fire ? Pose::CrouchFire : moving ? Pose::Crawl : Pose::Crouch;
        else if (TEST(p->Flags, PF_SWIMMING | PF_DIVING)) pose = Pose::Swim;
        else if (TEST(p->Flags, PF_CLIMBING)) pose = Pose::Climb;
        else if (fire) pose = throwing ? Pose::Throw : melee ? Pose::Melee : Pose::Fire;
        else if (TEST(p->Flags, PF_JUMPING)) pose = Pose::Jump;
        else if (TEST(p->Flags, PF_FALLING)) pose = Pose::Fall;
        else if (moving) pose = Pose::Run;
        if (pose == Pose::Run && (unsigned)(pic - PLAYER_NINJA_RUN_R0) < 20)
            frame = (pic - PLAYER_NINJA_RUN_R0) % 4;
        if (pose == Pose::Crawl && (unsigned)(pic - PLAYER_NINJA_CRAWL_R0) < 20)
            frame = (pic - PLAYER_NINJA_CRAWL_R0) % 4;
    }
    draw(t, slot, id, pose, d, frame, flip);
}
