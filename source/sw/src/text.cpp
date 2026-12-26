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
#undef MAIN
#include "build.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "lists.h"
#include "game.h"
#include "common_game.h"
#include "pal.h"
#include "text.h"
#include "menus.h"

#include "network.h"
#include "nnbscore.h"   // NNBuild: scoreboard helpers
#include "osd.h"

#define PANEL_FONT_G 3636
#define PANEL_FONT_Y 3646
#define PANEL_FONT_R 3656

#define PANEL_SM_FONT_G 3601
#define PANEL_SM_FONT_Y 3613
#define PANEL_SM_FONT_R 3625

const char *KeyDoorMessage[MAX_KEYS] =
{
    "You need a RED key for this door.",
    "You need a BLUE key for this door.",
    "You need a GREEN key for this door.",
    "You need a YELLOW key for this door.",
    "You need a GOLD key for this door.",
    "You need a SILVER key for this door.",
    "You need a BRONZE key for this door.",
    "You need a RED key for this door."
};

void
DisplaySummaryString(PLAYERp pp, short xs, short ys, short color, short shade, const char *buffer)
{
    short size,x;
    const char *ptr;
    char ch;
    PANEL_SPRITEp nsp;
    short font_pic;
    static short font_base[] = {PANEL_SM_FONT_G, PANEL_SM_FONT_Y, PANEL_SM_FONT_R};

    for (ptr = buffer, x = xs; *ptr; ptr++, x += size)
    {
        ch = *ptr;
        if (ch == ' ')
        {
            size = 4;
            continue;
        }

        switch (ch)
        {
        case '\\':
            ch = '0' - 1; // one pic before 0
            break;
        case ':':
            ch = '9' + 1; // one pic after nine
            break;
        }

        ASSERT(color < 3);
        font_pic = font_base[color] + (ch - '0');
        nsp = pSpawnFullScreenSprite(pp, font_pic, PRI_FRONT_MAX, x, ys);
        nsp->shade = shade;
        size = tilesiz[font_pic].x + 1;
    }
}

PANEL_SPRITEp
pClearTextLineID(PLAYERp pp, short id, long y, short pri)
{
    PANEL_SPRITEp psp=NULL, next;

    TRAVERSE(&pp->PanelSpriteList, psp, next)
    {
        // early out
        if (psp->priority > pri)
            return NULL;

        if (psp->ID == id && psp->y == y && psp->priority == pri)
        {
            SetRedrawScreen(psp->PlayerP);
            //SET(psp->flags, PANF_INVISIBLE);
            pSetSuicide(psp);
        }
    }

    return NULL;
}

// only call this from menu code - it does a pKillSprite
PANEL_SPRITEp
pMenuClearTextLineID(PLAYERp pp, short id, long y, short pri)
{
    PANEL_SPRITEp psp=NULL, next;

    TRAVERSE(&pp->PanelSpriteList, psp, next)
    {
        // early out
        if (psp->priority > pri)
            return NULL;

        if (psp->ID == id && psp->y == y && psp->priority == pri)
        {
            SetRedrawScreen(psp->PlayerP);
            pKillSprite(psp);
            //pSetSuicide(psp);
        }
    }

    return NULL;
}


void
pClearTextLine(PLAYERp pp, long y)
{
    SetRedrawScreen(pp);
    pClearTextLineID(pp, ID_TEXT, y, PRI_FRONT_MAX);
}

void
StringTimer(PANEL_SPRITEp psp)
{
    if ((psp->kill_tics -= synctics) <= 0)
    {
        SetRedrawScreen(psp->PlayerP);
        //pSetSuicide(psp);  // did not work here
        pKillSprite(psp);
        return;
    }
}

template <typename Draw>
static void InfoGlyphs(int x, const char *string, Draw draw)
{
    for (; *string; ++string)
    {
        if (*string == asc_Space)
        {
            x += 4;
            continue;
        }
        int const tile = *string - '!' + STARTALPHANUM;
        if (tile < STARTALPHANUM || tile > ENDALPHANUM)
            break;
        draw(x, tile);
        x += tilesiz[tile].x;
    }
}

