//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2023, 2023 - Jordon Moss (Aka. StrikerTheHedgefox)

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
#include "build.h"
#include "common.h"
#include "common_game.h"
#include "chatpipe.h"
#include "view.h"

#ifdef NETCODE_DISABLE // non-netcode build
void ChatPipe_Create(void)
{
    return;
}

void ChatPipe_SendMessage(const char* message)
{
    UNREFERENCED_PARAMETER(message);
}

void ChatPipe_Poll(void)
{
    return;
}
#else

// NukemNet's lobby chat (glue/nnbchatpipe.h, shared with Duke Nukem 3D). The
// pipe's name, "NotBlood", is the one NukemNet looks for.
#include "nnbchatpipe.h"

static void ChatPipe_Show(int kind, const char *user, const char *text)
{
    char line[kMaxMessageTextLength];
    if (kind == NNB_CHATPIPE_MESSAGE)
        snprintf(line, sizeof(line), "\r[LOBBY]\r \r%s\r: %s\n", user, text);
    else if (kind == NNB_CHATPIPE_JOIN)
        snprintf(line, sizeof(line), "\r[LOBBY]\r \r%s\r has joined the lobby.\n", user);
    else
        snprintf(line, sizeof(line), "\r[LOBBY]\r \r%s\r has left the lobby.\n", user);
    viewSetMessageColor(line, 0, MESSAGE_PRIORITY_NORMAL, gColorMsg ? 9 : 0, gColorMsg ? kFlagBluePal : 0);
}

void ChatPipe_Create(void) { NNB_ChatPipe_Create("NotBlood", ChatPipe_Show); }
void ChatPipe_SendMessage(const char* message) { NNB_ChatPipe_SendMessage(message); }
void ChatPipe_Poll(void) { NNB_ChatPipe_Poll(); }
#endif
