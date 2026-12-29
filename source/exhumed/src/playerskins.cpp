// PowerSlave's native SEQ actors. A view is a sequence of composed
// frames, not a row of adjacent tiles. Use the same SEQs as the monsters.
#include "compat.h"
#include "player.h"
#include "nnbskin.h"
#include "exhumed.h"
#include "sequence.h"
#include "view.h"
#include "trigdat.h"

namespace {
using Pose = NNB_SkinPose;
enum Skin { Joe, Anubis, Mummy, Lion, Roach, Lava, Spider, Wasp, Fish, Rat };
enum Action { Stand, Move, Fire, Melee, Pain, Low, Jump, Die, Dead, Count };
struct Body
{
    char const *name;
    int file;
    int actions[Count];
    int scale; // percent of Joe's height
};

// A negative offset encodes a single-view SEQ as -(offset+1).
constexpr int single(int seq) { return -seq - 1; }
constexpr Body actors[] = {
    {},
    { "Anubis", kSeqAnubis, {0, 8, 24, 16, 32, 0, 8, single(40), single(41)}, 100 },
    { "Mummy", kSeqMummy, {8, 0, 24, 16, 50, 8, 0, single(32), single(40)}, 100 },
    // The enemy starts as a stone statue (54). Use its living guard
    // stance and height for the player, including the side and rear views.
    { "Lion", kSeqLion, {44, 0, 10, 10, 44, 18, 26, single(52), single(52)}, 100 },
    { "Roach", kSeqRoach, {24, 0, 16, 16, 8, 24, 0, single(32), single(42)}, 100 },
    { "Lava Man", kSeqLavag, {19, 1, 10, 10, 19, 19, 1, single(28), single(29)}, 100 },
    { "Spider", kSeqSpider, {16, 8, 32, 32, 0, 16, 24, single(40), single(47)}, 55 },
    { "Wasp", kSeqWasp, {0, 0, 9, 9, 18, 0, 0, single(27), single(29)}, 65 },
    { "Fish", kSeqFish, {8, 0, 24, 24, 8, 8, 0, single(44), single(46)}, 78 },
    { "Rat", kSeqRat, {single(0), 1, single(0), single(0), 1, single(0), 1, single(9), single(9)}, 50 },
};
struct Clip { int sequence, count; };
struct Art { int height; Clip views[Count][8]; };
Art art[ARRAY_SIZE(actors)];
int joeHeight;

// The jump key can be released before landing. At the top of the arc
// zvel is zero for a tick. Distinguish that tick from standing on a
// bridge or a prop above the sector floor.
bool inAir(spritetype const &s)
{
    if ((unsigned)s.sectnum >= (unsigned)numsectors ||
        s.z >= getflorzofslope(s.sectnum, s.x, s.y) - 256) return false;
    if (s.zvel) return true;
    vec3_t const pos = {s.x, s.y, s.z - 512};
    int32_t ceiling, ceilHit, floor, floorHit;
    getzrange(&pos, s.sectnum, &ceiling, &ceilHit, &floor, &floorHit, 128, CLIPMASK0);
    return s.z < floor - 256;
}

char const *available(int id)
{
    auto const &actor = actors[id];
    auto &body = art[id];
    if (!joeHeight || !seq_IsLoaded(actor.file)) return nullptr;
    for (int action = 0; action < Count; ++action)
        for (int d = 0; d < 8; ++d)
        {
            int const base = actor.actions[action];
            int const offset = base < 0 ? -base - 1 : base + d;
            int const size = seq_ActorFrames(actor.file, offset, action == Stand && !d ? &body.height : nullptr);
            if (!size || (id == Rat && action == Dead && size <= 8)) return nullptr;
            body.views[action][d] = { SeqOffsets[actor.file] + offset, size };
        }
    return body.height > 1 ? actor.name : nullptr;
}
} // namespace

void Ex_ConfigureEnemySkins()
{
    joeHeight = 0;
    seq_ActorFrames(kSeqJoe, 18, &joeHeight);
    NNB_ConfigureEnemies(ARRAY_SIZE(actors) - 1, available);
}

int Ex_EnemyPreview(int id, int frame)
{
    if (!NNB_EnemyName(id)[0]) return -1;
    // Lava Man's side views contain a separate arm and splashes.
    // The front idle frame contains the entire figure in one tile.
    auto const &clip = id == Lava ? art[id].views[Stand][0] : art[id].views[Move][1];
    return seq_GetSeqPicnum2(clip.sequence, frame % clip.count);
}

