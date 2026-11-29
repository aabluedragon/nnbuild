//-------------------------------------------------------------------------
/*
Copyright (C) 1997, 2005 - 3D Realms Entertainment

This file is part of Shadow Warrior version 1.2

Shadow Warrior is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

Original Source: 1997 - Frank Maddin and Jim Norwood
Prepared for public release: 03/28/2005 - Charlie Wiederhold, 3D Realms
*/
//-------------------------------------------------------------------------

//#define MAIN
#define QUIET
#include "build.h"
#include "viewtrace.h"
#include "common.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
//#include "quake.h"
//#include "jsector.h"

//#include "mytypes.h"
//#include "control.h"
//#include "function.h"
#include "network.h"
#include "lists.h"
#include "timer.h"
#include <math.h>
//#include "symutil.h"

SWBOOL PredictionOn = TRUE;
SWBOOL Prediction = FALSE;
PLAYER PredictPlayer;
USER PredictUser;
PLAYERp ppp = &PredictPlayer;

typedef struct
{
    int x,y,z;
    int bob_z;
    fix16_t q16horiz, q16ang;
    short filler;
} PREDICT, *PREDICTp;

PREDICT Predict[MOVEFIFOSIZ];
unsigned int predictmovefifoplc;

// The course the view was drawn along before a wrong prediction was made
// again (CorrectPrediction), for PredictSmoothView.
typedef struct
{
    int ox, oy, oz, x, y, z;
} PREDICT_COURSE;

static SWBOOL PredictCorrected;
static PREDICT_COURSE PredictOldCourse;

static void PredictGetCourse(PLAYERp pp, PREDICT_COURSE *c)
{
    c->ox = pp->oposx;
    c->oy = pp->oposy;
    c->oz = pp->oposz + pp->obob_z;
    c->x = pp->posx;
    c->y = pp->posy;
    c->z = pp->posz + pp->bob_z;
}

void DoPlayerSectorUpdatePreMove(PLAYERp);
void DoPlayerSectorUpdatePostMove(PLAYERp);

#define PREDICT_DEBUG 0

#if PREDICT_DEBUG
void (*pred_last_func)(PLAYERp) = NULL;
#endif

void
InitPrediction(PLAYERp pp)
{
    if (!PredictionOn)
        return;

#if PREDICT_DEBUG
    pred_last_func = pp->DoPlayerAction;
#endif

    // make a copy of player struct and sprite
    *ppp = *pp;
    PredictUser = *User[pp->PlayerSprite];
}

#if PREDICT_DEBUG
PredictDebug(PLAYERp ppp)
{
    static FILE *fout = NULL;
    static char pred_sym_name[80];

    if (SymCountCode == 0)
        LoadSymTable("swcode.sym", &SymTableCode, &SymCountCode);

    if (SymCountCode <= 0)
        return;

    if (!fout)
    {
        if ((fout = fopen("dbgpred.txt", "wb")) == NULL)
            return;
    }

    if (ppp->DoPlayerAction != pred_last_func)
    {
        extern uint32_t MoveThingsCount;
        SYM_TABLEp st_ptr;
        uint32_t unrelocated_offset;
        uint32_t offset_from_symbol;

        unrelocated_offset = SymCodePtrToOffset((void *)ppp->DoPlayerAction);
        st_ptr = SearchSymTableByOffset(SymTableCode, SymCountCode, unrelocated_offset, &offset_from_symbol);
        ASSERT(st_ptr);
        strcpy(pred_sym_name, st_ptr->Name);

        fprintf(fout, "%s, %d\n", pred_sym_name, MoveThingsCount);
    }
}
#endif


