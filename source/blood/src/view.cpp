//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 Nuke.YKT

This file is part of NBlood.

NBlood is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "a.h"
#include "build.h"
#include "colmatch.h"
#include "pragmas.h"
#include "mmulti.h"
#include "osd.h"
#include "nnbscore.h"   // NNBuild: scoreboard helpers
#include "nnblift.h"
#include "viewtrace.h"  // NNBuild: the view drawn, for tests (NNB_VIEWTRACE)
#include "common_game.h"

#include "aihand.h"
#include "blood.h"
#include "choke.h"
#include "config.h"
#include "db.h"
#include "demo.h"
#include "matchdemo.h"
#include "endgame.h"
#include "gamemenu.h"
#include "gameutil.h"
#include "globals.h"
#include "gfx.h"
#include "levels.h"
#include "loadsave.h"
#include "map2d.h"
#include "messages.h"
#include "menu.h"
#include "mirrors.h"
#include "network.h"
#include "player.h"
#include "replace.h"
#include "screen.h"
#include "sectorfx.h"
#include "seq.h"
#include "tile.h"
#include "trig.h"
#include "view.h"
#include "warp.h"
#include "weapon.h"
#include "nnbskin.h"
#include "nnbzeroping.h"
#include "weather.h"
#include "nnbflight.h"
#include "nnbcontact.h"
#include "nnbpredictaim.h"
#include "nnboverhead.h"
#include "nnbpredict.h"   // NNBuild: the prediction every game shares
#ifdef NOONE_EXTENSIONS
#include "nnexts.h"
#endif

struct VIEW {
    int at0;
    int at4;
    int at8; // bob height
    int atc; // bob width
    int at10;
    int at14;
    int at18; // bob sway y
    int at1c; // bob sway x
    fix16_t at20;
    fix16_t at24; // horiz
    int at28; // horizoff
    int at2c;
    fix16_t at30; // angle
    int at34; // weapon z
    int at38; // view z
    int at3c;
    int at40;
    int at44;
    int at48; // posture
    int at4c; // spin
    int at50; // x
    int at54; // y
    int at58; // z
    int at5c; //xvel
    int at60; //yvel
    int at64; //zvel
    short at68; // sectnum
    unsigned int at6a; // floordist
    char at6e; // look center
    char at6f;
    char at70; // run
    char at71; // jump
    char at72; // underwater
    short at73; // sprite flags
    SPRITEHIT at75;
    // NNBuild: the player's body as the prediction has it: the sequence its
    // posture and speed give it (the last step of playerProcess), and the
    // picture and height that sequence put on it (fakePlayerProcess).
    int nBodySeq;
    int nBodyTile;
    int nBodyYrepeat;
};

VIEW gPrevView[kMaxPlayers];
VIEWPOS gViewPos;
int gViewIndex;

struct INTERPOLATE {
    void *pointer;
    int value;
    int value2;
    INTERPOLATE_TYPE type;
};

int gViewMode = 3;
int gViewSize = 2;

bool gPrediction = true;

VIEW predict, predictOld;

// The count of predicted ticks, the record of where each put the player and the
// check are the ones every game shares (glue/nnbpredict.h).
nnb_predict_t gBloodPredict;
static nnb_drawfraction_t cameraFraction;
static nnb_drawgap_t cameraGap;
static nnb_poseaim_t poseAim;
static nnb_drawaim_t cameraAim;
static nnb_liveaim_t liveCameraAim;

void viewRecordAimInput(fix16_t beforeYaw, fix16_t beforeLook, fix16_t yaw, fix16_t look, fix16_t mouseYaw)
{
    NNB_PredictAimInput(liveCameraAim, beforeYaw, yaw, beforeLook, look);
    liveCameraAim.mouse.add(mouseYaw);
}
static nnb_predictease_t gBloodPredictEase;   // NNBuild: a correction of the predicted view, fading out

int gInterpolate;
int nInterpolations;
int nInterpolationsPanning;
char gInterpolateSprite[bitmap_size(kMaxSprites)];
char gInterpolateWall[bitmap_size(kMaxWalls)];
char gInterpolateSector[bitmap_size(kMaxSectors)];
char gInterpolatePanningWall[bitmap_size(kMaxWalls)];
char gInterpolatePanningCeiling[bitmap_size(kMaxSectors)];
char gInterpolatePanningFloor[bitmap_size(kMaxSectors)];

#define kMaxInterpolationsPanning (1024) // dedicate number of interpolations to texture panning
#define kMaxInterpolationsVanilla 4096
#define kMaxInterpolations (16384+kMaxInterpolationsPanning)

INTERPOLATE gInterpolation[kMaxInterpolations];

int gViewXCenter, gViewYCenter;
int gViewX0, gViewY0, gViewX1, gViewY1;
int gViewX0S, gViewY0S, gViewX1S, gViewY1S;
int xscale, xscalecorrect, yscale, xstep, ystep;
int xscalehud = 0, xscalestats = 0, yscalestats = 0, xscalepowerups = 0, xscalectfhud = 0;

int gScreenTilt;

CGameMessageMgr gGameMessageMgr;

bool bLoadScreenCrcMatch = false;

void RotateYZ(int *pX, int *pY, int *pZ, int ang)
{
    UNREFERENCED_PARAMETER(pX);
    int oY, oZ, angSin, angCos;
    oY = *pY;
    oZ = *pZ;
    angSin = Sin(ang);
    angCos = Cos(ang);
    *pY = dmulscale30r(oY,angCos,oZ,-angSin);
    *pZ = dmulscale30r(oY,angSin,oZ,angCos);
}

void RotateXZ(int *pX, int *pY, int *pZ, int ang)
{
    UNREFERENCED_PARAMETER(pY);
    int oX, oZ, angSin, angCos;
    oX = *pX;
    oZ = *pZ;
    angSin = Sin(ang);
    angCos = Cos(ang);
    *pX = dmulscale30r(oX,angCos,oZ,-angSin);
    *pZ = dmulscale30r(oX,angSin,oZ,angCos);
}

void RotateXY(int *pX, int *pY, int *pZ, int ang)
{
    UNREFERENCED_PARAMETER(pZ);
    int oX, oY, angSin, angCos;
    oX = *pX;
    oY = *pY;
    angSin = Sin(ang);
    angCos = Cos(ang);
    *pX = dmulscale30r(oX,angCos,oY,-angSin);
    *pY = dmulscale30r(oX,angSin,oY,angCos);
}

FONT gFont[kFontNum];

void FontSet(int id, int tile, int space)
{
    if (id < 0 || id >= kFontNum || tile < 0 || tile >= kMaxTiles)
        return;

    FONT* pFont = &gFont[id];
    int yoff = 0;

    DICTNODE* hQFont = gSysRes.Lookup(id, "QFN");
    if (hQFont)
    {
        QFONT *pQFont = (QFONT*)gSysRes.Load(hQFont);
        for (int i = 32; i < 128; i++)
        {
            QFONTCHAR* pChar = &pQFont->at20[i];
            yoff = min(yoff, pQFont->atf + pChar->oy);
        }
        for (int i = 32; i < 128; i++)
        {
            int const nTile = tile + i - 32;
            if (waloff[nTile])
                continue;
            QFONTCHAR *pChar = &pQFont->at20[i];
            int const width = max(pChar->w, pChar->ox);
            int const height = max(pQFont->atf+pChar->oy+pChar->h-yoff, 1);
            char *tilePtr = (char*)tileCreate(nTile, width, height);
            if (!tilePtr)
                continue;
            Bmemset(tilePtr, 255, width * height);
            for (int x = 0; x < pChar->w; x++)
            {
                for (int y = 0; y < pChar->h; y++)
                {
                    int const dx = x;
                    int const dy = y + pQFont->atf + pChar->oy-yoff;
                    if (dx >= 0 && dx < width && dy >= 0 && dy < height)
                        tilePtr[dx*height + dy] = pQFont->at820[pChar->offset + x * pChar->h + y];
                }
            }
        }

        pFont->tile = tile;
        pFont->xSize = pQFont->at12;
        pFont->ySize = pQFont->at13;
        pFont->space = pQFont->at11;
        pFont->yoff = yoff;

        return;
    }
    int xSize = 0;
    int ySize = 0;
    pFont->tile = tile;
    for (int i = 0; i < 96; i++)
    {
        if (tilesiz[tile+i].x > xSize)
            xSize = tilesiz[tile+i].x;
        if (tilesiz[tile+i].y > ySize)
            ySize = tilesiz[tile+i].y;
    }
    pFont->xSize = xSize;
    pFont->ySize = ySize;
    pFont->space = space;
    pFont->yoff = yoff;
}

void viewGetFontInfo(int id, const char *unk1, int *pXSize, int *pYSize)
{
    if (id < 0 || id >= kFontNum)
        return;
    FONT *pFont = &gFont[id];
    if (!unk1)
    {
        if (pXSize)
            *pXSize = pFont->xSize;
        if (pYSize)
            *pYSize = pFont->ySize;
    }
    else
    {
        int width = -pFont->space;
        for (const char *pBuf = unk1; *pBuf != 0; pBuf++)
        {
            int tile = ((*pBuf-32)&127)+pFont->tile;
            if (tilesiz[tile].x != 0 && tilesiz[tile].y != 0)
                width += tilesiz[tile].x+pFont->space;
        }
        if (pXSize)
            *pXSize = width;
        if (pYSize)
            *pYSize = pFont->ySize;
    }
}

void viewToggle(int viewMode)
{
    if (viewMode == 3)
        gViewMode = 4;
    else
    {
        gViewMode = 3;
        viewResizeView(gViewSize);
    }
}

// A host tick can replace prediction between two local input ticks.
// The live view has already turned by gInput, which is not yet in the
// prediction ring. Keep that same unsent part on each new base pose.
static void viewUsePredictedAim()
{
    if (numplayers == 1)
        return;
    gViewAngle = predict.at30;
    gViewLook = predict.at20;
    if (netAsync() && myconnectindex != connecthead && !VanillaMode())
    {
        gViewAngle = (int32_t)(((uint32_t)gViewAngle + (uint32_t)gInput.q16turn) & 0x7ffffff);
        gViewLook = fix16_clamp(gViewLook + 8 * gInput.q16mlook, F16(-347), F16(289));
    }
}

void viewInitializePrediction(void)
{
    if (!gMe || !gMe->pSprite)
        return;

    poseAim = {};
    netCaptureAim(poseAim, gBloodPredict.cursor);
    predict.at30 = gMe->q16ang;
    predict.at20 = gMe->q16look;
    predict.at24 = gMe->q16horiz;
    predict.at28 = gMe->q16slopehoriz;
    predict.at2c = gMe->slope;
    predict.at6f = gMe->cantJump;
    predict.at70 = gMe->isRunning;
    predict.at72 = gMe->isUnderwater;
    predict.at71 = gMe->input.buttonFlags.jump;
    predict.at50 = gMe->pSprite->x;
    predict.at54 = gMe->pSprite->y;
    predict.at58 = gMe->pSprite->z;
    predict.at68 = gMe->pSprite->sectnum;
    predict.at73 = gMe->pSprite->flags;
    predict.at5c = xvel[gMe->pSprite->index];
    predict.at60 = yvel[gMe->pSprite->index];
    predict.at64 = zvel[gMe->pSprite->index];
    predict.at6a = gMe->pXSprite->height;
    predict.at48 = gMe->posture;
    predict.at4c = gMe->spin;
    predict.at6e = gMe->input.keyFlags.lookCenter;
    memcpy(&predict.at75,&gSpriteHit[gMe->pSprite->extra],sizeof(SPRITEHIT));
    predict.at0 = gMe->bobPhase;
    predict.at4 = gMe->bobAmp;
    predict.at8 = gMe->bobHeight;
    predict.atc = gMe->bobWidth;
    predict.at10 = gMe->swayPhase;
    predict.at14 = gMe->swayAmp;
    predict.at18 = gMe->swayHeight;
    predict.at1c = gMe->swayWidth;
    predict.at34 = gMe->zWeapon-gMe->zView-(12<<8);
    predict.at38 = gMe->zView;
    predict.at3c = gMe->zViewVel;
    predict.at40 = gMe->zWeapon;
    predict.at44 = gMe->zWeaponVel;
    // The local movement pass does not tick sectors. Enter its stationary
    // floor frame once, including the eye and weapon springs. Integrating a
    // lift's velocity against a fixed floor makes the prediction jump free
    // on ascent and pushes the eye down with every input on descent.
    if (numplayers > 1 && predict.at6a == 0 && (predict.at75.florhit & 0xc000) == 0x4000
        && (unsigned)predict.at68 < (unsigned)numsectors && predict.at64 == velFloor[predict.at68])
    {
        predict.at3c -= predict.at64;
        predict.at44 -= predict.at64;
        predict.at64 = 0;
    }
    predict.nBodySeq = seqGetID(3, gMe->pSprite->extra);
    predict.nBodyTile = gMe->pSprite->picnum;
    predict.nBodyYrepeat = gMe->pSprite->yrepeat;
    predictOld = predict;
    viewUsePredictedAim();
}

// One tick of prediction: tick <nTick> of this player's input on the copy (predict).
static void viewPredictTick(int32_t nTick, nnb_predictat_t *pAt)
{
    // Predict collisions against nearby moving players at the input tick.
    // Leaving their colliders at the last host tick makes the local player
    // repeatedly hit the old body, then jump forward when the push arrives.
    struct Body { spritetype *sprite; int x, y; };
    Body bodies[kMaxPlayers];
    int count = 0;
    int const lead = ClipRange(nTick - gNetFifoTail + 1, 0, 3);
    if (lead && gNetMode == NETWORK_CLIENT)
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            auto *body = gPlayer[p].pSprite;
            if (p == myconnectindex || !body || !(body->cstat & 1) || body->sectnum != predict.at68 ||
                klabs(body->x - predict.at50) > 1024 || klabs(body->y - predict.at54) > 1024)
                continue;
            int const id = gPlayer[p].nSprite;
            if (!gViewInterpolate || !TestBitString(gInterpolateSprite, id) || (body->flags & 512))
                continue;
            auto const &old = gPrevSpriteLoc[id];
            int dx = NNB_ContactStep(xvel[id] >> 12, (int64_t)body->x - old.x, lead);
            int dy = NNB_ContactStep(yvel[id] >> 12, (int64_t)body->y - old.y, lead);
            int const separation = ((body->clipdist + gMe->pSprite->clipdist) << 2) + 1;
            NNB_LimitContact(body->x - predict.at50, body->y - predict.at54, separation, dx, dy);
            if (!(dx | dy)) continue;
            int x = body->x, y = body->y, z = body->z, sect = body->sectnum;
            ClipMove(&x, &y, &z, &sect, dx, dy, body->clipdist << 2, 0, 0, CLIPMASK0 & 65535);
            // A slide along a sloped wall can change both components.
            // Keep the original body if it would end up inside the player.
            if (sect != body->sectnum ||
                (klabs(x - predict.at50) < separation && klabs(y - predict.at54) < separation))
                continue;
            bodies[count++] = {body, body->x, body->y};
            body->x = x;
            body->y = y;
        }
    GINPUT *pInput = &gFifoInput[nTick&255][myconnectindex];
    int const walkAngle = fix16_to_int(netWalkHeading(nTick, predict.at30));
    if (gNetMode == NETWORK_CLIENT && viewtrace_file())
    {
        // Blood sends movement in player coordinates. Trace the direction
        // selected by the predicted player at the start of this tick.
        int const x = Cos(walkAngle), y = Sin(walkAngle);
        viewtrace_move(nTick, dmulscale30(pInput->forward, x, pInput->strafe, y),
                       dmulscale30(pInput->forward, y, -pInput->strafe, x));
    }
    predictOld = predict;
    short bakCstat = gMe->pSprite->cstat;
    gMe->pSprite->cstat = 0;
    // NNBuild: the body measured with the picture the prediction has on it
    // (its top and bottom: GetSpriteExtents), not the match's, for the tick.
    short const bakPicnum = gMe->pSprite->picnum;
    uint8_t const bakYrepeat = gMe->pSprite->yrepeat;
    gMe->pSprite->picnum = predict.nBodyTile;
    gMe->pSprite->yrepeat = predict.nBodyYrepeat;
    fakePlayerProcess(gMe, pInput, walkAngle);
    gMe->pSprite->picnum = predict.nBodyTile;
    gMe->pSprite->yrepeat = predict.nBodyYrepeat;
    fakeActProcessSprites();
    while (count > 0)
    {
        auto &body = bodies[--count];
        body.sprite->x = body.x;
        body.sprite->y = body.y;
    }
    gMe->pSprite->cstat = bakCstat;
    gMe->pSprite->picnum = bakPicnum;
    gMe->pSprite->yrepeat = bakYrepeat;
    WeaponAheadPlace(nTick, { predictOld.at50, predictOld.at54, predictOld.at58 }, predictOld.at68, fix16_to_int(predict.at30), predict.at2c,
                     predict.at20, predictOld.at40, predictOld.at72);
    pAt->x = predict.at50;
    pAt->y = predict.at54;
    pAt->z = predict.at58;
    pAt->ang = predict.at30;
    pAt->horiz = predict.at24;
    viewUsePredictedAim();
}

// NNBuild: where this player's own view is drawn from when the tick has got
// <nFrac> of its way (65536: all of it), as viewDrawScreen works it out: the
// predicted place in a network game, else the player's. For a testing aid
// that aims as somebody at the screen would (controls.cpp).
void viewDrawnFrom(int nFrac, int *pX, int *pY)
{
    if (numplayers > 1 && gPrediction && gViewInterpolate)
    {
        *pX = interpolate(predictOld.at50, predict.at50, nFrac);
        *pY = interpolate(predictOld.at54, predict.at54, nFrac);
    }
    else
    {
        *pX = gMe->pSprite->x;
        *pY = gMe->pSprite->y;
    }
}

// Predicts this player's ticks as far as its own input goes.
void viewUpdatePrediction(void)
{
    if (!gMe->pSprite)
        return;
    // Capture the input interval before moving. A replay can contain a
    // late turn already included in the live heading of an earlier row.
    int const end = gNetFifoHead[myconnectindex];
    netCaptureAim(poseAim, max(gBloodPredict.cursor, end), gBloodPredict.cursor);
    NNB_PredictAdvance(&gBloodPredict, end, viewPredictTick);
    WeaponRunAhead();
}

void viewResetPrediction(void)
{
    NNB_PredictEaseStop(&gBloodPredictEase);
    WeaponAheadReset();
    NNB_ZpReset();
    cameraFraction = {};
    cameraGap = {};
    cameraAim = {};
    poseAim = {};
    liveCameraAim = {};
    NNB_PredictReset(&gBloodPredict, 0);
}

// NNBuild: the game was put back to tick <nTick> with the host's state (state
// sync, network.cpp): the copy starts again from the game's player, and this
// player's ticks from there on are predicted again.
void viewRestartPrediction(int nTick)
{
    NNB_PredictEaseStop(&gBloodPredictEase);
    WeaponAheadReset();
    NNB_PredictReset(&gBloodPredict, nTick);
    viewInitializePrediction();
    predictOld = predict;
}

void sub_158B4(PLAYER *pPlayer)
{
    predict.at38 = predict.at58 - pPlayer->pPosture[pPlayer->lifeMode][predict.at48].eyeAboveZ;
    predict.at40 = predict.at58 - pPlayer->pPosture[pPlayer->lifeMode][predict.at48].weaponAboveZ;
}

void fakeProcessInput(PLAYER *pPlayer, GINPUT *pInput, int walkAngle)
{
    POSTURE *pPosture = &pPlayer->pPosture[pPlayer->lifeMode][predict.at48];

    if (numplayers > 1 && gPrediction)
    {
        gViewAngleAdjust = 0.f;
        gViewLookRecenter = false;
        gViewLookAdjust = 0.f;
    }

    predict.at70 = (gProfile[pPlayer->nPlayer].nWeaponHBobbing == 2) || VanillaMode() ? pInput->syncFlags.run : 0; // v1.0x weapon swaying (vanilla 1.21 multiplayer hardcoded this)
    predict.at71 = pInput->buttonFlags.jump;
    if (predict.at48 == 1 || gFlyMode)
    {
        int x = Cos(walkAngle);
        int y = Sin(walkAngle);
        if (pInput->forward)
        {
            int forward = pInput->forward;
            if (forward > 0)
                forward = mulscale8(pPosture->frontAccel, forward);
            else
                forward = mulscale8(pPosture->backAccel, forward);
            predict.at5c += mulscale30(forward, x);
            predict.at60 += mulscale30(forward, y);
        }
        if (pInput->strafe)
        {
            int strafe = pInput->strafe;
            strafe = mulscale8(pPosture->sideAccel, strafe);
            predict.at5c += mulscale30(strafe, y);
            predict.at60 -= mulscale30(strafe, x);
        }
    }
    else if (predict.at6a < 0x100)
    {
        int speed = 0x10000;
        if (predict.at6a > 0)
            speed -= divscale16(predict.at6a, 0x100);
        int x = Cos(walkAngle);
        int y = Sin(walkAngle);
        if (pInput->forward)
        {
            int forward = pInput->forward;
            if (forward > 0)
                forward = mulscale8(pPosture->frontAccel, forward);
            else
                forward = mulscale8(pPosture->backAccel, forward);
            if (predict.at6a)
                forward = mulscale16(forward, speed);
            predict.at5c += mulscale30(forward, x);
            predict.at60 += mulscale30(forward, y);
        }
        if (pInput->strafe)
        {
            int strafe = pInput->strafe;
            strafe = mulscale8(pPosture->sideAccel, strafe);
            if (predict.at6a)
                strafe = mulscale16(strafe, speed);
            predict.at5c += mulscale30(strafe, y);
            predict.at60 -= mulscale30(strafe, x);
        }
    }
    if (pInput->q16turn)
    {
        if (VanillaMode())
            predict.at30 = ((predict.at30&0x7ff0000)+(pInput->q16turn&0x7ff0000))&0x7ffffff;
        else
            predict.at30 = ((uint32_t)predict.at30 + (uint32_t)pInput->q16turn) & 0x7ffffff;
    }
    if (pInput->keyFlags.spin180)
        if (!predict.at4c)
            predict.at4c = -kAng180;
    if (predict.at4c < 0)
    {
        const int speed = (predict.at48 == 1) ? 64 : 128;
        predict.at4c = min(predict.at4c+speed, 0);
        predict.at30 += fix16_from_int(speed);
        if (numplayers > 1 && gPrediction)
            gViewAngleAdjust += float(ClipHigh(-predict.at4c, speed)); // don't overturn when nearing end of spin
    }

    if (!predict.at71)
        predict.at6f = 0;

    switch (predict.at48)
    {
    case 1:
        if (predict.at71)
            predict.at64 -= pPosture->normalJumpZ;//0x5b05;
        if (pInput->buttonFlags.crouch)
            predict.at64 += pPosture->normalJumpZ;//0x5b05;
        break;
    case 2:
        if (!pInput->buttonFlags.crouch)
            predict.at48 = 0;
        break;
    default:
        if (gFlyMode)
            break;
        if (!predict.at6f && predict.at71 && predict.at6a == 0) {
            if (packItemActive(pPlayer, kPackJumpBoots)) predict.at64 = pPosture->pwupJumpZ;//-0x175555;
            else predict.at64 = pPosture->normalJumpZ;//-0xbaaaa;
            predict.at6f = 1;
        }
        if (pInput->buttonFlags.crouch)
            predict.at48 = 2;
        break;
    }
#if 0
    if (predict.at6e && !pInput->buttonFlags.lookUp && !pInput->buttonFlags.lookDown)
    {
        if (predict.at20 < 0)
            predict.at20 = fix16_min(predict.at20+F16(4), F16(0));
        if (predict.at20 > 0)
            predict.at20 = fix16_max(predict.at20-F16(4), F16(0));
        if (predict.at20 == 0)
            predict.at6e = 0;
    }
    else
    {
        if (pInput->buttonFlags.lookUp)
            predict.at20 = fix16_min(predict.at20+F16(4), F16(60));
        if (pInput->buttonFlags.lookDown)
            predict.at20 = fix16_max(predict.at20-F16(4), F16(-60));
    }
    predict.at20 = fix16_clamp(predict.at20+pInput->q16mlook, F16(-60), F16(60));

    if (predict.at20 > 0)
        predict.at24 = mulscale30(F16(120), Sin(fix16_to_int(predict.at20<<3)));
    else if (predict.at20 < 0)
        predict.at24 = mulscale30(F16(180), Sin(fix16_to_int(predict.at20<<3)));
    else
        predict.at24 = 0;
#endif
    CONSTEXPR int upAngle = 289;
    CONSTEXPR int downAngle = -347;
    CONSTEXPR double lookStepUp = 4.0*upAngle/60.0;
    CONSTEXPR double lookStepDown = -4.0*downAngle/60.0;
    if (predict.at6e && !pInput->buttonFlags.lookUp && !pInput->buttonFlags.lookDown)
    {
        if (predict.at20 < 0)
            predict.at20 = fix16_min(predict.at20+F16(lookStepDown), F16(0));
        if (predict.at20 > 0)
            predict.at20 = fix16_max(predict.at20-F16(lookStepUp), F16(0));
        if (predict.at20 == 0)
            predict.at6e = 0;
    }
    else
    {
        if (pInput->buttonFlags.lookUp)
            predict.at20 = fix16_min(predict.at20+F16(lookStepUp), F16(upAngle));
        if (pInput->buttonFlags.lookDown)
            predict.at20 = fix16_max(predict.at20-F16(lookStepDown), F16(downAngle));
    }
    if (numplayers > 1 && gPrediction)
    {
        if (pInput->buttonFlags.lookUp)
        {
            gViewLookAdjust += float(lookStepUp);
        }
        if (pInput->buttonFlags.lookDown)
        {
            gViewLookAdjust -= float(lookStepDown);
        }
        gViewLookRecenter = predict.at6e && !pInput->buttonFlags.lookUp && !pInput->buttonFlags.lookDown;
    }
    predict.at20 = fix16_clamp(predict.at20+(pInput->q16mlook<<3), F16(downAngle), F16(upAngle));
    predict.at24 = fix16_from_float(100.f*tanf(fix16_to_float(predict.at20)*fPI/1024.f));

    int nSector = predict.at68;
    int florhit = predict.at75.florhit & 0xc000;
    char va;
    if (predict.at6a < 16 && (florhit == 0x4000 || florhit == 0))
        va = 1;
    else
        va = 0;
    if (va && (sector[nSector].floorstat&2) != 0)
    {
        int z1 = getflorzofslope(nSector, predict.at50, predict.at54);
        int x2 = predict.at50+mulscale30(64, Cos(fix16_to_int(predict.at30)));
        int y2 = predict.at54+mulscale30(64, Sin(fix16_to_int(predict.at30)));
        short nSector2 = nSector;
        updatesector(x2, y2, &nSector2);
        if (nSector2 == nSector)
        {
            int z2 = getflorzofslope(nSector2, x2, y2);
            predict.at28 = interpolate(predict.at28, fix16_from_int(z1-z2)>>3, 0x4000, 1);
        }
    }
    else
    {
        predict.at28 = interpolate(predict.at28, 0, 0x4000, 1);
        if (klabs(predict.at28) < 4)
            predict.at28 = 0;
    }
    predict.at2c = (-fix16_to_int(predict.at24))<<7;
}

void fakePlayerProcess(PLAYER *pPlayer, GINPUT *pInput, int walkAngle)
{
    spritetype *pSprite = pPlayer->pSprite;
    XSPRITE *pXSprite = pPlayer->pXSprite;
    POSTURE* pPosture = &pPlayer->pPosture[pPlayer->lifeMode][predict.at48];

    int top, bottom;
    GetSpriteExtents(pSprite, &top, &bottom);

    top += predict.at58-pSprite->z;
    bottom += predict.at58-pSprite->z;

    int dzb = (bottom-predict.at58)/4;
    int dzt = (predict.at58-top)/4;

    int dw = pSprite->clipdist<<2;
    short nSector = predict.at68;
    if (!gNoClip)
    {
        pushmove_old((int32_t*)&predict.at50, (int32_t*)&predict.at54, (int32_t*)&predict.at58, &predict.at68, dw, dzt, dzb, CLIPMASK0);
        if (predict.at68 == -1)
            predict.at68 = nSector;
    }
    fakeProcessInput(pPlayer, pInput, walkAngle);

    int nSpeed = approxDist(predict.at5c, predict.at60);

    predict.at3c = interpolate(predict.at3c, predict.at64, 0x7000, 1);
    int dz = predict.at58-pPosture->eyeAboveZ-predict.at38;
    if (dz > 0)
        predict.at3c += mulscale16(dz<<8, 0xa000);
    else
        predict.at3c += mulscale16(dz<<8, 0x1800);
    predict.at38 += predict.at3c>>8;

    predict.at44 = interpolate(predict.at44, predict.at64, 0x5000, 1);
    dz = predict.at58-pPosture->weaponAboveZ-predict.at40;
    if (dz > 0)
        predict.at44 += mulscale16(dz<<8, 0x8000);
    else
        predict.at44 += mulscale16(dz<<8, 0xc00);
    predict.at40 += predict.at44>>8;

    predict.at34 = predict.at40 - predict.at38 - (12<<8);

    predict.at0 = ClipLow(predict.at0-kTicsPerFrame, 0);

    nSpeed >>= 16;
    if (predict.at48 == 1)
    {
        predict.at4 = (predict.at4+17)&2047;
        predict.at14 = (predict.at14+17)&2047;
        predict.at8 = mulscale30(10*pPosture->bobV,Sin(predict.at4*2));
        predict.atc = mulscale30(predict.at0*pPosture->bobH,Sin(predict.at4-256));
        predict.at18 = mulscale30(predict.at0*pPosture->swayV,Sin(predict.at14*2));
        predict.at1c = mulscale30(predict.at0*pPosture->swayH,Sin(predict.at14-0x155));
    }
    else
    {
        if (pXSprite->height < 256)
        {
            predict.at4 = (predict.at4+(pPosture->pace[predict.at70]*4))&2047;
            predict.at14 = (predict.at14+(pPosture->pace[predict.at70]*4)/2)&2047;
            const int clampPhase = predict.at70 ? 60 : 30;
            if (predict.at0 < clampPhase)
                predict.at0 = ClipHigh(predict.at0 + nSpeed, clampPhase);
        }
        predict.at8 = mulscale30(predict.at0*pPosture->bobV,Sin(predict.at4*2));
        predict.atc = mulscale30(predict.at0*pPosture->bobH,Sin(predict.at4-256));
        predict.at18 = mulscale30(predict.at0*pPosture->swayV,Sin(predict.at14*2));
        predict.at1c = mulscale30(predict.at0*pPosture->swayH,Sin(predict.at14-0x155));
    }
    if (!pXSprite->health)
        return;
    predict.at72 = 0;
    if (predict.at48 == 1)
    {
        predict.at72 = 1;
        int nSector = predict.at68;
        int nLink = gLowerLink[nSector];
        if (nLink > 0 && (sprite[nLink].type == kMarkerLowGoo || sprite[nLink].type == kMarkerLowWater))
        {
            if (getceilzofslope(nSector, predict.at50, predict.at54) > predict.at38)
                predict.at72 = 0;
        }
    }
    // NNBuild: the sequence the match gives the body for this posture and
    // speed (the last step of playerProcess), whose first picture it shows at
    // once (seqSpawn, UpdateSprite). A crouching body's picture stands lower
    // than a standing one's: the match lets the body fall to the floor (a
    // picture of another height sets kPhysFalling), 21 pixels in a sixth of a
    // second, and the eye with it. The prediction kept the standing picture
    // until the match's tick came, then took the fall from it at once: the
    // view jumped by half of it at every crouch and every stand.
    int const nType = kDudePlayer1 - kDudeBase;
    int const nSeq = dudeInfo[nType].seqStartID
                   + (predict.at48 == kPostureSwim ? 9 : predict.at48 == kPostureCrouch ? 10 : nSpeed ? 8 : 0);
    if (nSeq != predict.nBodySeq)
    {
        int nTile, nYrepeat;
        if (seqFirstFrame(nSeq, &nTile, &nYrepeat) && (unsigned)nTile < MAXTILES)
        {
            int const nScale = xsprite[pSprite->extra].scale;
            if (nYrepeat && nScale)
                nYrepeat = ClipRange(mulscale8(nYrepeat, nScale), 0, 255);
            if ((predict.at73 & kPhysGravity)
                && (tilesiz[predict.nBodyTile].y != tilesiz[nTile].y || picanm[predict.nBodyTile].yofs != picanm[nTile].yofs
                    || (nYrepeat && nYrepeat != predict.nBodyYrepeat)))
                predict.at73 |= kPhysFalling;
            predict.nBodyTile = nTile;
            if (nYrepeat)
                predict.nBodyYrepeat = nYrepeat;
        }
        predict.nBodySeq = nSeq;
    }
}

// CheckLink(spritetype *) (warp.cpp) for the prediction's copy of the player:
// the copy's place and sector only (the sprite is the player's own, put back
// whole after the predicted move: no sector list, sound or blend is touched).
static int fakeCheckLink(spritetype *pSprite)
{
    int const nSector = pSprite->sectnum;
    if ((unsigned)nSector >= (unsigned)numsectors)
        return 0;
    int const nUpper = gUpperLink[nSector], nLower = gLowerLink[nSector];
    if (nUpper >= 0)
    {
        spritetype const *pUpper = &sprite[nUpper];
        int const z = pUpper->type == kMarkerUpLink ? pUpper->z : getflorzofslope(nSector, pSprite->x, pSprite->y);
        if (z <= pSprite->z && (unsigned)pUpper->owner < kMaxSprites && (unsigned)sprite[pUpper->owner].sectnum < (unsigned)numsectors)
        {
            spritetype const *pOther = &sprite[pUpper->owner];
            pSprite->sectnum = pOther->sectnum;
            pSprite->x += pOther->x - pUpper->x;
            pSprite->y += pOther->y - pUpper->y;
            int const z2 = pOther->type == kMarkerLowLink ? pOther->z : getceilzofslope(pSprite->sectnum, pSprite->x, pSprite->y);
            pSprite->z += z2 - z;
            return pUpper->type;
        }
    }
    if (nLower >= 0)
    {
        spritetype const *pLower = &sprite[nLower];
        int const z = pLower->type == kMarkerLowLink ? pLower->z : getceilzofslope(nSector, pSprite->x, pSprite->y);
        if (z >= pSprite->z && (unsigned)pLower->owner < kMaxSprites && (unsigned)sprite[pLower->owner].sectnum < (unsigned)numsectors)
        {
            spritetype const *pOther = &sprite[pLower->owner];
            pSprite->sectnum = pOther->sectnum;
            pSprite->x += pOther->x - pLower->x;
            pSprite->y += pOther->y - pLower->y;
            int const z2 = pOther->type == kMarkerUpLink ? pOther->z : getflorzofslope(pSprite->sectnum, pSprite->x, pSprite->y);
            pSprite->z += z2 - z;
            return pLower->type;
        }
    }
    return 0;
}

