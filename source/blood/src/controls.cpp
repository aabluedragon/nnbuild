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
#include "compat.h"
#include "baselayer.h"
#include "keyboard.h"
#include "mouse.h"
#include "joystick.h"
#include "control.h"
#include "function.h"
#include "common_game.h"
#include "blood.h"
#include "config.h"
#include "controls.h"
#include "nnbtickinput.h"
#include "demo.h"
#include "globals.h"
#include "levels.h"
#include "map2d.h"
#include "messages.h"
#include "sound.h"
#include "trig.h"
#include "gamemenu.h"
#include "view.h"
#include "weapon.h"
#include "network.h"   // NNBuild: the testing aids below
#include "player.h"


int32_t ctrlCheckAllInput(void)
{
    return (
        KB_KeyWaiting() ||
        MOUSE_GetButtons() ||
        JOYSTICK_GetButtons()
        );
}

void ctrlClearAllInput(void)
{
    KB_FlushKeyboardQueue();
    KB_FlushKeyboardQueueScans();
    KB_ClearKeysDown();
    MOUSE_ClearAllButtons();
    JOYSTICK_ClearAllButtons();
}

GINPUT gInput;
bool bSilentAim = false;
bool gTimeSlowed = false;

int32_t GetTime(void)
{
    return (int32_t)totalclock;
}

void ctrlInit(void)
{
    KB_ClearKeysDown();
    KB_FlushKeyboardQueue();
    KB_FlushKeyboardQueueScans();
    CONTROL_Startup(controltype_keyboardandmouse, &GetTime, 120);
    CONFIG_SetupMouse();
    CONFIG_SetupJoystick();
    // A finger points in the menus (the web page's touch controls ask this).
    g_mousePointerWanted = [](void) -> int32_t { return gGameMenuMgr.m_bActive; };
    g_saveSettings = [](void) { CONFIG_WriteSetup(0); };

    CONTROL_JoystickEnabled = (gSetup.usejoystick && CONTROL_JoyPresent);
    CONTROL_MouseEnabled = (gSetup.usemouse && CONTROL_MousePresent);

    // JBF 20040215: evil and nasty place to do this, but joysticks are evil and nasty too
    for (int i = 0; i < joystick.numAxes; i++)
        CONFIG_SetJoystickDeadZone(i);
    CONTROL_DefineFlag(gamefunc_Move_Forward, false);
    CONTROL_DefineFlag(gamefunc_Move_Backward, false);
    CONTROL_DefineFlag(gamefunc_Turn_Left, false);
    CONTROL_DefineFlag(gamefunc_Turn_Right, false);
    CONTROL_DefineFlag(gamefunc_Turn_Around, false);
    CONTROL_DefineFlag(gamefunc_Strafe, false);
    CONTROL_DefineFlag(gamefunc_Strafe_Left, false);
    CONTROL_DefineFlag(gamefunc_Strafe_Right, false);
    CONTROL_DefineFlag(gamefunc_Jump, false);
    CONTROL_DefineFlag(gamefunc_Crouch, false);
    CONTROL_DefineFlag(gamefunc_Run, false);
    CONTROL_DefineFlag(gamefunc_AutoRun, false);
    CONTROL_DefineFlag(gamefunc_Open, false);
    CONTROL_DefineFlag(gamefunc_Weapon_Fire, false);
    CONTROL_DefineFlag(gamefunc_Weapon_Special_Fire, false);
    CONTROL_DefineFlag(gamefunc_Aim_Up, false);
    CONTROL_DefineFlag(gamefunc_Aim_Down, false);
    CONTROL_DefineFlag(gamefunc_Aim_Center, false);
    CONTROL_DefineFlag(gamefunc_Look_Up, false);
    CONTROL_DefineFlag(gamefunc_Look_Down, false);
    CONTROL_DefineFlag(gamefunc_Tilt_Left, false);
    CONTROL_DefineFlag(gamefunc_Tilt_Right, false);
    CONTROL_DefineFlag(gamefunc_Weapon_1, false);
    CONTROL_DefineFlag(gamefunc_Weapon_2, false);
    CONTROL_DefineFlag(gamefunc_Weapon_3, false);
    CONTROL_DefineFlag(gamefunc_Weapon_4, false);
    CONTROL_DefineFlag(gamefunc_Weapon_5, false);
    CONTROL_DefineFlag(gamefunc_Weapon_6, false);
    CONTROL_DefineFlag(gamefunc_Weapon_7, false);
    CONTROL_DefineFlag(gamefunc_Weapon_8, false);
    CONTROL_DefineFlag(gamefunc_Weapon_9, false);
    CONTROL_DefineFlag(gamefunc_Weapon_10, false);
    CONTROL_DefineFlag(gamefunc_Inventory_Use, false);
    CONTROL_DefineFlag(gamefunc_Inventory_Left, false);
    CONTROL_DefineFlag(gamefunc_Inventory_Right, false);
    CONTROL_DefineFlag(gamefunc_Map_Toggle, false);
    CONTROL_DefineFlag(gamefunc_Map_Follow_Mode, false);
    CONTROL_DefineFlag(gamefunc_Shrink_Screen, false);
    CONTROL_DefineFlag(gamefunc_Enlarge_Screen, false);
    CONTROL_DefineFlag(gamefunc_Send_Message, false);
    CONTROL_DefineFlag(gamefunc_Send_Message_Team, false);
    CONTROL_DefineFlag(gamefunc_See_Coop_View, false);
    CONTROL_DefineFlag(gamefunc_See_Chase_View, false);
    CONTROL_DefineFlag(gamefunc_Mouse_Aiming, false);
    CONTROL_DefineFlag(gamefunc_Toggle_Crosshair, false);
    CONTROL_DefineFlag(gamefunc_Next_Weapon, false);
    CONTROL_DefineFlag(gamefunc_Previous_Weapon, false);
    CONTROL_DefineFlag(gamefunc_Last_Weapon, false);
    CONTROL_DefineFlag(gamefunc_Radial_Weapon_Menu, false);
    CONTROL_DefineFlag(gamefunc_Holster_Weapon, false);
    CONTROL_DefineFlag(gamefunc_Show_Opponents_Weapon, false);
    CONTROL_DefineFlag(gamefunc_BeastVision, false);
    CONTROL_DefineFlag(gamefunc_CrystalBall, false);
    CONTROL_DefineFlag(gamefunc_JumpBoots, false);
    CONTROL_DefineFlag(gamefunc_MedKit, false);
    CONTROL_DefineFlag(gamefunc_ProximityBombs, false);
    CONTROL_DefineFlag(gamefunc_RemoteBombs, false);
    CONTROL_DefineFlag(gamefunc_Show_Scoreboard, false);
}

void ctrlTerm(void)
{
    CONTROL_Shutdown();
}

int32_t mouseyaxismode = -1;

