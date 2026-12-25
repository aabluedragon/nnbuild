//-------------------------------------------------------------------------
/*
This file is part of NNBuild's Shadow Warrior.

Shadow Warrior is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
//-------------------------------------------------------------------------

// What the script runtime (source/glue/nnbjs.h) gets from Shadow Warrior:
// the match and its players for session(), chat for sendMessage() and the
// answers of player commands, and the console command "changelevel".
//
// Nothing here changes the game world. Chat travels in its own packets and
// is only shown. A level change is the game's own "new game" of the host
// (MNU_StartNetGame): the host tells every player and all of them start the
// level, as when the host starts a game from its menu.

#include "build.h"
#include "baselayer.h"
#include "osd.h"
#include "osdcontrols.h"
#include "control.h"
#include "function.h"
#include "mmulti.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "config.h"   // CommPlayerName
#include "network.h"
#include "menus.h"
#include "sounds.h"
#include "latejoin.h"
#include "nnbjs.h"
#include "nnbvideomode.h"
#include "scripting.h"

extern SWBOOL CommEnabled, NetBroadcastMode, InMenuLevel, ExitLevel;
extern short Level, Skill;
extern char UserMapName[80];

// ---- The match ---------------------------------------------------------------

static int sw_isServer(void)
{
    return CommEnabled && !NetBroadcastMode && myconnectindex == connecthead;
}

static int sw_gameStarted(void) { return !InMenuLevel && Level > 0; }
static int sw_skill(void) { return Skill + 1; }
static int sw_episode(void) { return 1; }
static int sw_level(void) { return Level; }

static const char *sw_levelName(void)
{
    if (Level < 0 || Level >= MAX_LEVELS_CROSSPLAY + 2) return nullptr;
    return LevelInfo[Level].Description;
}

static const char *sw_mapFile(void)
{
    if (UserMapName[0]) return UserMapName;
    if (Level < 0 || Level >= MAX_LEVELS_CROSSPLAY + 2) return nullptr;
    return LevelInfo[Level].LevelName;
}

static const char *sw_userMap(void) { return UserMapName[0] ? UserMapName : nullptr; }

static int sw_localPlayer(void) { return myconnectindex; }
static int sw_hostPlayer(void) { return CommEnabled ? connecthead : myconnectindex; }

static int sw_playerCount(void)
{
    if (!CommEnabled) return 1;
    int count = 0;
    for (int i = connecthead; i >= 0; i = connectpoint2[i]) ++count;
    return count;
}

static int sw_playerAt(int ordinal)
{
    if (!CommEnabled) return ordinal == 0 ? myconnectindex : -1;
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
        if (ordinal-- == 0) return i;
    return -1;
}

static const char *sw_playerName(int player)
{
    if ((unsigned)player >= MAX_SW_PLAYERS_REG) return nullptr;
    return Player[player].PlayerName;
}

// ---- Chat ----------------------------------------------------------------------

// The host's messages: shown as "Server: text" by the player it is sent to.
static void sw_sendServerMessage(int pnum, const char *text)
{
    // [type][text][0]
    uint8_t packet[1 + SW_SERVER_TEXT_MAX + 1];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_SERVER_MESSAGE);
    NNB_PutBytes(&w, text, (int)min<size_t>(strlen(text), SW_SERVER_TEXT_MAX));
    NNB_Put8(&w, 0);
    netsendpacket(pnum, packet, w.len);
}

static void sw_showServerMessage(const char *text)
{
    char line[256];
    Bsnprintf(line, sizeof(line), "Server: %s", text);
    adduserquote(line);
    LOG_F(INFO, "%s", line);
}

static void sw_sendChat(const char *text)
{
    if (!text || !text[0]) return;
    if (sw_isServer())
    {
        for (int i = connecthead; i >= 0; i = connectpoint2[i])
            if (i != myconnectindex) sw_sendServerMessage(i, text);
        sw_showServerMessage(text);
        return;
    }
    // Not the host (or no match): an ordinary message in this player's name.
    char line[256];
    Bsnprintf(line, sizeof(line), "%s: %s", Player[myconnectindex].PlayerName, text);
    if (CommEnabled)
        for (int i = connecthead; i >= 0; i = connectpoint2[i])
            if (i != myconnectindex) SW_SendMessage(i, line);
    adduserquote(line);
    LOG_F(INFO, "%s", line);
}

static void sw_sendPrivate(int player, uint32_t, const char *text)
{
    if (!text || !text[0]) return;
    if (player == myconnectindex)
    {
        sw_showServerMessage(text);
        return;
    }
    if (!sw_isServer() || (unsigned)player >= MAX_SW_PLAYERS_REG) return;
    LOG_F(INFO, "Server to %s: %s", Player[player].PlayerName, text);
    sw_sendServerMessage(player, text);
}

int SW_ScriptChatCommand(const char *text)
{
    if (!NNBJS_IsServerCommandText(text) || !CommEnabled || NetBroadcastMode)
        return 0;
    if (myconnectindex == connecthead)
        return NNBJS_QueueServerCommand(myconnectindex, text);

    // To the host only: the other players do not see it.
    // [type][text][0]
    uint8_t packet[1 + SW_SERVER_TEXT_MAX + 1];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_SERVER_COMMAND);
    NNB_PutBytes(&w, text, (int)min<size_t>(strlen(text), SW_SERVER_TEXT_MAX));
    NNB_Put8(&w, 0);
    netsendpacket(connecthead, packet, w.len);
    return 1;
}

void SW_ScriptPacket(int from, const uint8_t *packet, int length)
{
    if (length < 2 || length > SW_SERVER_TEXT_MAX + 2) return;
    nnb_reader_t r = NNB_Reader(packet, length);
    uint8_t const type = NNB_Get8(&r);
    int left;
    const uint8_t *const rest = NNB_GetRest(&r, &left);
    char text[SW_SERVER_TEXT_MAX + 1];
    int const n = min(left, SW_SERVER_TEXT_MAX);
    memcpy(text, rest, n);
    text[n] = 0;

    if (type == PACKET_TYPE_SERVER_COMMAND)
    {
        if (myconnectindex == connecthead && from != myconnectindex)
            NNBJS_QueueServerCommand(from, text);
    }
    else if (type == PACKET_TYPE_SERVER_MESSAGE)
    {
        if (from != connecthead) return;   // only the host speaks as the server
        PLAYERp tp = Player + myconnectindex;
        PlaySound(DIGI_PMESSAGE, &tp->posx, &tp->posy, &tp->posz, v3df_dontpan);
        sw_showServerMessage(text);
        NNBJS_FireChat("chatMessage", connecthead, text);
    }
}

// ---- changelevel -----------------------------------------------------------------

// changelevel <level>: Shadow Warrior numbers its levels 1 to 28 (1 to 4 in
// the shareware episode) with no episode. In a network game only the host may
// change the level, and it does so as when it starts a game from its menu:
// every player receives the "new game" and starts the level, with the rules
// the host plays by.
static int osdcmd_changelevel(osdcmdptr_t parm)
{
    if (parm->numparms != 1) return OSDCMD_SHOWHELP;

    char *end;
    long const level = strtol(parm->parms[0], &end, 10);
    if (*end) return OSDCMD_SHOWHELP;

    int const last = CommEnabled ? SLDR_NETLEVELMAX : MAX_LEVELS;
    if (level < 1 || level > last)
    {
        OSD_Printf("changelevel: no level %ld (1-%d)\n", level, last);
        return OSDCMD_OK;
    }

    if (CommEnabled)
    {
        if (myconnectindex != connecthead)
        {
            OSD_Printf("changelevel: only the host changes the level\n");
            return OSDCMD_OK;
        }
        LOG_F(INFO, "changelevel: the host starts level %ld (%s) for every player", level, LevelInfo[level].Description);
        SW_ClearNetworkUserMap();
        short const keep = gs.NetLevel;
        gs.NetLevel = (short)(level - 1);
        MNU_StartNetGame();
        gs.NetLevel = keep;
        return OSDCMD_OK;
    }

    // Alone: like the level warp cheat.
    UserMapName[0] = 0;
    Level = (short)level;
    ExitLevel = TRUE;
    return OSDCMD_OK;
}

// ---- Setting it up ------------------------------------------------------------------

static const nnbjs_services_t s_swServices = {
    "sw",
    sw_isServer,
    sw_sendChat,
    sw_sendPrivate,
    nullptr,            // the runtime counts the slots' comings and goings
    nullptr,            // console commands: the runtime's queue, NNBJS_DispatchCommands
    sw_gameStarted,
    sw_skill, sw_episode, sw_level,
    nullptr, sw_levelName,
    sw_mapFile,
    sw_userMap,
    nullptr,
    sw_localPlayer, sw_hostPlayer,
    sw_playerCount,
    sw_playerAt,
    sw_playerName,
    nullptr,
};

// name <new name>: this player's name, on every computer at once (as the "name"
// line of the message console, SW_SetPlayerName).
static int osdcmd_name(osdcmdptr_t parm)
{
    bool SW_SetPlayerName(const char *name);
    if (parm->numparms < 1)
    {
        OSD_Printf("\"name\" is \"%s\"\n", CommPlayerName);
        return OSDCMD_OK;
    }
    char name[64] = {};
    for (int i = 0; i < parm->numparms; i++)
    {
        if (i)
            Bstrncat(name, " ", sizeof(name) - Bstrlen(name) - 1);
        Bstrncat(name, parm->parms[i], sizeof(name) - Bstrlen(name) - 1);
    }
    if (SW_SetPlayerName(name))
        OSD_Printf("name %s\n", CommPlayerName);
    return OSDCMD_OK;
}

// "quit": leaves as the game's own console's quit does (a network game: the
// others see this player leave), as in every other game.
static int osdcmd_quit(osdcmdptr_t)
{
    CON_Quit();
    return OSDCMD_OK;
}

static int osdcmd_vidmode(osdcmdptr_t parm)
{
    // Startup settings and -cmd run before the first window exists.
    // Store the requested mode for Set_GameMode, avoiding a second GL init.
    extern SWBOOL GraphicsMode;
    if (!GraphicsMode)
    {
        nnb_videomode_t mode = {ud_setup.ScreenWidth, ud_setup.ScreenHeight, ud_setup.ScreenBPP, ud_setup.ScreenMode};
        if (!NNB_ParseVideoMode(parm, mode))
            return OSDCMD_SHOWHELP;
        ud_setup.ScreenWidth = mode.width;
        ud_setup.ScreenHeight = mode.height;
        ud_setup.ScreenBPP = mode.depth;
        ud_setup.ScreenMode = mode.fs;
        return OSDCMD_OK;
    }

    auto const result = NNB_VideoCommand(parm, upscalefactor);
    if (result == NNB_VIDEO_INVALID)
        return OSDCMD_SHOWHELP;
    if (result == NNB_VIDEO_FAILED)
    {
        LOG_F(ERROR, "vidmode: Reset failed!");
        return OSDCMD_OK;
    }
    if (result == NNB_VIDEO_RESTORED)
        OSD_Printf("vidmode: Mode change failed, restored previous mode.\n");
    NNB_StoreVideoMode(ud_setup);
    SetupAspectRatio();
    SetRedrawScreen(Player + myconnectindex);
    return OSDCMD_OK;
}

static int osdcmd_button(osdcmdptr_t parm)
{
    int const action = CONFIG_FunctionNameToNum(parm->name + sizeof("gamefunc_") - 1);
    if ((unsigned)action < CONTROL_NUM_FLAGS)
        CONTROL_ButtonFlags[action] = 1;
    return OSDCMD_OK;
}

// SW stores these switches in consecutive bytes. A CVAR_BOOL writes a
// full int, so go through the same setters as the audio menu.
static int osdcmd_audio(osdcmdptr_t parm)
{
    bool const music = !Bstrcasecmp(parm->name, "mus_enabled");
    if (parm->numparms)
    {
        if (parm->numparms != 1 || (Bstrcmp(parm->parms[0], "0") && Bstrcmp(parm->parms[0], "1")))
            return OSDCMD_SHOWHELP;
        auto const on = parm->parms[0][0] == '1';
        if (music)
            SW_SetMusicOn(on);
        else
            SW_SetSoundOn(on);
    }
    OSD_Printf("%s %d\n", parm->name, music ? gs.MusicOn : gs.FxOn);
    return OSDCMD_OK;
}

void SW_RegisterControls(void)
{
    // SW keeps its native key map in KeyDefinitions. Console binds override
    // individual inputs without erasing their original mapping on unbind.
    CONTROL_RegisterBindCommands();
    OSD_RegisterFunction("mus_enabled", "mus_enabled [0|1] controls music", osdcmd_audio);
    OSD_RegisterFunction("snd_enabled", "snd_enabled [0|1] controls sound effects", osdcmd_audio);
    OSD_RegisterFunction("vidmode", "vidmode <xdim> <ydim> <bpp> <fullscreen>: change the video mode", osdcmd_vidmode);
    for (int i = 0; i < NUMGAMEFUNCTIONS; ++i)
    {
        if (!gamefunctions[i] || !gamefunctions[i][0] || i == gamefunc_Show_Console)
            continue;
        char name[128];
        Bsnprintf(name, sizeof(name), "gamefunc_%s", gamefunctions[i]);
        OSD_RegisterFunction(Bstrtolower(Xstrdup(name)), Xstrdup(name), osdcmd_button);
    }
}

void SW_ScriptInit(void)
{
    OSD_RegisterFunction("changelevel", "changelevel <level>: goes to level 1-28 (1-4 in the shareware episode);"
                         " in a network game the host changes it for everybody", osdcmd_changelevel);
    OSD_RegisterFunction("name", "name <new name>: change your multiplayer nickname (the others see it at once)", osdcmd_name);
    OSD_RegisterFunction("quit", "quit: leaves the game (a network game: the match goes on without you)", osdcmd_quit);
    // (The engine sets the mode again through this command: r_pillarbox,
    // r_borderless, r_displayindex. game.cpp)
    OSD_RegisterFunction("restartvid", "restartvid: reinitializes the video mode", osdcmd_restartvid);
#ifdef USE_OPENGL
    baselayer_osdcmd_vidmode_func = osdcmd_vidmode;
#endif
    NNBJS_SetGenericMode(1);
    NNBJS_SetServices(&s_swServices);
    NNBJS_Init();
}
