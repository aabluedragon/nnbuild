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

#include "engine.h"
#include "player.h"
#include "anims.h"
#include "status.h"
#include "kexmenu.h"
#include "exhumed.h"
#include "sequence.h"
#include "init.h"
#include "names.h"
#include "items.h"
#include "view.h"
#include "trigdat.h"
#include "light.h"
#include "save.h"
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "typedefs.h"
#include "nnbnet.h"
#include "nnbscore.h"   // NNBuild: scoreboard helpers

//short nMaskY;
//short statusmask[MAXXDIM];

static short nAnimsFree = 0;

short message_timer = 0;
char message_text[80];
int magicperline;
int airperline;
int healthperline;
int nAirFrames;
int nCounter;
int nCounterDest;

short nStatusSeqOffset;
short nItemFrames;

int laststatusx;
int laststatusy;

int16_t nItemSeq;
short nDigit[3];

short nMagicFrames;
short nHealthLevel;
short nItemFrame;
short nMeterRange;
short nMagicLevel;
short nHealthFrame;
short nMagicFrame;

short statusx;
short statusy;
short nHealthFrames;
short airframe;

int16_t nFirstAnim;
int16_t nLastAnim;
short nItemAltSeq;

short airpages = 0;
short ammodelay = 3;
short nCounterBullet = -1;

struct statusAnim
{
    int16_t s1;
    int16_t s2;
//    int16_t nPage;
    int8_t nPrevAnim;
    int8_t nNextAnim;
};

#define kMaxStatusAnims		50

statusAnim StatusAnim[kMaxStatusAnims];
uint8_t StatusAnimsFree[kMaxStatusAnims];
uint8_t StatusAnimFlags[kMaxStatusAnims];

short nItemSeqOffset[] = {91, 72, 76, 79, 68, 87, 83};

short word_9AD54[kMaxPlayers] = {0, 0, 0, 0, 0, 0, 0, 0};
int dword_9AD64[kMaxPlayers] = {0, 0, 0, 0, 0, 0, 0, 0};

void SetCounterDigits();
void SetItemSeq();
void SetItemSeq2(int nSeqOffset);
void DestroyStatusAnim(short nAnim);


int BuildStatusAnim(int val, int nFlags)
{
    // destroy this anim if it already exists
    for (int i = nFirstAnim; i >= 0; i = StatusAnim[i].nPrevAnim)
    {
        if (StatusAnim[i].s1 == val) {
            DestroyStatusAnim(i);
            break;
        }
    }

    if (nAnimsFree <= 0) {
        return -1;
    }

    nAnimsFree--;

    uint8_t nStatusAnim = StatusAnimsFree[nAnimsFree];

    StatusAnim[nStatusAnim].nPrevAnim = -1;
    StatusAnim[nStatusAnim].nNextAnim = nLastAnim;

    if (nLastAnim < 0) {
        nFirstAnim = nStatusAnim;
    }
    else {
        StatusAnim[nLastAnim].nPrevAnim = nStatusAnim;
    }

    nLastAnim = nStatusAnim;

    StatusAnim[nStatusAnim].s1 = val;
    StatusAnim[nStatusAnim].s2 = 0;
    StatusAnimFlags[nStatusAnim] = nFlags;
//    StatusAnim[nStatusAnim].nPage = numpages;
    return nStatusAnim;
}

void RefreshStatus()
{
    // Before InitStatus() there is no status bar to refresh. A video mode set
    // that early (a startup command, Alt+Enter) went round for ever in here.
    if (!nMeterRange)
        return;

    short nLives = nPlayerLives[nLocalPlayer];
    if (nLives < 0 || nLives > kMaxPlayerLives) {
        bail2dos("illegal value for nPlayerLives #%d\n", nLocalPlayer);
    }

    // draws the red dots that indicate the lives amount
    BuildStatusAnim(145 + (2 * nLives), 0);

    uint16_t nKeys = PlayerList[nLocalPlayer].keys;

    int val = 37;

    for (int i = 0; i < 4; i++)
    {
        if (nKeys & 0x1000) {
            BuildStatusAnim(val, 0);
        }

        nKeys >>= 1;
        val += 2;
    }

    SetPlayerItem(nLocalPlayer, nPlayerItem[nLocalPlayer]);
    SetHealthFrame(0);
    SetMagicFrame();
    SetAirFrame();
}