void
PutStringTimer(PLAYERp pp, short x, short y, const char *string, short seconds)
{
    pClearTextLineID(pp, ID_TEXT, y, PRI_FRONT_MAX);
    InfoGlyphs(x, string, [=](int offset, int tile) {
        PANEL_SPRITEp nsp = pSpawnFullViewSprite(pp, tile, PRI_FRONT_MAX, offset, y);
        nsp->PanelSpriteFunc = seconds == 999 ? nullptr : StringTimer;
        nsp->kill_tics = seconds == 999 ? 0 : seconds * 120;
        nsp->ID = ID_TEXT;
    });
}

void
KillString(PLAYERp pp, short y)
{
    pClearTextLineID(pp, ID_TEXT, y, PRI_FRONT_MAX);
}

PANEL_SPRITEp
pClearSpriteXY(PLAYERp pp, short x, short y)
{
    PANEL_SPRITEp psp=NULL, next;

    TRAVERSE(&pp->PanelSpriteList, psp, next)
    {
        if (psp->x == x && psp->y == y)
            pSetSuicide(psp);
    }

    return NULL;
}

PANEL_SPRITEp
pClearSpriteID(PLAYERp pp, short id)
{
    PANEL_SPRITEp psp=NULL, next;

    TRAVERSE(&pp->PanelSpriteList, psp, next)
    {
        if (psp->ID == id)
            pSetSuicide(psp);
    }

    return NULL;
}


void
DisplayPanelNumber(PLAYERp pp, short xs, short ys, int number)
{
    char buffer[32];
    char *ptr;
    short x, size;

    sprintf(buffer, "%03d", number);

    for (ptr = buffer, x = xs; *ptr; ptr++, x += size)
    {
        if (!isdigit(*ptr))
        {
            size = 0;
            continue;
        }

        pSpawnFullScreenSprite(pp, PANEL_FONT_G + (*ptr - '0'), PRI_FRONT_MAX, x, ys);

        size = tilesiz[PANEL_FONT_G + (*ptr - '0')].x + 1;
    }
}

void
DisplayMiniBarNumber(short xs, short ys, int number)
{
    char buffer[32];
    char *ptr;
    short x, size;
    short pic;

    sprintf(buffer, "%03d", number);

    for (ptr = buffer, x = xs; *ptr; ptr++, x += size)
    {
        if (!isdigit(*ptr))
        {
            size = 0;
            continue;
        }

        pic = PANEL_FONT_G + (*ptr - '0');

        rotatesprite((long)x << 16, (long)ys << 16, (1 << 16), 0,
                     pic, 0, 0,
                     ROTATE_SPRITE_SCREEN_CLIP | ROTATE_SPRITE_CORNER | RS_ALIGN_L,
                     0, 0, xdim - 1, ydim - 1);

        size = tilesiz[PANEL_FONT_G + (*ptr - '0')].x + 1;
    }
}

void
DisplayMiniBarSmString(PLAYERp UNUSED(pp), short xs, short ys, short pal, const char *buffer)
{
    short size=4,x;
    const char *ptr;
    short pic;

#define FRAG_FIRST_ASCII ('!') //exclamation point
#define FRAG_FIRST_TILE 2930 //exclamation point

    for (ptr = buffer, x = xs; *ptr; ptr++, x += size)
    {
        if (*ptr == ' ')
            continue;

        ASSERT(*ptr >= '!' && *ptr <= '}');

        pic = FRAG_FIRST_TILE + (*ptr - FRAG_FIRST_ASCII);

        rotatesprite((long)x << 16, (long)ys << 16, (1 << 16), 0,
                     pic, 0, pal,
                     ROTATE_SPRITE_SCREEN_CLIP | ROTATE_SPRITE_CORNER | RS_ALIGN_L,
                     0, 0, xdim - 1, ydim - 1);
    }
}

