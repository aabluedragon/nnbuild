//-------------------------------------------------------------------------
/*
Copyright (C) 2010 EDuke32 developers and contributors

This file is part of EDuke32.

EDuke32 is free software; you can redistribute it and/or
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

#include "duke3d.h"
#include "osd.h"
#include <vector>
#include <deque>
#include "game.h"
#include "gamedef.h"
#include "net.h"
#include "nnbdukeinput.h"
#include "nnbzeroping.h"   // NNBuild: this player's own shots are shown at once (every game)
#include "netshared.h"       // NNBuild: shared masterserver-client + file-transfer glue
#include "nnbmapfiles.h"
#include "netshared_enet.h"  // shared enet-transport glue (NAT punch)
#include "nnbscore.h"        // NNBuild: scoreboard ping
#include "viewtrace.h"       // NNBuild: the view drawn, for tests (NNB_VIEWTRACE)
#include "nnblatejoin.h"     // NNBuild: taking players into a running match, the waits (every game)
#include "nnbpacket.h"       // NNBuild: writing and reading the bytes of a message (every game)
#include "premap.h"
#include "nnbloadui.h"
#include "nnbresume.h"
#include "savegame.h"
#include "input.h"
#include "renderlayer.h"  // idle()
#include "grpscan.h"     // g_selectedGrp, for the lobby

#include "enet.h"
#include "nnbspectator.h"
#include "nnbendpoint.h"
#include "lz4.h"
#include "crc32.h"
#include "nnbmouseview_eduke.h"
#include "nnbtrainview.h"
#include "nnbcontact.h"
#include "nnbstate.h"        // NNBuild: the state of the match for a newcomer, one container for every game
#include "nnbresync.h"       // NNBuild: state sync, the host's state repairs a player's (every game)
#include "nnbstream.h"       // NNBuild: the state stream, the host's state goes to every player all the time (every game)
#include "nnbrewindstate.h"
extern int g_nnbStateRate;   // mmulti.cpp: --staterate (glue/netargs.h)
extern int g_nnbStateKb;     // mmulti.cpp: --statekb
#include "nnbrewind.h"       // NNBuild: lag compensation, a shot hits what the shooter saw (every game)
extern int g_nnbNoLagComp;   // mmulti.cpp: --nolagcomp

#define TIMERUPDATESIZ 32

ENetHost *g_netServer = NULL;

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
// NNBuild: the web build joins the host named in its page's address (?join=).
// When the join comes to nothing, or the host is lost, the page loads again
// without that address, which brings the game back at its menu, and says why
// (nnbRestart in platform/web/index.html). Does not return.
static void Net_WebBackToMenu(const char *reason)
{
    LOG_F(INFO, "%s Returning to the menu.", reason);
    mmulti_webrestart("menu", reason);
}
#endif
ENetHost *g_netClient = NULL;
ENetPeer *g_netClientPeer = NULL;
ENetPeer* g_netPlayerPeer[NNB_MAX_SLOTS];
static int Net_HostSlots() { return MAXPLAYERS + (g_forceHeadless != 0); }
enet_uint16 g_netPort = 23513;
int32_t g_netDisconnect = 0;
char g_netPassword[32];
int32_t g_netPlayersWaiting = 0;
// NNBuild: headless/dedicated auto-start. A dedicated/headless server auto-launches
// the match (for everyone) once the pre-game lobby reaches g_netStartNowPlayers - this
// is the DEFAULT (armed in RR_app_main). -wait (g_netWait) opts out and holds in the
// lobby; -startnow forces it on even for a windowed -server.
int32_t g_netStartNow = 0;
int32_t g_netStartNowPlayers = 0;  // 0: --nplayers was not given, see RR_app_main
int32_t g_netWait = 0;
// NNBuild: joining a running match (see "Leaving and joining a running match"
// further down). g_netMatchRunning is set from the moment a match starts until
// this machine is back at the menu; while it is set, the list of players only
// changes at a tick that every machine agrees on.
int32_t g_netLateJoin = 0;
int32_t g_netMatchRunning = 0;
#ifndef NETCODE_DISABLE
int32_t g_networkMode = NET_CLIENT;
#endif
int32_t g_netIndex = 2;
newgame_t pendingnewgame;
int32_t g_netHostSpectates = 0;  // see net.h

// NNBuild: the players' pings for the player list (glue/nnbscore.h). Enet
// measures the round trip to each player; once a second the host passes the
// times on, with whether it plays. Nothing here touches the game's state.
static nnb_ping_t s_scorePing;

int32_t RR_ScorePing(int32_t playerNum)
{
    return NNB_PingOf(&s_scorePing, playerNum);
}

int32_t RR_ScoreHostHeadless(void)
{
    return g_netHostSpectates || NNB_PingHostHeadless(&s_scorePing, g_netServer != NULL, g_forceHeadless);
}

#ifdef NETCODE_DISABLE
void RR_faketimerhandler(void) {}
#else

static void Net_ScorePingPulse(void)
{
    if (!g_netServer || numplayers < 2)
        return;
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
    {
        ENetPeer *const peer = (i != myconnectindex) ? g_netPlayerPeer[i] : NULL;
        s_scorePing.ms[i] = peer ? (uint16_t)(peer->roundTripTime > 9999 ? 9999 : peer->roundTripTime) : 0;
    }
    uint8_t buf[NNB_PROBE_ROOM + 1];
    int const len = NNB_PingSkinProbe(&s_scorePing, PACKET_SCORE_PING, NNB_MAX_SLOTS, g_forceHeadless, myconnectindex, buf);
    if (len <= 0)
        return;
    s_scorePing.known = 1;
    buf[len] = myconnectindex;  // the sender, last, as in the other packets of this channel
    NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(buf, len + 1, ENET_PACKET_FLAG_RELIABLE));
}

static char recbuf[180];
static int32_t g_chatPlayer = -1;

// Joining player: the host has said that its match is running; its "go" has
// come (s_joinGo); its steps (glue/nnblatejoin.h).
static int32_t s_lateJoinWaiting;
// The first tick is on CHAN_GAME, whereas the offer to join a running
// match is on CHAN_GAMESTATE. Either channel can arrive first.
static bool s_waitingForSlot;
static int32_t s_joinGoHere;
static std::deque<std::vector<uint8_t>> s_heldTicks;   // a newcomer's: the host's tick inputs while it waits (Net_ParseServerPacket)
static int32_t s_joinViewTick = -1;
static uint32_t s_joinViewStart;
static std::deque<std::vector<uint8_t>> s_heldStream;  // and its state stream packets (CHAN_STREAM)
static nnb_joining_t s_coming;
static nnb_chunkin_t s_joinState;   // the pieces of the state of the match, put together (glue/nnblatejoin.h)
static void Net_JoiningService(void);

// How long a machine that says nothing is kept. While a match runs, every
// player waits for a silent one, so it is given up after 6 seconds. A machine
// that loads a level or the state of a match says nothing either, and may
// take longer: for that time, and until everyone is through the ready
// barrier, the wait is 15 seconds.
#define NET_PATIENCE_PLAYING_MS 6000
#define NET_PATIENCE_LOADING_MS 15000

// Host: when each player was last heard from (glue/nnblatejoin.h); every
// packet from a player counts (Net_HandleClientPackets). One silent for
// longer than the patience of the moment (Net_SetPatience) is dropped
// (Net_HostCheckSilence); enet's own timeout stays behind that.
static nnb_silence_t s_heard;
static uint32_t s_patienceMs = NET_PATIENCE_PLAYING_MS;

// NNBuild: nothing that arrives from the network is acted on before start-up
// is complete (a packet can start a level).
static int32_t s_netReady;
// -connect address from the command line; the connection is made after start-up.
static char s_netConnectAddr[128];

// Host: a player whose connection ended while a match runs. The player leaves
// the match at a tick, by a mark in the input that goes to every machine.
static uint8_t s_quitPending[NNB_MAX_SLOTS];
static void Net_ForgetPendingJoins(void);
static void Net_RefreshQueuedMaps(void);

// State sync (see "State sync" further down).
static void Net_ResyncNewCount(void);
static void Net_ResyncForget(void);
static void Net_ResyncForgetPlayer(int playerNum);
static void Net_ResyncGotAsk(int from, const uint8_t *pbuf, int32_t length);
static void Net_ResyncGotDone(int from, const uint8_t *pbuf, int32_t length);
static void Net_ResyncGotPiece(const uint8_t *pbuf, int32_t length);
static bool Net_ResyncGaveUp(void);
static void Net_StreamGotDatagram(const uint8_t *datagram, int32_t length);

// What a joining player tells about itself. It reaches every machine in the
// packet that lets the player in, because it changes how that player's
// weapons aim and switch.
struct netjoininfo_t
{
    char    name[32];
    uint8_t aim_mode, auto_aim, weaponswitch, color, team;
    uint8_t wchoice[MAX_WEAPONS];
};

// netjoininfo_t as it travels, field by field (Net_SendChallenge, the "go").
static void Net_PutJoinInfo(nnb_writer_t *w, const netjoininfo_t &info)
{
    NNB_PutText(w, info.name, sizeof(info.name));
    NNB_Put8(w, info.aim_mode);
    NNB_Put8(w, info.auto_aim);
    NNB_Put8(w, info.weaponswitch);
    NNB_Put8(w, info.color);
    NNB_Put8(w, info.team);
    NNB_PutBytes(w, info.wchoice, sizeof(info.wchoice));
}

static void Net_GetJoinInfo(nnb_reader_t *r, netjoininfo_t *info)
{
    NNB_GetText(r, info->name, sizeof(info->name));
    info->aim_mode     = NNB_Get8(r);
    info->auto_aim     = NNB_Get8(r);
    info->weaponswitch = NNB_Get8(r);
    info->color        = NNB_Get8(r);
    info->team         = NNB_Get8(r);
    NNB_GetBytes(r, info->wchoice, sizeof(info->wchoice));
}

static void Net_ApplyRoster(uint32_t mask);
static uint32_t Net_RosterMask(void);
static void Net_QueueLateJoin(ENetPeer *peer, const netjoininfo_t *info);
static void Net_ClientGone(ENetPeer *peer);
static void Net_ReceiveLateJoinGo(const uint8_t *pbuf, int32_t length, int32_t forme);
static void Net_ReceiveLateJoinState(const uint8_t *pbuf, int32_t length);
static void Net_ConfigurePeer(ENetPeer *peer);
static void Net_FillJoinInfo(netjoininfo_t *info);


// sync a connecting player up with the current game state
void Net_SyncPlayer(ENetEvent *event)
{
    int32_t i, j;

    if (numplayers + g_netPlayersWaiting >= Net_HostSlots())
    {
        enet_peer_disconnect_later(event->peer, DISC_SERVER_FULL);
        initprintf("Refused peer; server full.\n");
        return;
    }

    g_netPlayersWaiting++;

    S_PlaySound(DUKE_GETWEAPON2);

    // open a new slot if necessary and save off the resulting slot # for future reference
    for (TRAVERSE_CONNECT(i))
    {
        if (g_player[i].playerquitflag == 0)
        {
            break;
        }
    }

    if (i == -1)
    {
        i = g_mostConcurrentPlayers++;
    }

    event->peer->data = (void *)(intptr_t)i;

    //g_player[i].netsynctime = totalclock;
    g_player[i].playerquitflag = 1;
    //g_player[i].revision = g_netMapRevision;

    for (j=0; j<g_mostConcurrentPlayers-1; j++)
    {
        connectpoint2[j] = j+1;
    }

    connectpoint2[g_mostConcurrentPlayers-1] = -1;

    G_MaybeAllocPlayer(i);

    g_netPlayersWaiting--;
    ++numplayers;
    ++ud.multimode;
    LOG_F(INFO, "Player %d connected. Players waiting for the match: %d", i,
          NNB_PlayableSlots(numplayers, RR_ScoreHostHeadless()));
    Net_SendNewPlayer(i);
    Net_SendPlayerIndex(i, event->peer);
    Net_SendClientInfo();
    // The client looks up the map when it gets its name. Send the files first
    // on the same reliable channel as the map selection and match start.
    Net_SendGameFiles(event->peer);
   // Net_SendNewGame(0, event->peer);
}

//void Net_SpawnPlayer(int32_t player)
//{
//    int32_t j = 0;
//    packbuf[j++] = PACKET_PLAYER_SPAWN;
//    packbuf[j++] = player;
//
//    Bmemcpy(&packbuf[j], &g_player[player].ps->pos.x, sizeof(vec3_t) * 2);
//    j += sizeof(vec3_t) * 2;
//
//    packbuf[j++] = 0;
//
//    NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(packbuf, j, ENET_PACKET_FLAG_RELIABLE));
//}

static void display_betascreen(void)
{
    rotatesprite_fs(160<<16,100<<16,65536,0,BETASCREEN,0,0,2+8+64+BGSTRETCH);

    rotatesprite_fs(160<<16,(104)<<16,60<<10,0,DUKENUKEM,0,0,2+8);
    rotatesprite_fs(160<<16,(129)<<16,30<<11,0,THREEDEE,0,0,2+8);
    if (PLUTOPAK)   // JBF 20030804
        rotatesprite_fs(160<<16,(151)<<16,30<<11,0,PLUTOPAKSPRITE+1,0,0,2+8);
}

void RR_faketimerhandler(void)
{
    if (g_netServer==NULL && g_netClient==NULL)
        return;

    enet_host_service(g_netServer ? g_netServer : g_netClient, NULL, 0);

    //Net_Update();
}

// The wait every game shares (glue/nnblatejoin.h), on Redneck Rampage's players.
struct RrBarrier
{
    bool changingLevel;
    uint32_t start;

    int32_t &ready(int p) { return g_player[p].playerreadyflag; }

    uint32_t players()
    {
        uint32_t mask = 0;
        for (int TRAVERSE_CONNECT(i))
            mask |= 1u << i;
        return mask & ~nnbots::mask();
    }

    void send(int p, int32_t)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_READY);
        if (p >= 0)
            Net_SendPacket(p, packbuf, w.len);
        else
            for (int TRAVERSE_CONNECT(i))
                if (i != myconnectindex)
                    Net_SendPacket(i, packbuf, w.len);
    }

    // NNBuild: the host does not wait for a player whose connection ended, and
    // after waiting this long it goes on without the players who never
    // answered; they leave the match at its next tick.
    bool giveUp(int p, uint32_t ms)
    {
        if (!g_netServer)
            return false;
        ENetPeer *const peer = g_netPlayerPeer[p];
        if (!peer)
            return true;
        if (ms <= NET_PATIENCE_LOADING_MS && !(changingLevel && NNB_EnetBarrierSilent(peer, ms, NET_PATIENCE_PLAYING_MS)))
            return false;
        LOG_F(WARNING, "Player %d (%s) did not get ready in %u ms and is dropped", p, g_player[p].user_name, ms);
        Net_ClientGone(peer);
        enet_peer_disconnect_now(peer, DISC_KICKED);
        return true;
    }
};

static nnb_filerecv_t s_rrRecv;

static void Net_DrawMapStatus(int y, bool loaded = false)
{
    char const *name = loaded ? G_LoadMapTitle() : nullptr;
    char status[96];
    if (!NNB_XferProgress(&s_rrRecv.download.in, status, sizeof(status), timerGetTicks()))
    {
        Bsnprintf(status, sizeof(status), "Entering %.40s", name && name[0] ? name : "multiplayer match");
    }
    if (loaded)
        NNB_MapWaitProgress(name, true, timerGetTicks());
    gametext_center_shade(y, status, 14);
}

void Net_WaitForEverybody(bool changingLevel)
{
    if (numplayers < 2) return;

    RrBarrier game{changingLevel};
    nnb_barrier_t barrier;
    NNB_BarrierEnter(&barrier, game, myconnectindex, connecthead, g_networkBroadcastMode == 1, timerGetTicks());

    P_SetGamePalette(g_player[myconnectindex].ps, TITLEPAL, 8+2+1);

    do
    {
        if (g_forceHeadless)
            idle();  // NNBuild: a server without a window has nothing to show
        else if (engineFPSLimit())
        {
            display_betascreen();
            Net_DrawMapStatus(170, true);
            videoNextPage();
        };

        G_HandleAsync();
        Net_GetPackets();

        // NNBuild: the connection to the host ended while this player waited.
        if (numplayers < 2)
            break;
    }
    while (NNB_BarrierPoll(&barrier, game, timerGetTicks()) != NNB_BARRIER_DONE);

    P_SetGamePalette(g_player[myconnectindex].ps, BASEPAL, 8+2+1);
}

static nnb_predictease_t s_viewEase;
static nnb_drawgap_t s_cameraGap;
static nnb_poseaim_t s_poseAim;
fix16_t Net_InputHeading(void)
{
    return s_poseAim.aim.heading(myang);
}

static nnb_drawaim_t s_cameraAim;
static void Net_CaptureAim(nnb_poseaim_t &pose, int32_t tick);
static nnb_drawfraction_t s_cameraFraction;
static nnb_scriptedlook_t s_cameraLook;
static vec3_t s_previousViewStart, s_previousViewEnd;
static int32_t s_previousViewTick;   // the prediction's next tick then (glue/nnbpredict.h)
static bool s_viewCorrected;
static nnb_trainview_t s_trainView, s_previousTrain;
static struct
{
    int stepDistance;
    int16_t phase, bob, previousBob, counter, sway;
} s_walkView;

static void Net_ResetWalkView(DukePlayer_t const *p)
{
    s_walkView = { sprite[p->i].xvel, p->pycount, p->pyoff, p->opyoff, p->bobcounter, p->weapon_sway };
}

void Net_ResetPrediction(void)
{
    s_poseAim = {};
    Net_CaptureAim(s_poseAim, g_rrPredict.cursor);
    P_WeaponAheadStart();
    auto const p = g_player[myconnectindex].ps;
    mypos = omypos = p->pos;
    myvel = p->vel;
    s_trainView = nnb_trainview_t::capture(p->cursectnum);
    Net_ResetWalkView(p);
    s_viewCorrected = false;
    NNB_PredictEaseStop(&s_viewEase);
    myang = omyang = g_player[myconnectindex].ps->q16ang;
    myhoriz = omyhoriz = g_player[myconnectindex].ps->q16horiz;
    myhorizoff = omyhorizoff = g_player[myconnectindex].ps->q16horizoff;
    mycursectnum = g_player[myconnectindex].ps->cursectnum;
    myjumpingcounter = g_player[myconnectindex].ps->jumping_counter;
    myjumpingtoggle = g_player[myconnectindex].ps->jumping_toggle;
    myonground = g_player[myconnectindex].ps->on_ground;
    myhardlanding = g_player[myconnectindex].ps->hard_landing;
    myreturntocenter = g_player[myconnectindex].ps->return_to_center;
    my_moto_speed = g_player[myconnectindex].ps->moto_speed;
    my_not_on_water = g_player[myconnectindex].ps->not_on_water;
    my_moto_on_ground = g_player[myconnectindex].ps->moto_on_ground;
    my_moto_do_bump = g_player[myconnectindex].ps->moto_do_bump;
    my_moto_bump_fast = g_player[myconnectindex].ps->moto_bump_fast;
    my_moto_on_oil = g_player[myconnectindex].ps->moto_on_oil;
    my_moto_on_mud = g_player[myconnectindex].ps->moto_on_mud;
    my_moto_bump = g_player[myconnectindex].ps->moto_do_bump;
    my_moto_bump_target = g_player[myconnectindex].ps->moto_bump_target;
    my_moto_turb = g_player[myconnectindex].ps->moto_turb;
    my_stairs = g_player[myconnectindex].ps->stairs;
}

// The count of predicted ticks, the record of where each put the player, the
// check and the running again are the ones every game shares
// (glue/nnbpredict.h); what a tick of prediction does is the game's.
nnb_predict_t g_rrPredict;

// Where the prediction compares the player.
static void Net_PredictWhere(vec3_t const &pos, fix16_t ang, fix16_t horiz, nnb_predictat_t *at)
{
    at->x = pos.x;
    at->y = pos.y;
    at->z = pos.z;
    at->ang = ang;
    at->horiz = horiz;
}

// One tick of prediction: tick <tick> of this player's input on the copy (my*).
static void Net_PredictTick(int32_t tick, nnb_predictat_t *at)
{
    DukePlayer_t *const pPlayer = g_player[myconnectindex].ps;
    spritetype *const   pSprite = &sprite[pPlayer->i];
    vec3_t const startPos = mypos;

    input_t  *const pInput = &inputfifo[tick&(MOVEFIFOSIZ-1)][myconnectindex];

    // (--zeroping: the kick of the weapon run ahead of the match, player.cpp)
    DukePlayer_t *const ahead  = P_WeaponAhead();
    DukePlayer_t *const kicked = ahead ? ahead : pPlayer;

    int16_t backcstat = pSprite->cstat;
    pSprite->cstat &= ~257;

    uint32_t playerBits = pInput->bits;

    if (RRRA)
    {
        if (pPlayer->on_motorcycle && pSprite->extra > 0)
        {
            int var64, var68, var6c, var74, var7c;
            int16_t var84;
            if (my_moto_speed < 0)
                my_moto_speed = 0;
            if (TEST_SYNC_KEY(playerBits, SK_CROUCH))
            {
                var64 = 1;
                playerBits &= ~(1<<SK_CROUCH);
            }
            else
                var64 = 0;

            if (TEST_SYNC_KEY(playerBits, SK_JUMP))
            {
                var68 = 1;
                playerBits &= ~(1<< SK_JUMP);
            }
            else
            {
                var68 = 0;
            }
            if (TEST_SYNC_KEY(playerBits, SK_AIM_UP))
            {
                var6c = 1;
                playerBits &= ~(1<<SK_AIM_UP);
            }
            else
                var6c = 0;
            if (TEST_SYNC_KEY(playerBits, SK_AIM_DOWN))
            {
                var74 = 1;
                playerBits &= ~(1<<SK_AIM_DOWN);
            }
            else
            {
                var74 = 0;
            }
            if (TEST_SYNC_KEY(playerBits, SK_LOOK_LEFT))
            {
                var7c = 1;
                playerBits &= ~(1<<SK_LOOK_LEFT);
            }
            else
            {
                var7c = 0;
            }
            if (myonground == 1)
            {
                if (var64 && my_moto_speed > 0)
                {
                    if (my_moto_on_oil)
                        my_moto_speed -= 2;
                    else
                        my_moto_speed -= 4;
                    if (my_moto_speed < 0)
                        my_moto_speed = 0;
                    my_moto_bump_target = -30;
                    my_moto_do_bump = 1;
                }
                else if (var68 && !var64)
                {
                    if (my_moto_speed < 40)
                    {
                        my_moto_bump_target = 70;
                        my_moto_bump_fast = 1;
                    }
                    my_moto_speed += 2;
                    if (my_moto_speed > 120)
                        my_moto_speed = 120;
                    if (!my_not_on_water)
                        if (my_moto_speed > 80)
                            my_moto_speed = 80;
                }
                else if (my_moto_speed > 0)
                    my_moto_speed--;
                if (my_moto_do_bump && (!var64 || my_moto_speed == 0))
                {
                    my_moto_bump_target = 0;
                    my_moto_do_bump = 0;
                }
                if (var6c && my_moto_speed <= 0 && !var64)
                {
                    int var88;
                    my_moto_speed = -15;
                    var88 = var7c;
                    var7c = var74;
                    var74 = var88;
                }
            }
            if (my_moto_speed != 0 && myonground == 1)
            {
                if (!my_moto_bump)
                    if ((g_globalRandom&3) == 2)
                        my_moto_bump_target = (my_moto_speed>>4)*((randomseed&7)-4);
            }
            if (my_moto_turb)
            {
                if (my_moto_turb <= 1)
                {
                    myhoriz = F16(100);
                    my_moto_turb = 0;
                    my_moto_bump = 0;
                }
                else
                {
                    myhoriz = F16(100+(g_globalRandom&15)-7);
                    my_moto_turb--;
                }
            }
            else if (my_moto_bump_target > my_moto_bump)
            {
                if (my_moto_bump_fast)
                    my_moto_bump += 6;
                else
                    my_moto_bump++;
                if (my_moto_bump_target < my_moto_bump)
                    my_moto_bump = my_moto_bump_target;
                myhoriz = F16(100+my_moto_bump/3);
            }
            else if (my_moto_bump_target < my_moto_bump)
            {
                if (my_moto_bump_fast)
                    my_moto_bump -= 6;
                else
                    my_moto_bump--;
                if (my_moto_bump_target > my_moto_bump)
                    my_moto_bump = my_moto_bump_target;
                myhoriz = F16(100+my_moto_bump/3);
            }
            else
            {
                my_moto_bump_fast = 0;
            }
            if (my_moto_speed >= 20 && myonground == 1 && (var74 || var7c))
            {
                short var8c, var90, var94, var98;
                var8c = my_moto_speed;
                var90 = fix16_to_int(myang);
                if (var74)
                    var94 = -10;
                else
                    var94 = 10;
                if (var94 < 0)
                    var98 = 350;
                else
                    var98 = -350;
                if (my_moto_on_mud || my_moto_on_oil || !my_not_on_water)
                {
                    if (my_moto_on_oil)
                        var8c <<= 3;
                    else
                        var8c <<= 2;
                    if (my_moto_do_bump)
                    {
                        myvel.x += (var8c>>5)*(sintable[(var94*-51+var90+512)&2047]<<4);
                        myvel.y += (var8c>>5)*(sintable[(var94*-51+var90)&2047]<<4);
                        myang = F16((var90-(var98>>2))&2047);
                    }
                    else
                    {
                        myvel.x += (var8c>>7)*(sintable[(var94*-51+var90+512)&2047]<<4);
                        myvel.y += (var8c>>7)*(sintable[(var94*-51+var90)&2047]<<4);
                        myang = F16((var90-(var98>>6))&2047);
                    }
                    my_moto_on_mud = 0;
                    my_moto_on_oil = 0;
                }
                else
                {
                    if (my_moto_do_bump)
                    {
                        myvel.x += (var8c >> 5)*(sintable[(var94*-51 + var90 + 512) & 2047] << 4);
                        myvel.y += (var8c>>5)*(sintable[(var94*-51+var90)&2047]<<4);
                        myang = F16((var90-(var98>>4))&2047);
                    }
                    else
                    {
                        myvel.x += (var8c >> 7)*(sintable[(var94*-51 + var90 + 512) & 2047] << 4);
                        myvel.y += (var8c>>7)*(sintable[(var94*-51+var90)&2047]<<4);
                        myang = F16((var90-(var98>>7))&2047);
                    }
                }
            }
            else if (my_moto_speed >= 20 && myonground == 1 && (my_moto_on_mud || my_moto_on_oil))
            {
                short var9c, vara0, vara4;
                var9c = my_moto_speed;
                vara0 = fix16_to_int(myang);
                if (my_moto_on_oil)
                    var9c *= 10;
                else
                    var9c *= 5;
                myvel.x += (var9c>>7)*(sintable[(vara0+512)&2047]<<4);
                myvel.y += (var9c>>7)*(sintable[(vara0)&2047]<<4);
            }
            my_moto_on_mud = 0;
            my_moto_on_oil = 0;
        }
        else if (pPlayer->on_boat && pSprite->extra > 0)
        {
            int vara8, varac, varb0, varb4, varbc, varc4;
            int16_t varcc;
            if (my_moto_speed < 0)
                my_moto_speed = 0;
            if (TEST_SYNC_KEY(playerBits, SK_CROUCH) && TEST_SYNC_KEY(playerBits, SK_JUMP))
            {
                vara8 = 1;
                varac = 0;
                playerBits &= ~(1<<SK_JUMP);
                varb0 = 0;
                playerBits &= ~(1<<SK_CROUCH);
            }
            else
                vara8 = 0;
            if (TEST_SYNC_KEY(playerBits, SK_JUMP))
            {
                varac = 1;
                playerBits &= ~(1<<SK_JUMP);
            }
            else
            {
                varac = 0;
            }
            if (TEST_SYNC_KEY(playerBits, SK_CROUCH))
            {
                varb0 = 1;
                playerBits &= ~(1<<SK_CROUCH);
            }
            else
                varb0 = 0;
            if (TEST_SYNC_KEY(playerBits, SK_AIM_UP))
            {
                varb4 = 1;
                playerBits &= ~(1<<SK_AIM_UP);
            }
            else varb4 = 0;
            if (TEST_SYNC_KEY(playerBits, SK_AIM_DOWN))
            {
                varbc = 1;
                playerBits &= ~(1<<SK_AIM_DOWN);
            }
            else
            {
                varbc = 0;
            }
            if (TEST_SYNC_KEY(playerBits, SK_LOOK_LEFT))
            {
                varc4 = 1;
                playerBits &= ~(1<< SK_LOOK_LEFT);
            }
            else
            {
                varc4 = 0;
            }
            if (myonground == 1)
            {
                if (vara8)
                {
                    if (my_moto_speed <= 25)
                    {
                        my_moto_speed++;
                    }
                    else
                    {
                        my_moto_speed -= 2;
                        if (my_moto_speed < 0)
                            my_moto_speed = 0;
                        my_moto_bump_target = 30;
                        my_moto_do_bump = 1;
                    }
                }
                else if (varb0 && my_moto_speed > 0)
                {
                    my_moto_speed -= 2;
                    if (my_moto_speed < 0)
                        my_moto_speed = 0;
                    my_moto_bump_target = 30;
                    my_moto_do_bump = 1;
                }
                else if (varac)
                {
                    if (my_moto_speed < 40)
                        if (!my_not_on_water)
                        {
                            my_moto_bump_target = -30;
                            my_moto_bump_fast = 1;
                        }
                    my_moto_speed++;
                    if (my_moto_speed > 120)
                        my_moto_speed = 120;
                }
                else if (my_moto_speed > 0)
                    my_moto_speed--;
                if (my_moto_do_bump && (!varb0 || my_moto_speed == 0))
                {
                    my_moto_bump_target = 0;
                    my_moto_do_bump = 0;
                }
                if (varb4 && my_moto_speed == 0 && !varb0)
                {
                    int vard0;
                    if (!my_not_on_water)
                        my_moto_speed = -25;
                    else
                        my_moto_speed = -20;
                    vard0 = varc4;
                    varc4 = varbc;
                    varbc = vard0;
                }
            }
            if (my_moto_speed != 0 && myonground == 1)
            {
                if (!my_moto_bump)
                    if ((g_globalRandom & 15) == 14)
                        my_moto_bump_target = (my_moto_speed>>4)*((randomseed&3)-2);
            }
            if (my_moto_turb)
            {
                if (my_moto_turb <= 1)
                {
                    myhoriz = F16(100);
                    my_moto_turb = 0;
                    my_moto_bump_target = 0;
                    my_moto_bump = 0;
                }
                else
                {
                    myhoriz = F16(100+((g_globalRandom&15)-7));
                    my_moto_turb--;
                }
            }
            else if (my_moto_bump_target > my_moto_bump)
            {
                if (my_moto_bump_fast)
                    my_moto_bump += 6;
                else
                    my_moto_bump++;
                if (my_moto_bump_target < my_moto_bump)
                    my_moto_bump = my_moto_bump_target;
                myhoriz = F16(100+my_moto_bump/3);
            }
            else if (my_moto_bump_target < my_moto_bump)
            {
                if (my_moto_bump_fast)
                    my_moto_bump -= 6;
                else
                    my_moto_bump--;
                if (my_moto_bump_target > my_moto_bump)
                    my_moto_bump = my_moto_bump_target;
                myhoriz = F16(100+my_moto_bump/3);
            }
            else
            {
                my_moto_bump_target = 0;
                my_moto_bump_fast = 0;
            }
            if (my_moto_speed > 0 && myonground == 1 && (varbc || varc4))
            {
                short vard4, vard8, vardc, vare0;
                vard4 = my_moto_speed;
                vard8 = fix16_to_int(myang);
                if (varbc)
                    vardc = -10;
                else
                    vardc = 10;
                if (vardc < 0)
                    vare0 = 350;
                else
                    vare0 = -350;
                vard4 <<= 2;
                if (my_moto_do_bump)
                {
                    myvel.x += (vard4>>6)*(sintable[(vardc*-51+vard8+512)&2047]<<4);
                    myvel.y += (vard4>>6)*(sintable[(vardc*-51+vard8)&2047]<<4);
                    myang = F16((vard8-(vare0>>5))&2047);
                }
                else
                {
                    myvel.x += (vard4>>7)*(sintable[(vardc*-51+vard8+512)&2047]<<4);
                    myvel.y += (vard4>>7)*(sintable[(vardc*-51+vard8)&2047]<<4);
                    myang = F16((vard8-(vare0>>6))&2047);
                }
            }
            if (my_not_on_water)
                if (my_moto_speed > 50)
                    my_moto_speed -= (my_moto_speed>>1);
        }
    }

    int sectorLotag = sector[mycursectnum].lotag;
    int myclipdist = 64;
    int spriteNum = 0;

    if (RR)
    {
        if (sectorLotag == 867)
        {
            int spriteNum = headspritesect[mycursectnum];
            while (spriteNum >= 0)
            {
                int const nextSprite = nextspritesect[spriteNum];
                if (sprite[spriteNum].picnum == RRTILE380)
                    if (sprite[spriteNum].z - ZOFFSET3 < mypos.z)
                        sectorLotag = 2;
                spriteNum = nextSprite;
            }
        }

        if (sectorLotag == 848 && sector[mycursectnum].floorpicnum == WATERTILE2)
            sectorLotag = 1;

        if (sectorLotag == 857)
            myclipdist = 1;
        else
            myclipdist = 64;
    }

    uint8_t spritebridge = 0;

    int stepHeight, centerHoriz;
    int16_t   ceilingBunch, floorBunch;

    if (ud.noclip == 0 && (mycursectnum < 0 || mycursectnum >= MAXSECTORS || sector[mycursectnum].floorpicnum == MIRROR))
    {
        mypos.x = omypos.x;
        mypos.y = omypos.y;
    }
    else
    {
        omypos.x = mypos.x;
        omypos.y = mypos.y;
    }

    omyhoriz = myhoriz;
    omyhorizoff = myhorizoff;
    omypos.z = mypos.z;
    omyang = myang;

    int32_t floorZ, ceilZ, highZhit, lowZhit;
    if (!RR || myclipdist == 64)
        getzrange(&mypos, mycursectnum, &ceilZ, &highZhit, &floorZ, &lowZhit, 163, CLIPMASK0);
    else
        getzrange(&mypos, mycursectnum, &ceilZ, &highZhit, &floorZ, &lowZhit, 1, CLIPMASK0);
    
    int truecz, truefz;
#ifdef YAX_ENABLE
    getzsofslope_player(mycursectnum, mypos.x, mypos.y, &truecz, &truefz);
#else
    getzsofslope(psect, mypos.x, mypos.y, &truecz, &truefz);
#endif
    int const trueFloorZ    = truefz;
    int const trueFloorDist = klabs(mypos.z - trueFloorZ);

    if ((lowZhit & 49152) == 16384 && sectorLotag == 1 && trueFloorDist > PHEIGHT + ZOFFSET2)
        sectorLotag = 0;
    
    // calculates automatic view angle for playing without a mouse
    if (pPlayer->aim_mode == 0 && myonground && sectorLotag != ST_2_UNDERWATER
        && (sector[mycursectnum].floorstat & 2))
    {
        vec2_t const adjustedPlayer = { mypos.x + (sintable[(fix16_to_int(myang) + 512) & 2047] >> 5),
                                        mypos.y + (sintable[fix16_to_int(myang) & 2047] >> 5) };
        int16_t curSectNum = mycursectnum;

        updatesector(adjustedPlayer.x, adjustedPlayer.y, &curSectNum);

        if (curSectNum >= 0)
        {
            int const slopeZ = getflorzofslope(mycursectnum, adjustedPlayer.x, adjustedPlayer.y);
            if ((mycursectnum == curSectNum) ||
                (klabs(getflorzofslope(curSectNum, adjustedPlayer.x, adjustedPlayer.y) - slopeZ) <= ZOFFSET6))
                myhorizoff += fix16_from_int(mulscale16(trueFloorZ - slopeZ, 160));
        }
    }
    if (myhorizoff > 0)
    {
        myhorizoff -= ((myhorizoff >> 3) + fix16_one);
        myhorizoff = max(myhorizoff, 0);
    }
    else if (myhorizoff < 0)
    {
        myhorizoff += (((-myhorizoff) >> 3) + fix16_one);
        myhorizoff = min(myhorizoff, 0);
    }

    if (highZhit >= 0 && (highZhit&49152) == 49152)
    {
        highZhit &= (MAXSPRITES-1);

        if (sprite[highZhit].statnum == STAT_ACTOR && sprite[highZhit].extra >= 0)
        {
            highZhit = 0;
            ceilZ    = truecz;
        }
        if (RR)
        {
            if (sprite[highZhit].picnum == RRTILE3587)
            {
                if (!my_stairs)
                {
                    my_stairs = 10;
                    if (TEST_SYNC_KEY(playerBits, SK_JUMP) && (!RRRA || !pPlayer->on_motorcycle))
                    {
                        highZhit = 0;
                        ceilZ = pPlayer->truecz;
                    }
                }
                else
                    my_stairs--;
            }
        }
    }

    if (lowZhit >= 0 && (lowZhit&49152) == 49152)
    {
        int spriteNum = lowZhit&(MAXSPRITES-1);

        if ((sprite[spriteNum].cstat&33) == 33)
        {
            sectorLotag             = 0;
            spritebridge            = 1;
            //pPlayer->sbs            = spriteNum;
        }
        else if (!RRRA)
            goto check_enemy_sprite;

        if (RRRA)
        {
            if (pPlayer->on_motorcycle)
            {
                if (A_CheckEnemySprite(&sprite[spriteNum]))
                {
                    my_moto_speed -= my_moto_speed >> 4;
                }
            }
            if (pPlayer->on_boat)
            {
                if (A_CheckEnemySprite(&sprite[spriteNum]))
                {
                    my_moto_speed -= my_moto_speed >> 4;
                }
            }
            else
            {
check_enemy_sprite:
                if (A_CheckEnemySprite(&sprite[spriteNum]) && sprite[spriteNum].xrepeat > 24
                     && klabs(pSprite->z - sprite[spriteNum].z) < (84 << 8))
                {
                    // TX: I think this is what makes the player slide off enemies... might
                    // be a good sprite flag to add later.
                    // Helix: there's also SLIDE_ABOVE_ENEMY.
                    int spriteAng = getangle(sprite[spriteNum].x - mypos.x,
                                                sprite[spriteNum].y - mypos.y);
                    myvel.x -= sintable[(spriteAng + 512) & 2047] << 4;
                    myvel.y -= sintable[spriteAng & 2047] << 4;
                }
            }
        }
        if (RR)
        {
            if (sprite[spriteNum].picnum == RRTILE3587)
            {
                if (!my_stairs)
                {
                    my_stairs = 10;
                    if (TEST_SYNC_KEY(playerBits, SK_CROUCH) && (!RRRA || !pPlayer->on_motorcycle))
                    {
                        ceilZ = sprite[spriteNum].z;
                        highZhit = 0;
                        floorZ = sprite[spriteNum].z + ZOFFSET6;
                    }
                }
                else
                    my_stairs--;
            }
        }
    }
    
    int       velocityModifier = TICSPERFRAME;
    int       floorZOffset     = 40;
    int const playerShrunk     = (pSprite->yrepeat < (RR ? 8 : 32));

    if (pSprite->extra <= 0)
    {
        if (sectorLotag == ST_2_UNDERWATER)
        {
            if (pPlayer->on_warping_sector == 0)
            {
                if (klabs(mypos.z - floorZ) >(PHEIGHT>>1))
                    mypos.z += 348;
            }
            clipmove(&mypos, &mycursectnum,
                0, 0, 164, (4L<<8), (4L<<8), CLIPMASK0);
        }

        updatesector(mypos.x, mypos.y, &mycursectnum);
        pushmove(&mypos, &mycursectnum, 128L, (4L<<8), (20L<<8), CLIPMASK0);

        myhoriz = F16(100);
        myhorizoff = 0;

        goto ENDFAKEPROCESSINPUT;
    }

    if (pPlayer->on_crane >= 0)
        goto FAKEHORIZONLY;

    if (pPlayer->one_eighty_count < 0)
        myang += F16(128);

    if (sectorLotag == ST_2_UNDERWATER)
    {
        myjumpingcounter = 0;

        if (TEST_SYNC_KEY(playerBits, SK_JUMP))
        {
            myvel.z = max(min(-348, myvel.z - 348), -(256 * 6));
        }
        else if (TEST_SYNC_KEY(playerBits, SK_CROUCH))
        {
            myvel.z = min(max(348, myvel.z + 348), (256 * 6));
        }
        else
        {
            // normal view
            if (myvel.z < 0)
                myvel.z = min(0, myvel.z + 256);

            if (myvel.z > 0)
                myvel.z = max(0, myvel.z - 256);
        }

        if (myvel.z > 2048)
            myvel.z >>= 1;

        mypos.z += myvel.z;

        if (mypos.z > (floorZ-(15<<8)))
            mypos.z += ((floorZ-(15<<8))-mypos.z)>>1;

        if (mypos.z < ceilZ+ZOFFSET6)
        {
            mypos.z = ceilZ+ZOFFSET6;
            myvel.z = 0;
        }
    }
    else if (!RR && pPlayer->jetpack_on)
    {
        myonground = 0;
        myjumpingcounter = 0;
        myhardlanding = 0;

        if (pPlayer->jetpack_on < 11)
            mypos.z -= (pPlayer->jetpack_on<<7); //Goin up

        int const zAdjust = playerShrunk ? 512 : 2048;

        if (TEST_SYNC_KEY(playerBits, SK_JUMP))  // jumping, flying up
        {
            mypos.z -= zAdjust;
        }

        if (TEST_SYNC_KEY(playerBits, SK_CROUCH))  // crouching, flying down
        {
            mypos.z += zAdjust;
        }
        
        int const Zdiff = (playerShrunk == 0 && (sectorLotag == 0 || sectorLotag == ST_2_UNDERWATER)) ? 32 : 16;

        if (mypos.z > (floorZ - (Zdiff << 8)))
            mypos.z += ((floorZ - (Zdiff << 8)) - mypos.z) >> 1;

        if (mypos.z < (ceilZ + (18 << 8)))
            mypos.z = ceilZ + (18 << 8);
    }
    else
    {
        if (sectorLotag == ST_1_ABOVE_WATER && spritebridge == 0)
        {
            floorZOffset = playerShrunk ? 12 : 34;
        }
        if (mypos.z < (floorZ-(floorZOffset<<8)))  //falling
        {
            if ((!TEST_SYNC_KEY(playerBits, SK_JUMP) && !TEST_SYNC_KEY(playerBits, SK_CROUCH)) && myonground &&
                (sector[mycursectnum].floorstat & 2) && mypos.z >= (floorZ - (floorZOffset << 8) - ZOFFSET2))
                mypos.z = floorZ - (floorZOffset << 8);
            else
            {
                myonground = 0;
                
                if (RRRA && (pPlayer->on_motorcycle || pPlayer->on_boat) && floorZ - (floorZOffset << 9) > mypos.z)
                {
                    if (my_moto_on_ground)
                    {
                        my_moto_bump_target = 80;
                        my_moto_bump_fast = 1;
                        myvel.z -= g_spriteGravity*(my_moto_speed>>4);
                        my_moto_on_ground = 0;
                    }
                    else
                    {
                        myvel.z += g_spriteGravity-80+(120-my_moto_speed);
                    }
                }
                else
                    myvel.z += (g_spriteGravity + 80);

                if (myvel.z >= (4096 + 2048))
                    myvel.z = (4096 + 2048);

                if ((mypos.z + myvel.z) >= (floorZ - (floorZOffset << 8)) && mycursectnum >= 0)  // hit the ground
                {
                    if (sector[mycursectnum].lotag != ST_1_ABOVE_WATER)
                    {
                        if (RRRA)
                            my_moto_on_ground = 1;
                    }
                }
            }
        }

        else
        {
            if ((sectorLotag != ST_1_ABOVE_WATER && sectorLotag != ST_2_UNDERWATER) &&
                (myonground == 0 && myvel.z > (6144 >> 1)))
                myhardlanding = myvel.z>>10;
            myonground = 1;

            if (floorZOffset == 40)
            {
                //Smooth on the ground
                int Zdiff = ((floorZ - (floorZOffset << 8)) - mypos.z) >> 1;

                if (klabs(Zdiff) < 256)
                    Zdiff = 0;
                
                mypos.z += ((klabs(Zdiff) >= 256) ? (((floorZ - (floorZOffset << 8)) - mypos.z) >> 1) : 0);
                //myz += k; // ((fz-(i<<8))-myz)>>1;
                myvel.z -= 768; // 412;
                if (myvel.z < 0)
                    myvel.z = 0;
            }
            else if (myjumpingcounter == 0)
            {
                mypos.z += ((floorZ - (floorZOffset << 7)) - mypos.z) >> 1;  // Smooth on the water

                if (pPlayer->on_warping_sector == 0 && mypos.z > floorZ - ZOFFSET2)
                {
                    mypos.z = floorZ - ZOFFSET2;
                    myvel.z >>= 1;
                }
            }

            if (TEST_SYNC_KEY(playerBits, SK_CROUCH) && (!RRRA || !pPlayer->on_motorcycle))
                mypos.z += (2048+768);

            if (!TEST_SYNC_KEY(playerBits, SK_JUMP) && (!RRRA || !pPlayer->on_motorcycle) && myjumpingtoggle == 1)
                myjumpingtoggle = 0;
            else if (TEST_SYNC_KEY(playerBits, SK_JUMP) && (!RRRA || !pPlayer->on_motorcycle) && myjumpingtoggle == 0)
            {
                if (myjumpingcounter == 0)
                    if ((floorZ-ceilZ) > (56<<8))
                    {
                        myjumpingcounter = 1;
                        myjumpingtoggle = 1;
                    }
            }
            if (!RR && myjumpingcounter && !TEST_SYNC_KEY(playerBits, SK_JUMP))
                myjumpingcounter = 0;
        }

        if (myjumpingcounter)
        {
            if (!TEST_SYNC_KEY(playerBits, SK_JUMP) && (!RRRA || !pPlayer->on_motorcycle) && myjumpingtoggle == 1)
                myjumpingtoggle = 0;

            if (myjumpingcounter < (RR ? 768 : (1024+256)))
            {
                if (sectorLotag == ST_1_ABOVE_WATER && myjumpingcounter > 768)
                {
                    myjumpingcounter = 0;
                    myvel.z = -512;
                }
                else
                {
                    myvel.z -= (sintable[(2048-128+myjumpingcounter)&2047])/12;
                    myjumpingcounter += 180;
                    myonground = 0;
                }
            }
            else
            {
                myjumpingcounter = 0;
                myvel.z = 0;
            }
        }

        mypos.z += myvel.z;

        if (mypos.z < (ceilZ+ZOFFSET6))
        {
            myjumpingcounter = 0;
            if (myvel.z < 0)
                myvel.x = myvel.y = 0;
            myvel.z = 128;
            mypos.z = ceilZ+ZOFFSET6;
        }

    }

    if (pPlayer->fist_incs || pPlayer->transporter_hold > 2 || myhardlanding || pPlayer->access_incs > 0 ||
        pPlayer->knee_incs > 0 || (!RR && pPlayer->curr_weapon == TRIPBOMB_WEAPON &&
                                   pPlayer->kickback_pic > 1 && pPlayer->kickback_pic < 4))
    {
        velocityModifier = 0;
        myvel.x   = 0;
        myvel.y   = 0;
    }
    else if (pInput->q16avel)          //p->ang += syncangvel * constant
    {
        fix16_t const inputAng  = pInput->q16avel;

        myang += (sectorLotag == ST_2_UNDERWATER) ? fix16_mul(inputAng - (inputAng >> 3), fix16_from_int(ksgn(velocityModifier)))
                                                            : fix16_mul(inputAng, fix16_from_int(ksgn(velocityModifier)));
        
        myang &= 0x7FFFFFF;
    }

    if (myvel.x || myvel.y || pInput->fvel || pInput->svel)
    {
        if (RRRA)
        {
            if (spritebridge == 0 && myonground)
            {
                if (sectorLotag == ST_1_ABOVE_WATER)
                    my_not_on_water = 0;
                else if (pPlayer->on_boat)
                {
                    if (sectorLotag == 1234)
                        my_not_on_water = 0;
                    else
                        my_not_on_water = 1;
                }
                else
                    my_not_on_water = 1;
            }
        }
        if (pPlayer->jetpack_on == 0 && pPlayer->inv_amount[GET_STEROIDS] > 0 && pPlayer->inv_amount[GET_STEROIDS] < 400)
            velocityModifier <<= 1;

        myvel.x += ((pInput->fvel * velocityModifier) << 6);
        myvel.y += ((pInput->svel * velocityModifier) << 6);

        int playerSpeedReduction = 0;
        
        if (!RRRA && myonground && (TEST_SYNC_KEY(playerBits, SK_CROUCH)
         || (pPlayer->kickback_pic > 10 && pPlayer->curr_weapon == KNEE_WEAPON)))
            playerSpeedReduction = 0x2000;
        else if (sectorLotag == ST_2_UNDERWATER)
            playerSpeedReduction = 0x1400;

        myvel.x = mulscale16(myvel.x, pPlayer->runspeed - playerSpeedReduction);
        myvel.y = mulscale16(myvel.y, pPlayer->runspeed - playerSpeedReduction);

        if (RR)
        {
            if (RRRA)
            {
                if (sector[mycursectnum].floorpicnum == RRTILE7888)
                {
                    if (pPlayer->on_motorcycle && myonground)
                        my_moto_on_oil = 1;
                }
                else if (sector[mycursectnum].floorpicnum == RRTILE7889)
                {
                    if (pPlayer->on_motorcycle)
                    {
                        if (myonground)
                            my_moto_on_mud = 1;
                    }
                    else if (pPlayer->inv_amount[GET_BOOTS] <= 0)
                    {
                        myvel.x = mulscale16(myvel.x, pPlayer->runspeed);
                        myvel.y = mulscale16(myvel.y, pPlayer->runspeed);
                    }
                }
            }
            if (sector[mycursectnum].floorpicnum == RRTILE3073 || sector[mycursectnum].floorpicnum == RRTILE2702)
            {
                if (RRRA && pPlayer->on_motorcycle)
                {
                    if (myonground)
                    {
                        myvel.x = mulscale16(myvel.x, pPlayer->runspeed-0x1800);
                        myvel.y = mulscale16(myvel.y, pPlayer->runspeed-0x1800);
                    }
                }
                else if (pPlayer->inv_amount[GET_BOOTS] <= 0)
                {
                    myvel.x = mulscale16(myvel.x, pPlayer->runspeed-0x1800);
                    myvel.y = mulscale16(myvel.y, pPlayer->runspeed-0x1800);
                }
            }
        }

        if (klabs(myvel.x) < 2048 && klabs(myvel.y) < 2048)
            myvel.x = myvel.y = 0;

        if (playerShrunk)
        {
            myvel.x = mulscale16(myvel.x, pPlayer->runspeed - (pPlayer->runspeed >> 1) + (pPlayer->runspeed >> 2));
            myvel.y = mulscale16(myvel.y, pPlayer->runspeed - (pPlayer->runspeed >> 1) + (pPlayer->runspeed >> 2));
        }
    }

FAKEHORIZONLY:;
    stepHeight = (sectorLotag == ST_1_ABOVE_WATER || spritebridge == 1) ? pPlayer->autostep_sbw : pPlayer->autostep;
    
#ifdef YAX_ENABLE
    if (mycursectnum >= 0)
        yax_getbunches(mycursectnum, &ceilingBunch, &floorBunch);

    // This updatesectorz conflicts with Duke3D's way of teleporting through water,
    // so make it a bit conditional... OTOH, this way we have an ugly z jump when
    // changing from above water to underwater

    if ((mycursectnum >= 0 && !(sector[mycursectnum].lotag == ST_1_ABOVE_WATER && myonground && floorBunch >= 0))
        && ((floorBunch >= 0 && !(sector[mycursectnum].floorstat & 512))
            || (ceilingBunch >= 0 && !(sector[mycursectnum].ceilingstat & 512))))
    {
        mycursectnum += MAXSECTORS;  // skip initial z check, restored by updatesectorz
        updatesectorz(mypos.x, mypos.y, mypos.z, &mycursectnum);
    }
#endif
    clipmove(&mypos, &mycursectnum, myvel.x, myvel.y, 164, (4L << 8), stepHeight, CLIPMASK0);
    pushmove(&mypos, &mycursectnum, 164, (4L << 8), (4L << 8), CLIPMASK0);

    // This makes the player view lower when shrunk.  NOTE that it can get the
    // view below the sector floor (and does, when on the ground).
    if (pPlayer->jetpack_on == 0 && sectorLotag != ST_2_UNDERWATER && sectorLotag != ST_1_ABOVE_WATER && playerShrunk)
        mypos.z += ZOFFSET5;

    if (RR)
    {
        if ((spriteNum & 49152) == 32768)
        {
            int const wallNum = spriteNum&(MAXWALLS-1);
            if (RRRA && pPlayer->on_motorcycle)
            {
                int16_t var108, var10c;
                var108 = getangle(wall[wall[wallNum].point2].x-wall[wallNum].x,wall[wall[wallNum].point2].y-wall[wallNum].y);
                var10c = klabs(fix16_to_int(myang)-var108);
                if (var10c >= 441 && var10c <= 581)
                {
                    my_moto_speed = 0;
                }
                else if (var10c >= 311 && var10c <= 711)
                {
                    my_moto_speed -= (my_moto_speed>>1)+(my_moto_speed>>2);
                }
                else if (var10c >= 111 && var10c <= 911)
                {
                    my_moto_speed -= (my_moto_speed>>1);
                }
                else
                {
                    my_moto_speed -= (my_moto_speed>>3);
                }
            }
            else if (RRRA && pPlayer->on_boat)
            {
                short var114, var118;
                var114 = getangle(wall[wall[wallNum].point2].x-wall[wallNum].x,wall[wall[wallNum].point2].y-wall[wallNum].y);
                var118 = klabs(fix16_to_int(myang)-var114);
                if (var118 >= 441 && var118 <= 581)
                {
                    my_moto_speed = ((my_moto_speed>>1)+(my_moto_speed>>2))>>2;
                }
                else if (var118 >= 311 && var118 <= 711)
                {
                    my_moto_speed -= ((my_moto_speed>>1)+(my_moto_speed>>2))>>3;
                }
                else if (var118 >= 111 && var118 <= 911)
                {
                    my_moto_speed -= (my_moto_speed>>4);
                }
                else
                {
                    my_moto_speed -= (my_moto_speed>>6);
                }
            }
        }
        else if ((spriteNum & 49152) == 49152)
        {
            spriteNum &= (MAXSPRITES-1);
                
            if (RRRA && pPlayer->on_motorcycle)
            {
                if (A_CheckEnemySprite(&sprite[spriteNum]) || sprite[spriteNum].picnum == APLAYER)
                {
                    my_moto_speed -= my_moto_speed>>2;
                    my_moto_turb = 6;
                }
            }
            else if (RRRA && pPlayer->on_boat)
            {
                if (A_CheckEnemySprite(&sprite[spriteNum]) || sprite[spriteNum].picnum == APLAYER)
                {
                    my_moto_speed -= my_moto_speed>>2;
                    my_moto_turb = 6;
                }
            }
        }
    }

    centerHoriz = 0;
    if (TEST_SYNC_KEY(playerBits, SK_CENTER_VIEW) || myhardlanding)
        myreturntocenter = 9;

    if (TEST_SYNC_KEY(playerBits, SK_LOOK_UP))
    {
        myreturntocenter = 9;
        myhoriz += fix16_from_int(12<<(int)(TEST_SYNC_KEY(playerBits, SK_RUN)));
        centerHoriz++;
    }
    else if (TEST_SYNC_KEY(playerBits, SK_LOOK_DOWN))
    {
        myreturntocenter = 9;
        myhoriz -= fix16_from_int(12<<(int)(TEST_SYNC_KEY(playerBits, SK_RUN)));
        centerHoriz++;
    }
    else if (TEST_SYNC_KEY(playerBits, SK_AIM_UP))
    {
        myhoriz += fix16_from_int(6<<(int)(TEST_SYNC_KEY(playerBits, SK_RUN)));
        centerHoriz++;
    }
    else if (TEST_SYNC_KEY(playerBits, SK_AIM_DOWN))
    {
        myhoriz -= fix16_from_int(6<<(int)(TEST_SYNC_KEY(playerBits, SK_RUN)));
        centerHoriz++;
    }

    if (RR && kicked->recoil && kicked->kickback_pic == 0)
    {
        int delta = kicked->recoil >> 1;
        if (!delta) delta++;
        if (ahead)
            ahead->recoil -= delta;
        myhoriz -= F16(delta);
    }
    else if (myreturntocenter > 0 && !TEST_SYNC_KEY(playerBits, SK_LOOK_UP) && !TEST_SYNC_KEY(playerBits, SK_LOOK_DOWN))
    {
        myreturntocenter--;
        myhoriz += F16(33)-fix16_div(myhoriz, F16(3));
        centerHoriz++;
    }
    if (myhardlanding > 0)
    {
        myhardlanding--;
        myhoriz -= fix16_from_int(myhardlanding<<4);
    }

    myhoriz = fix16_clamp(myhoriz + pInput->q16horz, F16(HORIZ_MIN), F16(HORIZ_MAX));

    if (centerHoriz && (!ahead || !ahead->recoil))
    {
        if (myhoriz > F16(95) && myhoriz < F16(105)) myhoriz = F16(100);
        if (myhorizoff > F16(-5) && myhorizoff < F16(5)) myhorizoff = 0;
    }

    if (pPlayer->knee_incs > 0)
    {
        myhoriz -= F16(48);
        myreturntocenter = 9;
    }


ENDFAKEPROCESSINPUT:

    s_walkView.previousBob = s_walkView.bob;
    if (RR && !pPlayer->on_motorcycle && !pPlayer->on_boat && pPlayer->on_crane < 0 &&
        !pPlayer->sea_sick_stat && (unsigned)mycursectnum < (unsigned)numsectors)
    {
        int const lotag = sector[mycursectnum].lotag;
        s_walkView.sway = P_WalkSway(s_walkView.sway, s_walkView.stepDistance, myonground, s_walkView.counter);
        int const distance = ksqrt(uhypsq(mypos.x - startPos.x, mypos.y - startPos.y));
        if (myonground)
            s_walkView.counter += distance >> 1;
        if (lotag != ST_1_ABOVE_WATER && lotag != ST_2_UNDERWATER)
        {
            if (distance <= 16)
                s_walkView.bob = 0;
            else if (myonground)
            {
                s_walkView.phase = (s_walkView.phase + 52) & 2047;
                s_walkView.bob = P_WalkBob(distance, s_walkView.phase);
            }
        }
        s_walkView.stepDistance = distance;
    }

    // Under water and out at once (--zeroping environment): the water's
    // transports (an SE 7 in a sector of lotag 1 or 2, RRRA's 160 and 161) are
    // the world's (G_MoveTransports), so the view went on above the water, or
    // under it, until the match got there, and then jumped. The same steps as
    // P_Submerge and P_Emerge there, on the prediction's copy; the sounds and
    // the splash are the match's.
    if ((NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) && (unsigned)mycursectnum < (unsigned)numsectors && pPlayer->transporter_hold == 0
        && myjumpingcounter == 0 && !pPlayer->on_boat)
    {
        int const sectNum = mycursectnum, lotag = sector[sectNum].lotag;
        bool const water = lotag == ST_1_ABOVE_WATER || lotag == ST_2_UNDERWATER || (RRRA && (lotag == 160 || lotag == 161));
        for (int i = water ? headspritestat[STAT_TRANSPORT] : -1; i >= 0; i = nextspritestat[i])
        {
            if (SECT(i) != sectNum || OW(i) == i || (unsigned)OW(i) >= MAXSPRITES)
                continue;
            if (!T5(i))   // (not on the floor: none of the water's)
                break;
            int const other = sprite[OW(i)].sectnum;
            bool moved = false;
            if (lotag == ST_1_ABOVE_WATER && (mypos.z > sector[sectNum].floorz - (6 << 8) || pPlayer->on_motorcycle))
                mypos.z = sector[other].ceilingz + (7 << 8), moved = true;
            else if (lotag == ST_2_UNDERWATER && mypos.z < sector[sectNum].ceilingz + (6 << 8) && sprite[pPlayer->i].extra > 0)
                mypos.z = sector[other].floorz - (7 << 8), moved = true;
            else if (lotag == 160 && mypos.z > sector[sectNum].floorz - (48 << 8))
                mypos.z = sector[other].ceilingz + (7 << 8), moved = true;
            else if (lotag == 161 && mypos.z < sector[sectNum].ceilingz + (6 << 8) && sprite[pPlayer->i].extra > 0)
                mypos.z = sector[other].floorz - (49 << 8), moved = true;
            if (moved)
            {
                mypos.x += sprite[OW(i)].x - SX(i);
                mypos.y += sprite[OW(i)].y - SY(i);
                omypos = mypos;
                mycursectnum = other;
            }
            break;
        }
    }

    P_WeaponTickAhead(tick, mypos, mycursectnum, s_walkView.bob, myonground, myhorizoff, &myvel, &myang, &myhoriz);

    Net_PredictWhere(mypos, myang, myhoriz, at);

    pSprite->cstat = backcstat;
}

static void Net_RestartPrediction(void);

// Predicts this player's ticks as far as its own input goes.
void Net_DoPrediction(void)
{
    if (P_Spectates(myconnectindex))
        return;
    if (P_WeaponAheadStale())
    {
        NNB_PredictRestartFrom(&g_rrPredict, movefifoplc);
        Net_RestartPrediction();
    }
    NNB_PredictAdvance(&g_rrPredict, g_player[myconnectindex].movefifoend, Net_PredictTick);
    Net_CaptureAim(s_poseAim, g_rrPredict.cursor);
}

void Net_CorrectPrediction(void)
{
    if (numplayers < 2 || RR_DemoWatching() || P_Spectates(myconnectindex))
        return;

    DukePlayer_t *p = g_player[myconnectindex].ps;

    nnb_predictat_t actual;
    Net_PredictWhere(p->pos, p->q16ang, p->q16horiz, &actual);
    // (Always with --zeroping: the weapon is run ahead from what the match made of it.)
    bool replay = g_nnbZeroPing && Net_AsyncPlayer();
    if (!replay && g_rrPredict.cursor > movefifoplc && (unsigned)p->i < MAXSPRITES)
        for (bssize_t PLAYING_PLAYERS(i))
        {
            auto const *other = g_player[i].ps;
            if (i == myconnectindex || !other || other->dead_flag || (unsigned)other->i >= MAXSPRITES)
                continue;
            int const separation = (sprite[p->i].clipdist + sprite[other->i].clipdist) * 4;
            if (NNB_PredictContact(g_rrPredict, movefifoplc, other->pos.x, other->pos.y, other->pos.z,
                                   other->opos.x, other->opos.y, separation))
            {
                replay = true;
                break;
            }
        }
    if (!NNB_PredictCheck(&g_rrPredict, movefifoplc, &actual, replay))
        return;

    Net_RestartPrediction();
    Net_DoPrediction();
}

// From where the game has the player.
static void Net_RestartPrediction(void)
{
    s_poseAim = {};
    Net_CaptureAim(s_poseAim, g_rrPredict.cursor);
    DukePlayer_t *const p = g_player[myconnectindex].ps;

    if (!s_viewCorrected)
    {
        s_previousViewStart = omypos;
        s_previousViewEnd = mypos;
        s_previousTrain = mycursectnum == s_trainView.sectorId ? s_trainView : nnb_trainview_t{};
        s_previousViewTick = g_rrPredict.shown;   // (the cursor is the game's tick now)
        s_viewCorrected = true;
    }

    s_trainView = nnb_trainview_t::capture(p->cursectnum);
    Net_ResetWalkView(p);
    mypos = p->pos; omypos = p->opos, myvel = p->vel;
    myang = p->q16ang; omyang = p->oq16ang;
    mycursectnum = p->cursectnum;
    myhoriz = p->q16horiz; omyhoriz = p->oq16horiz;
    myhorizoff = p->q16horizoff; omyhorizoff = p->oq16horizoff;
    myjumpingcounter = p->jumping_counter;
    myjumpingtoggle = p->jumping_toggle;
    myonground = p->on_ground;
    myhardlanding = p->hard_landing;
    myreturntocenter = p->return_to_center;
    my_moto_speed = p->moto_speed;
    my_not_on_water = p->not_on_water;
    my_moto_on_ground = p->moto_on_ground;
    my_moto_do_bump = p->moto_do_bump;
    my_moto_bump_fast = p->moto_bump_fast;
    my_moto_on_oil = p->moto_on_oil;
    my_moto_on_mud = p->moto_on_mud;
    my_moto_bump = p->moto_do_bump;
    my_moto_bump_target = p->moto_bump_target;
    my_moto_turb = p->moto_turb;
    my_stairs = p->stairs;

    P_WeaponAheadStart();
}

static bool Net_PredictWalkView(DukePlayer_t const *p)
{
    if (!RR || numplayers < 2 || p != g_player[myconnectindex].ps || p->newowner >= 0 ||
        p->on_crane >= 0 || p->on_motorcycle || p->on_boat || p->sea_sick_stat || sprite[p->i].extra <= 0 ||
        (unsigned)mycursectnum >= (unsigned)numsectors)
        return false;
    int const lotag = sector[mycursectnum].lotag;
    return lotag != ST_1_ABOVE_WATER && lotag != ST_2_UNDERWATER;
}

int Net_PredictedWalkBob(int player, int ratio)
{
    auto const p = g_player[player].ps;
    if (Net_PredictWalkView(p))
        return s_walkView.previousBob + mulscale16(s_walkView.bob - s_walkView.previousBob, ratio);
    return p->opyoff + mulscale16(p->pyoff - p->opyoff, ratio);
}

int Net_PredictedWeaponSway(int player)
{
    auto const p = g_player[player].ps;
    return Net_PredictWalkView(p) ? s_walkView.sway : p->weapon_sway;
}

int Net_CameraRatio(int ratio)
{
    return NNB_PredictDrawRatio(s_cameraFraction, g_rrPredict.cursor, (int32_t)ototalclock, ratio);
}

void Net_EaseCamera(vec3_t *pos, int ratio, fix16_t &ang, fix16_t &horiz, int16_t &sect)
{
    double const now = timerGetClockSampleMs();
    auto const p = g_player[myconnectindex].ps;
    // What the correction moved (glue/nnbpredict.h): at the same tick, or at
    // the tick both have when the prediction took one more since (else a
    // tick of the player's own walking was taken for a correction).
    if (s_viewCorrected)
    {
        nnb_predictview_t b = { s_previousViewTick, { s_previousViewStart.x, s_previousViewStart.y, s_previousViewStart.z },
                                      { s_previousViewEnd.x, s_previousViewEnd.y, s_previousViewEnd.z } };
        if (mycursectnum == s_trainView.sectorId)
            s_previousTrain.align(b, s_trainView, g_rrPredict.cursor > movefifoplc ? &s_cameraAim : nullptr);
        nnb_predictview_t const a = { g_rrPredict.cursor, { omypos.x, omypos.y, omypos.z }, { mypos.x, mypos.y, mypos.z } };
        if (NNB_PredictEaseChange(&s_viewEase, now, &b, &a, ratio, 1024, 64 << 8,
                                  s_cameraFraction.sameInput((int32_t)movefifoplc)))
            viewtrace_correction(a.tick);
    }
    // RR moves both positions to the end of the train step, but keeps
    // the previous heading until another local input has been predicted.
    s_trainView.draw(sect, *pos, g_rrPredict.cursor > movefifoplc ? &ang : nullptr);
    if (Net_AheadDoorPosition(*pos, sect))
        NNB_PredictEaseStop(&s_viewEase);
    nnb_viewpath_t const path{pos->x, pos->y};
    NNB_PredictEase(&s_viewEase, now, nullptr, nullptr, 1024, 64 << 8, &pos->x, &pos->y, &pos->z);
    if (p->dead_flag || p->transporter_hold)
    {
        s_cameraGap = {};
        s_cameraAim = {};
    }
    else
    {
        NNB_PredictDrawAim(s_cameraAim, g_rrPredict.cursor, now, ratio, omyang, myang, omyhoriz + omyhorizoff,
                           myhoriz + myhorizoff, ang, horiz, s_poseAim.aim);
        bool liveMouse = false;
        if (s_poseAim.tick >= 0 && g_movesPerPacket == 1 && !(p->gm & (MODE_MENU | MODE_TYPE)) && !ud.pause_on
            && p->newowner < 0 && !p->on_motorcycle && !p->on_boat)
        {
            bool const turn = !BUTTON(gamefunc_Strafe) && !BUTTON(gamefunc_Dpad_Select) && !p->fist_incs &&
                              !myhardlanding && !p->access_incs && !p->knee_incs;
            bool const underwater = (unsigned)mycursectnum < MAXSECTORS && sector[mycursectnum].lotag == ST_2_UNDERWATER;
            liveMouse = NNB_DrawLocalMouse(s_cameraAim, s_poseAim.tick == g_player[myconnectindex].movefifoend,
                                           ratio, ud.config.MouseDeadZone, turn, underwater, ang, horiz);
        }
        static nnb_traingap_t trainGap;
        trainGap.carry(s_cameraGap, sect);
        NNB_PredictDrawGap(s_cameraGap, g_rrPredict.cursor, 1000. / REALGAMETICSPERSEC,
                           pos->x, pos->y, pos->z, ang, horiz, sect, !liveMouse, 0,
                           { (int32_t)movefifoplc, p->i, p->pos.x, p->pos.y, p->pos.z },
                           { mypos.x - (double)omypos.x, mypos.y - (double)omypos.y, ratio });
        path.clip(s_cameraGap, pos->x, pos->y, pos->z, sect, [&](auto block) {
            for (bssize_t PLAYING_PLAYERS(i))
            {
                auto const *other = g_player[i].ps;
                if (i != myconnectindex && other && !other->dead_flag && (unsigned)other->i < MAXSPRITES)
                    block(G_RRPlayerViewContact(i));
            }
        });
    }
    // Interpolate the authoritative side glance separately from local aim.
    // At level start one tick releases a quarter of the 512-unit offset.
    // A deliberate sideways look can add 152 units in a single tick.
    bool const glancing = BUTTON(gamefunc_Look_Left) || BUTTON(gamefunc_Look_Right);
    ang += s_cameraLook.draw(fix16_from_int(p->look_ang), now, 1000. / REALGAMETICSPERSEC, glancing ? F16(152) : F16(128));
    s_viewCorrected = false;
}

// NNBuild: one byte for each part of the state (see SyncNames), not one for
// all of it, so that a loss of sync names the part.
int g_numSyncBytes = 6;
char g_szfirstSyncMsg[MAXSYNCBYTES][60];
int g_foundSyncError = 0;
nnb_synccheck_t g_rrSync;   // glue/nnbsynccheck.h: the check every game uses
nnb_lag_t g_lag = { 1 };    // glue/nnblockstep.h: the buffer and clock of the lockstep loop

// Async netplay (glue/nnbasync.h), the default; --lockstep turns it off.
int32_t g_netAsyncMode = 1;
// A player's outgoing inputs, each sent as the change from the one before; the
// host decodes it against the newest input it had from that player
// (s_asyncInLast), since the tick inputs' row before may hold a stand-in.
static input_t s_asyncOutPrev, s_asyncOutCur;
// Host, for each player: its input numbering and lead, its newest input (also
// what a stand-in repeats), and what its late inputs did that no tick took yet.
static nnb_asyncin_t s_asyncIn[NNB_MAX_SLOTS];
static input_t s_asyncInLast[NNB_MAX_SLOTS], s_asyncInCarry[NNB_MAX_SLOTS];
static nnb_asyncbase_t s_asyncBase[NNB_MAX_SLOTS];   // what each tick's stand-in had (glue/nnbasync.h)
// Player: the host's reports of how early our inputs arrive, for our clock.
static nnb_asyncclock_t s_asyncClock;
// Player: its turning and walking the match has yet to use (glue/nnbasync.h).
static nnb_asyncowed_t s_asyncOwed;
static nnb_streamhost_t s_streamHost;
static nnb_streamplayer_t s_streamPlayer;
// What a late input carries (glue/nnbasync.h): turning, looking, walking.
struct Net_Owed
{
    enum { aimAxes = 2 };
    static int32_t get(input_t const &in, int k) { return k == 0 ? in.q16avel : k == 1 ? in.q16horz : k == 2 ? in.fvel : in.svel; }
    static void set(input_t &in, int k, int32_t v)
    {
        if (k == 0) in.q16avel = v;
        else if (k == 1) in.q16horz = v;
        else if (k == 2) in.fvel = NNB_AsyncClamp16(v);
        else in.svel = NNB_AsyncClamp16(v);
    }
};

// Whether this machine is a player in an async match (not the host).
bool Net_AsyncPlayer(void)
{
    return g_netAsyncMode && g_netClient && numplayers > 1 && myconnectindex != connecthead;
}

static void Net_CaptureAim(nnb_poseaim_t &pose, int32_t tick)
{
    if (!Net_AsyncPlayer())
    {
        pose = {};
        return;
    }
    NNB_AsyncCaptureAim(pose, s_asyncOwed, tick, g_player[myconnectindex].movefifoend, g_player[connecthead].movefifoend,
                        MOVEFIFOSIZ, [](int t) -> input_t const & { return inputfifo[t & (MOVEFIFOSIZ - 1)][myconnectindex]; },
                        Net_Owed{});
}

// Lag compensation (glue/nnbrewind.h). A player sees the others where they
// were some ticks ago, so a shot that hits at once, aimed dead on at a running
// player, was tried where that player no longer is. Every input says how many
// ticks old the view was that it was made in (input_t::rewind); every machine
// keeps where each player's sprite was at the start of the last ticks
// (Net_RewindRecord, once a tick); and for the length of a player's shot that
// hits at once the other players stand where that player saw them (A_Shoot).
// Every machine does the same from the same inputs.
//
// What is kept is the place of the player's sprite: the others are drawn from
// it and the shot is tried against it, and at the start of a tick it is where
// the player is (P_ProcessInput puts it there).
//
// The places kept are not part of a state: a machine that takes one keeps its
// own, which are the host's when it was in step, and after a few ticks in any
// case.
static nnb_rewind_t s_rewind;
static int32_t      s_rewindLead[NNB_MAX_SLOTS];   // host: how far ahead of its tick each player's last input came

// The host: what a player's input may claim. Its round trip time bounds it,
// and how far ahead of their ticks its inputs come.
static void Net_RewindBound(int32_t slot, input_t &in)
{
    ENetPeer const *const peer = (unsigned)slot < NNB_MAX_SLOTS ? g_netPlayerPeer[slot] : NULL;

    in.rewind = (uint8_t)(NNB_RewindAllowed(in.rewind & NNB_REWIND_BITS, peer ? (int)peer->roundTripTime : 0, REALGAMETICSPERSEC,
                                            s_rewindLead[slot], g_nnbNoLagComp != 0)
                          | (NNB_ZpMatchStamp() << NET_ZPMATCH_SHIFT));
}

// The fields of --zeroping the host stamped on an input (glue/nnbzpfields.h).
int Net_ZpMatchOf(input_t const &in) { return NNB_ZpMatchOf((uint32_t)in.rewind >> NET_ZPMATCH_SHIFT); }

// Whether player <p> can be hit now.
static bool Net_RewindAlive(int p)
{
    DukePlayer_t const *const ps = g_player[p].ps;

    if (!ps || (unsigned)ps->i >= MAXSPRITES || P_Spectates(p))
        return false;

    auto const &s = sprite[ps->i];
    return s.statnum != MAXSTATUS && s.extra > 0 && !ps->dead_flag && (unsigned)s.sectnum < (unsigned)numsectors;
}

// At the start of a tick, before it is counted: where everybody is.
void Net_RewindRecord(void)
{
    if (ud.multimode < 2)
        return;

    for (int TRAVERSE_CONNECT(p))
    {
        int const i = g_player[p].ps->i;

        if ((unsigned)i >= MAXSPRITES)
            continue;

        auto const &s = sprite[i];
        auto const at = NNB_TrainHistory(s.sectnum, s.xy, false);
        NNB_RewindRecord(&s_rewind, p, movefifoplc, at.x, at.y, s.z, s.sectnum, Net_RewindAlive(p), 1024);
    }
}

// How many ticks old the view was that player <playerNum> made the input of
// the tick being run in (as the host passed it on).
int Net_RewindAge(int playerNum)
{
    return (unsigned)playerNum < NNB_MAX_SLOTS && g_player[playerNum].inputBits ? g_player[playerNum].inputBits->rewind & NNB_REWIND_BITS : 0;
}

// Player <playerNum> shoots: the others go where it saw them. Returns how
// many were moved, listed in <out> for Net_RewindBack.
int Net_RewindOthers(int playerNum, net_rewound_t *out)
{
    if (ud.multimode < 2 || (unsigned)playerNum >= NNB_MAX_SLOTS)
        return 0;

    int const age = Net_RewindAge(playerNum);

    if (!age)
        return 0;

    // The tick being run is movefifoplc-1 (it is counted at its start), or
    // that of this player's own weapon ahead of the match (player.cpp).
    return Net_RewindOthersAt(playerNum, (g_weaponAhead ? P_WeaponAheadTick() : movefifoplc - 1) - age, out);
}

// The others where they stood at the start of tick <tick> (a projectile
// moved on by the shooter's lag takes each of its steps so, A_Shoot). Not in
// the match run ahead (net_ahead.cpp), whose places are not on record.
int Net_RewindOthersAt(int playerNum, int32_t tick, net_rewound_t *out)
{
    if (ud.multimode < 2 || (unsigned)playerNum >= NNB_MAX_SLOTS || g_nnbAhead)
        return 0;

    int n = 0;

    if (tick >= movefifoplc)
        return 0;

    for (int TRAVERSE_CONNECT(q))
    {
        if (q == playerNum || !Net_RewindAlive(q))
            continue;

        int const i = g_player[q].ps->i;
        auto const at = NNB_RewindAt(&s_rewind, q, tick);

        if (!at || (unsigned)at->sect >= (unsigned)numsectors)
            continue;

        out[n].spr = (int16_t)i;
        out[n].sect = sprite[i].sectnum;
        out[n].pos = sprite[i].xyz;
        n++;
        sprite[i].xy = NNB_TrainHistory(at->sect, { at->x, at->y }, true);
        sprite[i].z = at->z;

        if (at->sect != sprite[i].sectnum)
            changespritesect(i, at->sect);
    }

    return n;
}

void Net_RewindBack(net_rewound_t const *list, int n)
{
    for (int k = n - 1; k >= 0; k--)
    {
        int const i = list[k].spr;

        sprite[i].xyz = list[k].pos;

        if (sprite[i].sectnum != list[k].sect)
            changespritesect(i, list[k].sect);
    }
}

// Async host: what a late input did that its tick's stand-in did not, kept for
// the player's next tick: its turning and looking add up, and the buttons it
// pressed are pressed then (a weapon choice only if that tick makes none). The
// host already accounts for continuous fire with stand-ins. Only forward a
// new trigger press. (How old its view was is not kept: that is
// the next input's to say.)
#define RR_WEAPON_MASK (15u << SK_WEAPON_BITS)
static void Net_AsyncCarry(int32_t slot, input_t &carry, input_t const &late, int32_t tick)
{
    NNB_AsyncCarryLate(&s_asyncBase[slot], tick, NNB_ASYNC_OWED_N, late, Net_Owed{});   // (less what its stand-in walked)
    uint32_t const fire = 1u << SK_FIRE;
    uint32_t bits = (late.bits & ~fire) | (s_asyncBase[slot].pressedFire & fire);
    if (carry.bits & RR_WEAPON_MASK)
        bits &= ~RR_WEAPON_MASK;
    carry.bits |= bits;
    carry.extbits |= late.extbits;
}

static void Net_AsyncTakeCarry(int slot, input_t &in, input_t &carry)
{
    NNB_AsyncTakeCarry(&s_asyncBase[slot], NNB_ASYNC_OWED_N, in, Net_Owed{});
    uint32_t bits = carry.bits;
    if (in.bits & RR_WEAPON_MASK)
        bits &= ~RR_WEAPON_MASK;
    in.bits |= bits;
    in.extbits |= carry.extbits;
    carry = {};
}

// Missing input retains the game's held movement and buttons. The shared
// stand-in records any extrapolated turn before late input is applied.
static void Net_AsyncStandIn(int32_t slot, input_t &in, int32_t tick)
{
    if (NNB_AsyncStandInHolds(&s_asyncIn[slot]))
    {
        in = s_asyncInLast[slot];
        in.bits &= ~NNB_AsyncUnheldFire(s_asyncBase[slot], s_asyncIn[slot].missing);
        in.q16avel = in.q16horz = 0;
    }
    else
        in = {};
    NNB_AsyncStandInMade(&s_asyncBase[slot], tick, NNB_ASYNC_OWED_N, in, Net_Owed{}, 2, s_asyncIn[slot].missing);
    Net_AsyncTakeCarry(slot, in, s_asyncInCarry[slot]);
    Net_RewindBound(slot, in);
}

// Async host: a player's input came. It fills its own tick if that is still
// to be sent (inputs come in order: the player's next row), and is otherwise
// carried into the next one.
static void Net_StreamHeard(int slot, bool newcomer);
static void Net_AsyncReceive(int32_t slot, input_t const &in)
{
    Net_StreamHeard(slot, false);   // (the state stream: a newcomer is in)
    NNB_AsyncObserveInput(&s_asyncBase[slot], s_asyncIn[slot].next, in, Net_Owed{}, in.bits & (1u << SK_FIRE));
    s_asyncInLast[slot] = in;
    int32_t const n = NNB_AsyncArrived(&s_asyncIn[slot], movefifosendplc);
    s_rewindLead[slot] = n - movefifosendplc;
    if (n < g_player[slot].movefifoend)
    {
        s_asyncIn[slot].late++;
        Net_AsyncCarry(slot, s_asyncInCarry[slot], in, n);
        return;
    }
    input_t &row = inputfifo[g_player[slot].movefifoend & (MOVEFIFOSIZ - 1)][slot];
    row = in;
    Net_AsyncTakeCarry(slot, row, s_asyncInCarry[slot]);
    Net_RewindBound(slot, row);
    g_player[slot].movefifoend++;
}

static int crctable[256];
#include "nnbsynccrc.h"
#define updatecrc(dcrc,xz) NNB_SYNC_UPDATECRC(crctable, dcrc, xz)

void initsynccrc(void)
{
    NNB_SyncCrcInit(crctable);
}

char Net_PlayerSync(void)
{
    uint16_t crc = 0;
    DukePlayer_t *pp;

    for(int TRAVERSE_CONNECT(i))
    {
        pp = g_player[i].ps;
        updatecrc(crc, pp->pos.x & 255);
        updatecrc(crc, pp->pos.y & 255);
        updatecrc(crc, pp->pos.z & 255);
        updatecrc(crc, pp->q16ang & 255);
    }

    return ((char) crc & 255);
}

char Net_PlayerSync2(void)
{
    int j, nextj;
    uint16_t crc = 0;
    DukePlayer_t *pp;
    spritetype *spr;

    for (int TRAVERSE_CONNECT(i))
    {
        pp = g_player[i].ps;

        updatecrc(crc, pp->q16horiz & 255);
        updatecrc(crc, ((unsigned)pp->i < MAXSPRITES ? sprite[pp->i].extra : 0) & 255);   // a dedicated host has no sprite
        updatecrc(crc, pp->bobcounter & 255);
    }

    for (int TRAVERSE_SPRITE_STAT(headspritestat[STAT_PLAYER], j, nextj))
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return ((char) crc & 255);
}

char Net_ActorSync(void)
{
    uint16_t crc = 0;
    int nextj;
    spritetype *spr;

    for (int TRAVERSE_SPRITE_STAT(headspritestat[STAT_ACTOR], j, nextj))
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->lotag) & 255);
        updatecrc(crc, (spr->hitag) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    for (int TRAVERSE_SPRITE_STAT(headspritestat[STAT_ZOMBIEACTOR], j, nextj))
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->lotag) & 255);
        updatecrc(crc, (spr->hitag) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return ((char) crc & 255);
}

char Net_WeaponSync(void)
{
    uint16_t crc = 0;
    int nextj;
    spritetype *spr;

    for (int TRAVERSE_SPRITE_STAT(headspritestat[STAT_PROJECTILE], j, nextj))
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return ((char) crc & 255);
}

char Net_MapSync(void)
{
    uint16_t crc = 0;
    int nextj;
    spritetype *spr;
    walltype *wal;
    sectortype *sect;

    for (int TRAVERSE_SPRITE_STAT(headspritestat[STAT_EFFECTOR], j, nextj))
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
        updatecrc(crc, (spr->lotag) & 255);
        updatecrc(crc, (spr->hitag) & 255);
    }

    // NNBuild: the level's walls and sectors only. (This read one entry past
    // the end of each array too: what an earlier map or a joiner's saved game
    // left there, which differs between machines that agree on the level.)
    for (int j=numwalls-1;j>=0;j--)
    {
        wal = &wall[j];
        updatecrc(crc, (wal->x) & 255);
        updatecrc(crc, (wal->y) & 255);
    }

    for (int j=numsectors-1;j>=0;j--)
    {
        sect = &sector[j];
        updatecrc(crc, (sect->floorz) & 255);
        updatecrc(crc, (sect->ceilingz) & 255);
    }

    return ((char) crc & 255);
}

char Net_RandomSync(void)
{
    unsigned short crc = 0;

    updatecrc(crc, randomseed & 255);
    updatecrc(crc, (randomseed >> 8) & 255);
    updatecrc(crc, g_globalRandom & 255);
    updatecrc(crc, (g_globalRandom >> 8) & 255);

    if (g_numSyncBytes == 1)
    {
        updatecrc(crc,Net_PlayerSync() & 255);
        updatecrc(crc,Net_PlayerSync2() & 255);
        updatecrc(crc,Net_WeaponSync() & 255);
        updatecrc(crc,Net_ActorSync() & 255);
        updatecrc(crc,Net_MapSync() & 255);
    }

    return ((char) crc & 255);
}

const char *SyncNames[] =
{
    "Net_CheckRandomSync",
    "Net_CheckPlayerSync",
    "Net_CheckPlayerSync2",
    "Net_CheckWeaponSync",
    "Net_CheckActorSync",
    "Net_CheckMapSync",
    NULL
};

// NNBuild: the same parts in plain words, for the log.
static const char *const SyncParts[] =
{
    "the random numbers",
    "the players (position, angle)",
    "the players (view, health, sprites)",
    "the projectiles",
    "the enemies",
    "the level (effects, walls, floors)",
};

static char(*SyncFunc[MAXSYNCBYTES + 1])(void) =
{
    Net_RandomSync,
    Net_PlayerSync,
    Net_PlayerSync2,
    Net_WeaponSync,
    Net_ActorSync,
    Net_MapSync,
    NULL
};

// Written to the log the first time each part differs. With a host, its
// state repairs the player's within moments (state sync) and the match plays
// on: the line is a warning then. Without one the match is lost.
static void Net_SyncReport(nnb_synccheck_t *, int sb, int i, int32_t tick, uint32_t, uint32_t)
{
    char text[200];
    Bsnprintf(text, sizeof(text), "Out of sync: %s differ between player %d (%s) and the host at tick %d",
              (unsigned)sb < ARRAY_SIZE(SyncParts) ? SyncParts[sb] : "the state", i,
              (unsigned)i < NNB_MAX_SLOTS ? g_player[i].user_name : "?", tick);
    if (Net_ResyncApplies())
        LOG_F(WARNING, "%s", text);
    else
        LOG_F(ERROR, "%s", text);
}

static void Net_SyncReset(void)
{
    // One byte a part, at most four ticks a packet, every tick.
    NNB_SyncSetup(&g_rrSync, g_numSyncBytes, 1, 4, 1, SyncNames);
    memset(&g_szfirstSyncMsg, 0, sizeof(g_szfirstSyncMsg));
    g_foundSyncError = 0;
}

// The checks of every tick start again at tick <start> (a newcomer taken in
// while the match runs: they start a while after it, as after a restart).
static void Net_SyncResetAt(int32_t start)
{
    Net_SyncReset();
    NNB_SyncReset(&g_rrSync, start);
}

// The check values of the state this machine holds now.
static void Net_SyncValuesNow(uint32_t *values)
{
    for (int i = 0; i < g_rrSync.count && SyncFunc[i]; i++)
        values[i] = (uint8_t)(*SyncFunc[i])();
}

void Net_GetSyncStat(void)
{
    if (numplayers < 2 || RR_DemoWatching())
        return;
    if (!g_rrSync.count)
        Net_SyncReset();
    // Tagged with the tick, which every machine agrees on.
    uint32_t values[NNB_SYNC_MAXCHECKS];
    Net_SyncValuesNow(values);
    NNB_SyncRecord(&g_rrSync, movefifoplc, values, Net_SyncReport);
}

////////////////////////////////////////////////////////////////////////
//
// Sync Message print
//
////////////////////////////////////////////////////////////////////////


void Net_DisplaySyncMsg(void)
{
    int i, j;
    static unsigned int moveCount = 0;
    extern unsigned int g_moveThingsCount;

//    if (!SyncPrintMode)
//        return;

    if (numplayers < 2)
        return;

    // NNBuild: with a host, a difference is repaired from the host's state
    // within moments (state sync): it is in the log, and nothing is shown.
    // Only when the host's state could not be used again and again is the
    // match as lost as it was before.
    if (Net_ResyncApplies() && !Net_ResyncGaveUp())
        return;

    for (i = 0; i < g_numSyncBytes; i++)
    {
        // syncstat is NON 0 - out of sync
        if (g_rrSync.differs[i])
        {
            if (g_numSyncBytes > 1)
            {
                Bsprintf(tempbuf, "Out Of Sync - %s", SyncNames[i]);
                printext256(4L, 100L + (i * 8), 31, 1, tempbuf, 0);
            }

            if (!g_foundSyncError && g_szfirstSyncMsg[i][0] == '\0')
            {
                // g_foundSyncError one so test all of them and then never test again
                g_foundSyncError = 1;

                // save off loop count
                moveCount = g_moveThingsCount;

                for (j = 0; j < g_numSyncBytes; j++)
                {
                    if (g_rrSync.differs[j] && g_szfirstSyncMsg[j][0] == '\0')
                    {
                        Bsprintf(tempbuf, "Out Of Sync (%s) - Please restart game", SyncNames[j]);
                        Bstrcpy(g_szfirstSyncMsg[j], tempbuf);
                    }
                }
            }
        }
    }

    // print out the g_szfirstSyncMsg message you got
    for (i = 0; i < g_numSyncBytes; i++)
    {
        if (g_szfirstSyncMsg[i][0] != '\0')
        {
            if (g_numSyncBytes > 1)
            {
                Bsprintf(tempbuf, "FIRST %s", g_szfirstSyncMsg[i]);
                printext256(4L, 44L + (i * 8), 31, 1, tempbuf, 0);
                Bsprintf(tempbuf, "moveCount %d",moveCount);
                printext256(4L, 52L + (i * 8), 31, 1, tempbuf, 0);
            }
            else
            {
                printext256(4L,100L,31,0,g_szfirstSyncMsg[i],0);
            }
        }
    }

//    if (syncstate != 0)
//        printext256(68L, 92L, 1, 31, "Missed Network packet!", 0);
}


// This machine's sync values, at the end of an input packet.
static void Net_PutSyncInfo(nnb_writer_t *w)
{
    if (!g_rrSync.count)
        Net_SyncReset();
    if (!w->ok || w->len + NNB_SyncPackMax(&g_rrSync) > w->cap)
    {
        w->ok = false;
        return;
    }
    w->len += NNB_SyncPack(&g_rrSync, w->buf + w->len);
}

// The rest of an input packet: the sender's sync values.
static void Net_GetSyncInfo(nnb_reader_t *r, int otherconnectindex)
{
    if (!g_rrSync.count)
        Net_SyncReset();
    // Only while playing and from a player in the match (one who has just quit
    // may still have a packet on its way).
    char found = 0;
    for (int TRAVERSE_CONNECT(i))
        if (otherconnectindex == i && g_player[i].playerquitflag)
            found = 1;
    int left = 0;
    const uint8_t *const p = NNB_GetRest(r, &left);
    if (left > 0)
        NNB_SyncUnpack(&g_rrSync, otherconnectindex, p, left, ready2send && found, Net_SyncReport);
}

// An input as it travels: only what changed since the one before. Two bytes
// of flags say which parts follow (1 fvel, 2 svel, 4 q16avel, 8..64 the four
// bytes of bits, 128 q16horz, 256 extbits, 512 rewind); the parts follow in
// that order.
static uint32_t Net_InputChanges(const input_t &n, const input_t &o)
{
    uint32_t l = 0;
    if (n.fvel != o.fvel) l |= 1;
    if (n.svel != o.svel) l |= 2;
    if (n.q16avel != o.q16avel) l |= 4;
    if ((n.bits^o.bits)&0x000000ff) l |= 8;
    if ((n.bits^o.bits)&0x0000ff00) l |= 16;
    if ((n.bits^o.bits)&0x00ff0000) l |= 32;
    if ((n.bits^o.bits)&0xff000000) l |= 64;
    if (n.q16horz != o.q16horz) l |= 128;
    if (n.extbits != o.extbits) l |= 256;
    if (n.rewind != o.rewind) l |= 512;
    return l;
}

static void Net_PutInputChanges(nnb_writer_t *w, const input_t &n, uint32_t l)
{
    if (l&1)   NNB_Put16(w, (uint16_t)n.fvel);
    if (l&2)   NNB_Put16(w, (uint16_t)n.svel);
    if (l&4)   NNB_Put32(w, (uint32_t)n.q16avel);
    if (l&8)   NNB_Put8(w, n.bits);
    if (l&16)  NNB_Put8(w, n.bits >> 8);
    if (l&32)  NNB_Put8(w, n.bits >> 16);
    if (l&64)  NNB_Put8(w, n.bits >> 24);
    if (l&128) NNB_Put32(w, (uint32_t)n.q16horz);
    if (l&256) NNB_Put8(w, (uint8_t)n.extbits);
    if (l&512) NNB_Put8(w, n.rewind);
}

// Onto <n>, which holds the input before.
static void Net_GetInputChanges(nnb_reader_t *r, input_t *n, uint32_t l)
{
    if (l&1)   n->fvel = (int16_t)NNB_Get16(r);
    if (l&2)   n->svel = (int16_t)NNB_Get16(r);
    if (l&4)   n->q16avel = (fix16_t)NNB_Get32(r);
    if (l&8)   n->bits = (n->bits&0xffffff00) | (uint32_t)NNB_Get8(r);
    if (l&16)  n->bits = (n->bits&0xffff00ff) | ((uint32_t)NNB_Get8(r) << 8);
    if (l&32)  n->bits = (n->bits&0xff00ffff) | ((uint32_t)NNB_Get8(r) << 16);
    if (l&64)  n->bits = (n->bits&0x00ffffff) | ((uint32_t)NNB_Get8(r) << 24);
    if (l&128) n->q16horz = (fix16_t)NNB_Get32(r);
    if (l&256) n->extbits = (int8_t)NNB_Get8(r);
    if (l&512) n->rewind = NNB_Get8(r);
}


void Net_ClearFIFO(void)
{
    int i = 0;

    s_joinViewTick = -1;
    Net_SyncReset();

    NNB_LagReset(&g_lag);
    movefifoplc = movefifosendplc = 0;
    s_cameraGap = {};
    s_poseAim = {};
    s_cameraAim = {};
    s_cameraFraction = {};
    s_cameraLook = {};
    NNB_PredictReset(&g_rrPredict, 0);
    avgfvel = avgsvel = avgavel = avghorz = avgbits = avgextbits = 0;

    // Async: inputs are numbered from 0 again, each player's first one
    // encoded and decoded against the same zeroed base.
    s_asyncOutPrev = s_asyncOutCur = {};
    for (int p = 0; p < NNB_MAX_SLOTS; p++)
    {
        NNB_AsyncInReset(&s_asyncIn[p]);
        s_asyncInLast[p] = s_asyncInCarry[p] = {};
        NNB_AsyncBaseReset(&s_asyncBase[p]);
    }
    NNB_AsyncClockReset(&s_asyncClock);
    timerSlewClockStop();   // and a move of the input clock still being made
    NNB_AsyncOwedReset(&s_asyncOwed);

    // And where everybody was (lag compensation).
    NNB_RewindReset(&s_rewind);
    Bmemset(s_rewindLead, 0, sizeof(s_rewindLead));

    for (; i < NNB_MAX_SLOTS; i++)
    {
        Bmemset(&g_player[i].movefifoend, 0, sizeof(g_player[i].movefifoend));
    }

    // The count of ticks starts again: a state on its way is of the old count.
    Net_ResyncNewCount();
}

// What "go" says. (The weapon choices of the players, which only the joining
// player needs, travel in the state.)
struct netjoingo_t
{
    int32_t       slot;
    uint32_t      roster;  // the players after the join, one bit a slot
    netjoininfo_t info;
    // The match does not stop (async): the newcomer comes in at <tick>, when
    // every machine has <ready> ready barriers behind it. To the newcomer the
    // "go" also carries every other player's input of the tick before (base).
    int32_t       tick;
    uint8_t       noStop;
    int32_t       ready;
};
// Inputs include each newcomer from its announced tick, even if a
// client still has several spawns to simulate in Net_LateJoinBeforeTick.
static nnb_pendingjoins_t<netjoingo_t, NNB_MAX_SLOTS> s_admissions;

static bool Net_InList(int p)
{
    for (int TRAVERSE_CONNECT(i))
        if (i == p)
            return true;
    return false;
}

// Whose inputs the host's tick inputs of <tick> hold, the host's own among
// them (in the order of the places, as the list of players is).
static bool Net_InTicks(int p, int32_t tick)
{
    if (Net_InList(p))
        return g_player[p].playerquitflag != 0;
    auto const *go = s_admissions.find(p);
    return go && tick >= go->tick;
}

// Every machine: from tick <tick> on, the host's tick inputs carry the input of
// the newcomer in <slot>, each as the change from the one before; the one of
// the tick before is zero for it everywhere. The host numbers its inputs from
// <tick>.
static void Net_StartSlotInputs(int slot, int32_t tick)
{
    inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)][slot] = {};
    g_player[slot].movefifoend = tick;
    NNB_AsyncInReset(&s_asyncIn[slot]);
    s_asyncIn[slot].next = tick;
    s_asyncInLast[slot] = s_asyncInCarry[slot] = {};
    NNB_AsyncBaseReset(&s_asyncBase[slot]);
    s_rewindLead[slot] = 0;
}

// The host hands out tick movefifosendplc: every player's input for it.
static void Net_MasterSendTick(void)
{
    input_t *osyn, *nsyn;

    osyn = (input_t *)&inputfifo[(movefifosendplc-1)&(MOVEFIFOSIZ-1)][0];
    nsyn = (input_t *)&inputfifo[(movefifosendplc)&(MOVEFIFOSIZ-1)][0];

    //MASTER -> SLAVE packet
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_MASTER_TO_SLAVE);

    //Fix timers and buffer/jitter value
    // Async: how early each player's inputs arrive (its lead), for its clock.
    if (NNB_AsyncReportDue(movefifosendplc, TIMERUPDATESIZ, g_netAsyncMode))
    {
        static int const asyncLog = getenv("NNB_ASYNCLOG") ? 1 : 0;   // testing aid
        for (int i = 0; i < NNB_MAX_SLOTS; i++)
            if (i != connecthead && Net_InTicks(i, movefifosendplc))
            {
                if (asyncLog && g_netAsyncMode)
                    LOG_F(INFO, "async: tick %d player %d lead %d late %d stand-ins %d", (int)movefifosendplc, i,
                          (int)NNB_AsyncLeadByte(&s_asyncIn[i]), (int)s_asyncIn[i].late, (int)s_asyncIn[i].standins);
                NNB_Put8(&w, g_netAsyncMode ? NNB_AsyncLeadByte(&s_asyncIn[i]) : NNB_LagReport(&g_lag, i));
                NNB_AsyncNewReport(&s_asyncIn[i]);
            }

        NNB_LagClearMins(&g_lag);
    }

    // The flags of every player in the match first, then what changed.
    uint32_t changes[NNB_MAX_SLOTS];
    bool inTick[NNB_MAX_SLOTS];
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        inTick[i] = Net_InTicks(i, movefifosendplc);
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
    {
        if (!inTick[i]) continue;
        changes[i] = Net_InputChanges(nsyn[i], osyn[i]);
        NNB_Put16(&w, changes[i]);
    }
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
    {
        if (!inTick[i]) continue;
        Net_PutInputChanges(&w, nsyn[i], changes[i]);
    }

    Net_PutSyncInfo(&w);
    int const j = w.len;

    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        if (i != connecthead && inTick[i])
        {
            Net_SendPacket(i,packbuf,j);
            if (TEST_SYNC_KEY(nsyn[i].bits,SK_GAMEQUIT))
                g_player[i].playerquitflag = 0;
        }

    movefifosendplc += g_movesPerPacket;
}

// The host hands out the inputs of every tick it has all players' inputs for.
static nnbots::Interest RR_BotInterest(int n)
{
    using namespace nnbots;
    auto const &s = sprite[n];
    if (!(s.cstat & 32768) && dukeLiveBomb(s)) return Blast;
    if (s.statnum == STAT_PROJECTILE) return Projectile;
    if (s.statnum == STAT_TRANSPORT) return dukeTransport(n);
    if (dukeBreakableSprite(s)) return Breakable;
    if ((s.cstat & 32768) || !s.xrepeat || !s.yrepeat || s.statnum == STAT_PLAYER) return Ignore;
    if (s.extra > 0 && (s.statnum == STAT_ACTOR || s.statnum == STAT_ZOMBIEACTOR) && A_CheckEnemySprite(&s))
        return Enemy;
    if (s.picnum == SEENINE) return dukeCharge(s);
    if (dukeDoorSwitch(n, g_animWallCnt, !RR)) return DoorSwitch;
    return dukeItem(s.picnum);
}

static void RR_BotInput(int slot, input_t *input)
{
    using namespace nnbots;
    *input = {};
    World w = {};
    w.hz = REALGAMETICSPERSEC;
    w.height = PHEIGHT;
    w.wallDistance = 164;  // P_ProcessInput
    w.headroom = 4 << 8;
    w.rules = GTFLAGS(GAMETYPE_COOP) ? Cooperative : GTFLAGS(GAMETYPE_TDM) ? TeamDeathmatch : Deathmatch;
    w.interest = RR_BotInterest;
    w.card = dukeCard;
    w.propRadius = [](int n) {
        int const tile = sprite[n].picnum;
        if (tile == SEENINE || tile == OOZFILTER) return g_seenineRadius;
        if (tile == EXPLODINGBARREL) return g_pipebombRadius;
        return 0;
    };
    w.hurtsFeet = [](int s) { return sector[s].floorpicnum == FLOORSLIME; };
    w.underwater = [](int s) { return sector[s].lotag == ST_2_UNDERWATER; };
    w.softLanding = [](int s) { return sector[s].lotag == ST_1_ABOVE_WATER; };
    w.breakable = dukeBreakable;
    w.lift = dukeLift;
    w.passage = dukePassage;
    w.wallSwitch = dukeWallSwitch;
    w.danger = [](int s) {
        int f = sector[s].floorpicnum;
        return (uint16_t)sector[s].lotag >= 65534 || dukeLocked(s) || f == HURTRAIL || f == FLOORPLASMA;
    };
    for (int TRAVERSE_CONNECT(i))
    {
        if ((i == connecthead && RR_ScoreHostHeadless()) || !g_player[i].playerquitflag) continue;
        auto const *p = g_player[i].ps;
        if (!p || (unsigned)p->i >= MAXSPRITES) continue;
        dukePlayer(w, slot, i, p);
        if (i != slot) continue;
        auto &a = w.players[i];
        if (p->inv_amount[GET_STEROIDS] == 400) a.combatItem = SK_STEROIDS;
        a.keys = RR ? ((p->keys[1] ? 1 : 0) | (p->keys[2] ? 2 : 0) | (p->keys[3] ? 4 : 0)) : p->got_access;
        int weapon = p->curr_weapon;
        if (weapon == KNEE_WEAPON || weapon == SLINGBLADE_WEAPON) a.style = Melee;
        else if (weapon == SHOTGUN_WEAPON) a.style = Shotgun;
        else if (weapon == CHAINGUN_WEAPON) a.style = Automatic;
        else if (weapon == RPG_WEAPON || weapon == HANDBOMB_WEAPON || weapon == DEVISTATOR_WEAPON)
        {
            a.style = Explosive;
            a.speed = 644;
        }
        dukeWeapon(a, weapon, [&](int k) {
            return (unsigned)k < MAX_WEAPONS && (p->gotweapon & BIT(k)) && p->ammo_amount[k] > 0;
        });
    }
    dukeInput(w.players[slot], think(w, slot), g_player[slot].ps, input);
}

static void Net_MasterSendTicks(void)
{
    // NNBuild: a player whose connection ended leaves the match at the next
    // tick that goes out. The host writes that player's input for the tick
    // itself, with the "quit" bit; every machine takes the player out of the
    // game when it runs the tick (Net_PlayerLeaves).
    for (int TRAVERSE_CONNECT(i))
    {
        if (!s_quitPending[i] || !g_player[i].playerquitflag)
            continue;

        input_t &quit = inputfifo[movefifosendplc&(MOVEFIFOSIZ-1)][i];
        quit = {};
        quit.bits = 1u << SK_GAMEQUIT;
        g_player[i].movefifoend = movefifosendplc+1;
        s_quitPending[i] = 0;
    }

    // Async (glue/nnbasync.h): never wait for a player. The ticks go at the
    // pace of our own input; a player whose input for a tick is not here gets
    // a stand-in, and its input, when it comes, fills no later tick.
    if (g_netAsyncMode)
    {
        while (g_player[myconnectindex].movefifoend > movefifosendplc)
        {
            for (int i = 0; i < NNB_MAX_SLOTS; i++)
            {
                if (!Net_InTicks(i, movefifosendplc))
                    continue;
                while (g_player[i].movefifoend <= movefifosendplc)
                {
                    Net_AsyncStandIn(i, inputfifo[g_player[i].movefifoend & (MOVEFIFOSIZ - 1)][i], g_player[i].movefifoend);
                    g_player[i].movefifoend++;
                }
            }
            Net_MasterSendTick();
        }
        return;
    }

    //This allows allow packet resends
    for (int TRAVERSE_CONNECT(i))
    if (g_player[i].movefifoend <= movefifosendplc)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_NULL_PACKET);
        for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
            Net_SendPacket(i,packbuf,w.len);
        return;
    }

    while (1)  //Master
    {
        for (int TRAVERSE_CONNECT(i))
        if (g_player[i].playerquitflag && (g_player[i].movefifoend <= movefifosendplc)) return;

        Net_MasterSendTick();
    }
}

static void Net_SendClientInput(input_t const *input)
{
    input_t *osyn, *nsyn;
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_SLAVE_TO_MASTER);

    if (input)
    {
        // As the change from the input we sent before (the host keeps it).
        s_asyncOutPrev = s_asyncOutCur;
        s_asyncOutCur = *input;
        osyn = &s_asyncOutPrev;
        nsyn = &s_asyncOutCur;
    }
    else
    {
        osyn = (input_t *)&inputfifo[(g_player[myconnectindex].movefifoend-2)&(MOVEFIFOSIZ-1)][myconnectindex];
        nsyn = (input_t *)&inputfifo[(g_player[myconnectindex].movefifoend-1)&(MOVEFIFOSIZ-1)][myconnectindex];
    }

    uint32_t const changes = Net_InputChanges(nsyn[0], osyn[0]);
    NNB_Put16(&w, changes);
    Net_PutInputChanges(&w, nsyn[0], changes);

    Net_PutSyncInfo(&w);
    int const j = w.len;

    Net_SendPacket(connecthead,packbuf,j);
}

void Net_GetInput(int rows)
{
    input_t* osyn, * nsyn;

    if (numplayers > 1)
        Net_GetPackets();

    if (g_player[myconnectindex].movefifoend - movefifoplc >= 100)
    {
        // NNBuild: this machine has made a hundred inputs that could not be
        // run, because another player's do not come. It makes no more. A host
        // still hands out what it can: a player who is gone leaves the match
        // by a tick that the host hands out, and until then nothing moves.
        if (g_netServer && g_networkBroadcastMode == 0 && myconnectindex == connecthead)
            Net_MasterSendTicks();
        return;
    }

    if (Net_AsyncPlayer() && g_movesPerPacket == 1)
        NNB_AsyncPlayerCatchUp(&s_asyncOwed, NNB_ASYNC_OWED_N, g_player[myconnectindex].movefifoend, movefifoplc,
                               g_player[connecthead].movefifoend, MOVEFIFOSIZ,
                               [](int32_t t) -> input_t & { return inputfifo[t & (MOVEFIFOSIZ - 1)][myconnectindex]; },
                               [](int32_t, input_t const &in) { Net_SendClientInput(&in); }, Net_Owed{},
                               NNB_AsyncInitialLead(g_netClientPeer ? (int)g_netClientPeer->joinRoundTripTime : -1, REALGAMETICSPERSEC),
                               s_asyncClock, { NNB_StreamResumeEpoch(&s_streamPlayer), PACKET_INPUT_RESUME,
                                               [](uint8_t *msg, int len) { Net_SendPacket(connecthead, msg, len); } });

    if (RRRA && g_player[myconnectindex].ps->on_motorcycle)
        P_GetInputMotorcycle(myconnectindex);
    else if (RRRA && g_player[myconnectindex].ps->on_boat)
        P_GetInputBoat(myconnectindex);
    else if (DEER)
        P_DHGetInput(myconnectindex);
    else
        P_GetInput(myconnectindex);

    if (Net_AsyncPlayer() && g_movesPerPacket == 1)
    {
        unsigned const mask = 1u << SK_FIRE;
        localInput.bits = (localInput.bits & ~mask) | NNB_AsyncTriggers(s_asyncOwed, rows, localInput.bits & mask);
    }
    if (nnbround::intermission())
    {
        unsigned const quit = localInput.bits & (1u << SK_GAMEQUIT);
        localInput = {};
        localInput.bits = quit;
    }
    avgfvel += localInput.fvel;
    avgsvel += localInput.svel;
    avgavel += localInput.q16avel;
    avghorz += localInput.q16horz;
    avgbits |= localInput.bits;
    avgextbits |= localInput.extbits;
    
    if (g_player[myconnectindex].movefifoend&(g_movesPerPacket-1))
    {
        copybufbyte(&inputfifo[(g_player[myconnectindex].movefifoend-1)&(MOVEFIFOSIZ-1)][myconnectindex],
                    &inputfifo[g_player[myconnectindex].movefifoend&(MOVEFIFOSIZ-1)][myconnectindex],sizeof(input_t));
        g_player[myconnectindex].movefifoend++;
        return;
    }
    input_t made = {};
    made.fvel = avgfvel/g_movesPerPacket;
    made.svel = avgsvel/g_movesPerPacket;
    made.q16avel = avgavel/g_movesPerPacket;
    made.q16horz = avghorz/g_movesPerPacket;
    made.bits = avgbits;
    made.extbits = avgextbits;
    avgfvel = avgsvel = avgavel = avghorz = avgbits = avgextbits = 0;
    // Lag compensation (glue/nnbrewind.h): how many ticks old the view is that
    // this input is made in: its number less the ticks this machine has run.
    // (Not in lockstep, whose inputs are not the host's to bound.)
    if (g_netAsyncMode && numplayers >= 2 && !g_nnbNoLagComp)
        made.rewind = (uint8_t)NNB_RewindOwn(g_player[myconnectindex].movefifoend, movefifoplc);
    // The host's --zeroping fields go in its own inputs too (Net_RewindBound
    // does the others').
    if (g_netAsyncMode && numplayers >= 2 && myconnectindex == connecthead)
        made.rewind = (uint8_t)((made.rewind & NNB_REWIND_BITS) | (NNB_ZpMatchStamp() << NET_ZPMATCH_SHIFT));
    // Async player (glue/nnbasync.h): our input goes into our game at once,
    // where the prediction plays it, and to the host; the host's tick inputs
    // replace it with what the match used. When those are here already for
    // this tick (our clock fell behind the host's), they stay.
    bool const asyncPlayer = Net_AsyncPlayer();
    input_t *const row = &inputfifo[g_player[myconnectindex].movefifoend&(MOVEFIFOSIZ-1)][myconnectindex];
    if (!asyncPlayer || g_player[myconnectindex].movefifoend >= g_player[connecthead].movefifoend)
        *row = made;
    if (asyncPlayer)
    {
        viewtrace_move(g_player[myconnectindex].movefifoend, made.fvel, made.svel);
        NNB_AsyncOwedMade(&s_asyncOwed, NNB_ASYNC_OWED_N, row, g_player[myconnectindex].movefifoend < g_player[connecthead].movefifoend, made, Net_Owed{});
    }
    g_player[myconnectindex].movefifoend++;

    if (g_netServer && myconnectindex == connecthead && !NNB_DemoWatched())
        for (int i = 1; i <= nnbots::count; ++i)
        {
            if (!g_player[i].playerquitflag) continue;
            int const tick = g_player[myconnectindex].movefifoend - 1;
            auto &input = inputfifo[tick & (MOVEFIFOSIZ-1)][i];
            if (nnbround::intermission()) input = {};
            else RR_BotInput(i, &input);
            g_player[i].movefifoend = tick+1;
        }

    // The lockstep loop every game shares (glue/nnblockstep.h).
    for (int TRAVERSE_CONNECT(i))
    if (i != myconnectindex)
        NNB_LagNote(&g_lag, i, (g_player[myconnectindex].movefifoend-1)-g_player[i].movefifoend);

    if (NNB_LagUpdateDue(g_player[myconnectindex].movefifoend-1, TIMERUPDATESIZ))
        NNB_LagUpdate(&g_lag);

    if (g_networkBroadcastMode == 1)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, (g_player[myconnectindex].movefifoend-1) == 0 ? PACKET_TYPE_BROADCAST : SERVER_GENERATED_BROADCAST);

        //Fix timers and buffer/jitter value
        if (((g_player[myconnectindex].movefifoend-1)&(TIMERUPDATESIZ-1)) == 0)
        {
            if (myconnectindex != connecthead)
                totalclock -= TICSPERFRAME * NNB_LagClockShift(&g_lag, connecthead);

            if (myconnectindex == connecthead)
                for(int i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    NNB_Put8(&w, NNB_LagReport(&g_lag, i));

            NNB_LagClearMins(&g_lag);
        }

        osyn = (input_t *)&inputfifo[(g_player[myconnectindex].movefifoend-2)&(MOVEFIFOSIZ-1)][myconnectindex];
        nsyn = (input_t *)&inputfifo[(g_player[myconnectindex].movefifoend-1)&(MOVEFIFOSIZ-1)][myconnectindex];

        uint32_t const changes = Net_InputChanges(nsyn[0], osyn[0]);
        NNB_Put16(&w, changes);
        Net_PutInputChanges(&w, nsyn[0], changes);

        Net_PutSyncInfo(&w);
        int const j = w.len;

        for (int TRAVERSE_CONNECT(i))
        if (i != myconnectindex)
            Net_SendPacket(i,packbuf,j);

        return;
    }
    if (myconnectindex != connecthead)   //Slave
    {
        //Fix timers and buffer/jitter value
        if (((g_player[myconnectindex].movefifoend-1)&(TIMERUPDATESIZ-1)) == 0)
        {
            if (!asyncPlayer)
                totalclock -= TICSPERFRAME * NNB_LagClockShift(&g_lag, connecthead);
            NNB_LagClearMins(&g_lag);
        }
        // Async: keep our inputs arriving at the host a little before it
        // sends their ticks: no later, no earlier. From when the host's
        // report comes, over a few ticks (timerSlewClock: moved at once, the
        // predicted view jumped).
        if (asyncPlayer)
            timerSlewClock(TICSPERFRAME * NNB_AsyncClockUpdate(&s_asyncClock, timerClockSlewing()));

        Net_SendClientInput(asyncPlayer ? &made : nullptr);
        return;
    }

    Net_MasterSendTicks();
}

void Net_ParsePacket(uint8_t *packbuf, int packbufleng)
{
    if (packbufleng < 2)
        return;
    int i, j;
    int other = *packbuf++;
    packbufleng--;

    input_t *osyn, *nsyn;
    
    //if (numplayers < 2) return;
    //while ((packbufleng = mmulti_getpacket(&other,packbuf)) > 0)
    //{
        //lastpackettime = totalclock;
#if 0
    initprintf("RECEIVED PACKET: type: %d : len %d\n", packbuf[0], packbufleng);
#endif
    // NNBuild: a packet from a player who is not in the match.
    if ((unsigned)other >= NNB_MAX_SLOTS || !g_player[other].ps)
        return;

    // NNBuild: inputs that were sent before a ready barrier (a level start, a
    // pause for a joining player) are for ticks that no machine will run: every
    // machine empties its queues at the barrier. Such a packet can arrive
    // after this machine emptied its own. The sender's "ready" travels behind
    // it on the same ordered channel, so everything from a machine is dropped
    // from the moment this one is at a barrier until that "ready" is here.
    if ((packbuf[0] == PACKET_TYPE_MASTER_TO_SLAVE || packbuf[0] == PACKET_TYPE_SLAVE_TO_MASTER ||
         packbuf[0] == PACKET_INPUT_RESUME)
        && g_player[other].playerreadyflag < g_player[myconnectindex].playerreadyflag)
        return;

    switch (packbuf[0])
    {
    case PACKET_LATEJOIN_GO:
        // to a player who is in the match: someone joins (see Net_CheckLateJoin)
        if (other == connecthead && myconnectindex != connecthead)
            Net_ReceiveLateJoinGo(packbuf, packbufleng, 0);
        return;

    // State sync (see "State sync" further down): between one player and the
    // host. A piece is only put with the others here; the state is taken
    // between two ticks (Net_ResyncService).
    case PACKET_RESYNC_ASK:
        if (myconnectindex == connecthead && other != connecthead && g_player[other].playerquitflag)
            Net_ResyncGotAsk(other, packbuf, packbufleng);
        return;

    case PACKET_RESYNC_DONE:
        if (myconnectindex == connecthead && other != connecthead && g_player[other].playerquitflag)
            Net_ResyncGotDone(other, packbuf, packbufleng);
        return;

    case PACKET_RESYNC_STATE:
        if (other == connecthead && myconnectindex != connecthead)
            Net_ResyncGotPiece(packbuf, packbufleng);
        return;

    case PACKET_TYPE_MASTER_TO_SLAVE:  //[0] (receive master sync buffer)
    {
        if (other != connecthead || myconnectindex == connecthead)
            return;

        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);

        int32_t const tick = g_player[other].movefifoend;
        uint8_t inMatch[NNB_MAX_SLOTS] = {};
        for (i = 0; i < NNB_MAX_SLOTS; i++)
            inMatch[i] = Net_InTicks(i, tick);

        if (NNB_AsyncReportDue(tick, TIMERUPDATESIZ, g_netAsyncMode))
            for (i = 0; i < NNB_MAX_SLOTS; i++)
            {
                if (i == connecthead || !inMatch[i]) continue;
                int const lag = (int8_t)NNB_Get8(&r);
                if (i == myconnectindex)
                {
                    g_lag.hostminlag = lag;
                    NNB_AsyncClockReport(&s_asyncClock, lag);   // async: how early our inputs arrive
                }
            }

        osyn = (input_t *)&inputfifo[(g_player[connecthead].movefifoend-1)&(MOVEFIFOSIZ-1)][0];
        nsyn = (input_t *)&inputfifo[(g_player[connecthead].movefifoend)&(MOVEFIFOSIZ-1)][0];

        // The flags of every player in the match first, then what changed.
        uint32_t changes[NNB_MAX_SLOTS];
        for (i = 0; i < NNB_MAX_SLOTS; i++)
        {
            if (!inMatch[i]) continue;
            changes[i] = NNB_Get16(&r);
        }
        for (i = 0; i < NNB_MAX_SLOTS; i++)
        {
            if (!inMatch[i]) continue;

            if (i == myconnectindex)
            {
                // Our own, as the host passed it on. Lockstep: the same as
                // ours, read past. Async: what the match used for the tick (a
                // stand-in when ours came late); it replaces the input we put
                // there and predicted with. Our count of inputs stays ours.
                // What it lacks of our turning (a stand-in) goes into our
                // next input, as the host puts it into our next tick.
                input_t mine = osyn[i];
                Net_GetInputChanges(&r, &mine, changes[i]);
                if (g_netAsyncMode)
                {
                    int32_t const made = g_player[myconnectindex].movefifoend;
                    if (tick < made && (nsyn[i].bits & ~mine.bits & (1u << SK_FIRE)))
                        NNB_AheadDelayedTrigger(tick);
                    NNB_AsyncOwedHostRow(&s_asyncOwed, NNB_ASYNC_OWED_N, tick < made ? &nsyn[i] : nullptr, mine,
                                         tick + 1 < made ? &inputfifo[(tick + 1) & (MOVEFIFOSIZ - 1)][i] : nullptr, Net_Owed{});
                    nsyn[i] = mine;
                }
                continue;
            }

            copybufbyte(&osyn[i],&nsyn[i],sizeof(input_t));
            Net_GetInputChanges(&r, &nsyn[i], changes[i]);

            if (TEST_SYNC_KEY(nsyn[i].bits,SK_GAMEQUIT)) g_player[i].playerquitflag = 0;
            g_player[i].movefifoend++;
        }

        Net_GetSyncInfo(&r, other);

        for (i = 0; i < NNB_MAX_SLOTS; i++)
        if (i != myconnectindex && (inMatch[i] || Net_InList(i)))
            for (j=g_movesPerPacket-1;j>=1;j--)
            {
                copybufbyte(&nsyn[i],&inputfifo[g_player[i].movefifoend&(MOVEFIFOSIZ-1)][i],sizeof(input_t));
                g_player[i].movefifoend++;
            }

        movefifosendplc += g_movesPerPacket;

        break;
    }
    case PACKET_INPUT_RESUME:
        if (g_netAsyncMode && g_movesPerPacket == 1 && myconnectindex == connecthead &&
            other != myconnectindex && g_player[other].playerquitflag)
            NNB_AsyncAcceptResume(s_asyncIn[other], s_asyncBase[other], movefifosendplc,
                                  s_streamHost.epoch, NNB_ReaderAt(packbuf, packbufleng, 1));
        break;
    case PACKET_TYPE_SLAVE_TO_MASTER:  //[1] (receive slave sync buffer)
    {
        // NNBuild: only the host takes these, and only from a player in the match.
        if (myconnectindex != connecthead || !g_player[other].playerquitflag)
            return;

        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
        uint32_t const changes = NNB_Get16(&r);

        if (g_netAsyncMode)
        {
            input_t in = s_asyncInLast[other];
            Net_GetInputChanges(&r, &in, changes);
            Net_GetSyncInfo(&r, other);
            if (r.ok && other != myconnectindex)
                Net_AsyncReceive(other, in);
            break;
        }

        osyn = (input_t *)&inputfifo[(g_player[other].movefifoend-1)&(MOVEFIFOSIZ-1)][0];
        nsyn = (input_t *)&inputfifo[(g_player[other].movefifoend)&(MOVEFIFOSIZ-1)][0];

        copybufbyte(&osyn[other],&nsyn[other],sizeof(input_t));
        Net_GetInputChanges(&r, &nsyn[other], changes);
        g_player[other].movefifoend++;

        Net_GetSyncInfo(&r, other);

        for (i=g_movesPerPacket-1;i>=1;i--)
        {
            copybufbyte(&nsyn[other],&inputfifo[g_player[other].movefifoend&(MOVEFIFOSIZ-1)][other],sizeof(input_t));
            g_player[other].movefifoend++;
        }

        break;
    }

    case PACKET_TYPE_BROADCAST:
        g_player[other].movefifoend = movefifoplc = movefifosendplc = 0;
        NNB_PredictReset(&g_rrPredict, 0);
        fallthrough__;
    case SERVER_GENERATED_BROADCAST:
    {
        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);

        if ((g_player[other].movefifoend&(TIMERUPDATESIZ-1)) == 0)
            if (other == connecthead)
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                {
                    int const lag = (int8_t)NNB_Get8(&r);
                    if (i == myconnectindex)
                        g_lag.hostminlag = lag;
                }

        osyn = (input_t *)&inputfifo[(g_player[other].movefifoend-1)&(MOVEFIFOSIZ-1)][0];
        nsyn = (input_t *)&inputfifo[(g_player[other].movefifoend)&(MOVEFIFOSIZ-1)][0];

        copybufbyte(&osyn[other],&nsyn[other],sizeof(input_t));
        uint32_t const changes = NNB_Get16(&r);
        Net_GetInputChanges(&r, &nsyn[other], changes);
        g_player[other].movefifoend++;

        for (i=g_movesPerPacket-1;i>=1;i--)
        {
            copybufbyte(&nsyn[other],&inputfifo[g_player[other].movefifoend&(MOVEFIFOSIZ-1)][other],sizeof(input_t));
            g_player[other].movefifoend++;
        }

        if (!r.ok)
            initprintf("INVALID GAME PACKET!!! (packet %d, too short: %d bytes)\n", packbuf[0], packbufleng);

        Net_GetSyncInfo(&r, other);

        break;
    }
    case PACKET_TYPE_NULL_PACKET:
        break;

    case PACKET_TYPE_PLAYER_READY:
        g_player[other].playerreadyflag++;
        return;
    //case PACKET_TYPE_QUIT:
    //    G_GameExit(" ");
    //    break;
#if 0
    default:
        switch (packbuf[0])
        {
        case PACKET_TYPE_MESSAGE:
            //slaves in M/S mode only send to master
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
            {
                if (packbuf[1] == 255)
                {
                    //Master re-transmits message to all others
                    for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                        if (i != other)
                            Net_SendPacket(i,packbuf,packbufleng);
                }
                else if (((int)packbuf[1]) != myconnectindex)
                {
                    //Master re-transmits message not intended for master
                    Net_SendPacket((int)packbuf[1],packbuf,packbufleng);
                    break;
                }
            }

            Bstrcpy(recbuf,(char*)packbuf+2);
            recbuf[packbufleng-2] = 0;

            G_AddUserQuote(recbuf);
            S_PlaySound(EXITMENUSOUND);

            pus = NUMPAGES;
            pub = NUMPAGES;

            break;

        case PACKET_TYPE_NEW_GAME:
            //Slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            if (vote_map != -1 || vote_episode != -1 || voting != -1)
                G_AddUserQuote("VOTE SUCCEEDED");

            ud.m_level_number = ud.level_number = packbuf[1];
            ud.m_volume_number = ud.volume_number = packbuf[2];
            ud.m_player_skill = ud.player_skill = packbuf[3];

            // Non-menu variables handled by G_EnterLevel
            ud.m_monsters_off = packbuf[4];
            ud.m_respawn_monsters = packbuf[5];
            ud.m_respawn_items = packbuf[6];
            ud.m_respawn_inventory = packbuf[7];
            ud.m_coop = packbuf[8];
            ud.m_marker = packbuf[9];
            ud.m_ffire = packbuf[10];
            ud.m_noexits = packbuf[11];
            //ud.m_weaponstay = packbuf[12];

            for (int TRAVERSE_CONNECT(i))
            {
                P_ResetWeapons(i);
                P_ResetInventory(i);
            }

            G_NewGame(ud.volume_number,ud.level_number,ud.player_skill);

            if (G_EnterLevel(MODE_GAME)) G_BackToMenu();

            break;

        case PACKET_TYPE_INIT_SETTINGS:
            //Slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
                    if (i != other) Net_SendPacket(i, packbuf, packbufleng);

            ud.m_level_number = ud.level_number = packbuf[1];
            ud.m_volume_number = ud.volume_number = packbuf[2];
            ud.m_player_skill = ud.player_skill = packbuf[3];

            // Non-menu variables handled by G_EnterLevel
            ud.m_monsters_off = packbuf[4];
            ud.m_respawn_monsters = packbuf[5];
            ud.m_respawn_items = packbuf[6];
            ud.m_respawn_inventory = packbuf[7];
            ud.m_coop = packbuf[8];
            ud.m_marker = packbuf[9];
            ud.m_ffire = packbuf[10];
            ud.m_noexits = packbuf[11];
            //ud.m_weaponstay = packbuf[12];
            break;

        case PACKET_TYPE_VERSION:
            //slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            if (packbuf[2] != (char)atoi(s_buildDate))
            {
                initprintf("Player has version %d, expecting %d\n",packbuf[2],(char)atoi(s_buildDate));
                G_GameExit("You cannot play with different versions of EDuke32!");
            }
            if (packbuf[3] != (char)BYTEVERSION)
            {
                initprintf("Player has version %d, expecting %d (%d, %d, %d)\n",packbuf[3],BYTEVERSION, NETVERSION, PLUTOPAK, VOLUMEONE);
                G_GameExit("You cannot play Duke with different versions!");
            }
            if (packbuf[4] > g_numSyncBytes)
            {
                initprintf("Sync debugging enabled\n");
                g_numSyncBytes = packbuf[4];
            }

            break;

        case PACKET_TYPE_PLAYER_OPTIONS:
            //slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            other = packbuf[1];
            i = 2;

            g_player[other].ps->aim_mode = packbuf[i++];
            g_player[other].ps->auto_aim = packbuf[i++];
            g_player[other].ps->weaponswitch = packbuf[i++];
            g_player[other].ps->palookup = g_player[other].pcolor = packbuf[i++];
            g_player[other].pteam = packbuf[i++];

            break;

        //case PACKET_TYPE_FRAGLIMIT_CHANGED:
        //    //slaves in M/S mode only send to master
        //    //Master re-transmits message to all others
        //    if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
        //        for (i = connectpoint2[connecthead];i >= 0;i = connectpoint2[i])
        //            if (i != other) Net_SendPacket(i, packbuf, packbufleng);
        //
        //    ud.fraglimit = packbuf[2];
        //
        //    Bsprintf(tempbuf, "FRAGLIMIT CHANGED TO %d", ud.fraglimit);
        //    G_AddUserQuote(tempbuf);
        //    break;

        case PACKET_TYPE_EOL:
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            for (TRAVERSE_CONNECT(i))
            g_player[i].ps->gm = MODE_EOL;

            ud.level_number = packbuf[1];
            ud.m_level_number = ud.level_number;
            ud.from_bonus = packbuf[2];
            break;

        case PACKET_TYPE_PLAYER_NAME:
            //slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            other = packbuf[1];

            for (i=2;packbuf[i];i++)
                g_player[other].user_name[i-2] = packbuf[i];
            g_player[other].user_name[i-2] = 0;
            i++;

            initprintf("Player %d's name is now %s\n", other, g_player[other].user_name);

            break;

        case PACKET_TYPE_WEAPON_CHOICE:
            //slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            other = packbuf[1];

            i = 2;

            j = i; //This used to be Duke packet #9... now concatenated with Duke packet #6
            for (;i-j<10;i++) g_player[other].wchoice[i-j] = packbuf[i];

            break;
        case PACKET_TYPE_RTS:
            //slaves in M/S mode only send to master
            //Master re-transmits message to all others
            if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other) Net_SendPacket(i,packbuf,packbufleng);

            G_StartRTS(packbuf[1], other);
            break;

        case PACKET_TYPE_MENU_LEVEL_QUIT:
            //slaves in M/S mode only send to master
            if (myconnectindex == connecthead)
            {
                //Master re-transmits message to all others
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other)
                        Net_SendPacket(i,packbuf,packbufleng);
            }

            G_GameExit("Game aborted from menu; disconnected.");

            break;

        case PACKET_TYPE_USER_MAP:
            //slaves in M/S mode only send to master
            if (myconnectindex == connecthead)
            {
                //Master re-transmits message to all others
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other)
                        Net_SendPacket(i,packbuf,packbufleng);
            }

            Bstrcpy(boardfilename,(char*)packbuf+1);
            boardfilename[packbufleng-1] = 0;
            Bcorrectfilename(boardfilename,0);
            if (boardfilename[0] != 0)
            {
                if ((i = kopen4loadfrommod(boardfilename,0)) < 0)
                {
                    Bmemset(boardfilename,0,sizeof(boardfilename));
                    Net_SendUserMapName();
                }
                else kclose(i);
            }

            if (ud.m_level_number == 7 && ud.m_volume_number == 0 && boardfilename[0] == 0)
                ud.m_level_number = 0;

            break;

        case PACKET_TYPE_MAP_VOTE:
        case PACKET_TYPE_MAP_VOTE_INITIATE:
        case PACKET_TYPE_MAP_VOTE_CANCEL:

            if (myconnectindex == connecthead)
            {
                //Master re-transmits message to all others
                for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
                    if (i != other)
                        Net_SendPacket(i,packbuf,packbufleng);
            }

            switch (packbuf[0])
            {
            case PACKET_TYPE_MAP_VOTE:
                if (voting == myconnectindex && g_player[packbuf[1]].gotvote == 0)
                {
                    g_player[packbuf[1]].gotvote = 1;
                    g_player[packbuf[1]].vote = packbuf[2];
                    Bsprintf(tempbuf,"Confirmed vote from %s",g_player[packbuf[1]].user_name);
                    G_AddUserQuote(tempbuf);
                }
                break;

            case PACKET_TYPE_MAP_VOTE_INITIATE: // call map vote
                /*                    if (g_networkBroadcastMode == 0 && packbuf[1] == connecthead)
                                        break; // ignore this from master */
                voting = packbuf[1];
                vote_episode = packbuf[2];
                vote_map = packbuf[3];

                Bsprintf(tempbuf,"%s^00 HAS CALLED A VOTE TO CHANGE MAP TO %s (E%dL%d)",
                            g_player[packbuf[1]].user_name,
                            g_mapInfo[(unsigned char)(packbuf[2]*MAXLEVELS + packbuf[3])].name,
                            packbuf[2]+1,packbuf[3]+1);
                G_AddUserQuote(tempbuf);

                Bsprintf(tempbuf,"Press F1 to Accept, F2 to Decline");
                G_AddUserQuote(tempbuf);

                for (i=NNB_MAX_SLOTS-1;i>=0;i--)
                {
                    g_player[i].vote = 0;
                    g_player[i].gotvote = 0;
                }
                g_player[voting].gotvote = g_player[voting].vote = 1;
                break;

            case PACKET_TYPE_MAP_VOTE_CANCEL: // cancel map vote
                if (voting == packbuf[1])
                {
                    voting = -1;
                    i = 0;
                    for (j=NNB_MAX_SLOTS-1;j>=0;j--)
                        i += g_player[j].gotvote;

                    if (i != numplayers)
                        Bsprintf(tempbuf,"%s^00 has canceled the vote",g_player[(unsigned char)packbuf[1]].user_name);
                    else Bsprintf(tempbuf,"Vote failed");
                    for (i=NNB_MAX_SLOTS-1;i>=0;i--)
                    {
                        g_player[i].vote = 0;
                        g_player[i].gotvote = 0;
                    }
                    G_AddUserQuote(tempbuf);
                }
                break;
            }
            break;

        //case PACKET_TYPE_LOAD_GAME:
        //    //Slaves in M/S mode only send to master
        //    //Master re-transmits message to all others
        //    if ((!g_networkBroadcastMode) && (myconnectindex == connecthead))
        //        for (i=connectpoint2[connecthead];i>=0;i=connectpoint2[i])
        //            if (i != other) Net_SendPacket(i,packbuf,packbufleng);
        //
        //    multiflag = 2;
        //    multiwhat = 0;
        //    multiwho = packbuf[2]; //other: need to send in m/s mode because of possible re-transmit
        //    multipos = packbuf[1];
        //    G_LoadPlayer(multipos);
        //    multiflag = 0;
        //    break;
        }
        break;
