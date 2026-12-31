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

// JPLAYER.C
// Copyright (c) 1996 by Jim Norwood

#include "build.h"

#include "mytypes.h"
#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "tags.h"
#include "player.h"
#include "lists.h"
#include "warp.h"
#include "quake.h"

#include "common_game.h"
#include "osd.h"
#include "function.h"
#include "control.h"
#include "trigger.h"

#include "savedef.h"
#include "menus.h"
#include "network.h"
#include "pal.h"

#include "nnbbots.h"
#include "nnbhudtext.h"

// PLAYER QUOTES TO OTHER PLAYERS ////////////////////////////////////////////////////////////

#define STARTALPHANUM 4608  // New SW font for typing in stuff, It's in ASCII order.
#define ENDALPHANUM   4701
#define MINIFONT      2930  // Start of small font, it's blue for good palette swapping

#define NUMPAGES 1
#define NUMOFFIRSTTIMEACTIVE 100  // You can save up to 100 strings in the message history queue

char pus, pub;  // Global text vars
char fta_quotes[NUMOFFIRSTTIMEACTIVE][64];


int gametext(int x,int y,char *t,char s,short dabits)
{
    short ac,newx;
    char centre, *oldt;

    centre = (x == (320>>1));
    newx = 0;
    oldt = t;

    if (centre)
    {
        while (*t)
        {
            if (*t == 32) {newx+=5; t++; continue; }
            else ac = *t - '!' + STARTALPHANUM;

            if (ac < STARTALPHANUM || ac > ENDALPHANUM) break;

            if (*t >= '0' && *t <= '9')
                newx += 8;
            else newx += tilesiz[ac].x;
            t++;
        }

        t = oldt;
        x = (320>>1)-(newx>>1);
    }

    while (*t)
    {
        if (*t == 32) {x+=5; t++; continue; }
        else ac = *t - '!' + STARTALPHANUM;

        if (ac < STARTALPHANUM || ac > ENDALPHANUM)
            break;

        rotatesprite(x<<16,y<<16,65536L,0,ac,s,16,dabits,0,0,xdim-1,ydim-1);

        if (*t >= '0' && *t <= '9')
            x += 8;
        else x += tilesiz[ac].x;

        t++;
    }

    return x;
}

static int miniTextWidth(const char *text)
{
    int width = 0;
    for (; *text >= ' ' && *text <= '~'; ++text)
        width += *text == ' ' ? 4 : tilesiz[2930 + *text - '!'].x;
    return width;
}

int minigametext(int x,int y,const char *t,short dabits)
{
    short ac;
    if (x == (320>>1))
        x -= miniTextWidth(t) >> 1;

    while (*t)
    {
        if (*t == 32) {x+=4; t++; continue; }
        else ac = *t - '!' + 2930;

        if ((ac < 2930 || ac > 3023) && *t != asc_Space) break;

        if (*t > asc_Space && *t < 127)
        {
            rotatesprite(x<<16,y<<16,65536L,0,ac,-128,17,dabits,0,0,xdim-1,ydim-1);
            x += tilesiz[ac].x;
        }
        else
            x += 4;

        t++;
    }

    return x;
}

int minitext(int x,int y,char *t,char p,char sb)
{
    short ac;

    while (*t)
    {
        *t = toupper(*t);
        if (*t == 32) {x+=5; t++; continue; }
        else ac = *t - '!' + MINIFONT;

        rotatesprite(x<<16,y<<16,65536L,0,ac,0,p,sb,0,0,xdim-1,ydim-1);
        x += 4; // tilesiz[ac].x+1;

        t++;
    }
    return x;
}

int minitextshade(int x,int y,char *t,char s,char p,char sb)
{
    short ac;

    while (*t)
    {
        *t = toupper(*t);
        if (*t == 32) {x+=5; t++; continue; }
        else ac = *t - '!' + MINIFONT;

        rotatesprite(x<<16,y<<16,65536L,0,ac,s,p,sb,0,0,xdim-1,ydim-1);
        x += 4; // tilesiz[ac].x+1;

        t++;
    }
    return x;
}