void fakeMoveDude(spritetype *pSprite)
{
    PLAYER *pPlayer = NULL;
    int bottom, top;
    if (IsPlayerSprite(pSprite))
        pPlayer = &gPlayer[playerSlotFromType(pSprite->type)];
    dassert(pSprite->type >= kDudeBase && pSprite->type < kDudeMax);
    GetSpriteExtents(pSprite, &top, &bottom);
    top += predict.at58 - pSprite->z;
    bottom += predict.at58 - pSprite->z;
    int bz = (bottom-predict.at58)/4;
    int tz = (predict.at58-top)/4;
    int wd = pSprite->clipdist*4;
    int nSector = predict.at68;
    dassert(nSector >= 0 && nSector < kMaxSectors);
    if (predict.at5c || predict.at60)
    {
        int vx = predict.at5c;
        int vy = predict.at60;
        if (gGameOptions.nEnemySpeed && !pPlayer) // if enemy speed modifier is enabled
        {
            vx = mulscale16(vx, (fix16_from_int(gGameOptions.nEnemySpeed)>>1) + fix16_from_int(1));
            vy = mulscale16(vy, (fix16_from_int(gGameOptions.nEnemySpeed)>>1) + fix16_from_int(1));
        }
        else if (pPlayer && gGameOptions.nPlayerSpeed && !VanillaMode())
        {
            vx = mulscale16(vx, (fix16_from_int(gGameOptions.nPlayerSpeed)>>2) + fix16_from_int(1));
            vy = mulscale16(vy, (fix16_from_int(gGameOptions.nPlayerSpeed)>>2) + fix16_from_int(1));
        }
        vx >>= 12;
        vy >>= 12;
        if (pPlayer && gNoClip)
        {
            predict.at50 += vx;
            predict.at54 += vy;
            if (!FindSector(predict.at50, predict.at54, &nSector))
                nSector = predict.at68;
        }
        else
        {
            short bakCstat = pSprite->cstat;
            pSprite->cstat &= ~257;
            predict.at75.hit = ClipMove(&predict.at50, &predict.at54, &predict.at58, &nSector, vx, vy, wd, tz, bz, CLIPMASK0);
            if (nSector == -1)
                nSector = predict.at68;
                    
            if (sector[nSector].type >= kSectorPath && sector[nSector].type <= kSectorRotate)
            {
                short nSector2 = nSector;
                pushmove_old((int32_t*)&predict.at50, (int32_t*)&predict.at54, (int32_t*)&predict.at58, &nSector2, wd, tz, bz, CLIPMASK0);
                if (nSector2 != -1)
                    nSector = nSector2;
            }

            dassert(nSector >= 0);

            pSprite->cstat = bakCstat;
        }
        switch (predict.at75.hit&0xc000)
        {
        case 0x8000:
        {
            int nHitWall = predict.at75.hit&0x3fff;
            walltype *pHitWall = &wall[nHitWall];
            if (pHitWall->nextsector != -1)
            {
                sectortype *pHitSector = &sector[pHitWall->nextsector];
                if (top < pHitSector->ceilingz || bottom > pHitSector->floorz)
                {
                    // ???
                }
            }
            actWallBounceVector(&predict.at5c, &predict.at60, nHitWall, 0);
            break;
        }
        }
    }
    if (predict.at68 != nSector)
    {
        dassert(nSector >= 0 && nSector < kMaxSectors);
        predict.at68 = nSector;
    }
    char bUnderwater = 0;
    char bDepth = 0;
    int nXSector = sector[nSector].extra;
    if (nXSector > 0)
    {
        XSECTOR *pXSector = &xsector[nXSector];
        if (pXSector->Underwater)
            bUnderwater = 1;
        if (pXSector->Depth)
            bDepth = 1;
    }
    int nUpperLink = gUpperLink[nSector];
    int nLowerLink = gLowerLink[nSector];
    if (nUpperLink >= 0 && (sprite[nUpperLink].type == kMarkerUpWater || sprite[nUpperLink].type == kMarkerUpGoo))
        bDepth = 1;
    if (nLowerLink >= 0 && (sprite[nLowerLink].type == kMarkerLowWater || sprite[nLowerLink].type == kMarkerLowGoo))
        bDepth = 1;
    if (pPlayer)
        wd += 16;

    if (predict.at64)
        predict.at58 += predict.at64 >> 8;

    spritetype pSpriteBak = *pSprite;
    spritetype *pTempSprite = pSprite;
    pTempSprite->x = predict.at50;
    pTempSprite->y = predict.at54;
    pTempSprite->z = predict.at58;
    pTempSprite->sectnum = predict.at68;
    int ceilZ, ceilHit, floorZ, floorHit;
    GetZRange(pTempSprite, &ceilZ, &ceilHit, &floorZ, &floorHit, wd, CLIPMASK0);
    GetSpriteExtents(pTempSprite, &top, &bottom);
    if (predict.at73 & 2)
    {
        int vc = 58254;
        if (bDepth)
        {
            if (bUnderwater)
            {
                int cz = getceilzofslope(nSector, predict.at50, predict.at54);
                if (cz > top)
                    vc += ((bottom-cz)*-80099) / (bottom-top);
                else
                    vc = 0;
            }
            else
            {
                int fz = getflorzofslope(nSector, predict.at50, predict.at54);
                if (fz < bottom)
                    vc += ((bottom-fz)*-80099) / (bottom-top);
            }
        }
        else
        {
            if (bUnderwater)
                vc = 0;
            else if (bottom >= floorZ)
                vc = 0;
        }
        if (vc)
        {
            predict.at58 += ((vc*4)/2)>>8;
            predict.at64 += vc;
        }
    }
    // NNBuild: through a link at once (--zeroping environment): under the
    // water and out of it, down or up a stacked sector. The match's MoveDude
    // crosses one here (CheckLink); the prediction did not, so the view stayed
    // at the surface (the floor of the sector above) until the match took the
    // player through, and then jumped. The same steps on the prediction's copy;
    // what else the crossing does (bubbles, the listener's place) is the match's.
    if (NNB_ZpShown() & NNB_ZPF_ENVIRONMENT)
    {
        pTempSprite->z = predict.at58;
        if (fakeCheckLink(pTempSprite))
        {
            // As the match's playerCorrectInertia and viewCorrectViewOffsets:
            // the eye's and the weapon's heights go with the player (they
            // follow it on a spring: the eye stayed at the surface, then
            // fell 12000 units), and so does the place the picture blends
            // from (the view slid across the map from the link to its other end).
            int const dx = pTempSprite->x - predict.at50, dy = pTempSprite->y - predict.at54, dz = pTempSprite->z - predict.at58;
            predict.at38 += dz;
            predict.at40 += dz;
            predictOld.at50 += dx;
            predictOld.at54 += dy;
            predictOld.at58 += dz;
            predictOld.at38 += dz;
            predictOld.at40 += dz;
            predictOld.at68 = pTempSprite->sectnum;
            predict.at50 = pTempSprite->x;
            predict.at54 = pTempSprite->y;
            predict.at58 = pTempSprite->z;
            predict.at68 = pTempSprite->sectnum;
            GetZRange(pTempSprite, &ceilZ, &ceilHit, &floorZ, &floorHit, wd, CLIPMASK0, PARALLAXCLIP_CEILING|PARALLAXCLIP_FLOOR);
        }
    }
    GetSpriteExtents(pTempSprite, &top, &bottom);
    if (bottom >= floorZ)
    {
        int floorZ2 = floorZ;
        int floorHit2 = floorHit;
        GetZRange(pTempSprite, &ceilZ, &ceilHit, &floorZ, &floorHit, pSprite->clipdist<<2, CLIPMASK0, PARALLAXCLIP_CEILING|PARALLAXCLIP_FLOOR);
        if (bottom <= floorZ && predict.at58-floorZ2 < bz)
        {
            floorZ = floorZ2;
            floorHit = floorHit2;
        }
    }
    if (floorZ <= bottom)
    {
        predict.at75.florhit = floorHit;
        predict.at58 += floorZ-bottom;
        // A landing stays in the prediction's stationary sector frame.
        int var44 = predict.at64;
        if (var44 > 0)
        {
            actFloorBounceVector(&predict.at5c, &predict.at60, &var44, predict.at68, 0);
            predict.at64 = var44;
            if (klabs(predict.at64) < 0x10000)
            {
                predict.at64 = 0;
                predict.at73 &= ~4;
            }
            else
                predict.at73 |= 4;
        }
        else if (predict.at64 == 0)
            predict.at73 &= ~4;
    }
    else
    {
        predict.at75.florhit = 0;
        if (predict.at73 & 2)
            predict.at73 |= 4;
    }
    if (top <= ceilZ)
    {
        predict.at75.ceilhit = ceilHit;
        predict.at58 += ClipLow(ceilZ-top, 0);
        if (predict.at64 <= 0 && (predict.at73&4))
            predict.at64 = mulscale16(-predict.at64, 0x2000);
    }
    else
        predict.at75.ceilhit = 0;

    GetSpriteExtents(pTempSprite, &top, &bottom);
    *pSprite = pSpriteBak;
    predict.at6a = ClipLow(floorZ-bottom, 0)>>8;
    if (predict.at5c || predict.at60)
    {
        if ((floorHit & 0xc000) == 0xc000)
        {
            int nHitSprite = floorHit & 0x3fff;
            if ((sprite[nHitSprite].cstat & 0x30) == 0)
            {
                predict.at5c += mulscale2(4, predict.at50 - sprite[nHitSprite].x);
                predict.at60 += mulscale2(4, predict.at54 - sprite[nHitSprite].y);
                return;
            }
        }
        int nXSector = sector[pSprite->sectnum].extra;
        if (nXSector > 0 && xsector[nXSector].Underwater)
            return;
        if (predict.at6a >= 0x100)
            return;
        int nDrag = gDudeDrag;
        if (predict.at6a > 0)
            nDrag -= scale(gDudeDrag, predict.at6a, 0x100);
        predict.at5c -= mulscale16r(predict.at5c, nDrag);
        predict.at60 -= mulscale16r(predict.at60, nDrag);
        if (approxDist(predict.at5c, predict.at60) < 0x1000)
            predict.at5c = predict.at60 = 0;
    }
}

void fakeActAirDrag(spritetype *pSprite, int num)
{
    UNREFERENCED_PARAMETER(pSprite);
    int xvec = 0;
    int yvec = 0;
    int nSector = predict.at68;
    dassert(nSector >= 0 && nSector < kMaxSectors);
    sectortype *pSector = &sector[nSector];
    int nXSector = pSector->extra;
    if (nXSector > 0)
    {
        dassert(nXSector < kMaxXSectors);
        XSECTOR *pXSector = &xsector[nXSector];
        if (pXSector->windVel && (pXSector->windAlways || pXSector->busy))
        {
            int vel = pXSector->windVel<<12;
            if (!pXSector->windAlways && pXSector->busy)
                vel = mulscale16(vel, pXSector->busy);
            xvec = mulscale30(vel, Cos(pXSector->windAng));
            yvec = mulscale30(vel, Sin(pXSector->windAng));
        }
    }
    predict.at5c += mulscale16(xvec-predict.at5c, num);
    predict.at60 += mulscale16(yvec-predict.at60, num);
    predict.at64 -= mulscale16(predict.at64, num);
}

void fakeActProcessSprites(void)
{
    spritetype *pSprite = gMe->pSprite;
    if (pSprite->statnum == kStatDude)
    {
        int nXSprite = pSprite->extra;
        dassert(nXSprite > 0 && nXSprite < kMaxXSprites);
        int nSector = predict.at68;
        int nXSector = sector[nSector].extra;
        XSECTOR *pXSector = NULL;
        if (nXSector > 0)
        {
            dassert(nXSector > 0 && nXSector < kMaxXSectors);
            dassert(xsector[nXSector].reference == nSector);
            pXSector = &xsector[nXSector];
        }
        if (pXSector)
        {
            int top, bottom;
            GetSpriteExtents(pSprite, &top, &bottom);
            top += predict.at58 - pSprite->z;
            bottom += predict.at58 - pSprite->z;
            if (getflorzofslope(nSector, predict.at50, predict.at54) < bottom)
            {
                int angle = pXSector->panAngle;
                int speed = 0;
                if (pXSector->panAlways || pXSector->state || pXSector->busy)
                {
                    speed = pXSector->panVel << 9;
                    if (!pXSector->panAlways && pXSector->busy)
                        speed = mulscale16(speed, pXSector->busy);
                }
                if (sector[nSector].floorstat&64)
                    angle = (GetWallAngle(sector[nSector].wallptr)+512)&2047;
                predict.at5c += mulscale30(speed,Cos(angle));
                predict.at60 += mulscale30(speed,Sin(angle));
            }
        }
        if (pXSector && pXSector->Underwater)
            fakeActAirDrag(pSprite, 5376);
        else
            fakeActAirDrag(pSprite, 128);

        if ((predict.at73 & 4) != 0 || predict.at5c != 0 || predict.at60 != 0 || predict.at64 != 0 || velFloor[predict.at68] != 0 || velCeil[predict.at68] != 0)
        {
            fakeMoveDude(pSprite);
        }
    }
}

// NNBuild: the view as the prediction has it (glue/nnbpredict.h).
static nnb_predictview_t viewPredictedView(void)
{
    return { gBloodPredict.cursor, { predictOld.at50, predictOld.at54, predictOld.at38 }, { predict.at50, predict.at54, predict.at38 } };
}

void viewCorrectPrediction(void)
{
    if (!gMe->pSprite)
        return;

    if (numplayers == 1)
    {
        gViewLook = gMe->q16look;
        gViewAngle = gMe->q16ang;
        return;
    }
    spritetype *pSprite = gMe->pSprite;
    nnb_predictat_t actual = { pSprite->x, pSprite->y, pSprite->z, gMe->q16ang, gMe->q16horiz };
    // What a new prediction moves of the view is eased, not drawn at once (a
    // walking input that came late to the host moved the player less there,
    // and the view leapt back to it). Where the view was going is taken
    // before the check, which puts the copy's tick back to the game's: taken
    // after, it had that tick and the places of the newest, and no change
    // was ever eased (a slope the copy does not slide down, 80 units a tick).
    nnb_predictview_t const before = viewPredictedView();
    // Outside vanilla mode the copy always starts again from the game.
    if (NNB_PredictCheck(&gBloodPredict, gNetFifoTail, &actual, !VanillaMode()))
    {
        viewInitializePrediction();
        predictOld = gPrevView[myconnectindex];
        viewUpdatePrediction();
        nnb_predictview_t const after = viewPredictedView();
        auto fraction = cameraFraction;
        int const nRatio = NNB_PredictDrawRatio(fraction, after.tick, (int32_t)gNetFifoClock,
            ClipRange(((totalclock-gNetFifoClock)+kTicsPerFrame).toScale16()/kTicsPerFrame, 0, 65536));
        if (NNB_PredictEaseChange(&gBloodPredictEase, timerGetClockSampleMs(), &before, &after, nRatio, 1024, 64<<8,
                                  fraction.sameInput(gNetFifoTail)))
            viewtrace_correction(after.tick);
    }
}

void viewBackupView(int nPlayer)
{
    PLAYER *pPlayer = &gPlayer[nPlayer];
    if (!pPlayer->pSprite || g_nnbAhead)   // NNBuild: (the match run ahead: view.h)
        return;

    VIEW *pView = &gPrevView[nPlayer];
    pView->at30 = pPlayer->q16ang;
    pView->at50 = pPlayer->pSprite->x;
    pView->at54 = pPlayer->pSprite->y;
    if (!VanillaMode())
        pView->at58 = pPlayer->pSprite->z;
    pView->at5c = xvel[pPlayer->pSprite->index];
    pView->at60 = yvel[pPlayer->pSprite->index];
    pView->at38 = pPlayer->zView;
    pView->at34 = pPlayer->zWeapon-pPlayer->zView-0xc00;
    pView->at24 = pPlayer->q16horiz;
    pView->at28 = pPlayer->q16slopehoriz;
    pView->at2c = pPlayer->slope;
    pView->at8 = pPlayer->bobHeight;
    pView->atc = pPlayer->bobWidth;
    pView->at18 = pPlayer->swayHeight;
    pView->at1c = pPlayer->swayWidth;
}

void viewCorrectViewOffsets(int nPlayer, vec3_t const *oldpos)
{
    if (g_nnbAhead)   // NNBuild
        return;
    PLAYER *pPlayer = &gPlayer[nPlayer];
    VIEW *pView = &gPrevView[nPlayer];
    pView->at50 += pPlayer->pSprite->x-oldpos->x;
    pView->at54 += pPlayer->pSprite->y-oldpos->y;
    if (!VanillaMode())
        pView->at58 += pPlayer->pSprite->z-oldpos->z;
    pView->at38 += pPlayer->pSprite->z-oldpos->z;
}

static char bInterpWarnVanilla = 0;

void viewClearInterpolations(void)
{
    if (g_nnbAhead)   // NNBuild
        return;
    nInterpolations = 0;
    nInterpolationsPanning = 0;
    memset(gInterpolateSprite, 0, sizeof(gInterpolateSprite));
    memset(gInterpolateWall, 0, sizeof(gInterpolateWall));
    memset(gInterpolateSector, 0, sizeof(gInterpolateSector));
    memset(gInterpolatePanningWall, 0, sizeof(gInterpolatePanningWall));
    memset(gInterpolatePanningCeiling, 0, sizeof(gInterpolatePanningCeiling));
    memset(gInterpolatePanningFloor, 0, sizeof(gInterpolatePanningFloor));
    bInterpWarnVanilla = 0;
}

void viewAddInterpolation(void *data, INTERPOLATE_TYPE type)
{
    if (g_nnbAhead)   // NNBuild
        return;
    if (nInterpolations == kMaxInterpolations)
    {
        ThrowError("Too many interpolations");
    }
    else if (!bInterpWarnVanilla && (nInterpolations >= kMaxInterpolationsVanilla) && VanillaMode())
    {
        viewSetSystemMessage("Warning: Interpolations over vanilla limit (%d/%d)\n", nInterpolations, kMaxInterpolationsVanilla);
        bInterpWarnVanilla = 1;
    }
    if ((nInterpolationsPanning == kMaxInterpolationsPanning) && (type == INTERPOLATE_TYPE_CHAR_PANNING)) // too many texture panning interpolations, don't add anymore
        return;
    INTERPOLATE *pInterpolate = &gInterpolation[nInterpolations++];
    pInterpolate->pointer = data;
    pInterpolate->type = type;
    switch (type)
    {
    case INTERPOLATE_TYPE_INT:
        pInterpolate->value = *((int*)data);
        break;
    case INTERPOLATE_TYPE_SHORT:
        pInterpolate->value = *((short*)data);
        break;
    case INTERPOLATE_TYPE_CHAR_PANNING:
        nInterpolationsPanning++;
        fallthrough__;
    case INTERPOLATE_TYPE_CHAR:
        pInterpolate->value = *((char*)data);
        break;
    }
}

void CalcInterpolations(void)
{
    int i, value;
    INTERPOLATE *pInterpolate = gInterpolation;
    for (i = 0; i < nInterpolations; i++, pInterpolate++)
    {
        value = pInterpolate->value;
        switch (pInterpolate->type)
        {
        case INTERPOLATE_TYPE_INT:
        {
            const int value2 = *((int*)pInterpolate->pointer);
            pInterpolate->value2 = value2;
            if (value2 != value)
                *((int*)pInterpolate->pointer) = (int)interpolate(value, value2, gInterpolate);
            break;
        }
        case INTERPOLATE_TYPE_SHORT:
        {
            const int value2 = *((short*)pInterpolate->pointer);
            pInterpolate->value2 = value2;
            if (value2 != value)
                *((short*)pInterpolate->pointer) = (short)interpolate(value, value2, gInterpolate);
            break;
        }
        case INTERPOLATE_TYPE_CHAR_PANNING:
        case INTERPOLATE_TYPE_CHAR:
        {
            const int value2 = *((char*)pInterpolate->pointer);
            pInterpolate->value2 = value2;
            const int nDiff = value - value2;
            if (nDiff == 0)
                break;
            if (nDiff > 127) // handle overflow gracefully
                value -= 256;
            else if (nDiff < -128)
                value += 256;
            *((char*)pInterpolate->pointer) = (char)interpolate(value, value2, gInterpolate);
            break;
        }
        }
    }
}

void RestoreInterpolations(void)
{
    int i;
    INTERPOLATE *pInterpolate = gInterpolation;
    for (i = 0; i < nInterpolations; i++, pInterpolate++)
    {
        switch (pInterpolate->type)
        {
        case INTERPOLATE_TYPE_INT:
            *((int*)pInterpolate->pointer) = pInterpolate->value2;
            break;
        case INTERPOLATE_TYPE_SHORT:
            *((short*)pInterpolate->pointer) = pInterpolate->value2;
            break;
        case INTERPOLATE_TYPE_CHAR_PANNING:
        case INTERPOLATE_TYPE_CHAR:
            *((char*)pInterpolate->pointer) = pInterpolate->value2;
            break;
        }
    }
}

void viewDrawText(int nFont, const char *pString, int x, int y, int nShade, int nPalette, int position, char shadow, unsigned int nStat, uint8_t alpha, COLORSTR *pColorStr)
{
    const int bakPal = nPalette;
    if (nFont < 0 || nFont >= kFontNum || !pString) return;
    FONT *pFont = &gFont[nFont];

    y += pFont->yoff;

    if (position)
    {
        const char *s = pString;
        int width = -pFont->space;
        while (*s)
        {
            int nTile = ((*s-' ')&127)+pFont->tile;
            if (tilesiz[nTile].x && tilesiz[nTile].y)
                width += tilesiz[nTile].x+pFont->space;
            s++;
        }
        if (position == 1)
            width >>= 1;
        x -= width;
    }
    for (int i = 0; pString[i]; i++)
    {
        if (pColorStr)
        {
            if (i == pColorStr->nColor1[0]) // first color position, change palette
                nPalette = pColorStr->nPal1;
            else if (i == pColorStr->nColor2[0]) // second color position, change palette
                nPalette = pColorStr->nPal2;
            else if ((i == pColorStr->nColor1[1]) || (i == pColorStr->nColor2[1])) // end of colored text, restore palette
                nPalette = bakPal;
        }
        int nTile = ((pString[i]-' ')&127) + pFont->tile;
        if (tilesiz[nTile].x && tilesiz[nTile].y)
        {
            if (shadow)
            {
                rotatesprite_fs_alpha((x+1)<<16, (y+1)<<16, 65536, 0, nTile, 127, nPalette, 26|nStat, alpha);
            }
            rotatesprite_fs_alpha(x<<16, y<<16, 65536, 0, nTile, nShade, nPalette, 26|nStat, alpha);
            x += tilesiz[nTile].x+pFont->space;
        }
    }
}

void viewTileSprite(int nTile, int nShade, int nPalette, int x1, int y1, int x2, int y2, int nWidth, int nHeight, int nScale)
{
    Rect rect1 = Rect(x1, y1, x2, y2);
    Rect rect2 = Rect(0, 0, xdim, ydim);
    rect1 &= rect2;

    if (!rect1)
        return;

    dassert(nTile >= 0 && nTile < kMaxTiles);
    int width = !nWidth ? tilesiz[nTile].x : nWidth;
    int height = !nHeight ? tilesiz[nTile].y : nHeight;
    int bx1 = DecBy(rect1.x0+1, width);
    int by1 = DecBy(rect1.y0+1, height);
    int bx2 = IncBy(rect1.x1-1, width);
    int by2 = IncBy(rect1.y1-1, height);
    for (int x = bx1; x < bx2; x += width)
        for (int y = by1; y < by2; y += height)
            rotatesprite(x<<16, y<<16, nScale, 0, nTile, nShade, nPalette, 64+16+8, x1, y1, x2-1, y2-1);
}

void InitStatusBar(void)
{
    tileLoadTile(2200);
}
void DrawStatSprite(int nTile, int x, int y, int nShade, int nPalette, unsigned int nStat, int nScale)
{
    rotatesprite(x<<16, y<<16, nScale, 0, nTile, nShade, nPalette, nStat | 74, 0, 0, xdim-1, ydim-1);
}
void DrawStatMaskedSprite(int nTile, int x, int y, int nShade, int nPalette, unsigned int nStat, int nScale, char bMirror)
{
    int16_t ang = 0;
    if (bMirror)
    {
        nStat |= RS_YFLIP;
        ang = kAng180;
    }
    rotatesprite(x<<16, y<<16, nScale, ang, nTile, nShade, nPalette, nStat | 10, 0, 0, xdim-1, ydim-1);
}

void DrawStatNumber(const char *pFormat, int nNumber, int nTile, int x, int y, int nShade, int nPalette, unsigned int nStat, int nScale, char bShadow)
{
    if (bShadow == 1) // do shadow first
        DrawStatNumber(pFormat, nNumber, nTile, x, y, nShade, nPalette, nStat, nScale, 2);
    char tempbuf[80];
    int width = tilesiz[nTile].x+1;
    x <<= 16;
    y <<= 16;
    if (bShadow == 2) // offset for shadow based on scale of number
    {
        x += nScale;
        y += nScale;
        nShade = 127;
    }
    sprintf(tempbuf, pFormat, nNumber);
    const size_t nLength = strlen(tempbuf);
    for (size_t i = 0; i < nLength; i++, x += width*nScale)
    {
        int numTile, numScale, numY;
        if (tempbuf[i] == ' ')
            continue;
        numY = y;
        if (tempbuf[i] == '-')
        {
            switch (nTile)
            {
            case 2190:
            case kSBarNumberHealth:
                numTile = kSBarNegative;
                break;
            case 2240:
            case kSBarNumberAmmo:
                numTile = kSBarNegative+1;
                break;
            case kSBarNumberInv:
                numTile = kSBarNegative+2;
                break;
            case kSBarNumberArmor1:
                numTile = kSBarNegative+3;
                break;
            case kSBarNumberArmor2:
                numTile = kSBarNegative+4;
                break;
            case kSBarNumberArmor3:
                numTile = kSBarNegative+5;
                break;
            default: // unknown font tile type, skip drawing minus sign
                continue;
            }
            numScale = nScale/3;
            numY += (1>>15); // offset to center of number row
        }
        else // regular number
        {
            numTile = nTile+tempbuf[i]-'0';
            numScale = nScale;
        }
        rotatesprite(x, numY, numScale, 0, numTile, nShade, nPalette, nStat | 10, 0, 0, xdim-1, ydim-1);
    }
}

void TileHGauge(int nTile, int x, int y, int nMult, int nDiv, int nStat, int nScale)
{
    int bx = scale(mulscale16(tilesiz[nTile].x,nScale),nMult,nDiv)+x;
    int sbx;
    switch (nStat&(512+256))
    {
    case 256:
        sbx = mulscale16(bx, xscalecorrect)-1;
        break;
    case 512:
        bx -= 320;
        sbx = xdim+mulscale16(bx, xscalecorrect)-1;
        break;
    default:
        bx -= 160;
        sbx = (xdim>>1)+mulscale16(bx, xscalecorrect)-1;
        break;
    }
    rotatesprite(x<<16, y<<16, nScale, 0, nTile, 0, 0, nStat|90, 0, 0, sbx, ydim-1);
}

int gPackIcons[kPackMax] = {
    2569, 2564, 2566, 2568, 2560
};

struct PACKICON2 {
    short nTile;
    int nScale;
    int nYOffs;
};

PACKICON2 gPackIcons2[kPackMax] = {
    { 519, (int)(65536*0.5), 0 },
    { 830, (int)(65536*0.3), 0 },
    { 760, (int)(65536*0.6), 0 },
    { 839, (int)(65536*0.5), -4 },
    { 827, (int)(65536*0.4), 0 },
};

struct AMMOICON {
    short nTile;
    int nScale;
    int nYOffs;
};

AMMOICON gAmmoIcons[] = {
    { -1, 0, 0 },
    { 816, (int)(65536 * 0.5), 0 },
    { 619, (int)(65536 * 0.8), 0 },
    { 817, (int)(65536 * 0.7), 3 },
    { 801, (int)(65536 * 0.5), -6 },
    { 589, (int)(65536 * 0.7), 2 },
    { 618, (int)(65536 * 0.5), 4 },
    { 548, (int)(65536 * 0.3), -6 },
    { 820, (int)(65536 * 0.3), -6 },
    { 525, (int)(65536 * 0.6), -6 },
    { 811, (int)(65536 * 0.5), 2 },
    { 810, (int)(65536 * 0.45), 2 },
};

struct WEAPONICON {
    short nTile;
    char zOffset;
};

WEAPONICON gWeaponIcon[] = {
    { -1, 0 },
    { 3131, 4 }, // 1: pitchfork
    { 524, 4 }, // 2: flare gun
    { 559, 7 }, // 3: shotgun
    { 558, 5 }, // 4: tommy gun
    { 526, 11 }, // 5: napalm launcher
    { 589, 7 }, // 6: dynamite
    { 618, 6 }, // 7: spray can
    { 539, 11 }, // 8: tesla gun
    { 800, 0 }, // 9: life leech
    { 525, 13 }, // 10: voodoo doll
    { 811, 7 }, // 11: proxy bomb
    { 810, 7 }, // 12: remote bomb
    { -1, 0 },
};

WEAPONICON gWeaponIconVoxel[] = {
    { -1, 0 },
    { -1, 0 }, // 1: pitchfork
    { 524, 6 }, // 2: flare gun
    { 559, 6 }, // 3: shotgun
    { 558, 8 }, // 4: tommy gun
    { 526, 6 }, // 5: napalm launcher
    { 589, 11 }, // 6: dynamite
    { 618, 11 }, // 7: spray can
    { 539, 6 }, // 8: tesla gun
    { 800, 0 }, // 9: life leech
    { 525, 11 }, // 10: voodoo doll
    { 811, 11 }, // 11: proxy bomb
    { 810, 11 }, // 12: remote bomb
    { -1, 0 },
};

void viewDrawStats(PLAYER *pPlayer, int x, int y)
{
    UNREFERENCED_PARAMETER(pPlayer);
    COLORSTR colorStr, colorStrKills, colorStrSecrets;
    const int nFont = 3;
    char buffer[128];
    if (!gLevelStats || (gLevelStatsOnlyOnMap && (gViewMode == 3)))
        return;

    colorStr.nPal1 = 2; // set text group palette
    colorStr.nPal2 = 8; // 8: gold
    colorStr.nColor1[0] = 0; // color first two characters of stat string
    colorStr.nColor1[1] = 2;
    colorStr.nColor2[0] = colorStr.nColor2[1] = -1; // unused
    colorStrKills = colorStrSecrets = colorStr;

    y += 20;
    int nHeight;
    viewGetFontInfo(nFont, NULL, NULL, &nHeight);
    if (gGameOptions.nGameType <= kGameTypeCoop) // only show secrets counter for single-player/co-op mode
    {
        sprintf(buffer, "S:%d/%d", gSecretMgr.nNormalSecretsFound, VanillaMode() ? gSecretMgr.nAllSecrets : max(gSecretMgr.nNormalSecretsFound, gSecretMgr.nAllSecrets)); // if we found more than there are, increase the total - some levels have a bugged counter
        if (gSecretMgr.nNormalSecretsFound && (gSecretMgr.nNormalSecretsFound >= gSecretMgr.nAllSecrets)) // if all secrets found, set counter to gold
            colorStrSecrets.nColor2[0] = 2; // set valid start position for gold color
        viewDrawText(3, buffer, x, y, 20, 0, 0, true, 256, 0, &colorStrSecrets);
        y -= (nHeight + 1);
    }
    if ((gGameOptions.nMonsterSettings > 0) && (max(gKillMgr.at4, gKillMgr.at0) > 0))
    {
        sprintf(buffer, "K:%d/%d", gKillMgr.at4, max(gKillMgr.at4, gKillMgr.at0));
        if (gKillMgr.at0 && (gKillMgr.at4 >= gKillMgr.at0)) // if killed all enemies in level, set counter to gold
            colorStrKills.nColor2[0] = 2; // set valid start position for gold color
        viewDrawText(3, buffer, x, y, 20, 0, 0, true, 256, 0, &colorStrKills);
        y -= (nHeight + 1);
    }
    const int nLevelTime = (gGameOptions.nGameType >= kGameTypeBloodBath) && (gGameOptions.uNetGameFlags&kNetGameFlagTimeLimitMask) ? ClipLow(gPlayerRoundTimeLimit - gLevelTime, 0) : gLevelTime;
    sprintf(buffer, "T:%d:%02d.%02d",
        (nLevelTime / (kTicsPerSec * 60)),
        (nLevelTime / kTicsPerSec) % 60,
        ((nLevelTime % kTicsPerSec) * 33) / 10
    );
    viewDrawText(3, buffer, x, y, 20, 0, 0, true, 256, 0, &colorStr);
}

void viewDrawDamage(PLAYER *pPlayer)
{
    if (!gShowDamage || !pPlayer)
        return;
    char buffer[128];

    const int nDamage = int(pPlayer->damageAccumulated)>>4;
    if (!nDamage)
        return;
    int nFont = 3, nPal;
    if (nDamage < 10)
        nPal = 0;
    else if (nDamage < 50)
        nPal = 10; // 10: blue
    else if (nDamage < 75)
        nPal = 8; // 8: gold
    else
        nPal = 7; // 7: red
    sprintf(buffer, "%d", nDamage);
    switch (gShowDamage)
    {
    case 1:
        nFont = 3;
        break;
    case 2:
        nFont = 0;
        break;
    case 3:
        nFont = 1;
        break;
    }
    viewDrawText(nFont, buffer, gShowDamageX, gShowDamageY, -128, nPal, 1, 1, 0, 0);
}

void viewDrawSpeed(void)
{
    if (!gShowSpeed)
        return;
    char buffer[128];

    sprintf(buffer, "%d", gPlayerSpeed / 10000);
    viewDrawText(3, buffer, 160, 157, -128, 0, 1, 1, 0, 0);
}

#define kMaxBurnFlames 9

const struct BURNTABLE {
    short nTile;
    unsigned char nStat;
    unsigned char nPal;
    int nScale;
    short nX, nY;
} gBurnTable[kMaxBurnFlames] = {
    {2101, RS_AUTO, 0, 118784,  10, 220},
    {2101, RS_AUTO, 0, 110592,  40, 220},
    {2101, RS_AUTO, 0,  81920,  85, 220},
    {2101, RS_AUTO, 0,  69632, 120, 220},
    {2101, RS_AUTO, 0,  61440, 160, 220},
    {2101, RS_AUTO, 0,  73728, 200, 220},
    {2101, RS_AUTO, 0,  77824, 235, 220},
    {2101, RS_AUTO, 0, 110592, 275, 220},
    {2101, RS_AUTO, 0, 122880, 310, 220}
};

int gBurnTableAspectOffset[kMaxBurnFlames] = {0};

void viewBurnTimeInit(void)
{
    if (!r_usenewaspect) return;

    for (int i = 0; i < kMaxBurnFlames; i++)
    {
        int nX = gBurnTable[i].nX;
        nX = scale(nX-(320>>1), 320>>1, 266>>1); // scale flame position
        nX = scale(nX<<16, xscale, yscale); // multiply by window ratio
        nX += (320>>1)<<16; // offset to center
        gBurnTableAspectOffset[i] = nX;
    }
}

void viewBurnTime(int gScale)
{
    if (!gScale) return;

    for (int i = 0; i < kMaxBurnFlames; i++)
    {
        const BURNTABLE *pBurnTable = &gBurnTable[i];
        const int nTile = gBurnTable[i].nTile+qanimateoffs(pBurnTable->nTile,32768+i);
        int nScale = pBurnTable->nScale;
        if (gScale < 600)
            nScale = scale(nScale, gScale, 600);
        const int nX = r_usenewaspect ? gBurnTableAspectOffset[i] : pBurnTable->nX<<16;
        rotatesprite(nX, pBurnTable->nY<<16, nScale, 0, nTile,
            0, pBurnTable->nPal, pBurnTable->nStat, windowxy1.x, windowxy1.y, windowxy2.x, windowxy2.y);
    }
}

#define kPowerUps 14

