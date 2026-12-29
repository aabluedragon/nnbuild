// Read pictures from the mounted game's enemy SEQs. Never seqSpawn an
// enemy on the player: that would also change collision, sounds and AI.
#include "compat.h"
#include "build.h"
#include "common_game.h"
#include "blood.h"
#include "db.h"
#include "dude.h"
#include "globals.h"
#include "network.h"
#include "player.h"
#include "seq.h"
#include "tile.h"
#include "trig.h"
#include "view.h"
#include "nnbskin.h"
#include <vector>

namespace {
using Pose = NNB_SkinPose;
// Zero uses the original Cultist model bit, preserving old clients/demos.
// Positive IDs are stable even if some RFF sequences or ART are absent.
enum Skin { Cultist, Fanatic, Zombie, Butcher, Gargoyle, Phantasm, Hound,
            Hand, BrownSpider, RedSpider, BlackSpider, GillBeast, Eel, Bat, Rat,
            Tesla, TNT, Beast, BeastCultist, TinyCaleb };
struct Body
{
    char const *name;
    int type, idle, move, fire, melee, scale;
};

constexpr Body actors[] = {
    { "Cultist",      kDudeCultistShotgun, 0,9,6,7,100 },
    { "Fanatic",      kDudeCultistTommy,   0,9,6,7,100 },
    { "Axe Zombie",   kDudeZombieAxeNormal,0,8,6,6,100 },
    { "Butcher",      kDudeZombieButcher,  0,8,9,6,100 },
    { "Gargoyle",     kDudeGargoyleFlesh,  0,0,6,6,86 },
    { "Phantasm",     kDudePhantasm,       0,0,6,6,93 },
    { "Hell Hound",   kDudeHellHound,      0,8,7,6,72 },
    { "Hand",         kDudeHand,           0,6,7,7,56 },
    { "Brown Spider", kDudeSpiderBrown,    0,7,6,6,44 },
    { "Red Spider",   kDudeSpiderRed,      0,7,6,6,44 },
    { "Black Spider", kDudeSpiderBlack,    0,7,6,6,44 },
    { "Gill Beast",   kDudeGillBeast,      0,9,6,6,100 },
    { "Bone Eel",     kDudeBoneEel,        0,0,7,7,70 },
    { "Bat",          kDudeBat,            6,6,7,7,50 },
    { "Rat",          kDudeRat,            0,7,6,6,43 },
    { "Tesla Cultist",kDudeCultistTesla,   0,9,6,7,100 },
    { "TNT Cultist",  kDudeCultistTNT,     0,9,7,7,100 },
    { "Beast",        kDudeBeast,          0,8,6,7,100 },
    { "Beast Cultist",kDudeCultistBeast,   0,9,6,7,100 },
    { "Tiny Caleb",   kDudeTinyCaleb,      0,6,0,0,50 },
};

bool cultist(int id)
{
    return id == Cultist || id == Fanatic || id == Tesla || id == TNT || id == BeastCultist;
}

int sequence(int id, Pose pose)
{
    auto const &a = actors[id];
    switch (pose)
    {
        case Pose::Dead:
        case Pose::Dying: return 1;
        case Pose::Jump:
        case Pose::Fall:
            if (id >= BrownSpider && id <= BlackSpider) return 8;
            if (id == Hand) return 7;
            return a.move;
        case Pose::Melee: return a.melee;
        case Pose::Fire: return a.fire;
        case Pose::CrouchFire:
            if (id == TinyCaleb) return 10;
            return cultist(id) ? 8 : a.fire;
        case Pose::Crouch:
            if (id == Beast) return 11;
            if (id == TinyCaleb) return 10;
            if (id == Cultist || id == Fanatic) return 17;
            return cultist(id) ? 14 : a.idle;
        case Pose::Crawl:
            if (id == Beast) return 10;
            if (id == TinyCaleb) return 9;
            return cultist(id) ? 14 : a.move;
        case Pose::Run: return a.move;
        case Pose::Swim:
            if (id == GillBeast) return 10;
            if (id == Beast) return 9;
            if (id == TinyCaleb) return 8;
            return cultist(id) ? 13 : a.move;
        default: return a.idle;
    }
}

struct Frame
{
    int16_t tile[8];
    uint8_t flips, palette;
};
struct Clip
{
    std::vector<Frame> frames;
    unsigned ticks;
};
struct Art
{
    Clip clips[18];
    int height;
};
Art art[ARRAY_SIZE(actors)];
int calebTile, calebRepeat;
bool hasCultist;

bool load(Clip &clip, int number, bool death)
{
    auto *res = gSysRes.Lookup(number, "SEQ");
    if (!res || gSysRes.Size(res) < (int)sizeof(Seq)) return false;
    auto const *s = (Seq const *)gSysRes.Lock(res);
    bool ok = s && !Bmemcmp(s->signature, "SEQ\x1a", 4) && (s->version & 0xff00) == 0x300 &&
              s->nFrames > 0 && s->nFrames <= 256 &&
              s->nFrames <= (gSysRes.Size(res) - (int)sizeof(Seq)) / (int)sizeof(SEQFRAME);
    if (ok)
    {
        clip.ticks = max(1, (int)s->ticksPerFrame);
        for (int i = 0; i < s->nFrames && ok; ++i)
        {
            auto const &f = s->frames[i];
            int const base = (int)f.tile + ((s->version & 255) ? f.tile2 << 12 : 0);
            if (!NNB_SkinArt(base) || f.invisible) { ok = false; break; }
            int const views = picanm[base].extra & 7;
            Frame image = {};
            image.palette = f.pal;
            // Follow viewProcessSprites' ART view strides (some views
            // have their own tile animation). Cache only tile numbers.
            for (int dir = 0; dir < 8; ++dir)
            {
                bool const mirror = views == 1 && dir > 4;
                int steps = views == 1 ? (mirror ? 8 - dir : dir) : views == 2 ? dir : 0;
                int tile = base;
                while (steps-- > 0 && NNB_SkinArt(tile)) tile += picanm[tile].num + 1;
                if (!NNB_SkinArt(tile)) { ok = false; break; }
                image.tile[dir] = tile;
                if (views == 1 ? mirror : f.xflip) image.flips |= 1 << dir;
            }
            clip.frames.push_back(image);
            // The death callback marks the grounded body. The remainder
            // of e.g. a Cultist's long SEQ decays into a stain.
            if (death && f.trigger) break;
        }
    }
    gSysRes.Unlock(res);
    return ok && !clip.frames.empty();
}

char const *available(int id)
{
    auto const &a = actors[id];
    int const base = dudeInfo[a.type - kDudeBase].seqStartID;
    if (!base || (id >= Tesla && gBloodShareware)) return nullptr;
    auto &data = art[id];
    data = {};
    for (auto pose : { Pose::Stand, Pose::Run, Pose::Fire, Pose::Melee, Pose::Crawl, Pose::Crouch,
                       Pose::CrouchFire, Pose::Swim, Pose::Jump, Pose::Dead })
    {
        int const offset = sequence(id, pose);
        auto &clip = data.clips[offset];
        if (clip.frames.empty() && !load(clip, base + offset, offset == 1)) return nullptr;
    }
    // A bat normally disappears in a spray. Complete that animation,
    // then leave the small pool from the Hand SEQ on the ground instead
    // of freezing the final droplets in the air until respawn.
    if (id == Bat)
    {
        if (!NNB_SkinArt(2019)) return nullptr;
        Frame pool = {};
        for (auto &tile : pool.tile) tile = 2019;
        data.clips[1].frames.push_back(pool);
    }
    data.height = tilesiz[data.clips[a.idle].frames[0].tile[0]].y;
    return a.name;
}

int selected(int slot)
{
    if (int const enemy = NNB_PlayerEnemy(slot, myconnectindex)) return enemy;
    return hasCultist && gProfile[slot].nModel && !VanillaMode() &&
           !NNB_PlayerSkin(slot, myconnectindex, gNetMode != NETWORK_CLIENT) ? Cultist : -1;
}

} // namespace

