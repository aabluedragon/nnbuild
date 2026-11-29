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
#include "build.h"
#include "baselayer.h"
#include "mmulti.h"

#include "keys.h"
#include "game.h"
#include "grpscan.h"
#include "config.h"
#include "tags.h"
#include "names2.h"
#include "network.h"
#include "netshared.h"   // NNBuild: shared masterserver-client + file-transfer glue
#include "nnbscore.h"    // NNBuild: scoreboard ping
#include "pal.h"
#include "demo.h"
#include "latejoin.h"
#include "scripting.h"

#include "weapon.h"
#include "text.h"

#if defined __APPLE__
# include <mach-o/dyld.h>   // _NSGetExecutablePath (server-browser relaunch)
#endif
#if defined __APPLE__ || defined __linux__
# include <unistd.h>        // execv, chdir, readlink
#endif
#include "menus.h"


/*
SYNC BUG NOTES:

    1.  Look at Prediction code first when player movement is involved.  If the
    prediction code changes any variable not in the Player or Players
    Sprite/User structure that effects movement then there will be a Out Of Sync
    problem.

    EXAMPLE:  Prediction player was updating a sop->drive_oangvel making it
    invalid for movement.  Look at DoPlayerBoatTurn for comment.

    2.  Changing movement variables in the draw code.  Because the draw code is
    called at a variable rate this don't work.  This includes using RANDOM_RANGE
    or RANDOM_P2 in the draw code.  This updates the random seed variable and is
    only for movement code.  Use STD_RANDOM_RANGE for draw code.

    3.  Plain old bugs such as using uninitialized local variables.

*/

//#undef MAXSYNCBYTES
//#define MAXSYNCBYTES 16
// The largest packet is a piece of a file or of the match sent to a joining
// player: 1024 bytes and a few of header (netshared.h, latejoin.cpp).  These
// were 576 bytes, which a file piece ran over by 455.
#define NET_PACKBUF_SIZE 2048
static uint8_t tempbuf[NET_PACKBUF_SIZE], packbuf[NET_PACKBUF_SIZE];
int PlayClock;
extern SWBOOL PauseKeySet;

gNET gNet;
extern short PlayerQuitMenuLevel;
extern SWBOOL QuitFlag;

//#define NET_DEBUG_MSGS

#define TIMERUPDATESIZ 32u

//SW_PACKET fsync;

//Local multiplayer variables
// should move this to a local scope of faketimerhandler - do it when able to test
SW_PACKET loc;

//SW_PACKET oloc;

SWBOOL ready2send = 0;

SWBOOL CommEnabled = FALSE;
uint8_t CommPlayers = 0;
unsigned int movefifoplc, movefifosendplc; //, movefifoend[MAX_SW_PLAYERS];
unsigned int MoveThingsCount;

//int myminlag[MAX_SW_PLAYERS];
int mymaxlag, otherminlag;
unsigned int bufferjitter = 1;
extern char sync_first[MAXSYNCBYTES][60];
extern int sync_found;

//
// Tic Duplication - so you can move multiple times per packet
//
typedef struct
{
    int32_t vel;
    int32_t svel;
    fix16_t q16angvel;
    fix16_t q16aimvel;
    fix16_t q16ang;
    fix16_t q16horiz;
    int32_t bits;
} SW_AVERAGE_PACKET;

int MovesPerPacket = 1;
SW_AVERAGE_PACKET AveragePacket;

// GAME.C sync state variables
uint8_t syncstat[MAXSYNCBYTES];
//int syncvalhead[MAX_SW_PLAYERS];
int syncvaltail, syncvaltottail;
void GetSyncInfoFromPacket(uint8_t *packbuf, int packbufleng, int *j, int otherconnectindex);
void AddSyncInfoToPacket(int *j);

// when you set totalclock to 0 also set this one
int ototalclock;
int smoothratio;
int save_totalclock;

// must start out as 0

SWBOOL GamePaused = FALSE;
SWBOOL NetBroadcastMode = TRUE;
SWBOOL NetModeOverride = FALSE;


void netsendpacket(int ind, uint8_t* buf, int len)
{
    uint8_t bbuf[sizeof(packbuf) + sizeof(PACKET_PROXY)];
    PACKET_PROXYp prx = (PACKET_PROXYp)bbuf;

    // send via master if in M/S mode and we are not the master, and the recipient is not the master and not ourselves
    if (!NetBroadcastMode && myconnectindex != connecthead && ind != myconnectindex && ind != connecthead)
    {
        if ((unsigned)len > sizeof(packbuf))
        {
            LOG_F(WARNING, "netsendpacket(): packet length > %d!", (int)sizeof(packbuf));
            len = sizeof(packbuf);
        }

#ifdef NET_DEBUG_MSGS
        buildprintf("netsendpacket() sends proxy to %d\nPlayerIndex=%d Contents:",connecthead,ind);
        for (int i=0; i<len; i++)
            buildprintf(" %02x", buf[i]);
        buildputs("\n");
#endif

        prx->PacketType = PACKET_TYPE_PROXY;
        prx->PlayerIndex = (uint8_t)ind;
        memcpy(&prx[1], buf, len);  // &prx[1] == (char*)prx + sizeof(PACKET_PROXY)
        len += sizeof(PACKET_PROXY);

        sendpacket(connecthead, bbuf, len);
        return;
    }

    sendpacket(ind, buf, len);

#ifdef NET_DEBUG_MSGS
    buildprintf("netsendpacket() sends normal to %d\nContents:",ind);
    for (int i=0; i<len; i++)
        buildprintf(" %02x", buf[i]);
    buildputs("\n");
#endif
}

void netbroadcastpacket(uint8_t* buf, int len)
{
    int i;
    uint8_t bbuf[sizeof(packbuf) + sizeof(PACKET_PROXY)];
    PACKET_PROXYp prx = (PACKET_PROXYp)bbuf;

    // broadcast via master if in M/S mode and we are not the master
    if (!NetBroadcastMode && myconnectindex != connecthead)
    {
        if ((unsigned)len > sizeof(packbuf))
        {
            LOG_F(WARNING, "netbroadcastpacket(): packet length > %d!", (int)sizeof(packbuf));
            len = sizeof(packbuf);
        }

#ifdef NET_DEBUG_MSGS
        buildprintf("netbroadcastpacket() sends proxy to %d\nPlayerIndex=255 Contents:",connecthead);
        for (i=0; i<len; i++)
            buildprintf(" %02x", buf[i]);
        buildputs("\n");
#endif

        prx->PacketType = PACKET_TYPE_PROXY;
        prx->PlayerIndex = (uint8_t)(-1);
        memcpy(&prx[1], buf, len);
        len += sizeof(PACKET_PROXY);

        sendpacket(connecthead, bbuf, len);
        return;
    }

    for (i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (i == myconnectindex) continue;
        sendpacket(i, buf, len);
#ifdef NET_DEBUG_MSGS
        buildprintf("netsendpacket() sends normal to %d\n",i);
#endif
    }
#ifdef NET_DEBUG_MSGS
    buildputs("Contents:");
    for (i=0; i<len; i++)
        buildprintf(" %02x", buf[i]);
    buildputs("\n");
#endif
}

int netgetpacket(int *ind, uint8_t* buf)
{
    int i;
    int len;
    PACKET_PROXYp prx;

    // (buf is packbuf: never take more than it holds.)
    len = mmulti_getpacket_sized(ind, buf, NET_PACKBUF_SIZE);
    if ((unsigned)len < sizeof(PACKET_PROXY) || buf[0] != PACKET_TYPE_PROXY)
    {
#ifdef NET_DEBUG_MSGS
        if (len > 0)
        {
            buildprintf("netgetpacket() gets normal from %d\nContents:",*ind);
            for (i=0; i<len; i++)
                buildprintf(" %02x", buf[i]);
            buildputs("\n");
        }
#endif
        return len;
    }

    prx = (PACKET_PROXYp)buf;

#ifdef NET_DEBUG_MSGS
    buildprintf("netgetpacket() got proxy from %d\nPlayerIndex=%d Contents:",*ind,prx->PlayerIndex);
    for (i=0; i<len-(int)sizeof(PACKET_PROXY); i++)
        buildprintf(" %02x", *(((char *)&prx[1])+i));
    buildputs("\n");
#endif

    if (myconnectindex == connecthead)
    {
        // I am the master

        if (prx->PlayerIndex == (uint8_t)(-1))
        {
            // broadcast

            // Rewrite the player index to be the sender's connection number
            prx->PlayerIndex = (uint8_t)*ind;

            // Transmit to all the other players except ourselves and the sender
            for (i = connecthead; i >= 0; i = connectpoint2[i])
            {
                if (i == myconnectindex || i == *ind) continue;
#ifdef NET_DEBUG_MSGS
                buildprintf("netgetpacket(): distributing to %d\n", i);
#endif
                sendpacket(i, buf, len);
            }

            // Return the packet payload to the caller
            len -= sizeof(PACKET_PROXY);
            memmove(buf, &prx[1], len);
            return len;
        }
        else
        {
            // proxy send to a specific player

            i = prx->PlayerIndex;

            // Rewrite the player index to be the sender's connection number
            prx->PlayerIndex = (uint8_t)*ind;

            // Transmit to the intended recipient
            if (i == myconnectindex)
            {
                len -= sizeof(PACKET_PROXY);
                memmove(buf, &prx[1], len);
                return len;
            }

#ifdef NET_DEBUG_MSGS
            buildprintf("netgetpacket(): forwarding to %d\n", i);
#endif
            sendpacket(i, buf, len);
            return 0;   // nothing for us to do
        }
    }
    else if (*ind == connecthead)
    {
        // I am a slave, and the proxy message came from the master
        *ind = prx->PlayerIndex;
        len -= sizeof(PACKET_PROXY);
        memmove(buf, &prx[1], len);
        return len;
    }
    else
    {
        LOG_F(ERROR, "netgetpacket(): Got a proxy message from %d instead of %d", *ind, connecthead);
    }
    return 0;
}