const struct POWERUPDISPLAY {
    int nTile;
    int nScaleRatio;
    int yOffset;
} gPowerups[kPowerUps] = {
    {gPowerUpInfo[kPwUpShadowCloak].picnum, fix16_from_float(0.4f), 0}, // invisibility
    {gPowerUpInfo[kPwUpReflectShots].picnum, fix16_from_float(0.4f), 5}, // reflects enemy shots
    {gPowerUpInfo[kPwUpDeathMask].picnum, fix16_from_float(0.3f), 9}, // invulnerability
    {gPowerUpInfo[kPwUpTwoGuns].picnum, fix16_from_float(0.25f), 4}, // guns akimbo
    {9300, fix16_from_float(0.45f), 7}, // quad damage
    {gPowerUpInfo[kPwUpShadowCloakUseless].picnum, fix16_from_float(0.4f), 9}, // shadow cloak (does nothing, only appears at near the end of CP04)

    // not in official maps
    {gPowerUpInfo[kPwUpFeatherFall].picnum, fix16_from_float(0.3f), 7}, // feather fall
    {gPowerUpInfo[kPwUpGasMask].picnum, fix16_from_float(0.4f), 4}, // gas mask
    {gPowerUpInfo[kPwUpDoppleganger].picnum, fix16_from_float(0.5f), 5}, // doppelganger
    {gPowerUpInfo[kPwUpAsbestArmor].picnum, fix16_from_float(0.3f), 9}, // asbestos armor
    {gPowerUpInfo[kPwUpGrowShroom].picnum, fix16_from_float(0.4f), 4}, // grow shroom
    {gPowerUpInfo[kPwUpShrinkShroom].picnum, fix16_from_float(0.4f), 4}, // shrink shroom

    {gPowerUpInfo[kPwUpDivingSuit].picnum, fix16_from_float(0.3f), 9}, // diving suit supply
    {1131, fix16_from_float(0.32f), -1}, // underwater air supply
};

void viewDrawPowerUps(PLAYER* pPlayer)
{
    if (!gPowerupDuration)
        return;

    int nPowerActive[kPowerUps];
    nPowerActive[0] = pPlayer->pwUpTime[kPwUpShadowCloak]; // invisibility
    nPowerActive[1] = pPlayer->pwUpTime[kPwUpReflectShots]; // reflects enemy shots
    nPowerActive[2] = pPlayer->pwUpTime[kPwUpDeathMask]; // invulnerability
    if (powerupCheck(pPlayer, kPwUpTwoGuns) && gGameOptions.bQuadDamagePowerup && !VanillaMode()) // if quad damage is enabled, use quad damage icon from notblood.pk3/TILES099.ART
        nPowerActive[3] = 0, nPowerActive[4] = !gMatrixMode ? pPlayer->pwUpTime[kPwUpTwoGuns] : 0; // quad damage
    else
        nPowerActive[3] = !gMatrixMode ? pPlayer->pwUpTime[kPwUpTwoGuns] : 0, nPowerActive[4] = 0; // guns akimbo
    nPowerActive[5] = pPlayer->pwUpTime[kPwUpShadowCloakUseless]; // shadow cloak

    // not in official maps
    nPowerActive[6] = pPlayer->pwUpTime[kPwUpFeatherFall]; // feather fall
    nPowerActive[7] = pPlayer->pwUpTime[kPwUpGasMask]; // gas mask
    nPowerActive[8] = pPlayer->pwUpTime[kPwUpDoppleganger]; // doppelganger
    nPowerActive[9] = pPlayer->pwUpTime[kPwUpAsbestArmor]; // asbestos armor
    nPowerActive[10] = pPlayer->pwUpTime[kPwUpGrowShroom]; // grow shroom
    nPowerActive[11] = pPlayer->pwUpTime[kPwUpShrinkShroom]; // shrink shroom

    nPowerActive[12] = !gPowerupShowDivingSuit ? 0 : pPlayer->isUnderwater && packItemActive(pPlayer, kPackDivingSuit) ? pPlayer->pwUpTime[kPwUpDivingSuit] : 0; // diving suit supply
    nPowerActive[13] = !gPowerupShowOxygenSupply ? 0 : pPlayer->isUnderwater && !packItemActive(pPlayer, kPackDivingSuit) ? ClipLow(pPlayer->underwaterTime, 1) : 0; // underwater air supply

    int nSortPower[kPowerUps+1];
    unsigned char nSortIndex[kPowerUps+1];
    unsigned char nSortCount = 0;
    for (int i = 0; i < kPowerUps; i++) // sort powerups
    {
        if (!nPowerActive[i])
            continue;
        nSortIndex[nSortCount] = i;
        nSortPower[nSortCount] = nPowerActive[i];
        nSortCount++;
    }
    for (int i = 1; i < nSortCount; i++)
    {
        for (int j = 0; j < nSortCount-i; j++)
        {
            if (nSortPower[j] <= nSortPower[j+1])
                continue;
            nSortPower[kPowerUps] = nSortPower[j];
            nSortPower[j] = nSortPower[j+1];
            nSortPower[j+1] = nSortPower[kPowerUps];
            nSortIndex[kPowerUps] = nSortIndex[j];
            nSortIndex[j] = nSortIndex[j+1];
            nSortIndex[j+1] = nSortIndex[kPowerUps];
        }
    }

    const int nWarning = 5;
    int y = 50;
    char buffer[8];
    for (int i = 0; i < nSortCount; i++)
    {
        const POWERUPDISPLAY *pPowerups = &gPowerups[nSortIndex[i]];
        int nTime = nSortPower[i] / gPowerupTicks;
        if (nTime > nWarning || ((int)totalclock & 32))
        {
            if (gPowerupStyle)
                DrawStatMaskedSprite(pPowerups->nTile, 283+xscalepowerups, y + pPowerups->yOffset - 2, 0, 0, 512, mulscale16(fix16_from_float(1.75f), pPowerups->nScaleRatio));
            else
                DrawStatMaskedSprite(pPowerups->nTile, 15-xscalepowerups, y + pPowerups->yOffset, 0, 0, 256, pPowerups->nScaleRatio);
        }

        if (gPowerupStyle)
        {
            Bsprintf(buffer, "%02d", nTime);
            viewDrawText(3, buffer, 309+xscalepowerups, y-6, 0, nTime > nWarning ? 0 : 2, 2, 0, 512);
            y += 35;
        }
        else
        {
            DrawStatNumber("%d", nTime, kSBarNumberInv, 15 - xscalepowerups + 15, y, 0, nTime > nWarning ? 0 : 2, 256, fix16_from_float(0.5f));
            y += 20;
        }
    }
}

static float viewDrawParametricBlend(const float t)
{
    const float sqt = t * t;
    return sqt / (2.0f * (sqt - t) + 1.0f);
}

// NNBuild: how many players have a place in the bar at the top (viewDrawPlayerSlots).
static int viewPlayersInBar(void);

void viewDrawWeaponSelect(PLAYER* pPlayer, XSPRITE *pXSprite)
{
    const int weaponIcons[][4] =
    {
        {  -1, 0, 0x8000, 0}, // NULL
        {3131, 0, 0x6000, 0}, // 1: pitchfork
        { 524, 8, 0x8000, 0}, // 2: flare gun
        { 559, 6, 0x8000, 0}, // 3: shotgun
        { 558, 8, 0x8000, 0}, // 4: tommy gun
        { 526, 2, 0x8000, 1}, // 5: napalm launcher
        { 589, 8, 0xB000, 0}, // 6: dynamite
        { 618, 9, 0x8000, 0}, // 7: spray can
        { 539, 0, 0x8000, 0}, // 8: tesla gun
        { 800, 0, 0x7000, 0}, // 9: life leech
        { 525, 1, 0x8000, 0}, // 10: voodoo doll
        { 811, 8, 0x8000, 0}, // 11: proxy bomb
        { 810, 8, 0x8000, 0}, // 12: remote bomb
        {  -1, 0, 0x8000, 0}, // NULL
    };

    const float animAdjustMinPos = 44 / 34; // adjusting the animation minimum position requires also adding a factor multiply to attack/decay speed so existing config settings are compatible
    const float animPosMax = gShowWeaponSelectPosition, animPosMin = -20;
    const int attackTime = (int)((float)(gShowWeaponSelectTimeStart*kTicsPerFrame)*animAdjustMinPos);
    const int holdTime = gShowWeaponSelectTimeHold*kTicsPerFrame;
    const int decayTime = (int)((float)(gShowWeaponSelectTimeEnd*kTicsPerFrame)*animAdjustMinPos);

    const float animPosRange = animPosMax + (-animPosMin);
    const int lerpTime = gViewInterpolate ? rotatespritesmoothratio / (65536 / kTicsPerFrame) : 0; // don't use interpolate value if view interpolation is disabled
    const int curClock = numplayers > 1 ? int(totalclock)/4U : gLevelTime; // use totalclock for multiplayer (lag friendly 120-based timer)
    const int curTime = (curClock*kTicsPerFrame)+lerpTime;
    static int animClock = 0, animState = 0;
    float animPos = 0;

    const bool timeDiffTooBig = ((animClock - (attackTime+holdTime+decayTime)) > curTime) || ((animClock + (attackTime+holdTime+decayTime)) < curTime);
    if ((gWeaponRadialMenuState > 0) || (curTime < (50*kTicsPerFrame)) || (animState && timeDiffTooBig)) // if radial menu is active, player just started level, or the clock is impossibly far ahead (eg player quickloaded)
    {
        animClock = curTime;
        animState = 0;
        return;
    }

    int statsOffset = 0;
    if (gGameOptions.nGameType != kGameTypeSinglePlayer) // offset for multiplayer stats bar
    {
        for (int nRows = (viewPlayersInBar() - 1) / 4; nRows >= 0; nRows--)
        {
            statsOffset += 9;
        }
    }

    const bool playerIsDead = !pXSprite || (pXSprite->health == 0);
    switch (animState)
    {
    default:
    case 0: // idle
        animClock = curTime;
        animState = 0;
        animPos = 0;
        if (playerIsDead) // if player is dead, don't allow weapon bar to start animation
            return;
        if (pPlayer->input.newWeapon != 0) // player switched weapon, set start weapon animation state
            animState = 1;
        return;
    case 1: // init animation
        if (curTime == animClock) // if we're at the same tick, wait for next frame
            return;
        animPos = 0;
        animState = 2;
        break;
    case 2: // travel animation
        animPos = (float)(curTime - animClock) / (float)attackTime;
        if ((animClock + attackTime) <= curTime) // finish opening animation
        {
            animState = 3;
            animClock = curTime;
            animPos = 1;
        }
        break;
    case 3: // hold animation
        animPos = 1;
        if (playerIsDead) // player has died, transition to closing
        {
            animState = 4;
            animClock = curTime;
        }
        if (pPlayer->input.newWeapon != 0) // changed weapon, reset the clock
            animClock = curTime;
        if ((animClock + holdTime) <= curTime) // time's up, transition to closing
        {
            animState = 4;
            animClock = curTime;
        }
        break;
    case 4: // closing animation
        animPos = 1.f-((float)(curTime - animClock) / (float)decayTime);
        if (pPlayer->input.newWeapon != 0) // changed weapon, set to opening state
        {
            animState = 2;
            animClock = curTime - (int)(animPos * (float)attackTime);
            return;
        }
        if ((animClock + decayTime) <= curTime) // finished closing
        {
            animState = 0;
            animClock = curTime;
            animPos = 0;
        }
        break;
    }

    const int bakCurWeapon = pPlayer->curWeapon;
    while ((pPlayer->curWeapon == kWeaponNone) || WeaponIsEquipable(pPlayer, pPlayer->input.newWeapon)) // if we're switching between weapons, use the next weapon value or find a valid weapon
    {
        pPlayer->curWeapon = pPlayer->input.newWeapon;
        if (WeaponIsEquipable(pPlayer, pPlayer->curWeapon, false))
            break;
        pPlayer->curWeapon = pPlayer->nextWeapon;
        if (WeaponIsEquipable(pPlayer, pPlayer->curWeapon, false))
            break;
        pPlayer->curWeapon = (pPlayer->weaponAmmo != -1) ? pPlayer->weaponAmmo+1 : kWeaponPitchfork;
        if (WeaponIsEquipable(pPlayer, pPlayer->curWeapon, false))
            break;
        pPlayer->curWeapon = WeaponFindLoaded(pPlayer, NULL);
        if (WeaponIsEquipable(pPlayer, pPlayer->curWeapon, false))
            break;
        pPlayer->curWeapon = kWeaponNone;
        break;
    }
    const char weaponPrev = ClipRange(WeaponFindNext(pPlayer, NULL, 0), 1, 12);
    const char weaponCur = ClipRange(pPlayer->curWeapon, 0, 13);
    const char weaponNext = ClipRange(WeaponFindNext(pPlayer, NULL, 1), 1, 12);
    const bool showThreeWeapons = (weaponPrev != weaponCur) && (weaponNext != weaponCur);
    pPlayer->curWeapon = bakCurWeapon;

    const float nScale = (float)gShowWeaponSelectScale/10.f;
    const int x = 640/4;
    const int xoffset = (int)(640.f/(11.f/nScale));
    int yPrimary = (int)((viewDrawParametricBlend(animPos * 1.1f) * animPosRange) + animPosMin);
    if ((gViewSize > 3) && (gShowWeaponSelect == 1)) // if full hud is displayed, bump up by a few pixels
        yPrimary += 24;
    else if (gShowWeaponSelect == 2) // if drawn at the top, offset by the multiplayer stats bar height
        yPrimary += statsOffset;
    int ySecondary = yPrimary;
    if (gShowWeaponSelect == 1) // draw at the bottom instead
        yPrimary = -yPrimary + 195, ySecondary = -ySecondary + 195;
    yPrimary += (int)(6.f*nScale); // lower center icon

    const int nShadeTicks = 75;
    char nShade = (char)(curTime%nShadeTicks)-(nShadeTicks/2);
    if (nShade > (nShadeTicks/2)) // ping-pong fade effect
        nShade = -nShade;
    nShade = (nShade>>2)+(nShade>>3); // decrease overall shade difference by 37.5%

    const int picnumCur = weaponIcons[weaponCur][0];
    const int yCur = yPrimary + (int)((float)weaponIcons[weaponCur][1]*nScale);
    const int scaleCur = (int)((float)weaponIcons[weaponCur][2]*nScale);
    const bool mirrorCur = weaponIcons[weaponCur][3];
    DrawStatMaskedSprite(picnumCur, x, yCur, 256+nShade, 0, 0, scaleCur, mirrorCur);
    if (!WeaponIsEquipable(pPlayer, weaponCur)) // if current weapon is unavailable, draw cross over icon
        DrawStatMaskedSprite(1142, x, yPrimary, 256, 12, 0, 0x2000);
    if (!showThreeWeapons)
        return;
    const int picnumPrev = weaponIcons[weaponPrev][0];
    const int picnumNext = weaponIcons[weaponNext][0];
    const int yPrev = ySecondary + (int)((float)weaponIcons[weaponPrev][1]*nScale);
    const int yNext = ySecondary + (int)((float)weaponIcons[weaponNext][1]*nScale);
    const int scalePrev = (int)((float)weaponIcons[weaponPrev][2]*nScale);
    const int scaleNext = (int)((float)weaponIcons[weaponNext][2]*nScale);
    const bool mirrorPrev = weaponIcons[weaponPrev][3];
    const bool mirrorNext = weaponIcons[weaponNext][3];
    DrawStatMaskedSprite(picnumPrev, x-xoffset, yPrev, 256, 0, 0, scalePrev, mirrorPrev);
    DrawStatMaskedSprite(picnumNext, x+xoffset, yNext, 256, 0, 0, scaleNext, mirrorNext);
    if (!WeaponIsEquipable(pPlayer, weaponPrev)) // if previous weapon is unavailable, draw cross over icon
        DrawStatMaskedSprite(1142, x-xoffset, ySecondary, 256, 12, 0, 0x2000);
    if (!WeaponIsEquipable(pPlayer, weaponNext)) // if next weapon is unavailable, draw cross over icon
        DrawStatMaskedSprite(1142, x+xoffset, ySecondary, 256, 12, 0, 0x2000);
}