#endif
    }
}

////////////////////////////////////////////////////////////////////////////////
// Connect/Disconnect

bool Net_OpenListenServer()
{
#ifdef __EMSCRIPTEN__
    if (!nnbots::local) return false;
#endif
    if (g_netServer)
        return true;
    if (g_netClient)
        return false;
    ENetAddress address = {};
    address.host = ENET_HOST_ANY;
    address.port = g_netPort;
    NNB_ResetSkins();
    g_netServer = enet_host_create(nnbots::local ? nullptr : &address, 2 * NNB_MAX_SLOTS + 2, CHAN_MAX, 0, 0);
    if (!g_netServer)
    {
        initprintf("Could not host a game on port %d.\n", g_netPort);
        return false;
    }
    g_networkMode = NET_SERVER;
#ifndef __EMSCRIPTEN__
    if (!nnbots::local)
    {
        NNB_SpectatorListen(g_netServer);
        enet_webnet_attach(g_netServer);
    }
#endif
    initprintf("Multiplayer server initialized\n");
    return true;
}

void Net_Connect(const char *srvaddr)
{
    s_scorePing = {};
    ENetAddress address = {};
    char oursrvaddr[256];
    int port = g_netPort;
    if (!srvaddr || !NNB_ParseEndpoint(srvaddr, oursrvaddr, sizeof(oursrvaddr), port)
        || enet_address_set_host(&address, oursrvaddr) < 0)
    {
        LOG_F(ERROR, "Invalid or unknown server address.");
#ifdef __EMSCRIPTEN__
        Net_WebBackToMenu("Invalid server address.");
#endif
        return;
    }
    address.port = (enet_uint16)port;
    NNB_ResetSkins();
    ENetEvent event;

    // The state of the match a newcomer receives is the same bytes from a
    // 32-bit and a 64-bit program, so the web build joins a host of either
    // kind as it is (mmulti.cpp, webclient_read).
    mmulti_portablesnapshot = 1;

    Net_Disconnect();

    // NNBuild: --clientport <port> (glue/netargs.h) picks the local port.
    if (int const cport = mmulti_clientport())
    {
        ENetAddress local = {};
        local.host = ENET_HOST_ANY;
        local.port = (enet_uint16)cport;
        g_netClient = enet_host_create(&local, 1, CHAN_MAX, 0, 0);
        if (g_netClient == NULL)
            initprintf("Could not open UDP port %d (--clientport).\n", cport);
        else
            initprintf("Joining from UDP port %d (--clientport).\n", cport);
    }
    else
        g_netClient = enet_host_create(NULL, 1, CHAN_MAX, 0, 0);

    if (g_netClient == NULL)
    {
        initprintf("An error occurred while trying to create an ENet client host.\n");
        return;
    }

    g_netClientPeer = enet_host_connect(g_netClient, &address, CHAN_MAX, 0);

    if (g_netClientPeer == NULL)
    {
        initprintf("No available peers for initiating an ENet connection.\n");
        Net_Disconnect();
        return;
    }

    for (int i = 4; i > 0; --i)
    {
        Net_ClientPunch();  // NNBuild: ask the masterserver to hole-punch toward the server (joinlobby only)
        /* Wait up to 5 seconds for the connection attempt to succeed. */
        if (enet_host_service(g_netClient, & event, 5000) > 0 &&
                event.type == ENET_EVENT_TYPE_CONNECT)
        {
            LOG_F(INFO, "Connected to %s:%d", oursrvaddr, address.port);
            Net_ConfigurePeer(g_netClientPeer);
            return;
        }
        else
        {
            /* Either the 5 seconds are up or a disconnect event was */
            /* received. Reset the peer in the event the 5 seconds   */
            /* had run out without any significant event.            */
            enet_peer_reset(g_netClientPeer);
            LOG_F(WARNING, "No answer from %s:%d%s", oursrvaddr, address.port, i > 1 ? ", trying again" : "");

            // NNBuild: a peer that was reset does not connect by itself again.
            if (i > 1)
            {
                g_netClientPeer = enet_host_connect(g_netClient, &address, CHAN_MAX, 0);
                if (!g_netClientPeer)
                    break;
            }
        }
    }

    LOG_F(ERROR, "Could not connect to %s:%d", oursrvaddr, address.port);
#ifdef __EMSCRIPTEN__
    Net_WebBackToMenu("Could not connect to the server.");
#endif
    Net_Disconnect();
}