void InitStatus()
{
    nStatusSeqOffset = SeqOffsets[kSeqStatus];
    nHealthFrames = SeqSize[nStatusSeqOffset + 1];
    int nPicNum   = seq_GetSeqPicnum(kSeqStatus, 1, 0);
    nMagicFrames  = SeqSize[nStatusSeqOffset + 129];
    nHealthFrame  = 0;
    nMagicFrame   = 0;
    nHealthLevel  = 0;
    nMagicLevel   = 0;
    nMeterRange   = tilesiz[nPicNum].y;
    magicperline  = 1000 / nMeterRange;
    healthperline = 800 / nMeterRange;
    nAirFrames = SeqSize[nStatusSeqOffset + 133];
    airperline = 100 / nAirFrames;
    nCounter   = 0;
    nCounterDest = 0;

    memset(nDigit, 0, sizeof(nDigit));

    SetCounter(0);
    SetHealthFrame(0);
    SetMagicFrame();

    for (int i = 0; i < kMaxStatusAnims; i++) {
        StatusAnimsFree[i] = i;
    }

    nLastAnim  = -1;
    nFirstAnim = -1;
    nItemSeq   = -1;
    nAnimsFree = kMaxStatusAnims;
    statusx    = xdim - 320;
    textpages  = 0;
    message_timer = 0;
    statusy = ydim - 200;
}

void MoveStatusAnims()
{
    for (int i = nFirstAnim; i >= 0; i = StatusAnim[i].nPrevAnim)
    {
        seq_MoveSequence(-1, nStatusSeqOffset + StatusAnim[i].s1, StatusAnim[i].s2);

        StatusAnim[i].s2++;

        short nSize = SeqSize[nStatusSeqOffset + StatusAnim[i].s1];

        if (StatusAnim[i].s2 >= nSize)
        {
            if (StatusAnimFlags[i] & 0x10) {
                StatusAnim[i].s2 = 0;
            }
            else {
                StatusAnim[i].s2 = nSize - 1; // restart it
            }
        }
    }
}

void DestroyStatusAnim(short nAnim)
{
    int8_t nPrev = StatusAnim[nAnim].nPrevAnim;
    int8_t nNext = StatusAnim[nAnim].nNextAnim;

    if (nNext >= 0) {
        StatusAnim[nNext].nPrevAnim = nPrev;
    }

    if (nPrev >= 0) {
        StatusAnim[nPrev].nNextAnim = nNext;
    }

    if (nAnim == nFirstAnim) {
        nFirstAnim = nPrev;
    }

    if (nAnim == nLastAnim) {
        nLastAnim = nNext;
    }

    StatusAnimsFree[nAnimsFree] = (uint8_t)nAnim;
    nAnimsFree++;
}

void DrawStatusAnims()
{
    for (int i = nFirstAnim; i >= 0; i = StatusAnim[i].nPrevAnim)
    {
        int nSequence = nStatusSeqOffset + StatusAnim[i].s1;

        seq_DrawStatusSequence(nSequence, StatusAnim[i].s2, 0);

/*
        if (StatusAnim[nAnim].s2 >= (SeqSize[nSequence] - 1))
        {
            if (!(StatusAnimFlags[nAnim] & 0x10))
            {
                StatusAnim[nAnim].nPage--;
                if (StatusAnim[nAnim].nPage <= 0) {
                    DestroyStatusAnim(nAnim);
                }
            }
        }
*/
    }
}

void SetMagicFrame()
{
    nMagicLevel = (kMaxMagic - PlayerList[nLocalPlayer].nMagic) / magicperline;

    if (nMagicLevel >= nMeterRange) {
        nMagicLevel = nMeterRange - 1;
    }

    if (nMagicLevel < 0) {
        nMagicLevel = 0;
    }

    SetItemSeq();
}

