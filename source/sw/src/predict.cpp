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
#include "nnbsimclock.h"
#include "nnbpredictaim.h"
#include "nnbpredict.h"
#include "nnbcontact.h"
#include "viewtrace.h"
#include "nnbzeroping.h"   // NNBuild: this player's own shots are shown at once (every game)
#include "common.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "player.h"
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

// The count of ticks, the record of where each put the player, the check and
// the running again are the ones every game shares (glue/nnbpredict.h).
static nnb_predict_t SwPredict;
static nnb_drawfraction_t cameraFraction;
static nnb_drawgap_t cameraGap;
static nnb_drawaim_t cameraAim;
static nnb_mouseturn_t mouseTurn, mouseTilt;

void PredictMouseTurn(int32_t yaw, int32_t pitch)
{
    mouseTurn.add(yaw);
    mouseTilt.add(pitch);
}

int PredictViewRatio(int ratio)
{
    return NNB_PredictDrawRatio(cameraFraction, SwPredict.cursor, (int32_t)ototalclock, ratio);
}

void PredictViewGap(int &x, int &y, int &z, fix16_t &ang, fix16_t &horiz, int16_t &sect, int fromX, int fromY)
{
    double const now = timerGetClockSampleMs();
    if (PedanticMode)
        NNB_PredictDrawAim(cameraAim, SwPredict.cursor, now, cameraFraction.ratio, ppp->oq16ang, ppp->q16ang,
                           ppp->oq16horiz, ppp->q16horiz, ang, horiz);
    else
    {
        cameraAim = {};
        mouseTurn.draw(now, ang);
        mouseTilt.drawPitch(now, horiz, F16(PLAYER_HORIZ_MIN), F16(PLAYER_HORIZ_MAX));
    }
    auto const &body = Player[myconnectindex];
    NNB_PredictDrawGap(cameraGap, SwPredict.cursor, synctics * 1000. / 120.,
                       x, y, z, ang, horiz, sect, false, 0,
                       { (int32_t)movefifoplc, body.PlayerSprite, body.posx, body.posy, body.posz },
                       { ppp->posx - (double)ppp->oposx, ppp->posy - (double)ppp->oposy, cameraFraction.ratio });
    nnb_viewpath_t const path{fromX, fromY};
    path.clip(cameraGap, x, y, z, sect, [&](auto block) {
        short i;
        TRAVERSE_CONNECT(i)
            if (i != myconnectindex && !PlayerSpectates(Player + i) && (unsigned)Player[i].PlayerSprite < MAXSPRITES)
                block(SW_PlayerViewContact(i));
    });
}