void viewDrawWeaponRadialMenu(PLAYER *pPlayer, XSPRITE *pXSprite, const int nPal)
{
    const struct WEAPONICON
    {
        int nTile;
        int nSlot : 8;
        int nX : 8;
        int nY : 8;
        int bMirror : 8;
        unsigned short nScale;
    } weaponRadialInfo[kWeaponMax] =
    {
        {  -1, 0,  0,  0, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // NULL
        {3131, 0,  0, -6, 0, -fix16_from_float(0.1f)+fix16_from_float(0.35f),  }, // 1: pitchfork
        { 524, 1,  0,  0, 0, -fix16_from_float(0.1f)+fix16_from_float(0.55f),  }, // 2: flare gun
        { 559, 3,  0,  0, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 3: shotgun
        { 558, 2,  0, -2, 0, -fix16_from_float(0.1f)+fix16_from_float(0.45f),  }, // 4: tommy gun
        { 526, 8,  0, -1, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 5: napalm launcher
        { 589, 5, -1,  4, 0, -fix16_from_float(0.1f)+fix16_from_float(0.6875f),}, // 6: dynamite
        { 618, 4,  0,  5, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 7: spray can
        { 539, 9,  0, -6, 1, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 8: tesla gun
        { 800, 11, 2,  0, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 9: life leech
        { 525, 10, 2, -7, 1, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 10: voodoo doll
        { 811, 6, -1,  3, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 11: proxy bomb
        { 810, 7,  1,  4, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // 12: remote bomb
        {  -1, 0,  0,  0, 0, -fix16_from_float(0.1f)+fix16_from_float(0.5f),   }, // NULL
    };
    const short nWeaponRadialPos[12][2] = // weapon icon slot to angle position
    {
        {(short)mulscale30(46, Sin( 1*kAng30)), (short)-mulscale30(46, Cos( 1*kAng30))},
        {(short)mulscale30(46, Sin( 2*kAng30)), (short)-mulscale30(46, Cos( 2*kAng30))},
        {(short)mulscale30(46, Sin( 3*kAng30)), (short)-mulscale30(46, Cos( 3*kAng30))},
        {(short)mulscale30(46, Sin( 4*kAng30)), (short)-mulscale30(46, Cos( 4*kAng30))},
        {(short)mulscale30(46, Sin( 5*kAng30)), (short)-mulscale30(46, Cos( 5*kAng30))},
        {(short)mulscale30(46, Sin( 6*kAng30)), (short)-mulscale30(46, Cos( 6*kAng30))},
        {(short)mulscale30(46, Sin( 7*kAng30)), (short)-mulscale30(46, Cos( 7*kAng30))},
        {(short)mulscale30(46, Sin( 8*kAng30)), (short)-mulscale30(46, Cos( 8*kAng30))},
        {(short)mulscale30(46, Sin( 9*kAng30)), (short)-mulscale30(46, Cos( 9*kAng30))},
        {(short)mulscale30(46, Sin(10*kAng30)), (short)-mulscale30(46, Cos(10*kAng30))},
        {(short)mulscale30(46, Sin(11*kAng30)), (short)-mulscale30(46, Cos(11*kAng30))},
        {(short)mulscale30(46, Sin(12*kAng30)), (short)-mulscale30(46, Cos(12*kAng30))},
    };
    const short nWeaponRadialReticlePos[12][2] = // select reticle slot to angle position
    {
        {(short)mulscale30(45, Sin(short( 5.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 5.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 4.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 4.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 3.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 3.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 2.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 2.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 1.02f*(kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 1.02f*(kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(0)),                              (short)mulscale30(45, Cos(0))},
        {(short)mulscale30(45, Sin(short(11.02f*(kAng360 / 12.f)))), (short)mulscale30(45, Cos(short(11.02f*(kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short(10.05f*(kAng360 / 12.f)))), (short)mulscale30(45, Cos(short(10.05f*(kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 9.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 9.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 8.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 8.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 7.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 7.f * (kAng360 / 12.f))))},
        {(short)mulscale30(45, Sin(short( 6.f * (kAng360 / 12.f)))), (short)mulscale30(45, Cos(short( 6.f * (kAng360 / 12.f))))},
    };
    static int nOldValScale[kWeaponMax] = {0};

    const char bPlayerIsDead = !pXSprite || (pXSprite->health == 0);
    if (bPlayerIsDead)
        return;

    static int nLastLerpTime = 0, nLastLerpDelta = 0;
    int tempLerp = rotatespritesmoothratio;
    if (tempLerp > nLastLerpTime)
        tempLerp = (65536+tempLerp)-nLastLerpTime;
    else
        tempLerp = nLastLerpTime-tempLerp;
    int nLerpTime = tempLerp&65535;
    if (nLerpTime > 65536>>1) // fix weird overflow
        nLerpTime = 65536-nLerpTime;
    if (!gRadialMenuSlowDown || (gGameOptions.nGameType > kGameTypeSinglePlayer)) // not slowed down
        nLerpTime = divscale16(nLerpTime, fix16_from_int(17));
    nLastLerpTime = rotatespritesmoothratio;
    nLastLerpDelta = (nLerpTime+nLastLerpDelta)&65535;

    const char nWeaponCur = ClipRange(gWeaponRadialMenuChoice, kWeaponNone, kWeaponBeast);
    const int nPingPong = Sin((nLastLerpDelta>>5)&2047)>>20;

    if (gRadialMenuDimBackground)
        viewDimScreen();
    if (!gRadialMenuDimHud)
        DrawStatMaskedSprite(9287, gRadialMenuPosition, (200>>1)-(200>>5), 16, nPal, RS_AUTO, fix16_from_float(0.56f));
    if (gWeaponRadialMenuChoice != -1) // render reticle
    {
        const int nSlot = weaponRadialInfo[nWeaponCur].nSlot;
        const int nX = (int)nWeaponRadialReticlePos[nSlot][0];
        const int nY = (int)nWeaponRadialReticlePos[nSlot][1];
        DrawStatMaskedSprite(624, gRadialMenuPosition+nX, (200>>1)-(200>>5)+nY, gRadialMenuDimHud ? -64 : 0, 9, gRadialMenuDimHud ? RS_AUTO : RS_AUTO|RS_TRANS_MASK, fix16_from_float(71.f / 64.f * 0.25f));
    }
    if (gRadialMenuDimHud)
        DrawStatMaskedSprite(9287, gRadialMenuPosition, (200>>1)-(200>>5), 24, nPal, RS_AUTO|RS_TRANS_MASK, fix16_from_float(0.56f));
    for (int i = kWeaponPitchfork; i <= kWeaponRemoteTNT; i++)
    {
        if (!WeaponIsEquipable(pPlayer, i))
            continue;
        const int nWheelSlot = weaponRadialInfo[i].nSlot;
        const int nTile = weaponRadialInfo[i].nTile;
        const int nShade = i == nWeaponCur ? ClipLow(-8-(nPingPong>>5), -128) : 14;
        int nPal = i == nWeaponCur ? 0 : 5;
        const int nFlags = i == nWeaponCur ? RS_AUTO : RS_AUTO|RS_TRANS_MASK;
        const int nScale = (int)weaponRadialInfo[i].nScale;
        const char bMirror = weaponRadialInfo[i].bMirror;

        int nX = (int)nWeaponRadialPos[nWheelSlot][0];
        int nY = (int)nWeaponRadialPos[nWheelSlot][1];
        if (nY > 0)
            nY -= 5;
        nX += weaponRadialInfo[i].nX;
        nY += weaponRadialInfo[i].nY;
        if (i == nWeaponCur) // drop shadow
        {
            DrawStatMaskedSprite(nTile, gRadialMenuPosition+nX+1, (200>>1)+nY+1, 127, nPal, nFlags|RS_TRANS_MASK, nScale, bMirror);
            nOldValScale[i] = interpolate(nOldValScale[i], nPingPong+0x1800, ClipHigh(nLerpTime<<4, fix16_one));
        }
        else
            nOldValScale[i] = interpolate(nOldValScale[i], 0, ClipHigh(nLerpTime<<5, fix16_one));
        DrawStatMaskedSprite(nTile, gRadialMenuPosition+nX, (200>>1)+nY, nShade, nPal, nFlags, nScale+nOldValScale[i], bMirror);
        int nAmmo = pPlayer->ammoCount[i-1];
        if (i == kWeaponPitchfork)
            continue;
        const int nMaxAmmo = gAmmoInfo[i-1].max;
        if (nAmmo >= nMaxAmmo>>1) // above half ammo
            nPal = 10; // 10: blue
        else if (nAmmo >= (nMaxAmmo>>2)-(nMaxAmmo>>3)) // above eighth ammo
            nPal = 8; // 8: gold
        else // low ammo
            nPal = 7; // 7: red
        if (i == kWeaponSprayCan)
            nAmmo /= 10;
        nX = gRadialMenuPosition+nX+(nX>>4);
        nY = (200>>1)+(int)nWeaponRadialReticlePos[nWheelSlot][1]+(nY>>4);
        DrawStatNumber("%3d", nAmmo, 2230, nX, nY, i == nWeaponCur ? -128 : 24, nPal, i == nWeaponCur ? 0 : RS_TRANS_MASK, fix16_from_float(0.8f), 1);
    }
}

void viewDrawMapTitle(void)
{
    if (!gShowMapTitle || gGameMenuMgr.m_bActive)
        return;

    int const fadeStartTic = int((videoGetRenderMode() == REND_CLASSIC ? 1.25f : 1.f)*kTicsPerSec);
    int const fadeEndTic = int(1.5f*kTicsPerSec);
    if (gLevelTime > fadeEndTic)
        return;
    uint8_t const alpha = clamp((gLevelTime-fadeStartTic)*255/(fadeEndTic-fadeStartTic), 0, 255);

    if (alpha != 255)
    {
        viewDrawText(1, levelGetTitle(), 160, 50, -128, 0, 1, 1, 0, alpha);
    }
}

void viewDrawAimedPlayerName(void)
{
    if (!gShowPlayerNames || (gGameOptions.nGameType == kGameTypeSinglePlayer) || !gView->pSprite)
        return;
    const int nX = gAimReticle == 2 ? gView->aim.dx : Cos(gView->pSprite->ang)>>16;
    const int nY = gAimReticle == 2 ? gView->aim.dy : Sin(gView->pSprite->ang)>>16;
    if (nX == 0 && nY == 0)
        return;
    const int nZ = gAimReticle == 2 ? gView->aim.dz : gView->slope;

    const int nDist = (gGameOptions.nGameType == kGameTypeCoop) ? 640 : 512; // set hitscan distance to 20/16 meters for co-op mode
    const int hit = HitScan(gView->pSprite, gView->zView, nX, nY, nZ, CLIPMASK0, nDist);
    if (hit == 3)
    {
        spritetype* pSprite = &sprite[gHitInfo.hitsprite];
        if (!IsPlayerSprite(pSprite))
            return;
        char nPlayer = playerSlotFromType(pSprite->type);
        if (playerIsSpectator(nPlayer)) // NNBuild: it only watches (a server's own player)
            return;
        if (powerupCheck(&gPlayer[nPlayer], kPwUpDoppleganger) && !IsTargetTeammate(gView, gPlayer[nPlayer].pSprite)) // if doppleganger powerup is active, set player id as viewer
            nPlayer = gView->nPlayer;
        char* szName = gProfile[nPlayer].name;
        int nPalette = !VanillaMode() ? playerColorPalAimName(gPlayer[nPlayer].teamIdPal) : playerColorPalDefault(gPlayer[nPlayer].teamIdPal);
        viewDrawText(4, szName, 160, 125, -128, nPalette, 1, 1);
    }
}

void viewDrawPack(PLAYER *pPlayer, int x, int y)
{
    int packs[kPackMax];
    if (pPlayer->packItemTime)
    {
        int nPacks = 0;
        int width = 0;
        for (int i = 0; i < kPackMax; i++)
        {
            if (pPlayer->packSlots[i].curAmount)
            {
                packs[nPacks++] = i;
                width += tilesiz[gPackIcons[i]].x + 1;
            }
        }
        width /= 2;
        x -= width;
        for (int i = 0; i < nPacks; i++)
        {
            int nPack = packs[i];
            DrawStatSprite(2568, x+1, y-8);
            DrawStatSprite(2568, x+1, y-6);
            DrawStatSprite(gPackIcons[nPack], x+1, y+1);
            if (nPack == pPlayer->packItemId)
                DrawStatMaskedSprite(2559, x+1, y+1);
            int nShade;
            if (pPlayer->packSlots[nPack].isActive)
                nShade = 4;
            else
                nShade = 24;
            DrawStatNumber("%3d", pPlayer->packSlots[nPack].curAmount, 2250, x-4, y-13, nShade, 0);
            x += tilesiz[gPackIcons[nPack]].x + 1;
        }
    }
}

void DrawPackItemInStatusBar(PLAYER *pPlayer, int x, int y, int x2, int y2, int nStat)
{
    if (pPlayer->packItemId < 0) return;

    DrawStatSprite(gPackIcons[pPlayer->packItemId], x, y, 0, 0, nStat);
    DrawStatNumber("%3d", pPlayer->packSlots[pPlayer->packItemId].curAmount, 2250, x2, y2, 4, 0, nStat);
}

void DrawPackItemInStatusBar2(PLAYER *pPlayer, int x, int y, int x2, int y2, int nStat, int nScale)
{
    if (pPlayer->packItemId < 0) return;

    DrawStatMaskedSprite(gPackIcons2[pPlayer->packItemId].nTile, x, y+gPackIcons2[pPlayer->packItemId].nYOffs, 0, 0, nStat, gPackIcons2[pPlayer->packItemId].nScale);
    DrawStatNumber("%3d", pPlayer->packSlots[pPlayer->packItemId].curAmount, kSBarNumberInv, x2, y2, 4, 0, nStat, nScale);
}

// NNBuild: whether player <p> takes no part in the match and has no place in
// the bar at the top: a spectator (-mp_spectating), or a host with no window
// (a server). The first player that plays is then the leftmost.
static bool viewPlayerWatchesOnly(int p)
{
    if (playerIsSpectator(p))
        return true;
    return p == connecthead && netScoreHostHeadless();
}

static int viewPlayersInBar(void)
{
    int n = 0;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (!viewPlayerWatchesOnly(p))
            n++;
    return n;
}

void viewDrawPlayerSlots(void)
{
    int const nPlayers = viewPlayersInBar();
    if (nPlayers <= 0)
        return;
    for (int nRows = (nPlayers - 1) / 4; nRows >= 0; nRows--)
    {
        for (int nCol = 0; nCol < 4; nCol++)
        {
            DrawStatSprite(2229, 40 + nCol * 80, 4 + nRows * 9, 16);
        }
    }
}

char gTempStr[128];

void viewDrawPlayerFrags(void)
{
    viewDrawPlayerSlots();
    for (int i = 0, p = connecthead; p >= 0; p = connectpoint2[p])
    {
        if (viewPlayerWatchesOnly(p))
            continue;   // NNBuild: no place in the bar
        int const nSlot = i++;
        int x = 80 * (nSlot & 3);
        int y = 9 * (nSlot / 4);
        int col = playerColorPalDefault(gPlayer[p].teamIdPal);
        char* name = gProfile[p].name;
        if ((gProfile[p].skill == 2) || (gGameOptions.uNetGameFlags&kNetGameFlagSkillIssue))
            sprintf(gTempStr, "%s", name);
        else
            sprintf(gTempStr, "%s [%d]", name, gProfile[p].skill);
        Bstrupr(gTempStr);
        viewDrawText(4, gTempStr, x + 4, y + 1, -128, col, 0, 0);
        sprintf(gTempStr, "%2d", gPlayer[p].fragCount);
        viewDrawText(4, gTempStr, x + 76, y + 1, -128, col, 2, 0);
    }
}

void viewDrawPlayerFlags(void)
{
    viewDrawPlayerSlots();
    for (int i = 0, p = connecthead; p >= 0; p = connectpoint2[p])
    {
        if (viewPlayerWatchesOnly(p))
            continue;   // NNBuild: no place in the bar
        int const nSlot = i++;
        int x = 80 * (nSlot & 3);
        int y = 9 * (nSlot / 4);
        int col = playerColorPalDefault(gPlayer[p].teamIdPal);
        char* name = gProfile[p].name;
        if ((gProfile[p].skill == 2) || (gGameOptions.uNetGameFlags&kNetGameFlagSkillIssue))
            sprintf(gTempStr, "%s", name);
        else
            sprintf(gTempStr, "%s [%d]", name, gProfile[p].skill);
        Bstrupr(gTempStr);
        viewDrawText(4, gTempStr, x + 4, y + 1, -128, col, 0, 0);

        sprintf(gTempStr, "F");
        x += 76;
        if (gPlayer[p].hasFlag & 2)
        {
            viewDrawText(4, gTempStr, x, y + 1, -128, playerColorPalDefault(1), 2, 0);
            x -= 6;
        }

        if (gPlayer[p].hasFlag & 1)
            viewDrawText(4, gTempStr, x, y + 1, -128, playerColorPalDefault(0), 2, 0);
    }
}

void viewDrawCtfHudVanilla(ClockTicks arg, int yOffset)
{
    int x = 1, y = 1 + yOffset;
    if (gPlayerScoreTicks[0] == 0 || ((int)totalclock & 8))
    {
        viewDrawText(0, "BLUE", x, y, -128, kFlagBluePal, 0, 0, 256);
        gPlayerScoreTicks[0] = gPlayerScoreTicks[0] - arg;
        if (gPlayerScoreTicks[0] < 0)
            gPlayerScoreTicks[0] = 0;
        sprintf(gTempStr, "%-3d", gPlayerScores[0]);
        viewDrawText(0, gTempStr, x, y + 10, -128, kFlagBluePal, 0, 0, 256);
    }
    x = 319;
    if (gPlayerScoreTicks[1] == 0 || ((int)totalclock & 8))
    {
        viewDrawText(0, "RED", x, y, -128, kFlagRedPal, 2, 0, 512);
        gPlayerScoreTicks[1] = gPlayerScoreTicks[1] - arg;
        if (gPlayerScoreTicks[1] < 0)
            gPlayerScoreTicks[1] = 0;
        sprintf(gTempStr, "%3d", gPlayerScores[1]);
        viewDrawText(0, gTempStr, x, y + 10, -128, kFlagRedPal, 2, 0, 512);
    }
}

void flashTeamScore(ClockTicks arg, int team, bool show)
{
    dassert(0 == team || 1 == team); // 0: blue, 1: red

    if (gPlayerScoreTicks[team] == 0 || ((int)totalclock & 8))
    {
        gPlayerScoreTicks[team] = gPlayerScoreTicks[team] - arg;
        if (gPlayerScoreTicks[team] < 0)
            gPlayerScoreTicks[team] = 0;

        if (show)
            DrawStatNumber("%d", gPlayerScores[team], kSBarNumberInv, 290+xscalectfhud, team ? 125 : 90, 0, playerColorPalSprite(team), 512, 65536 * 0.75);
    }
}

void viewDrawCtfHud(ClockTicks arg)
{
    if (gViewSize == 0)
    {
        flashTeamScore(arg, 0, false);
        flashTeamScore(arg, 1, false);
        return;
    }

    bool blueFlagTaken = false;
    bool redFlagTaken = false;
    int blueFlagCarrierColor = 0;
    int redFlagCarrierColor = 0;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        if ((gPlayer[p].hasFlag & 1) != 0)
        {
            blueFlagTaken = true;
            blueFlagCarrierColor = playerColorPalSprite(gPlayer[p].teamId);
        }
        if ((gPlayer[p].hasFlag & 2) != 0)
        {
            redFlagTaken = true;
            redFlagCarrierColor = playerColorPalSprite(gPlayer[p].teamId);
        }
    }

    bool meHaveBlueFlag = gMe->hasFlag & 1;
    DrawStatMaskedSprite(meHaveBlueFlag ? 3558 : 3559, 320+xscalectfhud, 75, 0, playerColorPalSprite(0), 512, 65536 * 0.35);
    if (gBlueFlagDropped)
        DrawStatMaskedSprite(2332, 305+xscalectfhud, 83, 0, playerColorPalSprite(0), 512, 65536);
    else if (blueFlagTaken)
        DrawStatMaskedSprite(4097, 307+xscalectfhud, 77, 0, blueFlagCarrierColor, 512, 65536);
    flashTeamScore(arg, 0, true);

    bool meHaveRedFlag = gMe->hasFlag & 2;
    DrawStatMaskedSprite(meHaveRedFlag ? 3558 : 3559, 320+xscalectfhud, 110, 0, playerColorPalSprite(1), 512, 65536 * 0.35);
    if (gRedFlagDropped)
        DrawStatMaskedSprite(2332, 305+xscalectfhud, 117, 0, playerColorPalSprite(1), 512, 65536);
    else if (redFlagTaken)
        DrawStatMaskedSprite(4097, 307+xscalectfhud, 111, 0, redFlagCarrierColor, 512, 65536);
    flashTeamScore(arg, 1, true);
}

void viewDrawKillMsg(ClockTicks arg)
{
    if (gKillMsg == 0)
        return;

    const char bShowKillerMsg = (gPlayerKillMsgTicks > 0) && (gPlayerLastVictim >= 0) && (gPlayerLastVictim < kMaxPlayers);
    const char bShowVictimMsg = (gPlayerKillMsgTicks > 0) && (gPlayerLastKiller >= 0) && (gPlayerLastKiller < kMaxPlayers);
    if (!bShowKillerMsg && !bShowVictimMsg)
        return;

    int nPal;
    char buffer[128] = "";
    if (bShowVictimMsg)
    {
        nPal = playerColorPalMessage(gPlayer[gPlayerLastKiller].teamId);
        sprintf(buffer, "Killed by %s", gProfile[gPlayerLastKiller].name);
        COLORSTR colorStr = {nPal, 0, {10, 127}, {-1, -1}};
        viewDrawText(0, buffer, 160, 137, -128, 0, 1, 1, 0, 0, &colorStr);
    }
    else if (bShowKillerMsg)
    {
        nPal = playerColorPalMessage(gPlayer[gPlayerLastVictim].teamId);
        sprintf(buffer, "Killed %s", gProfile[gPlayerLastVictim].name);
        COLORSTR colorStr = {nPal, 0, {7, 127}, {-1, -1}};
        viewDrawText(0, buffer, 160, 137, -128, 0, 1, 1, 0, 0, &colorStr);
    }
    gPlayerKillMsgTicks = gPlayerKillMsgTicks - arg;
    if (gPlayerKillMsgTicks <= 0)
        playerResetKillMsg();
}

void viewDrawMultiKill(ClockTicks arg)
{
    if (gMultiKill == 0)
        return;

    int nY = 40;
    if (gGameOptions.nGameType != kGameTypeSinglePlayer) // offset for multiplayer stats bar
    {
        for (int nRows = (viewPlayersInBar() - 1) / 4; nRows >= 0; nRows--)
        {
            nY += 5;
        }
    }
    const char bShowMultiKill = (gFrameClock - gMultiKillsTicks[gMe->nPlayer]) < (int)(kTicRate * 1.5); // show multi kill message for 1.5 seconds
    if (bShowMultiKill)
    {
        const int nPalette = playerColorPalMultiKill(gMe->teamId);
        if ((int)totalclock & 16) // flash multi kill message
            return;
        switch (gMultiKillsFrags[gMe->nPlayer])
        {
            case 0:
            case 1:
                break;
            case 2:
                viewDrawText(0, "Double Kill!", 160, nY, -128, nPalette, 1, 1);
                break;
            case 3:
                viewDrawText(0, "Multi Kill!", 160, nY, -128, nPalette, 1, 1);
                break;
            case 4:
                viewDrawText(0, "ULTRA KILL!!", 160, nY, -128, nPalette, 1, 1);
                break;
            default:
                viewDrawText(0, "M O N S T E R  K I L L !!!", 160, nY, -128, nPalette, 1, 1);
                break;
        }
    }
    else if ((gAnnounceKillingSpreeTicks > 0) && (gAnnounceKillingSpreePlayer < kMaxPlayers)) // announce player's kill streak
    {
        const int nPalette = playerColorPalMultiKill(gPlayer[gAnnounceKillingSpreePlayer].teamId);
        char buffer[128] = "";
        switch (gMultiKillsFrags[gAnnounceKillingSpreePlayer])
        {
            case 0:
            case 1:
            case 2:
            case 3:
            case 4:
                return;
            case 5:
            case 6:
            case 7:
            case 8:
            case 9:
                sprintf(buffer, "%s is on a killing spree!", gProfile[gAnnounceKillingSpreePlayer].name); // 5-9
                break;
            case 10:
            case 11:
            case 12:
            case 13:
            case 14:
                sprintf(buffer, "%s is on a rampage!", gProfile[gAnnounceKillingSpreePlayer].name); // 10-14
                break;
            case 15:
            case 16:
            case 17:
            case 18:
            case 19:
                sprintf(buffer, "%s is dominating!", gProfile[gAnnounceKillingSpreePlayer].name); // 15-19
                break;
            case 20:
            case 21:
            case 22:
            case 23:
            case 24:
                sprintf(buffer, "%s is unstoppable!", gProfile[gAnnounceKillingSpreePlayer].name); // 20-24
                break;
            default:
                sprintf(buffer, "%s is Godlike!", gProfile[gAnnounceKillingSpreePlayer].name); // 25+
                break;
        }
        uint8_t nAlpha = 0;
        if (gAnnounceKillingSpreeTicks <= 255)
        {
            if (videoGetRenderMode() != REND_CLASSIC) // high quality fade
                nAlpha = 255 - (int)gAnnounceKillingSpreeTicks;
            else
                nAlpha = ClipLow(100 - (int)gAnnounceKillingSpreeTicks, 0);
        }
        viewDrawText(0, buffer, 160, nY, -128, nPalette, 1, 1, 0, nAlpha);
        gAnnounceKillingSpreeTicks = gAnnounceKillingSpreeTicks - arg;
        if (gAnnounceKillingSpreeTicks <= 0) // reset currently announced kill streak
            playerResetAnnounceKillingSpree();
    }
}

void viewDrawWinner(const char *pString, int nPal)
{
    static char buffer[kMaxMessageTextLength] = "";
    static COLORSTR colorStr = {0, 0, {0, 0}, {0, 0}}; // set info for coloring sub-strings within string

    if (pString)
    {
        int nColorPart = 0;
        int nColorOffsets[4] = {-1, -1, -1, -1}; // stores 4 points in string where color is to be set for player names/flags
        strncpy(buffer, pString, kMaxMessageTextLength);
        size_t nLength = strnlen(buffer, kMaxMessageTextLength);

        for (size_t i = 0; i < nLength; i++)
        {
            if (buffer[i] != '\r') // this is the start/stop flag used to detect color offsets
                continue;
            Bmemmove((void *)&buffer[i], (void *)&buffer[i + 1], nLength - i); // remove \r character from string
            if (nColorPart < 4)
            {
                nColorOffsets[nColorPart] = i;
                nColorPart++;
            }
        }

        if ((nColorPart != 2) && (nColorPart != 4)) // something went very wrong, don't color message
            nColorOffsets[0] = nColorOffsets[1] = nColorOffsets[2] = nColorOffsets[3] = -1;

        colorStr = {nPal, 0, {nColorOffsets[0], nColorOffsets[1]}, {nColorOffsets[2], nColorOffsets[3]}}; // set info for coloring sub-strings within string
    }

    if (!gPlayerRoundEnding)
        return;

    if ((int)totalclock & 64) // flash winner
        return;

    int nY = 40;
    if (gGameOptions.nGameType != kGameTypeSinglePlayer) // offset for multiplayer stats bar
    {
        for (int nRows = (viewPlayersInBar() - 1) / 4; nRows >= 0; nRows--)
        {
            nY += 5;
        }
    }

    viewDrawText(0, buffer, 160, nY, -128, 0, 1, 1, 0, 0, &colorStr);
    return;
}

void viewDrawSecret(void)
{
    static int nLastTick = 0;
    if (gGameOptions.nGameType != kGameTypeSinglePlayer || gSecretStyle < 3)
        return;
    if (gSecretStyle == 3)
    {
        nLastTick = (int)gFrameClock;
        gSecretStyle = 4;
    }
    if (klabs((int)gFrameClock - nLastTick) < (kTicRate<<1))
    {
        viewDrawText(0, "You've found a secret!", 160, 50, -128, 2, 1, 1, 0, 0);
        return;
    }
    gSecretStyle = 2;
    return;
}

void UpdateStatusBar(ClockTicks arg)
{
    PLAYER *pPlayer = gView;
    XSPRITE *pXSprite = pPlayer->pXSprite;

    const int nPalette = playerColorPalHud(pPlayer->teamId);

    if (gViewSize < 0) return;

    char bDrawWeaponHud = gShowWeaponSelect && !VanillaMode();
    if (bDrawWeaponHud && (gViewSize > 3)) // if hud size above 3, draw weapon select bar behind hud
    {
        viewDrawWeaponSelect(pPlayer, pXSprite);
        bDrawWeaponHud = 0;
    }

    if (gViewSize == 1)
    {
        DrawStatMaskedSprite(2169, 12-xscalehud, 195, 0, 0, 256, (int)(65536*0.56));
        if (pXSprite->health >= (gHealthBlink && !VanillaMode() ? 16<<4 : 16) || ((int)totalclock&16) || pXSprite->health == 0)
        {
            DrawStatNumber("%d", pXSprite->health>>4, kSBarNumberHealth, 28-xscalehud, 187, 0, 0, 256);
        }
        if (pPlayer->armor[1])
        {
            DrawStatMaskedSprite(2578, 70-xscalehud, 186, 0, 0, 256, (int)(65536*0.5));
            DrawStatNumber("%3d", pPlayer->armor[1]>>4, kSBarNumberArmor2, 83-xscalehud, 187, 0, 0, 256, (int)(65536*0.65));
        }
        if (pPlayer->armor[0])
        {
            DrawStatMaskedSprite(2586, 112-xscalehud, 195, 0, 0, 256, (int)(65536*0.5));
            DrawStatNumber("%3d", pPlayer->armor[0]>>4, kSBarNumberArmor1, 125-xscalehud, 187, 0, 0, 256, (int)(65536*0.65));
        }
        if (pPlayer->armor[2])
        {
            DrawStatMaskedSprite(2602, 155-xscalehud, 196, 0, 0, 256, (int)(65536*0.5));
            DrawStatNumber("%3d", pPlayer->armor[2]>>4, kSBarNumberArmor3, 170-xscalehud, 187, 0, 0, 256, (int)(65536*0.65));
        }

        DrawPackItemInStatusBar2(pPlayer, 225+xscalehud, 194, 240+xscalehud, 187, 512, (int)(65536*0.7));

        if (pPlayer->curWeapon && pPlayer->weaponAmmo != -1)
        {
            int num = pPlayer->ammoCount[pPlayer->weaponAmmo];
            if (pPlayer->weaponAmmo == 6)
                num /= 10;
            if ((unsigned int)gAmmoIcons[pPlayer->weaponAmmo].nTile < kMaxTiles)
                DrawStatMaskedSprite(gAmmoIcons[pPlayer->weaponAmmo].nTile, 304+xscalehud, 192+gAmmoIcons[pPlayer->weaponAmmo].nYOffs,
                    0, 0, 512, gAmmoIcons[pPlayer->weaponAmmo].nScale);
            DrawStatNumber("%3d", num, kSBarNumberAmmo, 267+xscalehud, 187, 0, 0, 512);
        }

        if (gGameOptions.nGameType <= kGameTypeCoop) // don't show keys for bloodbath/teams as all players have every key
        {
            int nKeys = 5;
            for (int i = 0; i < 6; i++)
            {
                if (!pPlayer->hasKey[i+1])
                    continue;
                DrawStatSprite(2220+i, (260+10*nKeys)+xscalehud, 170, 0, 0, 512);
                nKeys--;
            }
        }

        if (pPlayer->throwPower && pXSprite->health > 0)
            TileHGauge(2260, 124, 175-10, pPlayer->throwPower, 65536);
        else
            viewDrawPack(pPlayer, 166, 200-tilesiz[2201].y/2-30);
        viewDrawStats(pPlayer, 2-xscalestats, 140);
        viewDrawDamage(pPlayer);
        viewDrawSpeed();
        viewDrawPowerUps(pPlayer);
    }
    else if (gViewSize <= 3)
    {
        if (pPlayer->throwPower && pXSprite->health > 0)
            TileHGauge(2260, 124, 175, pPlayer->throwPower, 65536);
        else
            viewDrawPack(pPlayer, 166, 200-tilesiz[2201].y/2);
    }
    if ((gViewSize == 2) || (gViewSize == 3))
    {
        const char bKeyHolder = (gViewSize == 3); // if hud size 3, use custom key holder attached to health/ammo hud tile
        if (bKeyHolder)
            DrawStatSprite(9294, (37/2)+(34-xscalehud), 187, 16, nPalette, 256); // use key holder hud tile from notblood.pk3/TILES099.ART
        else
            DrawStatSprite(2201, 34-xscalehud, 187, 16, nPalette, 256);
        if (pXSprite->health >= (gHealthBlink && !VanillaMode() ? 16<<4 : 16) || ((int)totalclock&16) || pXSprite->health == 0)
        {
            DrawStatNumber("%3d", pXSprite->health>>4, 2190, 8-xscalehud, 183, 0, 0, 256);
        }
        if (pPlayer->curWeapon && pPlayer->weaponAmmo != -1)
        {
            int num = pPlayer->ammoCount[pPlayer->weaponAmmo];
            if (pPlayer->weaponAmmo == 6)
                num /= 10;
            DrawStatNumber("%3d", num, 2240, 42-xscalehud, 183, 0, 0, 256);
        }
        DrawStatSprite(2173, 284+xscalehud, 187, 16, nPalette, 512);
        if (pPlayer->armor[1])
        {
            TileHGauge(2207, 250+xscalehud, 175, pPlayer->armor[1], 3200, 512);
            DrawStatNumber("%3d", pPlayer->armor[1]>>4, 2230, 255+xscalehud, 178, 0, 0, 512);
        }
        if (pPlayer->armor[0])
        {
            TileHGauge(2209, 250+xscalehud, 183, pPlayer->armor[0], 3200, 512);
            DrawStatNumber("%3d", pPlayer->armor[0]>>4, 2230, 255+xscalehud, 186, 0, 0, 512);
        }
        if (pPlayer->armor[2])
        {
            TileHGauge(2208, 250+xscalehud, 191, pPlayer->armor[2], 3200, 512);
            DrawStatNumber("%3d", pPlayer->armor[2]>>4, 2230, 255+xscalehud, 194, 0, 0, 512);
        }
        DrawPackItemInStatusBar(pPlayer, 286+xscalehud, 186, 302+xscalehud, 183, 512);

        if (bKeyHolder)
        {
            for (int i = 0; i < 6; i++)
            {
                const int nTile = 2220+i;
                int x, y;
                x = 75+(i>>1)*11;
                x -= xscalehud;
                if (i&1)
                    y = 200-8;
                else
                    y = 200-19;
                if (pPlayer->hasKey[i+1])
                    DrawStatSprite(nTile, x, y, 0, 0, 256);
                else
                    DrawStatSprite(nTile, x, y, 40, 5, 256);
            }
        }
        else if (gGameOptions.nGameType <= kGameTypeCoop) // don't show keys for bloodbath/teams as all players have every key
        {
            for (int i = 0; i < 6; i++)
            {
                int nTile = 2220+i;
                int x, nStat = 0;
                int y = 200-6;
                if (i&1)
                {
                    x = 320-(78+(i>>1)*10);
                    x += xscalehud;
                    nStat |= 512;
                }
                else
                {
                    x = 73+(i>>1)*10;
                    x -= xscalehud;
                    nStat |= 256;
                }

                if (pPlayer->hasKey[i+1])
                    DrawStatSprite(nTile, x, y, 0, 0, nStat);
#if 0
                else
                    DrawStatSprite(nTile, x, y, 40, 5, nStat);
#endif
            }
        }
        viewDrawStats(pPlayer, 2-xscalestats, 140);
        viewDrawDamage(pPlayer);
        viewDrawSpeed();
        viewDrawPowerUps(pPlayer);
    }
    else if (gViewSize > 3)
    {
        viewDrawPack(pPlayer, 160, 200-tilesiz[2200].y);
        if (!gHudCompetitiveMode || (gViewSize != 4))
            DrawStatMaskedSprite(2200, 160, 172, 16, nPalette);
        DrawPackItemInStatusBar(pPlayer, 265, 186, 260, 172);
        if (pXSprite->health >= (gHealthBlink && !VanillaMode() ? 16<<4 : 16) || ((int)totalclock&16) || pXSprite->health == 0)
        {
            DrawStatNumber("%3d", pXSprite->health>>4, 2190, 86, 183, 0, 0);
        }
        if (pPlayer->curWeapon && pPlayer->weaponAmmo != -1)
        {
            int num = pPlayer->ammoCount[pPlayer->weaponAmmo];
            if (pPlayer->weaponAmmo == 6)
                num /= 10;
            DrawStatNumber("%3d", num, 2240, 216, 183, 0, 0);
        }
        for (int i = 9; i >= 1; i--)
        {
            int x = 135+((i-1)/3)*23;
            int y = 182+((i-1)%3)*6;
            int num = pPlayer->ammoCount[i];
            if (i == 6)
                num /= 10;
            if (i == pPlayer->weaponAmmo)
            {
                DrawStatNumber("%3d", num, 2230, x, y, -128, 10);
            }
            else
            {
                DrawStatNumber("%3d", num, 2230, x, y, 32, 10);
            }
        }

        if (pPlayer->weaponAmmo == 10)
        {
            DrawStatNumber("%2d", pPlayer->ammoCount[10], 2230, 291, 194, -128, 10);
        }
        else
        {
            DrawStatNumber("%2d", pPlayer->ammoCount[10], 2230, 291, 194, 32, 10);
        }

        if (pPlayer->weaponAmmo == 11)
        {
            DrawStatNumber("%2d", pPlayer->ammoCount[11], 2230, 309, 194, -128, 10);
        }
        else
        {
            DrawStatNumber("%2d", pPlayer->ammoCount[11], 2230, 309, 194, 32, 10);
        }

        if (pPlayer->armor[1])
        {
            TileHGauge(2207, 44, 174, pPlayer->armor[1], 3200);
            DrawStatNumber("%3d", pPlayer->armor[1]>>4, 2230, 50, 177, 0, 0);
        }
        if (pPlayer->armor[0])
        {
            TileHGauge(2209, 44, 182, pPlayer->armor[0], 3200);
            DrawStatNumber("%3d", pPlayer->armor[0]>>4, 2230, 50, 185, 0, 0);
        }
        if (pPlayer->armor[2])
        {
            TileHGauge(2208, 44, 190, pPlayer->armor[2], 3200);
            DrawStatNumber("%3d", pPlayer->armor[2]>>4, 2230, 50, 193, 0, 0);
        }
        if (!gHudCompetitiveMode)
        {
            sprintf(gTempStr, "v%s", VanillaMode() ? "1.21" : GetVersionString());
            viewDrawText(3, gTempStr, 20, 191, 32, 0, 1, 0);
        }

        for (int i = 0; i < 6; i++)
        {
            int nTile = 2220+i;
            int x = 73+(i&1)*173;
            int y = 171+(i>>1)*11;
            if (pPlayer->hasKey[i+1])
                DrawStatSprite(nTile, x, y);
            else
                DrawStatSprite(nTile, x, y, 40, 5);
        }
        if (!gHudCompetitiveMode || (gViewSize != 4))
        {
            DrawStatMaskedSprite(2202, 118, 185, pPlayer->isRunning ? 16 : 40);
            DrawStatMaskedSprite(2202, 201, 185, pPlayer->isRunning ? 16 : 40);
        }
        if (pPlayer->throwPower && pXSprite->health > 0)
        {
            TileHGauge(2260, 124, 175, pPlayer->throwPower, 65536);
        }
        viewDrawStats(pPlayer, 2-xscalestats, 140-yscalestats);
        viewDrawDamage(pPlayer);
        viewDrawSpeed();
        viewDrawPowerUps(pPlayer);
    }

    if (bDrawWeaponHud) // draw weapon select bar over hud
        viewDrawWeaponSelect(pPlayer, pXSprite);

    if (gWeaponRadialMenuState > 0) // draw weapon radial menu over hud
        viewDrawWeaponRadialMenu(pPlayer, pXSprite, nPalette);

    if (gGameOptions.nGameType == kGameTypeSinglePlayer)
    {
        viewDrawSecret();
        return;
    }

    if (gGameOptions.nGameType >= kGameTypeBloodBath)
    {
        viewDrawKillMsg(arg);
        if (gPlayerRoundEnding) // let winner message override multikill message
            viewDrawWinner();
        else
            viewDrawMultiKill(arg);
    }

    if (gGameOptions.nGameType == kGameTypeTeams)
    {
        if (VanillaMode())
        {
            viewDrawCtfHudVanilla(arg, 0);
        }
        else
        {
            if (!gTeamsScoreStyle)
            {
                int nY = 0;
                for (int nRows = (viewPlayersInBar() - 1) / 4; nRows >= 0; nRows--)
                {
                    nY += 9;
                }
                viewDrawCtfHudVanilla(arg, nY);
            }
            else
                viewDrawCtfHud(arg);
            viewDrawPlayerFlags();
        }
    }
    else
    {
        viewDrawPlayerFrags();
    }
}

// NNBuild: the player list held on Show_Scoreboard (Backslash by default), the
// Blood form of Duke's G_ShowScores. It only reads the game: drawing it
// changes nothing that the players' computers keep in step.
static bool viewScoreInMatch(int nPlayer)
{
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p == nPlayer)
            return true;
    return false;
}

// NNBuild: the players a score table lists into nRows[] (room for
// kMaxPlayers); returns how many. Players in the match, then players who have
// left (their name stays, so their last score shows), each part in slot
// order; *pPlaying: how many are in the match (glue/nnbscore.h). Places nobody
// has taken, spectators and a host without a window, which do not play, are
// left out. Used by the scoreboard during the match and by the table at its
// end (CKillMgr::Draw, endgame.cpp).
int viewScoreRows(int *nRows, int *pPlaying)
{
    int nDummy;
    return NNB_ScoreOrder(
        kMaxPlayers, [](int i) { return !viewPlayerWatchesOnly(i) && (viewScoreInMatch(i) || gProfile[i].name[0] != 0); },
        [](int i) { return viewScoreInMatch(i); }, nRows, pPlaying ? pPlaying : &nDummy);
}

// A name in the list: at most 14 letters, in capitals as on the frag bar.
static const char *viewScoreName(int nPlayer, char *pBuf)
{
    Bstrncpyz(pBuf, gProfile[nPlayer].name, 15);
    Bstrupr(pBuf);
    return pBuf;
}

void viewDrawScoreboard(void)
{
    if (gGameOptions.nGameType == kGameTypeSinglePlayer)
        return;

    int const kScoreFont = 4;   // the font of the frag bar, which takes the player colours
    bool const bCoop = gGameOptions.nGameType == kGameTypeCoop;
    int nRows[kMaxPlayers], nPlaying;
    int const nCount = viewScoreRows(nRows, &nPlaying);
    // (A list of one. Alone in the match after the others left, a player still
    // sees them, below the line.)
    if (nCount < 2)
        return;
    int const nLeftGap = nCount > nPlaying ? 13 : 0;

    int const x0 = 28;            // #
    int const xName = x0 + 12;
    int const xA = x0 + 96;       // FRAGS / HEALTH
    int const xB = x0 + 130;      // DEATHS / ARMOR
    int const xC = x0 + 168;      // NEMESIS
    int const xPing = x0 + (gGameOptions.nGameType == kGameTypeCoop ? 176 : 240);
    int y = 52;
    int const nRowH = 9;
    bool const bTeams = gGameOptions.nGameType == kGameTypeTeams;

    viewDrawText(1, levelGetTitle(), 160, y - 22, -128, 0, 1, 1);

    NNB_ScoreBackdrop(2229, x0 - 6, y - 4, xPing + 28, y + 11 + nRowH * nCount + nLeftGap + ((bCoop || bTeams) ? 11 : 1));

    int const nHead = 5;   // pal of the headings
    // (this font has no "#": the numbers have no heading)
    viewDrawText(kScoreFont, "NAME", xName, y, -128, nHead, 0, 1);
    viewDrawText(kScoreFont, bCoop ? "HEALTH" : "FRAGS", xA, y, -128, nHead, 0, 1);
    viewDrawText(kScoreFont, bCoop ? "ARMOR" : "DEATHS", xB, y, -128, nHead, 0, 1);
    if (!bCoop)
        viewDrawText(kScoreFont, "NEMESIS", xC, y, -128, nHead, 0, 1);
    viewDrawText(kScoreFont, "PING", xPing, y, -128, nHead, 0, 1);
    y += 11;

    char buffer[32];
    for (int r = 0; r < nCount; r++, y += nRowH)
    {
        int const i = nRows[r];
        if (r == nPlaying)
        {
            NNB_ScoreRule(x0 - 4, xPing + 26, y);
            viewDrawText(kScoreFont, NNB_SCORE_LEFT_TITLE, x0, y + 3, -128, nHead, 0, 1);
            y += nLeftGap;
        }
        PLAYER *pPlayer = &gPlayer[i];
        bool const bPresent = viewScoreInMatch(i);

        sprintf(buffer, "%d", r + 1);
        viewDrawText(kScoreFont, buffer, x0, y, -128, 0, 0, 1);
        viewDrawText(kScoreFont, viewScoreName(i, buffer), xName, y, -128, playerColorPalDefault(pPlayer->teamIdPal), 0, 1);

        bool const bSpectator = playerIsSpectator(i);
        if (bSpectator) // takes no part (-mp_spectating)
        {
            viewDrawText(kScoreFont, "SPECTATOR", xA, y, -128, 0, 0, 1);
        }
        else if (bCoop)
        {
            if (bPresent && pPlayer->pXSprite)
            {
                sprintf(buffer, "%d", pPlayer->pXSprite->health >> 4);
                viewDrawText(kScoreFont, buffer, xA, y, -128, 0, 0, 1);
                // body, fire and spirit armor
                sprintf(buffer, "%d/%d/%d", pPlayer->armor[0] >> 4, pPlayer->armor[1] >> 4, pPlayer->armor[2] >> 4);
                viewDrawText(kScoreFont, buffer, xB, y, -128, 0, 0, 1);
            }
            else
            {
                viewDrawText(kScoreFont, "N/A", xA, y, -128, 0, 0, 1);
                viewDrawText(kScoreFont, "N/A", xB, y, -128, 0, 0, 1);
            }
        }
        else
        {
            // Deaths: how often the other players have killed this one, and
            // how often it killed itself. Nemesis: who killed it most.
            int const nSelf = pPlayer->fragInfo[playerColumn(i)] < 0 ? -pPlayer->fragInfo[playerColumn(i)] : 0;
            int nDeaths = nSelf, nNemesis = -1, nNemesisKills = 0;
            for (int k = 0; k < kMaxPlayers; k++)
            {
                if (k == i)
                    continue;
                int const n = gPlayer[k].fragInfo[playerColumn(i)];
                if (n > 0)
                    nDeaths += n;
                if (n > nNemesisKills)
                {
                    nNemesisKills = n;
                    nNemesis = k;
                }
            }

            sprintf(buffer, "%d", pPlayer->fragCount);
            viewDrawText(kScoreFont, buffer, xA, y, -128, 0, 0, 1);
            sprintf(buffer, "%d", nDeaths);
            viewDrawText(kScoreFont, buffer, xB, y, -128, 0, 0, 1);
            if (nSelf > nNemesisKills)
                viewDrawText(kScoreFont, "THEMSELF!", xC, y, -128, 0, 0, 1);
            else if (nNemesis >= 0)
                viewDrawText(kScoreFont, viewScoreName(nNemesis, buffer), xC, y, -128, playerColorPalDefault(gPlayer[nNemesis].teamIdPal), 0, 1);
            else
                viewDrawText(kScoreFont, "NOBODY", xC, y, -128, 0, 0, 1);
        }

        if (i == connecthead)
            viewDrawText(kScoreFont, "HOST", xPing, y, -128, nHead, 0, 1);
        else if (!bPresent)
            viewDrawText(kScoreFont, "LEFT", xPing, y, -128, 0, 0, 1);
        else
        {
            int const nPing = netScorePing(i);
            if (nPing < 0)
                strcpy(buffer, "...");
            else
                sprintf(buffer, "%d", nPing);
            viewDrawText(kScoreFont, buffer, xPing, y, -128, 0, 0, 1);
        }
    }

    if (bCoop)
    {
        sprintf(buffer, "KILLS %d/%d  SECRETS %d/%d", gKillMgr.at4, gKillMgr.at0,
                gSecretMgr.nNormalSecretsFound, gSecretMgr.nAllSecrets);
        viewDrawText(kScoreFont, buffer, x0, y + 2, -128, nHead, 0, 1);
    }
    else if (bTeams)
    {
        sprintf(buffer, "BLUE %d   RED %d", gPlayerScores[0], gPlayerScores[1]);
        viewDrawText(kScoreFont, buffer, x0, y + 2, -128, nHead, 0, 1);
    }
}

void viewPrecacheTiles(void)
{
    tilePrecacheTile(2173, 0);
    tilePrecacheTile(2200, 0);
    tilePrecacheTile(2201, 0);
    tilePrecacheTile(2202, 0);
    tilePrecacheTile(2207, 0);
    tilePrecacheTile(2208, 0);
    tilePrecacheTile(2209, 0);
    tilePrecacheTile(2229, 0);
    tilePrecacheTile(2260, 0);
    tilePrecacheTile(2559, 0);
    tilePrecacheTile(2169, 0);
    tilePrecacheTile(2578, 0);
    tilePrecacheTile(2586, 0);
    tilePrecacheTile(2602, 0);
    tilePrecacheTile(kHudFullBackTile, 0);
    for (int i = 0; i < 10; i++)
    {
        tilePrecacheTile(2190 + i, 0);
        tilePrecacheTile(2230 + i, 0);
        tilePrecacheTile(2240 + i, 0);
        tilePrecacheTile(2250 + i, 0);
        tilePrecacheTile(kSBarNumberHealth + i, 0);
        tilePrecacheTile(kSBarNumberAmmo + i, 0);
        tilePrecacheTile(kSBarNumberInv + i, 0);
        tilePrecacheTile(kSBarNumberArmor1 + i, 0);
        tilePrecacheTile(kSBarNumberArmor2 + i, 0);
        tilePrecacheTile(kSBarNumberArmor3 + i, 0);
    }
    for (int i = 0; i < 6; i++)
    {
        tilePrecacheTile(kSBarNegative + i, 0);
    }
    for (int i = 0; i < kPackMax; i++)
    {
        tilePrecacheTile(gPackIcons[i], 0);
        tilePrecacheTile(gPackIcons2[i].nTile, 0);
    }
    for (int i = 0; i < 6; i++)
    {
        tilePrecacheTile(2220 + i, 0);
        tilePrecacheTile(2552 + i, 0);
    }
    // pre-cache all notblood.pk3/TILES099.ART
    for (int i = 9287; i <= 9300; i++)
        tilePrecacheTile(i, 0);
}

int *lensTable;

int gZoom = 1024;

int dword_172CE0[16][3];

// Some shareware installations define the Tesla and ecto projectiles
// without any pixels. The sprite height also sets the collision envelope.
// Supply a small glow only for an absent tile, after all user art and DEFs.
static void ensureMissileTile(int type, int width, int height, int r, int g, int b)
{
    int const pic = missileInfo[type - kMissileBase].picnum;
    if (tilesiz[pic].x || tilesiz[pic].y)
        return;

    auto const animation = picanm[pic];
    auto *pixels = (uint8_t *)tileCreate(pic, width, height);
    if (!pixels) return;
    picanm[pic] = animation;
    int const white = paletteGetClosestColor(255, 255, 255);
    int const bright = paletteGetClosestColor(r, g, b);
    int const rim = paletteGetClosestColor(r/2, g/2, b/2);
    for (int x = 0; x < width; ++x)
        for (int y = 0; y < height; ++y)
        {
            int const dx = (2*x + 1 - width)*16 / width;
            int const dy = (2*y + 1 - height)*16 / height;
            int const d = dx*dx + dy*dy;
            pixels[x*height+y] = d < 28 ? white : d < 98 ? bright : d < 215 ? rim : 255;
        }
}

void viewInit(void)
{
    ensureMissileTile(kMissileTeslaRegular, 15, 15, 76, 182, 255);
    ensureMissileTile(kMissileEctoSkull, 20, 32, 99, 245, 163);
    LOG_F(INFO, "Initializing status bar");
    InitStatusBar();
    FontSet(0, 4096, 0);
    FontSet(1, 4192, 1);
    FontSet(2, 4288, 1);
    FontSet(3, 4384, 1);
    FontSet(4, 4480, 0);

    DICTNODE *hLens = gSysRes.Lookup("LENS", "DAT");
    dassert(hLens != NULL);
    dassert(gSysRes.Size(hLens) == kLensSize * kLensSize * sizeof(int));

    lensTable = (int*)gSysRes.Lock(hLens);
#if B_BIG_ENDIAN == 1
    for (int i = 0; i < kLensSize*kLensSize; i++)
    {
        lensTable[i] = B_LITTLE32(lensTable[i]);
    }
#endif
    char *data = tileAllocTile(LENSBUFFER, kLensSize, kLensSize, 0, 0);
    memset(data, 255, kLensSize*kLensSize);
    gGameMessageMgr.SetState(gMessageState);
    gGameMessageMgr.SetCoordinates(1, 1);
    char nFont;
    if (gMessageFont == 0)
        nFont = 3;
    else
        nFont = 0;

    gGameMessageMgr.SetFont(nFont);
    gGameMessageMgr.SetMaxMessages(gMessageCount);
    gGameMessageMgr.SetMessageTime(gMessageTime);

    for (int i = 0; i < 16; i++)
    {
        dword_172CE0[i][0] = mulscale16(wrand(), 2048);
        dword_172CE0[i][1] = mulscale16(wrand(), 2048);
        dword_172CE0[i][2] = mulscale16(wrand(), 2048);
    }
    gViewMap.Init(0, 0, gZoom, 0, gFollowMap);

    g_frameDelay = calcFrameDelay(r_maxfps);

    bLoadScreenCrcMatch = tileGetCRC32(kLoadScreen) == kLoadScreenCRC;
}

inline int viewCalculateOffetRatio(int nRatio)
{
    const int ratios[] = {320, (int)((4. / 3.) / (16. / 10.) * 320.), (int)((4. / 3.) / (16. / 9.) * 320.), (int)((4. / 3.) / (21. / 9.) * 320.)}; // 4:3, 16:10, 16:9, 21:9
    if (nRatio >= (int)ARRAY_SIZE(ratios)) // if ratio selection is outside of array
        return 0;
    int nOffset = scale(0-(ratios[nRatio]>>1), ratios[nRatio]>>1, 266>>1); // scale position
    nOffset = scale(nOffset, xscale, yscale); // multiply by window ratio
    nOffset += ratios[nRatio]>>1; // offset to center
    if (nOffset > 0) // if ratio is beyond screen width
        return 0;
    return nOffset;
}

void viewUpdateHudRatio(void)
{
    const char bFullHud = (gViewSize > 3);
    xscalehud = xscalestats = yscalestats = xscalepowerups = 0;

    if (gHudRatio > 0)
        xscalehud = viewCalculateOffetRatio(gHudRatio-1);
    if (gLevelStats > 1)
        xscalestats = viewCalculateOffetRatio(gLevelStats-2);
    if (gLevelStats && bFullHud) // calculate level stats y position for full hud
    {
        const int kScreenRatio = scale(320, xscale, yscale);
        if ((gLevelStats == 2) || (kScreenRatio <= 300)) // adjust level stats y pos when resolution ratio is less than 16:10
            yscalestats = 30;
        else if ((gLevelStats == 3) || (kScreenRatio <= 330)) // adjust level stats y pos when resolution ratio is less than 16:10
            yscalestats = 10;
    }
    if (gPowerupDuration > 1)
        xscalepowerups = viewCalculateOffetRatio(gPowerupDuration-2);

    gPlayerMsg.xoffset = gGameMessageMgr.xoffset = gViewMap.xoffset = (gViewMode == 3 && gViewSize < 6) ? xscalehud : 0;

    if (gPowerupDuration)
        xscalectfhud = xscalepowerups;
    else if (gLevelStats)
        xscalectfhud = xscalestats;
    else
        xscalectfhud = xscalehud;
}

void viewUpdateSkyRatio(void)
{
    psky_t *pSky = tileSetupSky(0);
    if (!pSky)
        return;
    if (gFov > 75) // using a math curve, calculate the scale using the FOV
    {
        pSky->yscale = divscale16(fix16_from_int(gFov * gFov), fix16_from_float(1.f / 0.000177989f));
        pSky->yscale -= divscale16(fix16_from_int(gFov), fix16_from_float(1.f / 0.0241556f));
        pSky->yscale += fix16_from_float(1.81923f);
    }
    else
        pSky->yscale = 65536;
}

void viewUpdateWeatherRatio(void)
{
    gWeather.SetViewport(xdim, ydim, gViewX0, gViewX1, gViewY0, gViewY1, fix16_from_float(tanf(gFov * (PI / 360.f))), yxaspect);
}

// NNBuild: the rows of the bar of players at the top that the view (and the
// messages, which start at its top) was last sized for. The view was sized at
// a level start, a load or a change of screen size only: a player who came or
// went later changed the rows, and a player who joined a running match sized
// it before it knew the match was not a single-player game (no bar). The
// messages were then written over the bar.
static int s_viewBarRows = -1;

static int viewBarRows(void)
{
    const char bDrawFragsBg = (gGameOptions.nGameType != kGameTypeSinglePlayer) && (!VanillaMode() || gGameOptions.nGameType != kGameTypeTeams);
    return bDrawFragsBg ? (viewPlayersInBar() + 3) / 4 : 0;
}

void viewResizeView(int size)
{
    s_viewBarRows = viewBarRows();
    const char bDrawFragsBg = (gGameOptions.nGameType != kGameTypeSinglePlayer) && (!VanillaMode() || gGameOptions.nGameType != kGameTypeTeams);
    int xdimcorrect = ClipHigh(scale(ydim, 4, 3), xdim);
    gViewXCenter = xdim-xdim/2;
    gViewYCenter = ydim-ydim/2;
    xscale = divscale16(xdim, 320);
    xscalecorrect = divscale16(xdimcorrect, 320);
    yscale = divscale16(ydim, 200);
    xstep = divscale16(320, xdim);
    ystep = divscale16(200, ydim);
    gViewSize = ClipRange(size, 0, 9);
    if (gViewSize <= 4)
    {
        gViewX0 = 0;
        gViewX1 = xdim-1;
        gViewY0 = 0;
        gViewY1 = ydim-1;
        if (bDrawFragsBg)
        {
            gViewY0 = (tilesiz[2229].y*ydim*((viewPlayersInBar()+3)/4))/200;
        }
        gViewX0S = divscale16(gViewX0, xscalecorrect);
        gViewY0S = divscale16(gViewY0, yscale);
        gViewX1S = divscale16(gViewX1, xscalecorrect);
        gViewY1S = divscale16(gViewY1, yscale);
    }
    else
    {
        gViewX0 = 0;
        gViewY0 = 0;
        gViewX1 = xdim-1;
        gViewY1 = ydim-1-(25*ydim)/200;
        if (bDrawFragsBg)
        {
            gViewY0 = (tilesiz[2229].y*ydim*((viewPlayersInBar()+3)/4))/200;
        }

        int height = gViewY1-gViewY0;
        gViewX0 += mulscale16(xdim*(gViewSize-5),4096);
        gViewX1 -= mulscale16(xdim*(gViewSize-5),4096);
        gViewY0 += mulscale16(height*(gViewSize-5),4096);
        gViewY1 -= mulscale16(height*(gViewSize-5),4096);
        gViewX0S = divscale16(gViewX0, xscalecorrect);
        gViewY0S = divscale16(gViewY0, yscale);
        gViewX1S = divscale16(gViewX1, xscalecorrect);
        gViewY1S = divscale16(gViewY1, yscale);
    }
    videoSetViewableArea(gViewX0, gViewY0, gViewX1, gViewY1);
    viewUpdateWeatherRatio();
    if (gViewMode == 4) // 2D map view
    {
        int nOffset = bDrawFragsBg && !VanillaMode() ? (tilesiz[2229].y*ydim*((viewPlayersInBar()+3)/4))/200 : 0;
        nOffset = divscale16(nOffset, yscale);
        nOffset += gGameOptions.nGameType == kGameTypeSinglePlayer && !VanillaMode() ? 6 : 1;
        gGameMessageMgr.SetCoordinates(1, nOffset);
    }
    else
    {
        int nOffset = 1;
        if ((gGameOptions.nGameType == kGameTypeTeams) && VanillaMode()) // lower text for vanilla CTF hud (v1.21 did not do this)
            nOffset = 15;
        else if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && (gViewSize < 6) && !VanillaMode()) // lower message position for single-player
            nOffset = 6;
        gGameMessageMgr.SetCoordinates(gViewX0S + 1, gViewY0S + nOffset);
    }
    gGameMessageMgr.maxNumberOfMessagesToDisplay = !VanillaMode() && (gGameOptions.nGameType != kGameTypeSinglePlayer) ? 3 : 4; // set max displayed messages to 3 for multiplayer (reduces on screen clutter)
    viewSetCrosshairColor(CrosshairColors.r, CrosshairColors.g, CrosshairColors.b);
    viewBurnTimeInit();
    viewSetRenderScale(0);
    viewUpdateHudRatio();
    viewUpdateSkyRatio();
}

#define kBackTile 253
#define kBackTileVanilla 230

void UpdateFrame(void)
{
    const char bOrigTile = !gHudBgVanilla ? VanillaMode() : (gHudBgVanilla == 2);
    const int nPalette = !bOrigTile ? playerColorPalHud(gView->teamId) : 0;
    char bDrawNewBottomBorder = gHudBgNewBorder && (gViewSize == 5);

    if (bDrawNewBottomBorder)
    {
        const int nTile = kHudFullBackTile;
        const int nHalfScreen = klabs(gViewX1S-gViewX0S)>>1;
        if (tilesiz[nTile].x == 64) // if for whatever reason this changed, DO NOT attempt to render the new border
        {
            for (int i = 0; i <= nHalfScreen; i += (int)tilesiz[nTile].x) // extend new bottom border across screen
            {
                DrawStatMaskedSprite(nTile, -i, 172, 16, nPalette); // left side
                DrawStatMaskedSprite(nTile, i+320, 172, 16, nPalette); // right side
            }
        }
        else
            bDrawNewBottomBorder = 0;
    }

    const int nTile = !bOrigTile ? kBackTile : kBackTileVanilla;
    int nScale = 65536;
    int nWidth = 0, nHeight = 0;

    if (gHudBgScale) // scale background tiles to match hud pixel density scale
    {
        nWidth = tilesiz[nTile].x;
        nHeight = tilesiz[nTile].y;
        if (nWidth == nHeight) // if tile is perfectly square
        {
            nWidth = nHeight = mulscale16(nWidth<<16, xscalecorrect)>>16;
            nScale = mulscale16(nScale, xscalecorrect);
        }
        else // unexpected non-square tile, don't scale
        {
            nWidth = nHeight = 0;
        }
    }

    viewTileSprite(nTile, 0, nPalette, 0, 0, xdim, gViewY0-3, nWidth, nHeight, nScale);
    if (!bDrawNewBottomBorder) // don't render rest of border tiles for full hud mode
    {
        viewTileSprite(nTile, 0, nPalette, 0, gViewY1+4, xdim, ydim, nWidth, nHeight, nScale);
        viewTileSprite(nTile, 0, nPalette, 0, gViewY0-3, gViewX0-3, gViewY1+4, nWidth, nHeight, nScale);
        viewTileSprite(nTile, 0, nPalette, gViewX1+4, gViewY0-3, xdim, gViewY1+4, nWidth, nHeight, nScale);
    }

    viewTileSprite(nTile, 20, nPalette, gViewX0, gViewY0-3, gViewX1+4, gViewY0, nWidth, nHeight, nScale);
    if (!bDrawNewBottomBorder) // don't render rest of border tiles for full hud mode
    {
        viewTileSprite(nTile, 20, nPalette, gViewX0-3, gViewY0-3, gViewX0, gViewY1+1, nWidth, nHeight, nScale);
        viewTileSprite(nTile, 10, nPalette+1, gViewX1+1, gViewY0, gViewX1+4, gViewY1+4, nWidth, nHeight, nScale);
        viewTileSprite(nTile, 10, nPalette+1, gViewX0-3, gViewY1+1, gViewX1+1, gViewY1+4, nWidth, nHeight, nScale);
    }
}

void viewDimScreen(void)
{
    const int shadow_pal = 5;
    if (gGameMenuMgr.pActiveMenu != &menuOptionsDisplayColor) // if current menu is not on color correction menu, dim screen
        rotatesprite_fs_alpha(fix16_from_int(320<<1),fix16_from_int(220<<1),fix16_from_int(127),0,0,127,shadow_pal,RS_STRETCH|RS_NOCLIP,192); // stretch tile across entire screen
}

void viewDrawInterface(ClockTicks arg)
{
    if ((gViewMode == 3) && ((gViewSize > 4) || (gViewSize <= 4 && gGameOptions.nGameType != kGameTypeSinglePlayer)))
        UpdateFrame();
    UpdateStatusBar(arg);
}

fix16_t gCameraAng = 0;


int effectDetail[kViewEffectMax] = {
    4, 4, 4, 4, 0, 0, 0, 0, 0, 1, 4, 4, 0, 0, 0, 1, 0, 0, 0
};

char viewUseItemRespawnMarkers(spritetype* pSpr)
{
#ifdef NOONE_EXTENSIONS
    if (IsUserItemSprite(pSpr))
        return userItemViewUseRespawnMarkers(userItemGet(pSpr->type));
#endif

    if ((IsItemSprite(pSpr) || IsAmmoSprite(pSpr))
        && gGameOptions.nItemSettings == 2)
            return 1;

    if (IsWeaponSprite(pSpr)
        && gGameOptions.nWeaponSettings == 3)
            return 1;

    return 0;
}

tspritetype *viewAddEffect(int nTSprite, VIEW_EFFECT nViewEffect)
{
    dassert(nViewEffect >= 0 && nViewEffect < kViewEffectMax);
    auto pTSprite = &tsprite[nTSprite];
    if (gDetail < effectDetail[nViewEffect] || nTSprite >= kMaxViewSprites) return NULL;
    switch (nViewEffect)
    {
#ifdef NOONE_EXTENSIONS
    case kViewEffectSpotProgress: {
        XSPRITE* pXSprite = &xsprite[pTSprite->extra];
        int perc = (100 * pXSprite->data3) / kMaxPatrolSpotValue;
        int width = (94 * pXSprite->data3) / kMaxPatrolSpotValue;

        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);

        if (videoGetRenderMode() != REND_CLASSIC) {
            
            auto pNSprite2 = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
            if (!pNSprite2)
                break;

            pNSprite2->picnum = 2203;

            pNSprite2->xrepeat = width;
            pNSprite2->yrepeat = 20;
            pNSprite2->pal = 10;
            if (perc >= 75) pNSprite2->pal = 0;
            else if (perc >= 50) pNSprite2->pal = 6;
            
            pNSprite2->z = top - 2048;
            pNSprite2->shade = -128;


        } else {
            

            auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
            auto pNSprite2 = viewInsertTSprite(pTSprite->sectnum, 32766, pTSprite);
            if (!pNSprite || !pNSprite2)
                break;
            pNSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT_INVERT | CSTAT_SPRITE_TRANSLUCENT;

            pNSprite->picnum = 2229;
            pNSprite2->picnum = 2203;

            pNSprite->xoffset = -1;
            pNSprite->xrepeat = 40;
            pNSprite->yrepeat = 64;
            pNSprite->pal = 5;

            pNSprite2->xrepeat = width;
            pNSprite2->yrepeat = 34;
            pNSprite2->pal = 10;
            if (perc >= 75) pNSprite2->pal = 0;
            else if (perc >= 50) pNSprite2->pal = 6;

            pNSprite->z = pNSprite2->z = top - 2048;
            pNSprite->shade = pNSprite2->shade = -128;

        }
        break;
    }
#endif
    case kViewEffectAtom:
        for (int i = 0; i < 16; i++)
        {
            auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
            if (!pNSprite)
                break;
            int ang = ((int)gFrameClock*2048)/120;
            int nRand1 = dword_172CE0[i][0];
            int nRand2 = dword_172CE0[i][1];
            int nRand3 = dword_172CE0[i][2];
            ang += nRand3;
            int x = mulscale30(512, Cos(ang));
            int y = mulscale30(512, Sin(ang));
            int z = 0;
            RotateYZ(&x, &y, &z, nRand1);
            RotateXZ(&x, &y, &z, nRand2);
            pNSprite->x = pTSprite->x + x;
            pNSprite->y = pTSprite->y + y;
            pNSprite->z = pTSprite->z + (z<<4);
            pNSprite->picnum = 1720;
            pNSprite->shade = -128;
        }
        break;
    case kViewEffectFlag:
    case kViewEffectBigFlag:
    {
        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->shade = -128;
        pNSprite->pal = 0;
        pNSprite->z = top;
        if (nViewEffect == kViewEffectFlag)
            pNSprite->xrepeat = pNSprite->yrepeat = 24;
        else
            pNSprite->xrepeat = pNSprite->yrepeat = 64;
        pNSprite->picnum = 3558;
        return pNSprite;
    }
    case kViewEffectTesla:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->z = pTSprite->z;
        pNSprite->cstat |= 2;
        pNSprite->shade = -128;
        pNSprite->xrepeat = pTSprite->xrepeat;
        pNSprite->yrepeat = pTSprite->yrepeat;
        pNSprite->picnum = 2135;
        break;
    }
    case kViewEffectShoot:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->shade = -128;
        pNSprite->pal = 0;
        pNSprite->xrepeat = pNSprite->yrepeat = 64;
        pNSprite->picnum = 2605;
        return pNSprite;
    }
    case kViewEffectReflectiveBall:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->shade = 26;
        pNSprite->pal = 0;
        pNSprite->cstat |= 2;
        pNSprite->xrepeat = pNSprite->yrepeat = 64;
        pNSprite->picnum = 2089;
        break;
    }
    case kViewEffectPhase:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);
        pNSprite->shade = 26;
        pNSprite->pal = 0;
        pNSprite->cstat |= 2;
        pNSprite->xrepeat = pNSprite->yrepeat = 24;
        pNSprite->picnum = 626;
        pNSprite->z = top;
        break;
    }
    case kViewEffectTrail:
    {
        int nAng = pTSprite->ang;
        if (pTSprite->cstat & 16)
        {
            nAng = (nAng+512)&2047;
        }
        else
        {
            nAng = (nAng+1024)&2047;
        }
        for (int i = 0; i < 5; i++)
        {
            int nSector = pTSprite->sectnum;
            auto pNSprite = viewInsertTSprite<tspritetype>(nSector, 32767, NULL);
            if (!pNSprite)
                break;
            int nLen = 128+(i<<7);
            int x = mulscale30(nLen, Cos(nAng));
            pNSprite->x = pTSprite->x + x;
            int y = mulscale30(nLen, Sin(nAng));
            pNSprite->y = pTSprite->y + y;
            pNSprite->z = pTSprite->z;
            dassert(nSector >= 0 && nSector < kMaxSectors);
            FindSector(pNSprite->x, pNSprite->y, pNSprite->z, &nSector);
            pNSprite->sectnum = nSector;
            pNSprite->owner = pTSprite->owner;
            pNSprite->picnum = pTSprite->picnum;
            pNSprite->cstat |= 2;
            if (i < 2)
                pNSprite->cstat |= 514;
            pNSprite->shade = ClipLow(pTSprite->shade-16, -128);
            pNSprite->xrepeat = pTSprite->xrepeat;
            pNSprite->yrepeat = pTSprite->yrepeat;
            pNSprite->picnum = pTSprite->picnum;
        }
        break;
    }
    case kViewEffectFlame:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->shade = -128;
        pNSprite->z = pTSprite->z;
        pNSprite->picnum = 908;
        pNSprite->statnum = kStatDecoration;
        pNSprite->xrepeat = pNSprite->yrepeat = (tilesiz[pTSprite->picnum].x*pTSprite->xrepeat)/64;
        break;
    }
    case kViewEffectSmokeHigh:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);
        pNSprite->z = top;
        if (IsDudeSprite(pTSprite))
            pNSprite->picnum = 672;
        else
            pNSprite->picnum = 754;
        pNSprite->cstat |= 2;
        pNSprite->shade = 8;
        pNSprite->xrepeat = pTSprite->xrepeat;
        pNSprite->yrepeat = pTSprite->yrepeat;
        break;
    }
    case kViewEffectSmokeLow:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);
        pNSprite->z = bottom;
        if (pTSprite->type >= kDudeBase && pTSprite->type < kDudeMax)
            pNSprite->picnum = 672;
        else
            pNSprite->picnum = 754;
        pNSprite->cstat |= 2;
        pNSprite->shade = 8;
        pNSprite->xrepeat = pTSprite->xrepeat;
        pNSprite->yrepeat = pTSprite->yrepeat;
        break;
    }
    case kViewEffectTorchHigh:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);
        pNSprite->z = top;
        pNSprite->picnum = 2101;
        pNSprite->shade = -128;
        pNSprite->xrepeat = pNSprite->yrepeat = (tilesiz[pTSprite->picnum].x*pTSprite->xrepeat)/32;
        break;
    }
    case kViewEffectTorchLow:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        int top, bottom;
        GetSpriteExtents(pTSprite, &top, &bottom);
        pNSprite->z = bottom;
        pNSprite->picnum = 2101;
        pNSprite->shade = -128;
        pNSprite->xrepeat = pNSprite->yrepeat = (tilesiz[pTSprite->picnum].x*pTSprite->xrepeat)/32;
        break;
    }
    case kViewEffectShadow:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->z = getflorzofslope(pTSprite->sectnum, pNSprite->x, pNSprite->y);
        if (!VanillaMode()) // support better floor detection for shadows (detect fake floors/allows ROR traversal)
        {
            char bHitFakeFloor = 0;
            short nFakeFloorSprite;
            if (spriRangeIsFine(pTSprite->owner) && !gMirrorDrawing) // don't attempt to check for fake floors if we're rendering a mirror due to getzrange mirrorsector crash
            {
                spritetype *pSprite = &sprite[pTSprite->owner];
                int bakCstat = pSprite->cstat;
                pSprite->cstat &= ~257;
                int ceilZ, ceilHit, floorZ, floorHit;
                GetZRangeAtXYZ(pSprite->x, pSprite->y, pSprite->z, pSprite->sectnum, &ceilZ, &ceilHit, &floorZ, &floorHit, pSprite->clipdist<<2, CLIPMASK0, PARALLAXCLIP_CEILING|PARALLAXCLIP_FLOOR);
                nFakeFloorSprite = floorHit&0x3fff;
                if ((floorHit&0xc000) == 0xc000)
                    bHitFakeFloor = (sprite[nFakeFloorSprite].cstat & (CSTAT_SPRITE_BLOCK|CSTAT_SPRITE_ALIGNMENT_FLOOR|CSTAT_SPRITE_INVISIBLE)) == (CSTAT_SPRITE_BLOCK|CSTAT_SPRITE_ALIGNMENT_FLOOR);
                pSprite->cstat = bakCstat;
            }
            if (bHitFakeFloor) // if there is a fake floor under us, use fake floor as the shadow position
            {
                int top, bottom;
                GetSpriteExtents(&sprite[nFakeFloorSprite], &top, &bottom);
                pNSprite->z = top;
                pNSprite->z--; // offset from fake floor so it isn't z-fighting when being rendered
            }
            else if ((sector[pNSprite->sectnum].floorpicnum >= 4080) && (sector[pNSprite->sectnum].floorpicnum <= 4095)) // if floor has ror, find actual floor
            {
                int cX = pNSprite->x, cY = pNSprite->y, cZ = pNSprite->z, cZrel = pNSprite->z, nSectnum = pNSprite->sectnum;
                for (int i = 0; i < 16; i++) // scan through max stacked sectors
                {
                    if (!CheckLink(&cX, &cY, &cZ, &nSectnum)) // if no more floors underneath, abort
                        break;
                    const int newFloorZ = getflorzofslope(nSectnum, cX, cZ);
                    cZrel += newFloorZ - cZ; // get height difference for next sector's ceiling/floor, and add to relative height for shadow
                    if ((sector[nSectnum].floorpicnum < 4080) || (sector[nSectnum].floorpicnum > 4095)) // if current sector is not open air, use as floor for shadow casting, otherwise continue to next sector
                        break;
                    cZ = newFloorZ;
                }
                pNSprite->z = cZrel;
            }
        }
        pNSprite->shade = 127;
        pNSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT;
        pNSprite->xrepeat = pTSprite->xrepeat;
        pNSprite->yrepeat = pTSprite->yrepeat>>2;
        pNSprite->picnum = pTSprite->picnum;
        if (!VanillaMode() && (pTSprite->type == kThingDroppedLifeLeech)) // fix shadow for thrown lifeleech
            pNSprite->picnum = 800;
        pNSprite->pal = 5;
        int height = tilesiz[pNSprite->picnum].y;
        int center = height/2+picanm[pNSprite->picnum].yofs;
        if (gShadowsFake3D && !VanillaMode())
        {
            height -= picanm[pNSprite->picnum].yofs*2;
            pNSprite->yrepeat = (int)((float)pTSprite->yrepeat*0.375f); // set shadows 37.5% tall of original sprite
            const float nOffset = videoGetRenderMode() == REND_CLASSIC ? 8.f : 9.15f; // offset shadow distance depending on render mode
            const float nDist = (float)(pNSprite->yrepeat*height)/nOffset;
            pNSprite->cstat |= (pTSprite->cstat & (CSTAT_SPRITE_XFLIP|CSTAT_SPRITE_YFLIP)) | CSTAT_SPRITE_ALIGNMENT_FLOOR; // inherit flags from parent sprite and set to floor sprite render type
            pNSprite->cstat &= ~CSTAT_SPRITE_YCENTER; // don't align by center
            pNSprite->x += mulscale30((int)nDist, Cos(gCameraAng));
            pNSprite->y += mulscale30((int)nDist, Sin(gCameraAng));
            pNSprite->ang = gCameraAng;
            break;
        }
        pNSprite->z -= (pNSprite->yrepeat<<2)*(height-center);
        break;
    }
    case kViewEffectFlareHalo:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->shade = -128;
        pNSprite->pal = 2;
        pNSprite->cstat |= 2;
        pNSprite->z = pTSprite->z;
        pNSprite->xrepeat = pTSprite->xrepeat;
        pNSprite->yrepeat = pTSprite->yrepeat;
        pNSprite->picnum = 2427;
        break;
    }
    case kViewEffectCeilGlow:
    {
        sectortype *pSector = &sector[pTSprite->sectnum];
        if (!VanillaMode()) // if ceiling has ror, don't render effect
        {
            if ((pSector->ceilingpicnum >= 4080) && (pSector->ceilingpicnum <= 4095))
                break;
        }
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        const char bCalcSlope = gGameOptions.bSectorBehavior && !VanillaMode();
        int zDiff = bCalcSlope ? getceilzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) : pSector->ceilingz;
        pNSprite->x = pTSprite->x;
        pNSprite->y = pTSprite->y;
        pNSprite->z = zDiff;
        pNSprite->picnum = 624;
        pNSprite->shade = ((pTSprite->z-zDiff)>>8)-64;
        pNSprite->pal = 2;
        pNSprite->xrepeat = pNSprite->yrepeat = 64;
        pNSprite->cstat |= 106;
        pNSprite->ang = pTSprite->ang;
        pNSprite->owner = pTSprite->owner;
        if (bCalcSlope && (sector[pNSprite->sectnum].ceilingstat&2) && (sector[pNSprite->sectnum].ceilingheinum != 0)) // align sprite to slope
        {
            walltype *pWall1 = &wall[sector[pNSprite->sectnum].wallptr];
            walltype *pWall2 = &wall[pWall1->point2];
            pNSprite->xoffset = sector[pNSprite->sectnum].ceilingheinum & 255;
            pNSprite->yoffset = (sector[pNSprite->sectnum].ceilingheinum >> 8) & 255;
            pNSprite->cstat |= CSTAT_SPRITE_ALIGNMENT_SLOPE;
            pNSprite->ang = getangle(pWall2->x-pWall1->x, pWall2->y-pWall1->y)+kAng270;
        }
        return pNSprite;
    }
    case kViewEffectFloorGlow:
    {
        sectortype *pSector = &sector[pTSprite->sectnum];
        if (!VanillaMode()) // if floor has ror, don't render effect
        {
            if ((pSector->floorpicnum >= 4080) && (pSector->floorpicnum <= 4095))
                break;
        }
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        const char bCalcSlope = gGameOptions.bSectorBehavior && !VanillaMode();
        int zDiff = bCalcSlope ? getflorzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) : pSector->floorz;
        pNSprite->x = pTSprite->x;
        pNSprite->y = pTSprite->y;
        pNSprite->z = zDiff;
        pNSprite->picnum = 624;
        char nShade = (zDiff-pTSprite->z)>>8; 
        pNSprite->shade = nShade-32;
        pNSprite->pal = 2;
        pNSprite->xrepeat = pNSprite->yrepeat = nShade;
        pNSprite->cstat |= 98;
        pNSprite->ang = pTSprite->ang;
        pNSprite->owner = pTSprite->owner;
        if (bCalcSlope && (sector[pNSprite->sectnum].floorstat&2) && (sector[pNSprite->sectnum].floorheinum != 0)) // align sprite to slope
        {
            walltype *pWall1 = &wall[sector[pNSprite->sectnum].wallptr];
            walltype *pWall2 = &wall[pWall1->point2];
            pNSprite->xoffset = sector[pNSprite->sectnum].floorheinum & 255;
            pNSprite->yoffset = (sector[pNSprite->sectnum].floorheinum >> 8) & 255;
            pNSprite->cstat |= CSTAT_SPRITE_ALIGNMENT_SLOPE;
            pNSprite->ang = getangle(pWall2->x-pWall1->x, pWall2->y-pWall1->y)+kAng270;
        }
        return pNSprite;
    }
    case kViewEffectSpear:
    {
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->z = pTSprite->z;
        if (gDetail > 1)
            pNSprite->cstat |= 514;
        pNSprite->shade = ClipLow(pTSprite->shade-32, -128);
        pNSprite->xrepeat = pTSprite->xrepeat;
        pNSprite->yrepeat = 64;
        pNSprite->picnum = 775;
        break;
    }
    case kViewEffectShowWeapon:
    {
        dassert(pTSprite->type >= kDudePlayer1 && pTSprite->type <= kDudePlayer8);
        PLAYER *pPlayer = &gPlayer[playerSlotFromType(pTSprite->type)];
        if ((unsigned)pPlayer->curWeapon >= ARRAY_SIZE(gWeaponIcon))
            break;
        WEAPONICON weaponIcon = gWeaponIcon[pPlayer->curWeapon];
        const int nTile = weaponIcon.nTile;
        if (nTile < 0)
            break;
        if (pPlayer->pXSprite->health == 0)
            break;
        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
        if (!pNSprite)
            break;
        pNSprite->x = pTSprite->x;
        pNSprite->y = pTSprite->y;
        pNSprite->z = pTSprite->z-(32<<8);
        if (!VanillaMode() && (pPlayer->posture == kPostureCrouch)) // if player is crouching
            pNSprite->z += pPlayer->pPosture[pPlayer->lifeMode][pPlayer->posture].zOffset<<5;
        pNSprite->picnum = nTile;
        pNSprite->shade = pTSprite->shade;
        pNSprite->xrepeat = 32;
        pNSprite->yrepeat = 32;
        pNSprite->ang = (gCameraAng + kAng90) & kAngMask; // always face viewer
        if (VanillaMode())
            break;
        const int nVoxel = voxelIndex[nTile];
        if ((pPlayer == gView) && (gViewPos != VIEWPOS_0)) // if viewing current player in third person, set sprite to transparent
        {
            pNSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT;
            pNSprite->z -= weaponIcon.zOffset<<8; // offset up
        }
        else if (gShowWeapon == 2 && usevoxels && gDetail >= 4 && videoGetRenderMode() != REND_POLYMER && nVoxel != -1)
        {
            pNSprite->clipdist |= TSPR_FLAGS_SLAB;
            pNSprite->cstat &= ~(8|CSTAT_SPRITE_ALIGNMENT);
            pNSprite->picnum = nVoxel;
            if (pPlayer->curWeapon == kWeaponLifeLeech) // position lifeleech behind player
            {
                pNSprite->x += mulscale30(128, Cos(gCameraAng));
                pNSprite->y += mulscale30(128, Sin(gCameraAng));
            }
            if ((pPlayer->curWeapon == kWeaponLifeLeech) || (pPlayer->curWeapon == kWeaponVoodoo)) // make lifeleech/voodoo doll always face viewer like sprite
                pNSprite->ang = (gCameraAng + kAng180) & kAngMask;
            else if ((pPlayer->curWeapon == kWeaponProxyTNT) || (pPlayer->curWeapon == kWeaponRemoteTNT)) // make proxy/remote tnt always face viewers like sprite
                pNSprite->ang = (gCameraAng + kAng180 + kAng45) & kAngMask;
            pNSprite->z -= gWeaponIconVoxel[pPlayer->curWeapon].zOffset<<8; // offset up
        }
        else
            pNSprite->z -= weaponIcon.zOffset<<8; // offset up
        break;
    }
    }
    return NULL;
}

