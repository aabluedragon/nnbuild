#pragma once
// Both the Duke and Redneck runtimes use these input keys and world
// velocities. Include after the respective game's duke3d.h. Keep linkage
// internal: the layouts of the two runtimes' player structures differ.
#include "nnbbots.h"

namespace nnbots
{
static inline bool dukeLiveBomb(spritetype const &s)
{
    // A placed pipe bomb and an ammo pickup share the same picture.
    return s.picnum == MORTER || s.picnum == BOUNCEMINE ||
           (s.picnum == HEAVYHBOMB && (unsigned)s.owner < MAXSPRITES && sprite[s.owner].picnum == APLAYER);
}

static inline Interest dukeItem(int tile)
{
    if (tile == FIRSTGUNSPRITE || tile == RPGSPRITE || tile == FREEZESPRITE || tile == SHRINKERSPRITE ||
        tile == HEAVYHBOMB || tile == CHAINGUNSPRITE || tile == SHOTGUNSPRITE || tile == DEVISTATORSPRITE) return Weapon;
    if (tile == FREEZEAMMO || tile == AMMO || tile == BATTERYAMMO || tile == DEVISTATORAMMO || tile == RPGAMMO ||
        tile == CRYSTALAMMO || tile == GROWAMMO || tile == HBOMBAMMO || tile == SHOTGUNAMMO) return Ammo;
    if (tile == COLA || tile == SIXPAK || tile == FIRSTAID || tile == ATOMICHEALTH) return Health;
    if (tile == SHIELD) return Armor;
    if (tile == ACCESSCARD) return Key;
    if (tile == ACCESSSWITCH || tile == ACCESSSWITCH2) return Reader;
    if (tile == AIRTANK) return Air;
    if (tile == STEROIDS || tile == JETPACK || tile == BOOTS) return Powerup;
    return Ignore;
}

// Water links use the same sector effectors as regular teleporters,
// but the player has to dive or swim up instead of walking onto a pad.
static inline Interest dukeTransport(int n)
{
    auto const &s = sprite[n];
    if (s.lotag != SE_7_TELEPORT || (unsigned)s.owner >= MAXSPRITES || s.owner == n ||
        (unsigned)s.sectnum >= (unsigned)numsectors) return Ignore;
    int const tag = sector[s.sectnum].lotag;
    if (!tag) return Warp;
    int const dest = sprite[s.owner].sectnum;
    if ((unsigned)dest >= (unsigned)numsectors) return Ignore;
    auto const &other = sector[dest];
    if (other.floorz - other.ceilingz < PHEIGHT) return Ignore;
    if (tag == ST_1_ABOVE_WATER && other.lotag == ST_2_UNDERWATER) return Dive;
    if (tag == ST_2_UNDERWATER && other.lotag == ST_1_ABOVE_WATER) return Surface;
    return Ignore;
}

static inline int dukeCard(int n)
{
    int const pal = sprite[n].pal;
    return pal == 0 ? 1 : pal == 21 ? 2 : pal == 23 ? 4 : 0;
}

static inline bool dukeLocked(int s)
{
    auto const &room = sector[s];
    return (room.lotag & 16384) && room.ceilingz == room.floorz;
}

static inline Lift dukeLift(int s)
{
    auto const &room = sector[s];
    if (room.lotag < ST_16_PLATFORM_DOWN || room.lotag > ST_19_ELEVATOR_UP || room.extra <= 0) return NoLift;
    // P_FindUseTarget excludes remote-only platforms.
    for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
        if (sprite[n].picnum == ACTIVATOR || sprite[n].picnum == MASTERSWITCH) return NoLift;
    return ManualLift;
}

// A visible charge wired to a sealed sector opens a way through.
// Leave other barrels alone. Once armed, a charge is a hazard.
static inline Interest dukeCharge(spritetype const &s)
{
    if (s.statnum != STAT_STANDABLE) return Ignore;
    if (s.shade == -32 || s.shade == -33) return Blast;
    if (s.hitag > 0)
        for (int n = headspritestat[STAT_EFFECTOR]; n >= 0; n = nextspritestat[n])
        {
            auto const &a = sprite[n];
            if (a.hitag != s.hitag || a.lotag != SE_13_EXPLOSIVE || (unsigned)a.sectnum >= (unsigned)numsectors)
                continue;
            auto const &room = sector[a.sectnum];
            if (room.ceilingz == room.floorz) return Crack;
        }
    return Ignore;
}

static inline bool dukeBreakable(int i)
{
    int const tile = wall[i].overpicnum;
    return tile == FANSPRITE || tile == GLASS || tile == STAINGLASS1;
}

static inline bool dukeBreakableSprite(spritetype const &s)
{
    return (s.picnum == FANSPRITE || s.picnum == GRATE1) && (s.cstat & (1|256)) && !(s.cstat & 32768);
}

// A wall texture and a freestanding panel can operate the same door.
static inline int dukePassage(int tag)
{
    if (tag <= 0 || (uint16_t)tag >= 32767) return -1;
    for (int i = headspritestat[STAT_ACTIVATOR]; i >= 0; i = nextspritestat[i])
    {
        auto const &a = sprite[i];
        if (a.lotag != tag || (unsigned)a.sectnum >= (unsigned)numsectors) continue;
        auto const &room = sector[a.sectnum];
        if (a.picnum == ACTIVATORLOCKED ? (room.lotag & 16384) != 0 :
            room.floorz == room.ceilingz && a.hitag != 2) return a.sectnum;
    }
    return -1;
}

static inline bool dukeWallSwitch(int tile)
{
    return tile > 0 && tile < MAXTILES && tile != ACCESSSWITCH && tile != ACCESSSWITCH2 && tile != NUKEBUTTON &&
           (tile < MULTISWITCH || tile > MULTISWITCH+3) && A_CheckSwitchTileNum(tile);
}

// Go to a switch only while it can open a passage. The second player
// through the room should not turn the field back on behind the first.
static inline bool dukeDoorSwitch(int n, int walls, bool forcefields)
{
    auto const &s = sprite[n];
    if (s.statnum != STAT_DEFAULT || s.lotag <= 0 || (uint16_t)s.lotag >= 32767 ||
        !dukeWallSwitch(s.picnum)) return false;

    if (dukePassage(s.lotag) >= 0) return true;
    for (int j = 0; j < walls; ++j)
    {
        auto const &a = wall[animwall[j].wallnum];
        if (a.lotag != s.lotag || !(a.cstat & 1)) continue;
        if (a.overpicnum == BIGFORCE ||
            (forcefields && a.overpicnum >= W_FORCEFIELD && a.overpicnum <= W_FORCEFIELD+2)) return true;
    }
    return false;
}

static inline void dukePlayer(World &w, int slot, int i, DukePlayer_t const *p)
{
    Player &a = w.players[i];
    a.sprite = p->i;
    a.angle = fix16_to_int(p->q16ang);
    a.eyeZ = p->pos.z;
    a.health = p->dead_flag ? 0 : sprite[p->i].extra;
    a.team = p->team;
    a.human = !controls(i);
    a.firing = p->kickback_pic > 0;
    if (i != slot) return;
    a.weaponBusy = a.firing || p->reloading || p->quick_kick || p->show_empty_weapon ||
                   p->access_incs || p->knee_incs;
    a.armor = p->inv_amount[GET_SHIELD];
    a.healing = p->inv_amount[GET_FIRSTAID] > 0;
    a.swimming = (unsigned)p->cursectnum < (unsigned)numsectors && sector[p->cursectnum].lotag == ST_2_UNDERWATER;
    if (a.swimming && p->inv_amount[GET_SCUBA] <= 0) a.air = p->airleft;
}

template <class Loaded>
static void dukeWeapon(Player &a, int weapon, Loaded loaded)
{
    if (weapon != SHOTGUN_WEAPON && loaded(SHOTGUN_WEAPON)) a.shortWeapon = SHOTGUN_WEAPON;
    if (weapon != RPG_WEAPON && loaded(RPG_WEAPON))
    {
        a.longWeapon = RPG_WEAPON;
        a.longExplosive = true;
    }
    for (int k : {SHOTGUN_WEAPON, CHAINGUN_WEAPON, PISTOL_WEAPON})
        if (loaded(k)) { a.close = k; break; }
    if (a.close < 0) a.close = KNEE_WEAPON;
    if (a.style == Pistol || a.style == Melee || weapon == TRIPBOMB_WEAPON ||
        ((unsigned)weapon < MAX_WEAPONS && !loaded(weapon)))
    {
        for (int k : {CHAINGUN_WEAPON, SHOTGUN_WEAPON, RPG_WEAPON, DEVISTATOR_WEAPON, PISTOL_WEAPON})
            if (loaded(k)) { if (k != weapon) a.upgrade = k; break; }
        a.upgradeExplosive = a.upgrade == RPG_WEAPON || a.upgrade == DEVISTATOR_WEAPON;
    }
}

static inline void dukeInput(Player const &a, Command const &c, DukePlayer_t const *p, input_t *input)
{
    int dx, dy;
    movement(c, a.angle, 2560, dx, dy);
    input->fvel = dx;
    input->svel = dy;
    input->q16avel = fix16_from_int(c.turn);
    if (a.health > 0)
    {
        int const pitch = c.pitch + 100 - fix16_to_int(p->q16horiz + p->q16horizoff);
        input->q16horz = fix16_from_int(clamp(pitch, -15, 15));
        input->bits = BIT(SK_AIMMODE);
    }
    if (c.forward || c.right) input->bits |= BIT(SK_RUN);
    if (c.jump) input->bits |= BIT(SK_JUMP);
    if (c.crouch) input->bits |= BIT(SK_CROUCH);
    if (c.fire) input->bits |= BIT(SK_FIRE);
    if (c.use)
    {
        int16_t sec, gate, sp = -1;
        int32_t dist;
        if (a.health > 0)
            neartag(p->pos.x, p->pos.y, a.eyeZ, p->cursectnum, a.angle, &sec, &gate, &sp,
                    &dist, 2048, 3 /* low and high tags */, nullptr);
        if (sp < 0 || sprite[sp].picnum != NUKEBUTTON) input->bits |= BIT(SK_OPEN);
    }
    if (c.heal) input->bits |= BIT(SK_MEDKIT);
    if (c.item >= 0) input->bits |= BIT(c.item);
    if (c.weapon >= 0) input->bits |= (c.weapon+1) << SK_WEAPON_BITS;
}
}