// NNBuild: the magic meter as it is now, as SetMagicFrame sets it; the
// picture of the item beside it is started again only if it shows another
// item than the player holds, or the wrong one of its two kinds (enough magic
// to use it, or not). For a state taken in place (LoadSave::
// LoadNetworkSnapshotInPlace): the state stream brings one several times a
// second, and the item's picture would never get past its first frames.
void SetMagicFrameKeepItem()
{
    short const nItem = nPlayerItem[nLocalPlayer];
    bool keep = nItem < 0 && nItemSeq < 0;
    if (nItem >= 0 && nItem < (short)ARRAY_SIZE(nItemSeqOffset) && nItemSeq >= 0)
    {
        // (MoveStatus shows the item's sequence, the next one for a blink,
        // or the one two on while there is not magic enough: nItemAltSeq.)
        bool const lacks = nItemMagic[nItem] > PlayerList[nLocalPlayer].nMagic;
        keep = nItemSeq - nItemAltSeq == nItemSeqOffset[nItem] && (nItemAltSeq == 2) == lacks;
    }
    if (!keep)
    {
        SetMagicFrame();
        return;
    }
    nMagicLevel = (kMaxMagic - PlayerList[nLocalPlayer].nMagic) / magicperline;
    if (nMagicLevel >= nMeterRange) {
        nMagicLevel = nMeterRange - 1;
    }
    if (nMagicLevel < 0) {
        nMagicLevel = 0;
    }
}

void SetHealthFrame(short nVal)
{
    nHealthLevel = (kMaxHealth - PlayerList[nLocalPlayer].nHealth) / healthperline;

    if (nHealthLevel >= nMeterRange ) {
        nHealthLevel = nMeterRange - 1;
    }

    if (nHealthLevel < 0) {
        nHealthLevel = 0;
    }

    if (nVal < 0) {
        BuildStatusAnim(4, 0);
    }
}

void SetAirFrame()
{
    airframe = PlayerList[nLocalPlayer].nAir / airperline;

    if (airframe >= nAirFrames)
    {
        airframe = nAirFrames - 1;
    }
    else if (airframe < 0)
    {
        airframe = 0;
    }
}

void SetCounter(short nVal)
{
    if (nVal <= 999)
    {
        if (nVal < 0) {
            nVal = 0;
        }
    }
    else {
        nVal = 999;
    }

    nCounterDest = nVal;
}

void SetCounterImmediate(short nVal)
{
    SetCounter(nVal);
    nCounter = nCounterDest;

    SetCounterDigits();
}

void SetCounterDigits()
{
    nDigit[2] = 3 * (nCounter / 100 % 10);
    nDigit[1] = 3 * (nCounter / 10 % 10);
    nDigit[0] = 3 * (nCounter % 10);
}

void SetItemSeq()
{
    short nItem = nPlayerItem[nLocalPlayer];
    if (nItem < 0)
    {
        nItemSeq = -1;
        return;
    }

    short nOffset = nItemSeqOffset[nItem];

    SetItemSeq2(nOffset);
}

void SetItemSeq2(int nSeqOffset)
{
    short nItem = nPlayerItem[nLocalPlayer];

    if (nItemMagic[nItem] <= PlayerList[nLocalPlayer].nMagic) {
        nItemAltSeq = 0;
    }
    else {
        nItemAltSeq = 2;
    }

    nItemFrame = 0;
    nItemSeq = nSeqOffset + nItemAltSeq;
    nItemFrames = SeqSize[nItemSeq + nStatusSeqOffset];
}

void SetPlayerItem(short nPlayer, short nItem)
{
    nPlayerItem[nPlayer] = nItem;

    if (nPlayer == nLocalPlayer)
    {
        SetItemSeq();
        if (nItem >= 0) {
            BuildStatusAnim(156 + (2 * PlayerList[nLocalPlayer].items[nItem]), 0);
        }
    }
}

void SetNextItem(int nPlayer)
{
    short nItem = nPlayerItem[nPlayer];

    int i;

    for (i = 6; i > 0; i--)
    {
        nItem++;
        if (nItem == 6)
            nItem = 0;

        if (PlayerList[nPlayer].items[nItem] != 0)
            break;
    }

    if (i > 0) {
        SetPlayerItem(nPlayer, nItem);
    }
}

void SetPrevItem(int nPlayer)
{
    if (nPlayerItem[nPlayer] == -1)
        return;

    int nItem = nPlayerItem[nPlayer];

    int i;

    for (i = 6; i > 0; i--)
    {
        nItem--;
        if (nItem < 0)
            nItem = 5;

        if (PlayerList[nPlayer].items[nItem] != 0)
            break;
    }

    if (i > 0) {
        SetPlayerItem(nPlayer, nItem);
    }
}