inline char viewApplyPlayerAsCultist(int *nTile)
{
    switch (*nTile)
    {
        // 3150-6 DESPAWN
        case 3150: *nTile = 2583; break;
        case 3151: *nTile = 2584; break;
        case 3152: *nTile = 2585; break;
        case 3153: *nTile = 2587; break;
        case 3154: *nTile = 2589; break;
        case 3155: *nTile = 2590; break;
        case 3156: *nTile = 2591; break;
        // 3840 L IMPACT
        case 3840: *nTile = 2865; break;
        // 3845 L LIFT
        case 3845: *nTile = 2870; break;
        // 3850 MID
        case 3850: *nTile = 2875; break;
        // 3855 R IMPACT
        case 3855: *nTile = 2880; break;
        // 3860 R LIFT
        case 3860: *nTile = 2885; break;
        // 3865 MID
        case 3865: *nTile = 2860; break;
        // 3870 STAND
        case 3870: *nTile = 2825; break;
        // 3875 LEANED
        case 3875: *nTile = 2925; break;
        // 3880-4 SHOT AND FALL
        case 3880: *nTile = 2930; break;
        case 3881: *nTile = 2931; break;
        case 3882: *nTile = 2932; break;
        case 3883: *nTile = 2933; break;
        case 3884: *nTile = 2934; break;
        // 3885-6 DEAD FLAT
        case 3885: *nTile = 2935; break;
        case 3886: *nTile = 2936; break;
        // 3887 SWIM L IMPACT
        case 3887: *nTile = 3241; break;
        // 3892 SWIM L LIFT
        case 3892: *nTile = 3241; break;
        // 3897 MID
        case 3897: *nTile = 3246; break;
        // 3902 SWIM R IMPACT
        case 3902: *nTile = 3246; break;
        // 3907 SWIM R LIFT
        case 3907: *nTile = 3251; break;
        // 3912 SWIM MID
        case 3912: *nTile = 3256; break;
        // 3917 PRONE R1
        case 3917: *nTile = 3375; break;
        // 3922 PRONE R2
        case 3922: *nTile = 3380; break;
        // 3927 PRONE L1
        case 3927: *nTile = 3385; break;
        // 3932 PRONE L2
        case 3932: *nTile = 3390; break;
        // 3937-48 FINISH HIM DEATH SEQ
        case 3937: *nTile = 2930; break;
        case 3938: *nTile = 2931; break;
        case 3939: *nTile = 2932; break;
        case 3940: *nTile = 2932; break;
        case 3941: *nTile = 2932; break;
        case 3942: *nTile = 2933; break;
        case 3943: *nTile = 2933; break;
        case 3944: *nTile = 2933; break;
        case 3945: *nTile = 2934; break;
        case 3946: *nTile = 2935; break;
        case 3947: *nTile = 2936; break;
        case 3948: *nTile = 2937; break;
        // 3949-53 FINISH HIM HEADLESS SEQ
        case 3949: *nTile = 2933; break;
        case 3950: *nTile = 2934; break;
        case 3951: *nTile = 2935; break;
        case 3952: *nTile = 2936; break;
        case 3953: *nTile = 2937; break;
        // 3959 UNUSED JUMP
        case 3959: *nTile = 2895; break;
        // 3964-65 FINISH HIM KNEEL LOOP
        case 3964: *nTile = 2932; break;
        case 3965: *nTile = 2933; break;
        default: return 0;
    }
    return 1;
}

void viewReplacePlayerAsCultist(tspritetype *pTSprite, int nSpriteOrig, int nXSpriteOrig)
{
    if (!(pTSprite->statnum == kStatDude || pTSprite->type == kThingVoodooHead))
        return;
    int nTile = pTSprite->picnum;
    if (nTile < 0 || nTile >= kMaxTiles)
        return;
    char bReplacedPlayerTile = 0;
    while ((gGameOptions.nGameType != kGameTypeSinglePlayer) && !(gGameOptions.uNetGameFlags&kNetGameFlagCalebOnly)) // replace player caleb sprite with cultist sprite
    {
        const int nPlayer = IsPlayerSprite(pTSprite) ? playerSlotFromType(pTSprite->type) : kMaxPlayers;
        if (!(nPlayer < kMaxPlayers && gProfile[nPlayer].nModel) && !(pTSprite->type == kThingVoodooHead && sprite[nSpriteOrig].inittype >= kDudePlayer1 && sprite[nSpriteOrig].inittype <= kDudePlayer8)) // if profile uses caleb, don't replace sprite
            break;
        bReplacedPlayerTile = viewApplyPlayerAsCultist(&nTile);
        if (bReplacedPlayerTile) // set TSprite picnum and adjust tile to floor
        {
            if (gSpriteHit[nXSpriteOrig].florhit) // only do this if player is standing on ground
            {
                int topnew, topold, bottomnew, bottomold;
                GetSpriteExtents(pTSprite, &topold, &bottomold);
                pTSprite->picnum = nTile;
                GetSpriteExtents(pTSprite, &topnew, &bottomnew);
                if (bottomnew != bottomold) // align bottom of new tile to old tile
                    pTSprite->z -= bottomnew - bottomold;
                break;
            }
            pTSprite->picnum = nTile;
        }
        break;
    }
    if ((EnemiesNotBlood() || bReplacedPlayerTile) && !gSpriteHit[nXSpriteOrig].florhit && (zvel[nSpriteOrig] > 250000) && ((nTile == 2825) || (nTile >= 2860 && nTile <= 2885))) // replace tile with unused jump tile for falling cultists
    {
        const char bReplaceTile = bReplacedPlayerTile || (pTSprite->type == kDudeCultistTommy) || (pTSprite->type == kDudeCultistShotgun) || (pTSprite->type == kDudeCultistTommyProne) || (pTSprite->type == kDudeCultistShotgunProne) || (pTSprite->type == kDudeCultistTesla) || (pTSprite->type == kDudeCultistTNT) || (pTSprite->type == kDudeCultistBeast);
        if (bReplaceTile)
            pTSprite->picnum = (zvel[nSpriteOrig] <= 500000) ? 2890 : ((zvel[nSpriteOrig] <= 750000) ? 2895 : 2900);
    }
}