int quotebot, quotebotgoal;
short user_quote_time[MAXUSERQUOTES];
static uint32_t quoteStarted[MAXUSERQUOTES];
char user_quote[MAXUSERQUOTES][256];

void adduserquote(const char *daquote)
{
    // A tick run again from the host's state (state sync, latejoin.cpp): what
    // it says was said the first time.
    if (SW_NetResyncRerun())
        return;

    // Testing aid: NNB_QUOTELOG=1 prints each message shown.
    static bool const quoteLog = getenv("NNB_QUOTELOG") != nullptr;
    if (quoteLog)
        fprintf(stderr, "quotelog: at %u ms tick %d: %s\n", (unsigned)timerGetTicks(), (int)movefifoplc, daquote);

    SetRedrawScreen(Player+myconnectindex);

    // The mini font draws one row at a time. Split only the HUD copy so
    // the console and the network still see a single message.
    char text[sizeof(user_quote[0])];
    Bstrncpyz(text, daquote, sizeof(text));
    if (CommEnabled)
        OSD_RememberMessage(text);
    if (g_forceHeadless)
        OSD_Printf("%s\n", text);
    uint32_t const now = timerGetTicks();
    const char *next = text;
    do
    {
        for (int i=MAXUSERQUOTES-1; i>0; i--)
        {
            memcpy(user_quote[i],user_quote[i-1], sizeof(user_quote[i]));
            quoteStarted[i] = quoteStarted[i-1];
            user_quote_time[i] = user_quote_time[i-1];
        }
        next = NNB_HudLine(user_quote[0], next, 304, miniTextWidth);
        quoteStarted[0] = now;
        user_quote_time[0] = 180;
    } while (*next);
}

void operatefta(void)
{
    int i, j, k;
    uint32_t const now = timerGetTicks();

    j=MESSAGE_LINE; // Base line position on screen
    quotebot = min(quotebot,j);
    quotebotgoal = min(quotebotgoal,j);
    if (MessageInputMode)
        j -= 6; // Bump all lines up one to make room for new line
    quotebotgoal = j;
    j = quotebot;

    for (i=0; i<MAXUSERQUOTES; i++)
    {
        uint32_t const age = now - quoteStarted[i];
        if (user_quote_time[i] && age >= 4500)
        {
            user_quote_time[i] = 0;
            user_quote[i][0] = 0;
            SetRedrawScreen(Player + myconnectindex);
        }
        k = user_quote_time[i] ? (4500 - int(age) + 24) / 25 : 0;
        if (k <= 0)
            continue;  // simultaneous pickups expire together, including the older rows

        if (gs.BorderNum <= BORDER_BAR+1)
        {
            // dont fade out
            if (k > 4)
                minigametext(320>>1,j,user_quote[i],2+8);
            else if (k > 2)
                minigametext(320>>1,j,user_quote[i],2+8+1);
            else
                minigametext(320>>1,j,user_quote[i],2+8+1+32);
        }
        else
        {
            // dont fade out
            minigametext(320>>1,j,user_quote[i],2+8);
        }

        j -= 6;
    }
}

//////////// Console Message Queue ////////////////////////////////////
int conbot, conbotgoal;
char con_quote[MAXCONQUOTES][256];

void addconquote(char *daquote)
{
    int i;

    // (Not from a tick that is run again, or run ahead: said the first time,
    // or when the match gets there.)
    if (SW_NetResyncRerun())
        return;

    for (i=MAXCONQUOTES-1; i>0; i--)
    {
        strcpy(con_quote[i],con_quote[i-1]);
    }
    strcpy(con_quote[0],daquote);
}

