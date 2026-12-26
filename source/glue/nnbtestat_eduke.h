// NNBuild testing aid, the part Duke Nukem 3D, Ion Fury and Redneck Rampage
// share (their players come from the same EDuke32):
//
//   NNB_TESTAT=<player>,<tick>,<x>,<y>,<z>,<angle>
//
// puts that player there, facing that way, in that tick of the match (the
// movefifoplc count). Several, separated by ";", place several players.
// NNB_TESTINV=1 with it: that player also has every inventory item.
//
// The match's own doing: it must be set on every computer of the match, or the
// others go out of step. Included by the game's game.cpp, after its headers;
// G_DoMoveThings calls NNB_EdukeTestAt(movefifoplc) once a tick, after the
// tick count went up and the interpolations were updated.
#pragma once
#ifndef nnbtestat_eduke_h_
#define nnbtestat_eduke_h_

static inline void NNB_EdukeTestAt(int32_t tick)
{
    static int ats[4][6], haveAt = -1;
    if (haveAt < 0)
    {
        haveAt = 0;
        for (char const *e = getenv("NNB_TESTAT"); e && *e && haveAt < 4; e = strchr(e, ';') ? strchr(e, ';') + 1 : "")
        {
            int *const at = ats[haveAt];
            if (sscanf(e, "%d,%d,%d,%d,%d,%d", &at[0], &at[1], &at[2], &at[3], &at[4], &at[5]) == 6)
                haveAt++;
        }
    }
    for (int n = 0; n < haveAt; n++)
    {
        int const *const at = ats[n];
        if (tick != at[1] || (unsigned)at[0] >= MAXPLAYERS || !g_player[at[0]].ps || (unsigned)g_player[at[0]].ps->i >= MAXSPRITES)
            continue;
        auto *const ps = g_player[at[0]].ps;
        int16_t sect = ps->cursectnum;
        // A test start can be on the upper floor of a stacked room.
        // Retain the XY fallback for tests starting above or below a floor.
        updatesectorz(at[2], at[3], at[4], &sect);
        if (sect < 0)
            updatesector(at[2], at[3], &sect);
        if (sect < 0)
            continue;
        ps->pos = ps->opos = { at[2], at[3], at[4] };
        ps->vel = {};
        ps->q16ang = ps->oq16ang = fix16_from_int(at[5] & 2047);
        if (getenv("NNB_TESTINV"))
        {
            ps->inv_amount[GET_FIRSTAID] = 100, ps->inv_amount[GET_STEROIDS] = 400, ps->inv_amount[GET_HOLODUKE] = 2400;
            ps->inv_amount[GET_JETPACK] = 1600, ps->inv_amount[GET_SCUBA] = 6400, ps->inv_amount[GET_HEATS] = 1200, ps->inv_amount[GET_BOOTS] = 200;
            ps->inven_icon = ICON_FIRSTAID;
        }
        ps->cursectnum = sect;
        auto &spr = sprite[ps->i];
        spr.x = at[2], spr.y = at[3], spr.z = at[4] + PHEIGHT, spr.ang = at[5] & 2047;
        changespritesect(ps->i, sect);
        actor[ps->i].bpos = spr.xyz;
    }
}

#endif