void MoveStatus()
{
    if (nItemSeq >= 0)
    {
        nItemFrame++;

        if (nItemFrame >= nItemFrames)
        {
            if (nItemSeq == 67) {
                SetItemSeq();
            }
            else
            {
                nItemSeq -= nItemAltSeq;

                if (nItemAltSeq || totalmoves & 0x1F)
                {
                    if (nItemSeq < 2) {
                        nItemAltSeq = 0;
                    }
                }
                else
                {
                    nItemAltSeq = 1;
                }

                nItemFrame = 0;
                nItemSeq += nItemAltSeq;
                nItemFrames = SeqSize[nStatusSeqOffset + nItemSeq];
            }
        }
    }

    if (message_timer)
    {
        message_timer -= 4;
        if (message_timer <= 0)
        {
            if (screensize > 0) {
                textpages = numpages;
            }

            message_timer = 0;
        }
    }

    nHealthFrame++;
    if (nHealthFrame >= nHealthFrames) {
        nHealthFrame = 0;
    }

    nMagicFrame++;
    if (nMagicFrame >= nMagicFrames) {
        nMagicFrame = 0;
    }

    MoveStatusAnims();

    if (nCounter == nCounterDest)
    {
        nCounter = nCounterDest;
        ammodelay = 3;
        return;
    }
    else
    {
        ammodelay--;
        if (ammodelay > 0) {
            return;
        }
    }

    int eax = nCounterDest - nCounter;

    if (eax <= 0)
    {
        if (eax >= -30)
        {
            for (int i = 0; i < 3; i++)
            {
                nDigit[i]--;

                if (nDigit[i] < 0)
                {
                    nDigit[i] += 30;
                }

                if (nDigit[i] < 27) {
                    break;
                }
            }
        }
        else
        {
            nCounter += (nCounterDest - nCounter) >> 1;
            SetCounterDigits();
            return;
        }
    }
    else
    {
        if (eax <= 30)
        {
            for (int i = 0; i < 3; i++)
            {
                nDigit[i]++;

                if (nDigit[i] <= 27) {
                    break;
                }

                if (nDigit[i] >= 30) {
                    nDigit[i] -= 30;
                }
            }
        }
        else
        {
            nCounter += (nCounterDest - nCounter) >> 1;
            SetCounterDigits();
            return;
        }
    }

    if (!(nDigit[0] % 3)) {
        nCounter = nDigit[0] / 3 + 100 * (nDigit[2] / 3) + 10 * (nDigit[1] / 3);
    }

    eax = nCounterDest - nCounter;
    if (eax < 0) {
        eax = -eax;
    }

    ammodelay = 4 - (eax >> 1);
    if (ammodelay < 1) {
        ammodelay = 1;
    }
}

void UnMaskStatus()
{
#if 0
    for (int i = 0; i < xdim; i++) {
        startdmost[i] = ydim;
    }
#endif
}

void MaskStatus()
{
#if 0
    for (int i = 0; i < xdim; i++)
    {
        short bx = startdmost[i];
        short cx = statusmask[i];

        if (bx > cx) {
            startdmost[i] = cx;
        }
    }
#endif
}

void LoadStatus()
{
#if 0
    int i;
    short nSize;
    short tmp;
    short buffer[1024];
//	memset(buffer, 0, sizeof(buffer)); // bjd - added by me

    for (i = 0; i < xdim; i++) {
        statusmask[i] = ydim;
    }

    nMaskY = ydim;

    int hStatus = kopen4load("status.msk", 1);
    if (!hStatus) {
        return;
    }

    kread(hStatus, &nSize, sizeof(nSize));

    int nCount = nSize >> 1;

    kread(hStatus, &tmp, sizeof(tmp));
    kread(hStatus, buffer, nSize);

    kclose(hStatus);

    short *pStatusMask = statusmask;

    for (i = 0; i < nCount; i++)
    {
        int v8 = ydim - ((ydim * buffer[i]) / 200);
        *pStatusMask++ = ydim - v8;

        if (bHiRes) {
            *pStatusMask++ = ydim - v8;
        }

        if (ydim - v8 < nMaskY) {
            nMaskY = ydim - v8;
        }
    }
#endif
}

struct HudMessage
{
    char text[512];
    uint32_t started;
    uint32_t duration;
};
static HudMessage netMessages[6];

int NetMessageFirstRow()
{
    if (!nNetPlayerCount || (g_kexMode && KexHud_Available()))
        return 0;
    // The classic HUD draws player score badges across the top of the view.
    // A timed match also draws its countdown immediately below the badges.
    if (nNetTime > 0)
    {
        int const clockY = (bHiRes ? nViewTop / 2 : nViewTop) + (nViewTop <= 0 ? 20 : 15);
        return (clockY + 8 + 8) / 9;
    }
    return 2;
}