LOCATION gPrevSpriteLoc[kMaxSprites];
static LOCATION gViewSpritePredictLoc;

inline void viewApplyFloorPal(tspritetype *pTSprite, uint8_t nPal)
{
    if (nPal == 0 && !VanillaMode()) // keep original sprite's palette when floors are using default palette (fixes tommy gun cultists in E3M2)
        return;
    pTSprite->pal = nPal;
}

// The local input clock keeps running between arriving world ticks. The
// previous and current positions of remote actors change only on a match tick.
static nnb_simclock_t worldClock = NNB_SIMCLOCK_INIT;
static int worldSpriteRatio;
static nnb_spritemotion_t s_netMotion;

static int viewRemotePlayerRatio(int i)
{
    auto const &o = gPrevSpriteLoc[i];
    auto const &s = sprite[i];
    if (!gViewInterpolate || !TestBitString(gInterpolateSprite, i) || (s.flags & 512))
        return 65536;
    return s_netMotion.player(worldSpriteRatio, s.sectnum, {s.x, s.y, s.z}, {o.x, o.y, o.z});
}

void viewWorldTick()
{
    NNB_SimClockTick(&worldClock, 1000.0 / kTicsPerSec, timerGetFractionalTicks());
}

void viewProcessSprites(int32_t cX, int32_t cY, int32_t cZ, int32_t cA, int32_t smooth)
{
    UNREFERENCED_PARAMETER(smooth);
    dassert(spritesortcnt <= kMaxViewSprites);
    NNB_ZpHideTsprites();   // NNBuild: what the match makes of a shot of this player's that was shown before
    int const flight = s_netMotion.flight(worldSpriteRatio);
    gCameraAng = cA;
    int nViewSprites = spritesortcnt;
    for (int nTSprite = spritesortcnt-1; nTSprite >= 0; nTSprite--)
    {
        tspritetype *pTSprite = &tsprite[nTSprite];
        //int nXSprite = pTSprite->extra;
        int nSprite = pTSprite->owner;
        int nXSprite = sprite[nSprite].extra;
        XSPRITE *pTXSprite = NULL;
        if ((qsprite_filler[nSprite] > gDetail) || (sprite[nSprite].sectnum == -1))
        {
            pTSprite->xrepeat = 0;
            continue;
        }
        if (nXSprite > 0)
        {
            pTXSprite = &xsprite[nXSprite];
        }
        int nTile = pTSprite->picnum;
        if (nTile < 0 || nTile >= kMaxTiles)
        {
            continue;
        }

        auto const tsprflags = pTSprite->clipdist;

        if (gView && (gView->pSprite == &sprite[nSprite]) && IsPlayerSprite(pTSprite) && gViewInterpolate && gViewInterpolateChase && !VanillaMode()) // improve network player prediction while in third person/co-op view
        {
            pTSprite->x = gViewSpritePredictLoc.x;
            pTSprite->y = gViewSpritePredictLoc.y;
            pTSprite->z = gViewSpritePredictLoc.z;
            pTSprite->ang = fix16_to_int(gViewSpritePredictLoc.ang);
        }
        // Capture exact tick endpoints in a speculative run. The saved
        // interpolation origins belong to the authoritative world.
        else if (!g_nnbAhead && gViewInterpolate && TestBitString(gInterpolateSprite, nSprite) && !(pTSprite->flags&512))
        {
            LOCATION *pPrevLoc = &gPrevSpriteLoc[nSprite];
            bool const flying = pTSprite->statnum == kStatProjectile || pTSprite->statnum == kStatFX;
            int ratio = worldSpriteRatio;
            bool const remote = !flying && IsPlayerSprite(pTSprite) && gMe && gMe->pSprite != &sprite[nSprite];
            if (flying && flight != ratio)
                ratio = NNB_FlightRatio(*pTSprite, pPrevLoc->x, pPrevLoc->y, pPrevLoc->z, flight);
            else if (remote)
                ratio = viewRemotePlayerRatio(nSprite);
            pTSprite->x = interpolate(pPrevLoc->x, pTSprite->x, ratio);
            pTSprite->y = interpolate(pPrevLoc->y, pTSprite->y, ratio);
            pTSprite->z = interpolate(pPrevLoc->z, pTSprite->z, ratio);
            if (remote)
                s_netMotion.follow(nSprite, *pTSprite);
            pTSprite->ang = pPrevLoc->ang+mulscale16(((pTSprite->ang-pPrevLoc->ang+1024)&2047)-1024, worldSpriteRatio);
        }
        if (!VanillaMode())
        {
            if ((pTSprite->statnum == kStatItem) && (pTSprite->type == kItemTwoGuns) && (pTSprite->picnum == gPowerUpInfo[kPwUpTwoGuns].picnum) && gGameOptions.bQuadDamagePowerup)
                pTSprite->picnum = nTile = 9300; // if quad damage is enabled, replace guns akimbo icon with quad damage icon from notblood.pk3/TILES099.ART
            else
            {
                viewReplacePlayerAsCultist(pTSprite, nSprite, nXSprite);
                nTile = pTSprite->picnum;
            }
        }
        int nAnim = 0;
        switch (picanm[nTile].extra & 7) {
            case 0:
                //dassert(nXSprite > 0 && nXSprite < kMaxXSprites);
                if (nXSprite <= 0 || nXSprite >= kMaxXSprites) break;
                switch (pTSprite->type) {
                    #ifdef NOONE_EXTENSIONS
                    case kModernCondition:
                    case kModernConditionFalse:
                        if (!gModernMap) break;
                        fallthrough__;
                    #endif
                    case kSwitchToggle:
                    case kSwitchOneWay:
                        if (xsprite[nXSprite].state) nAnim = 1;
                        break;
                    case kSwitchCombo:
                        nAnim = xsprite[nXSprite].data1;
                        break;
                }
                break;
            case 1:
            {
                if (tilehasmodelorvoxel(pTSprite->picnum, pTSprite->pal) && !(spriteext[nSprite].flags&SPREXT_NOTMD))
                {
                    pTSprite->cstat &= ~4;
                    break;
                }
                int dX = cX - pTSprite->x;
                int dY = cY - pTSprite->y;
                RotateVector(&dX, &dY, 128-pTSprite->ang);
                nAnim = GetOctant(dX, dY);
                if (nAnim <= 4)
                {
                    pTSprite->cstat &= ~4;
                }
                else
                {
                    nAnim = 8 - nAnim;
                    pTSprite->cstat |= 4;
                }
                break;
            }
            case 2:
            {
                if (tilehasmodelorvoxel(pTSprite->picnum, pTSprite->pal) && !(spriteext[nSprite].flags&SPREXT_NOTMD))
                {
                    pTSprite->cstat &= ~4;
                    break;
                }
                int dX = cX - pTSprite->x;
                int dY = cY - pTSprite->y;
                RotateVector(&dX, &dY, 128-pTSprite->ang);
                nAnim = GetOctant(dX, dY);
                break;
            }
            case 3:
            {
                if (nXSprite > 0)
                {
                    if (gSpriteHit[nXSprite].florhit == 0)
                        nAnim = 1;
                }
                else
                {
                    int top, bottom;
                    GetSpriteExtents(pTSprite, &top, &bottom);
                    if (getflorzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) > bottom)
                        nAnim = 1;
                }
                break;
            }
            case 6:
            case 7:
            {
#ifdef USE_OPENGL
                if (videoGetRenderMode() >= REND_POLYMOST && usemodels && md_tilehasmodel(pTSprite->picnum, pTSprite->pal) >= 0 && !(spriteext[nSprite].flags&SPREXT_NOTMD))
                    break;
#endif
                // Can be overridden by def script
                if (usevoxels && gDetail >= 4 && videoGetRenderMode() != REND_POLYMER && tiletovox[pTSprite->picnum] == -1 && voxelIndex[pTSprite->picnum] != -1 && !(spriteext[nSprite].flags&SPREXT_NOTMD))
                {
                    if ((pTSprite->flags&kHitagRespawn) == 0)
                    {
                        pTSprite->clipdist |= TSPR_FLAGS_SLAB;
                        pTSprite->cstat &= ~(4|8|CSTAT_SPRITE_ALIGNMENT);
                        pTSprite->yoffset += picanm[pTSprite->picnum].yofs;
                        pTSprite->picnum = voxelIndex[pTSprite->picnum];
                        if (!voxoff[pTSprite->picnum][0])
                            qloadvoxel(pTSprite->picnum);
                        if ((picanm[nTile].extra&7) == 7)
                        {
                            pTSprite->ang = ((int)totalclock<<3)&2047;
                        }
                    }
                }
                break;
            }
        }
        while (nAnim > 0)
        {
            pTSprite->picnum += picanm[pTSprite->picnum].num+1;
            nAnim--;
        }

        if (!(tsprflags & TSPR_FLAGS_SLAB) && usevoxels && videoGetRenderMode() != REND_POLYMER && !(spriteext[nSprite].flags&SPREXT_NOTMD))
        {
            int const nRootTile = pTSprite->picnum;
#if 0
            int nAnimTile = pTSprite->picnum + animateoffs_replace(pTSprite->picnum, 32768+nSprite);
            if (tiletovox[nAnimTile] != -1)
            {
                pTSprite->yoffset += picanm[nAnimTile].yofs;
                pTSprite->xoffset += picanm[nAnimTile].xofs;
            }
#endif

            int const nVoxel = tiletovox[pTSprite->picnum];

            if (nVoxel != -1 && ((voxflags[nVoxel] & VF_ROTATE) || (picanm[nRootTile].extra&7) == 7))
                pTSprite->ang = (pTSprite->ang+((int)totalclock<<3))&2047;
        }

#ifdef USE_OPENGL
        if (!(tsprflags & TSPR_FLAGS_SLAB) && usemodels && !(spriteext[nSprite].flags&SPREXT_NOTMD))
        {
            int const nRootTile = pTSprite->picnum;
            int nAnimTile = pTSprite->picnum + animateoffs_replace(pTSprite->picnum, 32768+nSprite);

            if (usemodels && tile2model[Ptile2tile(nAnimTile, pTSprite->pal)].modelid >= 0 &&
                tile2model[Ptile2tile(nAnimTile, pTSprite->pal)].framenum >= 0)
            {
                pTSprite->yoffset += picanm[nAnimTile].yofs;
                pTSprite->xoffset += picanm[nAnimTile].xofs;

                if ((picanm[nRootTile].extra&7) == 7)
                    pTSprite->ang = (pTSprite->ang+((int)totalclock<<3))&2047;
            }
        }
#endif

        sectortype *pSector = &sector[pTSprite->sectnum];
        XSECTOR *pXSector;
        int nShade = pTSprite->shade;
        if (pSector->extra > 0)
        {
            pXSector = &xsector[pSector->extra];
        }
        else
        {
            pXSector = NULL;
        }
        if ((pSector->ceilingstat&1) && (pSector->floorstat&32768) == 0)
        {
            nShade += tileShade[pSector->ceilingpicnum]+pSector->ceilingshade;
        }
        else
        {
            nShade += tileShade[pSector->floorpicnum]+pSector->floorshade;
        }
        nShade += tileShade[pTSprite->picnum];
        pTSprite->shade = ClipRange(nShade, -128, 127);
        if ((pTSprite->flags&kHitagRespawn) && sprite[nSprite].owner == 3)
        {
            dassert(pTXSprite != NULL);
            pTSprite->xrepeat = 48;
            pTSprite->yrepeat = 48;
            pTSprite->shade = -128;
            pTSprite->picnum = 2272 + 2*pTXSprite->respawnPending;
            pTSprite->cstat &= ~514;
            if (viewUseItemRespawnMarkers(&sprite[nSprite]))
            {
                pTSprite->xrepeat = pTSprite->yrepeat = 48;
            }
            else
            {
                pTSprite->xrepeat = pTSprite->yrepeat = 0;
            }
        }
        if (spritesortcnt >= kMaxViewSprites) continue;
        if (pTXSprite && pTXSprite->burnTime > 0)
        {
            pTSprite->shade = ClipRange(pTSprite->shade-16-QRandom(8), -128, 127);
        }
        if (pTSprite->flags&256)
        {
            viewAddEffect(nTSprite, kViewEffectSmokeHigh);
        }
        if (pTSprite->flags&1024)
        {
            pTSprite->cstat |= 4;
        }
        if (pTSprite->flags&2048)
        {
            pTSprite->cstat |= 8;
        }
        switch (pTSprite->statnum) {
        case kStatDecoration: {
            switch (pTSprite->type) {
                case kDecorationCandle:
                    if (!pTXSprite || pTXSprite->state == 1) {
                        pTSprite->shade = -128;
                        viewAddEffect(nTSprite, kViewEffectPhase);
                    } else {
                        pTSprite->shade = -8;
                    }
                    break;
                case kDecorationTorch:
                    if (!pTXSprite || pTXSprite->state == 1) {
                        pTSprite->picnum++;
                        viewAddEffect(nTSprite, kViewEffectTorchHigh);
                    } else {
                        viewAddEffect(nTSprite, kViewEffectSmokeHigh);
                    }
                    break;
                default:
                    if (pXSector && pXSector->color)
                        viewApplyFloorPal(pTSprite, pSector->floorpal);
                    break;
            }
        }
        break;
        case kStatItem: {
            switch (pTSprite->type) {
                case kItemFlagABase:
                    if (pTXSprite && pTXSprite->state > 0 && gGameOptions.nGameType == kGameTypeTeams) {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectBigFlag);
                        if (pNTSprite) pNTSprite->pal = kFlagBluePal;
                    }
                    break;
                case kItemFlagBBase:
                    if (pTXSprite && pTXSprite->state > 0 && gGameOptions.nGameType == kGameTypeTeams) {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectBigFlag);
                        if (pNTSprite) pNTSprite->pal = kFlagRedPal;
                    }
                    break;
                case kItemFlagA:
                    pTSprite->pal = kFlagBluePal;
                    pTSprite->cstat |= 4;
                    break;
                case kItemFlagB:
                    pTSprite->pal = kFlagRedPal;
                    pTSprite->cstat |= 4;
                    break;
                default:
                    if (pTSprite->type >= kItemKeySkull && pTSprite->type < kItemKeyMax)
                        pTSprite->shade = -128;
                    if (pXSector && pXSector->color)
                        viewApplyFloorPal(pTSprite, pSector->floorpal);
                    break;
            }
        }
        break;
        case kStatProjectile: {
            switch (pTSprite->type) {
                case kMissileTeslaAlt:
                    pTSprite->yrepeat = 128;
                    pTSprite->cstat |= 32;
                    break;
                case kMissileTeslaRegular:
                    viewAddEffect(nTSprite, kViewEffectTesla);
                    break;
                case kMissileButcherKnife:
                    viewAddEffect(nTSprite, kViewEffectTrail);
                    break;
                case kMissileShell:
                case kMissileBullet: {
                    sectortype *pSector = &sector[pTSprite->sectnum];
                    int zDiff = getceilzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y);
                    zDiff = (pTSprite->z - zDiff) >> 8;
                    if ((pSector->ceilingstat&1) == 0 && zDiff < 64) {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectCeilGlow);
                        if (pNTSprite) {
                            pNTSprite->xrepeat >>= 3;
                            pNTSprite->yrepeat >>= 3;
                            pNTSprite->shade >>= 2;
                        }
                    }

                    zDiff = getflorzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y);
                    zDiff = (zDiff - pTSprite->z) >> 8;
                    if ((pSector->floorstat&1) == 0 && zDiff < 64) {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectFloorGlow);
                        if (pNTSprite) {
                            pNTSprite->xrepeat >>= 2;
                            pNTSprite->yrepeat >>= 2;
                            pNTSprite->shade >>= 1;
                        }
                    }
                    break;
                }
                case kMissileFlareRegular:
                case kMissileFlareAlt:
                    if (pTSprite->statnum == kStatFlare) {
                        dassert(pTXSprite != NULL);
                        if (pTXSprite->target == gView->nSprite) {
                            pTSprite->xrepeat = 0;
                            break;
                        }
                    }
                    
                    viewAddEffect(nTSprite, kViewEffectFlareHalo);
                    if (pTSprite->type != kMissileFlareRegular) break;
                    sectortype *pSector = &sector[pTSprite->sectnum];
                    
                    const char bCalcSlope = gGameOptions.bSectorBehavior && !VanillaMode();
                    int zDiff = bCalcSlope ? getceilzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) : pSector->ceilingz;
                    zDiff = (pTSprite->z - zDiff) >> 8;
                    if ((pSector->ceilingstat&1) == 0 && zDiff < 64) {
                        viewAddEffect(nTSprite, kViewEffectCeilGlow);
                    }
                    
                    zDiff = bCalcSlope ? getflorzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) : pSector->floorz;
                    zDiff = (zDiff - pTSprite->z) >> 8;
                    if ((pSector->floorstat&1) == 0 && zDiff < 64) {
                        viewAddEffect(nTSprite, kViewEffectFloorGlow);
                    }
                    break;
                }
            break;
        }
        case kStatDude:
        {
            if (pTSprite->type == kDudeHand && pTXSprite->aiState == &hand13A3B4)
            {
                spritetype *pTTarget = &sprite[pTXSprite->target];
                dassert(pTXSprite != NULL && pTTarget != NULL);
                if (IsPlayerSprite(pTTarget))
                {
                    pTSprite->xrepeat = 0;
                    break;
                }
            }

            if (pXSector && pXSector->color) viewApplyFloorPal(pTSprite, pSector->floorpal);
            if (powerupCheck(gView, kPwUpBeastVision) > 0)
            {
                pTSprite->shade = -128;
                while ((gGameOptions.nBeastVision == 1) && !VanillaMode() && (nSprite != gView->pSprite->index) && gKillMgr.AllowedType(&sprite[nSprite]) && !cansee(cX, cY, cZ, gView->pSprite->sectnum, pTSprite->x, pTSprite->y, pTSprite->z, pTSprite->sectnum)) // janky x-ray vision
                {
                    auto pNSprite = viewInsertTSprite(gView->pSprite->sectnum, 32767, pTSprite);
                    if (!pNSprite)
                        break;
                    pNSprite->ang = pTSprite->ang;
                    pNSprite->shade = -64;
                    pNSprite->pal = pTSprite->pal;
                    pNSprite->cstat = pTSprite->cstat;
                    pNSprite->cstat |= 2;
                    pNSprite->picnum = pTSprite->picnum;
                    pNSprite->x = interpolate(pTSprite->x, cX, 65536-(65536/0x30));
                    pNSprite->y = interpolate(pTSprite->y, cY, 65536-(65536/0x30));
                    pNSprite->z = interpolate(pTSprite->z, cZ, 65536-(65536/0x30));
                    pNSprite->xrepeat = pNSprite->yrepeat = 1;
                    break;
                }
            }

            if (IsPlayerSprite(pTSprite)) {
                PLAYER *pPlayer = &gPlayer[playerSlotFromType(pTSprite->type)];
                const char bIsTeammate = IsTargetTeammate(gView, pPlayer->pSprite);
                const char bIsDoppleganger = (gGameOptions.nGameType == kGameTypeTeams) && powerupCheck(pPlayer, kPwUpDoppleganger);
                const char bIsTeammateOrDoppleganger = bIsTeammate || bIsDoppleganger;
                if (powerupCheck(pPlayer, kPwUpShadowCloak) && !powerupCheck(gView, kPwUpBeastVision)) {
                    pTSprite->cstat |= 2;
                    pTSprite->pal = 5;
                }  else if (powerupCheck(pPlayer, kPwUpDeathMask) && (VanillaMode() || !bIsTeammateOrDoppleganger || (bIsTeammateOrDoppleganger && ((int)totalclock & 32)))) { // mute color if player has deathmask powerup (but don't do this if teammate)
                    pTSprite->shade = -128;
                    pTSprite->pal = 5;
                } else if (powerupCheck(pPlayer, kPwUpDoppleganger) && (VanillaMode() || !bIsTeammate)) {
                    if (!VanillaMode() && !(gGameOptions.uNetGameFlags&kNetGameFlagNoTeamColors) && (gGameOptions.uNetGameFlags&kNetGameFlagCalebOnly || !gProfile[gView->nPlayer].nModel))
                        pTSprite->pal = playerColorPalSprite(gView->teamIdPal);
                    else
                        pTSprite->pal = playerColorPalDefault(gView->teamIdPal);
                }
                
                if (powerupCheck(pPlayer, kPwUpReflectShots)) {
                    viewAddEffect(nTSprite, kViewEffectReflectiveBall);
                }

                auto const activity = gPlayerActivity[pPlayer->nPlayer];
                constexpr int chatTile = 9293; // optional notblood.pk3/TILES099.ART
                if (gShowTyping && activity != kActivityNone && !VanillaMode()) {
                    if (activity == kActivityMenu || !tilesiz[chatTile].x || !tilesiz[chatTile].y)
                    {
                        int top, bottom;
                        GetSpriteExtents(pTSprite, &top, &bottom);
                        int const tile = gItemData[kItemDeathMask - kItemBase].picnum;
                        NNB_AddOverheadIcon(*pTSprite, tile, pTSprite->z - top + (6 << 8),
                            NNB_IconRepeat(tile, 40), 0, true, 32767);
                    }
                    else
                    {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectFlag);
                        if (pNTSprite) {
                            pNTSprite->picnum = chatTile;
                            pNTSprite->x += mulscale30(Cos((gCameraAng + kAng90) & kAngMask), 96); // offset to the right
                            pNTSprite->y += mulscale30(Sin((gCameraAng + kAng90) & kAngMask), 96);
                            pNTSprite->z -= 12<<8; // offset up
                        }
                    }
                } else if ((gGameOptions.nGameType == kGameTypeTeams) && (gGameOptions.uNetGameFlags&kNetGameFlagHideWeaponsTeams)) {
                    if (pPlayer->pXSprite->health > 0) {
                        auto pNSprite = viewInsertTSprite(pTSprite->sectnum, 32767, pTSprite);
                        if (pNSprite)
                        {
                            pNSprite->x = pTSprite->x;
                            pNSprite->y = pTSprite->y;
                            pNSprite->z = pTSprite->z-(32<<8);
                            if (pPlayer->posture == kPostureCrouch) // if player is crouching
                                pNSprite->z += pPlayer->pPosture[pPlayer->lifeMode][pPlayer->posture].zOffset<<5;
                            pNSprite->z -= 5<<8; // offset up
                            pNSprite->picnum = 2275; // skull
                            pNSprite->shade = pTSprite->shade;
                            pNSprite->xrepeat = 36;
                            pNSprite->yrepeat = 36;
                            pNSprite->ang = (gCameraAng + kAng90) & kAngMask; // always face viewer
                            const int nPal = powerupCheck(pPlayer, kPwUpDoppleganger) ? playerColorPalSprite(gView->teamId) : playerColorPalSprite(pPlayer->teamId);
                            pNSprite->pal = nPal;
                            if (pPlayer == gView && gViewPos == VIEWPOS_1)
                                pNSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT;
                        }
                    }
                } else if (gShowWeapon && (gGameOptions.nGameType != kGameTypeSinglePlayer) && gView && ((pPlayer == gView && gViewPos == VIEWPOS_1) || !(gGameOptions.uNetGameFlags&kNetGameFlagHideWeaponsAlways))) {
                    const char bDrawDudeWeap = !(powerupCheck(pPlayer, kPwUpShadowCloak) && (gGameOptions.uNetGameFlags&kNetGameFlagHideWeaponsCloak)) || bIsTeammateOrDoppleganger || (pPlayer == gView && gViewPos == VIEWPOS_1); // don't draw enemy weapon if they are cloaked
                    if ((!VanillaMode() && bDrawDudeWeap) || (VanillaMode() && (pPlayer != gView)))
                        viewAddEffect(nTSprite, kViewEffectShowWeapon);
                }

                if (WeaponView(pPlayer)->flashEffect && (gView != pPlayer || gViewPos != VIEWPOS_0)) {
                    const char bTwoGuns = powerupCheck(pPlayer, kPwUpTwoGuns) && !gGameOptions.bQuadDamagePowerup && !VanillaMode();
                    auto pNTSprite = viewAddEffect(nTSprite, kViewEffectShoot);
                    if (pNTSprite) {
                        POSTURE *pPosture = &pPlayer->pPosture[pPlayer->lifeMode][pPlayer->posture];
                        pNTSprite->x += mulscale28(pPosture->zOffset, Cos(pTSprite->ang));
                        pNTSprite->y += mulscale28(pPosture->zOffset, Sin(pTSprite->ang));
                        pNTSprite->z = pPlayer->pSprite->z-pPosture->xOffset;
                        if (bTwoGuns) {
                            auto pNTSpriteOtherGun = viewAddEffect(nTSprite, kViewEffectShoot);
                            if (pNTSpriteOtherGun) {
                                pNTSpriteOtherGun->x += mulscale28(pPosture->zOffset, Cos(pTSprite->ang));
                                pNTSpriteOtherGun->y += mulscale28(pPosture->zOffset, Sin(pTSprite->ang));
                                pNTSpriteOtherGun->z = pPlayer->pSprite->z-pPosture->xOffset;

                                const int dx = mulscale30(Cos(pPlayer->pSprite->ang + 512), 128); // offset guns to left/right
                                const int dy = mulscale30(Sin(pPlayer->pSprite->ang + 512), 128);
                                pNTSprite->x += dx;
                                pNTSprite->y += dy;
                                pNTSpriteOtherGun->x -= dx;
                                pNTSpriteOtherGun->y -= dy;
                            }
                        }
                    }
                }

                if ((pPlayer->hasFlag > 0) && (gGameOptions.nGameType == kGameTypeTeams)) { // if teams mode and has flag
                    const char bThirdPerson = (pPlayer == gView) && (gViewPos != VIEWPOS_0) && !VanillaMode();
                    if (pPlayer->hasFlag&1)  {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectFlag);
                        if (pNTSprite) {
                            pNTSprite->pal = kFlagBluePal;
                            pNTSprite->cstat |= CSTAT_SPRITE_XFLIP;
                            if (bThirdPerson) // if viewing current player in third person, set flag to transparent
                                pNTSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT;
                        }
                    }
                    if (pPlayer->hasFlag&2) {
                        auto pNTSprite = viewAddEffect(nTSprite, kViewEffectFlag);
                        if (pNTSprite) {
                            pNTSprite->pal = kFlagRedPal;
                            pNTSprite->cstat |= CSTAT_SPRITE_XFLIP;
                            if (bThirdPerson) // if viewing current player in third person, set flag to transparent
                                pNTSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT;
                        }
                    }
                }
            }
            
            if (nSprite != gView->pSprite->index || gViewPos != VIEWPOS_0 || (gMirrorDrawing && !VanillaMode())) {
                if (getflorzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) >= cZ)
                {
                    viewAddEffect(nTSprite, kViewEffectShadow);
                }
            }
            
            #ifdef NOONE_EXTENSIONS
            if (gModernMap) { // add target spot indicator for patrol dudes
                XSPRITE* pTXSprite = &xsprite[pTSprite->extra];
                if (pTXSprite->dudeFlag4 && aiInPatrolState(pTXSprite->aiState) && pTXSprite->data3 > 0 && pTXSprite->data3 <= kMaxPatrolSpotValue)
                    viewAddEffect(nTSprite, kViewEffectSpotProgress);
            }
            #endif
            break;
        }
        case kStatTraps: {
            if (pTSprite->type == kTrapSawCircular) {
                if (pTXSprite->state) {
                    if (pTXSprite->data1) {
                        pTSprite->picnum = 772;
                        if (pTXSprite->data2)
                            viewAddEffect(nTSprite, kViewEffectSpear);
                    }
                } 
                else if (pTXSprite->data1) pTSprite->picnum = 773;
                else pTSprite->picnum = 656;
                
            }
            break;
        }
        case kStatThing: {
            if (pXSector && pXSector->color)
                viewApplyFloorPal(pTSprite, pSector->floorpal);

            if (pTSprite->type < kThingBase || pTSprite->type >= kThingMax || !gSpriteHit[nXSprite].florhit) {
                if ((pTSprite->flags & kPhysMove) && getflorzofslope(pTSprite->sectnum, pTSprite->x, pTSprite->y) >= cZ)
                    viewAddEffect(nTSprite, kViewEffectShadow);
            }
            const char bArmedBomb = (pTSprite->type == kThingArmedTNTStick) || (pTSprite->type == kThingArmedTNTBundle) || (pTSprite->type == kThingArmedProxBomb) || (pTSprite->type == kThingArmedRemoteBomb);
            if ((powerupCheck(gView, kPwUpBeastVision) > 0) && (gGameOptions.nBeastVision == 1) && !VanillaMode() && bArmedBomb && !cansee(cX, cY, cZ, gView->pSprite->sectnum, pTSprite->x, pTSprite->y, pTSprite->z, pTSprite->sectnum)) // janky x-ray vision
            {
                auto pNSprite = viewInsertTSprite(gView->pSprite->sectnum, 32767, pTSprite);
                if (!pNSprite)
                    break;
                pNSprite->ang = pTSprite->ang;
                pNSprite->shade = -64;
                pNSprite->pal = pTSprite->pal;
                pNSprite->cstat = pTSprite->cstat;
                pNSprite->cstat |= 2;
                pNSprite->picnum = pTSprite->picnum;
                pNSprite->x = interpolate(pTSprite->x, cX, 65536-(65536/0x30));
                pNSprite->y = interpolate(pTSprite->y, cY, 65536-(65536/0x30));
                pNSprite->z = interpolate(pTSprite->z, cZ, 65536-(65536/0x30));
                pNSprite->xrepeat = pNSprite->yrepeat = 1;
            }
        }
        break;
        }
    }

    for (int nTSprite = spritesortcnt-1; nTSprite >= nViewSprites; nTSprite--)
    {
        tspritetype *pTSprite = &tsprite[nTSprite];
        int nAnim = 0;
        switch (picanm[pTSprite->picnum].extra&7)
        {
            case 1:
            {
                int dX = cX - pTSprite->x;
                int dY = cY - pTSprite->y;
                RotateVector(&dX, &dY, 128-pTSprite->ang);
                nAnim = GetOctant(dX, dY);
                if (nAnim <= 4)
                {
                    pTSprite->cstat &= ~4;
                }
                else
                {
                    nAnim = 8 - nAnim;
                    pTSprite->cstat |= 4;
                }
                break;
            }
            case 2:
            {
                int dX = cX - pTSprite->x;
                int dY = cY - pTSprite->y;
                RotateVector(&dX, &dY, 128-pTSprite->ang);
                nAnim = GetOctant(dX, dY);
                break;
            }
        }
        while (nAnim > 0)
        {
            pTSprite->picnum += picanm[pTSprite->picnum].num+1;
            nAnim--;
        }
    }

#ifdef NOONE_EXTENSIONS
    if (gModernMap) lasersProcessView3D(cX, cY, cZ, cA, -1, 0);
#endif

    bool const host = gNetMode != NETWORK_CLIENT;
    if (NNB_SkinsVisible(myconnectindex, host))
        for (int i = 0; i < nViewSprites && i < spritesortcnt; ++i)
        {
            auto &t = tsprite[i];
            if ((unsigned)t.owner >= MAXSPRITES || !IsPlayerSprite(&sprite[t.owner]))
                continue;
            int const slot = playerSlotFromType(sprite[t.owner].type);
            auto const &p = gPlayer[slot];
            if (p.nSprite != t.owner || !p.pXSprite || (unsigned)p.lifeMode >= kModeMax)
                continue;
            int const pack = NNB_PlayerSkin(slot, myconnectindex, host);
            if (!pack)
                continue;
            auto const pose = p.pXSprite->health <= 0 ? NNB_SkinPose::Dead
                            : p.posture == kPostureSwim ? NNB_SkinPose::Swim
                            : p.posture == kPostureCrouch ? NNB_SkinPose::Crouch
                            : p.flashEffect ? NNB_SkinPose::Fire
                            : zvel[t.owner] < -4096 ? NNB_SkinPose::Jump
                            : zvel[t.owner] > 4096 ? NNB_SkinPose::Fall
                            : xvel[t.owner] || yvel[t.owner] ? NNB_SkinPose::Run : NNB_SkinPose::Stand;
            // The camera is measured from the actor's centre. Use the
            // standing sequence for the full body, including scale effects.
            int tile, repeat;
            if (seqFirstFrame(dudeInfo[kDudePlayer1 - kDudeBase].seqStartID, &tile, &repeat)
                && (unsigned)tile < MAXTILES)
            {
                if (repeat && p.pXSprite->scale)
                    repeat = ClipRange(mulscale8(repeat, p.pXSprite->scale), 0, 255);
                int const height = tilesiz[tile].y * (repeat ? repeat : t.yrepeat);
                NNB_DrawPlayerSkin(&t, slot, pack, cX, cY, pose, height);
            }
        }

    NNB_ZpAddTsprites();    // NNBuild: what this player's own shots hit
}

int othercameradist = 1280;
int cameradist = -1;
int othercameraclock, cameraclock;

void CalcOtherPosition(spritetype *pSprite, int *pX, int *pY, int *pZ, int *vsectnum, int nAng, fix16_t zm)
{
    int vX = mulscale30(-Cos(nAng), 1280);
    int vY = mulscale30(-Sin(nAng), 1280);
    int vZ = fix16_to_int(mulscale3(zm, 1280))-(16<<8);
    int bakCstat = pSprite->cstat;
    pSprite->cstat &= ~256;
    dassert(*vsectnum >= 0 && *vsectnum < kMaxSectors);
    FindSector(*pX, *pY, *pZ, vsectnum);
    short nHSector;
    int hX, hY;
    vec3_t pos = {*pX, *pY, *pZ};
    hitdata_t hitdata;
    hitscan(&pos, *vsectnum, vX, vY, vZ, &hitdata, CLIPMASK1);
    nHSector = hitdata.sect;
    hX = hitdata.xyz.x;
    hY = hitdata.xyz.y;
    int dX = hX-*pX;
    int dY = hY-*pY;
    if (klabs(vX)+klabs(vY) > klabs(dX)+klabs(dY))
    {
        *vsectnum = nHSector;
        dX -= ksgn(vX)<<6;
        dY -= ksgn(vY)<<6;
        int nDist;
        if (klabs(vX) > klabs(vY))
        {
            nDist = ClipHigh(divscale16(dX,vX), othercameradist);
        }
        else
        {
            nDist = ClipHigh(divscale16(dY,vY), othercameradist);
        }
        othercameradist = nDist;
    }
    *pX += mulscale16(vX, othercameradist);
    *pY += mulscale16(vY, othercameradist);
    *pZ += mulscale16(vZ, othercameradist);
    othercameradist = ClipHigh(othercameradist+(((int)(totalclock-othercameraclock))<<10), 65536);
    othercameraclock = (int)totalclock;
    if (*vsectnum >= 0 && *vsectnum < kMaxSectors)
        FindSector(*pX, *pY, *pZ, vsectnum);
    else // sector was not found, likely viewpoint is within wall - use sprite sect and continue
        *vsectnum = pSprite->sectnum;
    dassert(*vsectnum >= 0 && *vsectnum < kMaxSectors);
    pSprite->cstat = bakCstat;
}