#define CON_ROT_FLAGS (ROTATE_SPRITE_CORNER|ROTATE_SPRITE_SCREEN_CLIP|ROTATE_SPRITE_NON_MASK)
void operateconfta(void)
{
    int i, j;

    if (!ConPanel) return; // If panel isn't up, don't draw anything

    // Draw the background console pic
    rotatesprite((0)<<16,(0)<<16,65536L,0,5119,0,0,CON_ROT_FLAGS,0,0,xdim-1,ydim-1);

    j=99; // Base line position on screen
    conbot = min(conbot,j);
    conbotgoal = min(conbotgoal,j);
    if (ConInputMode) j -= 6; // Bump all lines up one to make room for new line
    conbotgoal = j; j = conbot;

    for (i=0; i<MAXCONQUOTES; i++)
    {
        MNU_DrawSmallString(27, j, con_quote[i], 0, 17); // 17 = white
        j -= 6;
    }
}

namespace ai = nnbots;

// A remote-only vator won't open by pressing use on the door. Until
// it moves, route to an accessible, matching switch (possibly underwater).
static bool SW_ClosedRemote(spritetype const &sp)
{
    if (sp.statnum != STAT_VATOR || SP_TAG1(&sp) != SECT_VATOR || !SP_TAG3(&sp) || SP_TAG2(&sp) <= 0 ||
        (unsigned)sp.sectnum >= (unsigned)numsectors) return false;
    auto const &room = sector[sp.sectnum];
    return room.floorz - room.ceilingz < PLAYER_HEIGHT;
}

// A shootable switch can be an invisible hit surface over a visible
// object. Only target one linked to a closed, remote-operated door. Some
// maps relay the switch through a vator's completion event.
static bool SW_ShootOpensDoor(int match)
{
    auto const closed = [](int tag)
    {
        if (tag <= 0) return false;
        for (int i = headspritestat[STAT_ROTATOR]; i >= 0; i = nextspritestat[i])
        {
            auto const &s = sprite[i];
            if (SP_TAG2(&s) != tag || SP_TAG3(&s) != 1 || !User[i] || !User[i]->rotator) continue;
            if (TEST_BOOL4(&s) && gNet.MultiGameType == MULTI_GAME_COMMBAT) continue;
            if (!User[i]->rotator->pos && !(User[i]->Flags & SPR_ACTIVE)) return true;
        }
        return false;
    };
    if (closed(match)) return true;
    for (int i = headspritestat[STAT_VATOR]; i >= 0; i = nextspritestat[i])
    {
        auto const &s = sprite[i];
        if (SP_TAG2(&s) != match || !User[i] || (User[i]->Flags & SPR_ACTIVE)) continue;
        // A relay can finish by closing its own (inaccessible) sector as
        // the actual door starts to swing open. Shooting the switch again
        // at this point sends the party back to the entrance.
        if (SP_TAG6(&s) ? closed(SP_TAG6(&s)) : SW_ClosedRemote(s)) return true;
    }
    return false;
}

static int SW_RemoteKey(int trigger)
{
    auto const sp = &sprite[trigger];
    if (SP_TAG5(sp) != TRIGGER_TYPE_REMOTE_SO || (unsigned)SP_TAG7(sp) >= MAX_SECTOR_OBJECTS ||
        (unsigned)sp->sectnum >= (unsigned)numsectors || !(sector[sp->sectnum].extra & SECTFX_TRIGGER)) return -1;
    auto const &so = SectorObject[SP_TAG7(sp)];
    if (!so.num_sectors || so.track != SO_TANK || !(so.flags & SOBJ_RECT_CLIP) ||
        (so.max_damage != -9999 && so.max_damage <= 0)) return -1;
    for (int j = 0; j < MAX_SO_SPRITE && so.sp_num[j] >= 0; ++j)
    {
        int const n = so.sp_num[j];
        if ((unsigned)n >= MAXSPRITES || sprite[n].statnum != STAT_ITEM || (sprite[n].cstat & 32768)) continue;
        if (SW_KeyIndex(User[n] && User[n]->ID ? User[n]->ID : sprite[n].picnum) >= 0) return n;
    }
    return -1;
}