// NNBuild: -connect on the command line. The connection is made when start-up
// is complete (Net_StartupDone). Made while the options were still being read,
// as it used to be, the host's first packets were acted on before the game
// had loaded its data: a "new game" from a host that starts by itself entered
// the level in a game that had no art, no sound and no window yet.
void Net_ConnectLater(const char *srvaddr)
{
    Bstrncpyz(s_netConnectAddr, srvaddr, sizeof(s_netConnectAddr));
}

bool Net_HasPendingConnection(void)
{
    return s_netConnectAddr[0] != '\0';
}

// A player who connected from the command line waits here for the host: for
// the start of its match, or for the state of the match that is running. The
// game enters the level from here, at a moment when nothing else is going on.
// (The title screen is no place for that: what arrives while it is being set
// up is undone by the rest of the setting up.) Escape goes to the menu; the
// connection stays.
static void Net_WaitForHost(void)
{
    I_ClearAllInput();

    while (g_netClient && !(g_player[myconnectindex].ps->gm & MODE_GAME))
    {
        if (engineFPSLimit())
        {
            videoClearScreen(0);
            display_betascreen();
            Net_DrawMapStatus(160);
            gametext_center_shade(176, "Escape: menu", 14);
            videoNextPage();
        }

        G_HandleAsync();

        if (I_EscapeTrigger())
        {
            I_EscapeTriggerClear();
            break;
        }
    }
}