int EncodeBits(SW_PACKET *pak, SW_PACKET *old_pak, uint8_t* buf)
{
    uint8_t* base_ptr = buf;
    unsigned i;

    // skipping the bits field sync test fake byte (Ed. Ken)
    *buf = 0;
    buf++;

    // TODO: Properly copy the values in a cross-platform manner
    if (pak->vel != old_pak->vel)
    {
        *((short *)buf) = pak->vel;
        buf += sizeof(pak->vel);
        SET(*base_ptr, BIT(0));
    }

    if (pak->svel != old_pak->svel)
    {
        *((short *)buf) = pak->svel;
        buf += sizeof(pak->svel);
        SET(*base_ptr, BIT(1));
    }

    if ((pak->q16angvel != old_pak->q16angvel) || (pak->q16ang != old_pak->q16ang))
    {
        *((fix16_t *)buf) = pak->q16angvel;
        buf += sizeof(pak->q16angvel);
        *((fix16_t *)buf) = pak->q16ang;
        buf += sizeof(pak->q16ang);
        SET(*base_ptr, BIT(2));
    }

    if ((pak->q16aimvel != old_pak->q16aimvel) || (pak->q16horiz != old_pak->q16horiz))
    {
        *((fix16_t *)buf) = pak->q16aimvel;
        buf += sizeof(pak->q16aimvel);
        *((fix16_t *)buf) = pak->q16horiz;
        buf += sizeof(pak->q16horiz);
        SET(*base_ptr, BIT(3));
    }

    //won't work if > 4 bytes
    for (i = 0; i < sizeof(pak->bits); i++)
    {
        if (TEST(pak->bits ^ old_pak->bits, 0xff<<(i<<3)))
        {
            *buf = (pak->bits>>(i<<3));
            buf++;
            SET(*base_ptr, BIT(i+4));
        }
    }

    return buf - base_ptr;
}

int DecodeBits(SW_PACKET *pak, SW_PACKET *old_pak, uint8_t* buf)
{
    uint8_t* base_ptr = buf;
    unsigned i;

    // skipping the bits field sync test fake byte (Ed. Ken)
    buf++;

    *pak = *old_pak;

    // TODO: Properly copy the values in a cross-platform manner
    if (TEST(*base_ptr, BIT(0)))
    {
        pak->vel = *(short *)buf;
        buf += sizeof(pak->vel);
    }

    if (TEST(*base_ptr, BIT(1)))
    {
        pak->svel = *(short *)buf;
        buf += sizeof(pak->svel);
    }

    if (TEST(*base_ptr, BIT(2)))
    {
        pak->q16angvel = *(fix16_t *)buf;
        buf += sizeof(pak->q16angvel);
        pak->q16ang = *(fix16_t *)buf;
        buf += sizeof(pak->q16ang);
    }

    if (TEST(*base_ptr, BIT(3)))
    {
        pak->q16aimvel = *(fix16_t *)buf;
        buf += sizeof(pak->q16aimvel);
        pak->q16horiz = *(fix16_t *)buf;
        buf += sizeof(pak->q16horiz);
    }

    //won't work if > 4 bytes
    for (i = 0; i < sizeof(pak->bits); i++)
    {
        if (TEST(*base_ptr, BIT(i+4)))
        {
            RESET(pak->bits, 0xff<<(i<<3));
            SET(pak->bits, ((int)(*buf))<<(i<<3));
            buf++;
        }
    }

    return buf - base_ptr;
}

void
PauseGame(void)
{
    if (PauseKeySet)
        return;

    if (DemoPlaying || DemoRecording)
        return;

    if (GamePaused)
        return;

    if (numplayers < 2)
        GamePaused = TRUE;
}

void
ResumeGame(void)
{
    if (PauseKeySet)
        return;

    if (DemoPlaying || DemoRecording)
        return;

    if (numplayers < 2)
        GamePaused = FALSE;
}

void
PauseAction(void)
{
    ready2send = 0;
    save_totalclock = (int32_t) totalclock;
}

void
ResumeAction(void)
{
    ready2send = 1;
    totalclock = save_totalclock;
}

void
SW_SendMessage(short pnum, const char *text)
{
    if (!CommEnabled)
        return;

    tempbuf[0] = PACKET_TYPE_MESSAGE;
    strcpy((char *)&tempbuf[1], text);
    netsendpacket(pnum, tempbuf, strlen(text) + 2);
}


void
InitNetPlayerOptions(void)
{
//    short pnum;
    PLAYERp pp = Player + myconnectindex;
    PACKET_OPTIONS p;

    // if you don't have a name :(
    if (!CommPlayerName[0])
        sprintf(CommPlayerName, "PLAYER %d", myconnectindex + 1);

    Bstrupr(CommPlayerName);
    strcpy(pp->PlayerName, CommPlayerName);

    // myconnectindex palette
    pp->TeamColor = gs.NetColor;
    pp->SpriteP->pal = PALETTE_PLAYER0 + pp->TeamColor;
    User[pp->SpriteP - sprite]->spal = pp->SpriteP->pal;

    if (CommEnabled)
    {
        p.PacketType = PACKET_TYPE_PLAYER_OPTIONS;
        p.AutoRun = gs.AutoRun;
        p.Color = gs.NetColor;
        strcpy(p.PlayerName, CommPlayerName);

        //TRAVERSE_CONNECT(pnum)
        {
            //if (pnum != myconnectindex)
            {
                //netsendpacket(pnum, (char *)(&p), sizeof(p));
                netbroadcastpacket((uint8_t*)(&p), sizeof(p));
            }
        }
    }
}

void
SendMulitNameChange(char *new_name)
{
//    short pnum;
    PLAYERp pp = Player + myconnectindex;
    PACKET_NAME_CHANGE p;

    if (!CommEnabled)
        return;

    Bstrupr(new_name);
    strcpy(pp->PlayerName, new_name);
    strcpy(CommPlayerName, new_name);
    SetRedrawScreen(pp);

    //TRAVERSE_CONNECT(pnum)
    {
        //if (pnum != myconnectindex)
        {
            p.PacketType = PACKET_TYPE_NAME_CHANGE;
            strcpy(p.PlayerName, pp->PlayerName);
            //netsendpacket(pnum, (char *)(&p), sizeof(p));
            netbroadcastpacket((uint8_t*)(&p), sizeof(p));
        }
    }
}

void
SendVersion(int version)
{
//    short pnum;
    PLAYERp pp = Player + myconnectindex;
    PACKET_VERSION p;

    if (!CommEnabled)
        return;

    pp->PlayerVersion = version;

    //TRAVERSE_CONNECT(pnum)
    {
        //if (pnum != myconnectindex)
        {
            p.PacketType = PACKET_TYPE_VERSION;
            p.Version = version;
            //netsendpacket(pnum, (char *)(&p), sizeof(p));
            netbroadcastpacket((uint8_t*)(&p), sizeof(p));
        }
    }
}

void
CheckVersion(int GameVersion)
{
    short pnum;
#define VERSION_MSG "You cannot play with different versions!"

    if (!CommEnabled)
        return;

    TRAVERSE_CONNECT(pnum)
    {
        if (pnum != myconnectindex)
        {
            if (GameVersion != Player[pnum].PlayerVersion)
            {
                LOG_F(ERROR, "CheckVersion(): player %d has version %d, expecting %d",
                             pnum, Player[pnum].PlayerVersion, GameVersion);

                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);

                if (!Player[pnum].PlayerVersion)
                {
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                }
            }
        }
    }
}

void
Connect(void)
{
    if (CommEnabled)
    {
#if 0
        int x1, x2, y1, y2;
        int screensize = xdim;
        extern short BorderTest[];

        // put up a tile
        x1 = (xdim >> 1) - (screensize >> 1);
        x2 = x1 + screensize - 1;
        y1 = ((ydim) >> 1) - (((screensize * (ydim)) / xdim) >> 1);
        y2 = y1 + ((screensize * (ydim)) / xdim) - 1;
        rotatespritetile(BorderTest[gs.BorderTile], 0, x1, y1, x2, y2, 0);
        nextpage();
#endif

        screenpeek = myconnectindex;
    }

    //InitTimingVars();                   // resettiming();
}

SWBOOL (*wfe_ExitCallback)(void);