static ai::Interest SW_BotInterest(int n)
{
    auto const &s = sprite[n];
    if (s.lotag == TAG_SPRITE_HIT_MATCH && s.hitag > 0 && SP_TAG7(&sprite[n]) == 3 &&
        (s.cstat & CSTAT_SPRITE_BLOCK_HITSCAN) && SW_ShootOpensDoor(s.hitag)) return ai::ShootSwitch;
    if (s.statnum == STAT_MISSILE || s.statnum == STAT_MISSILE_SKIP4)
    {
        // weapon.cpp spawns all grenade rotations with ID GRENADE_R0.
        return User[n] && User[n]->ID == 2110 ? ai::Blast : ai::Projectile;
    }
    // WarpSectorInfo checks these tags before transporting a player.
    // These invisible markers can be the only way between two parts
    // of a map. Check them before excluding invisible actors.
    if (s.statnum == STAT_WARP && s.hitag == WARP_TELEPORTER && SP_TAG10(&sprite[n]) != 1 &&
        (unsigned)s.sectnum < (unsigned)numsectors && (sector[s.sectnum].extra & SECTFX_WARP_SECTOR))
        return ai::Warp;
    if (s.cstat & 32768 || !s.xrepeat || !s.yrepeat) return ai::Ignore;
    if (s.hitag > 0 && (s.lotag == TAG_SPRITE_SWITCH_VATOR || s.lotag == TAG_SWITCH_EVERYTHING))
    {
        for (int i = headspritestat[STAT_VATOR]; i >= 0; i = nextspritestat[i])
            if (SP_TAG2(&sprite[i]) == s.hitag && SW_ClosedRemote(sprite[i])) return ai::Switch;
    }
    auto u = User[n];
    if (s.statnum == STAT_ENEMY || s.statnum == STAT_ENEMY_SKIP4)
    {
        if (!u || u->Health <= 0 || u->PlayerP || !TEST(s.extra, SPRX_PLAYER_OR_ENEMY)) return ai::Ignore;
        // The hostile white rabbit can attack even though it doesn't
        // count towards the level total.
        return SW_CountsAsKill(u->ID) || (u->ID == BUNNY_RUN_R0 && u->spal == PALETTE_PLAYER1)
            ? ai::Enemy : ai::Ignore;
    }
    if (s.statnum != STAT_ITEM) return ai::Ignore;
    int const id = u && u->ID ? u->ID : s.picnum;
    if (SW_KeyIndex(id) >= 0)
    {
        // A key on a remote car needs a delivery, not a route to its
        // original position. Other moving platforms still allow walking.
        if (u && TEST(u->Flags, SPR_SO_ATTACHED) && gNet.MultiGameType == MULTI_GAME_COOPERATIVE)
            for (int t = headspritestat[STAT_TRIGGER]; t >= 0; t = nextspritestat[t])
                if (SW_RemoteKey(t) == n) return ai::Ignore;
        return ai::Key;
    }
    switch (id)
    {
        case ICON_STAR: case ICON_UZI: case ICON_UZIFLOOR: case ICON_HEART:
        case ICON_GUARD_HEAD: case ICON_SHOTGUN: case ICON_MICRO_GUN:
        case ICON_GRENADE_LAUNCHER: case ICON_RAIL_GUN: return ai::Weapon;
        case ICON_LG_UZI_AMMO: case ICON_HEART_LG_AMMO: case ICON_FIREBALL_LG_AMMO:
        case ICON_ROCKET: case ICON_LG_ROCKET: case ICON_LG_SHOTSHELL: case ICON_MICRO_BATTERY:
        case ICON_LG_GRENADE: case ICON_RAIL_AMMO: return ai::Ammo;
        case 1802: case ICON_MEDKIT: case ICON_BOOSTER: return ai::Health;
        case ICON_ARMOR: return ai::Armor;
        case ICON_FLASHBOMB: case ICON_CHEMBOMB: case ICON_CLOAK: return ai::Powerup;
        default: return ai::Ignore;
    }
}