fix16_t gViewLook, gViewAngle;
float gViewAngleAdjust;
float gViewLookAdjust;
int gViewLookRecenter;
int gCrouchToggleState = 0;

void ctrlRadialWeaponMenu(const ControlInfo *pInput, const bool bReset);

// NNBuild: testing aids for the network tests (tests/lagcomp/blood.sh). Each
// is switched on by an environment variable and does nothing without it. The
// names are Duke's (nnbuild/src/player.cpp), and so is what they do:
//   NNB_TESTWALK=4       runs in a small circle (NNB_TESTTURN=<n>: turns n a
//                        tick, 24 by default; less is a wider circle)
//   NNB_TESTFACE=2       turns to the nearest other living player as somebody
//                        at the screen would: from where this player's own
//                        view is (the predicted one in a network game) to
//                        where the other is drawn (between its last two
//                        places, by how far the tick has got)
//   NNB_TESTWALK=3       with NNB_TESTFACE: walks up to the player it faces
//                        and keeps some way from it
//   NNB_TESTFIRE=1       holds the fire button for a second, lets go for one
//                        (with NNB_TESTWEAPON: only with that weapon in hand;
//                        with NNB_TESTFACE: only while there is somebody to
//                        face, as nobody fires at a screen with nobody on it)
//   NNB_TESTFIRE=2       uses the same cadence for alternate fire
//   NNB_TESTWEAPON=<n>   chooses weapon n whenever another one is in hand
//   NNB_TESTRESPAWN=1    presses "use" while dead (a new life in a bloodbath)
//   NNB_TESTCROUCH=<n>   crouches for the first half of every <n> inputs
static void ctrlTestAids(GINPUT &input)
{
    static int const testWalk = getenv("NNB_TESTWALK") ? atoi(getenv("NNB_TESTWALK")) : 0;
    static int const testFace = getenv("NNB_TESTFACE") ? atoi(getenv("NNB_TESTFACE")) : 0;
    static int const testFire = getenv("NNB_TESTFIRE") ? atoi(getenv("NNB_TESTFIRE")) : 0;
    static int const testWeapon = getenv("NNB_TESTWEAPON") ? atoi(getenv("NNB_TESTWEAPON")) : 0;
    static int const testFireLog = getenv("NNB_FIRELOG") ? atoi(getenv("NNB_FIRELOG")) : 0;
    static int lastFireLogInput = -1;
    static int const testRespawn = getenv("NNB_TESTRESPAWN") ? atoi(getenv("NNB_TESTRESPAWN")) : 0;
    static int const testCrouch = getenv("NNB_TESTCROUCH") ? atoi(getenv("NNB_TESTCROUCH")) : 0;
    if (!(testWalk | testFace | testFire | testWeapon | testRespawn | testCrouch) || !gMe || !gMe->pSprite || !gMe->pXSprite)
        return;
    int const nInput = gNetFifoHead[myconnectindex];   // the number of the input being made
    if (testCrouch > 1 && gMe->pXSprite->health && nInput % testCrouch < testCrouch / 2)
        gInput.buttonFlags.crouch = 1;
    if (gMe->pXSprite->health == 0)
    {
        if (testRespawn && (nInput & 15) < 2)
            gInput.keyFlags.action = 1;
        return;
    }
    // Like a key held: tops up what the tick already has (as the keys above).
    auto const move = [&](int want) {
        gInput.syncFlags.run |= klabs(want) > 1024;
        if (want > 0 && gInput.forward + input.forward < want)
            input.forward = want - gInput.forward;
        else if (want < 0 && gInput.forward + input.forward > want)
            input.forward = want - gInput.forward;
    };
    if (testWalk == 4)
    {
        move(2048);
        // 24 a tick, however many frames the tick has (NNB_TESTTURN=<n>: n,
        // a wider circle).
        static int const nTurn = getenv("NNB_TESTTURN") ? atoi(getenv("NNB_TESTTURN")) : 24;
        static int nTurned = -1;
        if (nTurned != nInput)
            input.q16turn = fix16_sadd(input.q16turn, F16(nTurn)), nTurned = nInput;
    }
    bool bFacing = false;
    if (testFace)
    {
        // How far the tick has got, as a frame drawn now would have it
        // (viewDrawScreen): 65536 when the next input is due.
        int const nFrac = gViewInterpolate ? ClipRange(((totalclock-gNetFifoClock)+kTicsPerFrame).toScale16()/kTicsPerFrame, 0, 65536) : 65536;
        // A late joiner can spawn closer to the observer than the
        // selected player while exercising a skin change.
        static int const testSlot = getenv("NNB_TESTFACE_SLOT") ? atoi(getenv("NNB_TESTFACE_SLOT")) : -1;
        bool const bDrawn = testFace == 2;
        int x = gMe->pSprite->x, y = gMe->pSprite->y;
        if (bDrawn)
            viewDrawnFrom(nFrac, &x, &y);
        int nBestDist = INT32_MAX, nBestX = 0, nBestY = 0;
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (testSlot >= 0 && p != testSlot) continue;
            PLAYER const *const pOther = &gPlayer[p];
            if (p == myconnectindex || !pOther->pSprite || !pOther->pXSprite || pOther->pXSprite->health == 0
                || pOther->pSprite->statnum != kStatDude || (pOther->pSprite->cstat & CSTAT_SPRITE_INVISIBLE))
                continue;
            int const nSprite = pOther->pSprite->index;
            int ox = pOther->pSprite->x, oy = pOther->pSprite->y;
            if (bDrawn && gViewInterpolate && TestBitString(gInterpolateSprite, nSprite))
            {
                ox = interpolate(gPrevSpriteLoc[nSprite].x, ox, nFrac);
                oy = interpolate(gPrevSpriteLoc[nSprite].y, oy, nFrac);
            }
            int const d = approxDist(ox - x, oy - y);
            if (d < nBestDist)
                nBestDist = d, nBestX = ox, nBestY = oy;
        }
        if (nBestDist != INT32_MAX && nBestDist > 0)
        {
            // The view turns with every frame (gViewAngle, below): all the
            // way to it at once.
            bFacing = true;
            int const nWant = (int)lrint(atan2((double)(nBestY - y), (double)(nBestX - x)) * (1024.0 / 3.14159265358979)) & 2047;   // (to the nearest whole angle: a shot goes by those)
            fix16_t const q16Now = bDrawn ? gViewAngle + input.q16turn : gMe->q16ang + gInput.q16turn + input.q16turn;
            fix16_t q16Turn = (fix16_from_int(nWant) - q16Now) & 0x7ffffff;
            if (q16Turn > F16(1024))
                q16Turn -= F16(2048);
            input.q16turn = fix16_sadd(input.q16turn, q16Turn);
            if (testWalk == 3)
            {
                if (nBestDist > 2560)
                    move(2048);
                else if (nBestDist < 1280)
                    move(-1024);
            }
        }
    }
    bool const bWeapon = testWeapon > 0 && testWeapon < kWeaponMax;
    // (Once in two seconds: the state read here is the match's, behind this
    // player's inputs, and in Blood a weapon's key pressed again with it in
    // hand changes it: the TNT to the proximity bombs.)
    if (bWeapon && gMe->curWeapon != testWeapon && gMe->nextWeapon != testWeapon && (nInput % 60) == 0)
        gInput.newWeapon = testWeapon;
    if (testFire && ((nInput / 30) & 1) && (!bWeapon || gMe->curWeapon == testWeapon) && (!testFace || bFacing))
    {
        if (testFire == 2)
            gInput.buttonFlags.shoot2 = 1;
        else
            gInput.buttonFlags.shoot = 1;
    }
    if (testFire && testFireLog >= 3 && (nInput % 30) == 0 && lastFireLogInput != nInput)
    {
        lastFireLogInput = nInput;
        fprintf(stderr, "test fire: input %d weapon %d next %d has %d ammo", nInput, gMe->curWeapon, gMe->nextWeapon,
                (unsigned)testWeapon < kWeaponMax ? gMe->hasWeapon[testWeapon] : 0);
        for (int ammo = 0; ammo < 12; ammo++)
            fprintf(stderr, " %d", gMe->ammoCount[ammo]);
        fprintf(stderr, " facing %d shoot %d\n", bFacing, gInput.buttonFlags.shoot);
    }
}