bool Ex_DrawEnemySkin(int index, int slot, int id, int playerFrames)
{
    auto const &p = PlayerList[slot];
    auto const &t = tsprite[index];
    if (!t.xrepeat || !t.yrepeat || t.cstat & CSTAT_SPRITE_INVISIBLE) return false;
    int const a = p.nAction;
    bool const dead = p.nHealth <= 0 || a >= 16;
    bool const swim = a >= 9 && a <= 12;
    bool const fire = a == 5 || a == 8 || a == 11 || p.bIsFiring;
    bool const low = (a >= 6 && a <= 8) || (!swim && fire && eyelevel[slot] >= -9000);
    auto const &s = sprite[p.nSprite];
    Pose pose = Pose::Stand;
    Action action = Stand;
    if (dead)
    {
        bool const done = a == 18 || a == 20 || (a == 16 && p.nFrame + 1 >= playerFrames);
        pose = done ? Pose::Dead : Pose::Dying;
        action = done ? Dead : Die;
    }
    else if (fire)
    {
        action = p.nCurrentWeapon == 0 ? Melee : Fire;
        pose = low ? Pose::CrouchFire : action == Melee ? Pose::Melee : Pose::Fire;
    }
    else if (swim) { pose = Pose::Swim; action = Move; }
    else if (low) { pose = a == 7 ? Pose::Crawl : Pose::Crouch; action = a == 7 && id != Lion ? Move : Low; }
    else if (a == 4) { pose = Pose::Pain; action = Pain; }
    else if (a == 3 || inAir(s))
    {
        pose = s.zvel > 0 ? Pose::Fall : Pose::Jump;
        action = Jump;
    }
    else if (a == 1 || a == 2) { pose = Pose::Run; action = Move; }

    int const angle = GetMyAngle(nCamerax - t.x, nCameray - t.y);
    int const dir = ((t.ang - angle + 128) & 2047) >> 8;
    auto const &body = art[id];
    auto const &clip = body.views[action][dir];
    // Map the whole death strip once, even when it ends in a series of
    // blank frames. Joe's firing sequence can consist of just one frame.
    int const progress = clamp<int>(p.nFrame, 0, max(0, playerFrames - 1));
    int frame = progress * clip.count / max(1, playerFrames);
    if (action == Dead) frame = id == Spider ? 0 : clip.count - 1;
    else if (action == Die) frame = progress * (clip.count - 1) / max(1, playerFrames - 1);
    else if (fire) frame = (max(0, (int)p.nWeaponFrame) + clip.count / 3) % clip.count;
    else if (action == Stand || action == Low) frame = id == Lion ? 0 : (unsigned)totalmoves % clip.count;
    else if (action == Jump && a != 3) frame = pose == Pose::Jump ? clip.count / 3 : clip.count * 2 / 3;

    int const height = joeHeight * t.yrepeat;
    int const repeat = max(1, (height * actors[id].scale / 100 + body.height / 2) / body.height);
    int yr = repeat;
    if (!dead && (low || swim) && !(id == Lion && action == Low))
        yr = min(yr, height * 3 / (5 * body.height));
    int foot = t.z;
    // In chase view the camera smoother can leave a fraction of a unit
    // of eye motion on the sprite when ducking in place.
    if (low && !dead && !swim && !s.zvel && klabs(foot - s.z) < 256)
        foot = s.z;
    if (!dead && !swim && !low && (id == Wasp || id == Fish)) foot -= height;
    if (id == Rat && action == Dead)
    {
        // The last frames disintegrate. Keep the fallen remains in
        // frame 8 without freezing the separate spray effect in the air.
        int const tile = seq_GetSeqPicnum2(clip.sequence, 8);
        if (!NNB_PlaceEnemy(&tsprite[index], slot, id, pose, tile, repeat, yr, foot, false, t.pal))
            return false;
        seq_PlotSkinShadow(&tsprite[index]);
        return true;
    }
    int const first = seq_PlotPlayer(index, clip.sequence, frame, repeat, yr, foot);
    if (first < 0) return false;
    NNB_TraceEnemy(slot, actors[id].name, pose, &tsprite[first], spritesortcnt - first);
    return true;
}
