//-------------------------------------------------------------------------
/*
This file is part of NNBuild's Blood. Blood is free software; you can
redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation; either version 2 of the
License, or (at your option) any later version.
*/
//-------------------------------------------------------------------------

// What the script runtime (source/glue/nnbjs.h) gets from Blood: the match
// and its players for session(), chat for sendMessage() and the answers of
// player commands. Console commands (run()) go through Blood's own console;
// its "changelevel <episode> <level>" already starts the level for every
// player in a network game (netBroadcastNewGame, as the host's menu does).
//
// Nothing here changes the game world: chat is only shown.

#include "build.h"
#include "compat.h"
#include "common_game.h"
#include "blood.h"
#include "config.h"
#include "globals.h"
#include "levels.h"
#include "network.h"
#include "player.h"
#include "sound.h"
#include "view.h"
#include "nnbjs.h"

static int bl_isServer(void) { return gNetMode == NETWORK_SERVER; }

static int bl_gameStarted(void) { return gGameStarted; }
static int bl_skill(void) { return gGameOptions.nDifficulty + 1; }
static int bl_episode(void) { return gGameOptions.nEpisode + 1; }
static int bl_level(void) { return gGameOptions.nLevel + 1; }

static const char *bl_episodeName(void)
{
    if (gGameOptions.nEpisode < 0 || gGameOptions.nEpisode >= gEpisodeCount) return nullptr;
    return gEpisodeInfo[gGameOptions.nEpisode].title;
}

static const char *bl_levelName(void)
{
    if (gGameOptions.nEpisode < 0 || gGameOptions.nEpisode >= gEpisodeCount) return nullptr;
    EPISODEINFO const *pEpisode = &gEpisodeInfo[gGameOptions.nEpisode];
    if (gGameOptions.nLevel < 0 || gGameOptions.nLevel >= pEpisode->nLevels) return nullptr;
    return pEpisode->levelsInfo[gGameOptions.nLevel].Title;
}

static const char *bl_mapFile(void) { return gGameOptions.zLevelName[0] ? gGameOptions.zLevelName : nullptr; }

static int bl_localPlayer(void) { return myconnectindex; }
static int bl_hostPlayer(void) { return connecthead; }

static int bl_playerCount(void)
{
    int count = 0;
    for (int p = connecthead; p >= 0; p = connectpoint2[p]) ++count;
    return count;
}

static int bl_playerAt(int ordinal)
{
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (ordinal-- == 0) return p;
    return -1;
}

static const char *bl_playerName(int player)
{
    return (unsigned)player < kMaxPlayers ? gProfile[player].name : nullptr;
}

static void bl_showServerMessage(const char *text)
{
    char line[256];
    Bsnprintf(line, sizeof(line), "Server: %s", text);
    viewSetMessage(line, 8);   // 8: gold (it also writes the line to the log)
}

static void bl_sendChat(const char *text)
{
    if (!text || !text[0]) return;
    if (gNetMode == NETWORK_SERVER)
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            if (p != myconnectindex) netSendServerText(p, false, text);
        bl_showServerMessage(text);
        return;
    }
    // A player (or no match): an ordinary message in this player's name.
    netBroadcastMessage(myconnectindex, text, 0);
    char line[256];
    Bsnprintf(line, sizeof(line), "%s: %s", gProfile[myconnectindex].name, text);
    viewSetMessage(line);
}

static void bl_sendPrivate(int player, uint32_t, const char *text)
{
    if (!text || !text[0]) return;
    if (player == myconnectindex)
    {
        bl_showServerMessage(text);
        return;
    }
    if (gNetMode != NETWORK_SERVER || !netPlayerInGame(player)) return;
    LOG_F(INFO, "Server to %s: %s", gProfile[player].name, text);
    netSendServerText(player, false, text);
}

bool bloodScriptChatCommand(const char *pzText)
{
    if (!NNBJS_IsServerCommandText(pzText) || gNetMode == NETWORK_NONE)
        return false;
    if (gNetMode == NETWORK_SERVER)
        return NNBJS_QueueServerCommand(myconnectindex, pzText) != 0;
    netSendServerText(0, true, pzText);   // to the host only: the others do not see it
    return true;
}

void bloodScriptPacket(int nFrom, bool bCommand, const char *pzText)
{
    if (bCommand)
    {
        if (gNetMode == NETWORK_SERVER && nFrom != myconnectindex && netPlayerInGame(nFrom))
            NNBJS_QueueServerCommand(nFrom, pzText);
        return;
    }
    if (gNetMode != NETWORK_CLIENT || nFrom != connecthead)
        return;   // only the host speaks as the server
    bl_showServerMessage(pzText);
    if (gChatSnd)
        sndStartSample("DMRADIO", 128, -1);
    NNBJS_FireChat("chatMessage", connecthead, pzText);
}

static const nnbjs_services_t s_bloodServices = {
    "blood",
    bl_isServer,
    bl_sendChat,
    bl_sendPrivate,
    nullptr,            // the runtime counts the slots' comings and goings
    nullptr,            // console commands: the runtime's queue, NNBJS_DispatchCommands
    bl_gameStarted,
    bl_skill, bl_episode, bl_level,
    bl_episodeName, bl_levelName,
    bl_mapFile,
    nullptr,
    nullptr,
    bl_localPlayer, bl_hostPlayer,
    bl_playerCount,
    bl_playerAt,
    bl_playerName,
    nullptr,
};

void bloodScriptInit(void)
{
    NNBJS_SetGenericMode(1);
    NNBJS_SetServices(&s_bloodServices);
    NNBJS_Init();
}