// A locked door is opened with its separate lock sprite, not by using
// the door. A narrow threshold may be a sector of its own.
static int SW_BotLock(int slot, int s, int gate)
{
    int const next = wall[gate].nextsector;
    if (next < 0) return -1;
    auto linked = [](int room, int tag, bool lock)
    {
        if (room < 0) return false;
        if (lock) return SectUser[room] && SectUser[room]->stag == SECT_LOCK_DOOR &&
                         SectUser[room]->number == tag;
        if (sector[room].floorz - sector[room].ceilingz >= PLAYER_HEIGHT) return false;
        for (int n = headspritesect[room]; n >= 0; n = nextspritesect[n])
            if (sprite[n].statnum == STAT_VATOR && SP_TAG2(&sprite[n]) == tag)
                return true;
        return false;
    };
    for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
    {
        auto const &sp = sprite[n];
        bool const lock = sp.lotag == SWITCH_LOCKED;
        if (sp.cstat & 32768 || sp.hitag <= 0) continue;
        if (lock)
        {
            if ((unsigned)(sp.hitag-1) >= ARRAY_SIZE(Player[slot].HasKey) || !Player[slot].HasKey[sp.hitag-1])
                continue;
        }
        else if (sp.lotag != TAG_SPRITE_SWITCH_VATOR && sp.lotag != TAG_SWITCH_EVERYTHING) continue;
        if (linked(next, sp.hitag, lock)) return n;
        for (int i = sector[next].wallptr, end = i+sector[next].wallnum; i < end; ++i)
            if (linked(wall[i].nextsector, sp.hitag, lock)) return n;
        // A rotating double door can have its two leaves entirely on
        // this side of the portal. Use the lock beside the intended
        // opening even if the room on the other side has no lock tag.
        if (lock)
        {
            auto const &a = wall[gate], &b = wall[a.point2];
            if (klabs(sp.x-(a.x+b.x)/2) + klabs(sp.y-(a.y+b.y)/2) > 2400) continue;
            for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end; ++i)
                if (linked(wall[i].nextsector, sp.hitag, true)) return n;
        }
    }
    return -1;
}

// A remote-operated vehicle can carry an access key. Its moving sector
// has no stable approach on foot. Look for an open corner of the track
// where both sides lead to the same walkable room. Approach it along
// the last straight so the vehicle's hull clears the side of the opening.
struct SW_Dock
{
    ai::Point at;
    int approachX = 0, approachY = 0;
};

static SW_Dock SW_KeyDock(SECTOR_OBJECT const &so)
{
    int const s = so.op_main_sector;
    if ((unsigned)s >= (unsigned)numsectors) return {};
    for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end; ++i)
    {
        auto const &a = wall[i], &b = wall[a.point2], &c = wall[b.point2];
        int const room = a.nextsector;
        if ((unsigned)room >= (unsigned)numsectors || room != b.nextsector ||
            ((a.cstat | b.cstat) & CSTAT_WALL_BLOCK) ||
            sector[room].floorz-sector[room].ceilingz < PLAYER_HEIGHT) continue;
        int const dx = b.x-a.x, dy = b.y-a.y, ex = c.x-b.x, ey = c.y-b.y;
        if ((dx && dy) || (ex && ey) || (int64_t)dx*ey <= (int64_t)dy*ex ||
            klabs(dx)+klabs(dy) < 768 || klabs(ex)+klabs(ey) < 768) continue;
        int const x = (a.x+c.x)/2, y = (a.y+c.y)/2;
        if (klabs(getflorzofslope(room, b.x, b.y)-sector[s].floorz) > PLAYER_JUMP_STEP_HEIGHT) continue;
        return {{x, y, sector[s].floorz-PLAYER_HEIGHT, s}, 2*ex, 2*ey};
    }
    return {};
}

static bool SW_Docked(SECTOR_OBJECT const &so, SW_Dock const &dock)
{
    return dock.at.sector >= 0 && klabs(dock.at.x-so.xmid) <= 144 && klabs(dock.at.y-so.ymid) <= 144;
}