bool Blood_CultistAvailable() { return hasCultist; }

void Blood_ConfigureEnemySkins()
{
    seqFirstFrame(dudeInfo[kDudePlayer1 - kDudeBase].seqStartID, &calebTile, &calebRepeat);
    hasCultist = available(Cultist) != nullptr;
    NNB_ConfigureEnemies(ARRAY_SIZE(actors) - 1, available);
}

int Blood_EnemyPreview(int id, int frame, int *pal)
{
    if (id == Cultist ? !hasCultist : !NNB_EnemyName(id)[0]) return -1;
    auto const &clip = art[id].clips[actors[id].move];
    auto const &image = clip.frames[frame % clip.frames.size()];
    *pal = image.palette;
    return image.tile[1];
}

void Blood_RecordSkinBody(int slot, int n)
{
    if ((unsigned)n >= MAXSPRITES || (unsigned)slot >= kMaxPlayers) return;
    NNB_RecordSkinBody(n, sprite[n].extra, slot, selected(slot));
}

bool Blood_DrawPlayerSkin(tspriteptr_t t, int n, int x, int y)
{
    if (gGameOptions.uNetGameFlags & kNetGameFlagCalebOnly) return false;
    auto const &s = sprite[n];
    int const extra = s.extra;
    if (extra <= 0 || extra >= kMaxXSprites) return false;
    bool const corpse = s.type == kThingBloodChunks || s.type == kThingVoodooHead;
    int pack = 0;
    int slot, id;
    if (corpse)
    {
        auto const *body = NNB_SkinBody(n, extra);
        if (!body || seqGetID(3, extra) != dudeInfo[kDudePlayer1 - kDudeBase].seqStartID + 15)
            return false;
        id = body->id;
        slot = body->slot;
    }
    else
    {
        if (!IsPlayerSprite(&s)) return false;
        slot = playerSlotFromType(s.type);
        if ((unsigned)slot >= kMaxPlayers || gPlayer[slot].nSprite != n || !gPlayer[slot].pXSprite ||
            (unsigned)gPlayer[slot].lifeMode >= kModeMax) return false;
        pack = NNB_PlayerSkin(slot, myconnectindex, gNetMode != NETWORK_CLIENT);
        if (!pack && gPlayer[slot].lifeMode == kModeBeast) return false;
        id = pack ? -1 : selected(slot);
        if (xsprite[extra].health <= 0) Blood_RecordSkinBody(slot, n);
    }
    if (!pack && (id < 0 || (id == Cultist ? !hasCultist : !NNB_EnemyName(id)[0]))) return false;

    auto const &p = gPlayer[slot];
    // Resolve both kinds of skin before the view creates the shadow. Scale
    // from Caleb's standing sequence even when the current frame is shorter.
    if (!NNB_SkinArt(calebTile)) return false;
    int repeat = calebRepeat ? calebRepeat : t->yrepeat;
    if (xsprite[extra].scale && calebRepeat) repeat = ClipRange(mulscale8(repeat, xsprite[extra].scale), 1, 255);
    int const height = tilesiz[calebTile].y * repeat;
    if (pack)
    {
        auto const pose = p.pXSprite->health <= 0 ? Pose::Dead
                        : p.posture == kPostureSwim ? Pose::Swim
                        : p.posture == kPostureCrouch ? Pose::Crouch
                        : p.flashEffect ? Pose::Fire
                        : zvel[n] < -4096 ? Pose::Jump
                        : zvel[n] > 4096 ? Pose::Fall
                        : xvel[n] || yvel[n] ? Pose::Run : Pose::Stand;
        return NNB_DrawPlayerSkin(t, slot, pack, x, y, pose, height);
    }

    bool const dead = corpse || xsprite[extra].health <= 0;
    bool const fire = p.flashEffect || p.input.buttonFlags.shoot || p.input.buttonFlags.shoot2;
    bool const moving = xvel[n] || yvel[n];
    Pose pose = Pose::Stand;
    int current = 0, length = 1;
    if (dead)
    {
        pose = Pose::Dead;
        if (!corpse && seqGetStatus(3, extra) >= 0)
        {
            auto const *inst = GetInstance(3, extra);
            // A kneeling player can still be saved by a teammate.
            if (inst->nSeq == dudeInfo[kDudePlayer1 - kDudeBase].seqStartID + 16)
                pose = Pose::Crouch;
            else if (inst->pSequence && inst->pSequence->nFrames > 1)
            {
                length = inst->pSequence->nFrames;
                current = min(length - 1, (int)inst->frameIndex);
                pose = current + 1 == length ? Pose::Dead : Pose::Dying;
            }
        }
    }
    else if (p.posture == kPostureCrouch) pose = fire ? Pose::CrouchFire : moving ? Pose::Crawl : Pose::Crouch;
    else if (fire) pose = p.curWeapon == kWeaponPitchfork ? Pose::Melee : Pose::Fire;
    else if (p.posture == kPostureSwim) pose = Pose::Swim;
    else if (zvel[n] < -4096) pose = Pose::Jump;
    else if (zvel[n] > 4096) pose = Pose::Fall;
    else if (moving) pose = Pose::Run;

    auto const &data = art[id];
    auto const &clip = data.clips[sequence(id, pose)];
    int const size = clip.frames.size();
    int frame = ((unsigned)gFrameClock / clip.ticks) % size;
    // Plasma cultists have no separate prone idle. Hold the first
    // prone frame until the player actually starts crawling.
    if (pose == Pose::Crouch && cultist(id)) frame = 0;
    if (pose == Pose::Dead) frame = size - 1;
    if (pose == Pose::Dying) frame = current * (size - 1) / (length - 1);
    auto const &image = clip.frames[frame];
    int dx = x - t->x, dy = y - t->y;
    RotateVector(&dx, &dy, 128 - t->ang);
    int const dir = GetOctant(dx, dy);
    int const tile = image.tile[dir];
    if (!NNB_SkinArt(tile)) return false;
    int const xr = max(1, (height * actors[id].scale / 100 + data.height / 2) / data.height);
    int yr = xr;
    if (pose == Pose::Crouch || pose == Pose::Crawl || pose == Pose::CrouchFire || pose == Pose::Swim)
        yr = min(yr, height * 3 / (5 * tilesiz[tile].y));
    int top, foot;
    GetSpriteExtents(t, &top, &foot);
    if ((unsigned)t->sectnum < (unsigned)numsectors && (dead || gSpriteHit[extra].florhit))
    {
        int const floor = getflorzofslope(t->sectnum, t->x, t->y);
        if (klabs(foot - floor) <= (12 << 8)) foot = floor;
    }
    if (!dead && (id == Gargoyle || id == Phantasm || id == Eel || id == Bat)) foot -= height / 2;
    int const pal = gGameOptions.nGameType == kGameTypeTeams && !(gGameOptions.uNetGameFlags & kNetGameFlagNoTeamColors)
                  ? t->pal : image.palette;
    if (!NNB_PlaceEnemy(t, slot, id, pose, tile, xr, yr, foot, (image.flips >> dir) & 1, pal))
        return false;
    if (id == Cultist) NNB_TraceEnemy(slot, actors[id].name, pose, t);
    return true;
}