void CalcPosition(spritetype *pSprite, int *pX, int *pY, int *pZ, int *vsectnum, int nAng, fix16_t zm)
{
    int vX = mulscale30(-Cos(nAng), 1280);
    int vY = mulscale30(-Sin(nAng), 1280);
    int vZ = fix16_to_int(mulscale3(zm, 1280))-(16<<8);
    int bakCstat = pSprite->cstat;
    pSprite->cstat &= ~256;
    dassert(*vsectnum >= 0 && *vsectnum < kMaxSectors);
    FindSector(*pX, *pY, *pZ, vsectnum);
    short nHSector;
    int hX, hY;
    hitscangoal.x = hitscangoal.y = 0x1fffffff;
    vec3_t pos = { *pX, *pY, *pZ };
    hitdata_t hitdata;
    hitscan(&pos, *vsectnum, vX, vY, vZ, &hitdata, CLIPMASK1);
    nHSector = hitdata.sect;
    hX = hitdata.xyz.x;
    hY = hitdata.xyz.y;
    int dX = hX-*pX;
    int dY = hY-*pY;
    if (klabs(vX)+klabs(vY) > klabs(dX)+klabs(dY))
    {
        *vsectnum = nHSector;
        dX -= ksgn(vX)<<6;
        dY -= ksgn(vY)<<6;
        int nDist;
        if (klabs(vX) > klabs(vY))
        {
            nDist = ClipHigh(divscale16(dX,vX), cameradist);
        }
        else
        {
            nDist = ClipHigh(divscale16(dY,vY), cameradist);
        }
        cameradist = nDist;
    }
    *pX += mulscale16(vX, cameradist);
    *pY += mulscale16(vY, cameradist);
    *pZ += mulscale16(vZ, cameradist);
    cameradist = ClipHigh(cameradist+(((int)(totalclock-cameraclock))<<10), 65536);
    cameraclock = (int)totalclock;
    dassert(*vsectnum >= 0 && *vsectnum < kMaxSectors);
    FindSector(*pX, *pY, *pZ, vsectnum);
    pSprite->cstat = bakCstat;
}

inline bool viewPaused(void)
{
    if (gDemo.bPlaying || BL_DemoWatching())
        return false;
    return gPaused || gEndGameMgr.at0 || (gGameOptions.nGameType == kGameTypeSinglePlayer && (gGameMenuMgr.m_bActive || ((osd->flags & OSD_DRAW) == OSD_DRAW)));
}

inline void viewAimReticle(PLAYER *pPlayer, int defaultHoriz, fix16_t q16slopehoriz, float fFov)
{
    const int32_t nStat = r_usenewaspect ? RS_AUTO : RS_AUTO | RS_STRETCH;
    const char bBannedWeapon = (pPlayer->curWeapon == kWeaponNone) || (pPlayer->curWeapon == kWeaponTNT) || (pPlayer->curWeapon == kWeaponProxyTNT) || (pPlayer->curWeapon == kWeaponRemoteTNT);
    const char bShowAutoAimTarget = (gAimReticle == 2) && pPlayer->aimTargetsCount && !bBannedWeapon;
    const char bPaused = viewPaused();
    int q16SlopeTilt = fix16_from_float(0.82f);
    int cX = 160;
    int cY = defaultHoriz;
    if (!gCenterHoriz && (MIRRORMODE & 2)) // offset crosshair if mirror mode is set to vertical mode
        cY += 19;
    cX <<= 16;
    cY <<= 16;

    static int cXOld = cX, cYOld = cY;
    if (bShowAutoAimTarget) // move crosshair depending on autoaim target
    {
        const int q16hfov = divscale16(90, gFov);
        const int q16vfov = Blrintf(float(fix16_one) * fFov);
        int cZ = pPlayer->relAim.dy * 160 / pPlayer->relAim.dx; // calculate aiming target offset from center
        cX += mulscale16(cZ<<16, q16hfov) * (MIRRORMODE & 1 ? -1 : 1); // scale to current fov
        if (MIRRORMODE & 2) // mirror mode flip
            cZ = -cZ;
        cZ = mulscale16((8<<4)<<16, q16vfov)>>16; // calculate vertical fov scale
        cZ = (pPlayer->relAim.dz / cZ)<<16; // convert target z to on screen units
        if (MIRRORMODE & 2) // mirror mode flip
            cZ = -cZ;
        cY += cZ;

        if (gSlopeTilting) // scale tilt with fov
            q16SlopeTilt = mulscale16(q16SlopeTilt, q16hfov);
    }
    if (gAimReticleOffsetX)
        cX += ((MIRRORMODE & 1) ? -gAimReticleOffsetX : gAimReticleOffsetX)<<15;
    if (gAimReticleOffsetY)
        cY += ((MIRRORMODE & 2) ? -gAimReticleOffsetY : gAimReticleOffsetY)<<15;

    if (!bPaused && gViewInterpolate && ((cXOld != cX) || (cY != cYOld)))
    {
        int nSteps = gFrameRate / kTicsPerSec; // get number of steps to interpolate using current fps
        if (nSteps >= 2) // if fps is double the game tickrate (60 and above), interpolate position
        {
            nSteps >>= 1; // reduce the interpolation speed by half so crosshair doesn't behave too snappy
            const int nInterpolate = ClipLow(gInterpolate, 1) / nSteps;
            cX = interpolate(cXOld, cX, nInterpolate);
            cY = interpolate(cYOld, cY, nInterpolate);
        }
    }
    cXOld = cX, cYOld = cY;

    if (gSlopeTilting && (gSlopeReticle || bShowAutoAimTarget)) // adjust crosshair for slope tilting/auto aim
    {
        q16SlopeTilt = mulscale16(q16slopehoriz, q16SlopeTilt);
        if (MIRRORMODE & 2) // mirror mode flip
            q16SlopeTilt = -q16SlopeTilt;
        cY += q16SlopeTilt;
    }

    rotatesprite(cX, cY, 65536, 0, kCrosshairTile, 0, g_isAlterDefaultCrosshair ? CROSSHAIR_PAL : 0, nStat, gViewX0, gViewY0, gViewX1, gViewY1);
}

// by NoOne: show warning msgs in game instead of throwing errors (in some cases)
void viewSetSystemMessage(const char* pMessage, ...) {
    if (netResyncTickAgain()) // NNBuild: a tick run again after a state of the host's was taken: it was said the first time
        return;
    char buffer[1024]; va_list args; va_start(args, pMessage);
    vsprintf(buffer, pMessage, args);
    
    if (gGameOptions.nGameType != kGameTypeSinglePlayer)
        OSD_RememberMessage(buffer);
    OSD_Printf("%s\n", buffer); // print it also in console
    gGameMessageMgr.Add(buffer, 15, 7, MESSAGE_PRIORITY_NORMAL);
}

// NNBuild: a message of the match run ahead (glue/nnbahead.h). It is kept
// under a number its words make; the ones this player's own doing gave are
// said at once (viewAheadMessageShow, net_ahead.cpp), and not again when the
// match says them.
static struct
{
    uint32_t nId;
    char text[256];
    int nPal, nPriority, nPal1, nPal2;
    bool bColor;
} s_aheadMessage[8];
static unsigned s_nAheadMessage;

static uint32_t viewMessageId(const char *pMessage)
{
    uint32_t h = 2166136261u;
    for (; *pMessage; pMessage++)
        h = (h ^ (uint8_t)*pMessage) * 16777619u;
    return h & 0xffffff;
}

// True: the message is not to be said now.
static bool viewAheadMessage(const char *pMessage, int nPal, int nPriority, int nPal1, int nPal2, bool bColor)
{
    if (g_nnbAhead)
    {
        auto &m = s_aheadMessage[s_nAheadMessage++ % ARRAY_SIZE(s_aheadMessage)];
        m.nId = viewMessageId(pMessage);
        Bstrncpyz(m.text, pMessage, sizeof(m.text));
        m.nPal = nPal, m.nPriority = nPriority, m.nPal1 = nPal1, m.nPal2 = nPal2, m.bColor = bColor;
        NNB_AheadQuote((int)m.nId);
        return true;
    }
    return gBloodSimDepth && NNB_AheadQuotedBefore((int)viewMessageId(pMessage), gNetFifoTail - 1);
}

void viewAheadMessageShow(int nId)
{
    for (auto const &m : s_aheadMessage)
        if (m.nId == (uint32_t)nId && m.text[0])
        {
            char text[256];
            Bstrncpyz(text, m.text, sizeof(text));
            int const nDepth = gBloodSimDepth;
            gBloodSimDepth = 0;
            if (m.bColor)
                viewSetMessageColor(text, m.nPal, (MESSAGE_PRIORITY)m.nPriority, m.nPal1, m.nPal2);
            else
                viewSetMessage(text, m.nPal, (MESSAGE_PRIORITY)m.nPriority);
            gBloodSimDepth = nDepth;
            return;
        }
}

void viewSetMessage(const char *pMessage, const int nPal, const MESSAGE_PRIORITY nPriority)
{
    if (viewAheadMessage(pMessage, nPal, nPriority, 0, 0, false))   // NNBuild
        return;
    if (netResyncTickAgain()) // NNBuild: a tick run again after a state of the host's was taken: it was said the first time
        return;
    if (gGameOptions.nGameType != kGameTypeSinglePlayer)
        OSD_RememberMessage(pMessage);
    OSD_Printf("%s\n", pMessage);
    gGameMessageMgr.Add(pMessage, 15, nPal, nPriority);
}

void viewSetMessageColor(char *pMessage, const int nPal, const MESSAGE_PRIORITY nPriority, const int nPal1, const int nPal2)
{
    if (viewAheadMessage(pMessage, nPal, nPriority, nPal1, nPal2, true))   // NNBuild
        return;
    if (netResyncTickAgain()) // NNBuild: a tick run again after a state of the host's was taken: it was said the first time
        return;
    int nColorPart = 0;
    int nColorOffsets[4] = {-1, -1, -1, -1}; // stores 4 points in string where color is to be set for player names/flags
    size_t nLength = strlen(pMessage);

    for (size_t i = 0; i < nLength; i++)
    {
        if (pMessage[i] != '\r') // this is the start/stop flag used to detect color offsets
            continue;
        Bmemmove((void *)&pMessage[i], (void *)&pMessage[i + 1], nLength - i); // remove \r character from string
        if (nColorPart < 4)
        {
            nColorOffsets[nColorPart] = i;
            nColorPart++;
        }
        nLength--;
    }
    if ((nColorPart != 2) && (nColorPart != 4)) // something went very wrong, don't color message
        nColorOffsets[0] = nColorOffsets[1] = nColorOffsets[2] = nColorOffsets[3] = -1;

    if (gGameOptions.nGameType != kGameTypeSinglePlayer)
        OSD_RememberMessage(pMessage);
    OSD_Printf("%s\n", pMessage);
    if ((nPal == nPal1) || VanillaMode())
    {
        gGameMessageMgr.Add(pMessage, 15, nPal, nPriority);
        return;
    }

    COLORSTR colorStr = {nPal1, nPal2, {nColorOffsets[0], nColorOffsets[1]}, {nColorOffsets[2], nColorOffsets[3]}}; // set info for coloring sub-strings within string
    gGameMessageMgr.Add(pMessage, 15, nPal, nPriority, &colorStr);
}

void viewDisplayMessage(void)
{
    gGameMessageMgr.Display();
}

char errMsg[256];

void viewSetErrorMessage(const char *pMessage)
{
    if (!pMessage)
    {
        strcpy(errMsg, "");
    }
    else
    {
        strcpy(errMsg, pMessage);
    }
}

void DoLensEffect(void)
{
    char *d = (char*)waloff[LENSBUFFER];
    dassert(d != NULL);
    char *s = (char*)waloff[CRYSTALBALLBUFFER];
    dassert(s != NULL);
    for (int i = 0; i < kLensSize*kLensSize; i++, d++)
    {
        if (lensTable[i] >= 0)
            *d = s[lensTable[i]];
    }
    tileInvalidate(LENSBUFFER, -1, -1);
}

void UpdateDacs(int nPalette, bool bNoTint)
{
    static RGB newDAC[256];
    static int oldPalette;
    if (oldPalette != nPalette)
    {
        scrSetPalette(nPalette);
        oldPalette = nPalette;
    }

    int nRed = 0, nGreen = 0, nBlue = 0;
    if (!bNoTint && gView != nullptr)
    {
        int const pain = ClipHigh(gView->painEffect, 85);
        nRed = gView->pickupEffect + pain*2 - gView->blindEffect - (gView->chokeEffect >> 6);
        nGreen = gView->pickupEffect - pain*3 - gView->blindEffect - (gView->chokeEffect >> 5);
        nBlue = -gView->pickupEffect - pain*3 - gView->blindEffect - (gView->chokeEffect >> 6);
    }

#ifdef USE_OPENGL
    if (videoGetRenderMode() >= REND_POLYMOST)
    {
        gLastPal = 0;
        polytint_t *tint = &hictinting[MAXPALOOKUPS-1];
        tint->f = 0;
        switch (nPalette)
        {
        case 0:
        default:
            tint->r = 255;
            tint->g = 255;
            tint->b = 255;
            break;
        case 1:
            tint->r = 132;
            tint->g = 164;
            tint->b = 255;
            break;
        case 2:
            tint->r = 255;
            tint->g = 126;
            tint->b = 105;
            break;
        case 3:
            tint->r = 162;
            tint->g = 186;
            tint->b = 15;
            break;
        case 4:
            tint->r = 255;
            tint->g = 255;
            tint->b = 255;
            break;
        }
        videoSetPalette(0, nPalette, 2);
        videoSetScreenTint(nRed, nGreen, nBlue);
    }
    else
#endif
    {
        gLastPal = nPalette;
        for (int i = 0; i < 256; i++)
        {
            newDAC[i].red = ClipRange(baseDAC[i].red + nRed, 0, 255);
            newDAC[i].green = ClipRange(baseDAC[i].green + nGreen, 0, 255);
            newDAC[i].blue = ClipRange(baseDAC[i].blue + nBlue, 0, 255);
        }
        if (memcmp(newDAC, curDAC, 768) != 0)
        {
            memcpy(curDAC, newDAC, 768);
            gSetDacRange(0, 256, curDAC);
        }
    }
}

char otherMirrorGotpic[2];
char bakMirrorGotpic[2];
// int gVisibility;

int deliriumTilt, deliriumTurn, deliriumPitch;
int gScreenTiltO, deliriumTurnO, deliriumPitchO;

int gShowFrameRate = 1;

void viewUpdateDelirium(void)
{
    gScreenTiltO = gScreenTilt;
    deliriumTurnO = deliriumTurn;
    deliriumPitchO = deliriumPitch;
    int powerCount;
    if ((powerCount = powerupCheck(gView, kPwUpDeliriumShroom)) != 0)
    {
        int tilt1 = 170, tilt2 = 170, pitch = 20;
        int timer = (int)gFrameClock << 1;
        if (powerCount < 512)
        {
            int powerScale = (powerCount<<16) / 512;
            tilt1 = mulscale16(tilt1, powerScale);
            tilt2 = mulscale16(tilt2, powerScale);
            pitch = mulscale16(pitch, powerScale);
        }
        int sin2 = costable[(2*timer-512)&2047] / 2;
        int sin3 = costable[(3*timer-512)&2047] / 2;
        gScreenTilt = mulscale30(sin2+sin3,tilt1);
        int sin4 = costable[(4*timer-512)&2047] / 2;
        deliriumTurn = mulscale30(sin3+sin4,tilt2);
        int sin5 = costable[(5*timer-512)&2047] / 2;
        deliriumPitch = mulscale30(sin4+sin5,pitch);
        return;
    }
    gScreenTilt = ((gScreenTilt+1024)&2047)-1024;
    if (gScreenTilt > 0)
    {
        gScreenTilt -= 8;
        if (gScreenTilt < 0)
            gScreenTilt = 0;
    }
    else if (gScreenTilt < 0)
    {
        gScreenTilt += 8;
        if (gScreenTilt >= 0)
            gScreenTilt = 0;
    }
}

int shakeHoriz, shakeAngle, shakeX, shakeY, shakeZ, shakeBobX, shakeBobY;

void viewUpdateShake(void)
{
    shakeHoriz = 0;
    shakeAngle = 0;
    shakeX = 0;
    shakeY = 0;
    shakeZ = 0;
    shakeBobX = 0;
    shakeBobY = 0;
    if (gView->flickerEffect)
    {
        int nValue = ClipHigh(gView->flickerEffect * 8, 2000);
        shakeHoriz += QRandom2(nValue >> 8);
        shakeAngle += QRandom2(nValue >> 8);
        shakeX += QRandom2(nValue >> 4);
        shakeY += QRandom2(nValue >> 4);
        shakeZ += QRandom2(nValue);
        shakeBobX += QRandom2(nValue);
        shakeBobY += QRandom2(nValue);
    }
    if (gView->quakeEffect)
    {
        int nValue = ClipHigh(gView->quakeEffect * 8, 2000);
        shakeHoriz += QRandom2(nValue >> 8);
        shakeAngle += QRandom2(nValue >> 8);
        shakeX += QRandom2(nValue >> 4);
        shakeY += QRandom2(nValue >> 4);
        shakeZ += QRandom2(nValue);
        shakeBobX += QRandom2(nValue);
        shakeBobY += QRandom2(nValue);
    }
}

float r_ambientlight = 1.0, r_ambientlightrecip = 1.0;

int gLastPal = 0;

int32_t g_frameRate;

static char bRenderScaleRefresh = 0;


