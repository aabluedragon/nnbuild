//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 Nuke.YKT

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
#include "getopt.h"
#include "netargs.h"   // NNBuild: NNB_OnOff

int margc;
char const * const *margv;

const char *OptArgv[16];
int OptArgc;
const char *OptFull;
const char *SwitchChars = "-";   // NNBuild: modern args - dash only, no slash options

int GetOptions(SWITCH *switches)
{
    static const char *pChar = NULL;
    static int OptIndex = 1;
    if (!pChar)
    {
        if (OptIndex >= margc)
            return kOptEnd;
        pChar = margv[OptIndex++];
        if (!pChar)
            return kOptEnd;
    }
    OptFull = pChar;
    if (!strchr(SwitchChars, *pChar))
    {
        pChar = NULL;
        return kOptFull;
    }
    while (*pChar && strchr(SwitchChars, *pChar)) pChar++;   // NNBuild: accept --long too
    int i;
    int nID;
    for (i = 0; true; i++)
    {
        if (!switches[i].name)
            return kOptInvalid;
        int nLength = strlen(switches[i].name);
        if (!Bstrncasecmp(pChar, switches[i].name, nLength) && (pChar[nLength]=='=' || pChar[nLength]==0))
        {
            pChar += nLength;
            if (*pChar=='=')
            {
                pChar++;
            }
            else
            {
                pChar = NULL;
            }
            break;
        }
    }
    nID = switches[i].nID;
    OptArgc = 0;
    // NNBuild: an option that may be followed by on or off (kOptOnOff) and by
    // nothing: the next word is its value only when it is one of those (for
    // --zeroping, also its fields: glue/nnbzpfields.h).
    if (switches[i].nArgs == kOptOnOff)
    {
        bool const fields = !Bstrcasecmp(switches[i].name, "zeroping") || !Bstrcasecmp(switches[i].name, "zp");
        if (!pChar && OptIndex < margc && (NNB_OnOff(margv[OptIndex]) >= 0 || (fields && NNB_ZpFieldsParse(margv[OptIndex]) >= 0)))
            pChar = margv[OptIndex++];
        if (pChar)
            OptArgv[OptArgc++] = pChar;
        pChar = NULL;
        return nID;
    }
    while (OptArgc < switches[i].nArgs)
    {
        if (!pChar)
        {
            if (OptIndex >= margc)
                break;
            pChar = margv[OptIndex++];
            if (strchr(SwitchChars, *pChar) != 0)
                break;
        }
        OptArgv[OptArgc++] = pChar;
        pChar = NULL;
    }
    return nID;
}