void Net_StartupDone(void)
{
    if (g_netServer && nnbots::count)
    {
        nnbots::limit(Net_HostSlots());
        Net_ApplyRoster(1u | nnbots::mask());
        ud.playerai = 1;
        for (int i = 1; i <= nnbots::count; ++i)
        {
            auto &bot = g_player[i];
            Bstrncpyz(bot.user_name, nnbots::name(i), sizeof(bot.user_name));
            bot.ps->team = bot.pteam = nnbots::team(i, ud.team, g_forceHeadless);
            bot.ps->weaponswitch = 3;
            bot.ps->auto_aim = 0;
            bot.ps->aim_mode = 1;
            for (int j = 0; j < 10; ++j) bot.wchoice[j] = g_player[0].wchoice[j];
        }
    }
    s_netReady = 1;

    if (s_netConnectAddr[0])
    {
        g_networkMode = NET_CLIENT;
        Net_Connect(s_netConnectAddr);
        s_netConnectAddr[0] = 0;
        Net_WaitForHost();
    }

    // A server that starts the match alone does so here, before the title.
    Net_GetPackets();
}

void Net_Disconnect(void)
{
    s_rrRecv.reset();
    Net_ForgetPendingJoins();
    g_netHostSpectates = 0;
    s_waitingForSlot = false;
    s_lateJoinWaiting = s_joinGoHere = 0;
    s_heldTicks.clear();
    s_heldStream.clear();
    NNB_ChunkInFree(&s_joinState);
    Net_ResyncForget();

    if (g_netClient)
    {
        ENetEvent event;

        if (g_netClientPeer)
            enet_peer_disconnect_later(g_netClientPeer, 0);

        // The host can acknowledge the disconnect straight away. Do not
        // wait out a second timeout on a connection that has already ended.
        while (g_netClientPeer && g_netClientPeer->state != ENET_PEER_STATE_DISCONNECTED &&
               enet_host_service(g_netClient, &event, 3000) > 0)
        {
            switch (event.type)
            {
            case ENET_EVENT_TYPE_CONNECT:
            case ENET_EVENT_TYPE_NONE:
            case ENET_EVENT_TYPE_RECEIVE:
                if (event.packet)
                    enet_packet_destroy(event.packet);
                break;

            case ENET_EVENT_TYPE_DISCONNECT:
            case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
                numplayers = g_mostConcurrentPlayers = ud.multimode = 1;
                myconnectindex = screenpeek = 0;
                g_netMatchRunning = 0;
                G_BackToMenu();
                break;
            }
        }

        if (g_netClientPeer)
            enet_peer_reset(g_netClientPeer);
        g_netClientPeer = NULL;
        enet_host_destroy(g_netClient);
        g_netClient = NULL;
        g_netMatchRunning = 0;
        return;
    }

    if (g_netServer)
    {
        enet_shutdown_server(g_netServer, DISC_SERVER_QUIT);
        NNB_SpectatorReset();
        enet_webnet_detach();
        enet_host_destroy(g_netServer);
        g_netServer = NULL;
        nnbots::leave();
        Bmemset(g_netPlayerPeer, 0, sizeof(g_netPlayerPeer));
        g_netMatchRunning = 0;
    }
}

void Net_ReceiveDisconnect(ENetEvent *event)
{
    g_netDisconnect = 1;
    numplayers = g_mostConcurrentPlayers = ud.multimode = 1;
    myconnectindex = screenpeek = 0;
    g_netMatchRunning = 0;
    G_BackToMenu();

    // This player quit, the host has seen it and ended the connection.
    if (g_gameQuit)
    {
        LOG_F(INFO, "Left the match");
        return;
    }

    // NNBuild: these go to the log; they used to go nowhere.
    const char *why;

    if (event->type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT)
        why = "the server stopped responding";
    else switch (event->data)
    {
    case DISC_GAME_STARTED:     why = "the match has already started and the host does not let players join it"; break;
    case DISC_BAD_PASSWORD:     why = "wrong password"; break;
    case DISC_VERSION_MISMATCH: why = "the host runs another version of the program, or other game data"; break;
    case DISC_INVALID:          why = "the host could not use what this game sent"; break;
    case DISC_SERVER_QUIT:      why = "the host has quit"; break;
    case DISC_SERVER_FULL:      why = "the host has no free place"; break;
    case DISC_KICKED:           why = "removed by the host"; break;
    case DISC_BANNED:           why = "banned by the host"; break;
    case DISC_STATE_FAILED:     why = "the server could not send the running match"; break;
    case DISC_FILES_FAILED:     why = "the required map or mod could not be transferred"; break;
    default:                    why = "the connection ended"; break;
    }

    LOG_F(WARNING, "Disconnected from the host: %s", why);
#ifdef __EMSCRIPTEN__
    char text[128];
    Bsnprintf(text, sizeof(text), "Disconnected from the server: %s.", why);
    Net_WebBackToMenu(text);
#endif
}

////////////////////////////////////////////////////////////////////////////////
// Packet Handlers

#endif

// --- NNBuild masterserver/lobby features, ported onto Redneck Rampage -----
// Redneck Rampage uses the engine's native enet netcode (like Blood), so this is
// the same transport-independent feature layer as the Blood port. The shared
// masterserver-client API + record + crc/byte helpers live in netshared.h; only
// RR's thin transport glue is below. See source/blood/src/network.cpp for the twin.
static char s_rrMasterAddr[128] = "";   // masterserver used for -joinlobby / NAT punch
static char s_rrJoinAddr[128]   = "";   // "ip:port" of the server we are joining (punch target)

void Net_SetAdvertise(const char *addr) { NNB_SetAdvertise(addr); }  // -advertise <masteraddr> (shared)

// NNBuild: the game's names are written for its menu font, all in capitals.
// "HARD ASS" becomes "Hard Ass" for the lobby's list.
#include "nnblobby.h"

// NNBuild: what this match says about itself in the lobby's list, besides its
// name, map and player counts (the keys are in masterserver.h). Set before
// every report; what changed goes out with the next one.
static void Net_SetLobbyInfo(void)
{
    nnb_matchinfo_t m = {};
    // the game data: the demo or which full game
    m.edition = g_selectedGrp && g_selectedGrp->type ? g_selectedGrp->type->name
              : RRRA ? "Redneck Rampage: Rides Again" : "Redneck Rampage";

    // the map: one of the game's own levels (with its title) or a map file
    m.userMap = boardfilename[0] != 0;
    if (!m.userMap && (unsigned)ud.volume_number < MAXVOLUMES && (unsigned)ud.level_number < MAXLEVELS)
        m.mapTitle = g_mapInfo[ud.volume_number*MAXLEVELS + ud.level_number].name;

    m.mode = (unsigned)ud.coop < MAXGAMETYPES ? g_gametypeNames[ud.coop] : "";

    // enemies, and how hard they are (the game counts its skills from 1)
    m.monsters = !ud.monsters_off;
    if (ud.player_skill >= 1 && ud.player_skill <= g_skillCnt)
    {
        m.skill = ud.player_skill;
        m.skillName = g_skillNames[ud.player_skill-1];
    }

    m.password = g_netPassword[0] != 0;

    // Players in web browsers join through the enet host's own socket
    // (enet_webnet.h), unless --noweb.
    m.web = mmulti_webplayersallowed();
    m.titleCase = 1;
    NNB_SetMatchInfo(NNB_SetInfo, &m);
}

static const char *Net_LobbyEdition()
{
    return RRDEMO ? "rr-demo" : "rr";
}

void Net_HostAdvertise(void)  // pulse this server to the masterserver (host only)
{
    NNB_SetLobbyGame(Net_LobbyEdition());
    char map[24];
    Bstrncpyz(map, boardfilename[0] ? boardfilename : "Redneck Rampage", sizeof(map));
    if (g_networkMode == NET_SERVER && Masterserver_IsAdvertising && Masterserver_IsAdvertising())
    {
        Net_SetLobbyInfo();
        NNB_SetLobbyRoster(NNB_SetInfo, connecthead, connectpoint2, g_forceHeadless,
                           [](int i) { return g_player[i].user_name; });
    }
    // With --latejoin there is room for more players while the match runs.
    NNB_HostAdvertisePulse(g_networkMode == NET_SERVER, szPlayerName[0] ? szPlayerName : "NNBuild Redneck server",
                          g_netPort, numplayers, g_netLateJoin ? Net_HostSlots() : numplayers, map, g_forceHeadless);
}

static nnb_menubrowser_t menuBrowser;
void Net_MenuRefresh() { menuBrowser.refresh(Net_LobbyEdition(), s_rrMasterAddr[0] ? s_rrMasterAddr : NNB_DEFAULT_MASTERSERVER); }
int Net_MenuPoll(bool &failed) { return menuBrowser.poll(failed); }
const char *Net_MenuServer(int row, bool address) { return menuBrowser.entry(row, address); }

int Net_QueryLobby(const char *masterAddr) { NNB_SetLobbyGame(Net_LobbyEdition()); return NNB_QueryLobby(masterAddr, "RR"); }

// Client NAT hole-punch: ask the masterserver to punch a hole toward the server we
// are joining. The request must leave our GAME socket (enet's) so the master learns
// our real game endpoint - fire it via enet_socket_send on the client host.
void Net_ClientPunch(void)
{
    if (!s_rrMasterAddr[0] || g_networkMode != NET_CLIENT || !g_netClient || !s_rrJoinAddr[0])
        return;
    NNB_SendPunch(s_rrMasterAddr, s_rrJoinAddr, g_netClient->socket, "RR");
}

// -joinlobby <masteraddr>: query the masterserver, pick the first advertised server,
// remember it as the punch target, and connect to it.
int Net_JoinLobby(const char *masterAddr)
{
    Bstrncpyz(s_rrMasterAddr, masterAddr, sizeof(s_rrMasterAddr));  // remember for NAT punch
    NNB_SetLobbyGame(Net_LobbyEdition());
    char ep[64], name[32];
    if (!NNB_QueryFirstServer(masterAddr, ep, sizeof(ep), name, sizeof(name))) return 0;
    Bstrncpyz(s_rrJoinAddr, ep, sizeof(s_rrJoinAddr));  // "ip:port" punch target
    g_networkMode = NET_CLIENT;
    LOG_F(INFO, "joinlobby: joining \"%s\" at %s (via masterserver %s)", name, ep, masterAddr);
    Net_ConnectLater(ep);
    return 1;
}

// Lobby players and late joiners use the same file offers on CHAN_GAMESTATE.
// Each player's file replies gate its map selection or first snapshot.
static nnb_netfiles_t s_rrNetFiles;   // --netfile (netshared.h)


void Net_AddNetFile(const char *path) { NNB_NetFilesAdd(&s_rrNetFiles, path); }

// enet transport callback for the shared NNB_SendFile: reliable send to one peer.
static void rr_SendCb(void *ctx, const void *buf, int len)
{
    enet_peer_send((ENetPeer *)ctx, CHAN_GAMESTATE, enet_packet_create((void *)buf, len, ENET_PACKET_FLAG_RELIABLE));
}
static void rr_SendFile(ENetPeer *peer, const char *name, int fileIndex, int fileTotal)
{
    NNB_SendFile(rr_SendCb, peer, name, fileIndex, fileTotal, NNB_FILE_HEADER, NNB_FILE_CHUNK, "RR");
    enet_host_service(g_netServer, NULL, 0);
}

static nnb_enetfiles_t<NNB_MAX_SLOTS, CHAN_FILES> s_rrFiles;
static void Net_SendUserMapTo(ENetPeer *peer);

bool Net_LobbyFilesPending()
{
    return g_netServer && !g_netMatchRunning && s_rrFiles.pending(g_netServer);
}

static void rr_FilesSent(ENetPeer *peer)
{
    if (peer->data)   // a lobby player; a late joiner gets the map in its snapshot
        Net_SendUserMapTo(peer);
}

void Net_SendGameFiles(ENetPeer *peer)
{
    if (!g_netServer || !peer) return;
    nnb_mapfiles_t const files(boardfilename, &s_rrNetFiles);
    if (s_rrFiles.begin(peer, files, rr_SendCb, "RR"))
        rr_FilesSent(peer);
}

// The file receiver (NNB_RecvFileHeader/Chunk) + dedup check live in netshared.h.

void Net_GetPackets(void)
{
    // NNBuild: not before start-up is complete. A packet can start a level.
    if (!s_netReady)
        return;

    Net_HostAdvertise();  // NNBuild: masterserver/lobby heartbeat (host only, rate-limited internally)

    if (g_netDisconnect)
    {
        Net_Disconnect();
        g_netDisconnect = 0;

        if (g_gameQuit)
            G_GameExit(" ");

        return;
    }

    if (g_netServer)
    {
        // NNBuild: once the match runs, a player from a web browser joins a
        // running match; the page is told so (webnet.cpp).
        enet_webnet_set_running(g_netMatchRunning || (g_player[myconnectindex].ps->gm & MODE_GAME));
        Net_HandleClientPackets();
        enet_poll_server_idle(g_netServer);
        Net_ScorePingPulse();

        // NNBuild: headless/dedicated auto-start. Once the pre-game lobby has the
        // requested number of players, the host launches the match for everyone using
        // the same sequence as the "Launch" menu item. Fires once (MODE_GAME then set).
        if (g_netStartNow && !g_netMatchRunning && !(g_player[myconnectindex].ps->gm & MODE_GAME)
            && numplayers >= g_netStartNowPlayers && !Net_LobbyFilesPending())
        {
            g_netStartNow = 0;
            int const playing = NNB_PlayableSlots(numplayers, RR_ScoreHostHeadless());
            LOG_F(INFO, "Starting the match with %d player%s%s", playing, playing == 1 ? "" : "s",
                  g_netLateJoin ? "; others can join while it runs" : "");
            Net_FillNewGame(&pendingnewgame, 1);
            Net_SendNewGame(1, NULL);
            Net_StartNewGame();
        }
    }
    else if (g_netClient)
    {
        Net_HandleServerPackets();
    }
}

#ifndef NETCODE_DISABLE

static void P_RemovePlayer(int32_t p);

