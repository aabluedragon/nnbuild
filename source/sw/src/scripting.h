//-------------------------------------------------------------------------
/*
This file is part of NNBuild's Shadow Warrior. GPL v2 or later; see scripting.cpp.
*/
//-------------------------------------------------------------------------
// Server scripts (--js) in Shadow Warrior: scripting.cpp.
#pragma once

#define SW_SERVER_TEXT_MAX 200   // longest text of PACKET_TYPE_SERVER_COMMAND/_MESSAGE

void SW_RegisterControls(void);
void SW_ScriptInit(void);    // register the game services and changelevel; start the runtime
// A chat line typed by this player: when it is a "!command" for the host's
// script, send it there (or queue it, on the host) and return 1; the line is
// then not sent to the other players.
int  SW_ScriptChatCommand(const char *text);
// PACKET_TYPE_SERVER_COMMAND and PACKET_TYPE_SERVER_MESSAGE.
void SW_ScriptPacket(int from, const uint8_t *packet, int length);