void DrawNetMessages(int row)
{
    uint32_t const now = timerGetTicks();
    for (auto const &msg : netMessages)
        if (now - msg.started < msg.duration)
            row = PrintHudLines(row, msg.text, 12);
}

void ClearStatusMessage()
{
    message_timer = 0;
    message_text[0] = '\0';
}

void StatusMessage(int messageTime, const char *fmt, ...)
{
    if (g_nnbAhead || ExNet_ResyncQuiet())
        return;

    va_list args;
    va_start(args, fmt);
    if (ExNet_Enabled())
    {
        memmove(netMessages + 1, netMessages, sizeof(netMessages) - sizeof(netMessages[0]));
        auto &msg = netMessages[0];
        vsnprintf(msg.text, sizeof(msg.text), fmt, args);
        msg.started = timerGetTicks();
        msg.duration = max(0, messageTime) * 1000u / 120u;
    }
    else
    {
        message_timer = messageTime;
        vsnprintf(message_text, sizeof(message_text), fmt, args);
    }
    va_end(args);

    if (screensize > 0) {
        textpages = numpages;
    }
}

void DrawSnakeCamStatus()
{
    printext(0, 0, "S E R P E N T   C A M", kTileFont);
}

void DrawStatus()
{
    // NNBuild: in Kex mode draw the remaster's slim bar instead of Build
    // PowerSlave's ornate panel.
    if (g_kexMode && KexHud_Available())
    {
        KexHud_Draw();
        return;
    }

    char numberBuf[10] = {0};
    char stringBuf[20] = {0};
    char coordBuf[50] = {0}; // not sure of the size for this?

    if (!bFullScreen && nNetTime)
    {
        // bjd - commenting out this check seems to fix the black status bar at 320x200 resolution
//		if (bHiRes) {
            NoClip();
//		}

        // draw the main bar itself
        seq_DrawStatusSequence(nStatusSeqOffset, 0, 0);

        seq_DrawStatusSequence(nStatusSeqOffset + 128, 0, 0);
        seq_DrawStatusSequence(nStatusSeqOffset + 127, 0, 0);
        seq_DrawStatusSequence(nStatusSeqOffset + 1, nHealthFrame, nHealthLevel);
        seq_DrawStatusSequence(nStatusSeqOffset + 129, nMagicFrame, nMagicLevel);
        seq_DrawStatusSequence(nStatusSeqOffset + 125, 0, 0); // draw ankh on health pool
        seq_DrawStatusSequence(nStatusSeqOffset + 130, 0, 0); // draw health pool frame (top)
        seq_DrawStatusSequence(nStatusSeqOffset + 131, 0, 0); // magic pool frame (bottom)

        if (nItemSeq >= 0) {
            seq_DrawStatusSequence(nItemSeq + nStatusSeqOffset, nItemFrame, 0);
        }

        // draws health level dots, animates breathing lungs and other things
        DrawStatusAnims();

        // draw the blue air level meter when underwater (but not responsible for animating the breathing lungs otherwise)
        if (airpages)
        {
            seq_DrawStatusSequence(nStatusSeqOffset + 133, airframe, 0);
            // airpages--;
        }

        // draw compass
        seq_DrawStatusSequence(nStatusSeqOffset + 35, ((inita + 128) & kAngleMask) >> 8, 0);

        /*
        if (bCoordinates)
        {
            sprintf(numberBuf, "%i", lastfps);
            // char *cFPS = itoa(lastfps, numberBuf, 10);
            printext(xdim - 20, nViewTop, numberBuf, kTile159, -1);
        }
        */

        // draw ammo count
        seq_DrawStatusSequence(nStatusSeqOffset + 44, nDigit[2], 0);
        seq_DrawStatusSequence(nStatusSeqOffset + 45, nDigit[1], 0);
        seq_DrawStatusSequence(nStatusSeqOffset + 46, nDigit[0], 0);

        // bjd - commenting out this check seems to fix the black status bar at 320x200 resolution
//		if (bHiRes) {
            Clip();
//		}
    }

    if (nNetPlayerCount)
    {
        NoClip();

        int shade;

        if ((int)totalclock / kTimerTicks & 1) {
            shade = -100;
        }
        else {
            shade = 127;
        }

        int nTile = kTile3593;

        // NNBuild: a host without a window does not play and has no score
        // here; the others share the width.
        int nShown = 0;
        for (int i = 0; i < nTotalPlayers; i++)
        {
            int const state = ExNet_ScorePlayerState(i);
            // Keep departed players in the held scoreboard, but remove their
            // live HUD badge as soon as the roster marks them as left.
            nShown += state != EXNET_SCORE_NONE && state != EXNET_SCORE_LEFT;
        }

        int const spacing = 320 / (nShown + 1);
        int x = spacing;

        for (int i = 0; i < nTotalPlayers; i++, nTile++)
        {
            int const state = ExNet_ScorePlayerState(i);
            if (state == EXNET_SCORE_NONE || state == EXNET_SCORE_LEFT)
                continue;

            int nScore = nPlayerScore[i];
            if (word_9AD54[i] == nScore)
            {
                int v9 = dword_9AD64[i];
                if (v9 && v9 <= (int)totalclock) {
                    dword_9AD64[i] = 0;
                }
            }
            else
            {
                word_9AD54[i] = nScore;
                dword_9AD64[i] = (int)totalclock + 30;
            }

            overwritesprite(x, 7, nTile, 0, 3, kPalNormal);

            if (i != nLocalPlayer) {
                shade = -100;
            }

            sprintf(stringBuf, "%d", nPlayerScore[i]);
            int nStringLen = MyGetStringWidth(stringBuf);

            myprintext(x - (nStringLen / 2), 4, stringBuf, shade);

            // Exhumed's badges used to show only a number, which made it
            // difficult to tell whose score was whose. Keep the compact top
            // row, with each active player's nickname beneath their badge.
            // Trim long names to the player's slot to avoid overlap.
            char name[sizeof(playerNames[0])];
            Bstrncpyz(name, playerNames[i][0] ? playerNames[i] : "PLAYER", sizeof(name));
            while (name[0] && MyGetStringWidth(name) > spacing - 8)
                name[strlen(name) - 1] = '\0';
            if (name[0])
            {
                int const nameWidth = MyGetStringWidth(name);
                myprintext(x - (nameWidth / 2), 20, name, shade);
            }

            x += spacing;
        }

        if (nNetTime >= 0)
        {
            int y = nViewTop;

            if (nNetTime)
            {
                int v12 = (nNetTime + 29) / 30 % 60;
                int v13 = (nNetTime + 29) / 1800;
                nNetTime += 29;

                sprintf(stringBuf, "%d.%02d", v13, v12);

                if (bHiRes) {
                    y = nViewTop / 2;
                }

                if (nViewTop <= 0) {
                    y += 20;
                }
                else {
                    y += 15;
                }

                nNetTime -= 29;
            }
            else
            {
                y = 100;
                strcpy(stringBuf, "GAME OVER");
            }

            int nLenString = MyGetStringWidth(stringBuf);
            myprintext((320 - nLenString) / 2, y, stringBuf, 0);
        }

        Clip();
    }

    if (bCoordinates)
    {
        int nSprite = PlayerList[nLocalPlayer].nSprite;

        int x = (nViewLeft + nViewRight) / 2;

        sprintf(coordBuf, "X %d", (int)sprite[nSprite].x);
        printext(x, nViewTop + 1, coordBuf, kTileFont);

        sprintf(coordBuf, "Y %d", (int)sprite[nSprite].y);
        printext(x, nViewTop + 10, coordBuf, kTileFont);
    }

    if (bHolly)
    {
        sprintf(message_text, "HOLLY: %s", sHollyStr);
        printext(0, 0, message_text, kTileFont);
    }
    else if (nSnakeCam < 0)
    {
        if (!ExNet_Enabled() && message_timer) {
            printext(0, 0, message_text, kTileFont);
        }
    }
}