void
DisplaySmString(PLAYERp pp, short xs, short ys, short pal, const char *buffer)
{
    short size=4,x;
    const char *ptr;
    PANEL_SPRITEp nsp;
    // ID is base + (0-3)
    //short id = ID_TEXT + MOD4(pp->pnum);

#define FRAG_FIRST_ASCII ('!') //exclamation point
#define FRAG_FIRST_TILE 2930 //exclamation point

    for (ptr = buffer, x = xs; *ptr; ptr++, x += size)
    {
        if (*ptr == ' ')
            continue;

        ASSERT(*ptr >= '!' && *ptr <= '}');

        nsp = pSpawnFullScreenSprite(pp, FRAG_FIRST_TILE + (*ptr - FRAG_FIRST_ASCII), PRI_FRONT_MAX, x, ys);
        nsp->pal = pal;
        //nsp->ID = id;
    }
}

void
DisplayFragString(PLAYERp pp, short xs, short ys, const char *buffer)
{
    short size=4,x;
    const char *ptr;
    PANEL_SPRITEp nsp;
    // ID is base + (0-3)
    short id = ID_TEXT + MOD4(pp->pnum);

    PLAYERp my_pp = Player + myconnectindex;

#define FRAG_FIRST_ASCII ('!') //exclamation point
#define FRAG_FIRST_TILE 2930 //exclamation point

    //pClearTextLineID(my_pp, id, ys, PRI_FRONT_MAX);

    for (ptr = buffer, x = xs; *ptr; ptr++, x += size)
    {
        if (*ptr == ' ')
            continue;

        ASSERT(*ptr >= '!' && *ptr <= '}');

        nsp = pSpawnFullScreenSprite(my_pp, FRAG_FIRST_TILE + (*ptr - FRAG_FIRST_ASCII), PRI_FRONT_MAX, x, ys);
        nsp->ID = id;
        //nsp->pal = PALETTE_PLAYER0 + pp->TeamColor;
        //if (pp->SpriteP)
        nsp->pal = User[pp->SpriteP - sprite]->spal;
    }
}

// NNBuild: the player's place in the frag bar: among the players that play,
// left to right. A host that only watches (gNET.HostSpectates) has none, and
// the first player is the leftmost, not the second.
static short FragSlot(PLAYERp pp)
{
    short slot = 0;
    for (PLAYERp p = Player; p < pp; p++)
        if (!PlayerSpectates(p))
            slot++;
    return slot;
}

void
DisplayFragNumbers(PLAYERp pp)
{
    char buffer[32];
    short xs, ys;
    short frag_bar;
    short pnum;

    if (PlayerSpectates(pp))
        return;
    pnum = FragSlot(pp);

    static int xoffs[] =
    {
        69, 147, 225, 303
    };

    PLAYERp my_pp = Player + myconnectindex;

    // black tile to erase frag count
#define FRAG_ERASE_NAME 2375
#define FRAG_ERASE_NUMBER 2376
#define FRAG_YOFF 2

    //xs = FRAG_XOFF;
    ys = FRAG_YOFF;

    // frag bar 0 or 1
    frag_bar = ((pnum)/4);
    // move y down according to frag bar number
    ys = ys + (tilesiz[FRAG_BAR].y-2) * frag_bar;

    // move x over according to the number of players
    xs = xoffs[MOD4(pnum)];

    sprintf(buffer, "%03d", pp->Kills);

    // erase old kill count
    pSpawnFullScreenSprite(my_pp, FRAG_ERASE_NUMBER, PRI_MID+1, xs-1, ys);

    DisplayFragString(pp, xs, ys, buffer);
}

void
DisplayFragNames(PLAYERp pp)
{
    short xs, ys;
    short frag_bar;
    short pnum;

    if (PlayerSpectates(pp))
        return;
    pnum = FragSlot(pp);

    static int xoffs[] =
    {
        7, 85, 163, 241
    };

    PLAYERp my_pp = Player + myconnectindex;

    //xs = FRAG_XOFF;
    ys = FRAG_YOFF;

    // frag bar 0 or 1
    frag_bar = ((pnum)/4);
    // move y down according to frag bar number
    ys = ys + (tilesiz[FRAG_BAR].y-2) * frag_bar;

    // move x over according to the number of players
    xs = xoffs[MOD4(pnum)];

    // erase old kill count
    pSpawnFullScreenSprite(my_pp, FRAG_ERASE_NAME, PRI_MID+1, xs-1, ys);

    DisplayFragString(pp, xs, ys, pp->PlayerName);
}