static nnb_liveinputclock_t s_inputClock;

bool ctrlContinuousTurn()
{
    return s_inputClock.takeHeldTurn();
}

void ctrlRefreshViewInput(void)
{
    if (numplayers <= 1)
        return;
    // Publishing the last batch consumes gInput. If another deadline
    // falls between that poll and this draw, even within a millisecond,
    // rebuild the held controls before sending a row. A zero row while
    // walking makes the host subtract a full step from its next stand-in.
    bool const due = netAsync() && myconnectindex != connecthead && (int32_t)(totalclock - gNetFifoClock) >= 0;
    if (due || (gInputMode == INPUT_MODE_0 && s_inputClock.refreshDue(timerGetFractionalTicks())))
        ctrlGetInput();
}

void ctrlGetInput(void)
{
    ControlInfo info;
    s_inputClock.observeTurn(false, false);

    static int32_t turnHeldTime;
    static int32_t lastInputClock;
    double const localElapsed = numplayers == 1 ? s_inputClock.sample(timerGetFractionalTicks()) : 0.;
    auto const inputInterval = [localElapsed]() {
        if (numplayers > 1 && netAsync() && myconnectindex != connecthead)
            return s_inputClock.sampleClient(timerGetClockSampleMs(), (totalclock - gNetFifoClock).toScale16(),
                                             kTicsPerFrame, kTicsPerFrame * kTicsPerSec);
        return numplayers > 1 ? s_inputClock.sample(timerGetClockSampleMs(), 1000. / kTicsPerSec) : localElapsed;
    };
    int32_t const elapsedTics = (int32_t)totalclock - lastInputClock;
    lastInputClock = (int32_t)totalclock;

    if (!gGameStarted || gInputMode != INPUT_MODE_0 || !gMe || !gMe->pSprite)
    {
        turnHeldTime = 0;
        gInput = {};
        gInput.keyFlags.isTyping = gInputMode == INPUT_MODE_2 && gGameStarted && !VanillaMode();
        gInput.buttonFlags.inMenu = gGameMenuMgr.m_bActive && gGameStarted && numplayers > 1 && !VanillaMode();
        CONTROL_GetInput(&info);
        inputInterval();
        ctrlRadialWeaponMenu(NULL, true);
        return;
    }

    GINPUT input = {};
    CONTROL_ProcessBinds();

    if (gMouseAiming)
        gMouseAim = 0;

    if (BUTTON(gamefunc_Mouse_Aiming))
    {
        if (gMouseAiming)
            gMouseAim = 1;
        else
        {
            CONTROL_ClearButton(gamefunc_Mouse_Aiming);
            gMouseAim = !gMouseAim;
            if (gMouseAim)
            {
                if (!bSilentAim)
                    viewSetMessage("Mouse aiming ON");
            }
            else
            {
                if (!bSilentAim)
                    viewSetMessage("Mouse aiming OFF");
                gInput.keyFlags.lookCenter = 1;
            }
        }
    }
    else if (gMouseAiming)
        gInput.keyFlags.lookCenter = 1;

    CONTROL_GetInput(&info);

    // The device poll advances totalclock. Integrate up to that same
    // sample so that a delay inside the poll contributes to this batch.
    double const elapsedInputTicks = inputInterval();
    auto scaleAdjustmentToInterval = [=](double x) { return x * kTicsPerSec * elapsedInputTicks / 1000.; };

    if (MouseDeadZone)
    {
        if (info.mousey > 0)
            info.mousey = max(info.mousey - MouseDeadZone, 0);
        else if (info.mousey < 0)
            info.mousey = min(info.mousey + MouseDeadZone, 0);

        if (info.mousex > 0)
            info.mousex = max(info.mousex - MouseDeadZone, 0);
        else if (info.mousex < 0)
            info.mousex = min(info.mousex + MouseDeadZone, 0);
    }

    if (MouseBias)
    {
        if (klabs(info.mousex) > klabs(info.mousey))
            info.mousey = tabledivide32_noinline(info.mousey, MouseBias);
        else
            info.mousex = tabledivide32_noinline(info.mousex, MouseBias);
    }

    if (gQuitRequest)
        gInput.keyFlags.quit = 1;

    if (gGameStarted && gInputMode != INPUT_MODE_2 && gInputMode != INPUT_MODE_1
        && BUTTON(gamefunc_Send_Message))
    {
        CONTROL_ClearButton(gamefunc_Send_Message);
        keyFlushScans();
        gInputMode = INPUT_MODE_2;
        gPlayerMsg.bTeamMessage = 0;
    }

    if (gGameStarted && gInputMode != INPUT_MODE_2 && gInputMode != INPUT_MODE_1
        && BUTTON(gamefunc_Send_Message_Team))
    {
        CONTROL_ClearButton(gamefunc_Send_Message_Team);
        keyFlushScans();
        gInputMode = INPUT_MODE_2;
        gPlayerMsg.bTeamMessage = gGameOptions.nGameType == kGameTypeTeams;
    }

    if (BUTTON(gamefunc_AutoRun))
    {
        CONTROL_ClearButton(gamefunc_AutoRun);
        gAutoRun = !gAutoRun;
        if (gAutoRun)
            viewSetMessage("Auto run ON");
        else
            viewSetMessage("Auto run OFF");
    }

    if (BUTTON(gamefunc_Map_Toggle))
    {
        CONTROL_ClearButton(gamefunc_Map_Toggle);
        viewToggle(gViewMode);
    }

    if (gViewMode == 4 && BUTTON(gamefunc_Map_Follow_Mode))
    {
        CONTROL_ClearButton(gamefunc_Map_Follow_Mode);
        gFollowMap = !gFollowMap;
        gViewMap.FollowMode(gFollowMap);
    }

    if (BUTTON(gamefunc_Shrink_Screen))
    {
        if (gViewMode == 3)
        {
            CONTROL_ClearButton(gamefunc_Shrink_Screen);
            viewResizeView(gViewSize + 1);
        }
        if (gViewMode == 2 || gViewMode == 4)
        {
            gZoom = ClipLow(gZoom - (elapsedTics<<5), 64);
            gViewMap.nZoom = gZoom;
        }
    }

    if (BUTTON(gamefunc_Enlarge_Screen))
    {
        if (gViewMode == 3)
        {
            CONTROL_ClearButton(gamefunc_Enlarge_Screen);
            viewResizeView(gViewSize - 1);
        }
        if (gViewMode == 2 || gViewMode == 4)
        {
            gZoom = ClipHigh(gZoom + (elapsedTics<<5), 4096);
            gViewMap.nZoom = gZoom;
        }
    }

    if (BUTTON(gamefunc_Toggle_Crosshair))
    {
        static int32_t nAimReticleOld = 1;
        CONTROL_ClearButton(gamefunc_Toggle_Crosshair);
        if (!gAimReticle)
            gAimReticle = nAimReticleOld;
        else
            nAimReticleOld = gAimReticle, gAimReticle = 0;
    }

    if (BUTTON(gamefunc_Next_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Next_Weapon);
        gInput.keyFlags.nextWeapon = 1;
    }

    if (BUTTON(gamefunc_Previous_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Previous_Weapon);
        gInput.keyFlags.prevWeapon = 1;
    }

    if (BUTTON(gamefunc_Last_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Last_Weapon);
        gInput.keyFlags.lastWeapon = 1;
    }

    if (BUTTON(gamefunc_Show_Opponents_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Show_Opponents_Weapon);
        gShowWeapon = (gShowWeapon+1)%3;
    }

    if (BUTTON(gamefunc_Jump))
        gInput.buttonFlags.jump = 1;

    if (BUTTON(gamefunc_Crouch))
    {
        gInput.buttonFlags.crouch = 1;
        if (gCrouchToggle && gMe && !gMe->isUnderwater)
        {
            if (gCrouchToggleState == 0)
                gCrouchToggleState = 1;
            else if (gCrouchToggleState == 2) // stop crouching
                gCrouchToggleState = 3, gInput.buttonFlags.crouch = 0;
            else if (gCrouchToggleState == 3)
                gInput.buttonFlags.crouch = 0;
        }
    }
    else if (gCrouchToggle && (gCrouchToggleState > 0) && (gCrouchToggleState < 3) && gMe && !gMe->isUnderwater)
    {
        gInput.buttonFlags.crouch = 1;
        gCrouchToggleState = 2;
    }
    else
    {
        gCrouchToggleState = 0;
    }

    if (gCrouchToggle && gInput.buttonFlags.jump) // reset crouch toggle state on jump
        gCrouchToggleState = 0;

    if (gCrouchAuto && gMe && gMe->pSprite && !gMe->isUnderwater)
    {
        static int gLastCrouchCheck = 0;
        static char bCrouchState = 0;
        while (gLastCrouchCheck != gLevelTime)
        {
            bCrouchState = 0;
            gLastCrouchCheck = gLevelTime;

            spritetype *pSprite = gMe->pSprite;
            int16_t nSectnum = pSprite->sectnum;
            if (!sectRangeIsFine(nSectnum))
                break;
            if (gLowerLink[nSectnum] >= 0) // we have a ror sector above us, abort
                break;
            int32_t nAng, nX, nY, nZ, fZ, cZ, fZCurrentSect, nDiff;
            nAng = pSprite->ang;
            nX = pSprite->x;
            nY = pSprite->y;
            nZ = pSprite->z;
            getzsofslope(nSectnum, nX, nY, &cZ, &fZCurrentSect); // get current floor
            if ((sector[nSectnum].ceilingpicnum < 4080) || (sector[nSectnum].ceilingpicnum > 4095)) // if sector does not have a fake ceiling (e.g. E4M4 elevator), checking this sector
            {
                nDiff = cZ - fZCurrentSect;
                if ((nDiff < -3072) && (nDiff > -15000)) // we're in tiny crawl space, keep crouching
                {
                    bCrouchState = 1;
                    break;
                }
            }

            const char bInAir = (pSprite->flags&kPhysFalling) && (zvel[pSprite->index] < -1000);
            const int32_t nStepX = mulscale30(128, Cos(nAng));
            const int32_t nStepY = mulscale30(128, Sin(nAng));
            int16_t nSectnumNew = nSectnum;
            for (int i = 0; i < 3; i++) // check sector in front of player
            {
                nX += nStepX; // move forward
                nY += nStepY;
                updatesector(nX, nY, &nSectnumNew);
                if (nSectnumNew == nSectnum)
                    continue;
                if (nSectnumNew == -1) // we drilled too far sir, abort
                    break;
                if (gLowerLink[nSectnumNew] >= 0) // we have a ror sector above us, abort
                    break;
                if ((sector[nSectnumNew].ceilingpicnum >= 4080) && (sector[nSectnumNew].ceilingpicnum <= 4095)) // if sector HAS a fake ceiling (e.g. E4M4 elevator), skip
                    continue;
                getzsofslope(nSectnumNew, nX, nY, &cZ, &fZ);
                if (bInAir) // if player is in air, use current Z height position as compare
                    nDiff = cZ - nZ;
                else
                    nDiff = cZ - fZCurrentSect;
                if ((nDiff < -3072) && (nDiff > -15000))
                {
                    nDiff = cZ - (nDiff>>1);
                    bCrouchState = cansee(nX, nY, nDiff, nSectnumNew, pSprite->x, pSprite->y, nDiff, nSectnum); // if the area we want to crouch in has direct line of sight to the player
                    break;
                }
            }
            break;
        }
        if (bCrouchState && !gInput.buttonFlags.jump)
            gInput.buttonFlags.crouch = 1;
    }

    if (BUTTON(gamefunc_Weapon_Fire))
        gInput.buttonFlags.shoot = 1;

    if (BUTTON(gamefunc_Weapon_Special_Fire))
        gInput.buttonFlags.shoot2 = 1;

    if (BUTTON(gamefunc_Open))
    {
        CONTROL_ClearButton(gamefunc_Open);
        gInput.keyFlags.action = 1;
    }

    gInput.buttonFlags.lookUp |= BUTTON(gamefunc_Look_Up);
    gInput.buttonFlags.lookDown |= BUTTON(gamefunc_Look_Down);

    if (BUTTON(gamefunc_Look_Up) || BUTTON(gamefunc_Look_Down))
        gInput.keyFlags.lookCenter = 1;
    else
    {
        gInput.buttonFlags.lookUp |= BUTTON(gamefunc_Aim_Up);
        gInput.buttonFlags.lookDown |= BUTTON(gamefunc_Aim_Down);
    }

    if (BUTTON(gamefunc_Aim_Center))
    {
        CONTROL_ClearButton(gamefunc_Aim_Center);
        gInput.keyFlags.lookCenter = 1;
    }

    gInput.keyFlags.spin180 |= BUTTON(gamefunc_Turn_Around);

    if (BUTTON(gamefunc_Inventory_Left))
    {
        CONTROL_ClearButton(gamefunc_Inventory_Left);
        gInput.keyFlags.prevItem = 1;
    }

    if (BUTTON(gamefunc_Inventory_Right))
    {
        CONTROL_ClearButton(gamefunc_Inventory_Right);
        gInput.keyFlags.nextItem = 1;
    }

    if (BUTTON(gamefunc_Inventory_Use))
    {
        CONTROL_ClearButton(gamefunc_Inventory_Use);
        gInput.keyFlags.useItem = 1;
    }

    if (BUTTON(gamefunc_BeastVision))
    {
        CONTROL_ClearButton(gamefunc_BeastVision);
        gInput.useFlags.useBeastVision = 1;
    }

    if (BUTTON(gamefunc_CrystalBall))
    {
        CONTROL_ClearButton(gamefunc_CrystalBall);
        gInput.useFlags.useCrystalBall = 1;
    }

    if (BUTTON(gamefunc_JumpBoots))
    {
        CONTROL_ClearButton(gamefunc_JumpBoots);
        gInput.useFlags.useJumpBoots = 1;
    }

    if (BUTTON(gamefunc_MedKit) || gAutoMedkit)
    {
        CONTROL_ClearButton(gamefunc_MedKit);
        gInput.useFlags.useMedKit = 1;
    }

    for (int i = 0; i < 10; i++)
    {
        if (BUTTON(gamefunc_Weapon_1 + i))
        {
            CONTROL_ClearButton(gamefunc_Weapon_1 + i);
            gInput.newWeapon = 1 + i;
        }
    }

    if (BUTTON(gamefunc_ProximityBombs))
    {
        CONTROL_ClearButton(gamefunc_ProximityBombs);
        gInput.newWeapon = kWeaponProxyTNT;
        if (!VanillaMode())
            gInput.newWeapon += kWeaponMax; // adding kWeaponMax will flag the new weapon selection to ignore the TNT/remote/proxy cycling behavior
    }

    if (BUTTON(gamefunc_RemoteBombs))
    {
        CONTROL_ClearButton(gamefunc_RemoteBombs);
        gInput.newWeapon = kWeaponRemoteTNT;
        if (!VanillaMode())
            gInput.newWeapon += kWeaponMax; // adding kWeaponMax will flag the new weapon selection to ignore the TNT/remote/proxy cycling behavior
    }

    if (BUTTON(gamefunc_Holster_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Holster_Weapon);
        gInput.keyFlags.holsterWeapon = 1;
    }

    int const run = gRunKeyMode ? (BUTTON(gamefunc_Run) | gAutoRun) : (BUTTON(gamefunc_Run) ^ gAutoRun);
    int const run2 = BUTTON(gamefunc_Run);
    int const keyMove = (1 + run) << 10;

    gInput.syncFlags.run |= run;

    if (gInput.forward < keyMove && gInput.forward > -keyMove)
    {
        if (BUTTON(gamefunc_Move_Forward))
            input.forward += keyMove;
        if (BUTTON(gamefunc_Move_Backward))
            input.forward -= keyMove;
    }

    if (gInput.strafe < keyMove && gInput.strafe > -keyMove)
    {
        if (BUTTON(gamefunc_Strafe_Left))
            input.strafe += keyMove;
        if (BUTTON(gamefunc_Strafe_Right))
            input.strafe -= keyMove;
    }


    char turnLeft = 0, turnRight = 0;

    if (BUTTON(gamefunc_Strafe))
    {
        if (gInput.strafe < keyMove && gInput.strafe > -keyMove)
        {
            if (BUTTON(gamefunc_Turn_Left))
                input.strafe += keyMove;
            if (BUTTON(gamefunc_Turn_Right))
                input.strafe -= keyMove;
        }
    }
    else
    {
        if (BUTTON(gamefunc_Turn_Left))
            turnLeft = 1;
        if (BUTTON(gamefunc_Turn_Right))
            turnRight = 1;
    }
    if (MIRRORMODE & 1) // mirror mode (horiz), invert controls
    {
        input.strafe = -input.strafe;
        info.mousex = -info.mousex;
        if (turnLeft && !turnRight)
            turnLeft = 0, turnRight = 1;
        else if (turnRight && !turnLeft)
            turnLeft = 1, turnRight = 0;
        info.dx = -info.dx;
        info.dyaw = -info.dyaw;
    }
    if ((MIRRORMODE & 2) && gMouseAim) // mirror mode (vert), invert y axis for mouse aiming
    {
        info.mousey = -info.mousey;
        info.dpitch = -info.dpitch;
    }

    if (turnLeft || turnRight)
        turnHeldTime += elapsedTics;
    else
        turnHeldTime = 0;

    if (turnLeft)
        input.q16turn = fix16_ssub(input.q16turn, fix16_from_float(scaleAdjustmentToInterval(ClipHigh(12 * turnHeldTime, gTurnSpeed)>>2)));
    if (turnRight)
        input.q16turn = fix16_sadd(input.q16turn, fix16_from_float(scaleAdjustmentToInterval(ClipHigh(12 * turnHeldTime, gTurnSpeed)>>2)));

    if (!gTurnAcceleration || (((gTurnAcceleration == 2) || run2 || run) && (turnHeldTime > 24)))
        input.q16turn = fix16_sadd(input.q16turn, input.q16turn);

    fix16_t const mouseYaw = BUTTON(gamefunc_Strafe) ? 0 : NNB_MouseFixed(info.mousex, 32);
    if (BUTTON(gamefunc_Strafe))
        input.strafe -= info.mousex;
    else
        input.q16turn = fix16_sadd(input.q16turn, mouseYaw);

    fix16_t const mouseLook = gMouseAim ? NNB_MouseFixed(gMouseAimingFlipped ? info.mousey : -info.mousey, 128) : 0;
    if (gMouseAim)
        input.q16mlook = fix16_sadd(input.q16mlook, mouseLook);
    else
        input.forward -= info.mousey;

    ctrlRadialWeaponMenu(&info, false);
    if (gWeaponRadialMenuState != 0) // clear button state if radial menu is active
    {
        gInput.buttonFlags.shoot = gInput.buttonFlags.shoot2 = 0;
        gInput.keyFlags.lastWeapon = gInput.keyFlags.nextWeapon = gInput.keyFlags.prevWeapon = 0;
        gInput.keyFlags.action = 0;
        gInput.keyFlags.nextItem = gInput.keyFlags.prevItem = gInput.keyFlags.useItem = 0;
        if (gWeaponRadialMenuState > -2) // don't mute analog stick input while button cooldown is active after closing radial menu
            return;
    }

    if (CONTROL_JoystickEnabled) // controller input
    {
        constexpr float analogExtent  = 32767.f; // KEEPINSYNC sdlayer.cpp
        // The stick is held like a key: a tick moves as far as the stick is
        // pushed, full tilt (CONTROL_ANALOGFULL, control.h) at the keys' speed,
        // walking or running as with the keys, and in proportion in between.
        // Like the keys above, it tops up what the tick already has, however
        // many frames are drawn in it. It used to add the stick unscaled on
        // every frame: running, any push was full speed; walking was held to
        // 256 a frame, so the speed was the frame rate's.
        auto const topUp = [](int has, int want) { return want > 0 ? max(want - has, 0) : want < 0 ? min(want - has, 0) : 0; };
        int const stickStrafe = clamp(-info.dx * keyMove / CONTROL_ANALOGFULL, -keyMove, keyMove);
        int const stickForward = clamp(-info.dz * keyMove / CONTROL_ANALOGFULL, -keyMove, keyMove);
        input.strafe += topUp(gInput.strafe + input.strafe, stickStrafe);
        input.forward += topUp(gInput.forward + input.forward, stickForward);
        if (info.mousey == 0)
        {
            if (gMouseAim)
                input.q16mlook = fix16_sadd(input.q16mlook, fix16_from_float(scaleAdjustmentToInterval((gMouseAimingFlipped ? info.dpitch : -info.dpitch) * 64.0 / analogExtent)));
            else
                input.forward -= lrint(scaleAdjustmentToInterval(info.dyaw / analogExtent));
        }
        input.q16turn = fix16_sadd(input.q16turn, fix16_from_float(scaleAdjustmentToInterval(info.dyaw * 64.0 / analogExtent)));
        if (gTargetAimAssist && !info.mousex && !info.mousey && gMe && gMe->pSprite)
        {
            static int nLastLevelTick = 0;
            static char bLookingAtTarget = 0;
            if (nLastLevelTick != gLevelTime)
            {
                const int nHit = HitScan(gMe->pSprite, gMe->zView, Cos(gMe->pSprite->ang)>>16, Sin(gMe->pSprite->ang)>>16, gMe->slope, CLIPMASK0, 0);
                bLookingAtTarget = (nHit == 3) && IsDudeSprite(&sprite[gHitInfo.hitsprite]);
                nLastLevelTick = gLevelTime;
            }
            if (bLookingAtTarget)
                input.q16turn >>= 1;
        }
        if (gCenterViewOnDrop == 2)
        {
            gInput.keyFlags.lookCenter = 1;
            gCenterViewOnDrop = 1;
        }
    }

    if (KB_KeyPressed(sc_Pause)) // 0xc5 in disassembly
    {
        if (gDemo.bRecording) // hack - open the menu instead of pausing as pausing is broken for demo playback (yes, even for v1.21)
        {
            keyFlushScans();
            keySetState(sc_Escape, 1);
        }
        else
            gInput.keyFlags.pause = 1;
        KB_ClearKeyDown(sc_Pause);
    }

    if (!gViewMap.bFollowMode && gViewMode == 4)
    {
        const int nForward = gMouseAim ? input.forward : clamp(-info.mousey, -2048, 2048);
        const int nStrafe = input.strafe;
        const int nSpeed = ClipLow((4096-gZoom)>>6, 16);
        gViewMap.turn += input.q16turn<<2;
        gViewMap.forward += gMouseAim ? int(scaleAdjustmentToInterval(nForward))*nSpeed : nForward;
        gViewMap.strafe += int(scaleAdjustmentToInterval(nStrafe))*nSpeed;
        input.q16turn = 0;
        input.forward = 0;
        input.strafe = 0;
    }
    auto const deviceTurn = input.q16turn;
    ctrlTestAids(input);   // NNBuild: testing aids (environment variables); nothing otherwise
    // Releasing the control, moving the mouse, or a scripted turn sends
    // the whole remaining angle in this batch.
    s_inputClock.observeTurn(turnLeft != turnRight || (CONTROL_JoystickEnabled && info.dyaw),
                             info.mousex || input.q16turn != deviceTurn);
    gInput.forward = clamp(gInput.forward + input.forward, -2048, 2048);
    gInput.strafe = clamp(gInput.strafe + input.strafe, -2048, 2048);
    gInput.q16turn = fix16_sadd(gInput.q16turn, input.q16turn);
    gInput.q16mlook = fix16_clamp(fix16_sadd(gInput.q16mlook, input.q16mlook), F16(-127)>>2, F16(127)>>2);
    if (gMe && gMe->pXSprite && gMe->pXSprite->health != 0 && !gPaused && ((osd->flags & OSD_DRAW) != OSD_DRAW))
    {
        CONSTEXPR int upAngle = 289;
        CONSTEXPR int downAngle = -347;
        CONSTEXPR double lookStepUp = 4.0*upAngle/60.0;
        CONSTEXPR double lookStepDown = -4.0*downAngle/60.0;
        fix16_t const beforeYaw = gViewAngle, beforeLook = gViewLook;
        gViewAngle = (gViewAngle + input.q16turn + fix16_from_float(scaleAdjustmentToInterval(gViewAngleAdjust))) & 0x7ffffff;
        if (gViewLookRecenter)
        {
            if (gViewLook < 0)
                gViewLook = fix16_min(gViewLook+fix16_from_float(scaleAdjustmentToInterval(lookStepDown)), F16(0));
            if (gViewLook > 0)
                gViewLook = fix16_max(gViewLook-fix16_from_float(scaleAdjustmentToInterval(lookStepUp)), F16(0));
        }
        else
        {
            gViewLook = fix16_clamp(gViewLook+fix16_from_float(scaleAdjustmentToInterval(gViewLookAdjust)), F16(downAngle), F16(upAngle));
        }
        gViewLook = fix16_clamp(gViewLook+(input.q16mlook << 3), F16(downAngle), F16(upAngle));
        if (numplayers > 1)
            viewRecordAimInput(beforeYaw, beforeLook, gViewAngle, gViewLook, mouseYaw, 8 * mouseLook);
    }
}