void Net_HandleClientPackets(void)
{
    ENetEvent event;

    // pull events from the wire into the packet queue without dispatching them, once per Net_GetPackets() call
    enet_host_service(g_netServer, NULL, 0);
    s_rrFiles.poll(g_netServer, DISC_FILES_FAILED);

    // dispatch any pending events from the local packet queue
    while (enet_host_check_events(g_netServer, &event) > 0)
    {
        if (NNB_SpectatorEvent(event, NNB_PlayableSlots(g_netLateJoin ? Net_HostSlots() : numplayers, g_forceHeadless), g_netPassword[0] != 0))
            continue;
        if (s_rrFiles.handle(event, rr_FilesSent))
            continue;
        const intptr_t playeridx = (intptr_t)event.peer->data;

        if (playeridx < 0 || playeridx >= NNB_MAX_SLOTS)
        {
            enet_peer_disconnect_later(event.peer, DISC_INVALID);
            buildprint("Invalid player id (", playeridx, ") from client.\n");
            continue;
        }

        switch (event.type)
        {
        case ENET_EVENT_TYPE_CONNECT:
        {
            nnb_enetip_t const ipaddr(event.peer);

            LOG_F(INFO, "A connection from %s:%u", ipaddr.text, event.peer->address.port);

            event.peer->data = NULL;
            Net_ConfigurePeer(event.peer);
            Net_SendAcknowledge(event.peer);
            break;
        }

        case ENET_EVENT_TYPE_RECEIVE:
            /*
            initprintf ("A packet of length %u containing %s was received from player %d on channel %u.\n",
            event.packet -> dataLength,
            event.packet -> data,
            event.peer -> data,
            event.channelID);
            */
            if (event.packet->dataLength < 2)
            {
                enet_packet_destroy(event.packet);
                break;
            }
            // NNBuild: heard from (Net_HostCheckSilence)
            if (playeridx > 0 && g_netPlayerPeer[playeridx] == event.peer)
                NNB_SilenceHeard(&s_heard, (int)playeridx, timerGetTicks());
            Net_ParseClientPacket(&event);
            // broadcast takes care of enet_packet_destroy itself
            // we set the state to disconnected so enet_host_broadcast
            // doesn't send the player back his own packets
            // (NNBuild: not the packets that only a host may send.)
            if (event.packet->data[0] != PACKET_SCORE_PING && ((event.channelID == CHAN_GAMESTATE && event.packet->data[0] > PACKET_BROADCAST
                 && event.packet->data[0] < PACKET_LATEJOIN_WAIT)
                    || event.channelID == CHAN_CHAT))
            {
                const ENetPacket *pak = event.packet;
            
                event.peer->state = ENET_PEER_STATE_DISCONNECTED;
                NNB_BroadcastPlayers(g_netServer, event.channelID,
                                    enet_packet_create(pak->data, pak->dataLength, pak->flags&ENET_PACKET_FLAG_RELIABLE));
                event.peer->state = ENET_PEER_STATE_CONNECTED;
            }

            enet_packet_destroy(event.packet);
            //g_player[playeridx].ping = (event.peer->lastRoundTripTime + event.peer->roundTripTime)/2;
            break;

        case ENET_EVENT_TYPE_DISCONNECT:
        case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
            if (playeridx > 0)
                NNB_SilenceForget(&s_heard, (int)playeridx);
            Net_ClientGone(event.peer);
            break;

        default:
            break;
        }
    }
}

void Net_HandleServerPackets(void)
{
    ENetEvent event;

    enet_host_service(g_netClient, NULL, 0);

    NNB_RecvFilePoll(&s_rrRecv, "RR");
    while (!s_rrRecv.holdPush() && enet_host_check_events(g_netClient, &event) > 0)
    {
        if (event.type == ENET_EVENT_TYPE_DISCONNECT || event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT)
        {
            Net_ReceiveDisconnect(&event);
        }
        else if (event.type == ENET_EVENT_TYPE_RECEIVE)
        {
            Net_ParseServerPacket(&event);
        }

        enet_packet_destroy(event.packet);
    }
}

void Net_ParseClientPacket(ENetEvent *event)
{
    switch (event->channelID)
    {
    case CHAN_REROUTE:
    {
        nnb_reader_t r = NNB_Reader(event->packet->data, (int)event->packet->dataLength);
        int dest = NNB_Get8(&r);
        int source = NNB_Get8(&r);
        int size = 0;
        const uint8_t *const payload = NNB_GetRest(&r, &size);
        // Relayed game data has the same sender prefix and channel as
        // Net_SendPacket. Only the originating connection owns that slot.
        if (r.ok && source > 0 && source < NNB_MAX_SLOTS && g_netPlayerPeer[source] == event->peer
            && (unsigned)dest < NNB_MAX_SLOTS && size > 0 && g_netPlayerPeer[dest])
        {
            ENetPacket *netpacket = enet_packet_create(NULL, size+1, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(netpacket->data, size+1);
            NNB_Put8(&w, source);
            NNB_PutBytes(&w, payload, size);
            enet_peer_send(g_netPlayerPeer[dest], CHAN_GAME, netpacket);
            enet_host_service(g_netServer, NULL, 0);
        }
        break;
    }
    case CHAN_GAME:
    {
        // NNBuild: only from a player in the match, and only in its own name.
        intptr_t const slot = (intptr_t)event->peer->data;
        if (slot > 0 && slot < NNB_MAX_SLOTS && g_netPlayerPeer[slot] == event->peer
            && event->packet->dataLength >= 2 && event->packet->data[0] == slot)
            Net_ParsePacket(event->packet->data, event->packet->dataLength);
        break;
    }
    case CHAN_KEYS:
    case CHAN_STREAM:
        // NNBuild: the state stream goes from the host to the players only.
        break;
    default:
    {
        uint8_t *pbuf = event->packet->data;
        int32_t packbufleng = event->packet->dataLength;
        int32_t other = pbuf[--packbufleng];
        switch (pbuf[0])
        {
        //case PACKET_SLAVE_TO_MASTER:  //[1] (receive slave sync buffer)
        //    Net_ReceiveClientUpdate(event);
        //    break;

        //case PACKET_PLAYER_READY:
        //
        //    if (other == 0)
        //    {
        //        break;
        //    }
        //
        //    j = g_player[other].ps->i;
        //    Bmemcpy(g_player[other].ps, g_player[0].ps, sizeof(DukePlayer_t));
        //
        //    g_player[other].ps->i = j;
        //    changespritestat(j, STAT_PLAYER);
        //
        //    g_player[other].ps->last_extra = sprite[g_player[other].ps->i].extra = g_player[other].ps->max_player_health;
        //    sprite[g_player[other].ps->i].cstat = 1+256;
        //    actor[g_player[other].ps->i].t_data[2] = actor[g_player[other].ps->i].t_data[3] = actor[g_player[other].ps->i].t_data[4] = 0;
        //
        //    P_ResetPlayer(other);
        //    Net_SpawnPlayer(other);
        //
        //    break;

        //case PACKET_PLAYER_PING:
        //    if (g_player[myconnectindex].ps->gm & MODE_GAME)
        //    {
        //        packbuf[0] = PACKET_PLAYER_PING;
        //        packbuf[1] = myconnectindex;
        //        enet_peer_send(event->peer, CHAN_GAMESTATE, enet_packet_create(packbuf, 2, ENET_PACKET_FLAG_RELIABLE));
        //    }
        //    g_player[other].pingcnt++;
        //    break;

        case PACKET_SCORE_PING:
        {
            intptr_t const slot = (intptr_t)event->peer->data;
            if (slot > 0 && slot < NNB_MAX_SLOTS && g_netPlayerPeer[slot] == event->peer)
                NNB_PingSkinEcho(pbuf, packbufleng, (int)slot);
            break;
        }
        case PACKET_AUTH:
            Net_ReceiveChallenge(pbuf, packbufleng, event);
            break;

        case PACKET_SERVER_COMMAND:  // NNBuild: server scripts; the sender is the connection's player
        {
            intptr_t const slot = (intptr_t)event->peer->data;
            if (slot > 0 && slot < NNB_MAX_SLOTS && g_netPlayerPeer[slot] == event->peer && packbufleng >= 2)
            {
                char text[NET_SCRIPT_TEXT_MAX + 1];
                nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
                int length = 0;
                const uint8_t *const p = NNB_GetRest(&r, &length);
                length = min<int32_t>(length, NET_SCRIPT_TEXT_MAX);
                Bmemcpy(text, p, length);
                text[length] = 0;
                RR_ScriptPacket(slot, 1, text);
            }
            break;
        }

        default:
            Net_ParsePacketCommon(pbuf, packbufleng, 0);
            break;
        }
        break;
    }
    }

#if 0
    initprintf("Received Packet: type: %d : len %d\n", pbuf[0], packbufleng);
#endif
}

void Net_ParseServerPacket(ENetEvent *event)
{
    if (event->packet->dataLength < 2)
        return;
    if (event->channelID == CHAN_KEYS && (event->packet->dataLength < 2 || event->packet->data[1] != PACKET_RESYNC_STATE))
        return;
    if (event->channelID == CHAN_GAME || event->channelID == CHAN_KEYS)
    {
        // A newcomer the match takes in without stopping: the host's tick
        // inputs from the tick it comes in at, kept until it has the state of
        // the match (Net_LateJoinEnter); and the pieces of the state stream's
        // first key, which come right behind them (the state's load would
        // throw them away: G_ClearFIFO, Net_ResyncNewCount).
        if ((s_waitingForSlot || s_lateJoinWaiting) && event->packet->dataLength >= 2
            && (event->packet->data[1] == PACKET_TYPE_MASTER_TO_SLAVE || event->packet->data[1] == PACKET_RESYNC_STATE))
        {
            s_heldTicks.emplace_back(event->packet->data, event->packet->data + event->packet->dataLength);
            return;
        }
        Net_ParsePacket(event->packet->data, event->packet->dataLength);
        return;
    }
    if (event->channelID == CHAN_STREAM)
    {
        // NNBuild: the state stream (see "The state stream" further down): a
        // packet of the host's state, as it came. It is only put with the
        // others here; a state is taken between two ticks.
        // (A newcomer to a match that did not stop keeps those that come
        // before it is in, its first key among them, for then: its state and
        // the stream go on two channels, and a key it threw away was sent
        // again only seconds later.)
        if (s_waitingForSlot || s_lateJoinWaiting)
        {
            s_heldStream.emplace_back(event->packet->data, event->packet->data + event->packet->dataLength);
            return;
        }
        Net_StreamGotDatagram(event->packet->data, (int32_t)event->packet->dataLength);
        return;
    }
    uint8_t *pbuf = event->packet->data;
    int32_t packbufleng = event->packet->dataLength;
   // input_t *nsyn;

    --packbufleng;  //    int32_t other = pbuf[--packbufleng];

#if 0
    initprintf("Received Packet: type: %d : len %d\n", pbuf[0], packbufleng);
#endif
    switch (pbuf[0])
    {

    //case PACKET_MAP_STREAM:
    //
    //    if (!(g_player[myconnectindex].ps->gm & MODE_GAME))
    //        return;
    //
    //    Net_ReceiveMapUpdate(event);
    //
    //    break;

    case PACKET_NEW_GAME:
        Net_ReceiveNewGame(event);
        break;

    case NNB_FILE_HEADER:   // NNBuild: host is pushing custom content to us
        NNB_RecvFileHeader(&s_rrRecv, pbuf, (int)event->packet->dataLength, "RR",
                           RRDEMO ? "redneckrampage_demo" : RRRA ? "redneckrampagera" : "redneckrampage",
                           [](uint32_t id, uint8_t reply) { NNB_EnetFileReply(g_netClientPeer, CHAN_FILES, id, reply); });
        break;

    case NNB_FILE_CHUNK:
        NNB_RecvFileChunk(&s_rrRecv, pbuf, (int)event->packet->dataLength, "RR");
        break;

    case PACKET_ACK:
        Net_ReceiveAcknowledge(pbuf, packbufleng);
        break;

    case PACKET_NUM_PLAYERS:
        Net_ReceiveNewPlayer(event->packet->data, event->packet->dataLength);
        break;

    case PACKET_PLAYER_INDEX:
        Net_ReceivePlayerIndex(event->packet->data, event->packet->dataLength);
        break;

    case PACKET_PLAYER_DISCONNECTED:
        // NNBuild: before the match only. While a match runs, a player leaves
        // at a tick (Net_PlayerLeaves), on every machine at the same one.
        if (g_netMatchRunning)
            break;
    {
        nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
        int32_t const who = NNB_Get8(&r), players = NNB_Get8(&r), multimode = NNB_Get8(&r), most = NNB_Get8(&r);
        if (!r.ok)
            break;
        P_RemovePlayer(who);
        numplayers = players;
        ud.multimode = multimode;
        g_mostConcurrentPlayers = most;
        break;
    }

    case PACKET_LATEJOIN_WAIT:
        // Keep any ticks which overtook this offer. Missing even one shifts
        // the delta base and the periodic lead byte for the whole match.
        s_waitingForSlot = false;
        s_lateJoinWaiting = 1;
        s_joinGoHere = 0;
        NNB_ChunkInFree(&s_joinState);
        LOG_F(INFO, "The match is running. Waiting for the host to send its state");
        G_AddUserQuote("Joining the match...");
        NNB_JoiningStart(&s_coming, timerGetTicks());
        Net_JoiningService();
        break;

    case PACKET_LATEJOIN_STATE:
        Net_ReceiveLateJoinState(event->packet->data, event->packet->dataLength);
        break;

    case PACKET_LATEJOIN_GO:
        Net_ReceiveLateJoinGo(event->packet->data, event->packet->dataLength, 1);
        break;

    case PACKET_SERVER_MESSAGE:  // NNBuild: server scripts
        if (packbufleng >= 2)
        {
            char text[NET_SCRIPT_TEXT_MAX + 1];
            nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
            int length = 0;
            const uint8_t *const p = NNB_GetRest(&r, &length);
            length = min<int32_t>(length, NET_SCRIPT_TEXT_MAX);
            Bmemcpy(text, p, length);
            text[length] = 0;
            RR_ScriptPacket(0, 0, text);
        }
        break;
    case PACKET_SCORE_PING:  // NNBuild: the players' pings, for the player list
    {
        uint8_t reply[NNB_ECHO_ROOM + 1];
        int const n = NNB_PingSkinReply(&s_scorePing, pbuf, packbufleng, connecthead, myconnectindex, reply);
        // A tab without animation frames still receives score probes.
        // Echo them so the host can distinguish it from a lost player.
        if (n > 0 && g_netClientPeer)
        {
            reply[n] = myconnectindex;
            enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(reply, n + 1, ENET_PACKET_FLAG_RELIABLE));
        }
        break;
    }

    //case PACKET_PLAYER_SPAWN:
    //    if (!(g_player[myconnectindex].ps->gm & MODE_GAME)) break;
    //
    //    P_ResetPlayer(pbuf[1]);
    //    Bmemcpy(&g_player[pbuf[1]].ps->pos.x, &pbuf[2], sizeof(vec3_t) * 2);
    //    Bmemcpy(&sprite[g_player[pbuf[1]].ps->i], &pbuf[2], sizeof(vec3_t));
    //    break;

    //case PACKET_PLAYER_PING:
    //    g_player[0].pingcnt++;
    //    return;

    //case PACKET_FRAG:
    //    if (!(g_player[myconnectindex].ps->gm & MODE_GAME)) break;
    //    g_player[pbuf[1]].ps->frag_ps = pbuf[2];
    //    actor[g_player[pbuf[1]].ps->i].picnum = pbuf[3];
    //    ticrandomseed = B_UNBUF32(&pbuf[4]);
    //    P_FragPlayer(pbuf[1]);
    //    break;

    default:
        Net_ParsePacketCommon(pbuf, packbufleng, 1);
        break;
    }
}

void Net_SendPacket(int dest, uint8_t *pbuf, int32_t packbufleng)
{
    if (g_networkMode == NET_SERVER)
    {
        if (!g_netServer)
            return;
        if (g_netPlayerPeer[dest] != NULL)
        {
            ENetPacket* packet = enet_packet_create(NULL, packbufleng+1, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(packet->data, packbufleng+1);
            NNB_Put8(&w, myconnectindex);
            NNB_PutBytes(&w, pbuf, packbufleng);
            enet_peer_send(g_netPlayerPeer[dest], CHAN_GAME, packet);
            enet_host_service(g_netServer, NULL, 0);
        }
    }
    if (g_networkMode == NET_CLIENT)
    {
        if (!g_netClient)
            return;
        if (dest == 0)
        {
            ENetPacket *packet = enet_packet_create(NULL, packbufleng+1, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(packet->data, packbufleng+1);
            NNB_Put8(&w, myconnectindex);
            NNB_PutBytes(&w, pbuf, packbufleng);
            enet_peer_send(g_netClientPeer, CHAN_GAME, packet);
        }
        else
        {
            ENetPacket * packet = enet_packet_create(NULL, packbufleng+2, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(packet->data, packbufleng+2);
            NNB_Put8(&w, dest);
            NNB_Put8(&w, myconnectindex);
            NNB_PutBytes(&w, pbuf, packbufleng);
            enet_peer_send(g_netClientPeer, CHAN_REROUTE, packet);
        }
        enet_host_service(g_netClient, NULL, 0);
    }
}

void Net_ParsePacketCommon(uint8_t *pbuf, int32_t packbufleng, int32_t serverpacketp)
{
    switch (pbuf[0])
    {
    case PACKET_MESSAGE:
        Net_ReceiveMessage(pbuf, packbufleng);
        break;

    case PACKET_CLIENT_INFO:
        Net_ReceiveClientInfo(pbuf, packbufleng, serverpacketp);
        break;

    case PACKET_RTS:
    {
        nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
        int const sound = NNB_Get8(&r);
        if (r.ok)
            G_StartRTS(sound, 0);
        break;
    }

    case PACKET_USER_MAP:
        Net_ReceiveUserMapName(pbuf, packbufleng);
        break;

    case PACKET_MAP_VOTE:
        Net_ReceiveMapVote(pbuf, packbufleng);
        break;

    case PACKET_MAP_VOTE_INITIATE: // call map vote
        Net_ReceiveMapVoteInitiate(pbuf, packbufleng);
        break;

    case PACKET_MAP_VOTE_CANCEL: // cancel map vote
        Net_ReceiveMapVoteCancel(pbuf, packbufleng);
        break;
    }
}

////////////////////////////////////////////////////////////////////////////////
// Acknowledgement Packets

void Net_SendAcknowledge(ENetPeer *client)
{
    if (!g_netServer)
        return;

    nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
    NNB_Put8(&w, PACKET_ACK);
    NNB_Put8(&w, myconnectindex);

    enet_peer_send(client, CHAN_GAMESTATE, enet_packet_create(&tempbuf[0], w.len, ENET_PACKET_FLAG_RELIABLE));
}

void Net_ReceiveAcknowledge(uint8_t *pbuf, int32_t packbufleng)
{
    UNREFERENCED_PARAMETER(pbuf); // remove when this variable is used
    UNREFERENCED_PARAMETER(packbufleng); // remove when this variable is used
    Net_SendChallenge();
}

////////////////////////////////////////////////////////////////////////////////
// Challenge Packets

// sends the version and a simple crc32 of the current password, all verified by the server before the connection can continue
void Net_SendChallenge()
{
    if (!g_netClientPeer)
    {
        return;
    }

    s_waitingForSlot = true;
    nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
    NNB_Put8(&w, PACKET_AUTH);
    NNB_Put16(&w, BYTEVERSION);
    NNB_Put16(&w, NETVERSION);
    NNB_Put32(&w, Bcrc32((uint8_t *)g_netPassword, Bstrlen(g_netPassword), 0));

    // NNBuild: who this player is. A host whose match is running needs it
    // before it lets the player in.
    netjoininfo_t info;
    Net_FillJoinInfo(&info);
    Net_PutJoinInfo(&w, info);

    NNB_Put8(&w, myconnectindex);

    enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(&tempbuf[0], w.len, ENET_PACKET_FLAG_RELIABLE));
}

void Net_ReceiveChallenge(uint8_t *pbuf, int32_t packbufleng, ENetEvent *event)
{
    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
    const uint16_t byteVersion = NNB_Get16(&r);
    const uint16_t netVersion = NNB_Get16(&r);
    const uint32_t crc = NNB_Get32(&r);

    // NNBuild: a second challenge from a connection that has a place already.
    if (event->peer->data != NULL)
        return;

    if (byteVersion != BYTEVERSION || netVersion != NETVERSION)
    {
        enet_peer_disconnect_later(event->peer, DISC_VERSION_MISMATCH);
        LOG_F(WARNING, "Refused a player with another version of the program or other game data (%u.%u, this is %u.%u)",
              byteVersion, netVersion, (unsigned)BYTEVERSION, (unsigned)NETVERSION);
        return;
    }
    if (crc != Bcrc32((uint8_t *)g_netPassword, Bstrlen(g_netPassword), 0))
    {
        enet_peer_disconnect_later(event->peer, DISC_BAD_PASSWORD);
        LOG_F(WARNING, "Refused a player with a wrong password");
        return;
    }

    if (g_netMatchRunning || (g_player[myconnectindex].ps->gm&MODE_GAME))
    {
        netjoininfo_t info;
        Net_GetJoinInfo(&r, &info);

        if (!g_netLateJoin || !r.ok)
        {
            enet_peer_disconnect_later(event->peer, DISC_GAME_STARTED);
            LOG_F(INFO, "Refused a player: the match has started (--latejoin lets players join it)");
            return;
        }

        Net_QueueLateJoin(event->peer, &info);
        return;
    }

    Net_SyncPlayer(event);
}

////////////////////////////////////////////////////////////////////////////////
// Num Players Packets

static void P_RemovePlayer(int32_t p)
{
    // server obviously can't leave the game, and index 0 shows up for disconnect events from
    // players that haven't gotten far enough into the connection process to get a player ID

    if (p <= 0) return;

    g_player[p].playerquitflag = 0;

    Bsprintf(recbuf,"%s^00 left",g_player[p].user_name);
    G_AddUserQuote(recbuf);
}

void Net_SendNewPlayer(int32_t newplayerindex)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_NUM_PLAYERS);
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, g_mostConcurrentPlayers);
    NNB_Put8(&w, ud.multimode);
    NNB_Put8(&w, newplayerindex);
    NNB_Put8(&w, g_networkMode);
    NNB_Put8(&w, myconnectindex);
    NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(packbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
}

void Net_ReceiveNewPlayer(uint8_t *pbuf, int32_t packbufleng)
{
    int32_t i;

    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
    int32_t const players = NNB_Get8(&r), most = NNB_Get8(&r), multimode = NNB_Get8(&r), newPlayer = NNB_Get8(&r);
    if (!r.ok || newPlayer >= NNB_MAX_SLOTS || most < 1 || most > NNB_MAX_SLOTS)
        return;

    numplayers = players;
    g_mostConcurrentPlayers = most;
    ud.multimode = multimode;
    if (newPlayer) // ID of new player
    {
        g_player[newPlayer].playerquitflag = 1;

        if (!g_player[newPlayer].ps)
        {
            g_player[newPlayer].ps = (DukePlayer_t *) Xcalloc(1,sizeof(DukePlayer_t));
        }
        if (!g_player[newPlayer].inputBits)
        {
            g_player[newPlayer].inputBits = (input_t *) Xcalloc(1,sizeof(input_t));
        }
    }

//#ifndef NETCODE_DISABLE
//    if (pbuf[5] == NET_DEDICATED_SERVER)
//    {
//        g_networkMode = NET_DEDICATED_CLIENT;
//    }
//#endif

    for (i=0; i<g_mostConcurrentPlayers-1; i++)
    {
        connectpoint2[i] = i+1;
    }

    connectpoint2[g_mostConcurrentPlayers-1] = -1;

    S_PlaySound(DUKE_GETWEAPON2);

    // myconnectindex is 0 until we get PACKET_PLAYER_INDEX
    if (myconnectindex != 0)
    {
        Net_SendClientInfo();
    }
}

////////////////////////////////////////////////////////////////////////////////
// Player Index Packets

void Net_SendPlayerIndex(int32_t index, ENetPeer *peer)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_PLAYER_INDEX);
    NNB_Put8(&w, index);
    NNB_Put8(&w, myconnectindex);
    NNB_ForgetSkin(index);
    g_netPlayerPeer[index] = peer;
    enet_peer_send(peer, CHAN_GAMESTATE, enet_packet_create(packbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
}

void Net_ReceivePlayerIndex(uint8_t *pbuf, int32_t packbufleng)
{
    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
    int32_t const index = NNB_Get8(&r);
    if (!r.ok || index >= NNB_MAX_SLOTS)
        return;

    // Lobby admission. The level's ready barrier starts a new tick count.
    s_waitingForSlot = false;
    s_heldTicks.clear();
    s_heldStream.clear();
    myconnectindex = index;
    g_player[myconnectindex].playerquitflag = 1;
    Net_SendClientInfo();
}

////////////////////////////////////////////////////////////////////////////////
// Client Info Packets

void Net_SendClientInfo(void)
{
    if ((unsigned)myconnectindex >= NNB_MAX_SLOTS)
        return;
    Bstrncpyz(g_player[myconnectindex].user_name, szPlayerName, sizeof(g_player[myconnectindex].user_name));

    if (numplayers < 2 || !g_player[myconnectindex].ps)
        return;

    auto &local = g_player[myconnectindex];
    local.ps->aim_mode = ud.mouseaiming;
    local.ps->auto_aim = ud.config.AutoAim;
    local.ps->weaponswitch = ud.weaponswitch;
    local.ps->palookup = local.pcolor = ud.color;
    local.pteam = ud.team;
    for (int i=0; i<10; i++) local.wchoice[i] = g_player[0].wchoice[i];

    // The host sends ordinary profiles on behalf of its bot slots.
    auto send = [](int slot) {
        auto const &pl = g_player[slot];
        nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
        NNB_Put8(&w, PACKET_CLIENT_INFO);
        NNB_PutBytes(&w, pl.user_name, Bstrlen(pl.user_name)+1);
        NNB_Put8(&w, pl.ps->aim_mode);
        NNB_Put8(&w, pl.ps->auto_aim);
        NNB_Put8(&w, pl.ps->weaponswitch);
        NNB_Put8(&w, pl.pcolor);
        NNB_Put8(&w, pl.pteam);
        for (int i=0; i<10; ++i) NNB_Put8(&w, (uint8_t)pl.wchoice[i]);
        NNB_Put8(&w, slot);
        if (g_netClient)
            enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(tempbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
        else if (g_netServer)
            NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(tempbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
    };
    send(myconnectindex);
    if (g_netServer)
        for (int i = 1; i <= nnbots::count; ++i)
            if (g_player[i].playerquitflag) send(i);
}

void Net_ReceiveClientInfo(uint8_t *pbuf, int32_t packbufleng, int32_t fromserver)
{
    // The message, then the sender (the caller left it out of packbufleng).
    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng + 1, 1);
    int32_t const other = pbuf[packbufleng];
    if ((unsigned)other >= NNB_MAX_SLOTS || !g_player[other].ps)
        return;

    // the name, up to its 0
    char name[sizeof(g_player[0].user_name)];
    int n = 0;
    for (uint8_t c; (c = NNB_Get8(&r)) != 0 && r.ok;)
        if (n < (int)sizeof(name) - 1)
            name[n++] = c;
    name[n] = 0;
    uint8_t settings[5], wchoice[10];
    NNB_GetBytes(&r, settings, sizeof(settings));
    NNB_GetBytes(&r, wchoice, sizeof(wchoice));
    if (!r.ok)
        return;

    if (Bstrcmp(g_player[other].user_name, name))
        LOG_F(INFO, "Player %d's name is now %s", other, name);
    if (g_player[other].pcolor != settings[3])
        LOG_F(INFO, "Player %d's colour is now %d", other, settings[3]);
    Bstrcpy(g_player[other].user_name, name);
    g_player[other].ps->aim_mode = settings[0];
    g_player[other].ps->auto_aim = settings[1];
    g_player[other].ps->weaponswitch = settings[2];
    g_player[other].ps->palookup = g_player[other].pcolor = settings[3];
    g_player[other].pteam = settings[4];
    {
        // NNBuild: the new colour on that player's body at once, as its own
        // computer did (G_UpdatePlayerFromMenu), not at its next life.
        int const body = g_player[other].ps->i;
        if ((unsigned)body < MAXSPRITES && sprite[body].picnum == APLAYER && sprite[body].pal != 1)
            sprite[body].pal = g_player[other].pcolor;
    }

    for (int i = 0; i < 10; i++)
        g_player[other].wchoice[i] = wchoice[i];

    if (fromserver)
    {
        g_player[other].playerquitflag = 1;
    }
}

////////////////////////////////////////////////////////////////////////////////
// Map Name Packets

void Net_SendUserMapName(void)
{
    Net_SendUserMapTo(nullptr);
}

static void Net_SendUserMapTo(ENetPeer *peer)
{
    int32_t j;

    if (numplayers < 2)
        return;

    Bcorrectfilename(boardfilename,0);

    // user map name is sent with a NUL at the end
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_USER_MAP);
    NNB_PutBytes(&w, boardfilename, Bstrlen(boardfilename)+1);
    NNB_Put8(&w, myconnectindex);
    j = w.len;

    if (peer)
        enet_peer_send(peer, CHAN_GAMESTATE, enet_packet_create(packbuf, j, ENET_PACKET_FLAG_RELIABLE));
    else if (g_netClient)
    {
        enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(packbuf, j, ENET_PACKET_FLAG_RELIABLE));
    }
    else if (g_netServer)
    {
        NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(packbuf, j, ENET_PACKET_FLAG_RELIABLE));
    }
}

void Net_ReceiveUserMapName(uint8_t *pbuf, int32_t packbufleng)
{
    int32_t i;

    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
    int length = 0;
    const uint8_t *const name = NNB_GetRest(&r, &length);
    length = clamp(length, 0, (int)sizeof(boardfilename) - 1);
    Bmemcpy(boardfilename, name, length);
    boardfilename[length] = 0;
    Bcorrectfilename(boardfilename,0);
    if (boardfilename[0] != 0)
    {
        i = kopen4loadfrommod(boardfilename, 0);
        if (i == buildvfs_kfd_invalid)
        {
            // File offers carry the basename. A launcher may have put the
            // host's map in a subdirectory the client does not share.
            const char *const basename = NNB_XferBaseName(boardfilename);
            if (basename != boardfilename && basename[0])
            {
                i = kopen4loadfrommod(basename, 0);
                if (i != buildvfs_kfd_invalid)
                    Bmemmove(boardfilename, basename, Bstrlen(basename) + 1);
            }
        }
        if (i == buildvfs_kfd_invalid)
        {
            Bmemset(boardfilename, 0, sizeof(boardfilename));
            Net_SendUserMapName();
        }
        else kclose(i);
    }

    if (ud.m_level_number == 7 && ud.m_volume_number == 0 && boardfilename[0] == 0)
        ud.m_level_number = 0;
}

void Net_BeginMessage(void)
{
    KB_FlushKeyboardQueue();
    CONTROL_ClearButton(gamefunc_SendMessage);
    typebuf[0] = 0;
    static_assert(TYPEBUFSIZE >= 121, "chat buffer");
    OSD_BeginChat(typebuf, 121, [] {
        return g_player[myconnectindex].ps &&
            (g_player[myconnectindex].ps->gm & (MODE_TYPE|MODE_SENDTOWHOM)) == MODE_TYPE;
    });
}

void Net_SendMessage(void)
{

    if (g_player[myconnectindex].ps->gm&MODE_SENDTOWHOM)
    {
        int32_t i, j;
        if (g_chatPlayer != -1 || ud.multimode < 3)
        {
            recbuf[0]  = 0;

            if (ud.multimode < 3)
                g_chatPlayer = 2;

            if (typebuf[0] == '/' && Btoupper(typebuf[1]) == 'M' && Btoupper(typebuf[2]) == 'E')
            {
                Bstrcat(recbuf,"* ");
                i = 3, j = Bstrlen(typebuf);
                Bstrcpy(tempbuf,typebuf);
                while (i < j)
                {
                    typebuf[i-3] = tempbuf[i];
                    i++;
                }
                typebuf[i-3] = '\0';
                Bstrcat(recbuf,g_player[myconnectindex].user_name);
            }
            else
            {
                Bstrcat(recbuf,g_player[myconnectindex].user_name);
                Bstrcat(recbuf,": ");
            }

            Bstrcat(recbuf,"^00");
            Bstrcat(recbuf,typebuf);
            j = Bstrlen(recbuf);
            recbuf[j] = 0;

            if (g_chatPlayer >= ud.multimode && RR_ScriptChatCommand(typebuf))
            {
                // NNBuild: "!help" and the like go to the host's script only
                G_AddUserQuote(recbuf);
            }
            else if (g_chatPlayer >= ud.multimode)
            {
                // to everybody (255): the line, then the sender
                uint8_t message[2 + sizeof(recbuf) + 1];
                nnb_writer_t w = NNB_Writer(message, sizeof(message));
                NNB_Put8(&w, PACKET_MESSAGE);
                NNB_Put8(&w, 255);
                NNB_PutBytes(&w, recbuf, j);
                NNB_Put8(&w, myconnectindex);
                if (g_netServer) NNB_BroadcastPlayers(g_netServer, CHAN_CHAT, enet_packet_create(message, w.len, 0));
                else if (g_netClient) enet_peer_send(g_netClientPeer, CHAN_CHAT, enet_packet_create(message, w.len, 0));
                G_AddUserQuote(recbuf);
            }
            g_chatPlayer = -1;
            g_player[myconnectindex].ps->gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
        }
        else if (g_chatPlayer == -1)
        {
            j = 50;
            gametext_center(j, "Send message to...");
            j += 8;
            for (TRAVERSE_CONNECT(i))
            {
                if (i == myconnectindex)
                {
                    minitextshade((320>>1)-40+1,j+1,"A/ENTER - ALL",26,0,2+8+16);
                    minitext((320>>1)-40,j,"A/ENTER - ALL",0,2+8+16);
                    j += 7;
                }
                else
                {
                    Bsprintf(recbuf,"      %d - %s",i+1,g_player[i].user_name);
                    minitextshade((320>>1)-40-6+1,j+1,recbuf,26,0,2+8+16);
                    minitext((320>>1)-40-6,j,recbuf,0,2+8+16);
                    j += 7;
                }
            }
            minitextshade((320>>1)-40-4+1,j+1,"    ESC - Abort",26,0,2+8+16);
            minitext((320>>1)-40-4,j,"    ESC - Abort",0,2+8+16);
            j += 7;

            mpgametext(mpgametext_x, ud.screen_size > 0 ? (200-45)<<16 : (200-8)<<16, typebuf, 0, 0, 0, 0);

            if (KB_KeyWaiting())
            {
                i = KB_GetCh();

                if (i == 'A' || i == 'a' || i == 13)
                    g_chatPlayer = ud.multimode;
                else if (i >= '1' || i <= (ud.multimode + '1'))
                    g_chatPlayer = i - '1';
                else
                {
                    g_chatPlayer = ud.multimode;
                    if (i == 27)
                    {
                        g_player[myconnectindex].ps->gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
                        g_chatPlayer = -1;
                    }
                    else
                        typebuf[0] = 0;
                }

                KB_ClearKeyDown(sc_1);
                KB_ClearKeyDown(sc_2);
                KB_ClearKeyDown(sc_3);
                KB_ClearKeyDown(sc_4);
                KB_ClearKeyDown(sc_5);
                KB_ClearKeyDown(sc_6);
                KB_ClearKeyDown(sc_7);
                KB_ClearKeyDown(sc_8);
                KB_ClearKeyDown(sc_A);
                KB_ClearKeyDown(sc_Escape);
                KB_ClearKeyDown(sc_Enter);
            }
        }
    }
    else
    {
        int const hitstate = OSD_ChatResult();
        if (!hitstate) OSD_DrawChat(ydim * (ud.screen_size > 1 ? 72 : 87) / 100);

        if (hitstate == 1)
        {
            KB_ClearKeyDown(sc_Enter);
            if (Bstrlen(typebuf) == 0)
            {
                g_player[myconnectindex].ps->gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
                return;
            }
            if (ud.automsg)
            {
                if (SHIFTS_IS_PRESSED) g_chatPlayer = -1;
                else g_chatPlayer = ud.multimode;
            }
            g_player[myconnectindex].ps->gm |= MODE_SENDTOWHOM;
        }
        else if (hitstate == -1)
            g_player[myconnectindex].ps->gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
        else pub = NUMPAGES;
    }
}

// NNBuild: server scripts (scripting.cpp). Chat only: shown, never simulated.
// The packet ends with the sender's number, as the other packets of this
// channel; the receiver takes the sender from the connection instead.
void Net_SendServerText(int32_t dest, int32_t command, const char *text)
{
    uint8_t packet[1 + NET_SCRIPT_TEXT_MAX + 2];
    int32_t const length = min<int32_t>(Bstrlen(text), NET_SCRIPT_TEXT_MAX);
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, command ? PACKET_SERVER_COMMAND : PACKET_SERVER_MESSAGE);
    NNB_PutBytes(&w, text, length);
    NNB_Put8(&w, 0);
    NNB_Put8(&w, myconnectindex);  // the sender, last, as in the other packets of this channel
    ENetPacket *const enetPacket = enet_packet_create(packet, w.len, ENET_PACKET_FLAG_RELIABLE);
    if (command)
    {
        if (g_netClient && g_netClientPeer)
            enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enetPacket);
        else
            enet_packet_destroy(enetPacket);
    }
    else if (g_netServer && (unsigned)dest < NNB_MAX_SLOTS && g_netPlayerPeer[dest])
        enet_peer_send(g_netPlayerPeer[dest], CHAN_GAMESTATE, enetPacket);
    else
        enet_packet_destroy(enetPacket);
}

static void Net_StartServerSelection()
{
    // Starting a closed match before the first player arrives would
    // refuse every connection. Keep the lobby open until it can start.
    if (g_forceHeadless && !g_netMatchRunning && !g_netLateJoin && numplayers < 2)
    {
        LOG_F(INFO, "Map selected. Waiting for players.");
        return;
    }
    Net_FillNewGame(&pendingnewgame, 1);
    Net_SendNewGame(1, NULL);
    Net_StartNewGame();
}

void Net_ServerChangeUserMap(const char *filename)
{
    if (!g_netServer)
        return;

    // Files, the selected filename and NEW_GAME use the same reliable ENet
    // channel. Each client therefore finishes writing the map before loading.
    Bstrncpyz(boardfilename, filename, sizeof(boardfilename));
    Net_RefreshQueuedMaps();
    nnb_mapfiles_t const files(boardfilename);
    for (size_t i = 0; i < g_netServer->peerCount; ++i)
    {
        auto &peer = g_netServer->peers[i];
        if (peer.state == ENET_PEER_STATE_CONNECTED && peer.data)
            for (int j = 0; j < files.count; ++j)
                rr_SendFile(&peer, files.path[j], j + 1, files.count);
    }
    Net_SendUserMapName();
    ud.m_volume_number = 0;
    ud.m_level_number = 7;
    LOG_F(INFO, "Changing map to %s", boardfilename);
    Net_StartServerSelection();
}