class StatusLoadSave : public LoadSave
{
public:
    virtual void Load();
    virtual void Save();
};

void StatusLoadSave::Load()
{
    // The status bar is this computer's own: all of it stays when the host's
    // state is taken in place (state sync).
    ReadMine(&nAnimsFree, sizeof(nAnimsFree));
    ReadMine(&message_timer, sizeof(message_timer));
    ReadMine(&message_text, sizeof(message_text));
    ReadMine(&magicperline, sizeof(magicperline));
    ReadMine(&airperline, sizeof(airperline));
    ReadMine(&healthperline, sizeof(healthperline));
    ReadMine(&nAirFrames, sizeof(nAirFrames));
    ReadMine(&nCounter, sizeof(nCounter));
    ReadMine(&nCounterDest, sizeof(nCounterDest));
    ReadMine(&nStatusSeqOffset, sizeof(nStatusSeqOffset));
    ReadMine(&nItemFrames, sizeof(nItemFrames));
    ReadMine(&laststatusx, sizeof(laststatusx));
    ReadMine(&laststatusy, sizeof(laststatusy));
    ReadMine(&nItemSeq, sizeof(nItemSeq));
    ReadMine(nDigit, sizeof(nDigit));
    ReadMine(&nMagicFrames, sizeof(nMagicFrames));
    ReadMine(&nHealthLevel, sizeof(nHealthLevel));
    ReadMine(&nItemFrame, sizeof(nItemFrame));
    ReadMine(&nMeterRange, sizeof(nMeterRange));
    ReadMine(&nMagicLevel, sizeof(nMagicLevel));
    ReadMine(&nHealthFrame, sizeof(nHealthFrame));
    ReadMine(&nMagicFrame, sizeof(nMagicFrame));
    ReadMine(&statusx, sizeof(statusx));
    ReadMine(&statusy, sizeof(statusy));
    ReadMine(&nHealthFrames, sizeof(nHealthFrames));
    ReadMine(&airframe, sizeof(airframe));
    ReadMine(&nFirstAnim, sizeof(nFirstAnim));
    ReadMine(&nLastAnim, sizeof(nLastAnim));
    ReadMine(&nItemAltSeq, sizeof(nItemAltSeq));
    ReadMine(&airpages, sizeof(airpages));
    ReadMine(&ammodelay, sizeof(ammodelay));
    ReadMine(&nCounterBullet, sizeof(nCounterBullet));

    ReadMine(StatusAnim, sizeof(StatusAnim));
    ReadMine(StatusAnimsFree, sizeof(StatusAnimsFree));
    ReadMine(StatusAnimFlags, sizeof(StatusAnimFlags));
}