void viewDrawScreen(void)
{
    int nPalette = 0;
    static ClockTicks lastUpdate;
    int defaultHoriz = gCenterHoriz ? 100 : 90;

    // NNBuild: what this player did, as the match will have it (zero ping: the
    // match run ahead, glue/nnbahead.h). Before the picture glides anything:
    // the run starts from the match's state as it is.
    netAheadFrame(true);
    if (!gDemo.bPlaying && !BL_DemoWatching())
        gameRefreshViewInput();

    // NNBuild: the view and the messages under the bar of players as it is now.
    if (s_viewBarRows != viewBarRows())
        viewResizeView(gViewSize);

#ifdef USE_OPENGL
    polymostcenterhoriz = defaultHoriz;
#endif
    ClockTicks delta = totalclock - lastUpdate;
    if (delta < 0)
        delta = 0;
    lastUpdate = totalclock;
    if (BL_DemoWatching())
        gInterpolate = BL_DemoSmooth();
    else if (!viewPaused())
    {
        gInterpolate = ((totalclock-gNetFifoClock)+kTicsPerFrame).toScale16()/kTicsPerFrame;
    }
    if (gInterpolate < 0 || gInterpolate > 65536)
    {
        gInterpolate = ClipRange(gInterpolate, 0, 65536);
    }
    bool const worldNetwork = numplayers > 1 && !BL_DemoWatching();
    bool const worldClient = gNetMode == NETWORK_CLIENT && worldNetwork;
    worldSpriteRatio = worldClient ? NNB_SimClockRatio(&worldClock, 1000.0 / kTicsPerSec, timerGetFractionalTicks()) : gInterpolate;
    static nnb_liftview_t lift;
    lift.sample(worldNetwork && gViewInterpolate && gView == gMe && gPrediction && gMe && gMe->pXSprite && gMe->pXSprite->health > 0 &&
                predict.at6a == 0 && (predict.at75.florhit & 0xc000) == 0x4000 ? predict.at68 : -1);
    s_netMotion.begin(worldNetwork && gViewInterpolate, gFrame, 1000. / kTicsPerSec, worldSpriteRatio);
    if (gViewInterpolate)
    {
        CalcInterpolations();
    }
    NNB_AheadDrawBegin(gInterpolate);   // NNBuild: (and back right before the glides are: NNB_AheadDrawEnd)

    rotatespritesmoothratio = !viewPaused() ? gInterpolate : 65536;

    if (gViewMode == 3 || gViewMode == 4 || gOverlayMap)
    {
        char bDoLighting = !gSlowRoomFlicker;
        if (gSlowRoomFlicker) // slow down sector lighting
        {
            const int kSectorLightingSpeed = kTicsPerFrame*2; // process sector lighting at half speed
            static ClockTicks nLastFrameClock = 0;
            const ClockTicks nDelta = (gFrameClock - nLastFrameClock);
            bDoLighting = (nDelta < 0) || (nDelta >= kSectorLightingSpeed);
            if (bDoLighting)
                nLastFrameClock = gFrameClock;
        }
        if (bDoLighting)
            DoSectorLighting();
    }
    if (gViewMode == 3 || gOverlayMap)
    {
        int yxAspect = yxaspect;
        int viewingRange = viewingrange;
        if (r_usenewaspect)
        {
            newaspect_enable = 1;
            videoSetCorrectedAspect();
        }
        const float fFov = tanf(gFov * (PI/360.f));
        const int viewingRange_fov = Blrintf(float(viewingrange) * fFov);
        renderSetAspect(viewingRange_fov, yxaspect);
        int cX = gView->pSprite->x;
        int cY = gView->pSprite->y;
        gViewSpritePredictLoc.z = gView->pSprite->z;
        int cZ = gView->zView;
        int zDelta = gView->zWeapon-gView->zView-(12<<8);
        fix16_t cA = gView->q16ang;
        fix16_t q16horiz = gView->q16horiz;
        fix16_t q16slopehoriz = gView->q16slopehoriz;
        int v74 = gView->bobWidth;
        int v8c = gView->bobHeight;
        int v4c = gView->swayWidth;
        int v48 = gView->swayHeight;
        int nSectnum = gView->pSprite->sectnum;
        bool const liveAim = gView == gMe && (numplayers <= 1 || gPrediction) && gView->pXSprite->health != 0 && !gDemo.bPlaying && !BL_DemoWatching() && !VanillaMode();
        if (gViewInterpolate)
        {
            if (numplayers > 1 && gView == gMe && gPrediction && gMe->pXSprite->health > 0)
            {
                int const cameraRatio = NNB_PredictDrawRatio(cameraFraction, gBloodPredict.cursor, (int32_t)gNetFifoClock, gInterpolate);
                nSectnum = predict.at68;
                cX = interpolate(predictOld.at50, predict.at50, cameraRatio);
                cY = interpolate(predictOld.at54, predict.at54, cameraRatio);
                cZ = interpolate(predictOld.at38, predict.at38, cameraRatio);
                zDelta = interpolate(predictOld.at34, predict.at34, cameraRatio);
                cA = interpolateangfix16(predictOld.at30, predict.at30, cameraRatio);
                q16horiz = interpolate(predictOld.at24, predict.at24, cameraRatio);
                q16slopehoriz = interpolate(predictOld.at28, predict.at28, cameraRatio);
                v74 = interpolate(predictOld.atc, predict.atc, cameraRatio);
                v8c = interpolate(predictOld.at8, predict.at8, cameraRatio);
                v4c = interpolate(predictOld.at1c, predict.at1c, cameraRatio);
                v48 = interpolate(predictOld.at18, predict.at18, cameraRatio);
                gViewSpritePredictLoc.z = interpolate(predictOld.at58, predict.at58, cameraRatio);
                nnb_viewpath_t const path{cX, cY};
                NNB_PredictEaseCamera(&gBloodPredictEase, timerGetClockSampleMs(), &cX, &cY, &cZ, &nSectnum);   // (a correction fading out)
                if (!liveAim)
                {
                    auto aim = poseAim.aim;
                    // This view interpolates the projected horizon, not look angles.
                    aim.pending[1] = aim.carried[1] = 0;
                    NNB_PredictDrawAim(cameraAim, gBloodPredict.cursor, timerGetClockSampleMs(), cameraRatio, predictOld.at30, predict.at30,
                                       predictOld.at24, predict.at24, cA, q16horiz, aim);
                }
                auto const &body = *gMe->pSprite;
                NNB_PredictDrawGap(cameraGap, gBloodPredict.cursor, 1000. / kTicsPerSec,
                                   cX, cY, cZ, cA, q16horiz, nSectnum, !liveAim, 0,
                                   { gNetFifoTail, gMe->nSprite, body.x, body.y, body.z },
                                   { predict.at50 - (double)predictOld.at50, predict.at54 - (double)predictOld.at54 });
                path.clip(cameraGap, cX, cY, cZ, nSectnum, [&](auto block) {
                    for (int p = connecthead; p >= 0; p = connectpoint2[p])
                        if (p != myconnectindex && !playerIsSpectator(p) && gPlayer[p].pSprite)
                        {
                            auto const &s = *gPlayer[p].pSprite;
                            auto const &o = gPrevSpriteLoc[s.index];
                            auto other = nnb_contact_t::at(s, {s.x, s.y, s.z}, {o.x, o.y, o.z}, viewRemotePlayerRatio(s.index));
                            if (gViewInterpolate && TestBitString(gInterpolateSprite, s.index) && !(s.flags & 512))
                                s_netMotion.follow(s.index, other);
                            block(other);
                        }
                });
            }
            else
            {
                VIEW *pView = &gPrevView[gViewIndex];
                cX = interpolate(pView->at50, cX, gInterpolate);
                cY = interpolate(pView->at54, cY, gInterpolate);
                cZ = interpolate(pView->at38, cZ, gInterpolate);
                zDelta = interpolate(pView->at34, zDelta, gInterpolate);
                cA = interpolateangfix16(pView->at30, cA, gInterpolate);
                q16horiz = interpolate(pView->at24, q16horiz, gInterpolate);
                q16slopehoriz = interpolate(pView->at28, q16slopehoriz, gInterpolate);
                v74 = interpolate(pView->atc, v74, gInterpolate);
                v8c = interpolate(pView->at8, v8c, gInterpolate);
                v4c = interpolate(pView->at1c, v4c, gInterpolate);
                v48 = interpolate(pView->at18, v48, gInterpolate);
                gViewSpritePredictLoc.z = interpolate(pView->at58, gViewSpritePredictLoc.z, gInterpolate);
            }
        }
        if (liveAim)
        {
            fix16_t q16look;
            cA = gViewAngle;
            q16look = gViewLook;
            if (numplayers > 1)
            {
                auto const aim = poseAim.aim;
                cA = (int32_t)(((uint32_t)cA + (uint32_t)aim.pending[0]) & 0x7ffffff);
                int64_t const target = (int64_t)q16look + 8LL * aim.pending[1];
                q16look = (fix16_t)ClipRange(target, (int64_t)F16(-347), (int64_t)F16(289));
                NNB_PredictLiveAim(liveCameraAim, timerGetClockSampleMs(), cA, q16look);
                q16look = fix16_clamp(q16look, F16(-347), F16(289));
            }
            q16horiz = fix16_from_float(100.f * tanf(fix16_to_float(q16look) * fPI / 1024.f));
        }
        if (!liveAim || numplayers <= 1)
            liveCameraAim = {};
        if (BL_DemoWatching())
            gViewAngle = cA;
        // NNBuild: on a lift this player has started, the view rides it as it
        // is drawn (zero ping, NNB_AheadFloorMoved).
        if (gView == gMe)
        {
            cZ += NNB_AheadViewFloorMoved(nSectnum, cX, cY, cZ);
            lift.place(nSectnum, predict.at38, cZ);
        }
        gViewSpritePredictLoc.x = cX, gViewSpritePredictLoc.y = cY, gViewSpritePredictLoc.ang = cA;
        if (gView == gMe && gViewPos == VIEWPOS_0 && gMe->pSprite)
            s_netMotion.camera(cX, cY, cZ, nSectnum, gMe->pSprite->clipdist);
        if (gView == gMe && numplayers > 1)
            NNB_AheadPlayerDrawn(nSectnum, { cX, cY, gViewSpritePredictLoc.z });
        if (gView == gMe)   // (NNBuild, tests: NNB_VIEWTRACE)
            viewtrace_frame((BUTTON(gamefunc_Move_Forward) ? VIEWTRACE_FORWARD : 0) |
                            (BUTTON(gamefunc_Move_Backward) ? VIEWTRACE_BACKWARD : 0) |
                            (BUTTON(gamefunc_Turn_Left) ? VIEWTRACE_TURNLEFT : 0) |
                            (BUTTON(gamefunc_Turn_Right) ? VIEWTRACE_TURNRIGHT : 0) |
                            (BUTTON(gamefunc_Strafe_Left) ? VIEWTRACE_STRAFELEFT : 0) |
                            (BUTTON(gamefunc_Strafe_Right) ? VIEWTRACE_STRAFERIGHT : 0) |
                            (BUTTON(gamefunc_Jump) ? VIEWTRACE_JUMP : 0) |
                            (BUTTON(gamefunc_Crouch) ? VIEWTRACE_CROUCH : 0),
                            cX, cY, cZ, cA, q16horiz, gNetFifoTail, gBloodPredict.cursor);
        if (gView == gMe && viewtrace_file())
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
            {
                auto const *s = gPlayer[p].pSprite;
                if (!s || p == myconnectindex || playerIsSpectator(p))
                    continue;
                auto const &o = gPrevSpriteLoc[s->index];
                int const ratio = viewRemotePlayerRatio(s->index);
                auto const at = s_netMotion.observed(s->index, s->sectnum,
                    interpolate(o.x, s->x, ratio), interpolate(o.y, s->y, ratio), interpolate(o.z, s->z, ratio));
                viewtrace_other(at.x, at.y, at.z);
                break;
            }
        viewUpdateShake();
        q16horiz += fix16_from_int(shakeHoriz);
        cA += fix16_from_int(shakeAngle);
        cX += shakeX;
        cY += shakeY;
        cZ += shakeZ;
        v4c += shakeBobX;
        v48 += shakeBobY;
        int const nShotTilt = WeaponView(gView)->tiltEffect;
        const fix16_t q16tilt = fix16_from_int(mulscale30(0x40000000-Cos(nShotTilt<<2), 30));
        if (gViewInterpolate && (nShotTilt > 0) && !VanillaMode())
            q16horiz += interpolate(fix16_from_int(mulscale30(0x40000000-Cos((nShotTilt+4)<<2), 30)), q16tilt, gInterpolate);
        else
            q16horiz += q16tilt;
        if (gViewPos == VIEWPOS_0)
        {
            if (gViewHBobbing)
            {
                cX -= mulscale30(v74, Sin(fix16_to_int(cA)))>>4;
                cY += mulscale30(v74, Cos(fix16_to_int(cA)))>>4;
            }
            if (gViewVBobbing)
            {
                cZ += v8c;
            }
            if (gSlopeTilting)
            {
                q16horiz += q16slopehoriz;
            }
            cZ += fix16_to_int(q16horiz*10);
            cameradist = -1;
            cameraclock = (int)totalclock;
        }
        else
        {
            CalcPosition(gView->pSprite, (int*)&cX, (int*)&cY, (int*)&cZ, &nSectnum, fix16_to_int(cA), q16horiz);
        }
        const char bLink = sectRangeIsFine(nSectnum) ? CheckLink((int*)&cX, (int*)&cY, (int*)&cZ, &nSectnum) : 0;
        if (!bLink && gViewInterpolate && !VanillaMode() && (nSectnum != -1)) // double check current sector for interpolated movement (fixes ROR glitch such as E3M5's scanning room doorway)
        {
            int nFoundSect = nSectnum;
            if (FindSector(cX, cY, cZ, &nFoundSect) && (nFoundSect != nSectnum) && AreSectorsNeighbors(nSectnum, nFoundSect, 1)) // if newly found sector is connected to current sector, set as view sector
                nSectnum = nFoundSect;
        }
        int nTilt = gViewInterpolate ? interpolateang(gScreenTiltO, gScreenTilt, gInterpolate) : gScreenTilt;
        char nPalCrystalBall = 0;
        bool bDelirium = powerupCheck(gView, kPwUpDeliriumShroom) > 0;
        static bool bDeliriumOld = false;
        int tiltcs = 0, tiltdim = 320;
        const char bCrystalBall = (powerupCheck(gView, kPwUpCrystalBall) > 0) && (gNetPlayers > 1);
#ifdef USE_OPENGL
        int nRollAngle = 0;
        if ((videoGetRenderMode() != REND_CLASSIC) && gRollAngle && !gNoClip)
        {
            int nXVel = xvel[gView->pSprite->index], nYVel = yvel[gView->pSprite->index];
            if (gViewInterpolate)
            {
                if (numplayers > 1 && gView == gMe && gPrediction && gMe->pXSprite->health > 0)
                {
                    nXVel = interpolate(predictOld.at5c, predict.at5c, gInterpolate);
                    nYVel = interpolate(predictOld.at60, predict.at60, gInterpolate);
                }
                else
                {
                    VIEW *pView = &gPrevView[gViewIndex];
                    nXVel = interpolate(pView->at5c, nXVel, gInterpolate);
                    nYVel = interpolate(pView->at60, nYVel, gInterpolate);
                }
            }
            if ((nXVel != 0) || (nYVel != 0))
            {
                const int nAng = fix16_to_int(gViewAngle)&kAngMask;
                RotateVector(&nXVel, &nYVel, -nAng);
                nRollAngle = 13 + (5 - klabs(gRollAngle));
                nRollAngle = ClipRange(nYVel>>nRollAngle, -(kAng15+kAng5), kAng15+kAng5);
                if (gRollAngle < 0)
                    nRollAngle = -nRollAngle;
            }
        }
        renderSetRollAngle(nRollAngle);
#endif
        if (nTilt || bDelirium)
        {
            if (videoGetRenderMode() == REND_CLASSIC)
            {
                int vr = viewingrange;
                walock[TILTBUFFER] = CACHE1D_PERMANENT;
                if (!waloff[TILTBUFFER])
                {
                    tileAllocTile(TILTBUFFER, 640, 640, 0, 0);
                }
                if (xdim >= 640 && ydim >= 640)
                {
                    tiltcs = 1;
                    tiltdim = 640;
                }
                renderSetTarget(TILTBUFFER, tiltdim, tiltdim);
                int nAng = nTilt&(kAng90-1);
                if (nAng > kAng45)
                {
                    nAng = kAng90-nAng;
                }
                renderSetAspect(mulscale16(vr, dmulscale32(Cos(nAng), 262144, Sin(nAng), 163840)), yxaspect);
            }
#ifdef USE_OPENGL
            else
                renderSetRollAngle(nTilt+nRollAngle);
#endif
        }
        else if (bCrystalBall)
        {
            int tmp = ((int)totalclock/240)%(gNetPlayers-1);
            int i = connecthead;
            PLAYER *pOther = NULL;
            if (!VanillaMode()) // find nearest enemy (dead or alive)
            {
                int nOther = -1;
                int nDist = INT_MAX;
                for (int j = 0, p = connecthead; p >= 0; j++, p = connectpoint2[p])
                {
                    if (gViewIndex == j) // skip self
                        continue;
                    spritetype *pSprite = gPlayer[j].pSprite;
                    if (!pSprite) // NNBuild: a host that only watches
                        continue;
                    if ((IsTargetTeammate(gView, pSprite) || !sectRangeIsFine(pSprite->sectnum))) // skip teammates/player at invalid sector
                        continue;
                    const int nDistEnemy = approxDist(gView->pSprite->x-pSprite->x, gView->pSprite->y-pSprite->y);
                    if (nDist > nDistEnemy) // enemy is closer than last compared enemy, set to found player
                    {
                        nDist = nDistEnemy;
                        nOther = gPlayer[j].nPlayer;
                    }
                }
                if (nOther != -1) // if found a valid player
                    pOther = &gPlayer[nOther];
            }
            while (!pOther)
            {
                if (i == gViewIndex)
                    i = connectpoint2[i];
                if (tmp == 0)
                {
                    pOther = &gPlayer[i];
                    break;
                }
                i = connectpoint2[i];
                tmp--;
            }
            if (!pOther->pSprite || !sectRangeIsFine(pOther->pSprite->sectnum)) // sector is invalid, use self for crystal ball target
                pOther = &gPlayer[gViewIndex];
            if (!waloff[CRYSTALBALLBUFFER])
            {
                tileAllocTile(CRYSTALBALLBUFFER, 128, 128, 0, 0);
            }
            renderSetTarget(CRYSTALBALLBUFFER, 128, 128);
            renderSetAspect(65536, 78643);
            int vd8 = pOther->pSprite->x;
            int vd4 = pOther->pSprite->y;
            int vd0 = pOther->zView;
            int vcc = pOther->pSprite->sectnum;
            int v50 = pOther->pSprite->ang;
            int v54 = 0;
            if (pOther->flickerEffect)
            {
                int nValue = ClipHigh(pOther->flickerEffect*8, 2000);
                v54 += QRandom2(nValue>>8);
                v50 += QRandom2(nValue>>8);
                vd8 += QRandom2(nValue>>4);
                vd4 += QRandom2(nValue>>4);
                vd0 += QRandom2(nValue);
            }
            if (pOther->quakeEffect)
            {
                int nValue = ClipHigh(pOther->quakeEffect*8, 2000);
                v54 += QRandom2(nValue >> 8);
                v50 += QRandom2(nValue >> 8);
                vd8 += QRandom2(nValue >> 4);
                vd4 += QRandom2(nValue >> 4);
                vd0 += QRandom2(nValue);
            }
            CalcOtherPosition(pOther->pSprite, &vd8, &vd4, &vd0, &vcc, v50, 0);
            CheckLink(&vd8, &vd4, &vd0, &vcc);
            if (IsUnderwaterSector(vcc))
                nPalCrystalBall = 10;
            memcpy(bakMirrorGotpic, gotpic+510, 2);
            memcpy(gotpic+510, otherMirrorGotpic, 2);
            g_visibility = (int32_t)(ClipLow(gVisibility-32*pOther->visibility, 0) * (numplayers > 1 ? 1.f : r_ambientlightrecip));
            int vc4, vc8;
            getzsofslope(vcc, vd8, vd4, &vc8, &vc4);
            if (VanillaMode() ? (vd0 >= vc4) : (vd0 > vc4-(8<<4)) && (gUpperLink[vcc] == -1)) // clamp to floor
            {
                vd0 = vc4-(8<<4);
            }
            if (VanillaMode() ? (vd0 <= vc8) : (vd0 < vc8+(8<<4)) && (gLowerLink[vcc] == -1)) // clamp to ceiling
            {
                vd0 = vc8+(8<<4);
            }
            v54 = ClipRange(v54, -200, 200);
            int nRORLimit = 32; // limit ROR rendering to 32 times
RORHACKOTHER:
            int ror_status[16];
            for (int i = 0; i < 16; i++)
                ror_status[i] = TestBitString(gotpic, 4080 + i);
            yax_preparedrawrooms();
            DrawMirrors(vd8, vd4, vd0, fix16_from_int(v50), fix16_from_int(v54 + defaultHoriz), gInterpolate, -1);
            drawrooms(vd8, vd4, vd0, v50, v54 + defaultHoriz, vcc);
            yax_drawrooms(viewProcessSprites, vcc, 0, gInterpolate);
            for (int i = 0; nRORLimit && (i < 16); i++) // check if ror needs to be rendered
            {
                if (ror_status[i] != TestBitString(gotpic, 4080 + i))
                {
                    spritesortcnt = 0;
                    nRORLimit--;
                    goto RORHACKOTHER;
                }
            }
            memcpy(otherMirrorGotpic, gotpic+510, 2);
            memcpy(gotpic+510, bakMirrorGotpic, 2);
            viewProcessSprites(vd8, vd4, vd0, v50, gInterpolate);
            renderDrawMasks();
            renderRestoreTarget();
            renderSetAspect(viewingRange_fov, yxaspect);
        }
        else
        {
            othercameraclock = (int)totalclock;
        }
        if ((videoGetRenderMode() == REND_CLASSIC) && (gRenderScale > 1) && !bRenderScaleRefresh && !nTilt && !bDelirium)
        {
            if (!waloff[DOWNSCALEBUFFER])
                viewSetRenderScale(0);
            if (waloff[DOWNSCALEBUFFER])
            {
                renderSetTarget(DOWNSCALEBUFFER, tilesiz[DOWNSCALEBUFFER].x, tilesiz[DOWNSCALEBUFFER].y);
                renderSetAspect(viewingRange_fov, yxaspect);
            }
        }

        if (!bDelirium)
        {
            deliriumTilt = 0;
            deliriumTurn = 0;
            deliriumPitch = 0;
        }
        int nSprite = headspritestat[kStatExplosion];
        int unk = 0;
        while (nSprite >= 0)
        {
            spritetype *pSprite = &sprite[nSprite];
            int nXSprite = pSprite->extra;
            dassert(nXSprite > 0 && nXSprite < kMaxXSprites);
            XSPRITE *pXSprite = &xsprite[nXSprite];
            if (TestBitString(gotsector, pSprite->sectnum))
            {
                unk += pXSprite->data3*32;
            }
            nSprite = nextspritestat[nSprite];
        }
        nSprite = headspritestat[kStatProjectile];
        while (nSprite >= 0) {
            spritetype *pSprite = &sprite[nSprite];
            switch (pSprite->type) {
                case kMissileFlareRegular:
                case kMissileTeslaAlt:
                case kMissileFlareAlt:
                case kMissileTeslaRegular:
                    if (TestBitString(gotsector, pSprite->sectnum)) unk += 256;
                    break;
            }
            nSprite = nextspritestat[nSprite];
        }
        g_visibility = (int32_t)(ClipLow(gVisibility - 32 * WeaponView(gView)->visibility - unk, 0) * (numplayers > 1 ? 1.f : r_ambientlightrecip));
        if (!gViewInterpolate) 
        {
            cA += fix16_from_int(deliriumTurn);
        }
        else
        {
            cA = (cA + interpolateangfix16(fix16_from_int(deliriumTurnO), fix16_from_int(deliriumTurn), gInterpolate)) & 0x7ffffff;
        }
        int vfc, vf8;
        getzsofslope(nSectnum, cX, cY, &vfc, &vf8);
        if (VanillaMode() ? (cZ >= vf8) : (cZ > vf8-(8<<4)) && (gUpperLink[nSectnum] == -1)) // clamp to floor
        {
            cZ = vf8-(8<<4);
        }
        if (VanillaMode() ? (cZ <= vfc) : (cZ < vfc+(8<<4)) && (gLowerLink[nSectnum] == -1)) // clamp to ceiling
        {
            cZ = vfc+(8<<4);
        }
        q16horiz = ClipRange(q16horiz, F16(-200), F16(200));
        int nRORLimit = 32; // limit ROR rendering to 32 times
        ClearGotSectorSectorFX();
RORHACK:
        int ror_status[16];
        for (int i = 0; i < 16; i++)
            ror_status[i] = TestBitString(gotpic, 4080+i);
        fix16_t deliriumPitchI = gViewInterpolate ? interpolate(fix16_from_int(deliriumPitchO), fix16_from_int(deliriumPitch), gInterpolate) : fix16_from_int(deliriumPitch);
        DrawMirrors(cX, cY, cZ, cA, q16horiz + fix16_from_int(defaultHoriz) + deliriumPitchI, gInterpolate, bLink && !VanillaMode() ? gViewIndex : -1); // only hide self sprite while traversing between sector
        int bakCstat = gView->pSprite->cstat;
        if (gViewPos == VIEWPOS_0) // don't render self while in first person view
        {
            gView->pSprite->cstat |= CSTAT_SPRITE_INVISIBLE;
        }
        else // chase camera - render as transparent
        {
            gView->pSprite->cstat |= CSTAT_SPRITE_TRANSLUCENT_INVERT | CSTAT_SPRITE_TRANSLUCENT;
        }
#ifdef POLYMER
        if (videoGetRenderMode() == REND_POLYMER)
            polymer_setanimatesprites(viewProcessSprites, cX, cY, cZ, fix16_to_int(cA), gInterpolate);
#endif
        yax_preparedrawrooms();
        // Testing aid: NNB_VIEWLOG=1 prints the view's place and angle,
        // picture by picture (a view that moves in fits).
        static bool const viewLog = getenv("NNB_VIEWLOG") != nullptr;
        if (viewLog)
            fprintf(stderr, "viewlog: at %.1f ms view z %d xy %d %d ang %.3f blend %d\n", timerGetFractionalTicks(), cZ, cX, cY,
                    fix16_to_float(cA), (int)gInterpolate);
        renderDrawRoomsQ16(cX, cY, cZ, cA, q16horiz + fix16_from_int(defaultHoriz) + deliriumPitchI, nSectnum);
        UpdateGotSectorSectorFX();
        yax_drawrooms(viewProcessSprites, nSectnum, 0, gInterpolate);
        viewProcessSprites(cX, cY, cZ, fix16_to_int(cA), gInterpolate);
        for (int i = 0; nRORLimit && (i < 16); i++) // check if ror needs to be rendered
        {
            if (ror_status[i] != TestBitString(gotpic, 4080+i))
            {
                gView->pSprite->cstat = bakCstat;
                spritesortcnt = 0;
                nRORLimit--;
                goto RORHACK;
            }
        }
        sub_5571C(1);
        int nSpriteSortCnt = spritesortcnt;
        renderDrawMasks();
        spritesortcnt = nSpriteSortCnt;
        sub_5571C(0);
        sub_557C4(cX, cY, gInterpolate);
        renderDrawMasks();
        gView->pSprite->cstat = bakCstat;
        char bMirrorScreen = (videoGetRenderMode() == REND_CLASSIC) && MIRRORMODE; // mirror framebuffer for classic renderer

        if (nTilt || bDelirium)
        {
            if (videoGetRenderMode() == REND_CLASSIC)
            {
                dassert(waloff[ TILTBUFFER ] != 0);
                renderRestoreTarget();
                int vrc = 64+4+2+1024;
                if (bDelirium)
                {
                    vrc = 64+32+4+2+1+1024;
                }
                int nAng = nTilt & (kAng90-1);
                if (nAng > kAng45)
                {
                    nAng = kAng90 - nAng;
                }
                int nScale = dmulscale32(Cos(nAng), 262144, Sin(nAng), 163840)>>tiltcs;
                if (bMirrorScreen) // mirror tilt buffer
                {
                    videoMirrorTile((uint8_t *)waloff[TILTBUFFER], tilesiz[TILTBUFFER].x, tilesiz[TILTBUFFER].y);
                    bMirrorScreen = 0;
                }
                rotatesprite(160<<16, 100<<16, nScale, nTilt+kAng90, TILTBUFFER, 0, 0, vrc, gViewX0, gViewY0, gViewX1, gViewY1);
            }
#ifdef USE_OPENGL
            else
            {
                // (NNBuild: only where there is an accumulation buffer; a GL
                // without one, as a core profile, has no glAccum.)
                if (videoGetRenderMode() == REND_POLYMOST && gDeliriumBlur && glAccum)
                {
                    if (!bDeliriumOld)
                    {
                        glAccum(GL_LOAD, 1.f);
                    }
                    else
                    {
                        const float fBlur = pow(1.f/3.f, 30.f/g_frameRate);
                        glAccum(GL_MULT, fBlur);
                        glAccum(GL_ACCUM, 1.f-fBlur);
                        glAccum(GL_RETURN, 1.f);
                    }
                }
            }
#endif
        }
        else if ((videoGetRenderMode() == REND_CLASSIC) && (gRenderScale > 1) && !bRenderScaleRefresh)
        {
            dassert(waloff[DOWNSCALEBUFFER] != 0);
            renderRestoreTarget();
            tileInvalidate(DOWNSCALEBUFFER, -1, -1);
            const int nScale = divscale16(fix16_from_int(320), fix16_from_int(tilesiz[DOWNSCALEBUFFER].y-1));
            unsigned int nStat = RS_NOMASK|RS_YFLIP|RS_AUTO|RS_STRETCH;
            if (bMirrorScreen) // mirror tilt buffer
            {
                videoMirrorTile((uint8_t *)waloff[DOWNSCALEBUFFER], tilesiz[DOWNSCALEBUFFER].y, tilesiz[DOWNSCALEBUFFER].x);
                bMirrorScreen = 0;
            }
            rotatesprite(fix16_from_int(320>>1), fix16_from_int(200>>1), nScale, kAng90, DOWNSCALEBUFFER, 0, 0, nStat, gViewX0, gViewY0, gViewX1, gViewY1);
        }
        else if (bRenderScaleRefresh)
            bRenderScaleRefresh = 0;

        if (bMirrorScreen)
            videoMirrorDrawing();

        bDeliriumOld = bDelirium && gDeliriumBlur;

        if (r_usenewaspect)
            newaspect_enable = 0;
        renderSetAspect(viewingRange, yxAspect);

        if (gWeatherEffect && (videoGetRenderMode() == REND_CLASSIC))
        {
            gWeather.Process(cX, cY, cZ, fix16_to_int(cA), nSectnum, (int)gFrameClock, gView->pSprite->clipdist<<2, gGameOptions.uMapCRC);
            gWeather.Draw(cX, cY, cZ, fix16_to_int(cA), q16horiz + fix16_from_int(defaultHoriz) + deliriumPitchI, nSectnum, (int)gFrameClock, gInterpolate, gGameOptions.uMapCRC, !!(MIRRORMODE&1), !!(MIRRORMODE&2));
        }

        if (gViewPos == VIEWPOS_0)
        {
            if (gAimReticle)
                viewAimReticle(gView, defaultHoriz, q16slopehoriz, fFov);
            if (gProfile[gView->nPlayer].nWeaponHBobbing == 0) // disable weapon sway
                v4c = 0;
            if (gWeaponInterpolate) // smooth motion
            {
                cX = (v4c<<8)+(160<<16);
                cY = (v48<<8)+(220<<16)+(zDelta<<9);
            }
            else // quantize like vanilla v1.21
            {
                cX = ((v4c>>8)+160)<<16;
                cY = ((v48>>8)+220+(zDelta>>7))<<16;
            }
            int nShade = sector[nSectnum].floorshade; int nPalette = 0;
            if (sector[gView->pSprite->sectnum].extra > 0) {
                sectortype *pSector = &sector[gView->pSprite->sectnum];
                XSECTOR *pXSector = &xsector[pSector->extra];
                if (pXSector->color)
                    nPalette = pSector->floorpal;
            }
            if (gViewSize == 4 && !gHudCompetitiveMode) // with this view size, move up so it matches the same position as full hud
                cY -= fix16_from_float(25.f/2.f);
            
            #ifdef NOONE_EXTENSIONS
                if (gView->sceneQav < 0) WeaponDraw(gView, nShade, cX, cY, nPalette);
                else if (gView->pXSprite->health > 0) playerQavSceneDraw(gView, nShade, cX, cY, nPalette);
                else {
                    gView->sceneQav = gView->weaponQav = -1;
                    gView->weaponTimer = 0;
                    gView->curWeapon = kWeaponNone;
                }
            #else
                WeaponDraw(gView, nShade, cX, cY, nPalette);
            #endif
           

        }
        if (gViewPos == VIEWPOS_0 && gView->pXSprite->burnTime > 60)
        {
            viewBurnTime(gView->pXSprite->burnTime);
        }
        if (packItemActive(gView, kPackDivingSuit))
        {
            rotatesprite(0, 0, 65536, 0, 2344, 0, 0, 256+18, gViewX0, gViewY0, gViewX1, gViewY1);
            rotatesprite(320<<16, 0, 65536, 1024, 2344, 0, 0, 512+22, gViewX0, gViewY0, gViewX1, gViewY1);
            rotatesprite(0, 200<<16, 65536, 0, 2344, 0, 0, 256+22, gViewX0, gViewY0, gViewX1, gViewY1);
            rotatesprite(320<<16, 200<<16, 65536, 1024, 2344, 0, 0, 512+18, gViewX0, gViewY0, gViewX1, gViewY1);
            if (gDetail >= 4)
            {
                rotatesprite(15<<16, 3<<16, 65536, 0, 2346, 32, 0, 256+19, gViewX0, gViewY0, gViewX1, gViewY1);
                rotatesprite(212<<16, 77<<16, 65536, 0, 2347, 32, 0, 512+19, gViewX0, gViewY0, gViewX1, gViewY1);
            }
        }
        if (powerupCheck(gView, kPwUpAsbestArmor) > 0)
        {
            rotatesprite(0, 200<<16, 65536, 0, 2358, 0, 0, 256+22, gViewX0, gViewY0, gViewX1, gViewY1);
            rotatesprite(320<<16, 200<<16, 65536, 1024, 2358, 0, 0, 512+18, gViewX0, gViewY0, gViewX1, gViewY1);
        }
        if (bCrystalBall && waloff[CRYSTALBALLBUFFER])
        {
            DoLensEffect();
            viewingRange = viewingrange;
            yxAspect = yxaspect;
            renderSetAspect(65536, 54613);
            rotatesprite((280+xscalehud)<<16, 35<<16, 53248, kAng90, LENSBUFFER, 0, nPalCrystalBall, 512+6, gViewX0, gViewY0, gViewX1, gViewY1);
            rotatesprite((280+xscalehud)<<16, 35<<16, 53248, 0, 1683, 0, 0, 512+35, gViewX0, gViewY0, gViewX1, gViewY1);
            renderSetAspect(viewingRange, yxAspect);
        }
        
        if (powerupCheck(gView, kPwUpDeathMask) > 0) nPalette = 4;
        else if(powerupCheck(gView, kPwUpReflectShots) > 0) nPalette = 1;
        else if (gView->isUnderwater) {
            if (gView->nWaterPal) nPalette = gView->nWaterPal;
            else {
                if (gView->pXSprite->medium == kMediumWater) nPalette = 1;
                else if (gView->pXSprite->medium == kMediumGoo) nPalette = 3;
                else nPalette = 2;
            }
        }
    }
    if (gViewMode == 4)
    {
        int cX = 0, cY = 0, nAng = 0;
        if (gViewMap.bFollowMode) // calculate get current player position for 2d map for follow mode
        {
            cX = gView->pSprite->x, cY = gView->pSprite->y, nAng = gView->pSprite->ang;
            if (!VanillaMode()) // interpolate angle for 2d map view
            {
                fix16_t cA = gView->q16ang;
                if (gViewInterpolate)
                {
                    if (numplayers > 1 && gView == gMe && gPrediction && gMe->pXSprite->health > 0)
                    {
                        cX = interpolate(predictOld.at50, predict.at50, gInterpolate);
                        cY = interpolate(predictOld.at54, predict.at54, gInterpolate);
                        cA = interpolateangfix16(predictOld.at30, predict.at30, gInterpolate);
                    }
                    else
                    {
                        VIEW *pView = &gPrevView[gViewIndex];
                        cX = interpolate(pView->at50, cX, gInterpolate);
                        cY = interpolate(pView->at54, cY, gInterpolate);
                        cA = interpolateangfix16(pView->at30, cA, gInterpolate);
                    }
                }
                if (gView == gMe && (numplayers <= 1 || gPrediction) && gView->pXSprite->health != 0 && !BL_DemoWatching())
                    cA = gViewAngle;
                nAng = fix16_to_int(cA);
            }
        }
        ClearGotSectorSectorFX();
        gViewMap.Process(cX, cY, nAng);
        UpdateGotSectorSectorFX();
    }
    viewDrawInterface(delta);
    if (IsPlayerSprite(gView->pSprite) && (gView->hand == 1))
    {
        int zn = ((gView->zWeapon-gView->zView-(12<<8))>>7)+220;
        gChoke.Draw(160, zn);
    }
    if (byte_1A76C6)
    {
        DrawStatSprite(2048, xdim-15, 20);
    }
    viewDisplayMessage();
    CalcFrameRate();
#if 0
    if (gShowFrameRate)
    {
        int fX, fY;
        if (gViewMode == 3)
        {
            fX = gViewX1;
        }
        else
        {
            fX = xdim;
        }
        if (gViewMode == 3)
        {
            fY = gViewY0;
        }
        else
        {
            fY = 0;
        }
        if (gViewMode == 4)
        {
            fY += mulscale16(20, yscale);
        }
        sprintf(gTempStr, "%3i", gFrameRate);
        printext256(fX-12, fY, 31, -1, gTempStr, 1);
        fY += 8;
        sprintf(gTempStr, "pos=%d,%d,%d", gView->pSprite->x, gView->pSprite->y, gView->pSprite->z);
        printext256(fX-strlen(gTempStr)*4, fY, 31, -1, gTempStr, 1);
    }
#endif
    viewDrawMapTitle();
    viewDrawAimedPlayerName();
    if (BUTTON(gamefunc_Show_Scoreboard) && !gGameMenuMgr.m_bActive) // NNBuild: the player list
        viewDrawScoreboard();
    viewPrintFPS();
    if (gPaused)
    {
        viewDrawText(1, "PAUSED", 160, 10, 0, 0, 1, 0);
    }
    else if ((gView == gMe) && gDemo.bRecording && ((int)totalclock < (kTicRate*4)))
    {
        viewDrawText(0, "] DEMO STARTED [", 160, 10, -128, 7, 1, 1);
    }
    else if (gView != gMe)
    {
        sprintf(gTempStr, "] %s [", gProfile[gView->nPlayer].name);
        if (!VanillaMode()) // color player name
        {
            COLORSTR colorStr = {playerColorPalMessage(gPlayer[gView->nPlayer].teamId), 0, {2, 2+(int)strlen(gProfile[gView->nPlayer].name)}, {-1, -1}};
            viewDrawText(0, gTempStr, 160, 10, 0, 0, 1, 0, 0, 0, &colorStr);
        }
        else
        {
            viewDrawText(0, gTempStr, 160, 10, 0, 0, 1, 0);
        }
    }
    if (errMsg[0])
    {
        viewDrawText(0, errMsg, 160, 20, 0, 0, 1, 0);
    }
    NNB_AheadDrawEnd();   // NNBuild
    if (gViewInterpolate)
    {
        RestoreInterpolations();
    }
    UpdateDacs(nPalette);
}

int nLoadingScreenTile;
char pzLoadingScreenText1[256], pzLoadingScreenText2[256], pzLoadingScreenText3[256];

void viewLoadingScreenWide(void)
{
#ifdef NOONE_EXTENSIONS
    if (gStatsPicnum != kLoadScreen)
    {
        if (gStatsColor < 255) videoClearScreen(gStatsColor);
        if (gStatsPicnum >= 0)
        {
            static ClockTicks oclock = gFrameClock; gFrameClock = totalclock;
            rotatesprite(160 << 16, 100 << 16, 65536, 0, gStatsPicnum, 0, 0, 0xa, 0, 0, xdim - 1, ydim - 1);
            gFrameClock = oclock;
        }
        return;
    }
#endif
    
    videoClearScreen(0);
#ifdef USE_OPENGL
    if ((blood_globalflags&BLOOD_FORCE_WIDELOADSCREEN) || (bLoadScreenCrcMatch && !(usehightile && h_xsize[kLoadScreen])))
#else
    if ((blood_globalflags&BLOOD_FORCE_WIDELOADSCREEN) || bLoadScreenCrcMatch)
#endif
    {
        if (yxaspect >= 65536)
        {
            rotatesprite(160<<16, 100<<16, 65536, 0, kLoadScreen, 0, 0, 1024+64+8+2, 0, 0, xdim-1, ydim-1);
        }
        else
        {
            int width = roundscale(xdim, 240, ydim);
            int nCount = (width+kLoadScreenWideBackWidth-1)/kLoadScreenWideBackWidth;
            for (int i = 0; i < nCount; i++)
            {
                rotatesprite_fs((i*kLoadScreenWideBackWidth)<<16, 0, 65536, 0, kLoadScreenWideBack, 0, 0, 256+64+16+8+2);
            }
            rotatesprite_fs((kLoadScreenWideSideWidth>>1)<<16, 200<<15, 65536, 0, kLoadScreenWideLeft, 0, 0, 256+8+2);
            rotatesprite_fs((320-(kLoadScreenWideSideWidth>>1))<<16, 200<<15, 65536, 0, kLoadScreenWideRight, 0, 0, 512+8+2);
            rotatesprite_fs(320<<15, 200<<15, 65536, 0, kLoadScreenWideMiddle, 0, 0, 8+2);
        }
    }
    else
        rotatesprite(160<<16, 100<<16, 65536, 0, kLoadScreen, 0, 0, 64+8+2, 0, 0, xdim-1, ydim-1);
}

void viewLoadingScreenUpdate(const char *pzText4, int nPercent)
{
    int vc;
    gMenuTextMgr.GetFontInfo(1, NULL, NULL, &vc);
    if (nLoadingScreenTile == kLoadScreen)
        viewLoadingScreenWide();
    else if (nLoadingScreenTile)
    {
        videoClearScreen(0);
        rotatesprite(160<<16, 100<<16, 65536, 0, nLoadingScreenTile, 0, 0, 0xa, 0, 0, xdim-1, ydim-1);
    }
    if (pzLoadingScreenText1[0])
    {
        rotatesprite(160<<16, 20<<16, 65536, 0, 2038, -128, 0, 78, 0, 0, xdim-1, ydim-1);
        viewDrawText(1, pzLoadingScreenText1, 160, 20-vc/2, -128, 0, 1, 1);
    }
    if (pzLoadingScreenText2[0])
    {
        viewDrawText(1, pzLoadingScreenText2, 160, 50, -128, 0, 1, 1);
    }
    if (pzLoadingScreenText3[0])
    {
        viewDrawText(1, pzLoadingScreenText3, 160, 70, -128, 0, 1, 1);
    }
    if (pzText4)
    {
        viewDrawText(3, pzText4, 160, 124, -128, 0, 1, 1);
    }

    if (nPercent != -1)
        TileHGauge(2260, 86, 110, nPercent, 100, 0, 131072);

    viewDrawText(3, "Please Wait", 160, 134, -128, 0, 1, 1);
}

void viewLoadingScreen(int nTile, const char *pText, const char *pText2, const char *pText3)
{
    UpdateDacs(0, true);
    nLoadingScreenTile = nTile;
    if (pText)
        strncpy(pzLoadingScreenText1, pText, 256);
    else
        pzLoadingScreenText1[0] = 0;
    if (pText2)
        strncpy(pzLoadingScreenText2, pText2, 256);
    else
        pzLoadingScreenText2[0] = 0;
    if (pText3)
        strncpy(pzLoadingScreenText3, pText3, 256);
    else
        pzLoadingScreenText3[0] = 0;
    viewLoadingScreenUpdate(NULL, -1);
}

palette_t CrosshairColors = { 255, 255, 255, 0 };
bool g_isAlterDefaultCrosshair = false;

void viewSetCrosshairColor(int32_t r, int32_t g, int32_t b)
{
    if (!g_isAlterDefaultCrosshair)
        return;

    CrosshairColors.r = r;
    CrosshairColors.g = g;
    CrosshairColors.b = b;

    tileLoad(kCrosshairTile);

    if (!waloff[kCrosshairTile])
        return;

    char *ptr = (char *)waloff[kCrosshairTile];

    int32_t ii = tilesiz[kCrosshairTile].x * tilesiz[kCrosshairTile].y;

    dassert(ii > 0);

    int32_t i = (videoGetRenderMode() == REND_CLASSIC)
        ? paletteGetClosestColor(CrosshairColors.r, CrosshairColors.g, CrosshairColors.b)
        : paletteGetClosestColor(255, 255, 255);  // use white in GL so we can tint it to the right color

    do
    {
        if (*ptr != 255)
            *ptr = i;
        ptr++;
    } while (--ii);

    paletteMakeLookupTable(CROSSHAIR_PAL, NULL, CrosshairColors.r, CrosshairColors.g, CrosshairColors.b, 1);

#ifdef USE_OPENGL
    // XXX: this makes us also load all hightile textures tinted with the crosshair color!
    polytint_t & crosshairtint = hictinting[CROSSHAIR_PAL];
    crosshairtint.r = CrosshairColors.r;
    crosshairtint.g = CrosshairColors.g;
    crosshairtint.b = CrosshairColors.b;
    crosshairtint.f = HICTINT_USEONART | HICTINT_GRAYSCALE;
#endif
    tileInvalidate(kCrosshairTile, -1, -1);
}

void viewResetCrosshairToDefault(void)
{
    paletteFreeLookupTable(CROSSHAIR_PAL);
    tileLoad(kCrosshairTile);
}

void viewSetRenderScale(char bShowRes)
{
    const int kMaxDownScale = 480*2;
    if ((videoGetRenderMode() != REND_CLASSIC) || (gRenderScale <= 1))
    {
        if (bShowRes)
            OSD_Printf("Render resolution set to native res\n");
        tileDelete(DOWNSCALEBUFFER);
        return;
    }

    int nSizeX = ClipRange((gViewX1-gViewX0+1)/gRenderScale, 8, kMaxDownScale);
    int nSizeY = ClipRange((gViewY1-gViewY0+1)/gRenderScale, 8, kMaxDownScale);

    if (waloff[DOWNSCALEBUFFER]) // for some reason build has a problem when changing the render scale, so we need to skip a single frame before it'll work again
        bRenderScaleRefresh = 1;
    else
        tileAllocTile(DOWNSCALEBUFFER, kMaxDownScale, kMaxDownScale, 0, 0);
    tileSetSize(DOWNSCALEBUFFER, nSizeY, nSizeX);

    if (bShowRes)
        OSD_Printf("Render resolution set to %dx%d\n", nSizeX, nSizeY);
}

#define COLOR_RED redcol
#define COLOR_WHITE whitecol

#define LOW_FPS 60
#define SLOW_FRAME_TIME 20

#if defined GEKKO
# define FPS_YOFFSET 16
#else
# define FPS_YOFFSET 0
#endif

#define FPS_COLOR(x) ((x) ? COLOR_RED : COLOR_WHITE)

int32_t gShowFps, gFramePeriod;

void viewPrintFPS(void)
{
    char tempbuf[128];
    static int32_t frameCount;
    static double cumulativeFrameDelay;
    static double lastFrameTime;
    static float lastFPS, minFPS = std::numeric_limits<float>::max(), maxFPS;
    static double minGameUpdate = std::numeric_limits<double>::max(), maxGameUpdate;

    double frameTime = timerGetFractionalTicks();
    double frameDelay = frameTime - lastFrameTime;
    cumulativeFrameDelay += frameDelay;

    if (frameDelay >= 0)
    {
        int32_t x = (xdim <= 640);

        if (gShowFps)
        {
            int32_t chars = Bsprintf(tempbuf, "%.1f ms, %5.1f fps", frameDelay, lastFPS);

            printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+2+FPS_YOFFSET, 0, -1, tempbuf, x);
            printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+1+FPS_YOFFSET,
                FPS_COLOR(lastFPS < LOW_FPS), -1, tempbuf, x);

            if (gShowFps > 1)
            {
                chars = Bsprintf(tempbuf, "max: %5.1f fps", maxFPS);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+10+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+10+FPS_YOFFSET,
                    FPS_COLOR(maxFPS < LOW_FPS), -1, tempbuf, x);

                chars = Bsprintf(tempbuf, "min: %5.1f fps", minFPS);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+20+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+20+FPS_YOFFSET,
                    FPS_COLOR(minFPS < LOW_FPS), -1, tempbuf, x);
            }
            if (gShowFps > 2)
            {
                if (g_gameUpdateTime > maxGameUpdate) maxGameUpdate = g_gameUpdateTime;
                if (g_gameUpdateTime < minGameUpdate) minGameUpdate = g_gameUpdateTime;

                chars = Bsprintf(tempbuf, "Game Update: %2.2f ms + draw: %2.2f ms", g_gameUpdateTime, g_gameUpdateAndDrawTime);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+30+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+30+FPS_YOFFSET,
                    FPS_COLOR(g_gameUpdateAndDrawTime >= SLOW_FRAME_TIME), -1, tempbuf, x);

                chars = Bsprintf(tempbuf, "GU min/max/avg: %5.2f/%5.2f/%5.2f ms", minGameUpdate, maxGameUpdate, g_gameUpdateAvgTime);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+40+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+40+FPS_YOFFSET,
                    FPS_COLOR(maxGameUpdate >= SLOW_FRAME_TIME), -1, tempbuf, x);
                
                chars = Bsprintf(tempbuf, "bufferjitter: %i", gNetLag.jitter);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+50+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+50+FPS_YOFFSET,
                    COLOR_WHITE, -1, tempbuf, x);
#if 0
                chars = Bsprintf(tempbuf, "G_MoveActors(): %.3e ms", g_moveActorsTime);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+50+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+50+FPS_YOFFSET,
                    COLOR_WHITE, -1, tempbuf, x);

                chars = Bsprintf(tempbuf, "G_MoveWorld(): %.3e ms", g_moveWorldTime);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+60+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+60+FPS_YOFFSET,
                    COLOR_WHITE, -1, tempbuf, x);
#endif
            }
#if 0
            // lag meter
            if (g_netClientPeer)
            {
                chars = Bsprintf(tempbuf, "%d +- %d ms", (g_netClientPeer->lastRoundTripTime + g_netClientPeer->roundTripTime)/2,
                    (g_netClientPeer->lastRoundTripTimeVariance + g_netClientPeer->roundTripTimeVariance)/2);

                printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+30+2+FPS_YOFFSET, 0, -1, tempbuf, x);
                printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+30+1+FPS_YOFFSET, FPS_COLOR(g_netClientPeer->lastRoundTripTime > 200), -1, tempbuf, x);
            }
#endif
        }

        if (cumulativeFrameDelay >= 1000.0)
        {
            lastFPS = 1000.f * frameCount / cumulativeFrameDelay;
            g_frameRate = Blrintf(lastFPS);
            frameCount = 0;
            cumulativeFrameDelay = 0.0;

            if (gShowFps > 1)
            {
                if (lastFPS > maxFPS) maxFPS = lastFPS;
                if (lastFPS < minFPS) minFPS = lastFPS;

                static int secondCounter;

                if (++secondCounter >= gFramePeriod)
                {
                    maxFPS = (lastFPS + maxFPS) * .5f;
                    minFPS = (lastFPS + minFPS) * .5f;
                    maxGameUpdate = (g_gameUpdateTime + maxGameUpdate) * 0.5;
                    minGameUpdate = (g_gameUpdateTime + minGameUpdate) * 0.5;
                    secondCounter = 0;
                }
            }
        }
        frameCount++;
    }
    lastFrameTime = frameTime;
}

#undef FPS_COLOR

class ViewLoadSave : public LoadSave {
public:
    void Load(void);
    void Save(void);
};

static ViewLoadSave *myLoadSave;

static int messageTime;
static char message[256];

void ViewLoadSave::Load(void)
{
    if (bNetRepair)
    {
        // NNBuild: a state taken in place (state sync): all of this is of
        // the host's picture, and this computer keeps its own.
        static char other[sizeof(message) + 64];
        Read(other, sizeof(messageTime));
        Read(other, sizeof(message));
        Read(other, sizeof(otherMirrorGotpic));
        Read(other, sizeof(bakMirrorGotpic));
        Read(other, sizeof(gScreenTilt));
        Read(other, sizeof(deliriumTilt));
        Read(other, sizeof(deliriumTurn));
        Read(other, sizeof(deliriumPitch));
        return;
    }
    Read(&messageTime, sizeof(messageTime));
    Read(message, sizeof(message));
    Read(otherMirrorGotpic, sizeof(otherMirrorGotpic));
    Read(bakMirrorGotpic, sizeof(bakMirrorGotpic));
    Read(&gScreenTilt, sizeof(gScreenTilt));
    Read(&deliriumTilt, sizeof(deliriumTilt));
    Read(&deliriumTurn, sizeof(deliriumTurn));
    Read(&deliriumPitch, sizeof(deliriumPitch));
    gScreenTiltO = gScreenTilt;
    deliriumTurnO = deliriumTurn;
    deliriumPitchO = deliriumPitch;
}

void ViewLoadSave::Save(void)
{
    Write(&messageTime, sizeof(messageTime));
    Write(message, sizeof(message));
    Write(otherMirrorGotpic, sizeof(otherMirrorGotpic));
    Write(bakMirrorGotpic, sizeof(bakMirrorGotpic));
    Write(&gScreenTilt, sizeof(gScreenTilt));
    Write(&deliriumTilt, sizeof(deliriumTilt));
    Write(&deliriumTurn, sizeof(deliriumTurn));
    Write(&deliriumPitch, sizeof(deliriumPitch));
}

void ViewLoadSaveConstruct(void)
{
    myLoadSave = new ViewLoadSave();
}
