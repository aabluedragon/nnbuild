//-------------------------------------------------------------------------
/*
Copyright (C) 1996, 2003 - 3D Realms Entertainment
Copyright (C) 2000, 2003 - Matt Saettler (EDuke Enhancements)
Copyright (C) 2004, 2007 - EDuke32 developers
Copyright (C) 2023, 2023 - Jordon Moss (Aka. StrikerTheHedgefox)

This file is part of EDuke32 / NetDuke32

EDuke32 is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/
//-------------------------------------------------------------------------

// NukemNet's lobby chat (glue/nnbchatpipe.h, shared with Blood). The pipe's
// name is APPNAME ("NNBuild"): NukemNet looks for it by that name.

#include "duke3d.h"
#include "chatpipe.h"
#include "nnbchatpipe.h"

// Colors for the text display
#define CPCOLOR_HEADER "^23"
#define CPCOLOR_USERNAME "^15"
#define CPCOLOR_TEXT "^12"
#define CPCOLOR_JOIN "^08"
#define CPCOLOR_LEAVE "^10"
#define CPTEXT_HEADER CPCOLOR_HEADER "[LOBBY] "

static void ChatPipe_Show(int kind, const char *user, const char *text)
{
    char line[MAXUSERQUOTELEN];
    if (kind == NNB_CHATPIPE_MESSAGE)
        snprintf(line, sizeof(line), CPTEXT_HEADER CPCOLOR_USERNAME "%s: " CPCOLOR_TEXT "%s", user, text);
    else if (kind == NNB_CHATPIPE_JOIN)
        snprintf(line, sizeof(line), CPTEXT_HEADER CPCOLOR_USERNAME "%s " CPCOLOR_JOIN "has joined the lobby.", user);
    else
        snprintf(line, sizeof(line), CPTEXT_HEADER CPCOLOR_USERNAME "%s " CPCOLOR_LEAVE "has left the lobby.", user);
    G_AddUserQuote(line);
}

void ChatPipe_Create(void) { NNB_ChatPipe_Create(APPNAME, ChatPipe_Show); }
void ChatPipe_SendMessage(const char* message) { NNB_ChatPipe_SendMessage(message); }
void ChatPipe_Poll(void) { NNB_ChatPipe_Poll(); }
