// Redneck Rampage and Rides Again use five-view, frame-major CON actions.
// Keep their pictures and scales here. No player or CON state is changed.
#include "duke3d.h"
#include "nnbskin.h"

namespace {
using Pose = NNB_SkinPose;
enum Skin { Leonard, Billy, Coot, Sheriff, Vixen, Dog, Minion, Pig, Biker, Cheer, Rabbit };
struct Action
{
    int first, count, views;
    int tile(int dir, int frame) const { return first + (views == 1 ? 0 : dir) + views * (frame % count); }
};
struct Body
{
    char const *name;
    int stand;
    Action move, shoot;
    int die, last, aspect; // Zero means the monster normally bursts into pieces.
};

constexpr Body actors[] = {
    {},
    { "Billy Ray", 4162, {4096,8,5}, {4162,5,5}, 4136,4146,119 },
    { "Coot",      5445, {5376,7,5}, {5411,2,5}, 5437,5444,133 },
    { "Sheriff",   4352, {4352,8,5}, {4395,6,5}, 4456,4462,109 },
    { "Vixen",     5635, {5635,8,5}, {5720,4,5}, 5710,5717,110 },
    { "Dog",       4305, {4260,7,5}, {4060,7,5}, 4295,4303,100 },
    { "Minion",    5120, {5120,8,5}, {5160,11,5},0,0,100 },
    { "Pig",       4983, {4952,6,5}, {4945,6,1}, 0,0,100 },
    { "Biker",     5995, {5995,8,5}, {6049,6,5}, 6094,6111,127 },
    { "Cheer",     6658, {6658,9,5}, {6760,10,5},6986,6997,100 },
    { "Rabbit",    7336, {7341,9,5}, {7285,10,5},0,0,100 },
};

int picture(int id, Pose pose, int dir, int frame)
{
    auto const &a = actors[id];
    switch (pose)
    {
        case Pose::Stand: return a.stand + dir;
        case Pose::Jump:
        case Pose::Fall:
            if (id == Minion) return 5240 + (pose == Pose::Jump ? 5 : 15) + dir;
            if (id == Cheer) return 6705 + (pose == Pose::Jump ? 5 : 15) + dir;
            if (id == Dog) return a.shoot.tile(dir, pose == Pose::Jump ? 2 : 5);
            return a.move.tile(dir, pose == Pose::Jump ? 1 : 3);
        case Pose::Crouch:
        case Pose::Crawl:
            if (id == Coot) return 5481 + dir + (pose == Pose::Crawl ? (frame % 8) * 5 : 0);
            if (id == Minion) return 5240 + dir;
            if (pose == Pose::Crouch) return a.stand + dir;
            break;
        case Pose::Melee:
            if (id == Vixen) return 5805 + dir + (frame % 8) * 5;
            if (id == Cheer) return 6810 + dir + (frame % 5) * 5;
            fallthrough__;
        case Pose::Fire:
        case Pose::CrouchFire: return a.shoot.tile(dir, frame);
        case Pose::Pain:
            if (id == Billy) return 4202 + dir;
            if (id == Coot) return 5548 + dir;
            if (id == Vixen) return 5675 + dir;
            if (id == Cheer) return 6865 + dir;
            return a.stand + dir;
        case Pose::Dead:
        case Pose::Dying:
            // Death advances to a final, single-view corpse. The script
            // changes from PTHROWNBACK to PLYINGDEAD on action count 5.
            if (a.die) return a.die + (a.last - a.die) * frame / 8;
            return NNB_FallingFrame(a.stand, frame);
        default: break;
    }
    return a.move.tile(dir, frame);
}

char const *available(int id)
{
    if (!RR || (RRDEMO && id > Coot) || (id >= Biker && !RRRA)) return nullptr;
    auto const &a = actors[id];
    // The demo even has a few Vixen pictures. Do not mistake a partial
    // action for a working skin. Rides Again reuses some of these slots.
    for (int tile = a.die; tile && tile <= a.last; ++tile)
        if (!NNB_SkinArt(tile)) return nullptr;
    for (int d = 0; d < 5; ++d)
        for (auto pose : { Pose::Stand, Pose::Run, Pose::Jump, Pose::Fall, Pose::Fire,
                           Pose::Crouch, Pose::Crawl, Pose::Melee, Pose::Pain })
            for (int f = 0; f < 11; ++f)
                if (!NNB_SkinArt(picture(id, pose, d, f))) return nullptr;
    return a.name;
}
} // namespace

void RR_ConfigureEnemySkins()
{
    NNB_ConfigureEnemies(ARRAY_SIZE(actors) - 1, available);
}

