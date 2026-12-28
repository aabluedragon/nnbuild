#pragma once

#include "nnbskin.h"

// Duke, Fury and Redneck use the same body and movement fields. Run
// after the game's animation and script passes, only on original bodies.
template <typename Player>
static inline void NNB_DrawDukeSkins(Player const *players, int slots, int local, bool host,
                                     int bodyTile, int bodies, int x, int y, int standOffset = 0)
{
    if (!NNB_SkinsVisible(local, host) || (unsigned)bodyTile >= MAXTILES)
        return;

    for (int j = 0; j < bodies && j < spritesortcnt; ++j)
    {
        auto &t = tsprite[j];
        if ((unsigned)t.owner >= MAXSPRITES)
            continue;
        auto const &s = sprite[t.owner];
        int const slot = s.yvel;
        if (s.picnum != bodyTile || s.owner < 0 || (unsigned)slot >= (unsigned)slots ||
            !players[slot].ps || players[slot].ps->i != t.owner || t.pal == 1)
            continue;

        int const pack = NNB_PlayerSkin(slot, local, host);
        if (!pack)
            continue;
        auto const &p = *players[slot].ps;
        auto const input = players[slot].inputBits;
        bool const underwater = (unsigned)p.cursectnum < (unsigned)numsectors && sector[p.cursectnum].lotag == 2;
        auto const pose = s.extra <= 0 ? NNB_SkinPose::Dead
                        : underwater ? NNB_SkinPose::Swim
                        : !p.on_ground ? (p.vel.z < 0 ? NNB_SkinPose::Jump : NNB_SkinPose::Fall)
                        : input && TEST_SYNC_KEY(input->bits, SK_CROUCH) ? NNB_SkinPose::Crouch
                        : p.kickback_pic ? NNB_SkinPose::Fire
                        : p.pos.x != p.opos.x || p.pos.y != p.opos.y ? NNB_SkinPose::Run : NNB_SkinPose::Stand;
        NNB_DrawPlayerSkin(&t, slot, pack, x, y, pose, tilesiz[bodyTile + standOffset].y * t.yrepeat);
    }
}
