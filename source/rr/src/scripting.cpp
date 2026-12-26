//-------------------------------------------------------------------------
/*
This file is part of NNBuild's Redneck Rampage. It is free software; you can
redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation; either version 2 of the
License, or (at your option) any later version.
*/
//-------------------------------------------------------------------------

// What the script runtime (source/glue/nnbjs.h) gets from Redneck Rampage:
// the match and its players for session(), chat for sendMessage() and the
// answers of player commands. Console commands (run()) go through the game's
// console; its "changelevel" starts the level for every player in a network
// game (Net_ServerChangeLevel, as at the end of a passed map vote).
//
// Nothing here changes the game world: chat is only shown.

#include "duke3d.h"
#include "game.h"
#include "net.h"
#include "osd.h"
#include "nnbjs.h"

static int rr_isServer(void) { return g_netServer != NULL; }

static int rr_gameStarted(void)
{
    return g_player[myconnectindex].ps && (g_player[myconnectindex].ps->gm & MODE_GAME) != 0;
}
static int rr_skill(void) { return ud.player_skill; }
static int rr_episode(void) { return ud.volume_number + 1; }
static int rr_level(void) { return ud.level_number + 1; }

static const char *rr_episodeName(void)
{
    return (unsigned)ud.volume_number < MAXVOLUMES ? g_volumeNames[ud.volume_number] : nullptr;
}

static map_t const *rr_map(void)
{
    int const index = ud.volume_number * MAXLEVELS + ud.level_number;
    return (unsigned)index < (MAXVOLUMES + 1) * MAXLEVELS ? &g_mapInfo[index] : nullptr;
}
static const char *rr_levelName(void) { map_t const *m = rr_map(); return m ? m->name : nullptr; }
static const char *rr_mapFile(void)
{
    if (boardfilename[0]) return boardfilename;
    map_t const *m = rr_map();
    return m ? m->filename : nullptr;
}
static const char *rr_userMap(void) { return boardfilename[0] ? boardfilename : nullptr; }

static int rr_localPlayer(void) { return myconnectindex; }
static int rr_hostPlayer(void) { return (g_netServer || g_netClient) ? 0 : myconnectindex; }

static int rr_playerCount(void)
{
    int count = 0;
    for (int TRAVERSE_CONNECT(p)) ++count;
    return count;
}

static int rr_playerAt(int ordinal)
{
    for (int TRAVERSE_CONNECT(p))
        if (ordinal-- == 0) return p;
    return -1;
}

static const char *rr_playerName(int player)
{
    return (unsigned)player < NNB_MAX_SLOTS ? g_player[player].user_name : nullptr;
}

static void rr_showServerMessage(const char *text)
{
    char line[170];
    Bsnprintf(line, sizeof(line), "Server: %s", text);
    G_AddUserQuote(line);   // (it also writes the line to the log)
}

static void rr_sendChat(const char *text)
{
    if (!text || !text[0]) return;
    if (g_netServer)
    {
        for (int TRAVERSE_CONNECT(p))
            if (p != myconnectindex) Net_SendServerText(p, 0, text);
        rr_showServerMessage(text);
        return;
    }
    // A player (or no match): an ordinary message in this player's name, as
    // Net_SendMessage sends it to everybody.
    char line[170];
    Bsnprintf(line, sizeof(line), "%s: ^00%s", g_player[myconnectindex].user_name, text);
    if (g_netClient && g_netClientPeer)
    {
        uint8_t packet[2 + sizeof(line) + 1];
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, PACKET_MESSAGE);
        NNB_Put8(&w, 255);
        NNB_PutBytes(&w, line, Bstrlen(line));
        NNB_Put8(&w, myconnectindex);
        enet_peer_send(g_netClientPeer, CHAN_CHAT, enet_packet_create(packet, w.len, 0));
    }
    G_AddUserQuote(line);
}

static void rr_sendPrivate(int player, uint32_t, const char *text)
{
    if (!text || !text[0]) return;
    if (player == myconnectindex)
    {
        rr_showServerMessage(text);
        return;
    }
    if (!g_netServer || (unsigned)player >= NNB_MAX_SLOTS) return;
    LOG_F(INFO, "Server to %s: %s", g_player[player].user_name, text);
    Net_SendServerText(player, 0, text);
}

int RR_ScriptChatCommand(const char *text)
{
    if (!NNBJS_IsServerCommandText(text))
        return 0;
    if (g_netServer)
        return NNBJS_QueueServerCommand(myconnectindex, text);
    if (!g_netClient)
        return 0;
    Net_SendServerText(0, 1, text);   // to the host only: the others do not see it
    return 1;
}

void RR_ScriptPacket(int32_t from, int32_t command, const char *text)
{
    if (command)
    {
        if (g_netServer && from != myconnectindex)
            NNBJS_QueueServerCommand(from, text);
        return;
    }
    if (!g_netClient)
        return;   // (a client hears only the host)
    rr_showServerMessage(text);
    S_PlaySound(EXITMENUSOUND);
    NNBJS_FireChat("chatMessage", 0, text);
}

static const nnbjs_services_t s_rrServices = {
    "rr",
    rr_isServer,
    rr_sendChat,
    rr_sendPrivate,
    nullptr,            // the runtime counts the slots' comings and goings
    nullptr,            // console commands: the runtime's queue, NNBJS_DispatchCommands
    rr_gameStarted,
    rr_skill, rr_episode, rr_level,
    rr_episodeName, rr_levelName,
    rr_mapFile,
    rr_userMap,
    nullptr,
    rr_localPlayer, rr_hostPlayer,
    rr_playerCount,
    rr_playerAt,
    rr_playerName,
    nullptr,
};

void RR_ScriptInit(void)
{
    NNBJS_SetGenericMode(1);
    NNBJS_SetServices(&s_rrServices);
    NNBJS_Init();
}