void
waitforeverybody(void)
{
    int i, size = 1;

    if (!CommEnabled)
        return;

    // A player entering a match that is already running takes no part in the
    // others' barriers until the host has put it into the match.
    if (SW_NetIsLateJoiner())
        return;

    LOG_F(INFO, "waitforeverybody() #%d", Player[myconnectindex].playerreadyflag + 1);
    uint32_t const waitStart = timerGetTicks();

    //tenDbLprintf(gTenLog, 3, "in w4e");
    //tenDbFlushLog(gTenLog);
    tempbuf[0] = PACKET_TYPE_PLAYER_READY;
#ifdef DEBUG
    tempbuf[1] = Player[myconnectindex].playerreadyflag + 1;
    size++;
#endif
    // if we're a peer or slave, not a master
    if (!NetBroadcastMode && myconnectindex != connecthead)
        netsendpacket(connecthead, tempbuf, size);
    else if (NetBroadcastMode)
        netbroadcastpacket(tempbuf, size);

#if 0
    for (i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (i != myconnectindex)
        {
            DSPRINTF(ds,"Ready packet sent to %d", i);
            DebugWriteString(ds);
        }
    }
#endif

    //KEY_PRESSED(KEYSC_ESC) = FALSE;
    Player[myconnectindex].playerreadyflag++;

    while (TRUE)
    {
        if (PlayerQuitMenuLevel >= 0)
        {
            //DSPRINTF(ds,"%d, Player Quit Menu Level %d", myconnectindex, PlayerQuitMenuLevel);
            //DebugWriteString(ds);

            MenuCommPlayerQuit(PlayerQuitMenuLevel);
            PlayerQuitMenuLevel = -1;
        }

        handleevents();
        getpackets();

        // The host said, while this player stood here, that its match is
        // already running (see latejoin.cpp).
        if (SW_NetIsLateJoiner())
        {
            Player[myconnectindex].playerreadyflag--;
            return;
        }

        if (quitevent || (wfe_ExitCallback && wfe_ExitCallback()))
        {
            // allow exit
            //if (KEY_PRESSED(KEYSC_ESC))
            {
//                short pnum;
                //TRAVERSE_CONNECT(pnum)
                {
                    //if (pnum != myconnectindex)
                    {
                        tempbuf[0] = PACKET_TYPE_MENU_LEVEL_QUIT;
                        //netsendpacket(pnum, tempbuf, 1);
                        netbroadcastpacket(tempbuf, 1);
                    }
                }

                TerminateGame();
                exit(0);
            }
        }

#if 0
        for (i = connecthead; i >= 0; i = connectpoint2[i])
        {
            DSPRINTF(ds,"myindex %d, myready %d, Player %d, Ready %d", myconnectindex, Player[myconnectindex].playerreadyflag, i, Player[i].playerreadyflag);
            DebugWriteString(ds);
        }
#endif

        for (i = connecthead; i >= 0; i = connectpoint2[i])
        {
            // A match that takes players as it runs must not stand still for
            // one who has gone: the host stops waiting for it here, and takes
            // it out of the match at the next game tick.
            if (i != myconnectindex && Player[i].playerreadyflag < Player[myconnectindex].playerreadyflag
                && SW_NetBarrierGiveUp(i, waitStart))
                Player[i].playerreadyflag = Player[myconnectindex].playerreadyflag;

            if (Player[i].playerreadyflag < Player[myconnectindex].playerreadyflag)
                break;
            if ((!NetBroadcastMode) && (myconnectindex != connecthead)) { i = -1; break; } //slaves in M/S mode only wait for master
        }

        if (i < 0)
        {
            // master sends ready packet once it hears from all slaves
            if (!NetBroadcastMode && myconnectindex == connecthead)
                netbroadcastpacket(tempbuf, size);
            return;
        }

        // (A player whose host has gone: see SW_NetBarrierGiveUp.)
        if (QuitFlag && SW_NetLateJoinEnabled() && myconnectindex != connecthead)
            return;
    }
}


SWBOOL MyCommPlayerQuit(void)
{
    PLAYERp pp;
    short i;
    short prev_player = 0;
    short found = FALSE;
    short quit_player_index = 0;

    TRAVERSE_CONNECT(i)
    {
        if (TEST_SYNC_KEY(Player + i, SK_QUIT_GAME))
        {
            if (!NetBroadcastMode && i == connecthead)
            {
                // If it's the master, it should first send quit message to the slaves.
                // Each slave should automatically quit after receiving the message.
                if (i == myconnectindex)
                    continue;
                QuitFlag = TRUE;
                ready2send = 0;
                return TRUE;
            }

            found = TRUE;

            quit_player_index = i;

            if (i != myconnectindex)
            {
                sprintf(ds,"%s has quit the game.",Player[i].PlayerName);
                adduserquote(ds);
            }
        }
    }

    if (found)
    {
        TRAVERSE_CONNECT(i)
        {
            pp = Player + i;

            if (i == quit_player_index)
            {
                PLAYERp qpp = Player + quit_player_index;
                // Where the place may be taken again, do not leave a vehicle
                // or a gun turret in the hands of someone who has gone.
                if (SW_NetLateJoinEnabled() && qpp->sop_control && qpp->sop)
                {
                    void DoPlayerStopOperate(PLAYERp pp);
                    DoPlayerStopOperate(qpp);
                }
                SET(qpp->SpriteP->cstat, CSTAT_SPRITE_INVISIBLE);
                RESET(qpp->SpriteP->cstat, CSTAT_SPRITE_BLOCK|CSTAT_SPRITE_BLOCK_HITSCAN|CSTAT_SPRITE_BLOCK_MISSILE);
                InitBloodSpray(qpp->PlayerSprite,TRUE,-2);
                InitBloodSpray(qpp->PlayerSprite,FALSE,-2);
                qpp->SpriteP->ang = NORM_ANGLE(qpp->SpriteP->ang + 1024);
                InitBloodSpray(qpp->PlayerSprite,FALSE,-1);
                InitBloodSpray(qpp->PlayerSprite,TRUE,-1);
            }

            // have to reorder the connect list
            if (!TEST_SYNC_KEY(pp, SK_QUIT_GAME))
            {
                prev_player = i;
                continue;
            }

            // if I get my own messages get out to DOS QUICKLY!!!
            if (i == myconnectindex)
            {
                QuitFlag = TRUE;
                ready2send = 0;
                return TRUE;
            }

            // for COOP mode
            if (screenpeek == i)
            {
                screenpeek = connectpoint2[i];
                if (screenpeek < 0)
                    screenpeek = connecthead;
            }

            DSPRINTF(ds,"MyCommPlayerQuit %d", quit_player_index);
            DebugWriteString(ds);

            if (i == connecthead)
                connecthead = connectpoint2[connecthead];
            else
                connectpoint2[prev_player] = connectpoint2[i];

            // In a match that takes players as it runs, numplayers is the
            // number of places, taken or free: the place stays, for this
            // player to come back to or for another.
            if (!SW_NetLateJoinEnabled())
                numplayers--;
            CommPlayers--;
            SW_NetPlayerLeft(i);
        }
    }

    return FALSE;
}

SWBOOL MenuCommPlayerQuit(short quit_player)
{
    short i;
    short prev_player = 0;
    short pnum;

    // tell everyone else you left the game
    TRAVERSE_CONNECT(pnum)
    {
        if (pnum != quit_player)
        {
            sprintf(ds,"%s has quit the game.",Player[myconnectindex].PlayerName);
            SW_SendMessage(pnum, ds);
        }
    }

    TRAVERSE_CONNECT(i)
    {
        // have to reorder the connect list
        if (i != quit_player)
        {
            prev_player = i;
            continue;
        }

        // for COOP mode
        if (screenpeek == i)
        {
            screenpeek = connectpoint2[i];
            if (screenpeek < 0)
                screenpeek = connecthead;
        }

        DSPRINTF(ds,"MenuPlayerQuit %d", quit_player);
        DebugWriteString(ds);

        if (i == connecthead)
            connecthead = connectpoint2[connecthead];
        else
            connectpoint2[prev_player] = connectpoint2[i];

        if (!SW_NetLateJoinEnabled())
            numplayers--;
        CommPlayers--;
        SW_NetPlayerLeft(i);
    }

    return FALSE;
}

void ErrorCorrectionQuit(void)
{
    int oldtotalclock;
    short j;

    if (CommPlayers > 1)
    {
        for (j = 0; j < MAX_SW_PLAYERS; j++)
        {
            oldtotalclock = (int32_t) totalclock;
            while (totalclock < oldtotalclock + synctics)
            {
                handleevents();
                getpackets();
            }

            tempbuf[0] = PACKET_TYPE_NULL_PACKET;
            netbroadcastpacket(tempbuf, 1);
        }
    }
}

void
InitNetVars(void)
{
    short pnum;
    PLAYERp pp;

    memset(&loc, 0, sizeof(loc));

    TRAVERSE_CONNECT(pnum)
    {
        pp = Player + pnum;
        pp->movefifoend = 0;
        Player[pnum].syncvalhead = 0;
        memset(pp->inputfifo,0,sizeof(pp->inputfifo));
    }
    movefifoplc = 0;
    movefifosendplc = 0;
    syncvaltail = 0;
    syncvaltottail = 0;
    predictmovefifoplc = 0;

    memset(&syncstat, 0, sizeof(syncstat));
    syncstate = 0;
    memset(sync_first, 0, sizeof(sync_first));
    sync_found = FALSE;

    TRAVERSE_CONNECT(pnum)
    {
        Player[pnum].myminlag = 0;
    }

    otherminlag = mymaxlag = 0;

    memset(&AveragePacket, 0, sizeof(AveragePacket));
    Net_StreamReset();
    SW_NetInputEpochStarted();
}

// ---------------------------------------------------------------------------
// Whose input a host's packet holds (master/slave mode).
//
// A host's packet for a tick holds the input of every player, one after the
// other, with nothing to say whose is whose: both ends have to know the list.
// That list was the list of players in the game, which changes when a tick
// with a "quit" in it is run -- at a different moment on every computer.  A
// player who got the packet for the tick after a quit before running the quit
// tick itself read it with the old list, one input too many, and the rest of
// the packet as nonsense.  It took three players and two packets arriving
// together, so it was rare.
//
// The list is now kept apart from the game's: s_stream holds the players
// whose input is in the next packet.  A player leaves it when the packet with
// its "quit" is written (host) or read (the others), which is the same point
// in the stream of packets for everybody, whatever tick each one is running.
// ---------------------------------------------------------------------------
static uint32_t s_stream;

