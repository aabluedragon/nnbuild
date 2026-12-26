//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 sirlemonhead, Nuke.YKT

This file is part of PCExhumed.

PCExhumed is free software; you can redistribute it and/or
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

#include "input.h"
#include "engine.h"
#include "anims.h"
#include "exhumed.h"
#include "player.h"
#include "serial.h"
#include "network.h"
#include "nnbnet.h"
#include "keyboard.h"
#include "control.h"
#include "config.h"
#include "status.h"
#include <string.h>
#include "gun.h"

int nNetMoves = 0;

short nInputStack = 0;

short bStackNode[kMaxPlayers];

short nTypeStack[kMaxPlayers];
PlayerInput sPlayerInput[kMaxPlayers];

int *pStackPtr;

// (nInputStack * 32) - 11;

void PushInput(PlayerInput *pInput, int edx)
{
    if (!bStackNode[edx])
    {
//		memcpy(sInputStack[nInputStack], pInput,
    }
}

int PopInput()
{
    if (!nInputStack)
        return -1;

    nInputStack--;

    // TEMP
    return 0;
}

void InitInput()
{
    memset(nTypeStack, 0, sizeof(nTypeStack));
    nInputStack = 0;
    memset(bStackNode, 0, sizeof(bStackNode));

//	pStackPtr = &sInputStack;
}

void ClearSpaceBar(short nPlayer)
{
    sPlayerInput[nPlayer].buttons &= 0x0FB;
    CONTROL_ClearButton(gamefunc_Open);
}

void GetLocalInput()
{
    // The original game has seven numbered weapon buttons.  PowerSlave
    // Exhumed adds the Manacle as slot 8 and puts Amun Bomb before the flame
    // thrower.  Keep the classic packet path byte-for-byte as it was (for
    // its demos and controls), but encode the remaster's authored ordering
    // when this is a -kex session.
    int weapon = 0;
    if (g_kexMode)
    {
        static int const s_kexWeaponForSlot[] = {
            0, 1, 2, 4, 3, 5, 6, 7
        };
        for (int slot = (int)ARRAY_SIZE(s_kexWeaponForSlot) - 1; slot >= 0; slot--)
        {
            if (BUTTON(gamefunc_Weapon_1 + slot))
            {
                weapon = s_kexWeaponForSlot[slot] + 1;
                break;
            }
        }
    }
    else
    {
        for (int i = 6; i >= 0; i--)
        {
            if (BUTTON(gamefunc_Weapon_1 + i))
            {
                weapon = i + 1;
                break;
            }
        }
    }

    // The mouse wheel or the weapon menu, in a network game (ChooseWeapon).
    if (!weapon)
        weapon = g_chosenWeapon;
    g_chosenWeapon = 0;

    if (PlayerList[nLocalPlayer].nHealth)
    {
        lLocalButtons = (BUTTON(gamefunc_Crouch) << 4) | (BUTTON(gamefunc_Fire) << 3)
                      | (BUTTON(gamefunc_Jump)<<0) | (weapon<<13);
    }
    else
    {
        lLocalButtons = 0;
    }

    lLocalButtons |= BUTTON(gamefunc_Open) << 2;

    {
        // Testing aids, each switched by an environment variable (the ones
        // that walk and turn are PlayerTestAids, whose turn is made again
        // here, from what is on the screen as this input is taken):
        PlayerTestAids(NULL);
        // NNB_TESTFIRE=1 holds the fire button for a second, then lets go for
        // a second.
        // NNB_TESTCROUCH=<ticks> crouches for the first half of every <ticks>.
        static int const testCrouch = Bgetenv("NNB_TESTCROUCH") ? Batoi(Bgetenv("NNB_TESTCROUCH")) : 0;
        if (testCrouch > 1 && PlayerList[nLocalPlayer].nHealth && (int)(totalmoves % testCrouch) < testCrouch / 2)
            lLocalButtons |= kButtonCrouch;
        static int const testFire = Bgetenv("NNB_TESTFIRE") ? Batoi(Bgetenv("NNB_TESTFIRE")) : 0;
        if (testFire && PlayerList[nLocalPlayer].nHealth && ((totalmoves / 30) & 1))
            lLocalButtons |= kButtonFire;
        // Values >1 wait that many ticks before pressing use, so a test can
        // cover the death weapon that comes up after the camera settles.
        static int const testRespawn = Bgetenv("NNB_TESTRESPAWN") ? Batoi(Bgetenv("NNB_TESTRESPAWN")) : 0;
        if (testRespawn)
        {
            static int died = -1;
            static int score = 0;
            auto const &me = PlayerList[nLocalPlayer];
            if (testRespawn > 1 && score != nPlayerScore[nLocalPlayer])
            {
                score = nPlayerScore[nLocalPlayer];
                fprintf(stderr, "life: score %d\n", score);
            }
            if (me.nHealth > 0)
            {
                if (died >= 0 && testRespawn > 1)
                    fprintf(stderr, "life: respawn hp %d weapon %d mummy %d score %d\n",
                            me.nHealth, me.nCurrentWeapon, me.bIsMummified, nPlayerScore[nLocalPlayer]);
                died = -1;
            }
            else
            {
                if (died < 0 || totalmoves < died)
                    died = totalmoves;
                if (testRespawn == 1 || totalmoves - died >= testRespawn)
                {
                    int const phase = (testRespawn == 1 ? totalmoves : totalmoves - died - testRespawn) & 15;
                    if (testRespawn > 1 && !phase)
                        fprintf(stderr, "life: use action %d weapon %d mummy %d score %d\n",
                                me.nAction, me.nCurrentWeapon, me.bIsMummified, nPlayerScore[nLocalPlayer]);
                    if (phase < 2)
                        lLocalButtons |= kButtonOpen;
                }
            }
        }
        // NNB_TESTWEAPON=<n> presses weapon key n every two seconds, while
        // NNB_TESTFIRE has let go of the trigger (the player has to own the
        // weapon: NNB_TESTGUNS).
        static int const testWeapon = Bgetenv("NNB_TESTWEAPON") ? Batoi(Bgetenv("NNB_TESTWEAPON")) : 0;
        if (testWeapon > 0 && testWeapon <= 7 && PlayerList[nLocalPlayer].nHealth && (totalmoves % 60) >= 10 && (totalmoves % 60) < 12)
            lLocalButtons = (lLocalButtons & 0x1FFF) | (testWeapon << 13);
        // NNB_TESTGUNS=1 types the cheat for every weapon and its ammunition
        // every five seconds (a new life starts with the sword alone).
        static int const testGuns = Bgetenv("NNB_TESTGUNS") ? Batoi(Bgetenv("NNB_TESTGUNS")) : 0;
        if (testGuns && PlayerList[nLocalPlayer].nHealth && (totalmoves % 150) == 45)
        {
            extern int lLocalCodes;     // exhumed.cpp: the cheats typed, for the next input
            lLocalCodes |= kButtonCheatGuns;
        }
    }

// TODO	ExecRecord(&sPlayerInput[nLocalPlayer], sizeof(PlayerInput));
}