static ai::Point SW_KeyDelivery(ai::World const &w, int slot)
{
    auto const &p = Player[slot];
    for (int n = headspritestat[STAT_TRIGGER]; n >= 0; n = nextspritestat[n])
    {
        int const key = SW_RemoteKey(n);
        if (key < 0 || (w.players[slot].keys & w.card(key))) continue;
        auto const &sp = sprite[n];
        auto const &so = SectorObject[SP_TAG7(&sprite[n])];
        if (so.controller && so.controller != p.SpriteP) continue;
        // DoPlayerBeginRemoteOperate discovers the main sector only
        // when a player uses the monitor. Never move it to query the map.
        if (so.op_main_sector >= 0)
        {
            auto const dock = SW_KeyDock(so);
            if (dock.at.sector < 0) continue;
            if (SW_Docked(so, dock)) return dock.at;
        }
        // Let the squad leader drive. Leave the monitor free when a
        // human is using it or standing nearby.
        for (int i = 0; i < NNB_MAX_SLOTS; ++i)
        {
            auto const &ally = w.players[i];
            if (ally.health <= 0 || ally.sprite < 0 || i == slot) continue;
            if (!ally.human && i < slot) return {};
            if (ally.human && Distance(sprite[ally.sprite].x, sprite[ally.sprite].y, sp.x, sp.y) < 1600) return {};
        }
        return {sp.x, sp.y, sector[sp.sectnum].floorz-PLAYER_HEIGHT, sp.sectnum};
    }
    return {};
}

SPRITEp FindNearSprite(SPRITEp sp, short stat);

static void SW_BotControls(ai::World const &w, int slot, int ticksHere, ai::Command &c)
{
    auto const &p = Player[slot];
    // SW only gets its full jump height by holding the button through
    // the initial ascent. A single tap leaves high ledges out of reach.
    if (TEST(p.Flags, PF_JUMPING) && p.JumpDuration > 0) c.jump = true;
    if (!p.sop_remote && ((unsigned)p.cursectnum >= (unsigned)numsectors ||
        !(sector[p.cursectnum].extra & SECTFX_TRIGGER))) return;
    c.use = false;
    // Give up a blocked vehicle after eight seconds. Releasing Use
    // between the two presses is part of the ordinary player controls.
    auto const pp = &p;
    bool const take = w.objective.sector == p.cursectnum && ticksHere < 8*w.hz;
    if (!p.sop_remote)
    {
        if (!take || c.fire || c.target >= 0) return;
        auto const nearSp = FindNearSprite(p.SpriteP, STAT_TRIGGER);
        if (!nearSp || nearSp->x != w.objective.x || nearSp->y != w.objective.y) return;
        c = {};
        c.use = FLAG_KEY_PRESSED(pp, SK_OPERATE);
        return;
    }
    c = {};
    auto const &so = *p.sop_remote;
    auto const dock = SW_KeyDock(so);
    if (!take || dock.at.sector < 0 || SW_Docked(so, dock))
    {
        c.use = FLAG_KEY_PRESSED(pp, SK_OPERATE);
        return;
    }
    int dx = dock.at.x-so.xmid, dy = dock.at.y-so.ymid;
    // Clear the last bend first. Once lined up, drive straight in.
    if (dock.approachY && klabs(dx) > 128) dy += dock.approachY;
    if (dock.approachX && klabs(dy) > 128) dx += dock.approachX;
    bool const alongY = dock.approachY ? klabs(dy) > 116 : klabs(dx) <= 116;
    int const dir = alongY ? (dy > 0 ? 512 : 1536) : (dx > 0 ? 0 : 1024);
    int const relative = dir-w.players[slot].angle;
    c.forward = sintable[(relative+512)&2047]/16;
    c.right = sintable[relative&2047]/16;
}