short GlobInfoStringTime = TEXT_INFO_TIME;

// PanelSpriteList belongs to the saved game. A stream update replaces it
// with the host's list, which has no glyphs for this client's pickups.
// Keep local timed notices across updates, like the chat history.
static struct NetInfoLine
{
    char text[256];
    short x;
    uint32_t started, duration;
} netInfo[2];

void ClearNetInfoLines(void)
{
    for (auto &line : netInfo)
        line.duration = 0;
}

void DrawNetInfoLines(void)
{
    if (!CommEnabled)
        return;

    uint32_t const now = timerGetTicks();
    for (int i = 0; i < 2; ++i)
    {
        auto &line = netInfo[i];
        if (!line.duration)
            continue;
        if (now - line.started >= line.duration)
        {
            line.duration = 0;
            continue;
        }
        InfoGlyphs(line.x, line.text, [i](int x, int tile) {
            rotatesprite(x * 65536, TEXT_INFO_LINE(i) << 16, 65536, 0, tile, 0, 0,
                         ROTATE_SPRITE_CORNER | ROTATE_SPRITE_SCREEN_CLIP, 0, 0, xdim - 1, ydim - 1);
        });
        static bool const trace = getenv("NNB_QUOTELOG") != nullptr;
        if (trace)
            fprintf(stderr, "info: tick %u line %d age %u tint %d strength %d %s\n", (unsigned)movefifoplc, i,
                    (unsigned)(now - line.started), Player[myconnectindex].StartColor, Player[myconnectindex].FadeAmt, line.text);
    }
}

static void PutInfoLine(PLAYERp pp, const char *string, int i)
{
    if (pp != Player + myconnectindex || SW_NetResyncRerun())
        return;

    short w, h;
    MNU_MeasureString(string, &w, &h);
    auto &line = netInfo[i];
    if (!CommEnabled || GlobInfoStringTime == 999)
    {
        line.duration = 0;
        PutStringTimer(pp, TEXT_XCENTER(w), TEXT_INFO_LINE(i), string, GlobInfoStringTime);
        return;
    }
    pClearTextLineID(pp, ID_TEXT, TEXT_INFO_LINE(i), PRI_FRONT_MAX);
    Bstrncpyz(line.text, string, sizeof(line.text));
    line.x = TEXT_XCENTER(w);
    line.started = timerGetTicks();
    line.duration = GlobInfoStringTime * 1000u;
}

void PutStringInfo(PLAYERp pp, const char *string)
{
    if (pp != Player + myconnectindex || !gs.Messages || SW_NetResyncRerun())
        return;

    CON_ConMessage("%s", string);
    if (CommEnabled)
        OSD_RememberMessage(string);
    PutStringInfoLine(pp, string);
}

void PutStringInfoLine(PLAYERp pp, const char *string)
{
    PutInfoLine(pp, string, 0);
}

void PutStringInfoLine2(PLAYERp pp, const char *string)
{
    PutInfoLine(pp, string, 1);
}

void
pMenuClearTextLine(PLAYERp pp)
{
    if (pp == Player + myconnectindex)
        ClearNetInfoLines();
    pMenuClearTextLineID(pp, ID_TEXT, TEXT_INFO_LINE(0), PRI_FRONT_MAX);
    pMenuClearTextLineID(pp, ID_TEXT, TEXT_INFO_LINE(1), PRI_FRONT_MAX);
}

#define TEXT_PLAYER_INFO_TIME (3)
#define TEXT_PLAYER_INFO_Y (200 - 40)

