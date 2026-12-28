#pragma once

#include <stdint.h>
#include "nnbslots.h"

// Bots are players in the match, but have no socket. Only the host makes
// their input. Clients and spectators see ordinary player inputs and states.
namespace nnbots
{
enum Game { Duke, Wang, Caleb, Redneck, Exhumed };
enum Mode { Deathmatch, TeamDeathmatch, Cooperative };

bool prepare(Game game, int &argc, char const *const *&argv);
void limit(int slots);
void leave();
extern int count;
extern bool local;
extern Mode mode;
inline bool controls(int slot) { return slot > 0 && slot <= count; }
inline uint32_t mask() { return ((1u << count) - 1u) << 1; }
const char *name(int slot);
int team(int slot, int hostTeam, bool dedicated);

enum Interest
{
    Ignore, Enemy, Health, Armor, Shard, Ammo, Weapon, Powerup, Key, Projectile, Warp, Breakable, Switch, ShootSwitch,
    Air, Surface, Dive, Reader, Blast, FallingBomb, DoorSwitch, Crack, Charge, Tripwire,
};
// Door leaves can occupy a sector of their own inside a passage.
// An open or remotely triggered one should not be pushed.
enum Door { NoDoor, ManualDoor, DoorPanel };
enum Lift { NoLift, ManualLift, AutomaticLift };

enum Style
{
    Melee, Pistol, Shotgun, Automatic, Missile, Explosive,
};

struct Player
{
    int sprite = -1;
    int team = 0;
    int health = 0;    // percent of normal health, zero while dead
    int armor = 0;
    int keys = 0;         // available access cards
    int angle = 0;     // Build units
    int eyeZ = 0;
    Style style = Pistol;
    int speed = 0;     // projectile travel per input tick, zero for hitscan
    int launchDelay = 0; // ticks from pressing fire to releasing a projectile
    int range = 960;   // maximum melee range
    int upgrade = -1;  // game's weapon index, -1 to keep the current weapon
    int demolition = -1;  // loaded throwable for opening cracked walls
    bool primed = false;  // selected and ready to charge
    int close = -1;    // one safe to use at short range
    int shortWeapon = -1; // loaded, not already selected
    int longWeapon = -1;
    bool longExplosive = false;
    bool upgradeExplosive = false;
    bool healing = false;
    bool needsCharge = false;  // carrying an item without enough power to use it
    int combatItem = -1;  // usable inventory shortcut, chosen by the game
    int air = -1;      // breath remaining in input ticks, -1 if breathing freely
    bool swimming = false;
    bool human = false;
    bool cloaked = false;  // faint silhouette, with the observer's vision powerups applied
    bool firing = false;
    bool weaponBusy = false;  // the game would discard a weapon selection this tick
};

struct Command
{
    int forward = 0, right = 0;  // local axes, -1024..1024
    int turn = 0;                // Build angle units this input
    int pitch = 0;               // desired horizon, relative to center, + up
    int weapon = -1;
    int item = -1;
    int target = -1;             // visible sprite in the crosshair, for native auto-aim
    bool fire = false, use = false, jump = false, crouch = false, heal = false;
};

struct Throw
{
    int minRange, maxRange;
    int pitch, hold;  // horizon and number of fire inputs before release
};

struct Point { int x = 0, y = 0, z = 0, sector = -1; };

struct World
{
    Player players[NNB_MAX_SLOTS];
    int hz;                   // rate of input commands, not the engine clock
    int height;               // standing height in Build z units
    int jumpHeight = 0;    // overrides the normal standing-height jump
    int headroom;             // extra space required above the eye by clipmove
    int wallDistance = 0;     // zero uses the player's sprite clip distance
    int blastClearance = 2250;   // horizontal splash radius plus room to react
    Mode rules;
    Point objective;           // current co-op task, such as a vehicle carrying a key
    void (*adapt)(World const &, int slot, int ticksHere, Command &);  // controls specific to the game
    Interest (*interest)(int sprite);
    Throw (*aimThrow)(int distance, int rise, bool throughOpening);
    int (*propRadius)(int sprite); // blast range of shootable scenery, or zero
    int (*card)(int sprite);     // card bit of a pickup or reader
    int (*requiredKeys)(int sector);  // inventory bits required to enter a locked room
    bool (*danger)(int sector);  // forbidden, e.g. lava or an exit trigger
    bool (*hurtsFeet)(int sector); // avoid if possible, otherwise jump across
    bool (*underwater)(int sector);
    bool (*softLanding)(int sector);
    bool (*breakable)(int wall);
    Door (*door)(int sector);
    Lift (*lift)(int sector);  // walkable platform, excludes doors and crushers
    bool (*wallSwitch)(int tile);
    int (*passage)(int tag);  // closed doorway operated by a switch, or -1
    int (*lock)(int slot, int sector, int wall);  // usable key switch for this passage, or -1
};

void reset();
Command think(World const &world, int slot);
void movement(Command const &cmd, int angle, int maxSpeed, int &dx, int &dy);
}
