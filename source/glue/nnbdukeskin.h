#pragma once

#include "nnbskin.h"

// Shadows are cast before scripts finish sizing the player. Remember the
// actual projection for each view sprite. A weapon, an icon and even another
// view through a portal can all have the same owner.
struct nnb_duke_shadows_t
{
    // Each pair consumes two distinct slots in this view's sprite list.
    struct Projection { int16_t body, shadow; int floorZ; };
    Projection projections[MAXSPRITESONSCREEN / 2];
    int count = 0;

    void record(int body, int floorZ)
    {
        projections[count++] = { (int16_t)body, (int16_t)spritesortcnt, floorZ };
    }

    void apply() const
    {
        for (int i = 0; i < count; ++i)
        {
            auto const &p = projections[i];
            auto const &body = tsprite[p.body];
            auto &s = tsprite[p.shadow];
            // Both skin paths mark exact frames. Leave stock actors and
            // hidden shadows alone, including those suppressed by models.
            if (!(body.clipdist & TSPR_FLAGS_NO_AUTOANIM) || s.statnum != TSPR_TEMP ||
                s.owner != body.owner || !s.xrepeat || !s.yrepeat || (unsigned)body.picnum >= MAXTILES)
                continue;

            // Keep the shadow palette, translucency and renderer's XY bias.
            // Crouch and swim scripts can move both sprites off the floor.
            int const facing = CSTAT_SPRITE_XFLIP | CSTAT_SPRITE_YFLIP | CSTAT_SPRITE_YCENTER;
            NNB_SetSkinFrame(&s, body.picnum);
            s.cstat = (s.cstat & ~facing) | (body.cstat & facing);
            s.xoffset = body.xoffset;
            s.yoffset = body.yoffset;
            s.xrepeat = body.xrepeat;
            s.yrepeat = max(1, body.yrepeat >> 3);
            int const bottom = NNB_SkinBottom(s.picnum, s.cstat & CSTAT_SPRITE_YCENTER) - s.yoffset;
            s.z = p.floorZ - bottom * 4 * s.yrepeat;
        }
    }
};

// A deployed HoloDuke is a second APLAYER. Its owner is -1, its yvel
// names the wearer, and extra is a deployment counter, not health.
// Check the exact sprite so unused starts and other decoys stay untouched.
template <typename Player>
static inline bool NNB_DukeHologram(Player const &p, int i)
{
    return p.holoduke_on == i && sprite[i].owner == -1 && sprite[i].statnum == STAT_PLAYER;
}

// Duke, Fury and Redneck use the same body and movement fields. Run
// after the game's animation and script passes, only on original bodies.
template <typename Player>
static inline void NNB_DrawDukeSkins(Player const *players, int slots, int local, bool host,
                                     int bodyTile, int bodies, int x, int y, int standOffset = 0,
                                     int (*skinSource)(int) = nullptr)
{
    if (!NNB_SkinsVisible(local, host) || (unsigned)bodyTile >= MAXTILES)
        return;

    for (int j = 0; j < bodies && j < spritesortcnt; ++j)
    {
        auto &t = tsprite[j];
        if ((unsigned)t.owner >= MAXSPRITES)
            continue;
        int const source = skinSource ? skinSource(t.owner) : t.owner;
        auto const &s = sprite[source];
        int const slot = s.yvel;
        if (s.picnum != bodyTile || (unsigned)slot >= (unsigned)slots || !players[slot].ps || t.pal == 1)
            continue;
        auto const &p = *players[slot].ps;
        bool const holo = NNB_DukeHologram(p, source);
        if (!holo && (s.owner < 0 || p.i != source))
            continue;

        int const pack = NNB_PlayerSkin(slot, local, host);
        if (!pack)
            continue;
        auto const input = players[slot].inputBits;
        int const sect = holo ? s.sectnum : p.cursectnum;
        bool const underwater = (unsigned)sect < (unsigned)numsectors && sector[sect].lotag == 2;
        auto const pose = holo ? (underwater ? NNB_SkinPose::Swim : NNB_SkinPose::Stand)
                        : s.extra <= 0 ? NNB_SkinPose::Dead
                        : underwater ? NNB_SkinPose::Swim
                        : !p.on_ground ? (p.vel.z < 0 ? NNB_SkinPose::Jump : NNB_SkinPose::Fall)
                        : input && TEST_SYNC_KEY(input->bits, SK_CROUCH) ? NNB_SkinPose::Crouch
                        : p.kickback_pic ? NNB_SkinPose::Fire
                        : p.pos.x != p.opos.x || p.pos.y != p.opos.y ? NNB_SkinPose::Run : NNB_SkinPose::Stand;
        NNB_DrawPlayerSkin(&t, slot, pack, x, y, pose, tilesiz[bodyTile + standOffset].y * t.yrepeat);
    }
}