void PutStringPlayerInfo(PLAYERp pp, const char *string)
{
    short x,y;
    short w,h;

    if (pp-Player != myconnectindex)
        return;

    if (!gs.Messages)
        return;

    MNU_MeasureString(string, &w, &h);

    x = TEXT_XCENTER(w);
    y = TEXT_PLAYER_INFO_Y;

    PutStringTimer(pp, x, y, string, GlobInfoStringTime);
}

// ---------------------------------------------------------------------------
// NNBuild: the player list held on Show_Scoreboard (Backslash by default), the
// Shadow Warrior form of Duke's G_ShowScores. It only reads the game: drawing
// it changes nothing that the players' computers keep in step.
// ---------------------------------------------------------------------------

// The small font of the frag bar, four pixels a letter. Unlike
// DisplayMiniBarSmString it leaves out letters the font does not have.
static void ScoreString(int x, int y, int pal, const char *s, int maxchars = 64)
{
    for (int n = 0; *s && n < maxchars; s++, n++, x += 4)
    {
        int c = Btoupper((unsigned char)*s);
        if (c <= ' ' || c > '}')
            continue;
        rotatesprite(x << 16, y << 16, 1 << 16, 0, FRAG_FIRST_TILE + (c - FRAG_FIRST_ASCII), 0, pal,
                     ROTATE_SPRITE_SCREEN_CLIP | ROTATE_SPRITE_CORNER, 0, 0, xdim - 1, ydim - 1);
    }
}

// The colour of a player's name: that of the player's sprite, as on the frag
// bar, or the colour the player chose if there is no sprite.
static int ScorePal(int pnum)
{
    PLAYERp pp = Player + pnum;
    if (pp->PlayerSprite >= 0 && pp->PlayerSprite < MAXSPRITES && User[pp->PlayerSprite])
        return User[pp->PlayerSprite]->spal;
    return PALETTE_PLAYER0 + pp->TeamColor;
}

static SWBOOL ScoreInMatch(int pnum)
{
    short i;
    TRAVERSE_CONNECT(i)
    {
        if (i == pnum)
            return TRUE;
    }
    return FALSE;
}

// The players a score table lists into rows[] (room for MAX_SW_PLAYERS_REG);
// returns how many. Players in the match, then players who have left (their
// name stays, so their last score shows), each part in slot order; *playing:
// how many are in the match (glue/nnbscore.h). Places nobody has taken, and a
// host without a window, which does not play, are left out. Used by the
// scoreboard during the match and by the table at its end (StatScreen).
int SW_ScoreRows(int *rows, int *playing)
{
    int const nslots = min<int>(numplayers, MAX_SW_PLAYERS_REG);
    SWBOOL const hideHost = SW_ScoreHostHeadless();
    int dummy;
    return NNB_ScoreOrder(
        nslots, [hideHost](int i) { return !(hideHost && i == connecthead) && (ScoreInMatch(i) || Player[i].PlayerName[0] != 0); },
        [](int i) { return ScoreInMatch(i) != FALSE; }, rows, playing ? playing : &dummy);
}