void
DoPrediction(PLAYERp ppp)
{
    USERp u;
    SPRITE spr;
    int bakrandomseed;

    // routine called from MoveLoop

    if (!PredictionOn)
        return;

    ppp->input = Player[myconnectindex].inputfifo[predictmovefifoplc & (MOVEFIFOSIZ-1)];

    // get rid of input bits so it doesn't go into other code branches that would
    // get it out of sync
    RESET(ppp->input.bits,
          BIT(SK_SHOOT)|BIT(SK_OPERATE)|BIT(SK_INV_LEFT)|BIT(SK_INV_RIGHT)|
          BIT(SK_INV_USE)|BIT(SK_HIDE_WEAPON)|
          BIT(SK_AUTO_AIM)|
          BIT(SK_CENTER_VIEW)|
          SK_WEAPON_MASK|
          SK_INV_HOTKEY_MASK
          );

    SET(ppp->KeyPressFlags,
        BIT(SK_SHOOT)|BIT(SK_OPERATE)|BIT(SK_INV_LEFT)|BIT(SK_INV_RIGHT)|
        BIT(SK_INV_USE)|BIT(SK_HIDE_WEAPON)|
        BIT(SK_AUTO_AIM)|
        BIT(SK_CENTER_VIEW)|
        SK_WEAPON_MASK|
        SK_INV_HOTKEY_MASK
        );

    // back up things so they won't get stepped on
    bakrandomseed = randomseed;
    spr = sprite[Player[myconnectindex].PlayerSprite];
    sprite[Player[myconnectindex].PlayerSprite].cstat = 0;

    u = User[ppp->PlayerSprite];
    User[ppp->PlayerSprite] = &PredictUser;

    ppp->oq16ang = ppp->q16ang;
    ppp->oposx = ppp->posx;
    ppp->oposy = ppp->posy;
    ppp->oposz = ppp->posz;
    ppp->obob_z = ppp->bob_z;
    ppp->oq16horiz = ppp->q16horiz;

#if PREDICT_DEBUG
    PredictDebug(ppp);
#endif

    // go through the player MOVEMENT code only
    Prediction = TRUE;
    DoPlayerSectorUpdatePreMove(ppp);
    (*ppp->DoPlayerAction)(ppp);
    DoPlayerSectorUpdatePostMove(ppp);
    Prediction = FALSE;

    // restore things
    User[ppp->PlayerSprite] = u;
    sprite[Player[myconnectindex].PlayerSprite] = spr;
    randomseed = bakrandomseed;

    Predict[predictmovefifoplc & (MOVEFIFOSIZ-1)].q16ang = ppp->q16ang;
    Predict[predictmovefifoplc & (MOVEFIFOSIZ-1)].x = ppp->posx;
    Predict[predictmovefifoplc & (MOVEFIFOSIZ-1)].y = ppp->posy;
    Predict[predictmovefifoplc & (MOVEFIFOSIZ-1)].z = ppp->posz;
    Predict[predictmovefifoplc & (MOVEFIFOSIZ-1)].bob_z = ppp->bob_z;
    Predict[predictmovefifoplc & (MOVEFIFOSIZ-1)].q16horiz = ppp->q16horiz;
    predictmovefifoplc++;
}

void
CorrectPrediction(int actualfifoplc)
{
    PREDICTp predict = &Predict[actualfifoplc & (MOVEFIFOSIZ-1)];

    if (!PredictionOn)
        return;

    if (!CommEnabled)
        return;

    // see if player position is predicted position
    if (predict->q16ang == Player[myconnectindex].q16ang &&
        predict->x == Player[myconnectindex].posx &&
        predict->y == Player[myconnectindex].posy &&
        predict->z == Player[myconnectindex].posz &&
        predict->bob_z == Player[myconnectindex].bob_z &&
        predict->q16horiz == Player[myconnectindex].q16horiz
        )
    {
        return;
    }

//    //DSPRINTF(ds,"PREDICT ERROR: %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld", fix16_to_int(predict->q16ang),  fix16_to_int(Player[myconnectindex].q16ang), predict->x,    Player[myconnectindex].posx, predict->y,    Player[myconnectindex].posy, predict->z,    Player[myconnectindex].posz,  fix16_to_int(predict->q16horiz),fix16_to_int(Player[myconnectindex].q16horiz));
//    MONO_PRINT(ds);

    viewtrace_correction(actualfifoplc);

    // Keep the course the view is on now (the first one since the last frame
    // if there are several), so that the view can leave it gently.
    if (!PredictCorrected)
    {
        PredictGetCourse(ppp, &PredictOldCourse);
        PredictCorrected = TRUE;
    }

    InitPrediction(&Player[myconnectindex]);
    // puts the predicted pos back to actual pos
    predictmovefifoplc = movefifoplc;

    while (predictmovefifoplc < Player[myconnectindex].movefifoend)
    {
        DoPrediction(ppp);
    }
}

