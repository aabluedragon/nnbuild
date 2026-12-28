//-------------------------------------------------------------------------
/*
Copyright (C) 1996, 2003 - 3D Realms Entertainment
Copyright (C) 2000, 2003 - Matt Saettler (EDuke Enhancements)
Copyright (C) 2004, 2007 - EDuke32 developers
Copyright (C) 2022, 2023 - Jordon Moss (Aka. StrikerTheHedgefox)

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

#include "duke3d.h"
#include "dukebot.h"
#include "dnames.h"

#include "nnbdukeinput.h"

void DukeBot_ResetAll() { nnbots::reset(); }

void DukeBot_Profiles(uint32_t mask, int hostTeam, bool dedicated)
{
    for (int i = 1; i < numplayers && i < MAXPLAYERS; ++i)
    {
        auto &pl = g_player[i];
        pl.isBot = (mask >> i) & 1;
        if (!pl.isBot || !pl.connected) continue;
        Bstrcpy(pl.user_name, nnbots::name(i));
        pl.ps->team = pl.pteam = nnbots::team(i, hostTeam, dedicated);
        pl.ps->weaponswitch = 3;
        pl.ps->auto_aim = 0;
        pl.ps->palookup = pl.pcolor = 0; // let the normal spawn code assign a colour
    }
}

static nnbots::Interest DukeBot_Interest(int n)
{
    using namespace nnbots;
    auto const &s = sprite[n];
    if (FURY && (s.picnum == FURY_BOWLINGBOMB || s.picnum == FURY_PUCK_THROWN || s.picnum == FURY_PUCK_PLACED)
        && A_FuryGrenadeOwner(n) >= 0) return Blast;
    if (!FURY && !(s.cstat & 32768) && dukeLiveBomb(s)) return Blast;
    if (s.statnum == STAT_PROJECTILE) return Projectile;
    if (s.statnum == STAT_TRANSPORT) return dukeTransport(n);
    if (!FURY && dukeBreakableSprite(s)) return Breakable;
    if ((s.cstat & 32768) || !s.xrepeat || !s.yrepeat || s.statnum == STAT_PLAYER) return Ignore;
    if (!FURY && !NAM_WW2GI)
    {
        if (s.picnum == TRIPBOMB) return actor[n].t_data[6] ? Blast : Tripwire;
        if (s.picnum == SEENINE) return dukeCharge(s);
    }
    if (NAM_WW2GI)
    {
        // These CONs use Duke's cola for an air strike, and several
        // weapon and health tiles for planes, flares or supply choppers.
        // The supplies that the choppers drop are ordinary pickups.
        int const tile = s.picnum;
        constexpr int napalm = 2200; // NAPALM in both games' CON files
        if (tile == COLA || tile == napalm || (NAM && tile == NUKEBARRELDENTED)) return FallingBomb;
        if (tile == DEVISTATORSPRITE || tile == DEVISTATORAMMO || tile == CRYSTALAMMO ||
            tile == ATOMICHEALTH || tile == HORSEONSIDE || tile == RPGAMMO) return Ignore;
        if (WW2GI)
        {
            constexpr int colt = 36; // COLT_1911
            if (tile == GROWSPRITEICON || tile == colt || tile == HBOMBAMMO) return Weapon;
            if (tile == SHIELD || tile == HEATSENSOR || tile == BOOTS || tile == STEROIDS) return Ammo;
            if (tile == AMMOLOTS) return Powerup; // mine detector
        }
        if (tile == TRIPBOMBSPRITE) return Weapon;
    }
    if (s.extra > 0 && (s.statnum == STAT_ACTOR || s.statnum == STAT_ZOMBIEACTOR) && A_CheckEnemySprite(&s))
        return Enemy;
    if (FURY)
    {
        // The scripts put vests, shards, ammo and weapons in the same
        // respawn group. In particular a trail of shards is not an arsenal.
        switch (s.picnum)
        {
            case 217: return Key;
            case 7539: case 9237: case 10208: return Reader;
            case 212: case 213: case 214: case 233: return Health;
            case 215: case 216: case 223: return Armor;
            case 228: return Shard;
            case 211: case 218: case 219: case 225: case 226: case 227: case 229:
            case 17204: case 17205: case 17211: case 17212: return Ammo;
            case 209: return Ignore; // starting melee weapon
            default:
                int const kind = G_FuryRespawnKind(s.picnum);
                return kind == 2 ? Powerup : kind ? Weapon : Ignore;
        }
    }
    // A bank of dip switches can guard the only way out of a
    // flooded spawn. Operate the individual mismatched switches with
    // Use. The game still resolves reach, facing and the linked doors.
    if (s.lotag && s.statnum == STAT_DEFAULT)
    {
        if (s.picnum == DIPSWITCH || s.picnum == TECHSWITCH || s.picnum == ALIENSWITCH)
            return s.hitag == 1 ? Switch : Ignore;
        if (s.picnum == DIPSWITCH+1 || s.picnum == TECHSWITCH+1 || s.picnum == ALIENSWITCH+1)
            return s.hitag == 0 ? Switch : Ignore;
        if (dukeDoorSwitch(n, g_numAnimWalls, true)) return DoorSwitch;
    }
    return dukeItem(s.picnum);
}

static bool DukeBot_Danger(int sectorNum)
{
    if ((uint16_t)sector[sectorNum].lotag >= 65534 || nnbots::dukeLocked(sectorNum)) return true;
    if (FURY) return false;
    int const floor = tileGetMapping(sector[sectorNum].floorpicnum);
    return floor == PURPLELAVA__ || floor == HURTRAIL__ || floor == FLOORPLASMA__;
}

void DukeBot_GetInput(int slot, input_t *input)
{
    using namespace nnbots;
    *input = {};
    World w = {};
    w.hz = REALGAMETICSPERSEC;
    w.height = PHEIGHT;
    w.wallDistance = PLAYER_WALLDIST;
    w.headroom = PMINHEIGHT;
    w.rules = GTFLAGS(GAMETYPE_COOP | GAMETYPE_PLAYERSFRIENDLY) ? Cooperative :
              GTFLAGS(GAMETYPE_TDM) ? TeamDeathmatch : Deathmatch;
    w.interest = DukeBot_Interest;
    w.card = dukeCard;
    if (!FURY) w.propRadius = [](int n) {
        int const tile = sprite[n].picnum;
        if (tile == SEENINE || tile == OOZFILTER) return g_seenineBlastRadius;
        if (tile == EXPLODINGBARREL) return g_pipebombBlastRadius;
        if (tile == TRIPBOMB) return g_tripbombBlastRadius;
        return 0;
    };
    if (FURY) w.card = [](int n) {
        int const pal = sprite[n].pal;
        return pal == 26 ? 2 : pal == 28 ? 4 : pal == 100 ? 8 : 1;
    };
    w.breakable = FURY ? nullptr : dukeBreakable;
    if (!FURY)
    {
        w.passage = dukePassage;
        w.wallSwitch = dukeWallSwitch;
    }
    w.danger = DukeBot_Danger;
    w.lift = dukeLift;
    if (!FURY) w.hurtsFeet = [](int s) { return tileGetMapping(sector[s].floorpicnum) == FLOORSLIME__; };
    w.underwater = [](int s) { return sector[s].lotag == ST_2_UNDERWATER; };
    w.softLanding = [](int s) { return sector[s].lotag == ST_1_ABOVE_WATER; };
    for (int i = G_GetFirstPlayingPlayer(); i >= 0; i = G_GetNextPlayer(i))
    {
        auto const *p = g_player[i].ps;
        if (!p || (unsigned)p->i >= MAXSPRITES) continue;
        dukePlayer(w, slot, i, p);
        if (i != slot) continue;
        auto &a = w.players[i];
        a.keys = ud.got_access;
        if (DUKE && !FURY)
        {
            if (p->inv_amount[GET_STEROIDS] == 400)
                a.combatItem = SK_STEROIDS;
            else if (p->inv_amount[GET_HOLODUKE] > 0 && p->holoduke_on == -1 && p->newowner == -1)
                a.combatItem = SK_HOLODUKE;
        }
        int const weapon = p->curr_weapon;
        int const work = (unsigned)weapon < MAX_WEAPONS ? PWEAPON(slot, weapon, WorksLike) : (int)KNEE_WEAPON;
        // Fury repurposes the RPG and shrinker slots for its minigun
        // and grenade launcher. WorksLike alone gives the wrong blast area.
        if (FURY)
        {
            switch (weapon)
            {
                case 0: a.style = Melee; break;
                case 2: a.style = Shotgun; break;
                case 3: case 4: a.style = Automatic; break;
                case 5: case 6: case 8: a.style = Explosive; a.speed = 510; break;
                case 7: a.style = Missile; a.speed = 900; break;
            }
        }
        // The Rocket Garand uses Duke's shrinker slot, and the twin
        // Colts occupy the Devastator slot. Use the actual projectile
        // to decide whether to lead the target and avoid splash damage.
        else if ((unsigned)weapon < MAX_WEAPONS && PWEAPON(slot, weapon, Shoots) == RPG)
        {
            a.style = Explosive;
            a.speed = 644;
            int const windup = PWEAPON(slot, weapon, FireDelay) - (p->kickback_pic ? p->kickback_pic : 1);
            a.launchDelay = clamp(windup, 0, w.hz/2);
        }
        else if (WW2GI && (weapon == PISTOL_WEAPON || weapon == SHOTGUN_WEAPON))
            a.style = Automatic; // Thompson and MP40
        else if (WW2GI && weapon == DEVISTATOR_WEAPON)
            a.style = Pistol;
        else switch (work)
        {
            case KNEE_WEAPON: a.style = Melee; break;
            case SHOTGUN_WEAPON: a.style = Shotgun; break;
            case CHAINGUN_WEAPON: a.style = Automatic; break;
            case RPG_WEAPON: case DEVISTATOR_WEAPON: case HANDBOMB_WEAPON:
                a.style = Explosive; a.speed = 644; break;
            case FREEZE_WEAPON: case SHRINKER_WEAPON: a.style = Missile; a.speed = 768; break;
        }
        auto loaded = [&](int k) { return p->gotweapon[k] && p->ammo_amount[k] > 0; };
        dukeWeapon(a, weapon, loaded);
        if (WW2GI)
        {
            // Avoid immediately putting the Colts or Mauser away in
            // favour of the starting weapon. The Garand shares its key
            // with the Mauser, so do not toggle when both are loaded.
            if (a.upgrade == DEVISTATOR_WEAPON) a.upgradeExplosive = false;
            if ((weapon == DEVISTATOR_WEAPON || weapon == GROW_WEAPON) && loaded(weapon))
                a.upgrade = -1;
            if (a.longWeapon < 0 && weapon != SHRINKER_WEAPON && loaded(SHRINKER_WEAPON) && !loaded(GROW_WEAPON))
            {
                a.longWeapon = SHRINKER_WEAPON;
                a.longExplosive = true;
            }
        }
        if (FURY)
        {
            // The crossbow and minigun both work across an open room.
            // Don't use Duke's rocket safety distances for the minigun.
            a.longWeapon = p->gotweapon[7] && p->ammo_amount[7] > 0 ? 7 : a.longWeapon;
            if (a.longWeapon == weapon) a.longWeapon = -1;
            a.longExplosive = false;
            a.upgradeExplosive = a.upgrade == 5 || a.upgrade == 6 || a.upgrade == 8;
        }
    }
    auto const &bot = w.players[slot];
    auto const cmd = think(w, slot);
    auto const *p = g_player[slot].ps;
    dukeInput(bot, cmd, p, input);
    // Duke can kick at point blank while his gun cycles. RR binds this
    // input to a different action. Only kick at an acquired, safe target.
    if (DUKE && !FURY && cmd.target >= 0 && cmd.weapon < 0 && bot.style != Melee &&
        p->kickback_pic == 1 && !p->quick_kick && ldist(&sprite[bot.sprite], &sprite[cmd.target]) < 890)
        input->bits |= BIT(SK_QUICK_KICK);
}