// The course the view was drawn along before a wrong prediction was made
// again (CorrectPrediction), for PredictSmoothView.
typedef struct
{
    int ox, oy, oz, x, y, z;
    int32_t tick;   // the prediction's: the tick after the one that put it at x, y, z (-1: the game's player)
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
    c->tick = pp == ppp ? SwPredict.cursor : -1;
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
    if (!PredictionOn || !pp->SpriteP)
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


// Where the prediction compares the player: its place, the bob of its view
// (in z), where it faces and looks.
static void PredictWhere(PLAYERp pp, nnb_predictat_t *at)
{
    at->x = pp->posx;
    at->y = pp->posy;
    at->z = pp->posz + pp->bob_z;
    at->ang = pp->q16ang;
    at->horiz = pp->q16horiz;
}

// One tick of prediction: tick <tick> of this player's input on the copy (ppp).
static void
PredictTick(int tick, nnb_predictat_t *at)
{
    USERp u;
    SPRITE spr;
    int bakrandomseed;

    ppp->input = Player[myconnectindex].inputfifo[tick & (MOVEFIFOSIZ-1)];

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

    PredictWhere(ppp, at);
}

// Predicts this player's ticks as far as its own input goes (MoveLoop).
void
PredictAdvance(void)
{
    if (PredictionOn && CommEnabled && Player[myconnectindex].SpriteP)
        NNB_PredictAdvance(&SwPredict, (int32_t)Player[myconnectindex].movefifoend, PredictTick);
    pWeaponAhead();
}

// The tick count starts again (InitNetVars).
void
PredictReset(void)
{
    cameraFraction = {};
    cameraGap = {};
    cameraAim = {};
    mouseTurn = {};
    mouseTilt = {};
    NNB_PredictReset(&SwPredict, 0);
    pWeaponAheadReset();
    NNB_ZpReset();
}

// A player who came into a running match at tick <tick> without it stopping
// (latejoin.cpp): its prediction starts there, from its player as it is.
void
PredictStartAt(int tick)
{
    NNB_PredictReset(&SwPredict, tick);
    pWeaponAheadReset();
    NNB_ZpReset();
    InitPrediction(&Player[myconnectindex]);
}

// The game's state was replaced by the host's of tick <tick> (state sync,
// latejoin.cpp): the copy starts again from the game's player as it is now,
// and predicts from that tick. The view leaves the course it was on gently,
// as after a wrong prediction.
void
PredictRestart(int tick)
{
    pWeaponAheadReset();
    if (PredictionOn && CommEnabled && !PredictCorrected)
    {
        PredictGetCourse(ppp, &PredictOldCourse);
        PredictCorrected = TRUE;
    }
    NNB_PredictReset(&SwPredict, tick);
    InitPrediction(&Player[myconnectindex]);
}

// The game's state was replaced by the host's of tick <tick>, as it is ten
// times a second in a match with a host (the state stream, latejoin.cpp).
// As a rule nothing was wrong: the state is the one this game had worked out
// itself. So the copy and the record of where each tick put the player stay
// as they are, and the view is drawn on from where it was. Starting the copy
// again every time (PredictRestart) would count as a wrong prediction ten
// times a second and move the view by whatever the copy and the game differ
// in between two ticks. Should the host's state have the player somewhere
// else, the check after the next tick finds that (CorrectPrediction) and the
// view slides over, as after any wrong prediction.
//
// <ahead>: the state is of a tick this game had not got to (it had fallen
// behind the match and jumps): the copy has nothing to go on from and starts
// again. The same when the player is another sprite in the host's state than
// in the copy: a tick of prediction would then move the wrong one.
void
PredictKeep(int tick, SWBOOL ahead)
{
    PLAYERp const pp = &Player[myconnectindex];

    pWeaponAheadAgain();
    if (!PredictionOn || !CommEnabled || ahead || tick > SwPredict.cursor
        || ppp->PlayerSprite != pp->PlayerSprite || ppp->PlayerUnderSprite != pp->PlayerUnderSprite
        || ppp->SpriteP != pp->SpriteP || ppp->UnderSpriteP != pp->UnderSpriteP)
    {
        PredictRestart(tick);
        return;
    }

    // The load made the weapons and the numbers on screen anew: what the
    // copy holds of them is the game's, as when the copy was made. (A tick of
    // prediction does not touch them.)
    ppp->PanelSpriteList = pp->PanelSpriteList;
    ppp->CurWpn = pp->CurWpn;
    memcpy(ppp->Wpn, pp->Wpn, sizeof(ppp->Wpn));
    ppp->Chops = pp->Chops;
    memcpy(ppp->InventorySprite, pp->InventorySprite, sizeof(ppp->InventorySprite));
    ppp->InventorySelectionBox = pp->InventorySelectionBox;
    ppp->MiniBarHealthBox = pp->MiniBarHealthBox;
    ppp->MiniBarAmmo = pp->MiniBarAmmo;
    memcpy(ppp->MiniBarHealthBoxDigit, pp->MiniBarHealthBoxDigit, sizeof(ppp->MiniBarHealthBoxDigit));
    memcpy(ppp->MiniBarAmmoDigit, pp->MiniBarAmmoDigit, sizeof(ppp->MiniBarAmmoDigit));
}

unsigned int
PredictCursor(void)
{
    return (unsigned int)SwPredict.cursor;
}

// The game has run tick <actualfifoplc>: if the prediction had the player
// elsewhere, it starts again from the game's player.
void
CorrectPrediction(int actualfifoplc)
{
    if (!PredictionOn || !CommEnabled || !Player[myconnectindex].SpriteP)
        return;

    nnb_predictat_t actual;
    PredictWhere(&Player[myconnectindex], &actual);
    int const ran = actualfifoplc + 1;
    bool contact = false;
    if (SwPredict.cursor > ran)
    {
        short i;
        TRAVERSE_CONNECT(i)
        {
            auto *other = Player + i;
            if (i == myconnectindex || !other->SpriteP || PlayerSpectates(other) || TEST(other->Flags, PF_DEAD))
                continue;
            int const separation = (Player[myconnectindex].SpriteP->clipdist + other->SpriteP->clipdist) * 4;
            if (NNB_PredictContact(SwPredict, ran, other->posx, other->posy, other->posz,
                                   other->oposx, other->oposy, separation))
            {
                contact = true;
                break;
            }
        }
    }
    if (!NNB_PredictCheck(&SwPredict, ran, &actual, contact))
        return;

    viewtrace_correction(actualfifoplc);

    // Keep the course the view is on now (the first one since the last frame
    // if there are several), so that the view can leave it gently.
    if (!PredictCorrected)
    {
        PredictGetCourse(ppp, &PredictOldCourse);
        PredictOldCourse.tick = SwPredict.shown;   // (the check put the cursor back to the game's tick)
        PredictCorrected = TRUE;
    }

    InitPrediction(&Player[myconnectindex]);
    NNB_PredictAdvance(&SwPredict, (int32_t)Player[myconnectindex].movefifoend, PredictTick);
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
    static nnb_predictease_t ease;   // glue/nnbpredict.h

    double const now = timerGetClockSampleMs();

    if (!PredictionOn || !CommEnabled || (camerapp != ppp && camerapp != Player + myconnectindex))
    {
        lastsrc = NULL;
        NNB_PredictEaseStop(&ease);
        ease.lastMs = now;
        PredictCorrected = FALSE;
        return;
    }

    SWBOOL jumped = FALSE;
    int32_t from[3], to[3];         // the view on the course it was on, and on the one it is on now
    PREDICT_COURSE c;

    if (lastsrc && camerapp != lastsrc)
    {
        PredictGetCourse(lastsrc, &c);
        PredictCourseAt(&c, lastsrc == ppp ? predratio : gameratio, &from[0], &from[1], &from[2]);
        jumped = TRUE;
    }
    else if (PredictCorrected && camerapp == ppp && lastsrc == ppp)
    {
        // What the correction moved (glue/nnbpredict.h): at the same tick,
        // or, when the prediction has taken a tick more since, at the tick
        // both have (else a tick of the player's own walking was taken for a
        // correction, and held back).
        PredictGetCourse(ppp, &c);
        nnb_predictview_t const b = { PredictOldCourse.tick, { PredictOldCourse.ox, PredictOldCourse.oy, PredictOldCourse.oz },
                                      { PredictOldCourse.x, PredictOldCourse.y, PredictOldCourse.z } };
        nnb_predictview_t const a = { c.tick, { c.ox, c.oy, c.oz }, { c.x, c.y, c.z } };
        NNB_PredictEaseChange(&ease, now, &b, &a, predratio, 1024, Z(64),
                              cameraFraction.sameInput((int32_t)movefifoplc));
    }

    if (jumped)
    {
        PredictGetCourse(camerapp, &c);
        PredictCourseAt(&c, camerapp == ppp ? predratio : gameratio, &to[0], &to[1], &to[2]);
    }

    PredictCorrected = FALSE;
    lastsrc = camerapp;

    NNB_PredictEase(&ease, now, jumped ? from : nullptr, jumped ? to : nullptr, 1024, Z(64), x, y, z);
}

// The clock everything the game moves is drawn by (glue/nnbsimclock.h).
static nnb_simclock_t simClock = NNB_SIMCLOCK_INIT;

void
SimTickRan(void)
{
    NNB_SimClockTick(&simClock, synctics * 1000.0 / 120.0, timerGetFractionalTicks());
}

int
SimSmoothRatio(void)
{
    return NNB_SimClockRatio(&simClock, synctics * 1000.0 / 120.0, timerGetFractionalTicks());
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

// The item this player has chosen (inventory left and right, InventoryKeys),
// with its inputs the match has not run yet: its status bar and the row of
// items show it at once; the match has it the round trip later. (A key held
// counts once, as InventoryKeys counts it.)
short
PredictInventoryNum(PLAYERp pp, bool *browsing)
{
    short num = pp->InventoryNum;
    if (browsing)
        *browsing = false;
    if (!PredictionOn || !CommEnabled || pp != Player + myconnectindex || TEST(pp->Flags, PF_DEAD))
        return num;
    int end = (int)pp->movefifoend;
    bool scroll = false;
    int const pending = Net_PendingInventory(end, scroll);
    bool left = FLAG_KEY_PRESSED(pp, SK_INV_LEFT), right = FLAG_KEY_PRESSED(pp, SK_INV_RIGHT);
    for (int t = (int)movefifoplc; t < end; t++)
    {
        int const bits = pp->inputfifo[t & (MOVEFIFOSIZ - 1)].bits;
        if (!(bits & BIT(SK_INV_LEFT)))
            left = true;
        else if (left)
            left = false, scroll = true, num--;
        if (!(bits & BIT(SK_INV_RIGHT)))
            right = true;
        else if (right)
            right = false, scroll = true, num++;
        if (num < 0)
            num = MAX_INVENTORY - 1;
        if (num >= MAX_INVENTORY)
            num = 0;
    }
    if (browsing)
        *browsing = scroll;
    int const shown = (num + pending) % MAX_INVENTORY;
    return shown < 0 ? shown + MAX_INVENTORY : shown;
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
    unsigned serial;    // which weapon it is, counted up (PredictWeaponTraceId)
    SWBOOL sway;        // drawn with the predicted sway last time
    double ox, oy;      // what is left of the difference
    int lx, ly;         // where it was drawn last time
    double lastms;
    int px, py, cx, cy; // where the game had it the tick before, and now
    unsigned tick;
    double fx, fy;      // where it is drawn, following all that closely
} WEAPON_DRAW;

static WEAPON_DRAW WeaponDraw[8];
static unsigned WeaponDrawSerial;

// When the game's state is replaced by the host's (state sync and the state
// stream, latejoin.cpp), the weapons on screen are made anew: other blocks of
// memory, or the same ones in another order. WeaponDraw knows a weapon by
// its block, so it would lose where each was drawn last, or take one
// weapon's for another's, and the weapon in the hand would jump at every
// state. Before the load each entry notes which sprite of this player's list
// it is of (the n-th with that ID), and after it finds that sprite again.
static struct
{
    short id, nth;      // nth < 0: not in the list
} WeaponDrawWas[SIZ(WeaponDraw)];

void
PredictWeaponsKeep(void)
{
    PLAYERp const pp = Player + myconnectindex;
    PANEL_SPRITEp psp, next;

    for (unsigned i = 0; i < SIZ(WeaponDraw); i++)
    {
        WeaponDrawWas[i].nth = -1;
        if (!WeaponDraw[i].psp)
            continue;
        TRAVERSE(&pp->PanelSpriteList, psp, next)
        {
            if (psp == WeaponDraw[i].psp)
            {
                PANEL_SPRITEp q, qnext;
                short nth = 0;
                TRAVERSE(&pp->PanelSpriteList, q, qnext)
                {
                    if (q == psp)
                        break;
                    if (q->ID == psp->ID)
                        nth++;
                }
                WeaponDrawWas[i].id = psp->ID;
                WeaponDrawWas[i].nth = nth;
                break;
            }
        }
    }
}

void
PredictWeaponsPut(void)
{
    PLAYERp const pp = Player + myconnectindex;
    PANEL_SPRITEp psp, next;

    for (unsigned i = 0; i < SIZ(WeaponDraw); i++)
    {
        // (One that is not found is no weapon's any more: the next weapon
        // that needs an entry starts a fresh one.)
        WeaponDraw[i].psp = NULL;
        short nth = WeaponDrawWas[i].nth;
        if (nth < 0)
            continue;
        TRAVERSE(&pp->PanelSpriteList, psp, next)
        {
            if (psp->ID == WeaponDrawWas[i].id && nth-- == 0)
            {
                WeaponDraw[i].psp = psp;
                break;
            }
        }
    }
}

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
    oldest->serial = ++WeaponDrawSerial;
    return oldest;
}

// For the view trace (NNB_VIEWTRACE): a number that stays the same for as
// long as psp is the same weapon on screen. Its block of memory will not do:
// it is another one after every state taken from the host.
int
PredictWeaponTraceId(PANEL_SPRITEp psp)
{
    const WEAPON_DRAW *is = NULL;
    for (auto &e : WeaponDraw)
        if (e.psp == psp && (!is || e.lastms > is->lastms))     // (the one it is drawn by)
            is = &e;
    return is ? (int)(is->serial & 0xffffff) : (int)(((intptr_t)psp >> 4) & 0xffffff);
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