// Whether the local player's own view in a network game can be drawn from
// the prediction (ppp).  What a player does dead, on a ladder or with a
// sector object (a boat, a tank, a turret, anything it rides) is done only in
// the game itself: those actions return at once while predicting, because
// they change things a prediction must not touch.  The predicted player then
// stands still, and every tick puts it back where the game has it, without
// the step between: the view would move in steps 25 ms apart.  The game's
// own player is drawn instead, which the game moves smoothly from tick to
// tick, only later.
SWBOOL
PredictionCanFollow(PLAYERp pp)
{
    if (!PredictionOn || !CommEnabled || pp != Player + myconnectindex)
        return FALSE;

    if (TEST(pp->Flags, PF_DEAD | PF_CLIMBING))
        return FALSE;

    if (pp->sop || pp->sop_riding || pp->sop_remote)
        return FALSE;

    return TRUE;
}

static void PredictCourseAt(PREDICT_COURSE const *c, int smoothratio, int *x, int *y, int *z)
{
    *x = c->ox + mulscale16(c->x - c->ox, smoothratio);
    *y = c->oy + mulscale16(c->y - c->oy, smoothratio);
    *z = c->oz + mulscale16(c->z - c->oz, smoothratio);
}

// The view of the local player in a network game does not jump when its
// prediction turns out wrong and is made again from the game's state, or
// when it changes between the prediction and the game's own player
// (PredictionCanFollow).  The difference between where the view was going
// and where it goes now is kept and fades out over about a tenth of a
// second, so the view slides over to the new course instead.  A difference
// larger than a room (a teleport, a new life) is not kept: the view goes
// there at once.
//
// camerapp is the player the view is drawn from; *x, *y, *z the view drawn
// from it (bob_z included in *z or not, as long as it is the same every
// frame), the prediction (ppp) at predratio, the game's player at gameratio.
// Only the view moves: nothing here is part of the game.
void
PredictSmoothView(PLAYERp camerapp, int predratio, int gameratio, int *x, int *y, int *z)
{
    static PLAYERp lastsrc;
    static double ex, ey, ez, lastms;

    double const now = timerGetFractionalTicks();
    double const dt = now - lastms;
    lastms = now;

    if (!PredictionOn || !CommEnabled || (camerapp != ppp && camerapp != Player + myconnectindex))
    {
        lastsrc = NULL;
        ex = ey = ez = 0;
        PredictCorrected = FALSE;
        return;
    }

    if (dt > 0)
    {
        double const k = exp(-dt / 40.0);
        ex *= k;
        ey *= k;
        ez *= k;
    }

    SWBOOL jumped = FALSE;
    int fx = 0, fy = 0, fz = 0;     // the view on the course it was on
    PREDICT_COURSE c;

    if (lastsrc && camerapp != lastsrc)
    {
        PredictGetCourse(lastsrc, &c);
        PredictCourseAt(&c, lastsrc == ppp ? predratio : gameratio, &fx, &fy, &fz);
        jumped = TRUE;
    }
    else if (PredictCorrected && camerapp == ppp && lastsrc == ppp)
    {
        PredictCourseAt(&PredictOldCourse, predratio, &fx, &fy, &fz);
        jumped = TRUE;
    }

    if (jumped)
    {
        PredictGetCourse(camerapp, &c);
        int nx, ny, nz;
        PredictCourseAt(&c, camerapp == ppp ? predratio : gameratio, &nx, &ny, &nz);

        double const dx = ex + (fx - nx), dy = ey + (fy - ny), dz = ez + (fz - nz);
        if (fabs(dx) < 1024 && fabs(dy) < 1024 && fabs(dz) < Z(64))
            ex = dx, ey = dy, ez = dz;
        else
            ex = ey = ez = 0;
    }

    PredictCorrected = FALSE;
    lastsrc = camerapp;

    *x += (int)ex;
    *y += (int)ey;
    *z += (int)ez;
}

// In a network game a tick of the game runs when every player's keys for it
// are here, which is not when this computer's own clock ticks (that clock
// counts smoothratio for the prediction).  Everything the game moves is drawn
// between its last two ticks; counted from this computer's clock, a tick that
// ran halfway through the count made all of it jump a tick ahead and back, 40
// times a second (at some delays, and at all of them with an uneven network).
// SimTickRan notes when each tick ran, on a clock of its own that follows the
// ticks as they come but evenly, and SimSmoothRatio counts from that clock.
// When a tick is late, what the game moves stays at its last place until the
// tick comes, rather than going back.
static double simTickMs = -1;

void
SimTickRan(void)
{
    double const now = timerGetFractionalTicks();
    double const len = synctics * 1000.0 / 120.0;

    if (simTickMs < 0 || fabs(now - (simTickMs + len)) > 2 * len)
    {
        simTickMs = now;        // the first tick, or after a stop: start here
        return;
    }

    // Where the tick was due, moved an eighth of the way to when it came.
    double const due = simTickMs + len;
    simTickMs = due + (now - due) / 8;
}