int RR_EnemyPreview(int id, int frame)
{
    return NNB_EnemyName(id)[0] ? picture(id, Pose::Run, 1, frame) : -1;
}

bool RR_DrawEnemySkin(tspriteptr_t t, int x, int y, int action, int curframe)
{
    if ((unsigned)t->owner >= MAXSPRITES || t->pal == 1) return false;
    auto const &s = sprite[t->owner];
    bool const corpse = s.picnum == DUKELYINGDEAD;
    int const player = corpse ? s.owner : t->owner;
    int slot, id;
    auto const *body = corpse ? NNB_SkinBody(t->owner, player) : nullptr;
    if (body)
    {
        slot = body->slot;
        id = body->id;
    }
    else
    {
        if ((unsigned)player >= MAXSPRITES || sprite[player].picnum != APLAYER || sprite[player].owner < 0)
            return false;
        slot = sprite[player].yvel;
        if ((unsigned)slot >= NNB_MAX_SLOTS || !g_player[slot].ps || g_player[slot].ps->i != player) return false;
        id = NNB_PlayerEnemy(slot, myconnectindex);
        if (corpse) NNB_RecordSkinBody(t->owner, player, slot, id);
    }
    if (!NNB_EnemyName(id)[0]) return false;
    auto const &a = actors[id];
    int const rotation = ((t->ang - getangle(t->x - x, t->y - y) + 1152) & 2047) >> 8;
    int const dir = rotation > 4 ? 8 - rotation : rotation;
    Pose pose = Pose::Dead;
    int frame = 8, playerPal = s.pal;
    bool grounded = true;
    if (!corpse)
    {
        auto const &p = *g_player[slot].ps;
        if (RRRA && (p.on_motorcycle || p.on_boat)) return false;
        grounded = p.on_ground;
        playerPal = p.palookup;
        int const start = action > 0 && (unsigned)action + ACTION_NUMFRAMES < (unsigned)g_scriptSize
                        ? apScript[action + ACTION_STARTFRAME] : 0;
        frame = klabs(curframe);
        auto const input = g_player[slot].inputBits;
        bool const fire = p.kickback_pic > 0;
        bool const moving = p.pos.x != p.opos.x || p.pos.y != p.opos.y;
        bool const low = start == 165 || (input && TEST_SYNC_KEY(input->bits, SK_CROUCH));
        if (s.extra <= 0)
        {
            bool const done = start == 153 || start == 113;
            pose = done ? Pose::Dead : Pose::Dying;
            frame = done ? 8 : clamp(frame * 8 / 5, 0, 7);
        }
        else if (low) pose = fire ? Pose::CrouchFire : moving ? Pose::Crawl : Pose::Crouch;
        else if (start == 120) pose = Pose::Melee;
        else if (fire) pose = Pose::Fire;
        else if (start == 145) pose = Pose::Pain;
        else if (start == 375 || start == 395) pose = Pose::Swim;
        else if (!grounded) pose = p.vel.z < 0 ? Pose::Jump : Pose::Fall;
        else pose = moving ? Pose::Run : Pose::Stand;
        if (pose == Pose::Fire || pose == Pose::CrouchFire) frame = (p.kickback_pic - 1) / 2;
    }

    int const tile = picture(id, pose, dir, frame);
    if (!NNB_SkinArt(tile)) return false;
    int const height = tilesiz[APLAYER].y * t->yrepeat;
    int const ref = tilesiz[a.stand].y;
    // A dog's lunge and a rabbit rearing up are far taller than
    // their idle frames. Leave room for them without rescaling mid-shot.
    int const percent = id == Rabbit || id == Dog ? 62 : id == Pig ? 75 : 100;
    int yr = (height * percent / 100 + ref / 2) / ref;
    int const xr = (yr * a.aspect + 50) / 100;
    if (pose == Pose::Crouch || pose == Pose::Crawl || pose == Pose::CrouchFire || pose == Pose::Swim)
        yr = min(yr, height * 7 / (10 * tilesiz[tile].y));
    bool const dead = pose == Pose::Dying || pose == Pose::Dead;
    if (dead && !a.die) yr = yr * (24 - frame) / 24;
    int foot = t->z;
    int const floor = actor[t->owner].floorz;
    if (pose == Pose::Dead || ((dead || grounded) && klabs(foot - floor) <= (12 << 8))) foot = floor;
    bool const flip = !dead && rotation > 4;
    int const pal = (g_gametypeFlags[ud.coop] & GAMETYPE_TDM) || t->pal != playerPal ? t->pal : 0;
    return NNB_PlaceEnemy(t, slot, id, pose, tile, xr, yr, foot, flip, pal);
}