void Net_ListServerPlayers()
{
    OSD_Printf("Connected clients:\n");
    for (int slot = 1; slot < NNB_MAX_SLOTS; ++slot)
    {
        ENetPeer *const peer = g_netPlayerPeer[slot];
        if (!peer || peer->state != ENET_PEER_STATE_CONNECTED || (intptr_t)peer->data != slot)
            continue;
        nnb_enetip_t const ipaddr(peer);
        OSD_Printf("%d %s %s\n", slot, ipaddr.text, g_player[slot].user_name);
    }
}

void Net_ServerChangeLevel(int32_t volume, int32_t level)
{
    if (!g_netServer)
        return;
    // A level the data has no map for (the demo of 1997 names levels it
    // lacks) would send every player back to the menu. (The demo loads maps
    // from its GRP only, as engineLoadBoard is told in G_EnterLevel.)
    char const *const filename = g_mapInfo[volume * MAXLEVELS + level].filename;
    if (!filename || !testkopen(filename, VOLUMEONE))
    {
        OSD_Printf("changelevel: E%dL%d has no map here (%s)\n", volume + 1, level + 1, filename ? filename : "none");
        return;
    }
    if (boardfilename[0])
    {
        boardfilename[0] = 0;
        Net_SendUserMapName();
    }
    ud.m_volume_number = volume;
    ud.m_level_number = level;
    LOG_F(INFO, "changelevel: the host starts E%dL%d for every player", volume + 1, level + 1);
    Net_StartServerSelection();
}

void Net_ReceiveMessage(uint8_t *pbuf, int32_t packbufleng)
{
    // to whom, then the line (the sender was left out of packbufleng)
    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 2);
    int length = 0;
    const uint8_t *const text = NNB_GetRest(&r, &length);
    length = clamp(length, 0, (int)sizeof(recbuf) - 1);
    Bmemcpy(recbuf, text, length);
    recbuf[length] = 0;

    G_AddUserQuote(recbuf);
    S_PlaySound(EXITMENUSOUND);

    pus = pub = NUMPAGES;
}

////////////////////////////////////////////////////////////////////////////////
// New Game Packets

void Net_StartNewGame()
{
    bool const changingLevel = g_netMatchRunning;
    int32_t i;

    // NNBuild: the players of this game are the ones the host named, whatever
    // slots they have. From here on the list only changes at a tick.
    Net_ApplyRoster(pendingnewgame.roster);
    nnbots::reset();
    g_netMatchRunning = 1;
    Bmemset(s_quitPending, 0, sizeof(s_quitPending));
    Net_ResyncForget();

    // (a host that starts alone has told nobody its name yet, itself included)
    Bstrncpyz(g_player[myconnectindex].user_name, szPlayerName, sizeof(g_player[myconnectindex].user_name));

    for (TRAVERSE_CONNECT(i))
    {
        P_ResetWeapons(i);
        P_ResetInventory(i);
        //g_player[i].revision = 0;
    }

    Net_ExtractNewGame(&pendingnewgame, 0);
    G_NewGame(ud.volume_number,ud.level_number,ud.player_skill);
    ud.coop = ud.m_coop;

    //g_netMapRevision = 0;

    if (G_EnterLevel(MODE_GAME, changingLevel))
    {
        G_BackToMenu();
    }
}

void Net_NotifyNewGame()
{
}

// newgame_t as it travels, field by field (one byte each except the roster).
static int32_t Net_PackNewGame(uint8_t *out, int32_t size, const newgame_t &g)
{
    nnb_writer_t w = NNB_Writer(out, size);
    NNB_Put8(&w, g.header);
    NNB_Put8(&w, g.connection);
    NNB_Put8(&w, g.level_number);
    NNB_Put8(&w, g.volume_number);
    NNB_Put8(&w, g.player_skill);
    NNB_Put8(&w, g.monsters_off);
    NNB_Put8(&w, g.respawn_monsters);
    NNB_Put8(&w, g.respawn_items);
    NNB_Put8(&w, g.respawn_inventory);
    NNB_Put8(&w, g.marker);
    NNB_Put8(&w, g.ffire);
    NNB_Put8(&w, g.noexits);
    NNB_Put8(&w, g.coop);
    NNB_Put32(&w, g.roster);
    NNB_Put8(&w, g.hostspectates);
    NNB_Put8(&w, g.async);
    return w.ok ? w.len : 0;
}

// False if the message is too short.
static bool Net_UnpackNewGame(const uint8_t *in, int32_t size, newgame_t *g)
{
    nnb_reader_t r = NNB_Reader(in, size);
    g->header = (int8_t)NNB_Get8(&r);
    g->connection = (int8_t)NNB_Get8(&r);
    g->level_number = (int8_t)NNB_Get8(&r);
    g->volume_number = (int8_t)NNB_Get8(&r);
    g->player_skill = (int8_t)NNB_Get8(&r);
    g->monsters_off = (int8_t)NNB_Get8(&r);
    g->respawn_monsters = (int8_t)NNB_Get8(&r);
    g->respawn_items = (int8_t)NNB_Get8(&r);
    g->respawn_inventory = (int8_t)NNB_Get8(&r);
    g->marker = (int8_t)NNB_Get8(&r);
    g->ffire = (int8_t)NNB_Get8(&r);
    g->noexits = (int8_t)NNB_Get8(&r);
    g->coop = (int8_t)NNB_Get8(&r);
    g->roster = NNB_Get32(&r);
    g->hostspectates = (int8_t)(NNB_Get8(&r) != 0);
    g->async = (int8_t)(NNB_Get8(&r) != 0);
    return r.ok;
}

void Net_SendNewGame(int32_t frommenu, ENetPeer *peer)
{
    newgame_t newgame = {};

    newgame.header = PACKET_NEW_GAME;
    Net_FillNewGame(&newgame, frommenu);

    uint8_t buf[sizeof(newgame_t)];
    int32_t const size = Net_PackNewGame(buf, sizeof(buf), newgame);

    if (peer)
    {
        enet_peer_send(peer, CHAN_GAMESTATE, enet_packet_create(buf, size, ENET_PACKET_FLAG_RELIABLE));
    }
    else
    {
        NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(buf, size, ENET_PACKET_FLAG_RELIABLE));
    }
}

void Net_ReceiveNewGame(ENetEvent *event)
{
    // NNBuild: not for a player who has no place yet or waits to be let into
    // a running match; the host lets that player in once the new level runs.
    newgame_t newgame;
    if (!Net_UnpackNewGame(event->packet->data, (int32_t)event->packet->dataLength, &newgame) || myconnectindex == 0 || s_lateJoinWaiting)
        return;

    if (!(newgame.roster & (1u << myconnectindex)))
        return;

    if ((vote_map + vote_episode + voting) != -3)
        G_AddUserQuote("Vote Succeeded");

    pendingnewgame = newgame;
    Net_StartNewGame();

    //packbuf[0] = PACKET_PLAYER_READY;
    //packbuf[1] = myconnectindex;
    //
    //if (g_netClientPeer)
    //{
    //    enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(packbuf, 2, ENET_PACKET_FLAG_RELIABLE));
    //}
    //
    //g_player[myconnectindex].ps->gm = MODE_GAME;
    //ready2send = 1;
}

void Net_FillNewGame(newgame_t *newgame, int32_t frommenu)
{
    newgame->roster = Net_RosterMask();
    // Only the host knows whether it has a window; what a player sends (a
    // vote) carries the value it was told.
    newgame->hostspectates = g_netServer ? (g_forceHeadless != 0) : (g_netHostSpectates != 0);
    newgame->async = g_netAsyncMode != 0;

    if (frommenu)
    {
        newgame->level_number = ud.m_level_number;
        newgame->volume_number = ud.m_volume_number;
        newgame->player_skill = ud.m_player_skill;
        newgame->monsters_off = ud.m_monsters_off;
        newgame->respawn_monsters = ud.m_respawn_monsters;
        newgame->respawn_items = ud.m_respawn_items;
        newgame->respawn_inventory = ud.m_respawn_inventory;
        newgame->ffire = ud.m_ffire;
        newgame->noexits = ud.m_noexits;
        newgame->coop = ud.m_coop;
    }
    else
    {
        newgame->level_number = ud.level_number;
        newgame->volume_number = ud.volume_number;
        newgame->player_skill = ud.player_skill;
        newgame->monsters_off = ud.monsters_off;
        newgame->respawn_monsters = ud.respawn_monsters;
        newgame->respawn_items = ud.respawn_items;
        newgame->respawn_inventory = ud.respawn_inventory;
        newgame->ffire = ud.ffire;
        newgame->noexits = ud.noexits;
        newgame->coop = ud.coop;
    }
}

void Net_ExtractNewGame(newgame_t *newgame, int32_t menuonly)
{
    ud.m_level_number = newgame->level_number;
    ud.m_volume_number = newgame->volume_number;
    ud.m_player_skill = newgame->player_skill;
    ud.m_monsters_off = newgame->monsters_off;
    ud.m_respawn_monsters = newgame->respawn_monsters;
    ud.m_respawn_items = newgame->respawn_items;
    ud.m_respawn_inventory = newgame->respawn_inventory;
    ud.m_ffire = newgame->ffire;
    ud.m_noexits = newgame->noexits;
    ud.m_coop = newgame->coop;

    if (!menuonly)
    {
        ud.level_number = newgame->level_number;
        ud.volume_number = newgame->volume_number;
        ud.player_skill = newgame->player_skill;
        ud.monsters_off = newgame->monsters_off;
        ud.respawn_monsters = newgame->respawn_monsters;
        ud.respawn_monsters = newgame->respawn_items;
        ud.respawn_inventory = newgame->respawn_inventory;
        ud.ffire = newgame->ffire;
        ud.noexits = newgame->noexits;
        ud.coop = newgame->coop;

        if (g_netHostSpectates != newgame->hostspectates)
            LOG_F(INFO, newgame->hostspectates ? "The host has no window and only watches: its player is not in the match"
                                               : "The host plays in the match");
        g_netHostSpectates = newgame->hostspectates;
        // Async or lockstep is the host's choice.
        if (!g_netServer)
            g_netAsyncMode = newgame->async;
    }
}

////////////////////////////////////////////////////////////////////////////////
// Map Vote Packets

void Net_SendMapVoteInitiate(void)
{
    newgame_t newgame = {};

    if (!g_netClient)
    {
        return;
    }

    voting = myconnectindex;

    newgame.header = PACKET_MAP_VOTE_INITIATE;
    newgame.connection = myconnectindex;
    Net_FillNewGame(&newgame, 1);

    uint8_t buf[sizeof(newgame_t)];
    int32_t const size = Net_PackNewGame(buf, sizeof(buf), newgame);
    enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(buf, size, ENET_PACKET_FLAG_RELIABLE));
}

void Net_ReceiveMapVoteInitiate(uint8_t *pbuf, int32_t packbufleng)
{
    int32_t i;

    // (it carries no sender at the end: its last byte was taken for one)
    newgame_t newgame;
    if (!Net_UnpackNewGame(pbuf, packbufleng + 1, &newgame) || (unsigned)newgame.connection >= NNB_MAX_SLOTS)
        return;
    pendingnewgame = newgame;
    Net_ExtractNewGame(&pendingnewgame, 1);

    voting = pendingnewgame.connection;
    vote_episode = pendingnewgame.volume_number;
    vote_map = pendingnewgame.level_number;

    Bsprintf(tempbuf,"%s^00 has called a vote to change map to %s (E%dL%d)",
             g_player[voting].user_name,
             g_mapInfo[(uint8_t)(vote_episode*MAXLEVELS + vote_map)].name,
             vote_episode+1,vote_map+1);
    G_AddUserQuote(tempbuf);

    Bsprintf(tempbuf,"Press F1 to Accept, F2 to Decline");
    G_AddUserQuote(tempbuf);

    for (i=NNB_MAX_SLOTS-1; i>=0; i--)
    {
        g_player[i].vote = 0;
        g_player[i].gotvote = 0;
    }

    g_player[voting].gotvote = g_player[voting].vote = 1;
}

void Net_SendMapVote(int32_t votefor)
{
    voting = -1;
    g_player[myconnectindex].gotvote = 1;
    g_player[myconnectindex].vote = votefor;

    nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
    NNB_Put8(&w, PACKET_MAP_VOTE);
    NNB_Put8(&w, myconnectindex);
    NNB_Put8(&w, votefor);
    NNB_Put8(&w, myconnectindex);  // the sender, last, as in the other packets of this channel

    if (g_netClient)
    {
        enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(tempbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
    }
    else if (g_netServer)
    {
        NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(tempbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
    }

    Net_CheckForEnoughVotes();
}

void Net_ReceiveMapVote(uint8_t *pbuf, int32_t packbufleng)
{
    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng, 1);
    int const who = NNB_Get8(&r), vote = NNB_Get8(&r);
    if (!r.ok || who >= NNB_MAX_SLOTS)
        return;

    if (voting == myconnectindex && g_player[who].gotvote == 0)
    {
        Bsprintf(tempbuf,"Confirmed vote from %s",g_player[who].user_name);
        G_AddUserQuote(tempbuf);
    }

    if (!g_netServer)
    {
        return;
    }

    g_player[who].gotvote = 1;
    g_player[who].vote = vote;
    Net_CheckForEnoughVotes();
}

void Net_CheckForEnoughVotes()
{
    int32_t i;
    int32_t requiredvotes;
    int32_t numfor, numagainst;

    // Only the server can decide map changes
    if (!g_netServer || numplayers <= 1)
    {
        return;
    }

    // If there are just two players, both of them deserve a vote
    if (numplayers == 2)
    {
        requiredvotes = 2;
    }
    else
    {
        // If more than two players, we need at least 50% of the players to vote
        // Which means that if there's an odd number of players, we'll need slightly more than 50% of the vote.
        requiredvotes = numplayers / 2;
        if (numplayers % 2 == 1)
        {
            requiredvotes++;
        }
    }

    numfor = numagainst = 0;
    for (i=0; i<NNB_MAX_SLOTS; i++)
    {
        if (g_player[i].gotvote)
        {
            if (g_player[i].vote)
            {
                numfor++;
            }
            else
            {
                numagainst++;
            }
        }
    }

    if (numfor >= requiredvotes)
    {
        // NNBuild: the players first, then the host. The host waits for the
        // players at the start of the level; it used to start before it told
        // them, and waited for ever.
        Net_FillNewGame(&pendingnewgame, 1);
        Net_SendNewGame(1, NULL);
        Net_StartNewGame();
    }
    else if (numagainst >= requiredvotes || (numfor + numagainst) == numplayers)
    {
        Net_SendMapVoteCancel(1);
    }
}

// If failed is true, that means the vote lost. Otherwise it was cancelled by the client who initiated it.
void Net_SendMapVoteCancel(int32_t failed)
{
    // Only the server or the client that initiated the vote can cancel the vote
    if (g_netClient && voting != myconnectindex)
    {
        return;
    }

    // If we're forwarding a cancelled message, change the connection index to the one who cancelled it.
    nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
    NNB_Put8(&w, PACKET_MAP_VOTE_CANCEL);
    NNB_Put8(&w, (g_netServer && !failed) ? voting : myconnectindex);

    voting = -1;

    if (g_netClient)
    {
        enet_peer_send(g_netClientPeer, CHAN_GAMESTATE, enet_packet_create(tempbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
    }
    else if (g_netServer)
    {
        NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(tempbuf, w.len, ENET_PACKET_FLAG_RELIABLE));
    }
}

void Net_ReceiveMapVoteCancel(uint8_t *pbuf, int32_t packbufleng)
{
   // int32_t numvotes;

    // who cancelled: the byte after the type (the sender's number was left
    // out of packbufleng, and here it is the only other byte)
    nnb_reader_t r = NNB_ReaderAt(pbuf, packbufleng + 1, 1);
    int const who = NNB_Get8(&r);
    if (!r.ok)
        return;

    // Ignore if we're not voting
    if (voting == -1)
    {
        return;
    }

    // Ignore cancellations from clients that did not initiate the map vote
    if (voting != who && voting != myconnectindex)
    {
        return;
    }

    if (voting == myconnectindex || voting != who)
    {
        Bsprintf(tempbuf,"Vote Failed");
    }
    else if (voting == who)
    {
        Bsprintf(tempbuf,"%s^00 has canceled the vote",g_player[voting].user_name);
    }

    G_AddUserQuote(tempbuf);

    if (g_netServer)
    {
        Net_SendMapVoteCancel(0);
    }

    voting = -1;
}

////////////////////////////////////////////////////////////////////////////////
// NNBuild: leaving and joining a running match
//
// The match is a lockstep simulation: every machine runs the same ticks from
// the same inputs, and the host hands out the inputs. Whatever changes who is
// in the match therefore happens at a tick that every machine agrees on.
//
// Leaving. A player's last input carries the "quit" bit: the player's own
// when it quits, written by the host when the connection just ends
// (Net_GetInput). Every machine takes the player out of the list of players
// and removes its sprite when it runs that tick (Net_PlayerLeaves).
//
// Joining, with --latejoin on the host:
//  1. A player connects while the match runs. The host queues it and sends the
//     files it may lack (Net_QueueLateJoin).
//  2. From its main loop the host stops handing out inputs, runs every tick it
//     has handed out, and saves the game into memory. That state goes to the
//     joining player. Then "go" goes to everyone, behind the last inputs on
//     the same ordered channel (Net_CheckLateJoin).
//  3. A player in the match runs the ticks it has got and is then at the
//     tick the host saved. The joining player loads the state; the host and
//     the players in the match write theirs and load it again, because a load
//     does not give back exactly what was saved (Net_LateJoinReload). All of
//     them now do the same thing (Net_LateJoinIntegrate): add the player to
//     the list, spawn it with the same code, empty the input queues and meet
//     at the ready barrier. The match goes on from there.
//
// The state is a saved game in its portable form (sv_portable in
// savegame.cpp): the same from a 32-bit and a 64-bit program, so a player of
// either kind joins a host of either kind. The joining player needs the same
// version of the program and the same game data and scripts; the container's
// format (Net_StateFormat) and the saved game's header say so, and the load
// refuses anything else.

struct netjoinwait_t
{
    ENetPeer     *peer;
    netjoininfo_t info;
};

// Host: players who have connected to a running match and wait to be let in.
static netjoinwait_t s_joinQueue[NNB_MAX_SLOTS];
static int32_t       s_joinQueueCnt;

// Waiting players do not have a player slot yet, so the normal map-change
// broadcast skips them. Offer the current level before their first snapshot.
static void Net_RefreshQueuedMaps(void)
{
    for (int i = 0; i < s_joinQueueCnt; ++i)
    {
        auto *peer = s_joinQueue[i].peer;
        if (peer && peer->state == ENET_PEER_STATE_CONNECTED)
            Net_SendGameFiles(peer);
    }
}

#define NETJOINGO_SIZE (2 + 4 + (int32_t)sizeof(netjoininfo_t) + 4 + 1 + 4)
#define NETJOINGO_BASE (NNB_MAX_SLOTS * (2 + (int32_t)sizeof(input_t)))

// The host schedules just one spawn at a time and sends the state to this peer.
static ENetPeer   *s_admitPeer;
static input_t     s_joinBase[NNB_MAX_SLOTS];   // the newcomer's: the inputs of the tick before its first

// The state of the match is one container every game shares (glue/nnbstate.h):
//   SAVE  the saved game (G_SaveNetSnapshot)
//   PLYR  the weapon choices of every player (MAXPLAYERS x MAX_WEAPONS)
//   HOST  one byte: the host only watches (g_netHostSpectates)
//   ASYN  one byte: the match is async (g_netAsyncMode)
//   MORE  what a saved game does not hold of the match (Net_PutMatchMore)
// Its format is the form of the state, the save version and the net version:
// a newcomer of another version is told so before it reads the saved game,
// whose own header still checks the game data and scripts. The form was the
// size of a pointer (4 or 8) before the state was portable, so those versions
// and this one refuse each other's.
#define NET_STATE_PORTABLE 0x41  // the portable saved game, its first form
static uint32_t Net_StateFormat(void)
{
    return (uint32_t)NET_STATE_PORTABLE | ((uint32_t)(BYTEVERSION & 0xffff) << 8) | ((uint32_t)(NETVERSION & 0xff) << 24);
}

// What the game's logic reads and a saved game does not hold: whether the
// chicken plant of the level runs (a switch in the level turns it off, and
// with it the sprites on its belts). A saved game loaded into the level it
// was made in never needed it; a newcomer has not been in the level, and a
// player whose game went its own way may have it wrong.
#define NET_STATE_MORE_SIZE 1
static void Net_PutMatchMore(uint8_t *more)
{
    more[0] = g_chickenPlant != 0;
}

static void Net_TakeMatchMore(const uint8_t *more, int32_t length)
{
    if (more && length >= NET_STATE_MORE_SIZE)
        g_chickenPlant = more[0];
}

// Host: the state of the match at the tick it is at, as the container above;
// NULL if it could not be written. The saved game in it is handed back too
// (<save>, the caller frees it), unless it was written straight into the
// state's block (<save> is NULL then). forRepair: for a player who is in the
// match (state sync): nothing is packed, neither the saved game's blocks nor
// the container, so that the next state the player needs can go as its
// difference from this one. Writing changes nothing in the game.
static uint8_t *Net_WriteMatchState(bool forRepair, int32_t *size, char **save, int32_t *saveLength, int32_t *blockCap = NULL,
                                    bool noStopJoin = false)
{
    *size = 0;
    if (blockCap)
        *blockCap = 0;
    *save = NULL;
    *saveLength = 0;

    uint8_t wchoice[NNB_MAX_SLOTS][MAX_WEAPONS];
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        Bmemcpy(wchoice[i], g_player[i].wchoice, MAX_WEAPONS);

    uint8_t const hostSpectates = g_netHostSpectates != 0;
    uint8_t const async = g_netAsyncMode != 0;
    uint8_t more[NET_STATE_MORE_SIZE];
    Net_PutMatchMore(more);

    // A repair's state is written many times in a match. Where the saved
    // game can be written to memory, it is written where its section lies
    // in the state's block, with room behind it for the other sections: it
    // goes through no file and is not copied.
    nnb_statewriter_t sw;
    int32_t blockSize = 0;
    int32_t const others = 4*8 + (int32_t)sizeof(wchoice) + 2 + (int32_t)sizeof(more);
    uint8_t *const block = forRepair ? G_SaveNetSnapshotInto(NNB_STATE_HEAD + 8, others, saveLength, &blockSize) : NULL;

    if (block)
        NNB_StateBeginIn(&sw, block, blockSize, "SAVE", *saveLength);
    else
    {
        // (A newcomer that comes in while the match runs loads it as a demo's
        // state is loaded, which leaves all the game reads as it was written:
        // its blocks are stored as they are, like a repair's. Net_LateJoinEnter)
        *save = G_SaveNetSnapshot(saveLength, forRepair || noStopJoin);

        if (!*save)
            return NULL;

        NNB_StateBegin(&sw);
        NNB_StateAdd(&sw, "SAVE", *save, *saveLength);
    }

    NNB_StateAdd(&sw, "PLYR", wchoice, sizeof(wchoice));
    NNB_StateAdd(&sw, "HOST", &hostSpectates, 1);
    NNB_StateAdd(&sw, "ASYN", &async, 1);
    NNB_StateAdd(&sw, "MORE", more, sizeof(more));
    if (noStopJoin)
        NNB_StateAdd(&sw, "RWND", &s_rewind, (int32_t)sizeof(s_rewind));
    else if (forRepair && g_netServer && g_netAsyncMode && !g_nnbNoLagComp)
        NNB_RewindWriteHistory(&sw, s_rewind, movefifoplc);
    int32_t const cap = forRepair ? NNB_StateBlockCap(&sw) : 0;   // (not packed: the block written in is the state)
    uint8_t *const state = NNB_StateFinish(&sw, NNB_GAME_RR, Net_StateFormat(), movefifoplc, !forRepair, size);
    if (blockCap && state)
        *blockCap = cap;

    if (!state)
        DO_FREE_AND_NULL(*save);

    return state;
}

// Player in the match: a "go" that waits for the ticks before it to be run.
static netjoingo_t s_go;
static int32_t     s_goPending;

// Joining player: the "go" of the host (the state is s_joinState).
static netjoingo_t s_joinGo;

// The state of a running match goes in pieces of this size, and no more than
// NET_JOIN_WINDOW bytes of them wait to be acknowledged at a time.
#define NET_JOIN_CHUNK     4096
#define NET_JOIN_WINDOW    (128*1024)
#define NET_JOIN_MAX_BYTES (64<<20)

// See NET_PATIENCE_PLAYING_MS. (This build of enet does not act on its "limit"
// and "minimum" values; the last one is the time that counts.)
void Net_SetPatience(int loading)
{
    enet_uint32 const ms = loading ? NET_PATIENCE_LOADING_MS : NET_PATIENCE_PLAYING_MS;

    s_patienceMs = ms;

    if (g_netClient && g_netClientPeer)
        enet_peer_timeout(g_netClientPeer, 0, ms, ms);

    if (g_netServer)
        for (size_t i = 0; i < g_netServer->peerCount; i++)
            if (g_netServer->peers[i].state == ENET_PEER_STATE_CONNECTED)
                enet_peer_timeout(&g_netServer->peers[i], 0, ms, ms);
}

// enet narrows what it keeps on the way to a peer whenever a packet takes
// longer than the round trip it has measured so far. It starts from a guess
// of half a second, so on a link slower than that it narrowed to one packet
// per round trip and stayed there: the state of a match (some 300 KB) then
// took minutes, and the joining player was given up first. The narrowing is
// meant for packets that may be lost; this game sends none of those. It is
// turned off, for both directions of the connection.
static void Net_ConfigurePeer(ENetPeer *peer)
{
    enet_peer_throttle_configure(peer, ENET_PEER_PACKET_THROTTLE_INTERVAL, ENET_PEER_PACKET_THROTTLE_ACCELERATION, 0);
}

// Host, between ticks of a running match: a player that has said nothing for
// longer than the patience of the moment is dropped, the way a player whose
// connection ended is (Net_ClientGone). While the match runs every player
// sends its input each tick, so silence means it is gone (its program stopped,
// its link died). The waits (Net_WaitForEverybody) are not watched: a player
// that is ready says so once and is silent until the others are.
static void Net_HostCheckSilence(void)
{
    uint32_t const now = timerGetTicks();

    // The host's own stalls (a level load, the waits, a hitch) are not the
    // players' silence: their packets wait unread meanwhile.
    static uint32_t lastCheck;

    if (lastCheck && now - lastCheck > 1000)
    {
        LOG_F(INFO, "The host stalled for %u ms; not counted as the players' silence", now - lastCheck);
        NNB_SilenceExcuse(&s_heard, now - lastCheck, now);
    }

    lastCheck = now;

    for (int i = 1; i < NNB_MAX_SLOTS; i++)
    {
        ENetPeer *const peer = g_netPlayerPeer[i];

        if (i == myconnectindex || !peer || s_quitPending[i])
        {
            NNB_SilenceForget(&s_heard, i);
            continue;
        }

        if (!s_heard.heard[i])
        {
            NNB_SilenceHeard(&s_heard, i, now);  // watched from now on
            continue;
        }

        uint32_t const silent = NNB_SilenceFor(&s_heard, i, now);

        if (silent <= s_patienceMs)
            continue;

        LOG_F(WARNING, "Player %d (%s) has said nothing for %u ms and is dropped", i, g_player[i].user_name, silent);
        NNB_SilenceForget(&s_heard, i);
        Net_ClientGone(peer);
        enet_peer_disconnect_now(peer, DISC_KICKED);
    }
}

static uint32_t Net_RosterMask(void)
{
    uint32_t mask = 1u << connecthead;

    for (int TRAVERSE_CONNECT(i))
        if (g_player[i].playerquitflag)
            mask |= 1u << i;

    return mask;
}

// Makes the list of players from the slots in `mask`, lowest first.
static void Net_ApplyRoster(uint32_t mask)
{
    mask |= 1;  // the host

    for (int i = 0; i < NNB_MAX_SLOTS; i++)
    {
        if (!(mask & (1u << i)))
        {
            g_player[i].playerquitflag = 0;
            continue;
        }

        G_MaybeAllocPlayer(i);
        g_player[i].playerquitflag = 1;

        if (g_mostConcurrentPlayers < i+1)
            g_mostConcurrentPlayers = i+1;
    }

    numplayers = ud.multimode = mmulti_connectlist_set(mask, NNB_MAX_SLOTS);
}

static void Net_FillJoinInfo(netjoininfo_t *info)
{
    Bmemset(info, 0, sizeof(*info));
    Bstrncpyz(info->name, szPlayerName, sizeof(info->name));
    info->aim_mode     = ud.mouseaiming;
    info->auto_aim     = ud.config.AutoAim;
    info->weaponswitch = ud.weaponswitch;
    info->color        = ud.color;
    info->team         = ud.team;

    for (int w = 0; w < MAX_WEAPONS; w++)
        info->wchoice[w] = g_player[0].wchoice[w];
}

// Every machine: a player's input has the "quit" bit at the tick that is being
// run. Returns 1 when the tick must not go on.
int Net_PlayerLeaves(int playerNum)
{
    if (!g_netMatchRunning || playerNum == connecthead)
        return 0;  // the host: the end of its connection tells the players

    if (playerNum == myconnectindex)
    {
        // This player asked to leave, and now every machine has seen it.
        LOG_F(INFO, "Left the match");
        G_GameExit(" ");
    }

    int inList = 0;

    for (int j = connecthead; j >= 0; j = connectpoint2[j])
    {
        if (connectpoint2[j] == playerNum)
        {
            connectpoint2[j] = connectpoint2[playerNum];
            inList = 1;
            break;
        }
    }

    if (!inList)
        return 0;

    g_player[playerNum].playerquitflag = 0;
    numplayers--;
    ud.multimode--;

    int const spriteNum = g_player[playerNum].ps->i;

    if ((unsigned)spriteNum < MAXSPRITES && sprite[spriteNum].statnum == STAT_PLAYER && sprite[spriteNum].picnum == APLAYER
        && sprite[spriteNum].yvel == playerNum)
        A_DeleteSprite(spriteNum);

    if (screenpeek == playerNum)
        screenpeek = myconnectindex;

    pub = pus = NUMPAGES;

    // (Said once: not when the tick is run again after a state was taken,
    // state sync.)
    if (RR_DemoWatching())
    {
        if (!RR_DemoQuiet())
        {
            Bsprintf(recbuf, "%s^00 left", g_player[playerNum].user_name);
            G_AddUserQuote(recbuf);
        }
    }
    else if (!Net_ResyncQuiet())
    {
        Bsprintf(recbuf, "%s^00 left", g_player[playerNum].user_name);
        G_AddUserQuote(recbuf);
        LOG_F(INFO, "Player %d (%s) left the match at tick %d. Players now: %d", playerNum,
              g_player[playerNum].user_name, movefifoplc, NNB_PlayableSlots(numplayers, RR_ScoreHostHeadless()));
    }
    else
        LOG_F(INFO, "State sync: player %d (%s) leaves again at tick %d, which is run again", playerNum,
              g_player[playerNum].user_name, movefifoplc);

    if (g_netServer)
    {
        // A player who quit by itself is still connected. Its place is free
        // from this tick on, so the connection is ended here.
        ENetPeer *const peer = g_netPlayerPeer[playerNum];

        s_quitPending[playerNum] = 0;
        NNB_ForgetSkin(playerNum);
        g_netPlayerPeer[playerNum] = NULL;
        Net_ResyncForgetPlayer(playerNum);

        if (peer)
        {
            peer->data = NULL;
            enet_peer_disconnect_later(peer, 0);
        }
    }

    return 0;
}

// Host: a connection ended.
static void Net_ClientGone(ENetPeer *peer)
{
    for (int i = 0; i < s_joinQueueCnt; i++)
    {
        if (s_joinQueue[i].peer == peer)
        {
            for (int j = i+1; j < s_joinQueueCnt; j++)
                s_joinQueue[j-1] = s_joinQueue[j];
            s_joinQueueCnt--;
            LOG_F(INFO, "A player who waited to join has gone");
            break;
        }
    }

    intptr_t const playerNum = (intptr_t)peer->data;
    peer->data = NULL;

    // never had a place, or the place has gone to someone else since
    if (playerNum <= 0 || playerNum >= NNB_MAX_SLOTS || g_netPlayerPeer[playerNum] != peer)
        return;

    NNB_ForgetSkin(playerNum);
    g_netPlayerPeer[playerNum] = NULL;

    if (g_netMatchRunning)
    {
        // The player leaves the match at a tick: see Net_MasterSendTicks.
        // (That also holds for a player whose connection ends while it is
        // being let in: it is in the match once the host is through
        // Net_LateJoinIntegrate, and leaves at the first tick after it.)
        s_quitPending[playerNum] = 1;
        LOG_F(INFO, "The connection of player %d (%s) ended", (int)playerNum, g_player[playerNum].user_name);
        return;
    }

    // before the match
    numplayers--;
    ud.multimode--;

    P_RemovePlayer(playerNum);

    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_PLAYER_DISCONNECTED);
    NNB_Put8(&w, playerNum);
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, ud.multimode);
    NNB_Put8(&w, g_mostConcurrentPlayers);
    NNB_Put8(&w, myconnectindex);

    NNB_BroadcastPlayers(g_netServer, CHAN_GAMESTATE, enet_packet_create(packbuf, w.len, ENET_PACKET_FLAG_RELIABLE));

    LOG_F(INFO, "Player %d (%s) disconnected before the match, %d waiting", (int)playerNum,
          g_player[playerNum].user_name, numplayers);
}

// Host: a player has connected while the match runs.
static void Net_QueueLateJoin(ENetPeer *peer, const netjoininfo_t *info)
{
    // Authentication succeeded. Retire a previous process on this endpoint
    // before counting places. RrJoinHost::pick waits for its last game tick.
    for (int i = s_joinQueueCnt - 1; i >= 0; --i)
    {
        ENetPeer *const old = s_joinQueue[i].peer;
        if (peer == old)
            return;
        if (NNB_EnetReplaces(peer, old))
        {
            Net_ClientGone(old);
            enet_peer_reset(old);
        }
    }
    bool replacing = false;
    for (int i = 1; i < NNB_MAX_SLOTS; ++i)
    {
        ENetPeer *const old = g_netPlayerPeer[i];
        if (!NNB_EnetReplaces(peer, old))
            continue;
        Net_ClientGone(old);
        enet_peer_reset(old);
        replacing = true;
        break;
    }
    if (s_joinQueueCnt >= NNB_MAX_SLOTS || (!replacing && numplayers + s_joinQueueCnt >= Net_HostSlots()))
    {
        enet_peer_disconnect_later(peer, DISC_SERVER_FULL);
        LOG_F(INFO, "Refused a player: no free place");
        return;
    }

    netjoinwait_t &wait = s_joinQueue[s_joinQueueCnt++];
    wait.peer = peer;
    wait.info = *info;

    // What this player says about itself goes to every machine. Keep it to
    // values the game can use.
    if (wait.info.team > 3)
        wait.info.team = 0;
    if (wait.info.color && !palookup[wait.info.color])
        wait.info.color = 0;
    for (int w = 0; w < MAX_WEAPONS; w++)
        if (wait.info.wchoice[w] >= MAX_WEAPONS)
            wait.info.wchoice[w] = 0;

    LOG_F(INFO, "%s wants to join the running match", wait.info.name);

    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_LATEJOIN_WAIT);
    NNB_Put8(&w, myconnectindex);
    enet_peer_send(peer, CHAN_GAMESTATE, enet_packet_create(packbuf, w.len, ENET_PACKET_FLAG_RELIABLE));

    // the user map and the --netfile files, if this player lacks them
    Net_SendGameFiles(peer);
}

// Every machine but the joining player's: writes the state of this tick as a
// saved game and loads it again. A load does not give back exactly what was
// saved (it sets again what the level start worked out, starts the sounds of
// the level over, and clears a few things). The joining player can only load,
// so the others load too, and from here on all of them have the same state.
// The host loads what it sent; the others what they write themselves, which
// is the same since they are at the same tick.
static void Net_LateJoinReload(const char *state, int32_t length)
{
    char *own = NULL;

    if (!state)
    {
        own = G_SaveNetSnapshot(&length);
        state = own;
    }

    int const failed = state ? G_LoadNetSnapshot(state, length) : -1;

    Xfree(own);

    if (failed)
    {
        LOG_F(ERROR, "Could not write and load again the state of the match (%d)", failed);
        G_GameExit("A player joined, and this game could not load the state of the match again.");
    }
}

// Every machine, at the same tick: the player in `slot` enters the match.
// `state` is what the host sent the joining player (on the host only).
static void Net_StreamFloor(int32_t tick);

// <spawn> false: the newcomer's player is in the game already (a match that did
// not stop, and a state of after its tick was taken: Net_LateJoinBeforeTick).
static void Net_LateJoinIntegrate(const netjoingo_t &go, const char *state = NULL, int32_t stateLength = 0, bool spawn = true)
{
    int const slot = go.slot;
    int const levelTextTime = g_levelTextTime;

    // Everyone starts counting ready barriers again. This comes first: the
    // load below takes packets in (G_CacheMapData), and a player who is
    // through its own load already may have said "ready" for this barrier.
    // (Not when the match does not stop: the newcomer has as many behind it
    // as everybody, and nothing is written down and loaded again.)
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        if (!go.noStop)
            g_player[i].playerreadyflag = 0;
        else if (i == slot || (slot == myconnectindex && (go.roster & (1u << i))))
            g_player[i].playerreadyflag = go.ready;

    if (slot != myconnectindex && !go.noStop)
    {
        int const peek = screenpeek;

        Net_LateJoinReload(state, stateLength);

        if (peek != slot && peek >= 0 && peek < NNB_MAX_SLOTS && g_player[peek].playerquitflag)
            screenpeek = peek;
    }

    G_MaybeAllocPlayer(slot);

    playerdata_t &joiner = g_player[slot];

    Bstrncpyz(joiner.user_name, go.info.name, sizeof(joiner.user_name));
    joiner.pcolor = go.info.color;
    joiner.pteam  = go.info.team;

    for (int w = 0; w < MAX_WEAPONS; w++)
        joiner.wchoice[w] = go.info.wchoice[w];

    joiner.ps->aim_mode     = go.info.aim_mode;
    joiner.ps->auto_aim     = go.info.auto_aim;
    joiner.ps->weaponswitch = go.info.weaponswitch;

    Net_ApplyRoster(go.roster);
    if (spawn)
        P_SpawnLateJoiner(slot);

    Bsprintf(recbuf, "%s^00 joined", joiner.user_name);
    G_AddUserQuote(recbuf);
    LOG_F(INFO, "Player %d (%s) joined the match. Players now: %d", slot, joiner.user_name,
          NNB_PlayableSlots(numplayers, RR_ScoreHostHeadless()));

    if (go.noStop)
    {
        // The count of ticks goes on. The checks of every tick start again a
        // while on, as after a restart; a state of a tick before this one,
        // one that came late, is of the match without the newcomer; a demo
        // being written takes the match at this tick whole.
        Net_SyncResetAt(movefifoplc + MOVEFIFOSIZ);
        Net_StreamFloor(go.tick);
        RR_DemoCut();
        pub = pus = NUMPAGES;
        return;
    }

    // Everyone starts from empty queues.
    G_ClearFIFO();
    everyothertime = 0;
    Net_ResetPrediction();

    Net_SetPatience(1);  // the joining player is loading
    Net_WaitForEverybody();
    Net_SetPatience(0);

    G_ResetTimers(1);

    if (slot != myconnectindex)
        g_levelTextTime = levelTextTime;

    pub = pus = NUMPAGES;
}