int
SimSmoothRatio(void)
{
    if (simTickMs < 0)
        return 65536;

    double const len = synctics * 1000.0 / 120.0;
    double const r = (timerGetFractionalTicks() - simTickMs) / len;

    return r <= 0 ? 0 : r >= 1 ? 65536 : (int)(r * 65536);
}

// The weapon in the local player's hand sways while the player moves
// (pWeaponBob in panel.cpp).  That runs in the game, from the game's player,
// so in a network game the weapon started and stopped swaying a round trip
// after the player did, while the view moved at once.  Duke draws its weapon
// from the predicted player.  Here the game's panel sprites are left as they
// are; only where a weapon is drawn changes: while the game has it at its
// place of rest plus its sway (and nothing else is moving it: raising,
// firing, reloading), it is drawn with a sway of its own, worked out the same
// way from the predicted player's movement on a clock of this computer.
extern char UziRecoilYadj;

static struct
{
    SWBOOL valid;       // following the prediction
    SWBOOL on;          // swaying (PANF_BOB)
    double ndx;         // sin_ndx
    double lastms;
} PredictBob;

static short PredictBobVel(PLAYERp pp)
{
    // as pWeaponBob
    short bobvel = FindDistance2D(pp->xvect, pp->yvect) >> 15;
    bobvel = bobvel + DIV4(bobvel);
    return min(bobvel, short(128));
}

// Once a frame, before the player's panel sprites are drawn.
void
PredictWeaponFrame(PLAYERp pp)
{
    double const now = timerGetFractionalTicks();
    double dt = now - PredictBob.lastms;
    PredictBob.lastms = now;

    if (!PredictionCanFollow(pp))
    {
        PredictBob.valid = FALSE;
        return;
    }

    if (!PredictBob.valid)
    {
        // start from where the game's weapon is
        PANEL_SPRITEp psp, next;
        PredictBob.on = FALSE;
        PredictBob.ndx = 0;
        TRAVERSE(&pp->PanelSpriteList, psp, next)
        {
            if (psp->sin_amt > 0 && psp->bob_height_shift > 0)
            {
                PredictBob.on = !!TEST(psp->flags, PANF_BOB);
                PredictBob.ndx = psp->sin_ndx;
                break;
            }
        }
        PredictBob.valid = TRUE;
        dt = 0;
    }

    if (dt < 0 || dt > 250)
        dt = 0;

    if (PLAYER_MOVING(ppp))
        PredictBob.on = TRUE;
    else if (PredictBob.on && ((int)PredictBob.ndx & 1023) < 70)
    {
        // stops where it crosses the middle, as pWeaponBob does
        PredictBob.on = FALSE;
        PredictBob.ndx = (int)PredictBob.ndx & 1024;
    }

    if (PredictBob.on)
    {
        // pWeaponBob: (synctics << 3) a tick, and RANDOM_P2(8) * synctics
        // more, 3.5 * synctics on average
        double const perms = ((synctics << 3) + 3.5 * synctics) / (synctics * 1000.0 / 120.0);
        PredictBob.ndx += dt * perms;
        while (PredictBob.ndx >= 2048)
            PredictBob.ndx -= 2048;
    }
}

// What the game does with a weapon (firing, raising, lowering, reloading) it
// does a tick at a time, 25 ms apart, in steps of up to 30 pixels; it is
// drawn between its last two places, as everything else the game moves
// (smoothratio), unless it jumped further (a weapon put out of sight).
// Duke draws its weapon between ticks the same way.
//
// A weapon goes from its sway to what the game does with it and back.  The drawn sway is this computer's,
// the game's place is the game's, so at that moment the weapon would jump by
// up to a sway's width.  The difference is kept for each weapon sprite and
// fades out over about a tenth of a second, so the weapon glides over.
typedef struct
{
    PANEL_SPRITEp psp;
    SWBOOL sway;        // drawn with the predicted sway last time
    double ox, oy;      // what is left of the difference
    int lx, ly;         // where it was drawn last time
    double lastms;
    int px, py, cx, cy; // where the game had it the tick before, and now
    unsigned tick;
    double fx, fy;      // where it is drawn, following all that closely
} WEAPON_DRAW;

static WEAPON_DRAW WeaponDraw[8];