void ctrlJoystickRumble(int nTime)
{
    if (!CONTROL_JoystickEnabled || !joystick.hasRumble || !gSetup.joystickrumble)
        return;

    const int nRumble = nTime<<9;
    nTime = ClipLow(nTime, 28)<<3;
    joystick.rumbleHigh = UINT16_MAX > joystick.rumbleHigh + nRumble ? joystick.rumbleHigh + nRumble : UINT16_MAX;
    joystick.rumbleLow  = UINT16_MAX > joystick.rumbleHigh + nRumble ? joystick.rumbleLow  + nRumble : UINT16_MAX;
    joystick.rumbleHigh >>= 1;
    joystick.rumbleTime = nTime      > joystick.rumbleTime ? nTime : joystick.rumbleTime;
}

int gWeaponRadialMenuState = 0;
int gWeaponRadialMenuChoice = -1;

void ctrlRadialWeaponMenu(const ControlInfo *pInput, const bool bReset)
{
    const char *sSfxSound[3] = {"runeuse", "footstn1", "footstn2"};
    const int nSfxVol[3] = {42, 44, 64};
    const int nSfxFreq[3] = {14600, 11025, 11025};
    const int nSfxChoice = (gRadialMenuSfx&3)-1;
    const char kWeaponSelectTable[12] = // angle to weapon slot
    {
        kWeaponTNT,
        kWeaponSprayCan,
        kWeaponShotgun,
        kWeaponTommy,
        kWeaponFlare,
        kWeaponPitchfork,
        kWeaponLifeLeech,
        kWeaponVoodoo,
        kWeaponTesla,
        kWeaponNapalm,
        kWeaponRemoteTNT,
        kWeaponProxyTNT,
    };
    const char kWeaponSlotTable[12] = // weapon enum to slot
    {
        5,
        4,
        2,
        3,
        9,
        0,
        1,
        8,
        6,
        7,
        11,
        10,
    };
    static int nMenuCooldown = 0;
    static int nOldMouseX = 0, nOldMouseY = 0;

    if (bReset || !gMe || !gMe->pXSprite || (gMe->pXSprite->health == 0))
    {
        gWeaponRadialMenuState = nMenuCooldown = 0;
        if (gTimeSlowed)
        {
            timerInit(CLOCKTICKSPERSECOND);
            gTimeSlowed = false;
        }
        nOldMouseX = nOldMouseY = 0; // reset mouse state when radial is closed
        return;
    }

    int nX, nY;
    switch (gRadialMenuYaw)
    {
    case 0: // strafe
        nX = pInput->dz;
        break;
    case 1: // move
        nX = pInput->dx;
        if (MIRRORMODE & 1) // mirror mode (horiz), invert controls
            nX = -nX;
        break;
    case 2: // turn
        nX = pInput->dpitch;
        if (MIRRORMODE & 2) // mirror mode (vert), invert y axis
            nX = -nX;
        break;
    case 3: // look
        nX = pInput->dyaw;
        if (MIRRORMODE & 1) // mirror mode (horiz), invert controls
            nX = -nX;
        break;
    default:
        nX = 0;
        break;
    }
    switch (gRadialMenuPitch)
    {
    case 0: // strafe
        nY = pInput->dz;
        break;
    case 1: // move
        nY = pInput->dx;
        if (MIRRORMODE & 1) // mirror mode (horiz), invert controls
            nY = -nY;
        break;
    case 2: // turn
        nY = pInput->dpitch;
        if (MIRRORMODE & 2) // mirror mode (vert), invert y axis
            nY = -nY;
        break;
    case 3: // look
        nY = pInput->dyaw;
        if (MIRRORMODE & 1) // mirror mode (horiz), invert controls
            nY = -nY;
        break;
    default:
        nY = 0;
        break;
    }

    int nThresholdX, nThresholdY;
    if (!nX && !nY) // no input, defaul to mouse input
    {
        nOldMouseY += pInput->mousey;
        nX = nOldMouseY>>2;
        if (MIRRORMODE & 2) // mirror mode (vert), invert y axis
            nX = -nX;
        nOldMouseX += pInput->mousex;
        nY = nOldMouseX>>2;
        if (MIRRORMODE & 1) // mirror mode (horiz), invert controls
            nY = -nY;
        nThresholdX = nThresholdY = gRadialMenuMouseThreshold;
    }
    else
    {
        if (gRadialMenuYawInvert)
            nX = -nX;
        if (gRadialMenuPitchInvert)
            nY = -nY;
        nThresholdX = gRadialMenuThresholdX;
        nThresholdY = gRadialMenuThresholdY;
    }

    char bButton = BUTTON(gamefunc_Radial_Weapon_Menu);
    if (!bButton && (gRadialMenuToggle == 2) && (gWeaponRadialMenuState < 1))
        bButton = gInput.keyFlags.nextWeapon || gInput.keyFlags.prevWeapon;
    if (gWeaponRadialMenuState > 0) // bind next/prev item buttons to change wheel position
    {
        if (gInput.keyFlags.nextItem)
            gInput.keyFlags.nextWeapon = 1;
        if (gInput.keyFlags.prevItem)
            gInput.keyFlags.prevWeapon = 1;
    }

    switch (gWeaponRadialMenuState)
    {
    case 0:
    {
        if (!bButton)
            break;
        gWeaponRadialMenuState = gRadialMenuToggle ? 4 : 1;
        if (gRadialMenuSlowDown && (gGameOptions.nGameType == kGameTypeSinglePlayer)) // only allow slowdown during singleplayer
        {
            timerInit(CLOCKTICKSPERSECOND>>4);
            gTimeSlowed = true;
        }
        if ((gMe->input.newWeapon >= kWeaponPitchfork) && (gMe->input.newWeapon <= kWeaponRemoteTNT)) // set the reticle to the weapon being switched to
            gWeaponRadialMenuChoice = gMe->input.newWeapon;
        else if ((gMe->nextWeapon >= kWeaponPitchfork) && (gMe->nextWeapon <= kWeaponRemoteTNT)) // set the reticle to the weapon being switched to
            gWeaponRadialMenuChoice = gMe->nextWeapon;
        else if ((gMe->curWeapon >= kWeaponPitchfork) && (gMe->curWeapon <= kWeaponRemoteTNT)) // weapon is not being switched, fall back to currently held weapon
            gWeaponRadialMenuChoice = gMe->curWeapon;
        else if (WeaponIsEquipable(gMe, kWeaponPitchfork)) // no current weapon found, fallback to pitchfork (if available)
            gWeaponRadialMenuChoice = kWeaponPitchfork;
        else // something went terribly wrong, don't set to any weapon slot
            gWeaponRadialMenuChoice = -1;
        break;
    }
    case 4:
    case 5:
    case 1:
    {
        char bAbort = 0;
        if (gInput.buttonFlags.shoot || gInput.buttonFlags.shoot2 || gInput.keyFlags.lastWeapon || gInput.keyFlags.action || gInput.keyFlags.useItem) // these button instantly picks currently selected weapon and close menu
            bAbort = 1;
        else if (gRadialMenuToggle && !bButton && (gWeaponRadialMenuState == 4)) // wait until button is released before checking to close radial menu for toggle mode
            gWeaponRadialMenuState = 5;
        else if (gRadialMenuToggle && bButton && (gWeaponRadialMenuState == 5)) // second click, wait for player to release the toggle button before closing
            gWeaponRadialMenuState = 1;
        else if ((!gRadialMenuToggle && !bButton) || (gRadialMenuToggle && !bButton && gWeaponRadialMenuState == 1))
            bAbort = 1;

        if (bAbort) // we're done, safely close radial menu
        {
            gWeaponRadialMenuState = 2;
            break;
        }

        int nNewChoice;
        if ((gInput.keyFlags.nextWeapon || gInput.keyFlags.prevWeapon) && (gWeaponRadialMenuChoice != -1)) // set selection to next/previous wheel slice (assuming we have a slot already selected)
        {
            nNewChoice = kWeaponSlotTable[gWeaponRadialMenuChoice-1];
            for (;;) // loop to next/prev weapon in wheel
            {
                if (gInput.keyFlags.prevWeapon)
                {
                    nNewChoice++;
                    if (nNewChoice > 11) // check for overflow
                        nNewChoice -= 12;
                }
                else
                {
                    nNewChoice--;
                    if (nNewChoice < 0) // check for overflow
                        nNewChoice += 12;
                }
                const int nNewWeapon = kWeaponSelectTable[nNewChoice];
                if (gMe->curWeapon == nNewWeapon || WeaponIsEquipable(gMe, nNewWeapon))
                {
                    nNewChoice = nNewWeapon;
                    break;
                }
            }
            if ((gWeaponRadialMenuChoice != nNewChoice) && WeaponIsEquipable(gMe, nNewChoice)) // if we have a new slot selected, check if it is valid and we have the weapon
            {
                gWeaponRadialMenuChoice = nNewChoice;
                if (nSfxChoice >= 0)
                    sndStartSample(sSfxSound[nSfxChoice], nSfxVol[nSfxChoice], -1, nSfxFreq[nSfxChoice]);
            }
        }
        else if ((klabs(nX) >= nThresholdX) || (klabs(nY) >= nThresholdY)) // above threshold, read from stick
        {
            nNewChoice = getangle(nX, nY) * (12*5) / kAngMask;
            const int nChoiceRounded = nNewChoice%5;
            if ((nChoiceRounded != 0) && (nChoiceRounded != 1) && (nChoiceRounded != 4)) // if player has NOT selected the middle of slice, or the two adjacent points next to the middle, abort
                break;
            if (nChoiceRounded == 1) // counter-clockwise adjacent slice
            {
                nNewChoice--;
            }
            else if (nChoiceRounded == 4) // clockwise adjacent slice
            {
                nNewChoice++;
                if (nNewChoice >= 12*5) // check for overflow
                    nNewChoice -= 12*5;
            }
            nNewChoice = ClipRange(nNewChoice/5U, 0, 12);
            const int nNewWeapon = kWeaponSelectTable[nNewChoice];
            if ((nNewWeapon != gWeaponRadialMenuChoice) && WeaponIsEquipable(gMe, nNewWeapon)) // if we have a new slot selected, check if it is valid and we have the weapon
            {
                gWeaponRadialMenuChoice = nNewWeapon;
                if (nSfxChoice >= 0)
                    sndStartSample(sSfxSound[nSfxChoice], nSfxVol[nSfxChoice], -1, nSfxFreq[nSfxChoice]);
            }
            else if (nNewWeapon != gWeaponRadialMenuChoice) // new slot is unselectable, check neighbor slots
            {
                int nChoiceNext = nNewChoice+1, nChoicePrev = nNewChoice-1; // try adjacent slot
                if (nChoiceNext >= 12)
                    nChoiceNext = 0;
                if (nChoicePrev < 0)
                    nChoicePrev = 11;
                nChoiceNext = kWeaponSelectTable[nChoiceNext];
                nChoicePrev = kWeaponSelectTable[nChoicePrev];
                const char bCanPickNext = (nChoiceNext == gWeaponRadialMenuChoice) || WeaponIsEquipable(gMe, nChoiceNext);
                const char bCanPickPrev = (nChoicePrev == gWeaponRadialMenuChoice) || WeaponIsEquipable(gMe, nChoicePrev);
                if (bCanPickNext != bCanPickPrev) // if ONLY ONE of our neighbor slots are valid, snap to adjacent slice
                {
                    if (bCanPickNext)
                    {
                        if ((nSfxChoice >= 0) && (gWeaponRadialMenuChoice != nChoiceNext))
                            sndStartSample(sSfxSound[nSfxChoice], nSfxVol[nSfxChoice], -1, nSfxFreq[nSfxChoice]);
                        gWeaponRadialMenuChoice = nChoiceNext;
                    }
                    else if (bCanPickPrev)
                    {
                        if ((nSfxChoice >= 0) && (gWeaponRadialMenuChoice != nChoicePrev))
                            sndStartSample(sSfxSound[nSfxChoice], nSfxVol[nSfxChoice], -1, nSfxFreq[nSfxChoice]);
                        gWeaponRadialMenuChoice = nChoicePrev;
                    }
                }
            }
        }
        else // player not moving stick above threshold or pressing next/previous weapon buttons - don't update selection
            break;
        nOldMouseX = ClipRange(nOldMouseX, -nThresholdX*2, nThresholdX*2); // picked a slot, clamp mouse state
        nOldMouseY = ClipRange(nOldMouseY, -nThresholdY*2, nThresholdY*2);
        break;
    }
    case 2:
    {
        gWeaponRadialMenuState = -1;
        if ((gWeaponRadialMenuChoice != -1) || (gMe->curWeapon == gWeaponRadialMenuChoice)) // don't bother re-equipping same weapon
        {
            if (!VanillaMode(true))
                gInput.newWeapon = gWeaponRadialMenuChoice+kWeaponMax; // adding kWeaponMax will flag the new weapon selection to ignore the TNT/remote/proxy cycling behavior
            else
                gInput.newWeapon = gWeaponRadialMenuChoice;
        }
        if (gTimeSlowed)
        {
            timerInit(CLOCKTICKSPERSECOND);
            gTimeSlowed = false;
        }
        break;
    }
    case -1: // await until player releases button
    {
        if (bButton)
            break;
        gWeaponRadialMenuState = -2; // start countdown
        nMenuCooldown = gLevelTime;
        break;
    }
    case -2: // this state is used to add a delay between radial menu closure and clearing button inputs (fixes triggering buttons on tick after closing menu)
    {
        if (klabs(nMenuCooldown - gLevelTime) >= (kTicsPerSec>>2)) // if enough time has passed, allow button inputs to become active again
            gWeaponRadialMenuState = nMenuCooldown = 0;
        nOldMouseX = nOldMouseY = 0; // reset mouse state when radial is closed
        break;
    }
    default:
        break;
    }
}