// "go" as it travels: the type byte, then the fields of netjoingo_t.
static int32_t Net_PackLateJoinGo(uint8_t *out, int32_t size, const netjoingo_t &go)
{
    nnb_writer_t w = NNB_Writer(out, size);

    NNB_Put8(&w, PACKET_LATEJOIN_GO);
    NNB_Put8(&w, go.slot);
    NNB_Put32(&w, go.roster);
    Net_PutJoinInfo(&w, go.info);
    NNB_Put32(&w, (uint32_t)go.tick);
    NNB_Put8(&w, go.noStop);
    NNB_Put32(&w, (uint32_t)go.ready);

    return w.ok ? w.len : 0;
}

// Host: the newcomer being taken in (glue/nnblatejoin.h); its slot is its
// place in s_joinQueue.
static nnb_joinhost_t s_join = { NNB_ADMIT_IDLE, -1 };

// Host: a newcomer turned away at the end, and why (RrJoinHost::refuse).
static ENetPeer   *s_refusePeer;
static uint32_t    s_refuseCode;
static const char *s_refuseWhy;
static char        s_refuseName[32];

static void Net_ForgetPendingJoins(void)
{
    s_join = { NNB_ADMIT_IDLE, -1 };
    s_joinQueueCnt = s_goPending = 0;
    s_admissions.count = 0;
    s_admitPeer = s_refusePeer = nullptr;
    Bmemset(s_quitPending, 0, sizeof(s_quitPending));
}

// Redneck Rampage's steps of taking a newcomer in, in the order every game
// shares (glue/nnblatejoin.h). It was told to wait (PACKET_LATEJOIN_WAIT) and
// sent its files when it connected (Net_QueueLateJoin): that is the offer, on
// enet's reliable channel, and its connecting is the answer. A newcomer that
// goes quiet is given up by enet (Net_SetPatience) and leaves the queue
// (Net_ClientGone), so there are no limits here.
static nnb_freeze_t s_joinFreeze = { NNB_FREEZE_LATER };

struct RrJoinHost
{
    const char *why() { return s_refuseWhy ? s_refuseWhy : "the level ended first"; }

    // The first in the queue, once nobody is on the way out.
    int pick(uint32_t)
    {
        if (!s_joinQueueCnt || s_admissions.count || s_rrFiles.forPeer(s_joinQueue[0].peer).pending)
            return -1;      // (one is on its way in: Net_LateJoinBeforeTick)

        // A player who is leaving leaves first.
        for (int i = 0; i < NNB_MAX_SLOTS; i++)
            if (s_quitPending[i])
                return -1;

        for (int TRAVERSE_CONNECT(i))
            if (!g_player[i].playerquitflag)
                return -1;

        s_refusePeer = NULL;
        s_refuseWhy = NULL;
        return 0;
    }

    void offer(int) { }
    int answered(int, uint32_t) { return 1; }
    void prepare(int) { }
    int prepared(int, uint32_t) { return 1; }
    void keepAlive(int) { }

    // No more inputs go out now (this all happens in one call, between ticks).
    // The match stops at the last tick that has gone out: the freeze record
    // every game shares (glue/nnblatejoin.h). The players stop there by
    // themselves (no input after it), so none has to answer.
    void freeze()
    {
        if (!g_netAsyncMode)
            NNB_FreezeStart(&s_joinFreeze, NNB_FREEZE_LATER, 0);
    }

    // Run every tick that has gone out, so that the state saved here is the
    // one the players stop at.
    int frozen(uint32_t)
    {
        if (g_netAsyncMode)
            return 1;   // the match does not stop (finish)

        DukePlayer_t *const me = g_player[myconnectindex].ps;

        NNB_FreezeName(&s_joinFreeze, movefifosendplc);   // named when checked, as Duke does
        while (!NNB_FreezeReached(&s_joinFreeze, movefifoplc))
        {
            G_DoMoveThings();

            if ((me->gm & (MODE_GAME|MODE_EOL|MODE_RESTART)) != MODE_GAME)
                return -1;  // the level ended in one of them; the join waits for the next
        }
        return 1;
    }

    // Turned away at the end: forget() says so.
    int refuse(netjoinwait_t const &wait, uint32_t code, const char *why)
    {
        s_refusePeer = wait.peer;
        s_refuseCode = code;
        s_refuseWhy = why ? why : "the state of the match could not be saved";
        Bstrncpyz(s_refuseName, wait.info.name, sizeof(s_refuseName));
        return NNB_FINISH_FAILED;
    }

    // The state to the newcomer, "go" to everyone, and in.
    int finish(int)
    {
        if (!s_joinQueueCnt)
            return NNB_FINISH_IN;  // (it left the queue on the way: nothing was said to anyone)

        netjoinwait_t const wait = s_joinQueue[0];

        for (int i = 1; i < s_joinQueueCnt; i++)
            s_joinQueue[i-1] = s_joinQueue[i];
        s_joinQueueCnt--;

        // A paused join carries no input bases. Only finishNoStop sets noStop, tick and ready.
        netjoingo_t go = {};
        go.roster      = Net_RosterMask();
        go.slot        = -1;
        go.info        = wait.info;

        for (int i = 1; i < Net_HostSlots(); i++)
        {
            if (!(go.roster & (1u << i)) && !g_netPlayerPeer[i])
            {
                go.slot = i;
                break;
            }
        }

        if (go.slot < 0)
            return refuse(wait, DISC_SERVER_FULL, "no free place");

        if (g_netAsyncMode)
            return finishNoStop(wait, go);

        // The saved game and what goes with it, in the container.
        int32_t length = 0, packedLength = 0;
        char *state = NULL;
        uint8_t *const packed = Net_WriteMatchState(false, &packedLength, &state, &length);

        if (!packed)
            return refuse(wait, DISC_INVALID, NULL);

        LOG_F(INFO, "Pausing at tick %d to let %s in as player %d; the state is %d bytes (%d sent)", movefifoplc, wait.info.name,
              go.slot, length, packedLength);

        // In pieces (glue/nnblatejoin.h), on the channel of the "go" that
        // follows, so that it stays behind them; never more than a window of
        // them waiting to be acknowledged.
        ENetPeer *const peer = wait.peer;
        uint8_t const head = PACKET_LATEJOIN_STATE;
        bool const sent = NNB_EnetQueueJoinState(peer, CHAN_GAMESTATE, &head, 1, packed, packedLength,
                                                 NET_JOIN_CHUNK, NET_JOIN_WINDOW);
        free(packed);

        if (!sent)
        {
            // Nothing has been said to the players yet: the match goes on
            // without it.
            LOG_F(WARNING, "%s stopped taking the state of the match and is let go", wait.info.name);
            Xfree(state);
            enet_peer_disconnect_now(peer, DISC_INVALID);
            return NNB_FINISH_IN;
        }

        // the players of the match from now on; the "go" below goes to the old ones
        uint32_t const before = go.roster;
        go.roster |= 1u << go.slot;

        uint8_t buf[NETJOINGO_SIZE+1];
        int32_t const size = Net_PackLateJoinGo(buf+1, NETJOINGO_SIZE, go);
        if (!size)
            return refuse(wait, DISC_INVALID, "could not encode player list");

        // to the players in the match: on the channel of the inputs, behind them
        buf[0] = myconnectindex;

        for (int i = 1; i < NNB_MAX_SLOTS; i++)
            if ((before & (1u << i)) && g_netPlayerPeer[i])
                enet_peer_send(g_netPlayerPeer[i], CHAN_GAME, enet_packet_create(buf, size+1, ENET_PACKET_FLAG_RELIABLE));

        // to the joining player: behind the state
        enet_peer_send(wait.peer, CHAN_GAMESTATE, enet_packet_create(buf+1, size, ENET_PACKET_FLAG_RELIABLE));

        g_netPlayerPeer[go.slot] = wait.peer;
        wait.peer->data = (void *)(intptr_t)go.slot;
        s_quitPending[go.slot] = 0;
        Net_ResyncForgetPlayer(go.slot);  // (state sync: nothing of who had the place before)

        enet_host_flush(g_netServer);

        Net_LateJoinIntegrate(go, state, length);
        Xfree(state);
        return NNB_FINISH_IN;
    }

    // Async: the match does not stop (since 1.0.60). The newcomer comes in at
    // the next tick the host hands out; it is told so now, the players too,
    // and from that tick on the host's tick inputs carry its input. Right
    // before the tick runs, the host writes the match down and sends it, and
    // every machine takes the newcomer in (Net_LateJoinBeforeTick). Up to
    // 1.0.59 the match stopped: the host ran every tick handed out, every
    // machine wrote the match down and loaded it again, and all met at a
    // barrier, a third of a second the match stood still for everybody.
    int finishNoStop(netjoinwait_t const &wait, netjoingo_t go)
    {
        uint32_t const before = go.roster;
        go.roster |= 1u << go.slot;
        go.tick = movefifosendplc;
        go.noStop = 1;
        go.ready = g_player[myconnectindex].playerreadyflag;

        uint8_t buf[1 + NETJOINGO_SIZE + NETJOINGO_BASE];
        int32_t const size = Net_PackLateJoinGo(buf+1, NETJOINGO_SIZE, go);
        if (!size)
            return refuse(wait, DISC_INVALID, "could not encode player list");
        if (!s_admissions.add(go))
            return NNB_FINISH_AGAIN;
        buf[0] = myconnectindex;
        for (int i = 1; i < NNB_MAX_SLOTS; i++)
            if ((before & (1u << i)) && g_netPlayerPeer[i])
                enet_peer_send(g_netPlayerPeer[i], CHAN_GAME, enet_packet_create(buf, size+1, ENET_PACKET_FLAG_RELIABLE));

        // To the newcomer, with every other player's input of the tick before
        // its first (the host's tick inputs are changes from it).
        nnb_writer_t w = NNB_Writer(buf+1+size, NETJOINGO_BASE);
        input_t const zero = {};
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
            if (p != go.slot && (go.roster & (1u << p)))
            {
                input_t const &row = inputfifo[(go.tick - 1) & (MOVEFIFOSIZ - 1)][p];
                uint32_t const changes = Net_InputChanges(row, zero);
                NNB_Put16(&w, changes);
                Net_PutInputChanges(&w, row, changes);
            }
        enet_peer_send(wait.peer, CHAN_GAMESTATE, enet_packet_create(buf+1, size + w.len, ENET_PACKET_FLAG_RELIABLE));

        g_netPlayerPeer[go.slot] = wait.peer;
        wait.peer->data = (void *)(intptr_t)go.slot;
        s_quitPending[go.slot] = 0;
        Net_ResyncForgetPlayer(go.slot);  // (state sync: nothing of who had the place before)
        NNB_SilenceHeard(&s_heard, go.slot, timerGetTicks());   // (its first input comes once it has loaded the match)
        Net_StreamHeard(go.slot, true);                          // (nor is it streamed to before that)
        enet_host_flush(g_netServer);

        Net_StartSlotInputs(go.slot, go.tick);
        s_admitPeer = wait.peer;
        LOG_F(INFO, "%s comes into the match at tick %d as player %d; the match does not stop", wait.info.name, go.tick, go.slot);
        return NNB_FINISH_IN;
    }

    void forget(int, const char *)
    {
        if (!s_refusePeer)
            return;  // the level ended first: it stays first in the queue

        enet_peer_disconnect_later(s_refusePeer, s_refuseCode);
        if (s_refuseCode == DISC_SERVER_FULL)
            LOG_F(INFO, "Refused %s: no free place", s_refuseName);
        else
            LOG_F(ERROR, "Could not save the state of the match for %s", s_refuseName);
        s_refusePeer = NULL;
    }
};

// Host: stop, take the first newcomer in, go on. All steps run in this one
// call, between two ticks, as no input may go out while the match is stopped.
static void Net_HostLateJoin(void)
{
    static nnb_joinlimits_t const limits = { 0, 0, 0, 0, 0 };
    RrJoinHost game;
    int phase;
    do
    {
        phase = s_join.phase;
        NNB_JoinHostService(&s_join, game, limits, timerGetTicks());
    } while (s_join.phase != phase && s_join.phase != NNB_ADMIT_IDLE);
}

// Host: the state of the match, as it is right before the newcomer comes in,
// to the newcomer. Nobody waits for it to arrive: enet keeps the pieces until
// they are taken. False: it could not be written.
static bool Net_SendJoinStateNow(ENetPeer *peer)
{
    int32_t length = 0, packedLength = 0;
    char *save = NULL;
    uint8_t *const packed = Net_WriteMatchState(false, &packedLength, &save, &length, NULL, true);
    Xfree(save);
    if (!packed)
        return false;
    uint8_t const head = PACKET_LATEJOIN_STATE;
    bool const sent = NNB_EnetQueueJoinState(peer, CHAN_GAMESTATE, &head, 1, packed, packedLength, NET_JOIN_CHUNK);
    free(packed);
    enet_host_flush(g_netServer);
    if (sent)
        LOG_F(INFO, "Sent the state of tick %d to the newcomer: %d bytes (%d sent)", (int)movefifoplc, length, packedLength);
    return sent;
}

// Every machine of the match, right before it runs a tick: a newcomer the
// match takes in without stopping comes in before the tick it was named for,
// on every machine with the match in the same state (the host first sends it
// that state).
static void Net_AdmitPlayer(netjoingo_t const &go)
{
    // (A player far behind can have taken the host's state of a later tick,
    // which holds the newcomer: it only goes into the list of players.)
    bool const past = movefifoplc > go.tick;
    if (past)
        LOG_F(WARNING, "%s came into the match at tick %d, which this game went past (now %d)", go.info.name, go.tick, (int)movefifoplc);
    // An ENet peer may already be gone or reused between the announced
    // join and its first tick. Do not send the match to a replacement.
    bool const stillHere = g_netServer && s_admitPeer && g_netPlayerPeer[go.slot] == s_admitPeer
                           && (intptr_t)s_admitPeer->data == go.slot;
    if (stillHere && (past || !Net_SendJoinStateNow(s_admitPeer)))
    {
        LOG_F(WARNING, "Could not send the state of the match to %s", go.info.name);
        enet_peer_disconnect_later(s_admitPeer, DISC_STATE_FAILED);
        Net_ClientGone(s_admitPeer);
    }
    s_admitPeer = nullptr;
    Net_LateJoinIntegrate(go, NULL, 0, !past);
    if (g_netServer && !s_quitPending[go.slot])
        NNB_SilenceHeard(&s_heard, go.slot, timerGetTicks());
}

void Net_LateJoinBeforeTick(void)
{
    netjoingo_t go;
    while (s_admissions.take(movefifoplc, go))
        Net_AdmitPlayer(go);
}

// The host and the players in the match call this from the main loop, between
// ticks; never from inside a packet handler. The host also watches its
// players' silence here (Net_HostCheckSilence).
void Net_CheckLateJoin(void)
{
    if (!g_netMatchRunning)
        return;

    DukePlayer_t *const me = g_player[myconnectindex].ps;

    if ((me->gm & (MODE_GAME|MODE_EOL|MODE_RESTART)) != MODE_GAME || !ready2send)
        return;

    if (g_netClient)
    {
        // A player in the match: "go" has arrived. Run what the host handed
        // out before it; that ends at the tick the host saved.
        if (!s_goPending)
            return;

        while (movefifoplc < g_player[connecthead].movefifoend)
        {
            // (lockstep: the host only hands out a tick it has this player's
            // input for; async: the host's tick inputs hold ours)
            if (!g_netAsyncMode && g_player[myconnectindex].movefifoend <= movefifoplc)
                return;

            G_DoMoveThings();

            if ((me->gm & (MODE_GAME|MODE_EOL|MODE_RESTART)) != MODE_GAME)
                return;
        }

        s_goPending = 0;
        Net_LateJoinIntegrate(s_go);
        return;
    }

    if (!g_netServer)
        return;

    Net_HostCheckSilence();
    Net_HostLateJoin();
}

// Joining player: a piece of the state of the match.
static void Net_ReceiveLateJoinState(const uint8_t *pbuf, int32_t length)
{
    if (!s_lateJoinWaiting || length < 2)
        return;

    if (!NNB_ChunkIn(&s_joinState, pbuf+1, length-1, NET_JOIN_CHUNK, NET_JOIN_MAX_BYTES / NET_JOIN_CHUNK))
        return;

    if (NNB_ChunkInComplete(&s_joinState))
    {
        LOG_F(INFO, "Got the state of the match, %d bytes in %d pieces", NNB_ChunkInSize(&s_joinState), s_joinState.total);
        if (s_joinGoHere)
            Net_JoiningService();   // (a match that did not stop says "go" first)
    }
}

// Joining player: could not enter. Back to the title, with the reason in the log.
static void Net_LateJoinFailed(const char *why)
{
    LOG_F(ERROR, "Cannot join the running match: %s", why);
#ifdef __EMSCRIPTEN__
    char text[160];
    Bsnprintf(text, sizeof(text), "Cannot join the running match: %s.", why);
    Net_WebBackToMenu(text);
#endif
    G_AddUserQuote("Cannot join the match");
    NNB_ChunkInFree(&s_joinState);
    s_heldTicks.clear();
    s_heldStream.clear();
    s_lateJoinWaiting = 0;
    g_netDisconnect = 1;
}

static void Net_ReceiveLateJoinGo(const uint8_t *pbuf, int32_t length, int32_t forme)
{
    nnb_reader_t r = NNB_Reader(pbuf, length);
    if (NNB_Get8(&r) != PACKET_LATEJOIN_GO)
        return;

    netjoingo_t go;
    go.slot = NNB_Get8(&r);
    go.roster = NNB_Get32(&r);
    Net_GetJoinInfo(&r, &go.info);
    go.tick = (int32_t)NNB_Get32(&r);
    go.noStop = NNB_Get8(&r);
    go.ready = (int32_t)NNB_Get32(&r);

    if (!r.ok || go.slot <= 0 || go.slot >= NNB_MAX_SLOTS || !(go.roster & (1u << go.slot)))
        return;

    if (!forme)
    {
        if (!g_netMatchRunning)
            return;
        if (go.noStop)
        {
            // The match does not stop: the newcomer's input is in the host's
            // tick inputs from <tick> on, which come behind this; it comes in
            // right before that tick runs (Net_LateJoinBeforeTick).
            if (!s_admissions.add(go))
                return;
            Net_StartSlotInputs(go.slot, go.tick);
            LOG_F(INFO, "%s comes into the match at tick %d; the match does not stop", go.info.name, go.tick);
            return;
        }
        // A player in the match. The ticks the host handed out before this
        // may not have been run yet: Net_CheckLateJoin does the rest.
        s_go = go;
        s_goPending = 1;
        return;
    }

    if (!s_lateJoinWaiting)
        return;

    // (Every other player's input of the tick before the newcomer's first.)
    for (int p = 0; p < NNB_MAX_SLOTS; p++)
    {
        s_joinBase[p] = {};
        if (go.noStop && p != go.slot && (go.roster & (1u << p)))
            Net_GetInputChanges(&r, &s_joinBase[p], NNB_Get16(&r));
    }
    if (!r.ok)
        return;

    s_joinGo = go;
    s_joinGoHere = 1;
    Net_JoiningService();
}

// Joining player: the state and "go" are here. Load the state and enter.
// False: it could not (Net_LateJoinFailed has said why).
static bool Net_LateJoinEnter(void)
{
    if (!NNB_ChunkInComplete(&s_joinState))
    {
        Net_LateJoinFailed(s_joinState.data ? "the state of the match did not all come" : "the host sent no state");
        return false;
    }

    // The container checks the kind of build, the size and the checksum, and
    // unpacks it.
    nnb_state_t opened;
    if (!NNB_StateOpen(&opened, s_joinState.data, NNB_ChunkInSize(&s_joinState), NNB_GAME_RR, Net_StateFormat()))
    {
        Net_LateJoinFailed(opened.error);
        return false;
    }
    NNB_ChunkInFree(&s_joinState);

    int32_t saveLength = 0, choiceLength = 0, hostLength = 0;
    const uint8_t *const save = NNB_StateFind(&opened, "SAVE", &saveLength);
    const uint8_t *const choices = NNB_StateFind(&opened, "PLYR", &choiceLength);
    const uint8_t *const host = NNB_StateFind(&opened, "HOST", &hostLength);

    if (!save || saveLength <= 0 || !choices || choiceLength != NNB_MAX_SLOTS*MAX_WEAPONS || !host || hostLength != 1)
    {
        NNB_StateFree(&opened);
        Net_LateJoinFailed("a part of the state of the match is missing");
        return false;
    }

    myconnectindex = s_joinGo.slot;
    G_MaybeAllocPlayer(myconnectindex);

    // A match that did not stop: loaded as a demo's state is, which leaves
    // everything the game reads as the host wrote it, so that this game and
    // theirs, which did not load anything, run on alike (Net_WriteMatchState).
    // Else every machine loads the state (Net_LateJoinReload).
    int const failed = G_LoadNetSnapshot((const char *)save, saveLength, false, s_joinGo.noStop != 0);

    if (failed)
    {
        myconnectindex = 0;
        NNB_StateFree(&opened);

        if (failed >= 200)
        {
            // part of it is loaded: there is no game to go back to
            LOG_F(ERROR, "Cannot join the running match: the state could not be loaded (%d)", failed);
            G_GameExit("Joining the match failed: the state of the match could not be loaded.");
        }

        Net_LateJoinFailed(failed > 100 ? "the host has another version of the program, or other game data or scripts"
                                        : "the state the host sent cannot be read");
        return false;
    }

    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        Bmemcpy(g_player[i].wchoice, choices + i*MAX_WEAPONS, MAX_WEAPONS);
    g_netHostSpectates = host[0] != 0;
    if (g_netHostSpectates)
        LOG_F(INFO, "The host has no window and only watches: its player is not in the match");
    {
        int32_t asyncLength = 0;
        const uint8_t *const async = NNB_StateFind(&opened, "ASYN", &asyncLength);
        g_netAsyncMode = async && asyncLength == 1 && async[0];
    }
    {
        int32_t moreLength = 0;
        const uint8_t *const more = NNB_StateFind(&opened, "MORE", &moreLength);
        Net_TakeMatchMore(more, moreLength);
    }
    if (s_joinGo.noStop)
    {
        // The counts of the match at the tick it comes in at, every player's
        // input of the tick before (the host's tick inputs are changes from
        // them), and where everybody was in the ticks before.
        int32_t const tick = s_joinGo.tick;
        movefifoplc = movefifosendplc = tick;
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
        {
            g_player[p].movefifoend = tick;
            inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)][p] = s_joinBase[p];
        }
        NNB_PredictReset(&g_rrPredict, tick);
        int32_t rewindLength = 0;
        const uint8_t *const rewind = NNB_StateFind(&opened, "RWND", &rewindLength);
        if (rewind && rewindLength == (int32_t)sizeof(s_rewind))
            Bmemcpy(&s_rewind, rewind, sizeof(s_rewind));
    }
    NNB_StateFree(&opened);

    s_lateJoinWaiting = 0;
    g_netMatchRunning = 1;
    // A snapshot join bypasses the normal map loader, including its
    // switch from the loading timeout to the active match timeout.
    Net_SetPatience(0);
    ud.recstat = 0;
    Net_ResyncForget();

    Net_LateJoinIntegrate(s_joinGo);

    if (s_joinGo.noStop)
    {
        // The host's tick inputs that came meanwhile, from that tick on. Our
        // own inputs are numbered from that tick too: the host files the
        // n-th that comes from us in tick tick+n (Net_StartSlotInputs,
        // NNB_AsyncArrived). Up to 1.0.59 our count was set to the host's,
        // and every input of ours went into the match's ticks that many
        // before its number, the one the prediction played it in: every
        // start, stop and turn ran early in the match.
        int const held = (int)s_heldTicks.size();
        while (!s_heldTicks.empty())
        {
            std::vector<uint8_t> &t = s_heldTicks.front();
            Net_ParsePacket(t.data(), (int)t.size());
            s_heldTicks.pop_front();
        }
        int32_t const behind = g_player[connecthead].movefifoend - g_player[myconnectindex].movefifoend;
        if (behind >= NNB_STREAM_JUMP_TICKS && Net_AsyncPlayer() && g_movesPerPacket == 1)
        {
            // Ticks can precede the join state on Redneck's separate data
            // channel. NNB_AsyncCatchUp accounts for them in batches. Show
            // the first live frame after those ticks, not the old spawn
            // and then a full second of moving geometry in two pictures.
            s_joinViewTick = g_player[connecthead].movefifoend - 1;
            s_joinViewStart = timerGetTicks();
            ototalclock = totalclock - TICSPERFRAME;
        }
        else if (behind > 0)
            ototalclock -= TICSPERFRAME * behind;
        Net_ResetPrediction();
        LOG_F(INFO, "In the match at tick %d; it did not stop (%d of its ticks to run)", s_joinGo.tick, held);
    }
    // The state stream's packets that came while it waited (CHAN_STREAM).
    for (auto const &d : s_heldStream)
        Net_StreamGotDatagram(d.data(), (int32_t)d.size());
    s_heldStream.clear();

    screenpeek = myconnectindex;
    g_player[myconnectindex].ps->gm = MODE_GAME;
    Menu_Close(myconnectindex);

    int const mapIndex = ud.volume_number*MAXLEVELS + ud.level_number;

    if (boardfilename[0])
        LOG_F(INFO, "Joined the match on the user map %s", boardfilename);
    else if ((unsigned)mapIndex < ARRAY_SIZE(g_mapInfo) && g_mapInfo[mapIndex].name)
        LOG_F(INFO, "Joined the match on E%dL%d: %s", ud.volume_number+1, ud.level_number+1, g_mapInfo[mapIndex].name);

    return true;
}

bool Net_JoiningView(void)
{
    if (s_joinViewTick < 0)
        return false;
    // Only wait on data already in memory. Keep the menu accessible even
    // if the tick loop stops during a map change or disconnection.
    if (Net_AsyncPlayer() && ready2send && (int32_t)movefifoplc < s_joinViewTick &&
        (uint32_t)(timerGetTicks() - s_joinViewStart) < 250)
        return true;
    s_joinViewTick = -1;
    return false;
}

// Joining player: Redneck Rampage's steps of coming into a running match, in
// the order every game shares (glue/nnblatejoin.h). They are taken when a
// packet of the host's brings the next one: PACKET_LATEJOIN_WAIT is the
// offer (the player's connecting was its answer: it says nothing more),
// PACKET_LATEJOIN_GO behind the state lets it in. A host that stops
// answering is noticed by enet (Net_SetPatience), so there are no limits here.
static void Net_JoiningService(void)
{
    struct RrJoining
    {
        bool offered() { return s_lateJoinWaiting != 0; }
        void answer() { }
        bool here() { return s_joinGoHere != 0 && (!s_joinGo.noStop || NNB_ChunkInComplete(&s_joinState)); }
        bool enter()
        {
            s_joinGoHere = 0;
            return Net_LateJoinEnter();
        }
        uint32_t heard() { return timerGetTicks(); }
        void fail(const char *why) { Net_LateJoinFailed(why); }
    } game;

    NNB_JoiningService(&s_coming, game, 0, 0, timerGetTicks());
}

// ---------------------------------------------------------------------------
// State sync (glue/nnbresync.h): the host's state of the match is the truth.
//
// A player whose state is not the host's any more (the check of every tick
// finds it, on the host and on the player), or who has fallen far behind the
// match, gets the host's state of one tick and takes it in place: it loads it
// between two frames, runs the ticks played since again from the inputs it
// already holds (silently), and plays on. Nobody else notices and the match
// does not stop. Up to 1.0.38 the screen said "Out Of Sync" and the match was
// lost.
//
// The state is the one a newcomer loads (Net_WriteMatchState), with nothing
// packed, so that the second one a player needs goes as its difference from
// the first. Unlike a newcomer's it is written between two ticks of a match
// that goes on, and only the player it is for loads it: so the load has to
// give back exactly what the host held (G_LoadNetSnapshot with inPlace).
//
// The three packets travel on the channel of the inputs, in order with them.
// The state of tick T is written when the inputs of every tick before T have
// gone out, so it reaches the player behind them; the player's answer reaches
// the host behind the sync values of the ticks the player ran before it.
//
// A sync value carries the number of the tick after the one it was taken in
// (Net_GetSyncStat is called behind movefifoplc++): the value numbered T+1 is
// of the state of tick T. Hence the "+ 1" where the values of a state are
// forgotten or forgiven below.
//
// What is tied to a tick and is not an input: a player leaves by a bit in the
// inputs, and a pause is one too, so the ticks that are run again do both
// again. A newcomer and a new level start the count of ticks again, and
// with it whatever state was on its way (Net_ResyncNewCount).
//
//   NNB_RESYNC_TEST=<n>   (player) ask for the state every n ticks although
//                         nothing is wrong: every load must leave it in sync
//   NNB_RESYNC_EVERY=<ms> (host) least time between two states for a player
//   NNB_DESYNC_AT / NNB_DESYNC_EVERY  (player) spoil the game on purpose
//   RR_STATECHECK=<1|2>   (player) compare states byte by byte (Net_StateCheck)
//   RR_RESYNC_HOLD=<n>    (player) let a state wait for up to n ticks (Net_ResyncService)
//   NNB_SLOW_TICK=<ms>[,<from>[,<to>]]  (player) a computer too slow for the match: it falls behind
// ---------------------------------------------------------------------------
#define NET_RESYNC_CHUNK  1024         // fit a browser peer's 1099-byte MTU with ENet and game headers
#define NET_RESYNC_WINDOW (32*1024)    // bytes to a player that may wait to be acknowledged
#define NET_STREAM_MAX    1040         // bytes of a packet of the state stream at most: one that is never cut in pieces

static nnb_resynchost_t   s_resyncHost[NNB_MAX_SLOTS];
static nnb_resyncplayer_t s_resyncPlayer;
static bool               s_resyncSilenced;   // player: ticks are being run again, and nothing of them is heard or said
static bool               s_resyncGaveUp;     // player: the host's state was of no use three times in a row
static void Net_StreamFloor(int32_t tick) { NNB_StreamPlayerFloor(&s_streamPlayer, tick); }
// The state stream waits for a newcomer's own input (glue/nnbstream.h,
// NNB_StreamHostNewcomer).
static void Net_StreamHeard(int slot, bool newcomer)
{
    if (newcomer)
        NNB_StreamHostNewcomer(&s_streamHost, slot);
    else
        NNB_StreamHostHeard(&s_streamHost, slot);
}
static uint32_t           s_streamLeft;       // host: places whose player left or changed since its last round (a bit a place)

// Whether the match has a host whose state repairs a player's. (Without one,
// peer-to-peer, a lost sync is what it was: shown on the screen, for good.)
bool Net_ResyncApplies(void)
{
    return numplayers > 1 && !g_networkBroadcastMode && g_netMatchRunning && (g_netServer || g_netClient);
}

static bool Net_ResyncGaveUp(void) { return s_resyncGaveUp; }

// No sound while the ticks since a state are run again: they were heard when
// they were run the first time. (S_PlaySound and S_PlaySound3D ask
// Net_ResyncQuiet. The sound setting itself is left alone: the sprites that
// make the level's sounds start theirs again when it changes.)
static void Net_ResyncSilence(bool on)
{
    // The ticks since the state have been run again: the sprites are the
    // ones of now again, and a sound whose sprite is not the same one as
    // before the state is stopped (sounds.cpp).
    if (s_resyncSilenced && !on)
        S_ResyncSettleVoices(true);

    s_resyncSilenced = on;
}

// Player: a tick is being run again after a state was taken. What it says was
// said the first time (a sound, a line on the screen or in the log).
// (Or of a demo, on the way to another moment of it.)
bool Net_ResyncQuiet(void) { return s_resyncSilenced || RR_DemoQuiet(); }

// For the tests: RR_STATECHECK in a player's environment compares states
// byte by byte and writes what differs to the log ("State check: ..."), block
// by block (savegame.cpp says where each block lies):
//   1  after it took the host's state of a tick, it writes its own down and
//      compares the two: what a load does not give back as it was saved
//   2  also, before every tick it writes its own state down, and when the
//      host's state of a tick comes it compares the two: what the two games
//      did not work out alike (or only this computer sets)
// What this computer keeps as its own shows in both (Net_ResyncLoad).
static int Net_StateCheck(void)
{
    static int check = -1;
    if (check < 0)
    {
        const char *const env = getenv("RR_STATECHECK");
        check = env ? Batoi(env) : 0;
        g_netSnapshotMap = check > 0;
    }
    return check;
}

static struct { int32_t tick, raw, packed; char *lz; } s_checkRing[64];

static void Net_StateCheckCompare(const char *what, int32_t tick, const uint8_t *mine, int32_t mineLength,
                                  const uint8_t *host, int32_t hostLength)
{
    if (mineLength != hostLength)
    {
        LOG_F(WARNING, "State check: %s of tick %d: %d bytes here, %d from the host", what, tick, mineLength, hostLength);
        return;
    }

    // One line for each block that differs: how many bytes in how many of
    // its elements, which elements (the first of them) and which bytes of an
    // element (the lowest of them), and the first bytes that differ.
    enum { LISTED = 12 };
    int32_t bytes = 0, blocks = 0, block = -2, blockBytes = 0, elements = 0, lastElement = -1, firstAt = 0;
    int32_t listed[LISTED], listedCount = 0, inElement[LISTED], inElementCount = 0;

    auto const say = [&](void)
    {
        if (block == -2)
            return;

        const char *part = "the header";
        int32_t index = 0, element = 0, byte = firstAt;
        G_NetSnapshotWhere(firstAt, &part, &index, &element, &byte);

        char first[64] = "", which[160] = "", where[160] = "";
        for (int k = 0; k < 8 && firstAt + k < mineLength; k++)
            Bsprintf(first + Bstrlen(first), "%02x/%02x ", mine[firstAt + k], host[firstAt + k]);
        for (int k = 0; k < listedCount; k++)
            Bsprintf(which + Bstrlen(which), "%d ", listed[k]);
        for (int k = 0; k < inElementCount; k++)
            Bsprintf(where + Bstrlen(where), "%d ", inElement[k]);

        LOG_F(WARNING, "State check: %s of tick %d: %s[%d]: %d bytes in %d elements; elements %s; bytes of an element %s; first here/host %s",
              what, tick, part, index, blockBytes, elements, which, where, first);
        blocks++;
    };

    for (int32_t at = 0; at < mineLength; at++)
    {
        if (mine[at] == host[at])
            continue;

        const char *part = "?";
        int32_t index = 0, element = 0, byte = at;
        int const now = G_NetSnapshotWhere(at, &part, &index, &element, &byte);

        if (now != block)
        {
            say();
            block = now;
            blockBytes = elements = listedCount = inElementCount = 0;
            lastElement = -1;
            firstAt = at;
        }
        if (element != lastElement)
        {
            elements++;
            lastElement = element;
            if (listedCount < LISTED)
                listed[listedCount++] = element;
        }

        int k = 0;
        while (k < inElementCount && inElement[k] != byte)
            k++;
        if (k == inElementCount && inElementCount < LISTED)
            inElement[inElementCount++] = byte;

        blockBytes++;
        bytes++;
    }
    say();

    LOG_F(INFO, "State check: %s of tick %d: %d bytes differ in %d blocks", what, tick, bytes, blocks);
}

// This machine's state before a tick, kept packed for a while.
static void Net_StateCheckKeep(void)
{
    int32_t length = 0;
    char *const own = G_SaveNetSnapshot(&length, true);

    if (!own)
        return;

    auto &slot = s_checkRing[movefifoplc & (ARRAY_SIZE(s_checkRing) - 1)];
    free(slot.lz);
    slot.lz = (char *)malloc(LZ4_compressBound(length));
    slot.packed = slot.lz ? LZ4_compress_default(own, slot.lz, length, LZ4_compressBound(length)) : 0;
    slot.raw = length;
    slot.tick = slot.packed > 0 ? movefifoplc + 1 : 0;  // (0: nothing kept)
    Xfree(own);
}

// The host's state of <tick> came: against this machine's own of that tick.
static void Net_StateCheckAgainstOwn(int32_t tick, const uint8_t *host, int32_t hostLength)
{
    if (movefifoplc == tick)
        Net_StateCheckKeep();  // (the tick this machine runs next: its state of now)

    auto const &slot = s_checkRing[tick & (ARRAY_SIZE(s_checkRing) - 1)];

    if (slot.tick != tick + 1 || !slot.lz)
    {
        LOG_F(INFO, "State check: this game's own state of tick %d is not kept (it is at tick %d)", tick, (int)movefifoplc);
        return;
    }

    uint8_t *const own = (uint8_t *)malloc(slot.raw);

    if (own && LZ4_decompress_safe(slot.lz, (char *)own, slot.packed, slot.raw) == slot.raw)
        Net_StateCheckCompare("this game's own state and the host's", tick, own, slot.raw, host, hostLength);

    free(own);
}

// Player, before every tick: once the ticks since the state have been run
// again, the next one is new and is heard.
void Net_ResyncBeforeTick(void)
{
    if (s_resyncSilenced && movefifoplc >= s_resyncPlayer.catchUpTo)
        Net_ResyncSilence(false);

    if (Net_StateCheck() >= 2 && myconnectindex != connecthead && Net_ResyncApplies())
        Net_StateCheckKeep();
}

// The count of ticks starts again (a level, a newcomer taken in): a state on
// its way is of the old count. What a player holds stays the base of its next
// one; if the two ends do not agree on it any more, the player says so and
// gets a whole one.
static void Net_ResyncNewCount(void)
{
    RR_DemoNewCount();
    P_WeaponAheadReset();
    NNB_ResyncHostNewCount(s_resyncHost, NNB_MAX_SLOTS);
    NNB_ResyncPlayerNewCount(&s_resyncPlayer);
    // The state stream: its next state is a key of the new count, and a
    // player takes none of the old count.
    NNB_StreamHostNewCount(&s_streamHost);
    NNB_StreamPlayerNewCount(&s_streamPlayer);
    S_ResyncSettleVoices(false);  // (the sprites are others now: nothing is told by them)
    Net_ResyncSilence(false);
    s_resyncGaveUp = false;
}

// Host: nothing is kept of the player who had this place. (The state stream
// forgets it in its next round: until then nobody is there, Net_ResyncService.)
static void Net_ResyncForgetPlayer(int playerNum)
{
    if ((unsigned)playerNum < NNB_MAX_SLOTS)
    {
        NNB_ResyncHostReset(&s_resyncHost[playerNum]);
        s_streamLeft |= 1u << playerNum;
    }
}