void StatusLoadSave::Save()
{
    Write(&nAnimsFree, sizeof(nAnimsFree));
    Write(&message_timer, sizeof(message_timer));
    Write(&message_text, sizeof(message_text));
    Write(&magicperline, sizeof(magicperline));
    Write(&airperline, sizeof(airperline));
    Write(&healthperline, sizeof(healthperline));
    Write(&nAirFrames, sizeof(nAirFrames));
    Write(&nCounter, sizeof(nCounter));
    Write(&nCounterDest, sizeof(nCounterDest));
    Write(&nStatusSeqOffset, sizeof(nStatusSeqOffset));
    Write(&nItemFrames, sizeof(nItemFrames));
    Write(&laststatusx, sizeof(laststatusx));
    Write(&laststatusy, sizeof(laststatusy));
    Write(&nItemSeq, sizeof(nItemSeq));
    Write(nDigit, sizeof(nDigit));
    Write(&nMagicFrames, sizeof(nMagicFrames));
    Write(&nHealthLevel, sizeof(nHealthLevel));
    Write(&nItemFrame, sizeof(nItemFrame));
    Write(&nMeterRange, sizeof(nMeterRange));
    Write(&nMagicLevel, sizeof(nMagicLevel));
    Write(&nHealthFrame, sizeof(nHealthFrame));
    Write(&nMagicFrame, sizeof(nMagicFrame));
    Write(&statusx, sizeof(statusx));
    Write(&statusy, sizeof(statusy));
    Write(&nHealthFrames, sizeof(nHealthFrames));
    Write(&airframe, sizeof(airframe));
    Write(&nFirstAnim, sizeof(nFirstAnim));
    Write(&nLastAnim, sizeof(nLastAnim));
    Write(&nItemAltSeq, sizeof(nItemAltSeq));
    Write(&airpages, sizeof(airpages));
    Write(&ammodelay, sizeof(ammodelay));
    Write(&nCounterBullet, sizeof(nCounterBullet));

    Write(StatusAnim, sizeof(StatusAnim));
    Write(StatusAnimsFree, sizeof(StatusAnimsFree));
    Write(StatusAnimFlags, sizeof(StatusAnimFlags));
}

static StatusLoadSave* myLoadSave;

void StatusLoadSaveConstruct()
{
    myLoadSave = new StatusLoadSave();
}

// ---------------------------------------------------------------------------
// NNBuild: the player list held on Show_Scoreboard (Backslash by default), the
// Exhumed form of Duke's G_ShowScores. It only reads the game: drawing it
// changes nothing that the players' computers keep in step.
// ---------------------------------------------------------------------------