static WEAPON_DRAW *PredictWeaponEntry(PANEL_SPRITEp psp, double now, SWBOOL *fresh)
{
    WEAPON_DRAW *oldest = &WeaponDraw[0];
    for (auto &e : WeaponDraw)
    {
        if (e.psp == psp && now - e.lastms < 250)
        {
            *fresh = FALSE;
            return &e;
        }
        if (e.lastms < oldest->lastms)
            oldest = &e;
    }
    *fresh = TRUE;
    oldest->psp = psp;
    return oldest;
}

// Where to draw the panel sprite psp of the local player: *x, *y are where
// the game has it, changed when it is a weapon at rest that sways, and
// glided over when that changes.
void
PredictWeaponBob(PANEL_SPRITEp psp, int *x, int *y)
{
    if (!PredictBob.valid || psp->sin_amt <= 0 || psp->bob_height_shift <= 0)
        return;

    PLAYERp const pp = psp->PlayerP;
    if (pp != Player + myconnectindex)
        return;

    // Is it where pWeaponBob put it this tick?  Otherwise something else
    // moves it, and it is drawn where the game has it.
    int simx = 0, simy = 0;
    if (TEST(psp->flags, PANF_BOB))
    {
        simx = psp->sin_amt * sintable[psp->sin_ndx & 2047] >> 14;
        simy = (PredictBobVel(pp) >> psp->bob_height_shift) * sintable[(psp->sin_ndx + 512) & 1023] >> 14;
    }
    SWBOOL const sway = (psp->x == psp->xorig + simx && psp->y == psp->yorig + simy + UziRecoilYadj);

    double const now = timerGetFractionalTicks();
    SWBOOL fresh;
    WEAPON_DRAW *const e = PredictWeaponEntry(psp, now, &fresh);

    if (fresh)
    {
        e->px = e->cx = psp->x;
        e->py = e->cy = psp->y;
        e->tick = movefifoplc;
    }
    else if (e->tick != movefifoplc)
    {
        e->px = e->cx;
        e->py = e->cy;
        e->tick = movefifoplc;
    }
    e->cx = psp->x;
    e->cy = psp->y;

    int nx = *x, ny = *y;
    if (!sway && abs(e->cx - e->px) <= 64 && abs(e->cy - e->py) <= 64)
    {
        nx = e->px + mulscale16(e->cx - e->px, smoothratio);
        ny = e->py + mulscale16(e->cy - e->py, smoothratio);
    }
    if (sway)
    {
        int bx = 0, by = 0;
        if (PredictBob.on)
        {
            int const ndx = (int)PredictBob.ndx & 2047;
            bx = psp->sin_amt * sintable[ndx] >> 14;
            by = (PredictBobVel(ppp) >> psp->bob_height_shift) * sintable[(ndx + 512) & 1023] >> 14;
        }
        nx = psp->xorig + bx;
        ny = psp->yorig + by + UziRecoilYadj;
    }

    if (fresh)
    {
        e->ox = e->oy = 0;
        e->sway = sway;
    }
    else
    {
        double const dt = now - e->lastms;
        if (dt > 0)
        {
            double const k = exp(-dt / 35.0);
            e->ox *= k;
            e->oy *= k;
        }
        if (sway != e->sway)
        {
            // carry on from where it was drawn
            e->ox = e->lx - nx;
            e->oy = e->ly - ny;
            if (fabs(e->ox) > 100 || fabs(e->oy) > 100)
                e->ox = e->oy = 0;
            e->sway = sway;
        }
    }

    // The game's ticks come a little unevenly, so its place between them
    // stops for a frame now and then and catches up in the next; the drawn
    // weapon follows it within about 15 ms, which evens
    // that out.  Further than a weapon moves in a tick, it goes at once.
    double const tx = nx + e->ox, ty = ny + e->oy;
    double const dt = now - e->lastms;
    if (fresh || fabs(tx - e->fx) > 64 || fabs(ty - e->fy) > 64 || dt <= 0 || dt > 100)
    {
        if (fresh || dt != 0)
            e->fx = tx, e->fy = ty;
    }
    else
    {
        double const k = 1 - exp(-dt / 14.0);
        e->fx += (tx - e->fx) * k;
        e->fy += (ty - e->fy) * k;
    }

    *x = (int)lrint(e->fx);
    *y = (int)lrint(e->fy);
    e->lx = *x;
    e->ly = *y;
    e->lastms = now;
}