// Another match, or none: nothing is kept of the last one.
static void Net_ResyncForget(void)
{
    for (auto &h : s_resyncHost)
        NNB_ResyncHostReset(&h);
    NNB_ResyncPlayerNewCount(&s_resyncPlayer);
    NNB_ResyncInReset(&s_resyncPlayer.in);
    s_resyncPlayer.fails = 0;
    NNB_StreamHostReset(&s_streamHost);
    NNB_StreamPlayerReset(&s_streamPlayer);
    s_streamLeft = 0;
    g_rrSync.streamMask = 0;
    S_ResyncSettleVoices(false);
    Net_ResyncSilence(false);
    s_resyncGaveUp = false;
}

// Host: a player asks for the state. [type][why 1][tick 4][base tick 4]
static void Net_ResyncGotAsk(int from, const uint8_t *pbuf, int32_t length)
{
    nnb_reader_t r = NNB_ReaderAt(pbuf, length, 1);
    int const why = NNB_Get8(&r);
    int32_t const tick = (int32_t)NNB_Get32(&r);
    int32_t const base = (int32_t)NNB_Get32(&r);

    if (r.ok)
        NNB_ResyncHostAsked(&s_resyncHost[from], why, tick, base, timerGetTicks());
}

// Host: a player took the state (or could not). [type][tick 4][at 4][ok 1]
static void Net_ResyncGotDone(int from, const uint8_t *pbuf, int32_t length)
{
    nnb_reader_t r = NNB_ReaderAt(pbuf, length, 1);
    int32_t const tick = (int32_t)NNB_Get32(&r);
    int32_t const at = (int32_t)NNB_Get32(&r);
    bool const ok = NNB_Get8(&r) != 0;

    if (!r.ok)
        return;

    // (The answer to a key of the state stream.)
    if (NNB_StreamHostAck(&s_streamHost, from, at, ok))
        return;

    // Its values are compared again from the first one it took after it had
    // run the ticks since the state again: the one of tick <at>.
    char text[256];
    if (NNB_ResyncHostAnswered(&s_resyncHost[from], g_player[from].user_name, tick, at, ok, timerGetTicks(), text, sizeof(text)))
        NNB_SyncForgive(&g_rrSync, from, at + 1);
    if (text[0])
        LOG_F(INFO, "%s", text);
}

// Player: a piece of the host's state. [type][id 1][piece 2][pieces 2][bytes 2][data]
static void Net_ResyncGotPiece(const uint8_t *pbuf, int32_t length)
{
    NNB_ResyncPlayerPiece(&s_resyncPlayer, pbuf + 1, length - 1);
}

// Player: takes the host's state (an unpacked container) in place and makes
// its tick the next one to run. Returns NULL, or why it could not.
// <stream>: one of the states that come all the time (the state stream). It
// says nothing, and it leaves the prediction of this player's view alone
// (see "The view" at the state stream further down).
// What a player's record holds of how its view is drawn (Net_ResyncLoad says
// why it is this computer's own).
struct net_own_t
{
    uint8_t gm, overShoulder;
    uint16_t zoom;
    int8_t scream;
    int16_t visibility, orotscrnang, fta, ftq, drugStat[3];
    int32_t drugAspect, drugTimer;
    uint8_t drugMode;
    palette_t pals;
};

static void Net_OwnTake(net_own_t *own)
{
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
    {
        if (DukePlayer_t const *const ps = g_player[i].ps)
        {
            auto &o = own[i];
            o.gm = ps->gm;
            o.overShoulder = ps->over_shoulder_on;
            o.zoom = ps->zoom;
            o.scream = ps->scream_voice;
            o.visibility = ps->visibility;
            o.orotscrnang = ps->orotscrnang;
            o.fta = ps->fta;
            o.ftq = ps->ftq;
            Bmemcpy(o.drugStat, ps->drug_stat, sizeof(o.drugStat));
            o.drugAspect = ps->drug_aspect;
            o.drugTimer = ps->drug_timer;
            o.drugMode = ps->drug_mode;
            o.pals = ps->pals;
        }
    }
}

static void Net_OwnBack(net_own_t const *own)
{
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
    {
        if (DukePlayer_t *const ps = g_player[i].ps)
        {
            auto const &o = own[i];
            ps->gm = o.gm;
            ps->over_shoulder_on = o.overShoulder;
            ps->zoom = o.zoom;
            ps->scream_voice = o.scream;  // (the number of a sound that plays here, or does not)
            ps->visibility = o.visibility;
            ps->orotscrnang = o.orotscrnang;
            ps->fta = o.fta;
            ps->ftq = o.ftq;
            Bmemcpy(ps->drug_stat, o.drugStat, sizeof(o.drugStat));
            ps->drug_aspect = o.drugAspect;
            ps->drug_timer = o.drugTimer;
            ps->drug_mode = o.drugMode;
            ps->pals = o.pals;
        }
    }
}

// The match run ahead (net_ahead.cpp): what is this computer's own, as it was
// when the match's state was kept (a run changes it as the match would).
static net_own_t s_aheadOwn[NNB_MAX_SLOTS];

// <ahead>: the match's own state taken back after the match was run ahead
// (net_ahead.cpp): what was this computer's own then is put back, and the
// prediction, the sync check and the sounds go on as they were.
static const char *Net_ResyncLoad(const uint8_t *container, int32_t size, int32_t *outTick, bool stream = false, bool ahead = false)
{
    double const t0 = timerGetFractionalTicks();

    // (Not packed, it is read where it lies: the sections point into
    // <container>, which stays until this returns.)
    nnb_state_t opened;
    if (!NNB_StateOpenEx(&opened, container, size, NNB_GAME_RR, Net_StateFormat(), true))
        return opened.error;

    int32_t saveLength = 0, choiceLength = 0, moreLength = 0;
    const uint8_t *const save = NNB_StateFind(&opened, "SAVE", &saveLength);
    const uint8_t *const choices = NNB_StateFind(&opened, "PLYR", &choiceLength);
    const uint8_t *const more = NNB_StateFind(&opened, "MORE", &moreLength);

    if (!save || saveLength <= 0 || !choices || choiceLength != NNB_MAX_SLOTS*MAX_WEAPONS || !more || moreLength < NET_STATE_MORE_SIZE)
    {
        NNB_StateFree(&opened);
        return "it is missing a part";
    }

    int32_t const tick = (int32_t)opened.tick;

    // The match's inputs from that tick on have to be here still: the ticks
    // since are run again from them (or, when the state is ahead of this
    // computer, the match goes on from it). The host sent every input before
    // that tick ahead of the state.
    int32_t newest = 0;
    for (int TRAVERSE_CONNECT(i))
        newest = max<int32_t>(newest, g_player[i].movefifoend);

    bool const demo = RR_DemoWatching();   // (there is nothing of this computer's in the match then)

    if (!demo && !ahead && (tick < 0 || tick > g_player[connecthead].movefifoend || newest - tick > MOVEFIFOSIZ - 4))
    {
        NNB_StateFree(&opened);
        return "the match's inputs since its tick are not here any more";
    }

    // What is this computer's own and a saved game holds anyway: for every
    // player whether its menu is open, its view from behind, the scale of
    // its map (a player's own machine alone sets them) and the sound of its
    // scream; who is still in the match as the host's packets tell it; a few
    // settings; the map as far as seen; where the clouds are; which music
    // plays; where the level's file is; what the sprites that make the
    // level's sounds hold of them (S_ResyncNoteVoices).
    //
    // And what a player's record holds of how its view is drawn. The code
    // that draws a frame moves these on, for the player whose view it draws,
    // so a host that draws nothing (or draws its own view) holds other
    // values of them than the player's own computer, and its state brought
    // them along: a flash of light that never faded (visibility), the roll of
    // the screen a frame ago, the stages of the view that swims (Rides
    // Again). Also the line of text on the screen and how long it stays: a
    // computer writes its own there (the name of the player aimed at, what a
    // key of its own did), and the flash of the screen, which one effect
    // gives to the player of the computer it runs on. None of these is read
    // by the game's logic.
    static net_own_t own[NNB_MAX_SLOTS];
    uint8_t inMatch[NNB_MAX_SLOTS];

    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        inMatch[i] = g_player[i].playerquitflag;
    if (ahead)
        Bmemcpy(own, s_aheadOwn, sizeof(own));
    else
        Net_OwnTake(own);

    // The palette of whose view this is: a load sets it again at the next
    // frame. When the state has the same one, what was asked for before (a
    // change a tick from now, or nothing) stays as it was.
    int const viewer = (unsigned)screenpeek < NNB_MAX_SLOTS && g_player[screenpeek].ps ? screenpeek : myconnectindex;
    int const paletteBefore = g_player[viewer].ps->palette;
    int const restoreBefore = g_restorePalette;

    // (for the check further down: this machine's values of the state it has
    // now, and how many players it counts)
    int32_t const was = movefifoplc;
    uint32_t ownValues[NNB_SYNC_MAXCHECKS] = {};
    int playersBefore = 0;
    if (g_rrSync.count && !ahead)
        Net_SyncValuesNow(ownValues);
    for (int TRAVERSE_CONNECT(i))
        playersBefore++;

    auto const myAutoRun = ud.auto_run;
    auto const myGod = ud.god;
    auto const myMusicEpisode = ud.music_episode;
    auto const myMusicLevel = ud.music_level;
    auto const myUserMap = ud.user_map;
    auto const myCloudX = g_cloudX;
    auto const myCloudY = g_cloudY;
    int const wasPaused = ud.pause_on;
    static uint8_t mySeen[MAXSECTORS>>3];
    static char myBoard[BMAX_PATH];
    Bmemcpy(mySeen, &show2dsector[0], sizeof(mySeen));
    Bmemcpy(myBoard, currentboardfilename, BMAX_PATH);

    if (Net_StateCheck() >= 2 && !ahead)
        Net_StateCheckAgainstOwn(tick, save, saveLength);

    // What this computer hears goes on: its sounds and music are not stopped
    // as a loaded game's are. So does what the code that draws keeps in the
    // arrays of the sprites (savegame.cpp says what).
    if (!ahead)
        S_ResyncNoteVoices();
    G_NetSnapshotKeepOwn();

    int const failed = G_LoadNetSnapshot((const char *)save, saveLength, true);

    if (!failed && Net_StateCheck() >= 1 && !ahead)
    {
        // What the load gave back, before anything that is this computer's own
        // is put back.
        int32_t againLength = 0;
        char *const again = G_SaveNetSnapshot(&againLength, true);
        if (again)
            Net_StateCheckCompare("the host's state loaded and written again", tick, (const uint8_t *)again, againLength, save, saveLength);
        Xfree(again);
    }

    G_NetSnapshotOwnBack();

    if (failed && failed < 200)
    {
        // nothing of it was loaded
        if (!ahead)
            S_ResyncStopStrayVoices();
        g_restorePalette = restoreBefore;
        NNB_StateFree(&opened);
        return failed > 100 ? "it is of another version of the program, other game data or another level"
                            : "the game could not read it";
    }

    Net_OwnBack(own);

    // The time to the end of the last level of Rides Again (CON_MAMAEND) is
    // counted in the record of the player of the computer it runs on: the
    // host's state has it in the host's, and this computer counts in its own.
    if (!demo && !ahead)
        g_player[myconnectindex].ps->level_end_timer = g_player[connecthead].ps->level_end_timer;

    if (g_player[viewer].ps->palette == paletteBefore)
        g_restorePalette = restoreBefore;

    ud.auto_run = myAutoRun;
    if (!demo)
        ud.god = myGod;
    ud.music_episode = myMusicEpisode;
    ud.music_level = myMusicLevel;
    ud.user_map = myUserMap;
    g_cloudX = myCloudX;
    g_cloudY = myCloudY;
    if (!demo)
        Bmemcpy(&show2dsector[0], mySeen, sizeof(mySeen));
    Bmemcpy(currentboardfilename, myBoard, BMAX_PATH);
    // (A state of a tick gone by: a sprite made since is here again once the
    // ticks since have been run again, and the sounds are looked at then.)
    if (!ahead)
        S_ResyncStopStrayVoices(!failed && was > tick);

    if (failed)
    {
        // Part of it is loaded. The next one, whole, puts that right.
        NNB_StateFree(&opened);
        LOG_F(ERROR, "State sync: the state of tick %d was loaded in part only (%d)", tick, failed);
        return "the game could not load all of it";
    }

    // What the saved game does not hold.
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        Bmemcpy(g_player[i].wchoice, choices + i*MAX_WEAPONS, MAX_WEAPONS);
    Net_TakeMatchMore(more, moreLength);
    if (!ahead && tick > was)
        NNB_RewindReadHistory(&opened, s_rewind, tick, numsectors);
    NNB_StateFree(&opened);

    // The players of the match at that tick are the list the state holds. One
    // who has left since leaves again when its tick is run again; the host's
    // packets have no place for it any more, so it stays out of those.
    uint8_t inList[NNB_MAX_SLOTS] = {};
    int count = 0;
    for (int TRAVERSE_CONNECT(i))
    {
        inList[i] = 1;
        count++;
    }
    numplayers = ud.multimode = count;
    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        g_player[i].playerquitflag = inList[i] && inMatch[i];
    if ((unsigned)screenpeek >= NNB_MAX_SLOTS || !inList[screenpeek])
        screenpeek = myconnectindex;

    // The match run ahead: back where it was, the prediction, the sync check
    // and the rest as they were.
    if (ahead)
    {
        movefifoplc = tick;
        *outTick = tick;
        return NULL;
    }

    // A pause that began or ended in between.
    if ((ud.pause_on != 0) != (wasPaused != 0))
    {
        S_PauseMusic(ud.pause_on != 0 || !ud.config.MusicToggle);
        S_PauseSounds(ud.pause_on != 0);
    }

    // What this machine's own check says of the state it had. The host's
    // values of the state's tick come behind the state, when this machine's
    // are forgotten (NNB_SyncRewind below): unless this machine found the
    // difference first, only the host's log would name it. Both states have
    // been here now, so the values of the host's are compared with this
    // machine's own of the same tick: taken a moment ago if it was at that
    // tick, on record (numbered one later, see above) if it had run it. Not
    // when a player left in between: the two then count different players.
    if (g_rrSync.count && count == playersBefore && was >= tick && !demo)
    {
        nnb_syncrec_t mine;
        mine.tick = -1;

        if (was == tick)
        {
            mine.tick = tick + 1;
            Bmemcpy(mine.v, ownValues, sizeof(mine.v));
        }
        else if (NNB_SyncMine(&g_rrSync, tick + 1)->tick == tick + 1)
            mine = *NNB_SyncMine(&g_rrSync, tick + 1);

        if (mine.tick >= g_rrSync.start && mine.tick >= g_rrSync.from[connecthead])
        {
            uint32_t hostValues[NNB_SYNC_MAXCHECKS] = {};
            Net_SyncValuesNow(hostValues);
            NNB_SyncCompare(&g_rrSync, connecthead, &mine, hostValues, Net_SyncReport);
        }
    }

    // Play on from the state's tick: the ticks since are run again from the
    // inputs in the queues, by the tick loop. This machine's sync values of
    // those ticks are of the state it had before.
    movefifoplc = tick;
    // Same-tick states keep the pair being drawn. A jump has no previous
    // geometry to interpolate from. Blending across the gap would move a
    // train by many ticks in one frame, then extrapolate it past the rider.
    if (!stream || tick > was)
        G_UpdateInterpolations();
    if (!stream || tick > g_rrPredict.cursor)
    {
        // A state past the end of local input supersedes the whole pose.
        NNB_PredictReset(&g_rrPredict, tick);
        Net_ResetPrediction();
    }
    NNB_SyncRewind(&g_rrSync, tick + 1);
    s_resyncGaveUp = false;
    pub = pus = NUMPAGES;

    if (!stream)
        LOG_F(INFO, "State sync: the state of tick %d loaded in %.1f ms", tick, timerGetFractionalTicks() - t0);
    *outTick = tick;
    return NULL;
}

// ---------------------------------------------------------------------------
// The match run ahead (zero ping, glue/nnbahead.h, net_ahead.cpp): the
// match's state is kept and, after the run, taken back in place, as the
// state stream's is (Net_WriteMatchState, Net_ResyncLoad). What the state
// does not hold and a tick changes is kept beside it.
// ---------------------------------------------------------------------------
static uint8_t *s_aheadState;
static int32_t s_aheadLength, s_aheadCap;
static struct
{
    int32_t interpolationCnt;
    int32_t oldipos[MAXINTERPOLATIONS], bakipos[MAXINTERPOLATIONS];
    int32_t *curipos[MAXINTERPOLATIONS];
    uint32_t moveThingsCount;
    int32_t userQuoteTime[MAXUSERQUOTES];
    int32_t pub, pus, showShareware;
    int32_t cameraSprite, lockclock;
    int32_t restorePalette;
} s_aheadKeep;

bool Net_AheadSave(void)
{
    // The last state's block is written over (G_GiveSaveMemory).
    if (s_aheadState && s_aheadCap)
        G_GiveSaveMemory(s_aheadState, s_aheadCap);
    else
        free(s_aheadState);   // (malloc()'s, as every state)
    char *save = NULL;
    int32_t saveLength = 0;
    s_aheadState = Net_WriteMatchState(true, &s_aheadLength, &save, &saveLength, &s_aheadCap);
    Xfree(save);
    if (!s_aheadState)
        return false;
    Net_OwnTake(s_aheadOwn);
    auto &k = s_aheadKeep;
    k.interpolationCnt = g_interpolationCnt;
    Bmemcpy(k.oldipos, oldipos, sizeof(oldipos[0]) * g_interpolationCnt);
    Bmemcpy(k.bakipos, bakipos, sizeof(bakipos[0]) * g_interpolationCnt);
    Bmemcpy(k.curipos, curipos, sizeof(curipos[0]) * g_interpolationCnt);
    k.moveThingsCount = g_moveThingsCount;
    Bmemcpy(k.userQuoteTime, user_quote_time, sizeof(k.userQuoteTime));
    k.pub = pub, k.pus = pus, k.showShareware = g_showShareware;
    k.cameraSprite = ud.camerasprite;
    k.lockclock = (int32_t)lockclock;
    k.restorePalette = g_restorePalette;
    return true;
}

bool Net_AheadRestore(void)
{
    int32_t tick = 0;
    const char *const err = s_aheadState ? Net_ResyncLoad(s_aheadState, s_aheadLength, &tick, false, true) : "nothing was kept";
    if (err)
    {
        LOG_F(ERROR, "Zero ping: the match's state could not be taken back (%s)", err);
        return false;
    }
    auto const &k = s_aheadKeep;
    g_interpolationCnt = k.interpolationCnt;
    Bmemcpy(oldipos, k.oldipos, sizeof(oldipos[0]) * k.interpolationCnt);
    Bmemcpy(bakipos, k.bakipos, sizeof(bakipos[0]) * k.interpolationCnt);
    Bmemcpy(curipos, k.curipos, sizeof(curipos[0]) * k.interpolationCnt);
    g_moveThingsCount = k.moveThingsCount;
    Bmemcpy(user_quote_time, k.userQuoteTime, sizeof(k.userQuoteTime));
    pub = k.pub, pus = k.pus, g_showShareware = k.showShareware;
    ud.camerasprite = k.cameraSprite;
    lockclock = k.lockclock;
    g_restorePalette = k.restorePalette;
    return true;
}

// A run's input of player <p> for the tick being run: what this computer
// has; this player's own only in the run with them (g_nnbAhead 1); nothing
// after what it has. Nothing that leaves, pauses or saves.
void Net_AheadInput(int p, input_t *out)
{
    int32_t const tick = movefifoplc;
    bool const own = p == myconnectindex;
    if ((own && g_nnbAhead != 1) || tick >= g_player[p].movefifoend)
    {
        *out = {};
        return;
    }
    *out = inputfifo[tick & (MOVEFIFOSIZ - 1)][p];
    out->bits &= ~(BIT(SK_PAUSE) | BIT(SK_MULTIFLAG) | BIT(SK_GAMEQUIT));
    if (own)
        out->rewind = 0;   // (nothing to put back, and the match's fields are the match's)
}

static void Net_ResyncSay(int level, const char *text)
{
    if (level == NNB_RESYNC_SAY_WARN)
        LOG_F(WARNING, "%s", text);
    else
        LOG_F(INFO, "%s", text);
}

// What the two sequencers (glue/nnbresync.h) need of this game.
struct RrResyncHost
{
    // (Not one whose place changed hands since the host's last round: the
    // state stream has to forget who had it first, Net_ResyncForgetPlayer.)
    bool there(int p)
    {
        return p != myconnectindex && g_netPlayerPeer[p] && g_player[p].playerquitflag && !s_quitPending[p]
               && !((s_streamLeft >> p) & 1);
    }
    const char *name(int p) { return g_player[p].user_name; }
    bool differs(int p) { return NNB_SyncPlayerDiffers(&g_rrSync, p); }
    int32_t firstTick() { return g_rrSync.firstTick; }

    // The state of tick T goes out behind the inputs of every tick before T.
    // In lockstep the host can have run a tick whose inputs it has not handed
    // out yet (they came in while it ran its ticks): they go out first.
    bool mayWrite()
    {
        if (s_join.phase != NNB_ADMIT_IDLE || s_admissions.count)
            return false;  // a newcomer is being taken in (the count of ticks is about to start again, or it comes in at a tick)
        if (!g_netAsyncMode && movefifoplc > movefifosendplc)
            Net_MasterSendTicks();
        return movefifoplc <= movefifosendplc;
    }

    uint8_t *write(int32_t *size, int32_t *tick)
    {
        double const t0 = timerGetFractionalTicks();
        char *save = NULL;
        int32_t saveLength = 0;

        *tick = movefifoplc;
        uint8_t *const state = Net_WriteMatchState(true, size, &save, &saveLength);
        Xfree(save);

        if (state)
            LOG_F(INFO, "State sync: the state of tick %d (%d bytes) written in %.1f ms", (int)movefifoplc, *size,
                  timerGetFractionalTicks() - t0);
        else
            LOG_F(WARNING, "State sync: the state of tick %d could not be written", (int)movefifoplc);
        return state;
    }

    int chunk() { return NET_RESYNC_CHUNK; }
    int keyBudget(int p, int bytes) { return NNB_EnetKeyBudget(g_netPlayerPeer[p], CHAN_KEYS, bytes); }
    bool room(int p) { return NNB_EnetPeerUnacked(g_netPlayerPeer[p]) < NET_RESYNC_WINDOW; }

    void send(int p, int id, const uint8_t *piece, int len, bool key = false)
    {
        NNB_EnetSendStatePiece(g_netPlayerPeer[p], CHAN_GAME, CHAN_KEYS, key, myconnectindex,
                               PACKET_RESYNC_STATE, id, piece, len);
        if (g_netServer)
            enet_host_service(g_netServer, NULL, 0);
    }

    void say(int level, const char *text) { Net_ResyncSay(level, text); }
};

struct RrResyncPlayer
{
    int32_t tick() { return movefifoplc; }
    int32_t hostEnd() { return s_admissions.readyEnd(g_player[connecthead].movefifoend); }

    bool differs(int32_t *tick)
    {
        if (!NNB_SyncPlayerDiffers(&g_rrSync, connecthead))
            return false;
        *tick = g_rrSync.firstTick;
        return true;
    }

    void ask(int why, int32_t tick, int32_t base)
    {
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, PACKET_RESYNC_ASK);
        NNB_Put8(&w, why);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)base);
        Net_SendPacket(connecthead, pkt, w.len);
    }

    void done(int32_t tick, int32_t at, bool ok)
    {
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, PACKET_RESYNC_DONE);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)at);
        NNB_Put8(&w, ok);
        Net_SendPacket(connecthead, pkt, w.len);
    }

    const char *load(const uint8_t *container, int32_t size, int32_t *tick) { return Net_ResyncLoad(container, size, tick); }
    // (a state of the state stream: the same load, saying nothing)
    const char *take(const uint8_t *container, int32_t size, int32_t *tick) { return Net_ResyncLoad(container, size, tick, true); }
    void quiet(bool on) { Net_ResyncSilence(on); }
    void settled() { S_ResyncSettleLoops(); }   // (glue/nnbresync.h, NNB_ResyncSettled)

    // The way out of a lost sync from before: the screen says so
    // (Net_DisplaySyncMsg). It keeps asking, and a state it can use puts
    // the match right again.
    void giveUp(const char *) { s_resyncGaveUp = true; }

    void say(int level, const char *text) { Net_ResyncSay(level, text); }
};

// For the tests, after every tick a player runs: NNB_SLOW_TICK makes its
// computer too slow for the match.
void Net_ResyncTestSlowTick(void) { NNB_ResyncTestSlowTick(movefifoplc); }

// ---------------------------------------------------------------------------
// The state stream (glue/nnbstream.h): the host sends the state of the match
// to every player all the time.
//
// State sync above sends the state to a player who asks for it, because its
// check values differ or it is far behind. Here nobody asks: ten times a
// second (--staterate <n>; 0: as above) the host writes its state down right
// after a tick, and every player gets what changed in it. A player's game
// still runs every tick from the inputs, and takes the host's state of a tick
// when it gets to that tick; so whatever it had worked out differently is gone
// a tenth of a second later, and nothing is shown or asked for. While a player
// is fed like this, its check values are counted, not acted on
// (g_rrSync.streamMask).
//
// Two ways to the player:
//   keys       whole states both ends hold, the base of what follows. They go
//              in the pieces of a state sync message (PACKET_RESYNC_STATE, on
//              the channel of the inputs, in order) and are answered with
//              PACKET_RESYNC_DONE.
//   snapshots  the state of a tick as its difference from a key, in packets
//              of at most a thousand bytes on a channel of their own
//              (CHAN_STREAM) that go once and may get lost: the next one says
//              the same and more.
//
// The state is the one state sync writes (Net_WriteMatchState, not packed)
// and it is taken by the same load (Net_ResyncLoad). What differs:
//
// The view. A state is usually taken at the very tick it is of, and then
// nothing in the game changes. So the load leaves this player's view alone:
// the copy the view is drawn from (mypos, myang... and where they were a tick
// ago, omypos, omyang...: the frames between two ticks are drawn from the one
// to the other), the record of where each predicted tick put the player and
// the count of predicted ticks all stay. The next tick the game runs checks
// that record against the game's player as after any tick
// (Net_CorrectPrediction), and only if the state has put the player
// somewhere else does the copy start again from it. (State sync's load puts
// the copy on the game's player, which is a few ticks behind the view: ten
// times a second that would shake the picture.) What the drawing code keeps
// in a player's record stays too (Net_ResyncLoad says which).
//
// The sounds. Ticks that are run again after a state of a tick gone by are
// silent, as above; a sound that plays is never stopped by it, and one whose
// sprite is gone plays to its end (sounds.cpp).
//
//   NNB_STREAMLOG=1   a line a second in the log of the host and of a player
//   NNB_STREAM_HZ=<n> states a second, for a host that was not told
// ---------------------------------------------------------------------------

// The host's side: as state sync's, and the channel that may lose packets.
struct RrStreamHost : RrResyncHost
{
    // Many times a second: it says nothing.
    uint8_t *write(int32_t *size, int32_t *tick)
    {
        char *save = NULL;
        int32_t saveLength = 0;

        *tick = movefifoplc;
        uint8_t *const state = Net_WriteMatchState(true, size, &save, &saveLength);
        Xfree(save);
        return state;
    }

    void stream(int p, const uint8_t *datagram, int len)
    {
        ENetPeer *const peer = g_netPlayerPeer[p];

        if (!peer || len <= 0 || len > NET_STREAM_MAX)
            return;

        ENetPacket *const packet = enet_packet_create(NULL, len, ENET_PACKET_FLAG_UNSEQUENCED);

        if (!packet)
            return;

        Bmemcpy(packet->data, datagram, len);

        if (enet_peer_send(peer, CHAN_STREAM, packet) < 0)
            enet_packet_destroy(packet);
    }
};

// Player: a packet of the host's state came (Net_ParseServerPacket). The
// player's side puts the packets of a state together and keeps it until the
// game gets to its tick.
static void Net_StreamGotDatagram(const uint8_t *datagram, int32_t length)
{
    if (g_netClient && myconnectindex != connecthead && length > 0 && length <= NET_STREAM_MAX)
        NNB_StreamPlayerDatagram(&s_streamPlayer, datagram, length);
}

// Whether this machine takes its steps of state sync and of the state stream
// now: in a match with a host, in the level, between two ticks.
static bool Net_ResyncMayRun(void)
{
    if (!Net_ResyncApplies() || ud.recstat == 2)
        return false;

    DukePlayer_t const *const me = g_player[myconnectindex].ps;

    if ((me->gm & (MODE_GAME|MODE_EOL|MODE_RESTART)) != MODE_GAME || !ready2send)
        return false;

    // (a player: not while a newcomer's "go" waits: the count of ticks is
    // about to start again)
    return myconnectindex == connecthead ? g_netServer != NULL : (g_netClient != NULL && !s_goPending);
}

// A player, before every tick it runs (G_MoveLoop): the host's state of that
// tick, if it is here, replaces what this game worked out. True: a state was
// taken, and the next tick to run is the state's (the same one, an earlier
// one whose ticks are run again, or a later one when this computer was far
// behind): the caller looks again whether that tick can be run.
bool Net_StreamTick(void)
{
    if (myconnectindex == connecthead || !Net_ResyncMayRun())
        return false;

    // (The packets of the states come in with the inputs, Net_GetPackets:
    // whatever came with the inputs this tick waited for is here.)
    RrResyncPlayer game;
    return NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, timerGetTicks(),
                                nnb_streampass_t::beforeTick, &g_rrSync, &NNB_Zp().effects);
}

// The host, right after every tick it has run (G_MoveLoop): the state of the
// match goes to the players when one is due, at once. A host hands out the
// inputs of a tick when it makes its own (Net_GetInput), a tick or more before
// it runs that tick (g_lag.jitter), so the state of a tick leaves a few
// milliseconds behind that tick's inputs, not ahead of them. A player that has
// not run the tick by then takes the state at its tick; one that has goes back
// to it and runs that one tick again.
void Net_StreamAfterTick(void)
{
    if (myconnectindex != connecthead || !Net_ResyncMayRun())
        return;

    s_streamHost.hz = g_nnbStateRate;

    s_streamHost.kb = g_nnbStateKb;

    RrStreamHost game;
    if (NNB_StreamHostState(&s_streamHost, NNB_MAX_SLOTS, game, timerGetTicks(), &g_rrSync))
        enet_host_flush(g_netServer);  // on its way now, not with the next packet
}

// The host and the players in the match call this from the main loop, between
// two ticks; never from inside a packet handler. A player calls it before
// every tick as well (G_MoveLoop): the main loop comes round only when the
// ticks that are due have been run, which a computer too slow for the match
// never gets to.
void Net_ResyncService(void)
{
    if (!Net_ResyncMayRun())
        return;

    uint32_t const now = timerGetTicks();

    if (myconnectindex == connecthead)
    {
        s_streamHost.hz = g_nnbStateRate;
        s_streamHost.kb = g_nnbStateKb;

        if (NNB_StreamHz(&s_streamHost) > 0)
        {
            // The state goes to every player all the time: nothing is asked
            // for and no check value is acted on. Here the players that came
            // and went and the pieces of the keys on their way; the states
            // themselves go out after a tick (Net_StreamAfterTick).
            RrStreamHost game;
            NNB_StreamHostPump(&s_streamHost, NNB_MAX_SLOTS, game, now);
            g_rrSync.streamMask = ~(1u << myconnectindex);
        }
        else
        {
            RrResyncHost game;
            NNB_ResyncHostRun(s_resyncHost, NNB_MAX_SLOTS, game, now);
            g_rrSync.streamMask = 0;
        }

        // (Whoever had a place that changed hands is forgotten now.)
        s_streamLeft = 0;
    }
    else
    {
        // For the tests: RR_RESYNC_HOLD=<n> in a player's environment: it
        // takes its steps here only once every n ticks, so that a state
        // waits while up to n ticks are run, which are then run again. (As
        // the main loop goes, a state is loaded before the ticks whose
        // inputs came behind it are run: one tick is run again, seldom more.)
        static int hold = -1;
        static int32_t holdUntil;

        if (hold < 0)
        {
            const char *const env = getenv("RR_RESYNC_HOLD");
            hold = env ? Batoi(env) : 0;
        }

        if (hold > 1)
        {
            if (movefifoplc < holdUntil && movefifoplc >= holdUntil - hold)
                return;
            holdUntil = movefifoplc + hold;
        }

        // The state stream first: it takes a key out of the pieces state
        // sync's message comes in, and tells state sync whether the host's
        // states come by themselves (then it asks for nothing).
        RrResyncPlayer game;
        NNB_StreamPlayerRun(&s_streamPlayer, &s_resyncPlayer, game, now, NNB_CatchUpKey);
        NNB_ResyncPlayerRun(&s_resyncPlayer, game, now);
        NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, now,
                             nnb_streampass_t::poll, &g_rrSync, &NNB_Zp().effects);

        // While this player holds a key of the stream, a difference from the
        // host is counted and nothing else: the next state takes it away.
        g_rrSync.streamMask = s_streamPlayer.key.have ? 1u << connecthead : 0;
    }
}

// ---------------------------------------------------------------------------
// Demos (matchdemo.cpp, glue/nnbdemo.h): the whole state of the match, the one
// state sync sends, and what it does not hold: where everybody was in the last
// ticks (lag compensation).
// ---------------------------------------------------------------------------
uint8_t *Net_DemoState(int32_t *size)
{
    char *save = NULL;
    int32_t saveLength = 0, length = 0;
    uint8_t *const state = Net_WriteMatchState(true, &length, &save, &saveLength);
    Xfree(save);

    if (!state)
        return NULL;

    int32_t const rewind = ud.multimode > 1 ? (int32_t)sizeof(s_rewind) : 0;
    uint8_t *const out = (uint8_t *)malloc((size_t)(4 + rewind + length));

    if (out)
    {
        NNB_StatePut32(out, (uint32_t)rewind);
        Bmemcpy(out + 4, &s_rewind, (size_t)rewind);
        Bmemcpy(out + 4 + rewind, state, (size_t)length);
        *size = 4 + rewind + length;
    }

    free(state);
    return out;
}

// The world becomes the state's. <newLevel>: it is not of the level this game
// is in; the state is then taken as a newcomer takes the match's. NULL, or why
// it could not.
const char *Net_DemoLoad(const uint8_t *data, int32_t size, bool newLevel)
{
    int32_t const rewind = size >= 4 ? (int32_t)NNB_StateGet32(data) : -1;

    if (rewind < 0 || rewind > size - 4 || (rewind && rewind != (int32_t)sizeof(s_rewind)))
        return "its states are of another version of NNBuild";

    const uint8_t *const container = data + 4 + rewind;
    size -= 4 + rewind;

    int32_t tick = 0;

    if (!newLevel)
    {
        if (const char *const why = Net_ResyncLoad(container, size, &tick, true))
            return why;
    }
    else
    {
        nnb_state_t opened;

        if (!NNB_StateOpenEx(&opened, container, size, NNB_GAME_RR, Net_StateFormat(), true))
            return opened.error;

        int32_t saveLength = 0, choiceLength = 0, moreLength = 0;
        const uint8_t *const save = NNB_StateFind(&opened, "SAVE", &saveLength);
        const uint8_t *const choices = NNB_StateFind(&opened, "PLYR", &choiceLength);
        const uint8_t *const more = NNB_StateFind(&opened, "MORE", &moreLength);

        if (!save || saveLength <= 0 || !choices || choiceLength != NNB_MAX_SLOTS*MAX_WEAPONS || moreLength < NET_STATE_MORE_SIZE)
        {
            NNB_StateFree(&opened);
            return "a state in it is missing a part";
        }

        tick = (int32_t)opened.tick;

        int const failed = G_LoadNetSnapshot((const char *)save, saveLength, false, true);

        if (!failed)
        {
            for (int i = 0; i < NNB_MAX_SLOTS; i++)
                Bmemcpy(g_player[i].wchoice, choices + i*MAX_WEAPONS, MAX_WEAPONS);
            Net_TakeMatchMore(more, moreLength);
        }

        NNB_StateFree(&opened);

        if (failed)
            return failed > 100 && failed < 200 ? "it is of another version of the program, or of other game data or scripts"
                                                : "the game could not load a state of it";
    }

    if (rewind)
        Bmemcpy(&s_rewind, data + 4, sizeof(s_rewind));

    movefifoplc = movefifosendplc = tick;

    for (int i = 0; i < NNB_MAX_SLOTS; i++)
        g_player[i].movefifoend = tick;

    NNB_ZpReset();
    pub = pus = NUMPAGES;
    return NULL;
}

// The check value of the world: the random numbers, what every player has and
// is, and what and where every object is. (The sounds' own values in it, t_data
// of the sprites that make the level's, are this computer's.)
uint32_t Net_DemoCheck(void)
{
    static std::vector<int32_t> v;
    v.clear();
    v.push_back(randomseed);
    v.push_back(g_globalRandom);
    v.push_back(ud.pause_on);

    for (int TRAVERSE_CONNECT(i))
    {
        DukePlayer_t const &p = *g_player[i].ps;
        int32_t const what[] = { i, p.pos.x, p.pos.y, p.pos.z, p.q16ang, p.q16horiz, p.q16horizoff, p.vel.x, p.vel.y, p.vel.z,
                                 p.cursectnum, p.i, p.curr_weapon, p.last_weapon, p.weapon_pos, p.kickback_pic, (int32_t)p.gotweapon,
                                 p.got_access, p.inven_icon, p.jumping_counter, p.on_ground, p.dead_flag, p.frag, p.fraggedself,
                                 p.jetpack_on, p.scuba_on, p.last_extra, p.newowner, p.holoduke_on, p.on_crane, p.team };
        v.insert(v.end(), what, what + ARRAY_SIZE(what));
        for (int w = 0; w < MAX_WEAPONS; w++)
            v.push_back(p.ammo_amount[w]);
        for (int n = 0; n < GET_MAX; n++)
            v.push_back(p.inv_amount[n]);
        for (int q = 0; q < NNB_MAX_SLOTS; q++)
            v.push_back(g_player[i].frags[q]);
    }

    for (int stat = 0; stat < MAXSTATUS; stat++)
        for (int i = headspritestat[stat]; i >= 0; i = nextspritestat[i])
        {
            auto const &s = sprite[i];
            int32_t const what[] = { i | (stat << 16), s.x, s.y, s.z, (uint16_t)s.ang | (s.sectnum << 16), (uint16_t)s.extra | (s.picnum << 16),
                                     (uint16_t)s.xvel | (s.zvel << 16), s.xrepeat | (s.yrepeat << 8) };
            v.insert(v.end(), what, what + ARRAY_SIZE(what));
        }

    for (int i = 0; i < numsectors; i++)
    {
        v.push_back(sector[i].floorz);
        v.push_back(sector[i].ceilingz);
    }

    return Bcrc32(v.data(), (int)(v.size() * 4), 0);
}

// A demo of a match with a host is watched by the rules of one: the game's
// logic asks whether there is a server (g_netServer). This one has no
// connection, and is there only while a tick is run.
void Net_DemoHost(bool on)
{
    static ENetHost *nobody;

    if (!nobody)
        nobody = (ENetHost *)Xcalloc(1, sizeof(ENetHost));

    g_netServer = on ? nobody : NULL;
}

#endif  // !defined NETCODE_DISABLE