void BackupInput()
{

}

void SendInput()
{

}

void HideLoggedOffPlayer(int nPlayer)
{
    int const sprites[] = { PlayerList[nPlayer].nSprite, nDoppleSprite[nPlayer], nPlayerFloorSprite[nPlayer] };
    for (int i : sprites)
        if ((unsigned)i < kMaxSprites)
            sprite[i].cstat = 0x8000u; // invisible, no collision or hitscan
}

void LogoffPlayer(int nPlayer)
{
    if ((unsigned)nPlayer >= kMaxPlayers || nPlayer == nLocalPlayer)
        return;

    if (PlayerList[nPlayer].someNetVal == -1)
        return;

    sPlayerInput[nPlayer] = {};
    sPlayerInput[nPlayer].nItem = -1;

    HideLoggedOffPlayer(nPlayer);
    ForgetFireAttacker(nPlayer);
    PlayerList[nPlayer].someNetVal = -1;

    if (playerNames[nPlayer][0])
        StatusMessage(150, "%s left the game", playerNames[nPlayer]);
    else
        StatusMessage(150, "Player %d has left the game", nPlayer);

    // ExNet keeps the roster slot for a rejoin and tracks departures in
    // s_gone. A zero legacy count would put an empty dedicated server in
    // the single-player map screen and omit multiplayer starts on load.
    if (!ExNet_Enabled())
        nNetPlayerCount--;
}

void UpdateInputs()
{
    nNetMoveFrames = moveframes;

    if (nNetPlayerCount)
    {
        if (bSerialPlay) {
            UpdateSerialInputs();
        }
        else {
            UpdateNetInputs();
        }

        nNetMoves++;

        if (!nNetMoves) {
            nNetMoves++;
        }
    }
}

/*
ClearSpaceBar_
    GetLocalInput_
    GetModemInput_
    BackupInput_
    SendInput_
    SendToUnAckd_
    LogoffPlayer_
    UpdateInputs_
    faketimerhandler_
*/

void ClearAllKeys()
{
    KB_ClearKeysDown();
    KB_FlushKeyboardQueue();
}

void WaitNoKey(int nSecs, void (*pFunc) (void))
{
    int nTotalTime = (kTimerTicks * nSecs) + (int)totalclock;

    while (nTotalTime > (int)totalclock)
    {
        HandleAsync();
        if (pFunc) {
            pFunc();
        }
    }
}

int WaitAnyKey(int nSecs)
{
    int nTotalTime = (int)totalclock + (kTimerTicks * nSecs);

    while (1)
    {
        HandleAsync();
        if (nTotalTime <= (int)totalclock || nSecs == -1) {
            return -1;
        }

        int i = 0;

        do
        {
            if (KB_KeyDown[i])
            {
                KB_KeyDown[i] = 0;
                return i;
            }

            i++;

        } while (i < 106);
    }
}


/*
    Name:  _nLocalPlayer
  Name:  _nNetPlayerCount
  Name:  _nModemPlayer
  Name:  _nNetMoves
  Name:  _lLocalButtons
  Name:  _lLocalCodes
  Name:  _nInputStack
  Name:  _bSyncNet
  Name:  _lStartupTime
  Name:  _bStackNode
  Name:  _sSync
  Name:  _nTypeStack
  Name:  _sPlayerInput
  Name:  _pStackPtr
  Name:  _sInputStack

  */