void Net_StreamReset(void)
{
    short pnum;
    s_stream = 0;
    TRAVERSE_CONNECT(pnum)
        s_stream |= 1u << pnum;
}

int Net_InStream(int pnum)
{
    return (s_stream >> pnum) & 1;
}

#define TRAVERSE_STREAM(i) for (i = 0; i < MAX_SW_PLAYERS_REG; i++) if (Net_InStream(i))

// Host: write and send the packet of every tick for which all the input is
// here.  The first part of this was the end of UpdateInputs().
void Net_MasterSendInputs(void)
{
    int i, j;
    PLAYERp pp;

    if (!CommEnabled || NetBroadcastMode || myconnectindex != connecthead)
        return;

    while (1)
    {
        TRAVERSE_STREAM(i)
        {
            // A player the host has given up on (latejoin.cpp) gets a "quit"
            // written for it, in place of the input that does not come.
            // (Never for a tick this computer has run already: it ran it
            // with the input that was there.)
            if (i != myconnectindex && SW_NetSlotDead(i) && movefifosendplc >= movefifoplc)
            {
                for (j = 0; j < MovesPerPacket; j++)
                {
                    SW_PACKET *const in = &Player[i].inputfifo[(movefifosendplc + j) & (MOVEFIFOSIZ - 1)];
                    if (Player[i].movefifoend <= movefifosendplc + j)
                        memset(in, 0, sizeof(*in));
                    SET(in->bits, BIT(SK_QUIT_GAME));
                }
                if (Player[i].movefifoend < movefifosendplc + MovesPerPacket)
                    Player[i].movefifoend = movefifosendplc + MovesPerPacket;
            }

            if (/* (!playerquitflag[i]) && */ (Player[i].movefifoend <= movefifosendplc))
                return;
        }

        packbuf[0] = PACKET_TYPE_MASTER_TO_SLAVE;
        j = 1;

        // Fix timers and buffer/jitter value
        if ((movefifosendplc & (TIMERUPDATESIZ - 1)) == 0)
        {
            TRAVERSE_STREAM(i)
            {
                if (i == connecthead) continue;
                /* if (!playerquitflag[i]) */
                packbuf[j++] = min(max(Player[i].myminlag, -128), 127);
            }

            for (i = connecthead; i >= 0; i = connectpoint2[i])
                Player[i].myminlag = 0x7fffffff;
        }

        TRAVERSE_STREAM(i)
        {
            /* if (playerquitflag[i]) continue; */
            pp = Player + i;

#if !BIT_CODEC
            memcpy(&packbuf[j], &pp->inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
            j += sizeof(SW_PACKET);
#else
            j += EncodeBits(&pp->inputfifo[(movefifosendplc) & (MOVEFIFOSIZ - 1)],
                            &pp->inputfifo[(movefifosendplc - 1) & (MOVEFIFOSIZ - 1)],
                            &packbuf[j]);
#endif
            //pp->movefifoend++;
        }

#if SYNC_TEST
        AddSyncInfoToPacket(&j);
#endif

        TRAVERSE_STREAM(i)
        /* if (!playerquitflag[i])*/
        {
            if (i == connecthead) continue;
            netsendpacket(i, packbuf, j);
            /*
            pp = Player + i;
            if (TEST(pp->inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)].bits,QUITBIT)
               playerquitflag[i] = 1;
            */
        }
        // Master player should quit only after notifying all peers
        if (TEST(Player[myconnectindex].inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
            QuitFlag = TRUE;

        // Whoever quits in this tick is not in the packets after it.
        TRAVERSE_STREAM(i)
        {
            if (i != connecthead && TEST(Player[i].inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
                s_stream &= ~(1u << i);
        }

        movefifosendplc += MovesPerPacket;
    }
}

void
InitTimingVars(void)
{
    PlayClock = 0;

    // resettiming();
    totalsynctics = 0;
    totalclock = 0;
    ototalclock = 0;
    randomseed = 17L;

    MoveSkip8 = 2;
    MoveSkip2 = 0;
    MoveSkip4 = 1;                      // start slightly offset so these
    // don't move the same
    // as the Skip2's
    MoveThingsCount = 0;

    // CTW REMOVED
    //if (gTenActivated)
    //	tenResetClock();
    // CTW REMOVED END

}


void
AddSyncInfoToPacket(int *j)
{
    int sb;
    int count = 0;

    // sync testing
    while (Player[myconnectindex].syncvalhead != syncvaltail && count++ < 4)
    {
        for (sb = 0; sb < NumSyncBytes; sb++)
            packbuf[(*j)++] = Player[myconnectindex].syncval[syncvaltail & (SYNCFIFOSIZ - 1)][sb];

        syncvaltail++;
    }
}

// Renamed: the canonical faketimerhandler is a dispatcher in gameselect.cpp.
void SW_faketimerhandler(void) { ; }

void
UpdateInputs(void)
{
    int i, j;
    PLAYERp pp;
    void getinput(SW_PACKET *, SWBOOL);
    extern SWBOOL BotMode;

    ototalclock += synctics;

    getpackets();

    // The host has stopped the match to take a player in (latejoin.cpp): the
    // input already sent is the last of this stretch.  This has to be asked
    // here, after getpackets(), which is where the host's word arrives.
    if (SW_NetFrozen())
        return;

// TENSW: this way we are guaranteed that the most advanced player is no more
// than 200 frames ahead of the most laggy. We're more healthy if the queue
// doesn't overflow, that's for sure.
    if (Player[myconnectindex].movefifoend - movefifoplc >= 100)
        return;

    getinput(&loc, FALSE);

    AveragePacket.vel += loc.vel;
    AveragePacket.svel += loc.svel;
    AveragePacket.q16angvel += loc.q16angvel;
    AveragePacket.q16aimvel += loc.q16aimvel;
    AveragePacket.q16ang = Player[myconnectindex].camq16ang;
    AveragePacket.q16horiz = Player[myconnectindex].camq16horiz;
    SET(AveragePacket.bits, loc.bits);

    Bmemset(&loc, 0, sizeof(loc));

    pp = Player + myconnectindex;

    if (pp->movefifoend & (MovesPerPacket-1))
    {
        memcpy(&pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
               &pp->inputfifo[(pp->movefifoend-1) & (MOVEFIFOSIZ - 1)],
               sizeof(SW_PACKET));

        pp->movefifoend++;
        return;
    }

    loc.vel = AveragePacket.vel / MovesPerPacket;
    loc.svel = AveragePacket.svel / MovesPerPacket;
    loc.q16angvel = fix16_div(AveragePacket.q16angvel, fix16_from_int(MovesPerPacket));
    loc.q16aimvel = fix16_div(AveragePacket.q16aimvel, fix16_from_int(MovesPerPacket));
    loc.q16ang = AveragePacket.q16ang;
    loc.q16horiz = AveragePacket.q16horiz;
    loc.bits = AveragePacket.bits;

    memset(&AveragePacket, 0, sizeof(AveragePacket));

    pp->inputfifo[Player[myconnectindex].movefifoend & (MOVEFIFOSIZ - 1)] = loc;
    pp->movefifoend++;
    Bmemset(&loc, 0, sizeof(loc));

#if 0
//  AI Bot stuff
    if (numplayers > 1)
    {
        if (gNet.MultiGameType == MULTI_GAME_AI_BOTS)
        {
            for (i=connecthead; i>=0; i=connectpoint2[i])
            {
                if (i != myconnectindex)
                {
                    if (BotMode && Player[i].IsAI == 1) // Skip it if this player is not computer controlled!
                    {
                        computergetinput(i,&Player[i].inputfifo[Player[i].movefifoend&(MOVEFIFOSIZ-1)]);
                        Player[i].movefifoend++;
                    }
                }
            }
        }
    }
// AI Bot stuff
#endif

    if (!CommEnabled)
    {
        TRAVERSE_CONNECT(i)
        {
            if (i != myconnectindex)
            {
                if (BotMode && Player[i].IsAI == 1)
                {
                    computergetinput(i,&Player[i].inputfifo[Player[i].movefifoend&(MOVEFIFOSIZ-1)]);
                }
                else
                    memset(&Player[i].inputfifo[Player[i].movefifoend & (MOVEFIFOSIZ - 1)], 0, sizeof(Player[i].inputfifo[0]));
                Player[i].movefifoend++;
            }
        }
        return;
    }

    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex)
        {
            int k = (Player[myconnectindex].movefifoend - 1) - Player[i].movefifoend;
            Player[i].myminlag = min(Player[i].myminlag, k);
            mymaxlag = max(mymaxlag, k);
        }
    }

    if (((Player[myconnectindex].movefifoend - 1) & (TIMERUPDATESIZ - 1)) == 0)
    {
        i = mymaxlag - bufferjitter;
        mymaxlag = 0;
        if (i > 0)
            bufferjitter += ((2 + i) >> 2);
        else if (i < 0)
            bufferjitter -= ((2 - i) >> 2);
    }

    // If this isn't the master, and the player decided to quit, leave
    // the game after sending the message. Otherwise, before processing
    // local message with SK_QUIT bit, we may wait in MoveLoop for another
    // message with input from one of the peers, only to never get any,
    // as the peer in question already removed this player from its list.
    if ((NetBroadcastMode || (myconnectindex != connecthead)) &&
        TEST(pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
        QuitFlag = TRUE;

    if (NetBroadcastMode)
    {
        packbuf[0] = PACKET_TYPE_BROADCAST;
        j = 1;

        if (((Player[myconnectindex].movefifoend - 1) & (TIMERUPDATESIZ - 1)) == 0 /* CTW REMOVED && !gTenActivated */)
        {
            if (myconnectindex == connecthead)
            {
                for (i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
                    packbuf[j++] = min(max(Player[i].myminlag, -128), 127);
            }
            else
            {
                i = Player[connecthead].myminlag - otherminlag;
                if (labs(i) > 2)
                {
                    ////DSPRINTF(ds,"lag correction: %d,%d,%d",i,Player[connecthead].myminlag,otherminlag);
                    //MONO_PRINT(ds);

                    if (labs(i) > 8)
                    {
                        if (i < 0)
                            i++;
                        i >>= 1;
                    }
                    else
                    {
                        if (i < 0)
                            i = -1;
                        if (i > 0)
                            i = 1;
                    }
                    totalclock -= synctics * i;
                    otherminlag += i;
                }
            }

            for (i = connecthead; i >= 0; i = connectpoint2[i])
                Player[i].myminlag = 0x7fffffff;
        }

        pp = Player + myconnectindex;

#if !BIT_CODEC
        memcpy(&packbuf[j], &pp->inputfifo[(Player[myconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
        j += sizeof(SW_PACKET);
#else
        j += EncodeBits(&pp->inputfifo[(Player[myconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                        &pp->inputfifo[(Player[myconnectindex].movefifoend - 2) & (MOVEFIFOSIZ - 1)],
                        &packbuf[j]);
#endif

#if SYNC_TEST
        AddSyncInfoToPacket(&j);
#endif

        netbroadcastpacket(packbuf, j);

        return;
    } // NetBroadcastMode

    // SLAVE CODE
    if (myconnectindex != connecthead)  // I am the Slave
    {
        if (((Player[myconnectindex].movefifoend - 1) & (TIMERUPDATESIZ - 1)) == 0)
        {
            i = Player[connecthead].myminlag - otherminlag;
            if (labs(i) > 2)
            {
                if (labs(i) > 8)
                {
                    if (i < 0)
                        i++;
                    i >>= 1;
                }
                else
                {
                    if (i < 0)
                        i = -1;
                    if (i > 0)
                        i = 1;
                }
                totalclock -= synctics * i;
                otherminlag += i;
            }

            for (i = connecthead; i >= 0; i = connectpoint2[i])
            {
                Player[i].myminlag = 0x7fffffff;
            }
        }
        packbuf[0] = PACKET_TYPE_SLAVE_TO_MASTER;
        j = 1;

        pp = Player + myconnectindex;
#if !BIT_CODEC
        memcpy(&packbuf[j], &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
        j += sizeof(SW_PACKET);
#else
        j += EncodeBits(&pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                        &pp->inputfifo[(pp->movefifoend - 2) & (MOVEFIFOSIZ - 1)],
                        &packbuf[j]);
#endif

#if SYNC_TEST
        AddSyncInfoToPacket(&j);
#endif

        netsendpacket(connecthead, packbuf, j);
        return;
    }

    // I am MASTER...
    Net_MasterSendInputs();
}

void
checkmasterslaveswitch(void)
{
}

// --- NNBuild masterserver/lobby, ported onto SW's net path ----------------
// The masterserver module (source/nnbuild/src/masterserver.cpp) is only
// linked in the combined `nnbuild` binary, not in the standalone `sw`/voidsw
// build. Declaring its API weak lets this same object file link both ways: in
// the combined binary the symbols bind to Duke's game-agnostic implementation;
// in the standalone SW build they stay null and every call is guarded away.
// The weak Masterserver_* client API is shared in netshared.h.

// Client-side NAT-punch: a joining client asks the masterserver to open a hole
// toward the server it is trying to reach. -punchto sets the server address,
// -masteraddr sets the masterserver. Fired (throttled) from SW's connect cycle.
static char s_swPunchTarget[128] = "";
static char s_swMasterAddr[128]  = "";
void Net_SetPunchTarget(const char *addr) { Bstrncpyz(s_swPunchTarget, addr, sizeof(s_swPunchTarget)); }
void Net_SetMasterAddr(const char *addr)  { Bstrncpyz(s_swMasterAddr,  addr, sizeof(s_swMasterAddr)); }

// Client lobby query: ask a masterserver for its list of advertised servers.
// This is the backend a future in-menu server browser calls; -lobbylist <addr>
// exercises it from the console. nnb_msserver_t + the weak Masterserver_QueryList
// come from netshared.h.

// The lobby keeps the matches of every game. Tell it which one this is, so that
// lists hold Shadow Warrior matches only. The shareware episode cannot play with
// the full game, so it goes by its own name.
static void Net_LobbyIdentify(void)
{
    NNB_SetLobbyGame(SW_SHAREWARE ? "sw-shareware" : "sw");
}

int Net_QueryLobby(const char *masterAddr) { Net_LobbyIdentify(); return NNB_QueryLobby(masterAddr, "SW"); }  // -lobbylist (shared)

// --- in-menu server browser backend -----------------------------------------
int Net_QueryLobbyList(const char *masterAddr, sw_lobby_server *out, int maxout)
{
    if (!Masterserver_QueryList) return -1;
    Net_LobbyIdentify();
    nnb_msserver_t list[16];
    int const cap = maxout < 16 ? maxout : 16;
    int32_t const n = Masterserver_QueryList(masterAddr, list, cap, 1200);
    for (int i = 0; i < n && i < maxout; i++)
    {
        Bstrncpyz(out[i].addr,  list[i].addr,  sizeof(out[i].addr));
        Bstrncpyz(out[i].addr6, list[i].addr6, sizeof(out[i].addr6));
        Bstrncpyz(out[i].name, list[i].name, sizeof(out[i].name));
        Bstrncpyz(out[i].map,  list[i].map,  sizeof(out[i].map));
        out[i].players = list[i].players;
        out[i].maxplayers = list[i].maxplayers;
    }
    return n;
}

int Net_QueryLobbyListBegin(const char *masterAddr)
{
    if (!Masterserver_QueryListBegin || !Masterserver_QueryListPoll) return 0;
    Net_LobbyIdentify();
    Masterserver_QueryListBegin(masterAddr);
    return 1;
}

int Net_QueryLobbyListPoll(sw_lobby_server *out, int maxout, int *count)
{
    nnb_msserver_t list[16];
    int32_t n = 0;
    if (!Masterserver_QueryListPoll(list, maxout < 16 ? maxout : 16, &n))
        return 0;
    for (int i = 0; i < n && i < maxout; i++)
    {
        Bstrncpyz(out[i].addr,  list[i].addr,  sizeof(out[i].addr));
        Bstrncpyz(out[i].addr6, list[i].addr6, sizeof(out[i].addr6));
        Bstrncpyz(out[i].name, list[i].name, sizeof(out[i].name));
        Bstrncpyz(out[i].map,  list[i].map,  sizeof(out[i].map));
        out[i].players = list[i].players;
        out[i].maxplayers = list[i].maxplayers;
    }
    *count = n;
    return 1;
}

const char *Net_GetMasterAddr(void) { return s_swMasterAddr[0] ? s_swMasterAddr : NNB_DEFAULT_MASTERSERVER; }

// Reaching a browser-picked server before joining it (see network.h).
EDUKE32_STATIC_ASSERT(sizeof(sw_join_status) == sizeof(nnb_msjoin_t));

int Net_BrowserJoinBegin(const sw_lobby_server *server)
{
    if (!Masterserver_JoinBegin)
        return 0;
    nnb_msserver_t target;
    Bmemset(&target, 0, sizeof(target));
    Bstrncpyz(target.addr,  server->addr,  sizeof(target.addr));
    Bstrncpyz(target.addr6, server->addr6, sizeof(target.addr6));
    Bstrncpyz(target.name,  server->name,  sizeof(target.name));
    return Masterserver_JoinBegin(&target, Net_GetMasterAddr(), NNB_JOIN_PORT, 1);
}

int Net_BrowserJoinPoll(sw_join_status *status)
{
    return Masterserver_JoinPoll ? Masterserver_JoinPoll(status) : SWJOIN_FAILED;
}

void Net_BrowserJoinCancel(void)
{
    if (Masterserver_JoinCancel) Masterserver_JoinCancel();
}

// The SW mmulti connection is established at startup from -net args, not from the
// menu; the cleanest way to join a browser-picked server is to relaunch into that
// connection. Re-exec ourselves with -game sw -net <server>.
void Net_JoinServerBrowser(const char *serverAddr)
{
#if defined __APPLE__ || defined __linux__
    char exe[BMAX_PATH] = "";
# if defined __APPLE__
    uint32_t sz = sizeof(exe);
    if (_NSGetExecutablePath(exe, &sz) != 0) { LOG_F(ERROR, "browser: can't find exe path"); return; }
# else
    ssize_t const r = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (r <= 0) { LOG_F(ERROR, "browser: can't find exe path"); return; }
    exe[r] = 0;
# endif
    static char sarg[128];  Bstrncpyz(sarg,  serverAddr, sizeof(sarg));
    static char maddr[136]; Bstrncpyz(maddr, Net_GetMasterAddr(), sizeof(maddr));
    // The match uses the port the browser asked the server from, so a path that
    // was opened through a router while asking is still open. -punchto lets the
    // connection ask the lobby for that help again if it needs to.
    static char parg[16];   Bsnprintf(parg, sizeof(parg), "/p%d", NNB_JOIN_PORT);
    char const *args[] = { exe, (char*)"-game", (char*)"sw", (char*)"-nosetup",
                           (char*)"-masteraddr", maddr, (char*)"-punchto", sarg,
                           (char*)"-net", parg, (char*)"/n0", sarg, NULL };
    // The selector chdir'd us into sw/; back out so the relaunch re-selects the game.
    if (chdir("..") != 0) { /* best effort */ }
    LOG_F(INFO, "Server browser: joining %s (relaunching)...", serverAddr);
    execv(exe, (char * const *)args);
    LOG_F(ERROR, "Server browser: relaunch failed (execv)");
#else
    (void)serverAddr;
    LOG_F(WARNING, "Server browser join not supported on this platform");
#endif
}

// -joinlobby <masteraddr>: query the masterserver, pick the first advertised
// server, and hand its address to SW's mmulti connect (with NAT-punch armed).
// This is the discover+join core of a server browser, driven from the command
// line so it is verifiable without menu rendering.
static char s_autoJoinMaster[128] = "";
char s_autoJoinServer[128] = "";  // filled by Net_ResolveAutoJoin; read by InitGame
void Net_SetAutoJoin(const char *masterAddr) { Bstrncpyz(s_autoJoinMaster, masterAddr, sizeof(s_autoJoinMaster)); }

int Net_ResolveAutoJoin(void)
{
    if (!s_autoJoinMaster[0])
        return 0;
    if (!Masterserver_QueryList)
    {
        LOG_F(WARNING, "joinlobby: no masterserver support in this build");
        return 0;
    }
    Net_LobbyIdentify();   // the first listed server has to be a Shadow Warrior one
    nnb_msserver_t list[16];
    int32_t const n = Masterserver_QueryList(s_autoJoinMaster, list, 16, 1500);
    if (n <= 0)
    {
        LOG_F(WARNING, "joinlobby: no servers advertised at %s", s_autoJoinMaster);
        return 0;
    }
    Bstrncpyz(s_autoJoinServer, list[0].addr[0] ? list[0].addr : list[0].addr6, sizeof(s_autoJoinServer));
    Net_SetPunchTarget(s_autoJoinServer);   // arm NAT punch toward the chosen server
    Net_SetMasterAddr(s_autoJoinMaster);
    LOG_F(INFO, "joinlobby: joining \"%s\" at %s (via masterserver %s)",
          list[0].name, s_autoJoinServer, s_autoJoinMaster);
    return 1;
}

void Net_ClientPunchAttempt(void)
{
    if (!Masterserver_MakePunchReq)              // weak-absent in the standalone SW build
        return;
    if (!s_swPunchTarget[0] || !s_swMasterAddr[0])  // only a lobby/manual joiner sets these
        return;
    // By the clock, not by counting calls: the connect cycle that calls this spins
    // as fast as it can, and the lobby ignores an address that sends too much.
    static uint32_t lastAsked = 0;
    uint32_t const now = timerGetTicks();
    if (lastAsked && (now - lastAsked) < 3000)
        return;
    lastAsked = now | 1;

    char msEp[128];
    unsigned char pbuf[160];
    int32_t const plen = Masterserver_MakePunchReq(s_swMasterAddr, s_swPunchTarget,
                                                   msEp, sizeof(msEp), pbuf, sizeof(pbuf));
    if (plen > 0)
    {
        mmulti_sendraw_str(msEp, pbuf, plen);    // request goes out our game socket
        LOG_F(INFO, "SW: requested NAT punch to %s via masterserver %s", s_swPunchTarget, msEp);
    }
}

extern char LevelName[20];

// Enable advertising this server to a masterserver (from -advertise <addr>). Shared.
void Net_SetAdvertise(const char *addr) { NNB_SetAdvertise(addr); }

// Called each net tic from getpackets(): service NAT-punch requests and pulse
// this server's presence (host only). Mirrors Duke's Net_HostAdvertise().

// The level table's titles are already in normal capitals; the skill names
// start with '^', the menu's mark for the letter of a shortcut.
static const char *Net_ListName(const char *name, char *out, size_t size)
{
    size_t n = 0;
    for (; name && *name && n + 1 < size; name++)
        if (*name != '^')
            out[n++] = *name;
    out[n] = 0;
    return out;
}

// What this match says about itself in the lobby's list, besides its name,
// map and player counts (the keys are listed in masterserver.h; Duke's
// Net_SetLobbyInfo sets the same). Set before every report: what changed
// goes out with the next one.
static void Net_SetLobbyInfo(void)
{
    extern short Level, Skill;
    extern char UserMapName[80];
    char text[64];

    // The game data. The group file found by name can be another one than the
    // game loaded (-gamegrp), so its name is used only when it is of the same
    // kind, shareware or full.
    char const *edition = SW_SHAREWARE ? "Shadow Warrior Shareware" : "Shadow Warrior";
    if (g_selectedGrp && g_selectedGrp->type && g_selectedGrp->type->name
        && !(g_selectedGrp->type->gameflags & GAMEFLAG_SHAREWARE) == !SW_SHAREWARE)
        edition = g_selectedGrp->type->name;
    NNB_SetInfo("edition", edition);

    // The map: one of the game's own levels, with its title, or a map file.
    bool const userMap = UserMapName[0] != 0;
    NNB_SetInfo("maptype", userMap ? "user" : "level");
    char const *title = NULL;
    if (!userMap && Level >= 0 && Level < MAX_LEVELS_CROSSPLAY + 2)
        title = LevelInfo[Level].Description;
    if (title && title[0] == ' ')
        title = NULL;   // the title screen's level has no title
    NNB_SetInfo("maptitle", title ? Net_ListName(title, text, sizeof(text)) : "");

    // The kind of match.
    char const *mode = "";
    switch (gNet.MultiGameType)
    {
    case MULTI_GAME_COMMBAT:
    case MULTI_GAME_COMMBAT_NO_RESPAWN:
        if (gNet.TeamPlay)
            mode = gNet.NoRespawn ? "Team Deathmatch, no respawn" : "Team Deathmatch";
        else
            mode = gNet.NoRespawn ? "Deathmatch, no respawn" : "Deathmatch";
        break;
    case MULTI_GAME_COOPERATIVE: mode = "Cooperative"; break;
    case MULTI_GAME_AI_BOTS:     mode = "Bots"; break;
    }
    NNB_SetInfo("mode", mode);

    // Monsters, and how hard they are. Skill is -1 without monsters, else 0 to
    // 3; the list counts from 1.
    bool const monsters = Skill >= 0 && Skill < (int)ARRAY_SIZE(SkillNames);
    NNB_SetInfo("monsters", monsters ? "1" : "0");
    if (monsters)
    {
        NNB_SetInfoInt("skill", Skill + 1);
        NNB_SetInfo("skillname", Net_ListName(SkillNames[Skill], text, sizeof(text)));
    }
    else
    {
        NNB_SetInfo("skill", "");
        NNB_SetInfo("skillname", "");
    }

    NNB_SetInfo("web", mmulti_webplayersallowed() ? "1" : "0");
}

void Net_HostAdvertise(void)
{
    if (!Masterserver_IsAdvertising)  // weak-absent in the standalone SW build
        return;
    if (myconnectindex != connecthead || !Masterserver_IsAdvertising())
        return;

    static int punchFnRegistered = 0;
    if (!punchFnRegistered && Masterserver_SetPunchFn)
    {
        Masterserver_SetPunchFn(mmulti_punchto_str);  // opens a NAT hole toward waiting clients
        punchFnRegistered = 1;
    }
    if (Masterserver_HostPump)
        Masterserver_HostPump();

    char map[24];
    Bstrncpyz(map, LevelName[0] ? LevelName : "SW", sizeof(map));

    // Who is here now, and how many the match has room for. While the host waits
    // for players, numplayers is the number of slots, so count the ones in use.
    int present = 0;
    for (int i = 0; i < numplayers; i++)
        if (mmulti_slotconnected(i)) present++;

    Net_LobbyIdentify();
    Net_SetLobbyInfo();
    char const *name = Player[connecthead].PlayerName;
    // (with the facts every game reports alike: the program, its version, and
    // whether it is a 32- or 64-bit build, which a newcomer must match)
    NNB_HostAdvertisePulse(1, name && name[0] ? name : "NNBuild SW server",
                           mmulti_getport(), present, numplayers, map);
}

// ===== Mid-game file transfer (ported from Duke oldnet.cpp) ==================
// Host streams the game files a joiner needs (extra GRPs given via -netfile, and
// the current usermap) as two custom packets over mmulti's reliable channel; the
// client dedups by size+CRC, writes any missing file, and mounts group files.
extern char UserMapName[80];
// Chunk size / max files / crc / byte helpers are shared in netshared.h (NNB_*).
static char s_swNetFiles[NNB_MAX_NETFILES][BMAX_PATH];
static int  s_swNetFileCount = 0;
void Net_AddNetFile(const char *path) { if (s_swNetFileCount < NNB_MAX_NETFILES) Bstrncpyz(s_swNetFiles[s_swNetFileCount++], path, BMAX_PATH); }

// NNB_HaveFile (shared dedup check) lives in netshared.h.

// mmulti transport callback for the shared NNB_SendFile. ctx carries the target slot
// (-1 = all connected joiners); SW streams over mmulti's reliable channel.
static void Net_SendCbSW(void *ctx, const void *buf, int len)
{
    int const slot = (int)(intptr_t)ctx;
    for (int i = 0; i < numplayers; i++)
        if (i != myconnectindex && (slot < 0 ? mmulti_slotconnected(i) : (i == slot && mmulti_slotconnected(i))))
            mmulti_sendpacket(i, (unsigned char *)buf, len);
    // A file of more than half a megabyte is more pieces than the transport
    // holds for one player; wait for some to arrive before adding more.
    SW_NetDrainWindow();
}
void Net_SendFile(int slot, const char *name, int fileIndex, int fileTotal)
{
    if (myconnectindex != connecthead) return;
    NNB_SendFile(Net_SendCbSW, (void *)(intptr_t)slot, name, fileIndex, fileTotal,
                PACKET_TYPE_FILE_HEADER, PACKET_TYPE_FILE_CHUNK, "SW");
}

// Host: say which user map the match is played on, or that it is played on
// none. Sending the map's file is not enough: a player started without -map
// would receive the file and still load the level its own options name, and
// the two games would differ from the first tick. The size and checksum let
// the player pick the right file when it has more than one of that name.
//   [type][size 4][checksum 4][name length 1][name]
static void Net_SendUserMapName(int slot)
{
    char pkt[80];
    int  len = 0, size = 0;
    uint32_t crc = 0;

    int const namelen = min((int)Bstrlen(UserMapName), 63);  // as much as the file's header carries
    if (namelen > 0)
    {
        int const fil = kopen4loadfrommod(UserMapName, 0);
        if (fil != -1)
        {
            size = kfilelength(fil);
            char *data = (char *)Xmalloc(size + 1);
            kread(fil, data, size);
            kclose(fil);
            crc = NNB_FileCrc(data, size);
            Xfree(data);
        }
    }

    pkt[len++] = (char)PACKET_TYPE_USER_MAP;
    NNB_put32(&pkt[len], (uint32_t)size); len += 4;
    NNB_put32(&pkt[len], crc); len += 4;
    pkt[len++] = (char)namelen;
    Bmemcpy(&pkt[len], UserMapName, namelen); len += namelen;
    Net_SendCbSW((void *)(intptr_t)slot, pkt, len);
}

// Joiner: take the host's word for the user map. The packet follows the map's
// file on the same ordered channel, so the file is in place by now, and both
// arrive before the host's first "ready", so before any level is chosen.
static void Net_ReceiveUserMapName(const uint8_t *pkt, int pktlen)
{
    if (pktlen < 10)
        return;

    int const      size    = (int)NNB_get32(&pkt[1]);
    uint32_t const crc     = NNB_get32(&pkt[5]);
    int const      namelen = min((int)pkt[9], min(pktlen - 10, 63));

    if (namelen <= 0)
    {
        if (UserMapName[0])
            LOG_F(INFO, "SW: the host plays no user map, so %s is not used", UserMapName);
        UserMapName[0] = '\0';
        return;
    }

    char name[64];
    Bmemcpy(name, &pkt[10], namelen);
    name[namelen] = '\0';

    // The file was written under its bare name; a player who had it already
    // may have it where the host does. Nothing outside the game's folders.
    const char *fslash = Bstrrchr(name, '/'), *bslash = Bstrrchr(name, '\\');
    const char *base = max(fslash, bslash);
    base = base ? base + 1 : name;
    if (base[0] == '\0' || Bstrstr(base, ".."))
    {
        LOG_F(ERROR, "SW: the host named an unusable user map '%s'", name);
        return;
    }

    bool const plainPath = name[0] != '/' && name[0] != '\\' && !Bstrchr(name, ':') && !Bstrstr(name, "..");
    const char *use = NULL;
    if (size > 0)
    {
        if (NNB_HaveFile(base, size, crc)) use = base;
        else if (plainPath && base != name && NNB_HaveFile(name, size, crc)) use = name;
    }

    if (!use)
    {
        LOG_F(ERROR, "SW: the host's user map %s is not here, or is a different file", base);
        use = base;  // loading it fails and says so, instead of playing another level
    }

    Bstrncpyz(UserMapName, use, sizeof(UserMapName));
    LOG_F(INFO, "SW: the host's match is on user map %s", UserMapName);
}

// Host: push every file a joiner needs (extra GRPs + the current usermap), then
// name the user map.
void Net_SendGameFiles(int slot)
{
    if (myconnectindex != connecthead) return;
    int const total = s_swNetFileCount + (UserMapName[0] ? 1 : 0);
    int idx = 0;
    for (int i = 0; i < s_swNetFileCount; i++) Net_SendFile(slot, s_swNetFiles[i], ++idx, total);
    if (UserMapName[0]) Net_SendFile(slot, UserMapName, ++idx, total);
    Net_SendUserMapName(slot);
}

// NNBuild: scoreboard ping (glue/nnbscore.h). The host probes every player
// once a second and passes on the times it measured; nothing here touches the
// game's state.
static nnb_ping_t s_swPing;

int SW_ScorePing(int pnum)
{
    if ((unsigned)pnum >= NNB_SCORE_MAXSLOTS || !s_swPing.known)
        return -1;
    return s_swPing.ms[pnum];
}

SWBOOL SW_ScoreHostHeadless(void)
{
    if (myconnectindex == connecthead)
        return g_forceHeadless != 0;
    return (s_swPing.hostFlags & NNB_PING_HOSTHEADLESS) != 0;
}

static void SW_ScorePingPulse(void)
{
    if (myconnectindex != connecthead || numplayers < 2)
        return;
    uint8_t buf[16 + 2 * NNB_SCORE_MAXSLOTS];
    int const len = NNB_PingMakeProbe(&s_swPing, PACKET_TYPE_SCORE_PING, numplayers, g_forceHeadless, buf);
    if (len <= 0)
        return;
    short i;
    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex)
            sendpacket(i, buf, len);
    }
}

static nnb_filerecv_t s_swRecv;   // incoming file reassembly (shared receiver, netshared.h)
// The file receiver (NNB_RecvFileHeader/Chunk) reads SW's global packbuf; see the
// dispatch below. Reassembly/CRC/write/mount are shared in netshared.h.

void
getpackets(void)
{
    int otherconnectindex, packbufleng;
    int i, j, sb;
    PLAYERp pp;
    SW_PACKET tempinput;

    timerUpdateClock();

    Net_HostAdvertise();  // masterserver/lobby heartbeat + NAT punch (host only)

    if (!CommEnabled)
        return;

    SW_ScorePingPulse();

    while ((packbufleng = netgetpacket(&otherconnectindex, packbuf)) > 0)
    {
        switch (packbuf[0])
        {
        case PACKET_TYPE_BROADCAST:
        case SERVER_GENERATED_BROADCAST:
            ////DSPRINTF(ds,"Receive Broadcast %d, ready2send %d",otherconnectindex, ready2send);
            //MONO_PRINT(ds);

            //ASSERT(ready2send);
            //if (!ready2send)
            //    break;

            j = 1;

            if ((Player[otherconnectindex].movefifoend & (TIMERUPDATESIZ - 1)) == 0)
            {
                if (otherconnectindex == connecthead)
                {
                    for (i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
                    {
                        if (i == myconnectindex)
                            otherminlag = (int)((signed char) packbuf[j]);
                        j++;
                    }
                }
            }

            pp = Player + otherconnectindex;

#if !BIT_CODEC
            memcpy(&pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)], &packbuf[j], sizeof(SW_PACKET));
            j += sizeof(SW_PACKET);
#else
            j += DecodeBits(&pp->inputfifo[(pp->movefifoend) & (MOVEFIFOSIZ - 1)],
                            &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                            &packbuf[j]);
#endif

            pp->movefifoend++;

            // Packet Duplication
            for (i = 1; i < MovesPerPacket; i++)
            {
                memcpy(
                    &pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
                    &pp->inputfifo[(pp->movefifoend-1) & (MOVEFIFOSIZ - 1)],
                    sizeof(SW_PACKET));

                pp->movefifoend++;
            }

#if SYNC_TEST
            GetSyncInfoFromPacket(packbuf, packbufleng, &j, otherconnectindex);
#endif

            //DSPRINTF(ds,"Receive packet size %d",j);
            //MONO_PRINT(ds);

            break;

        case PACKET_TYPE_MASTER_TO_SLAVE:
        {
            // Here slave is receiving
            j = 1;

            // The tick this packet is for.  Every other player's input comes
            // from these packets alone, so the host's count is the tick.
            unsigned int const tick = Player[connecthead].movefifoend;
            SW_NetHeardInput(otherconnectindex);

            if ((tick & (TIMERUPDATESIZ - 1)) == 0)
            {
                TRAVERSE_STREAM(i)
                {
                    if (i == connecthead) continue;
                    // if (playerquitflag[i]) continue;
                    if (i == myconnectindex)
                        otherminlag = (int)((signed char) packbuf[j]);
                    j++;
                }
            }

            uint32_t quitters = 0;

            TRAVERSE_STREAM(i)
            {
                /* if (playerquitflag[i]) continue;) */
                pp = Player + i;

#if !BIT_CODEC
                if (i != myconnectindex)
                    memcpy(&pp->inputfifo[pp->movefifoend++ & (MOVEFIFOSIZ - 1)], &packbuf[j], sizeof(SW_PACKET));
                j += sizeof(SW_PACKET);
#else
                if (i == myconnectindex)
                {
                    // The host's copy of this player's own input for the tick.
                    // It is the input this player sent, unless the host gave
                    // up waiting and wrote a "quit" in its place.
                    j += DecodeBits(&tempinput,
                                    &pp->inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)],
                                    &packbuf[j]);
                    if (TEST(tempinput.bits, BIT(SK_QUIT_GAME))
                        && !TEST(pp->inputfifo[tick & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
                        SW_NetDroppedByHost();
                }
                else
                {
                    j += DecodeBits(&pp->inputfifo[(pp->movefifoend) & (MOVEFIFOSIZ - 1)],
                                    &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                                    &packbuf[j]);
                    if (TEST(pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)) && i != connecthead)
                        quitters |= 1u << i;
                    pp->movefifoend++;
                }
#endif
            }

            // (This was "j != packbufleng": a packet read wrongly never ended it.)
            while (j + NumSyncBytes <= packbufleng)
            {
                for (i = connecthead; i >= 0; i = connectpoint2[i])
                {
                    if (i != myconnectindex)
                    {
                        for (sb = 0; sb < NumSyncBytes; sb++)
                        {
                            Player[i].syncval[Player[i].syncvalhead & (SYNCFIFOSIZ - 1)][sb] = packbuf[j + sb];
                        }

                        Player[i].syncvalhead++;
                    }
                }

                j += NumSyncBytes;
            }

#if SYNC_TEST
            GetSyncInfoFromPacket(packbuf, packbufleng, &j, otherconnectindex);
#endif

            TRAVERSE_STREAM(i)
                if (i != myconnectindex)
                    for (j=1; j<MovesPerPacket; j++)
                    {
                        pp = Player + i;

                        memcpy(
                            &pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
                            &pp->inputfifo[(pp->movefifoend-1) & (MOVEFIFOSIZ - 1)],
                            sizeof(SW_PACKET));

                        pp->movefifoend++;
                    }

            // Whoever quits in this tick is not in the packets after it.
            s_stream &= ~quitters;

            break;
        }

        case PACKET_TYPE_SLAVE_TO_MASTER:
            // Here master is receiving
            pp = Player + otherconnectindex;
            j = 1;

#if !BIT_CODEC
            memcpy(&pp->inputfifo[Player[otherconnectindex].movefifoend & (MOVEFIFOSIZ - 1)], &packbuf[j], sizeof(SW_PACKET));
            j += sizeof(SW_PACKET);
#else
            j += DecodeBits(&pp->inputfifo[(Player[otherconnectindex].movefifoend) & (MOVEFIFOSIZ - 1)],
                            &pp->inputfifo[(Player[otherconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                            &packbuf[j]);
#endif

            Player[otherconnectindex].movefifoend++;
            SW_NetHeardInput(otherconnectindex);

#if SYNC_TEST
            GetSyncInfoFromPacket(packbuf, packbufleng, &j, otherconnectindex);
#endif

            // Tic duping
            for (i = 1; i < MovesPerPacket; i++)
            {
                memcpy(&pp->inputfifo[(Player[otherconnectindex].movefifoend) & (MOVEFIFOSIZ - 1)],
                       &pp->inputfifo[(Player[otherconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                       sizeof(SW_PACKET));
                Player[otherconnectindex].movefifoend++;
            }

            break;

        case PACKET_TYPE_MESSAGE:
        {
            PLAYERp tp = Player + myconnectindex;

            pp = Player + otherconnectindex;

            PlaySound(DIGI_PMESSAGE,&tp->posx,&tp->posy,&tp->posz,v3df_dontpan);

            memcpy(ds,&packbuf[1],packbufleng-1);
            ds[packbufleng-1] = 0;
            adduserquote(ds);
            break;
        }

        case PACKET_TYPE_RTS:
        {
            PACKET_RTSp p;

            p = (PACKET_RTSp)packbuf;

            PlaySoundRTS(p->RTSnum);

            break;
        }


        case PACKET_TYPE_NEW_GAME:
        {
            extern SWBOOL NewGame, ShortGameMode, DemoInitOnce;
            PACKET_NEW_GAMEp p;
            extern short TimeLimitTable[];

            // In a match that takes players as it runs, the rules are the
            // host's: a player's "new game" from the menu is not followed.
            if (SW_NetLateJoinEnabled() && otherconnectindex != connecthead)
                break;

            pp = Player + otherconnectindex;

            // Dukes New Game Packet
            //level_number //volume_number //player_skill //monsters_off //respawn_monsters
            //respawn_items //respawn_inventory //coop //marker //friendlyfire //boardname

            p = (PACKET_NEW_GAMEp)packbuf;

            ready2send = 0;

            Level = p->Level;
            Skill = p->Skill;

            gNet.HurtTeammate = p->HurtTeammate;
            gNet.SpawnMarkers = p->SpawnMarkers;
            gNet.TeamPlay   = p->TeamPlay;
            gNet.AutoAim    = p->AutoAim;
            gNet.Nuke       = p->Nuke;
            gNet.KillLimit          = p->KillLimit*10;
            gNet.TimeLimit          = TimeLimitTable[p->TimeLimit]*60*120;

            if (ShortGameMode)
            {
                gNet.KillLimit /= 10;
                gNet.TimeLimit /= 2;
            }

            gNet.TimeLimitClock = gNet.TimeLimit;
            gNet.MultiGameType = p->GameType+1;

            // settings for No Respawn Commbat mode
            if (gNet.MultiGameType == MULTI_GAME_COMMBAT_NO_RESPAWN)
            {
                gNet.MultiGameType = MULTI_GAME_COMMBAT;
                gNet.NoRespawn = TRUE;
            }
            else
            {
                gNet.NoRespawn = FALSE;
            }

            ExitLevel = TRUE;
            NewGame = TRUE;
            // restart demo for multi-play mode
            DemoInitOnce = FALSE;
            ResetMenuInput();

            // send a dummy packet to see when it arrives
            //tempbuf[0] = PACKET_TYPE_DUMMY;
            //sendpacket(otherconnectindex, tempbuf, 1);

            ////DSPRINTF(ds,"Level %d, Skill %d, AutoAim %d",Level, Skill, gs.AutoAim);
            //MONO_PRINT(ds);

            break;
        }

        case PACKET_TYPE_DUMMY:
            ////DSPRINTF(ds,"Got Dummy Packet!!!");
            //MONO_PRINT(ds);
            break;

        case PACKET_TYPE_VERSION:
        {
            PACKET_VERSIONp p;

            pp = Player + otherconnectindex;
            p = (PACKET_VERSIONp)packbuf;

            //tenDbLprintf(gTenLog, 3, "rcv pid %d version %lx", (int) otherconnectindex, (int) p->Version);
            pp->PlayerVersion = p->Version;
            break;
        }

        case PACKET_TYPE_PLAYER_OPTIONS:
        {
            PACKET_OPTIONSp p;

            pp = Player + otherconnectindex;
            p = (PACKET_OPTIONSp)packbuf;

            // auto run
            if (p->AutoRun)
                SET(pp->Flags, PF_LOCK_RUN);
            else
                RESET(pp->Flags, PF_LOCK_RUN);

            // palette
            pp->TeamColor = p->Color;
            pp->SpriteP->pal = PALETTE_PLAYER0 + pp->TeamColor;
            User[pp->SpriteP - sprite]->spal = pp->SpriteP->pal;

            // names
            strcpy(pp->PlayerName, p->PlayerName);

            break;
        }

        case PACKET_TYPE_NAME_CHANGE:
        {
            PACKET_NAME_CHANGEp p;
            pp = Player + otherconnectindex;
            p = (PACKET_NAME_CHANGEp)packbuf;

            // someone else has changed their name

            DSPRINTF(ds,"Recieved name: %s",p->PlayerName);
            MONO_PRINT(ds);

            strcpy(pp->PlayerName, p->PlayerName);
            //strcpy(CommPlayerName, p->PlayerName);
            SetRedrawScreen(Player+myconnectindex);
            break;
        }


        case PACKET_TYPE_MENU_LEVEL_QUIT:
        {
            PlayerQuitMenuLevel = otherconnectindex;
            break;
        }

        case PACKET_TYPE_PLAYER_READY:
            Player[otherconnectindex].playerreadyflag++;
            // It's important to return from getpackets() when a ready packet comes in and
            // you are inside waitforeverybody(). Otherwise multiple ready packets can come
            // in inside one waitforeverybody() which causes havoc if that w4e is protecting
            // an initialization step which (heh) for example resets the playerreadyflag count.
            return;
        //break;

        case PACKET_TYPE_DONT_USE:
            break;

        case PACKET_TYPE_NULL_PACKET:
            break;

        case PACKET_TYPE_PROXY:
            LOG_F(ERROR, "getpackets(): nested proxy packets!?");
            break;

        case PACKET_TYPE_FILE_HEADER:   // mid-game file transfer (host -> joiner)
            NNB_RecvFileHeader(&s_swRecv, (const uint8_t *)packbuf, "SW");
            break;
        case PACKET_TYPE_FILE_CHUNK:
            NNB_RecvFileChunk(&s_swRecv, (const uint8_t *)packbuf, "SW");
            break;
        case PACKET_TYPE_USER_MAP:      // which user map the match is on; only the host says
            if (otherconnectindex == connecthead && myconnectindex != connecthead)
                Net_ReceiveUserMapName((const uint8_t *)packbuf, packbufleng);
            break;

        case PACKET_TYPE_SERVER_COMMAND:   // server scripts (scripting.cpp)
        case PACKET_TYPE_SERVER_MESSAGE:
            SW_ScriptPacket(otherconnectindex, (const uint8_t *)packbuf, packbufleng);
            break;
        case PACKET_TYPE_SCORE_PING:    // scoreboard ping; not game state
        {
            uint8_t reply[8];
            int const rlen = NNB_PingReceive(&s_swPing, (const uint8_t *)packbuf, packbufleng, otherconnectindex,
                                             myconnectindex == connecthead, reply);
            if (rlen > 0 && otherconnectindex == connecthead)
                sendpacket(connecthead, reply, rlen);
            break;
        }

        case PACKET_TYPE_LATEJOIN:      // entering a running match (latejoin.cpp)
            // Like a "ready", some of these end a stretch of the match: what
            // comes after them must wait until the game has acted on them.
            if (SW_NetLateJoinPacket(otherconnectindex, (const uint8_t *)packbuf, packbufleng))
                return;
            break;

        default:
            DSPRINTF(ds,"Packet type unknown %d",packbuf[0]);
            MONO_PRINT(ds);
        }
    }
}