void computergetinput(int slot, SW_PACKET *syn)
{
    *syn = {};
    ai::World w = {};
    extern int MovesPerPacket;
    w.hz = 120/synctics/MovesPerPacket;
    w.height = PLAYER_HEIGHT;
    // Allow a little margin below the full held jump (about 63 units).
    w.jumpHeight = PLAYER_JUMP_STEP_HEIGHT + Z(59);
    w.adapt = SW_BotControls;
    w.rules = gNet.MultiGameType == MULTI_GAME_COOPERATIVE ? ai::Cooperative :
              gNet.TeamPlay ? ai::TeamDeathmatch : ai::Deathmatch;
    w.interest = SW_BotInterest;
    w.card = [](int n) {
        int const key = SW_KeyIndex(User[n] && User[n]->ID ? User[n]->ID : sprite[n].picnum);
        return key >= 0 ? 1 << key : 0;
    };
    w.requiredKeys = [](int s) {
        if (!SectUser[s] || SectUser[s]->stag != SECT_LOCK_DOOR) return 0;
        int const key = SectUser[s]->number-1;
        return (unsigned)key < NUM_KEYS ? 1 << key : 0;
    };
    w.lock = SW_BotLock;
    w.door = [](int s) {
        if (sector[s].lotag != TAG_ROTATOR && sector[s].lotag != TAG_SLIDOR) return ai::NoDoor;
        for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
        {
            auto const &sp = sprite[n];
            if (sp.statnum != STAT_ROTATOR && sp.statnum != STAT_SLIDOR) continue;
            if (SP_TAG3(&sp) == 1 || (User[n] && ((User[n]->Flags & SPR_ACTIVE) ||
                (User[n]->rotator && User[n]->rotator->pos)))) return ai::DoorPanel;
        }
        return ai::ManualDoor;
    };
    w.lift = [](int s) {
        if (sector[s].lotag != TAG_VATOR ||
            (SectUser[s] && SectUser[s]->stag == SECT_LOCK_DOOR && SectUser[s]->number)) return ai::NoLift;
        for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
        {
            auto const &sp = sprite[n];
            if (sp.statnum != STAT_VATOR || SP_TAG1(&sp) != SECT_VATOR || !User[n] ||
                (sp.cstat & CSTAT_SPRITE_YFLIP) || User[n]->sz == sp.z ||
                (TEST_BOOL4(&sp) && gNet.MultiGameType == MULTI_GAME_COMMBAT)) continue;
            // DoVatorOperate only accepts type 0. Type 2 cycles
            // automatically. Other types require a remote trigger.
            if (User[n]->sz - sector[s].ceilingz < PLAYER_HEIGHT || sp.z - sector[s].ceilingz < PLAYER_HEIGHT) continue;
            if (SP_TAG3(&sp) == 0) return ai::ManualLift;
            if (SP_TAG3(&sp) == 2) return ai::AutomaticLift;
        }
        return ai::NoLift;
    };
    w.underwater = [](int s) { return !!SectorIsUnderwaterArea(s); };
    w.danger = [](int s) {
        if (sector[s].lotag == TAG_LEVEL_EXIT_SWITCH || (SectUser[s] && SectUser[s]->damage > 0)) return true;
        if (sector[s].lotag == TAG_VATOR)
            for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
                if (SW_ClosedRemote(sprite[n])) return true;
        return false;
    };
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        auto const &p = Player[i];
        if (!p.SpriteP || (unsigned)p.PlayerSprite >= MAXSPRITES || !User[p.PlayerSprite] ||
            (i == connecthead && SW_ScoreHostHeadless())) continue;
        auto u = User[p.PlayerSprite];
        auto &a = w.players[i];
        a.sprite = p.PlayerSprite;
        a.angle = fix16_to_int(p.q16ang);
        a.eyeZ = p.posz;
        a.team = p.TeamColor;
        a.health = TEST(p.Flags, PF_DEAD) ? 0 : u->Health;
        a.human = !ai::controls(i);
        a.firing = TEST_SYNC_KEY(&p, SK_SHOOT) != 0;
        a.cloaked = p.InventoryActive[INVENTORY_CLOAK] && !Player[slot].NightVision;
        if (i != slot) continue;
        for (int k = 0; k < NUM_KEYS; ++k)
            if (p.HasKey[k]) a.keys |= 1 << k;
        a.armor = p.Armor;
        a.healing = p.InventoryAmount[INVENTORY_MEDKIT] > 0;
        if (p.InventoryAmount[INVENTORY_CLOAK] && !p.InventoryActive[INVENTORY_CLOAK])
            a.combatItem = INVENTORY_CLOAK;
        a.swimming = !!TEST(p.Flags, PF_DIVING | PF_SWIMMING);
        int weapon = u->WeaponNum;
        switch (weapon)
        {
            case WPN_SWORD: case WPN_FIST: a.style = ai::Melee; a.range = 1200; break;
            case WPN_STAR: a.style = ai::Missile; a.speed = 900; break;
            case WPN_UZI: a.style = ai::Automatic; break;
            case WPN_SHOTGUN: a.style = ai::Shotgun; break;
            case WPN_MICRO: case WPN_GRENADE:
                a.style = ai::Explosive; a.speed = weapon == WPN_MICRO ? 700 : 450; break;
        }
        auto loaded = [&](int k) { return TEST(p.WpnFlags, BIT(k)) && p.WpnAmmo[k] >= DamageData[k].min_ammo; };
        if (weapon != WPN_SHOTGUN && loaded(WPN_SHOTGUN)) a.shortWeapon = WPN_SHOTGUN;
        if (loaded(WPN_RAIL))
        {
            if (weapon != WPN_RAIL) a.longWeapon = WPN_RAIL;
        }
        else if (weapon != WPN_MICRO && loaded(WPN_MICRO))
        {
            a.longWeapon = WPN_MICRO;
            a.longExplosive = true;
        }
        a.close = WPN_FIST;
        for (int k : {WPN_SHOTGUN, WPN_UZI, WPN_STAR, WPN_RAIL})
            if (loaded(k)) { a.close = k; break; }
        if (a.style == ai::Melee || weapon == WPN_STAR)
            for (int k : {WPN_UZI, WPN_SHOTGUN, WPN_RAIL, WPN_MICRO, WPN_STAR})
                if (loaded(k)) { if (k != weapon) a.upgrade = k; break; }
        a.upgradeExplosive = a.upgrade == WPN_MICRO;
    }
    auto const &p = Player[slot];
    auto const &a = w.players[slot];
    if (w.rules == ai::Cooperative && a.health > 0) w.objective = SW_KeyDelivery(w, slot);
    auto const c = ai::think(w, slot);
    int dx, dy;
    ai::movement(c, a.angle, 2240, dx, dy);
    syn->vel = dx;
    syn->svel = dy;
    // SW carries an absolute camera as well as turn inputs in its packet.
    syn->q16ang = fix16_from_int((a.angle+c.turn)&2047);
    syn->q16angvel = fix16_from_int(c.turn*128/(12*5*synctics));
    syn->q16aimvel = fix16_from_int(clamp(100+c.pitch-fix16_to_int(p.q16horiz), -12, 12));
    syn->q16horiz = p.q16horiz + syn->q16aimvel;
    if (!TEST(p.Flags, PF_LOCK_RUN) && (c.forward || c.right)) syn->bits |= BIT(SK_RUN);
    if (c.crouch) syn->bits |= BIT(SK_CRAWL);
    if (c.jump) syn->bits |= BIT(SK_JUMP);
    if (c.use && a.health <= 0) syn->bits |= BIT(SK_SPACE_BAR);
    else if (c.use)
    {
        // The exit button is next to other usable switches on $bullet.
        // Leave the decision to change levels to a person.
        int16_t sec, gate, sp;
        int32_t dist;
        neartag(p.posx, p.posy, p.posz, p.cursectnum, a.angle, &sec, &gate, &sp, &dist,
                2048, NTAG_SEARCH_LO_HI, nullptr);
        if ((sp < 0 || sprite[sp].lotag != TAG_LEVEL_EXIT_SWITCH) &&
            (sec < 0 || sector[sec].lotag != TAG_LEVEL_EXIT_SWITCH))
            syn->bits |= BIT(SK_OPERATE);
    }
    if (c.fire) syn->bits |= BIT(SK_SHOOT);
    int const item = c.heal ? INVENTORY_MEDKIT : c.item;
    if (item >= 0) syn->bits |= (item+1) << SK_INV_HOTKEY_BIT0;
    if (c.weapon >= 0) syn->bits |= (c.weapon+1) & SK_WEAPON_MASK;
}