void SW_ShowScores(void)
{
    extern short LevelSecrets, TotalKillable;

    if (!CommEnabled || numplayers < 2)
        return;

    SWBOOL const coop = gNet.MultiGameType == MULTI_GAME_COOPERATIVE;
    int const nslots = min<int>(numplayers, MAX_SW_PLAYERS_REG);
    int rows[MAX_SW_PLAYERS_REG], playing;
    int const nrows = SW_ScoreRows(rows, &playing);
    int const leftGap = nrows > playing ? 12 : 0;

    int const x0 = 36;           // #
    int const xname = x0 + 10;   // 13 letters
    int const xa = x0 + 66;      // FRAGS / HEALTH
    int const xb = x0 + 94;      // DEATHS / ARMOR
    int const xc = x0 + 124;     // NEMESIS / SECRETS
    int const xping = x0 + 186;
    int y = 46;

    if (LevelInfo[Level].Description)
    {
        short w, h = 0;
        MNU_MeasureString(LevelInfo[Level].Description, &w, &h);
        MNU_DrawString(TEXT_XCENTER(w), y - 16, LevelInfo[Level].Description, 1, 16);
    }

    NNB_ScoreBackdrop(FRAG_FIRST_TILE, x0 - 6, y - 4, xping + 26, y + 10 + 8 * nrows + leftGap + (coop ? 10 : 2));

    ScoreString(x0, y, PAL_XLAT_BROWN, "#");
    ScoreString(xname, y, PAL_XLAT_BROWN, "NAME");
    ScoreString(xa, y, PAL_XLAT_BROWN, coop ? "HEALTH" : "FRAGS");
    ScoreString(xb, y, PAL_XLAT_BROWN, coop ? "ARMOR" : "DEATHS");
    ScoreString(xc, y, PAL_XLAT_BROWN, coop ? "SECRETS" : "NEMESIS");
    ScoreString(xping, y, PAL_XLAT_BROWN, "PING");
    y += 10;

    char buf[32];
    for (int r = 0; r < nrows; r++, y += 8)
    {
        int const i = rows[r];
        if (r == playing)
        {
            NNB_ScoreRule(x0 - 4, xping + 24, y);
            ScoreString(x0, y + 3, PAL_XLAT_BROWN, NNB_SCORE_LEFT_TITLE);
            y += leftGap;
        }
        PLAYERp pp = Player + i;
        SWBOOL const present = ScoreInMatch(i);

        Bsprintf(buf, "%d", r + 1);
        ScoreString(x0, y, 0, buf);
        ScoreString(xname, y, ScorePal(i), pp->PlayerName, 13);

        if (coop)
        {
            USERp u = (present && pp->PlayerSprite >= 0) ? User[pp->PlayerSprite] : NULL;
            if (u)
            {
                Bsprintf(buf, "%d", u->Health);
                ScoreString(xa, y, 0, buf);
                Bsprintf(buf, "%d", pp->Armor);
                ScoreString(xb, y, 0, buf);
            }
            else
            {
                ScoreString(xa, y, 0, "N/A");
                ScoreString(xb, y, 0, "N/A");
            }
            Bsprintf(buf, "%d/%d", pp->SecretsFound, LevelSecrets);
            ScoreString(xc, y, 0, buf);
        }
        else
        {
            // Deaths: how often anybody (this player too, and the level) has
            // killed this player, as on the end-of-level sheet.
            int deaths = 0, nemesis = -1, nemesisKills = 0;
            for (int k = 0; k < nslots; k++)
            {
                int const n = Player[k].KilledPlayer[i];
                deaths += n;
                if (k != i && n > nemesisKills)
                {
                    nemesisKills = n;
                    nemesis = k;
                }
            }

            Bsprintf(buf, "%d", pp->Kills);
            ScoreString(xa, y, 0, buf);
            Bsprintf(buf, "%d", deaths);
            ScoreString(xb, y, 0, buf);

            if (pp->KilledPlayer[i] > nemesisKills)
                ScoreString(xc, y, 0, "THEMSELF!");
            else if (nemesis >= 0)
                ScoreString(xc, y, ScorePal(nemesis), Player[nemesis].PlayerName, 13);
            else
                ScoreString(xc, y, 0, "NOBODY");
        }

        if (i == connecthead)
            ScoreString(xping, y, PAL_XLAT_BROWN, "HOST");
        else if (!present)
            ScoreString(xping, y, 0, "LEFT");
        else
        {
            int const ping = SW_ScorePing(i);
            if (ping < 0)
                ScoreString(xping, y, 0, "...");
            else
            {
                Bsprintf(buf, "%d", ping);
                ScoreString(xping, y, 0, buf);
            }
        }
    }

    if (coop)
    {
        // Shadow Warrior counts the enemies killed for the whole team, on the
        // first player.
        Bsprintf(buf, "KILLS %d/%d", Player[0].Kills, TotalKillable);
        ScoreString(x0, y + 2, PAL_XLAT_BROWN, buf);
    }
}