// The game's small font (that of myprintext), drawn over the whole screen.
// The game's font (that of myprintext) at three quarters of its size, drawn
// over the whole screen.
static void ScoreText(int x, int y, const char *str, int shade, int maxchars = 64)
{
    int x16 = x << 16;
    for (int n = 0; *str && n < maxchars; str++, n++)
    {
        int const c = Btoupper((unsigned char)*str);
        if (c < 32 || c >= 128)
            continue;
        int const nTile = seq_GetSeqPicnum(kSeqFont2, 0, c - 32);
        rotatesprite(x16, y << 16, 49152, 0, nTile, shade, kPalNormal, 2 | 8 | 16, 0, 0, xdim - 1, ydim - 1);
        x16 += (tilesiz[nTile].x + 1) * 49152;
    }
}

void DrawScoreboard(void)
{
    // (Not nNetPlayerCount: the players still in the match. With the others
    // gone it was 0, and the list of who left was not drawn.)
    if (nTotalPlayers < 2)
        return;

    // Those in the match, then those who left (glue/nnbscore.h).
    int rows[kMaxPlayers], playing;
    int const nrows = NNB_ScoreOrder(
        min<int>(nTotalPlayers, kMaxPlayers), [](int i) { return ExNet_ScorePlayerState(i) != EXNET_SCORE_NONE; },
        [](int i) { return ExNet_ScorePlayerState(i) != EXNET_SCORE_LEFT; }, rows, &playing);

    int const x0 = 32;
    int const xName = x0 + 18;     // a colour mark, then the name
    int const xScore = x0 + 98;
    int const xHealth = x0 + 144;
    int const xPing = x0 + 198;
    int y = 44;
    int const nRowH = 9;
    int const shadeHead = 12, shadeRow = 0;
    int const leftGap = nrows > playing ? 13 : 0;

    NNB_ScoreBackdrop(kTile3571, x0 - 6, y - 4, xPing + 36, y + 12 + nRowH * nrows + leftGap);

    // (the font has no "#": the numbers have no heading)
    ScoreText(xName, y, "NAME", shadeHead);
    ScoreText(xScore, y, "SCORE", shadeHead);
    ScoreText(xHealth, y, "HEALTH", shadeHead);
    ScoreText(xPing, y, "PING", shadeHead);
    y += 12;

    char buf[32];
    for (int r = 0; r < nrows; r++, y += nRowH)
    {
        int const i = rows[r];
        if (r == playing)
        {
            NNB_ScoreRule(x0 - 4, xPing + 34, y);
            ScoreText(x0, y + 3, NNB_SCORE_LEFT_TITLE, shadeHead);
            y += leftGap;
        }
        int const state = ExNet_ScorePlayerState(i);

        sprintf(buf, "%d", r + 1);
        ScoreText(x0, y, buf, shadeRow);

        // The player's colour: the tile it is taken from (InitPlayerStats),
        // made small.
        int const nTile = kTile3571 + i;
        if (tilesiz[nTile].x > 0 && tilesiz[nTile].y > 0)
            rotatesprite((xName - 11) << 16, y << 16, divscale16(7, max<int>(tilesiz[nTile].x, tilesiz[nTile].y)), 0,
                         nTile, 0, kPalNormal, 2 | 8 | 16, 0, 0, xdim - 1, ydim - 1);

        ScoreText(xName, y, playerNames[i], shadeRow, 10);

        sprintf(buf, "%d", nPlayerScore[i]);
        ScoreText(xScore, y, buf, shadeRow);

        if (state != EXNET_SCORE_LEFT)
            sprintf(buf, "%d", max(0, (int)PlayerList[i].nHealth) * 100 / kMaxHealth);  // 100 is full
        else
            strcpy(buf, "-");
        ScoreText(xHealth, y, buf, shadeRow);

        if (state == EXNET_SCORE_HOST)
            ScoreText(xPing, y, "HOST", shadeHead);
        else if (state == EXNET_SCORE_LEFT)
            ScoreText(xPing, y, "LEFT", shadeRow);
        else
        {
            int const ping = ExNet_ScorePing(i);
            if (ping < 0)
                strcpy(buf, "...");
            else
                sprintf(buf, "%d", ping);
            ScoreText(xPing, y, buf, shadeRow);
        }
    }
}
