// Input-level opponents for the five runtimes. Only the authoritative host
// calls think(). Nothing here moves an actor, deals damage or uses game RNG.
#include "build.h"
#include "baselayer.h"
#include "../../glue/nnbbots.h"

namespace nnbots
{
namespace
{
struct Mind
{
    uint32_t random = 0;
    int tick = 0, born = 0, dead = 0, pace = 0, entered = 0;
    int target = -1, seen = -10000, nextLook = 0, orient = 0, ready = 0;
    Point last, velocity, goal, here;
    Point motion, heard, sample[NNB_MAX_SLOTS];
    int activeUntil[NNB_MAX_SLOTS] = {};
    int listen = 0, quiet = 0, commit = 0, route = 0;
    Point rally;
    int guide = -1, arrived = 0, scouting = 0, nextScout = 0;
    int support = 0, supportUntil = 0;
    int goalItem = -1, portal = -1, preferred = -1, lastPortal = -1, lastItem = -1;
    int best = 0, progress = 0, blocked = 0, unstuck = 0;
    int check = 0, probe = 0, detourUntil = 0, operated = -1, unlocking = -1;
    Point anchor, detour, shortcut;
    Point confined, bypass;
    vec2_t path[48];
    int remaining = 0, extendUntil = 0;
    Point routeExit;
    struct
    {
        Point impact, exit;
        int target = -1, patience = 0, release = 0, clearUntil = 0, inspect = 0, pitch = 0, crossUntil = 0;
    } breach;
    int lift = -1, lastFloor = 0, liftUse = 0;
    int confinedSince = 0, bypassUntil = 0, nextSearch = 0;
    int avoidIndex = 0;
    struct Avoid { int wall = -1, item = -1, until = 0; } avoid[6];
    int sidestep = 0, sidetime = 0, advance = 0, duck = 0, nextJump = 0, nextUse = 0;
    int pause = 0, nextPause = 0, supply = -1, nextSupply = 0;
    int provisionUntil = 0, nextProvision = 0, swingUntil = 0, health = 0;
    int button = -1, pressedTag = 0, released = -1, runThrough = 0;
    int spreadUntil = 0, nextDive = 0, swimTicks = 0, landed = -1;
    bool submerged = false, jumpAhead = false;
    int glance = 0, nextGlance = 0, runUntil = 0, runDirection = 0;
    int shoulder = 0, checkFrom = 0, checkUntil = 0, nextCheck = 0;
    int evade = 0, evadeUntil = 0, escapeUntil = 0, escape = 0;
    int held = 0, nextShot = 0, nextSwitch = 0, nextChoice = 0, nextHeal = 0, nextItem = 0;
    int error = 0, nextAim = 0, turn = 0, forward = 0, right = 0, lookUntil = 0;
    int visited[MAXSECTORS] = {};
    int travel = 0, shots = 0, jumps = 0, uses = 0;
    int moving = 0, strafing = 0, aimed = 0, bursts = 0;
    bool pressed = false, liningUp = false, running = false, roundingPanel = false;

    // Slow runners need more time to finish a long bend before
    // steering toward the original destination again.
    void startBend(int hz) { bypassUntil = tick + (remaining ? hz*2 : hz*5/4); }

    bool avoided(int gate, int pickup) const
    {
        for (auto const &a : avoid)
            if (tick < a.until && ((gate >= 0 && a.wall == gate) || (pickup >= 0 && a.item == pickup)))
                return true;
        return false;
    }
    void skip(int gate, int pickup, int ticks)
    {
        avoid[avoidIndex++ % ARRAY_SIZE(avoid)] = {button >= 0 ? button : gate, pickup, tick + ticks};
        button = -1;
        route = commit = 0;
        goalItem = -1;
        portal = -1;
        progress = best = 0;
    }

    int roll(int n)
    {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random % n;
    }
    int delay(int hz, int ms, int spread)
    {
        return tick + ((ms + roll(spread)) * hz + 999) / 1000;
    }
};
static Mind minds[NNB_MAX_SLOTS];
static uint32_t matchSeed;

int bound(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
int difference(int a, int b) { return ((a - b + 1024) & 2047) - 1024; }
int cosine(int a) { return sintable[(a + 512) & 2047]; }
int sine(int a) { return sintable[a & 2047]; }

bool active(int n)
{
    return (unsigned)n < MAXSPRITES && (unsigned)sprite[n].sectnum < (unsigned)numsectors &&
           (unsigned)sprite[n].statnum < MAXSTATUS;
}
bool alive(Player const &p) { return p.health > 0 && active(p.sprite); }
bool allied(World const &w, Player const &a, Player const &b)
{
    return w.rules == Cooperative || (w.rules == TeamDeathmatch && a.team == b.team);
}

Point eye(Player const &p)
{
    auto const &s = sprite[p.sprite];
    return {s.x, s.y, p.eyeZ, s.sectnum};
}
Point center(int n)
{
    auto const &s = sprite[n];
    int h;
    int offset = spriteheightofs(n, &h, 1);
    return {s.x, s.y, s.z + offset - h/2, s.sectnum};
}
int distance(Point const &a, Point const &b)
{
    int dx = klabs(b.x-a.x), dy = klabs(b.y-a.y);
    return dx > dy ? dx + (dy*3)/8 : dy + (dx*3)/8;
}
int direction(Point const &a, Point const &b) { return getangle(b.x-a.x, b.y-a.y); }
bool visible(Point const &a, Point const &b)
{
    return cansee(a.x, a.y, a.z, a.sector, b.x, b.y, b.z, b.sector) != 0;
}

// A fresh contact needs to enter the field of view. A recent contact is
// easier to follow around a corner, but cannot be shot through the wall.
bool notices(Mind const &m, Player const &p, Point const &to, int id)
{
    return (id == m.target || distance(m.here, to) < 1000 ||
            klabs(difference(direction(m.here, to), p.angle)) < 425) && visible(m.here, to);
}

// PowerSlave's Eye hides the sprite entirely. Blood's Shadow Cloak
// and Wang's Smoke Bomb leave a translucent outline. It's easier to
// follow an outline already in sight than to pick it out at a distance.
// Neither suppresses footsteps or weapon noise (see listen).
bool canPickOut(Mind const &m, Player const &other)
{
    if (sprite[other.sprite].cstat & 32768) return false;
    return !other.cloaked || distance(m.here, eye(other)) < (other.sprite == m.target ? 6144 : 4096);
}

bool contact(World const &w, Player const &p, Mind &m, Point &aim)
{
    bool const scan = m.tick >= m.nextLook;
    if (scan) m.nextLook = m.delay(w.hz, 85, 65);
    int target = -1, best = 32768;
    auto consider = [&](int n, Point pos)
    {
        int d = distance(m.here, pos);
        // A visible sprite can be far above the maximum look angle
        // (e.g. ceiling guns in Hollywood Holocaust). Give its body
        // some height, but never empty a magazine into the sky below it.
        int const dz = klabs(pos.z - m.here.z);
        if (dz > (d*12 + w.height/2) || (p.style == Melee && dz > w.height)) return;
        if (n == m.target) d = d * 2 / 3 - 350;
        if (d >= best || !notices(m, p, pos, n)) return;
        best = d;
        aim = pos;
        target = n;
    };
    if (w.rules == Cooperative)
    {
        // Only the adapter knows which live actors are hostile in this
        // game. Search nearby rooms at decision rate, track at input rate.
        if (active(m.target) && w.interest(m.target) == Enemy)
            consider(m.target, center(m.target));
        if (scan)
        {
            for (int s = 0; s < numsectors; ++s)
                for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
                {
                    if (n == m.target || klabs(sprite[n].x-m.here.x) > 16384 ||
                        klabs(sprite[n].y-m.here.y) > 16384 || w.interest(n) != Enemy) continue;
                    consider(n, center(n));
                }
        }
    }
    else for (auto const &other : w.players)
    {
        if (other.sprite == p.sprite || (!scan && other.sprite != m.target) ||
            !alive(other) || allied(w, p, other) || !canPickOut(m, other)) continue;
        Point body = eye(other);
        body.z += w.height/5;
        consider(other.sprite, body);
    }
    if (target < 0)
    {
        m.held = 0;
        if (m.tick - m.seen > w.hz/3) m.target = -1;
        return false;
    }

    if (target != m.target)
    {
        m.target = target;
        m.ready = m.delay(w.hz, 160 - m.pace*20, 140);
        m.orient = m.tick + (m.ready-m.tick)/3;
        m.held = m.nextAim = m.lookUntil = 0;
        m.velocity = {};
    }
    else if (m.seen == m.tick-1 && distance(m.last, aim) < 1024)
    {
        m.velocity.x = (m.velocity.x*2 + aim.x-m.last.x)/3;
        m.velocity.y = (m.velocity.y*2 + aim.y-m.last.y)/3;
        m.velocity.z = (m.velocity.z*2 + aim.z-m.last.z)/3;
    }
    else m.velocity = {};
    m.seen = m.tick;
    m.last = aim;
    // Estimate a lead only from observed movement, for less than half a
    // second. A teleport or a break in sight invalidates the estimate.
    if (p.speed > 0)
    {
        int t = bound(p.launchDelay + distance(m.here, aim)/p.speed, 0, w.hz*2/5);
        aim.x += m.velocity.x*t;
        aim.y += m.velocity.y*t;
        aim.z += m.velocity.z*t;
    }
    return true;
}

// A rocket can hit an enemy before reaching the predicted intercept.
// Keep a little clearance for an ally moving during the shot as well.
bool blastNearAlly(World const &w, Player const &p, Point const &impact, int radius)
{
    if (w.rules == Deathmatch) return false;
    for (auto const &ally : w.players)
    {
        if (ally.sprite == p.sprite || !alive(ally) || !allied(w, p, ally)) continue;
        if (klabs(ally.eyeZ-impact.z) < w.height*2 && distance(eye(ally), impact) < radius) return true;
    }
    return false;
}

// At full running speed the shooter can close a room's worth of space
// during the firing animation and flight. Check both the current position
// and the short drift that still occurs after releasing the movement key.
bool unsafeBlast(World const &w, Player const &p, Mind const &m, Point const &impact, int radius)
{
    int const d = distance(m.here, impact);
    if (d < radius || blastNearAlly(w, p, impact, radius)) return true;
    if (p.speed <= 0) return false;
    int const ticks = bound(p.launchDelay + d/p.speed, 0, w.hz/3);
    Point pos = m.here;
    pos.x += m.motion.x*ticks;
    pos.y += m.motion.y*ticks;
    return distance(pos, impact) < radius;
}

// A wide projectile can strike a barrel even when a ray to the opponent
// passes beside it. Check nearby scenery in our room before committing to
// a shot. The barrel's own blast can be larger than the weapon's.
bool riskyLane(World const &w, Player const &p, Mind const &m, Point const &aim, int d)
{
    if (!w.propRadius || p.style == Melee) return false;
    for (int n = headspritesect[m.here.sector]; n >= 0; n = nextspritesect[n])
    {
        auto const &s = sprite[n];
        if ((s.cstat & 32768) || !(s.cstat & (1|256)) || !s.xrepeat || !s.yrepeat) continue;
        int const radius = w.propRadius(n);
        if (!radius) continue;
        int const dx = s.x-m.here.x, dy = s.y-m.here.y;
        int const along = dmulscale14(dx, cosine(p.angle), dy, sine(p.angle));
        if (along <= 0 || along > d+320) continue;
        int const across = dmulscale14(dy, cosine(p.angle), -dx, sine(p.angle));
        int const margin = p.style == Shotgun ? along/10 : p.speed > 0 ? 160 + p.launchDelay*64 : 48;
        if (klabs(across) > s.clipdist*4 + margin) continue;
        Point const at = center(n);
        int const z = m.here.z + (int)((int64_t)(aim.z-m.here.z)*along/(d+1));
        if (klabs(at.z-z) <= w.height && unsafeBlast(w, p, m, at, radius+240) && visible(m.here, at))
            return true;
    }
    return false;
}

bool safeShot(World const &w, Player const &p, Mind const &m, Point const &aim)
{
    bool const blast = p.style == Explosive;
    int const d = distance(m.here, aim);
    if (p.style == Melee && d > p.range) return false;
    if (blast && (unsafeBlast(w, p, m, aim, w.blastClearance) ||
                  (m.seen == m.tick && unsafeBlast(w, p, m, m.last, w.blastClearance)))) return false;
    if (riskyLane(w, p, m, aim, d)) return false;
    // Check the actual firing line, including a teammate just crossing
    // behind our target and the splash area of a rocket.
    if (w.rules != Deathmatch)
    {
        for (auto const &ally : w.players)
        {
            if (ally.sprite == p.sprite || !alive(ally) || !allied(w, p, ally)) continue;
            Point const at = eye(ally);
            int dx = at.x-m.here.x, dy = at.y-m.here.y;
            int along = dmulscale14(dx, cosine(p.angle), dy, sine(p.angle));
            if (along <= 0 || along > d+320) continue;
            int across = dmulscale14(dy, cosine(p.angle), -dx, sine(p.angle));
            int z = m.here.z + (int)((int64_t)(aim.z-m.here.z)*along/(d+1));
            if (klabs(across) < (p.style == Shotgun ? 320+along/10 : 300) &&
                z >= at.z-w.height/3 && z <= at.z+w.height) return false;
        }
    }
    if (blast)
    {
        hitdata_t hit;
        vec3_t from = {m.here.x, m.here.y, m.here.z};
        // A ray can skim a wall that the side of a rocket would clip.
        // Sweep the first blast radius with room for a napalm projectile
        // (24 << 2). Test walls only so we never collide with ourselves.
        vec3_t probe = from;
        int16_t sec = m.here.sector;
        if (clipmove(&probe, &sec, w.blastClearance*cosine(p.angle), w.blastClearance*sine(p.angle),
                     96, 0, 0, 1)) return false;
        hitscan(&from, m.here.sector, cosine(p.angle), sine(p.angle),
                (int)((int64_t)(aim.z-m.here.z)*16384/(d+1)), &hit, CLIPMASK1);
        if (hit.sect >= 0 && unsafeBlast(w, p, m, {hit.x, hit.y, hit.z, hit.sect}, w.blastClearance)) return false;
    }
    return true;
}

int worth(Interest what, Player const &p)
{
    switch (what)
    {
        case Health: return p.health < 30 ? 340 : p.health < 40 ? 220 : p.health < 85 ? 100 : p.health < 100 ? 30 : 0;
        case Armor: return p.armor < 30 ? 90 : p.armor < 80 ? 45 : 0;
        case Weapon: return p.style == Melee ? 300 : p.style == Pistol ? 125 : 45;
        case Shard: return p.armor < 100 ? 16 : 0;
        case Ammo: return p.style == Melee ? 90 : 36;
        case Powerup: return 90;
        case Charge: return p.needsCharge ? 118 : 0;
        case Air: return p.air >= 0 ? 340 : 74;
        case Surface: return p.air >= 0 ? 180 : 0;
        case Key: return 100;
        case Switch: return 190;
        case ShootSwitch: return 220;
        case Warp: return 46;
        default: return 0;
    }
}

bool control(Interest what) { return what == Reader || what == DoorSwitch; }

bool reserved(World const &w, Player const &p, Point const &at, int item, Interest kind)
{
    if (w.rules == Deathmatch || kind == Warp || kind == Switch || kind == ShootSwitch || kind == Reader || kind == Surface ||
        kind == Dive || (kind == Air && p.air >= 0)) return false;
    for (int i = 0; i < NNB_MAX_SLOTS; ++i)
    {
        auto const &a = w.players[i];
        if (a.sprite == p.sprite || !alive(a) || !allied(w, p, a) || klabs(a.eyeZ-at.z) > w.height*2) continue;
        Point const other = eye(a);
        int const d = distance(other, at);
        if (d < 860) return true;
        // Leave the medkit for a wounded partner who can reach it.
        if (kind == Health && d < 3800 && a.health+15 < p.health &&
            (other.sector == at.sector || visible(other, at))) return true;
        // A teammate already running for this pickup has first refusal.
        // Don't confuse a shared switch or teleporter with a consumable.
        if (!a.human && d < distance(eye(p), at) + 600)
        {
            auto const &mate = minds[i];
            if (mate.born && ((mate.goalItem == item && mate.tick < mate.commit) ||
                (mate.supply == item && mate.tick < mate.nextSupply))) return true;
        }
    }
    return false;
}

Point middle(int i)
{
    auto const &a = wall[i], &b = wall[a.point2];
    return {(a.x+b.x)/2, (a.y+b.y)/2, 0, a.nextsector};
}

int warpAt(World const &w, int s)
{
    for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
        if (w.interest(n) == Warp) return n;
    return -1;
}

bool softLanding(World const &w, int s)
{
    return (w.softLanding && w.softLanding(s)) || warpAt(w, s) >= 0;
}

// A low duct can sit above head height with its grille recessed
// behind a thin lip. Remember that entrance after the grille breaks.
static int16_t vents[MAXSECTORS];

void markVent(int n)
{
    int const s = sprite[n].sectnum;
    vents[s] = n;
    for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end; ++i)
    {
        int const next = wall[i].nextsector;
        if ((unsigned)next >= (unsigned)numsectors || sector[next].floorz != sector[s].floorz ||
            (wall[i].cstat & (1|32)) || distance(middle(i), center(n)) > 540) continue;
        vents[next] = n;
    }
}

int ventAt(Point const &lip)
{
    if ((unsigned)lip.sector >= (unsigned)numsectors) return -1;
    int const n = vents[lip.sector];
    return active(n) && distance(lip, center(n)) < 880 ? n : -1;
}

bool traversable(World const &w, int current, int i)
{
    auto const &a = wall[i], &b = wall[a.point2];
    int s = a.nextsector;
    if ((unsigned)s >= (unsigned)numsectors ||
        ((a.cstat & (1|32)) && !(w.breakable && w.breakable(i))) ||
        (w.danger && w.danger(s))) return false;
    int const width = klabs(a.x-b.x)+klabs(a.y-b.y);
    if (width < 356)
    {
        // A wide, straight opening can be split into several short
        // edges (e.g. at the end of a narrow ledge). Check the seam.
        if (width < 128 || (unsigned)b.nextsector >= (unsigned)numsectors || (b.cstat & (1|32))) return false;
        auto const &c = wall[b.point2];
        if (width + klabs(b.x-c.x)+klabs(b.y-c.y) < 356 ||
            (int64_t)(b.x-a.x)*(c.y-b.y) != (int64_t)(b.y-a.y)*(c.x-b.x)) return false;
    }
    auto const at = middle(i);
    int top, floor, nextTop, nextFloor;
    getzsofslope(current, at.x, at.y, &top, &floor);
    getzsofslope(s, at.x, at.y, &nextTop, &nextFloor);
    // A landing can be several stories above or below a usable
    // platform. The height difference is temporary, even if the cab
    // currently leaves no line of sight through the doorway.
    if (w.lift && nextFloor > nextTop && floor > top && (w.lift(current) || w.lift(s))) return true;
    int clearance = (floor < nextFloor ? floor : nextFloor) - (top > nextTop ? top : nextTop);
    if (clearance < w.height*2/3)
    {
        // Walking through a swinging door means passing beside its
        // panel once it moves. The panel itself is never a waypoint.
        if (w.door && (w.door(s) != NoDoor || w.door(current) != NoDoor)) return false;
        // A water sector's tag identifies water, not a door we can
        // open with Use. Wait for the switch to expose the passage.
        if (w.underwater && w.underwater(current) && w.underwater(s)) return false;
        return (nextFloor == nextTop && sector[s].lotag != 0) ||
               (floor == top && sector[current].lotag != 0);
    }
    // A submerged ledge can be crossed at any depth inside the
    // opening. The height of the step on the seabed is irrelevant.
    if (w.underwater && w.underwater(current) && w.underwater(s)) return true;
    // A one-way drop into a teleporter (e.g. the E1L1 vent) is a route.
    int const rise = floor - nextFloor;
    if (rise >= (w.jumpHeight ? w.jumpHeight : w.height)) return rise <= w.height*7/4 && ventAt(at) >= 0;
    return -rise < w.height*4 || softLanding(w, s);
}

// Learn the map once, from routes between useful pickups. In a quiet
// deathmatch, patrol the junctions those routes have in common. No player
// positions go into this table. Real-time routing still rechecks doors,
// moving floors and hazards in the current state of the level.
static bool mapped;
static int cracks[128], crackCount;
static uint8_t traffic[MAXSECTORS];

// A card can sit on top of a cabinet and a reader can be mounted in
// a recess narrower than the player. Find the adjacent floor from which
// a person could reach the object. Never route *into* the cabinet.
struct Approach { Point at; int sprite, next; int button = -1; };
static Approach approaches[512];
static int approachHead[MAXSECTORS];

void mapApproaches(World const &w, int n, int &count)
{
    Point const target = center(n);
    int const first = count;
    for (int angle = 0; angle < 2048 && count < (int)ARRAY_SIZE(approaches); angle += 256)
    {
        int const x = target.x + cosine(angle)/32;
        int const y = target.y + sine(angle)/32;
        int16_t s = target.sector;
        updatesectorz(x, y, target.z, &s);
        if (s < 0 || approachHead[s] >= first || (w.danger && w.danger(s))) continue;
        int top, floor;
        getzsofslope(s, x, y, &top, &floor);
        Point const at = {x, y, floor-w.height, s};
        if (at.z < top+w.headroom || klabs(at.z-target.z) > w.height*3/2 || !visible(at, target)) continue;
        approaches[count] = {at, n, approachHead[s]};
        approachHead[s] = count++;
    }
}

// Some switches are textures on the front of a step. A player can
// press one from the landing, even when the step is too high to climb.
void mapButton(World const &w, int s, int i, int &count)
{
    auto const &a = wall[i], &b = wall[a.point2];
    if (!a.lotag || !w.wallSwitch(a.picnum) || w.passage(a.lotag) < 0 ||
        count >= (int)ARRAY_SIZE(approaches)) return;
    Point at = middle(i);
    int const in = getangle(a.y-b.y, b.x-a.x);
    at.x += cosine(in)/24;
    at.y += sine(in)/24;
    int16_t sec = s;
    updatesector(at.x, at.y, &sec);
    if (sec < 0 || (w.danger && w.danger(sec))) return;
    at.sector = sec;
    at.z = getflorzofslope(sec, at.x, at.y) - w.height;
    if (at.z < getceilzofslope(sec, at.x, at.y)+w.headroom) return;
    int16_t nearRoom, nearWall, nearSprite;
    int32_t d;
    neartag(at.x, at.y, at.z, sec, (in+1024)&2047, &nearRoom, &nearWall, &nearSprite, &d, 1280, 1, nullptr);
    if (nearWall != i) return;
    approaches[count] = {at, -1, approachHead[sec], i};
    approachHead[sec] = count++;
}

void mapRoutes(World const &w)
{
    mapped = true;
    crackCount = 0;
    Bmemset(vents, -1, sizeof(vents));
    Bmemset(traffic, 0, sizeof(traffic));
    int16_t sites[MAXSECTORS], parent[MAXSECTORS], queue[MAXSECTORS];
    Bmemset(approachHead, -1, sizeof(approachHead));
    int count = 0, access = 0;
    for (int s = 0; s < numsectors; ++s)
    {
        bool supplies = false;
        if (w.wallSwitch && w.passage)
            for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end; ++i)
                mapButton(w, s, i, access);
        for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
        {
            auto kind = w.interest(n);
            if (kind == Crack && crackCount < (int)ARRAY_SIZE(cracks)) cracks[crackCount++] = n;
            if (kind == Breakable && sector[s].floorz-sector[s].ceilingz <= w.height &&
                (sprite[n].cstat & CSTAT_SPRITE_ALIGNMENT) == CSTAT_SPRITE_ALIGNMENT_WALL) markVent(n);
            if (kind == DoorSwitch || (w.card && (kind == Key || kind == Reader))) mapApproaches(w, n, access);
            if (kind == Weapon || kind == Powerup || kind == Armor || kind == Health) supplies = true;
        }
        if (supplies) sites[count++] = s;
    }
    if (count < 2) return;
    // Sample evenly across the map's rooms. At most 16*15 paths contribute
    // to any one sector, including on very large user maps.
    int const sample = bound(count, 2, 16);
    int peak = 1;
    for (int j = 0; j < sample; ++j)
    {
        int const src = sites[j*count/sample];
        Bmemset(parent, -1, sizeof(*parent)*numsectors);
        queue[0] = parent[src] = src;
        int tail = 1;
        for (int head = 0; head < tail; ++head)
        {
            int const s = queue[head];
            for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end; ++i)
            {
                int next = wall[i].nextsector;
                if ((unsigned)next >= (unsigned)numsectors || parent[next] != -1 || !traversable(w, s, i))
                    continue;
                parent[next] = s;
                queue[tail++] = next;
            }
        }
        for (int k = 0; k < sample; ++k)
        {
            int s = sites[k*count/sample];
            while (s != src && parent[s] >= 0)
            {
                int const value = ++traffic[s];
                if (value > peak) peak = value;
                s = parent[s];
            }
        }
    }
    for (int s = 0; s < numsectors; ++s)
        traffic[s] = 108*traffic[s]/peak;
}


bool clearWalk(World const &w, Point const &from, Point const &to, bool *jump = nullptr);

// A sector can wrap around a building or even have disconnected islands.
// Entering by the closest opening can then take us straight back to where
// we came from. Look for an entrance with a clear path to the next exit.
// Do the extra visibility tests on replanning, not on every steering tick.
int throughGate(World const &w, Mind const &m, int exitWall)
{
    auto const &room = sector[m.here.sector];
    int const next = wall[m.portal].nextsector;
    bool multiple = false;
    for (int i = room.wallptr, end = i+room.wallnum; i < end; ++i)
        if (i != m.portal && wall[i].nextsector == next) { multiple = true; break; }
    if (!multiple) return -1;

    // A trim strip along the threshold can be much thinner than a
    // player's radius. Test a point just inside, not beyond that strip.
    Point exit;
    if (exitWall >= 0)
    {
        exit = middle(exitWall);
        auto const &a = wall[exitWall], &b = wall[a.point2];
        int const inward = getangle(a.y-b.y, b.x-a.x);
        exit.x += cosine(inward)/2048;
        exit.y += sine(inward)/2048;
        exit.sector = next;
        if (!inside(exit.x, exit.y, next)) return -1;
    }

    int best = 0x7fffffff, gate = -1;
    for (int i = room.wallptr, end = i+room.wallnum; i < end; ++i)
    {
        auto const &v = wall[i], &u = wall[v.point2];
        if (v.nextsector != next || (v.cstat & (1|32)) || m.avoided(i, -1) ||
            !traversable(w, m.here.sector, i)) continue;
        Point enter = middle(i);
        int const out = getangle(u.y-v.y, v.x-u.x);
        // The closest opening can be directly behind a wall (e.g.
        // when leaving a teleporter booth). Check our side as well
        // as the path through the next room to its far exit.
        int const dx = cosine(out)/2048, dy = sine(out)/2048;
        Point const nearSide = {enter.x-dx, enter.y-dy, 0, m.here.sector};
        int cost = distance(m.here, enter);
        if (cost >= best || !inside(nearSide.x, nearSide.y, nearSide.sector) ||
            !clearWalk(w, m.here, nearSide)) continue;
        if (exitWall >= 0)
        {
            enter.x += dx;
            enter.y += dy;
            cost += distance(enter, exit);
            if (!inside(enter.x, enter.y, next) || !clearWalk(w, enter, exit))
                cost += 16000;
        }
        else cost += distance(enter, m.goal)/3;
        if (cost >= best) continue;
        best = cost;
        gate = i;
    }
    return gate;
}

// Plan to a *room* and keep going towards it across several thresholds.
// Visiting the first doorway does not count as having explored the room.
// Pickups just passed over (full ammo, weapon stay) get a short cooldown.
void plan(World const &w, Player const &p, Mind &m, Point dest, bool regroup)
{
    struct Visit { int sector, first, via, depth, cost, parent; };
    Visit queue[512];
    uint8_t seen[bitmap_size(MAXSECTORS)] = {};
    int tail = 1, high = -100000, goal = -1;
    queue[0] = {m.here.sector, -1, -1, 0, 0, -1};
    bitmap_set(seen, m.here.sector);
    Point const old = m.goal;
    int const item = m.goalItem;
    bool const track = dest.sector >= 0;
    // After a quiet lap, widen the search to other routes between pickups.
    // Time since the last sighting matters here, never the positions of
    // unseen opponents. Leave co-op escorts and active pursuits alone.
    int const quiet = (m.tick - (m.seen > 0 ? m.seen : 0)) / w.hz;
    int const explore = !track && w.rules != Cooperative && p.health >= 50 ? bound(quiet - 14, 0, 15) : 0;
    int const button = m.button;
    bool const opening = m.tick < m.runThrough && m.released >= 0 &&
        sector[m.released].ceilingz < sector[m.released].floorz;
    bool const keep = !opening && !track && old.sector >= 0 && m.tick < m.commit &&
        (item < 0 ? old.sector != m.here.sector : !m.avoided(-1, item));
    if (keep) dest = old;
    m.portal = m.preferred = m.goalItem = m.button = -1;
    m.goal = m.shortcut = {};
    m.jumpAhead = false;
    bool reached = false;
    m.route = m.delay(w.hz, 475, 280);
    int switchVia = -1, switchScore = -100000, switchItem = -1, dive = -1, diveVia = -1;
    for (int j = 0; j < tail; ++j)
    {
        auto const &v = queue[j];
        int s = v.sector;
        if (dest.sector == s)
        {
            m.goal = dest;
            m.goalItem = keep ? item : -1;
            m.button = keep ? button : -1;
            m.portal = v.first;
            if (track) m.commit = 0;
            goal = j;
            reached = true;
            break;
        }
        // Some switches open a timed door across the room. Get to
        // the far side of the door before looking for another panel.
        if (opening && v.depth >= 2 && queue[v.parent].sector == m.released)
        {
            auto const &a = wall[v.via], &b = wall[a.point2];
            int const out = getangle(b.y-a.y, a.x-b.x);
            Point landing = middle(v.via);
            landing.x += cosine(out)/128;
            landing.y += sine(out)/128;
            if (!inside(landing.x, landing.y, s))
            {
                landing = middle(v.via);
                landing.x += cosine(out)/2048;
                landing.y += sine(out)/2048;
            }
            landing.z = getflorzofslope(s, landing.x, landing.y)-w.height;
            m.goal = landing;
            m.goalItem = m.button = m.released = -1;
            m.portal = v.first;
            m.commit = m.runThrough;
            goal = j;
            reached = true;
            break;
        }
        auto choose = [&](int score, Point at, int pickup, int panel = -1)
        {
            score -= v.cost;
            if (score <= high) return;
            high = score;
            goal = j;
            m.goal = at;
            m.goalItem = pickup;
            m.button = panel;
            m.portal = v.first;
        };
        if (!track && s == w.objective.sector)
            choose(220 - v.depth, w.objective, -1);
        if (v.via >= 0)
        {
            Point const at = middle(v.via);
            int age = m.visited[s] ? bound((m.tick-m.visited[s])/w.hz, 0, 24) : 32;
            // Seek junctions and longer runs rather than investigating every
            // little patch of detail in the floor or returning to the same nook.
            // Count rooms, not individual edges. A curved pillar or a
            // closed sliding door can have dozens of edges to one room.
            int neighbors[6], exits = 0;
            for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end && exits < 6; ++i)
            {
                int const next = wall[i].nextsector;
                if ((unsigned)next >= (unsigned)numsectors || (wall[i].cstat & 1)) continue;
                int k = 0;
                while (k < exits && neighbors[k] != next) ++k;
                if (k == exits) neighbors[exits++] = next;
            }
            int score = age + m.roll(19) + exits*3 - v.depth;
            if (exits < 2) score -= 24;
            if (sector[s].ceilingz == sector[s].floorz) score -= 42;
            if (!track && age >= 9 && distance(m.here, at) > 2500)
            {
                score += traffic[s] * bound(age, 0, 20)/20;
                if (!m.visited[s] && exits >= 2 && traffic[s] >= 20)
                    score += 5*explore;
            }
            score += bound(distance(m.here, at)/600, 0, 14);
            if (track) score += 60 - distance(at, dest)/200;
            choose(score, at, -1);
        }
        if (v.depth <= 32)
            for (int i = approachHead[s]; i >= 0; i = approaches[i].next)
            {
                int const panel = approaches[i].button;
                if (panel >= 0)
                {
                    if (!m.avoided(panel, -1) && w.passage(wall[panel].lotag) >= 0)
                        choose(235 - v.depth - distance(m.here, approaches[i].at)/600, approaches[i].at, -1, panel);
                    continue;
                }
                int const n = approaches[i].sprite;
                if (!active(n) || m.avoided(-1, n)) continue;
                auto const kind = w.interest(n);
                if (kind != DoorSwitch)
                {
                    if (!w.card || (kind != Reader && kind != Key)) continue;
                    int const bit = w.card(n);
                    if (!bit || ((p.keys & bit) != 0) != (kind == Reader)) continue;
                }
                Point const at = approaches[i].at;
                if (distance(at, center(n)) > 800 || reserved(w, p, at, n, kind)) continue;
                int const score = kind == Key ? (w.rules == Cooperative ? 270 : 210) : kind == Reader ? 245 : 235;
                if (kind == DoorSwitch && w.passage)
                {
                    int const door = w.passage(sprite[n].lotag);
                    if (door >= 0 && m.visited[door] && m.tick - m.visited[door] < w.hz*40) continue;
                }
                choose(score - v.depth - distance(m.here, at)/600, at, n);
            }
        if (v.depth <= (p.style == Melee ? 22 : 14))
            for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
            {
                if (n == p.sprite || m.avoided(-1, n)) continue;
                Interest kind = w.interest(n);
                // A leader who just used a teleporter can now be in a
                // disconnected part of the level. Still look for a way
                // through when the normal route to them cannot be traced.
                if (kind == Key && w.card && (p.keys & w.card(n))) continue;
                if (kind == Surface && p.air > w.hz*6) continue;
                if (kind == Dive && dive < 0 && m.tick >= m.nextDive)
                {
                    dive = n;
                    diveVia = j;
                }
                if (regroup && kind != Warp && kind != Switch && kind != ShootSwitch &&
                    kind != Surface && kind != Air) continue;
                int value = worth(kind, p);
                if (!value) continue;
                Point at = center(n);
                int d = distance(m.here, at);
                // In an isolated spawn a remote door switch can be
                // the only way out. Search further there, but don't
                // abandon a useful route to open a distant elevator.
                if (kind == ShootSwitch && v.depth <= 3 && d < 7200 && visible(m.here, at))
                    value = 320; // clear the nearby passage before seeking a weapon beyond it
                if (kind == Switch)
                {
                    int const score = value - d/360 - v.depth*2;
                    if (score > switchScore && v.depth <= 8 && d <= 18000)
                    {
                        switchVia = j;
                        switchItem = n;
                        switchScore = score;
                    }
                    continue;
                }
                if (kind == Warp)
                {
                    // A warp can be the only link between two play
                    // areas. Try it after a quiet lap. Landing on the
                    // return pad is not a reason to double back.
                    if (s == m.here.sector || (m.visited[s] && m.tick - m.visited[s] < (regroup ? 8 : 24)*w.hz))
                        continue;
                    value = regroup ? 210 : 92 + explore*(p.style == Melee ? 8 : 16);
                }
                else if (kind != Surface && s == m.here.sector && d < 380 &&
                         (!p.swimming || klabs(m.here.z-at.z) < 3000)) continue;
                // Don't crowd a teammate out of their pickup.
                if (reserved(w, p, at, n, kind)) continue;
                choose(value + (item == n ? 12 : 0) - d/360 - v.depth*2, at, n);
            }
        if (v.depth >= 60) continue;
        for (int i = sector[s].wallptr, end = i+sector[s].wallnum; i < end && tail < (int)ARRAY_SIZE(queue); ++i)
        {
            int next = wall[i].nextsector;
            if ((unsigned)next >= (unsigned)numsectors || bitmap_test(seen, next) ||
                m.avoided(i, -1) || !traversable(w, s, i)) continue;
            // A teammate behind a locked door is not yet a reachable
            // destination. Look for its key on our side first.
            if (w.requiredKeys && (w.requiredKeys(next) & ~p.keys)) continue;
            bitmap_set(seen, next);
            // Don't leave the playable route for a low-value pickup
            // below a balcony. A necessary drop or teleporter is still valid.
            Point const at = middle(i);
            int const drop = getflorzofslope(next, at.x, at.y) - getflorzofslope(s, at.x, at.y);
            int cost = drop <= -w.height && ventAt(at) >= 0 ? 18 : 0;
            if (drop > w.height*3/2 && !softLanding(w, next) && !(w.underwater && w.underwater(next)))
                cost += drop <= 3*w.height ? 80 - 4*explore : 80;
            // Wade through a slime stream if it leads out, but don't
            // walk into one for a small pickup or wander around in it.
            if (w.hurtsFeet && w.hurtsFeet(next) && !w.hurtsFeet(s)) cost += 35;
            queue[tail++] = {next, v.first < 0 ? i : v.first, i, v.depth+1, v.cost+cost, j};
        }
    }
    if (tail == 1 && goal < 0)
    {
        // A temporary detour must not block the *only* way out of
        // a small room. Re-approach the opening from a better angle
        // instead of pushing on a wider, impassable window or wall.
        for (auto &a : m.avoid)
        {
            int const i = a.wall;
            auto const &r = sector[m.here.sector];
            if (i < r.wallptr || i >= r.wallptr+r.wallnum || m.tick >= a.until ||
                !traversable(w, m.here.sector, i)) continue;
            m.portal = i;
            m.goal = middle(i);
            a.wall = -1;
        }
    }
    if (!reached && switchVia >= 0 && switchScore > high && (tail <= 32 || regroup))
    {
        goal = switchVia;
        m.button = -1;
        m.goalItem = switchItem;
        m.goal = center(switchItem);
        m.portal = queue[goal].first;
    }
    else if (!reached && dive >= 0 && ((tail <= 12 && high < 85 && m.tick > w.hz*3) ||
             (regroup && w.underwater && w.underwater(dest.sector))))
    {
        // Follow a diver, or look below a pool with no way out above water.
        goal = diveVia;
        m.button = -1;
        m.goalItem = dive;
        m.goal = center(dive);
        m.portal = queue[goal].first;
    }
    if (!reached) m.commit = m.delay(w.hz, 4100, 3100);

    if (m.portal >= 0 && wall[m.portal].nextsector == m.goal.sector && !clearWalk(w, m.here, m.goal))
        m.preferred = throughGate(w, m, -1);

    // Keep a short lookahead along the chosen path. In a room made of
    // many small sectors, aiming at every seam can send the player back
    // and forth across it. Aim for the farthest clear doorway instead.
    for (int j = goal; j > 0 && queue[j].depth > 1; j = queue[j].parent)
    {
        if (queue[j].depth > 10) continue;
        int const i = queue[j].via;
        Point at = middle(i);
        auto const &a = wall[i], &b = wall[a.point2];
        int const outward = getangle(b.y-a.y, a.x-b.x);
        // A deep drop onto a teleporter has no walkable floor on its
        // far side. Approach the lip on the near side first. Otherwise
        // two long walls bounding the same room can steer us in a circle.
        if (j == goal && active(m.goalItem) && w.interest(m.goalItem) == Warp)
        {
            Point lip = at;
            lip.x -= cosine(outward)/64;
            lip.y -= sine(outward)/64;
            int16_t sec = queue[queue[j].parent].sector;
            updatesector(lip.x, lip.y, &sec);
            lip.sector = sec;
            if (clearWalk(w, m.here, lip))
            {
                lip.z = getflorzofslope(sec, lip.x, lip.y) - w.height;
                m.shortcut = lip;
                break;
            }
        }
        at.x += cosine(outward)/256;
        at.y += sine(outward)/256;
        bool jump = false;
        if (!inside(at.x, at.y, at.sector) || !clearWalk(w, m.here, at, &jump) ||
            (!jump && distance(m.here, at) < 600))
        {
            if (queue[j].depth == 2) m.preferred = throughGate(w, m, i);
            continue;
        }
        at.z = getflorzofslope(at.sector, at.x, at.y) - w.height;
        m.shortcut = at;
        m.jumpAhead = jump;
        break;
    }
}

// A Build room often consists of many little sectors (rugs, patches of
// lighting, a row of stairs). Walk directly across passable seams rather
// than continually turning back to the centre of a doorway. Walk the
// segment in order so an unrelated room above or below cannot get picked.
bool clearWalk(World const &w, Point const &from, Point const &to, bool *jump)
{
    if ((unsigned)to.sector >= (unsigned)numsectors || distance(from, to) > 16000) return false;
    int64_t const dx = to.x-from.x, dy = to.y-from.y;
    int s = from.sector, back = -1;
    double start = 0;
    for (int step = 0; step < 20; ++step)
    {
        int gate = -1;
        double end = 1;
        for (int i = sector[s].wallptr, stop = i+sector[s].wallnum; i < stop; ++i)
        {
            if (i == back) continue;
            auto const &a = wall[i], &b = wall[a.point2];
            int64_t const wx = b.x-a.x, wy = b.y-a.y;
            int64_t const x = a.x-from.x, y = a.y-from.y;
            int64_t const det = dx*wy - dy*wx;
            if (det <= 0) continue;
            int64_t const u = x*dy - y*dx;
            if (u < 0 || u >= det) continue;
            double const t = double(x*wy - y*wx) / det;
            if (t >= start && t < end) { gate = i; end = t; }
        }
        if (gate < 0) return s == to.sector;
        if ((wall[gate].cstat & (1|32)) || !traversable(w, s, gate)) return false;
        int const next = wall[gate].nextsector;
        // A closed sliding panel may be a blocking sprite in the
        // middle of a wide portal. Approach its Use point first.
        if (w.door && w.door(next) == ManualDoor) return false;
        int const x = from.x + int(dx*end), y = from.y + int(dy*end);
        int const rise = getflorzofslope(s, x, y)-getflorzofslope(next, x, y);
        if ((rise > w.height/2 || rise < -w.height) &&
            !(w.underwater && w.underwater(s) && w.underwater(next)))
        {
            // The final edge of a short approach may need a jump.
            // Look across thin strips of trim before a ledge instead
            // of turning to follow each strip along its length.
            if (!jump || next != to.sector || rise <= 0 || rise >= w.height) return false;
            *jump = true;
        }
        if (getflorzofslope(next, x, y)-getceilzofslope(next, x, y) < w.height + w.headroom) return false;
        s = next;
        start = end;
        back = wall[gate].nextwall;
    }
    return false;
}


// Two rooms can share several doors. Choose the most direct passable one
// from the player's side. Large, straight portals allow crossing anywhere
// with room for a player radius on either side.
Point approachGate(Mind &m, World const &w)
{
    int const other = wall[m.portal].nextsector;
    auto const &room = sector[m.here.sector];
    int best = 0x7fffffff;
    Point at;
    for (int i = room.wallptr, end = i+room.wallnum; i < end; ++i)
    {
        auto const &a = wall[i], &b = wall[a.point2];
        if (a.nextsector != other || m.avoided(i, -1) || !traversable(w, m.here.sector, i)) continue;
        Point candidate = middle(i);
        int64_t const dx = b.x-a.x, dy = b.y-a.y;
        int64_t const length2 = dx*dx + dy*dy;
        if (length2 > 3500*3500)
        {
            int k = (int)(((m.here.x-a.x)*dx + (m.here.y-a.y)*dy)*1024/length2);
            k = bound(k, 128, 896);
            candidate.x = a.x + (int)(dx*k/1024);
            candidate.y = a.y + (int)(dy*k/1024);
        }
        int const cost = distance(m.here, candidate) + distance(candidate, m.goal)/3 +
                         (length2 < 640*640 ? 500 : 0) - (i == m.preferred ? 16000 : 0);
        if (cost >= best) continue;
        best = cost;
        m.portal = i;
        at = candidate;
    }
    return at;
}

void shootPanel(World const &w, Player const &p, Mind &m, Command &c, Point const &at)
{
    m.liningUp = true;
    int const d = distance(m.here, at);
    if (p.style == Explosive && p.close >= 0) c.weapon = p.close;
    c.pitch = bound((int)((int64_t)(m.here.z-at.z)*8/(d+1)), -96, 96);
    if (klabs(difference(direction(m.here, at), p.angle)) < 36 && safeShot(w, p, m, at))
        c.fire = (m.tick % (w.hz/2)) < w.hz/5;
}

int climbVent(World const &w, Player const &p, Mind &m, Command &c)
{
    if (m.portal < 0 || p.swimming || m.tick-m.entered > 4*w.hz) return -1;
    Point const lip = middle(m.portal);
    int const n = ventAt(lip);
    if (n < 0 || sector[m.here.sector].floorz - sector[lip.sector].floorz < w.height) return -1;
    Point const panel = center(n);
    int const d = distance(m.here, panel);
    if (d >= 2450) return -1;

    // Get enough room to hit the grate above us. Jump into the
    // middle of the opening once clear, even if its lip is split
    // across several short edges.
    int const heading = direction(m.here, panel);
    int const delta = difference(heading, p.angle);
    m.liningUp = true;
    if (w.interest(n) == Breakable)
    {
        if (visible(m.here, panel)) shootPanel(w, p, m, c, panel);
        if (d < 1480)
        {
            c.forward = -cosine(delta)/26;
            c.right = -sine(delta)/26;
        }
    }
    else
    {
        c.jump = d < 1450;
        c.forward = cosine(delta)/16;
        c.right = sine(delta)/16;
    }
    return heading;
}

bool obstacle(World const &w, Player const &p, Mind &m, Command &c, Point &at)
{
    // Fans can be blocking sprites or masked walls. Firing is still a
    // normal weapon press, with the same line-of-fire checks as combat.
    Point panel;
    if (m.portal >= 0 && (wall[m.portal].cstat & 1) && w.breakable && w.breakable(m.portal))
        panel = at;
    for (int n = headspritesect[m.here.sector]; n >= 0; n = nextspritesect[n])
    {
        if (w.interest(n) != Breakable) continue;
        if ((sprite[n].cstat & CSTAT_SPRITE_ALIGNMENT) == CSTAT_SPRITE_ALIGNMENT_FLOOR) continue;
        Point const a = center(n);
        if (distance(a, at) < 1024 && distance(m.here, a) < 4400) { panel = a; break; }
    }
    if (panel.sector < 0) return false;
    at = panel;
    shootPanel(w, p, m, c, at);
    return true;
}

Point waypoint(Mind &m, World const &w, Player const &p, Command &c, int slot)
{
    if (m.portal < 0) return m.goal;
    if (w.lock)
    {
        int const n = w.lock(slot, m.here.sector, m.portal);
        if (active(n))
        {
            Point const key = center(n);
            m.unlocking = m.portal;
            m.liningUp = distance(m.here, key) < 1600;
            if (distance(m.here, key) < 1260 && klabs(difference(direction(m.here, key), p.angle)) < 48)
            {
                int16_t sec, gate, sp;
                int32_t dist;
                neartag(m.here.x, m.here.y, m.here.z, m.here.sector, p.angle, &sec, &gate, &sp,
                        &dist, 1500, 3, nullptr);
                c.use = sp == n;
            }
            return key;
        }
        // Unlocking the gate is progress even though we are still on
        // the same side of it. Allow a second press to push it open.
        if (m.unlocking == m.portal)
        {
            m.operated = -1;
            m.blocked = 0;
            m.check = m.progress = m.tick + w.hz*2;
            m.nextUse = m.tick + w.hz/5;
            m.commit = m.tick + w.hz*3;
        }
        m.unlocking = -1;
    }
    if (clearWalk(w, m.here, m.goal)) return m.goal;
    if (m.shortcut.sector >= 0)
    {
        int const d = distance(m.here, m.shortcut);
        if (m.jumpAhead && d < 610 && !p.swimming)
        {
            // A jump over several short seams needs a run-up. Jumping
            // under the previous lintel hits the ceiling, and dropping
            // the waypoint on the last seam turns us back from the lip.
            c.jump = true;
            Point landing = m.shortcut;
            int const heading = direction(m.here, landing);
            landing.x += cosine(heading)/48;
            landing.y += sine(heading)/48;
            if (inside(landing.x, landing.y, landing.sector)) return landing;
        }
        if (d > 370 || c.jump) return m.shortcut;
    }
    Point at = approachGate(m, w);
    if ((unsigned)at.sector >= (unsigned)numsectors) { m.route = m.commit = 0; return {}; }
    auto const &a = wall[m.portal], &b = wall[a.point2];
    int normal = getangle(a.y-b.y, b.x-a.x);
    if (!inside(at.x + cosine(normal)/256, at.y + sine(normal)/256, at.sector)) normal += 1024;
    int floor = getflorzofslope(at.sector, at.x, at.y);
    int rise = getflorzofslope(m.here.sector, at.x, at.y)-floor;
    at.z = floor - w.height;
    if (distance(m.here, at) < 1050)
    {
        if (rise > w.height/2) c.jump = true;
        int clearance = floor - getceilzofslope(at.sector, at.x, at.y);
        if (clearance < w.height/2)
            c.use = distance(m.here, at) < 840 && klabs(difference(direction(m.here, at), p.angle)) < 180;
        else if (clearance < w.height + w.headroom && !p.swimming)
        {
            // A soldier's eye can fit under a lintel while the top of
            // the head still hits it. At a raised sill fully crouching
            // can also put the eye too low for the step. Ease off the
            // crouch key as soon as the head is clear in that case.
            int const lintel = floor - clearance + w.headroom;
            c.crouch = rise <= 256 || !w.headroom || m.here.z < lintel + 512;
        }
    }
    // A swinging door may occupy narrow sectors just in front of
    // the portal. Unlocking it and pushing it open are separate actions.
    if (w.door && distance(m.here, at) < 1400 && klabs(difference(direction(m.here, at), p.angle)) < 185)
    {
        int16_t sec, gate, sp;
        int32_t dist;
        neartag(m.here.x, m.here.y, m.here.z, m.here.sector, p.angle, &sec, &gate, &sp, &dist,
                1000, 3, nullptr);
        if (sec >= 0 && w.door(sec) == ManualDoor && m.tick >= m.nextUse)
        {
            c.use = true;
            m.swingUntil = m.tick + w.hz/3;
            m.commit = m.tick + 3*w.hz;
        }
    }
    if (obstacle(w, p, m, c, at)) return at;
    at.x += cosine(normal)/40;
    at.y += sine(normal)/40;
    return at;
}


// Step across a missile's path, even if we are looking sideways at it.
// Once committed, finish the sidestep instead of reversing as the missile
// passes. Don't react to shots hidden on the other side of a wall.
void dodge(World const &w, Player const &p, Mind &m, Command &c)
{
    if (m.tick >= m.evadeUntil)
    {
        if (m.tick % (1+w.hz/25) != 0) return;
        int closest = 5500, evade = -1;
        auto scan = [&](int room)
        {
            for (int n = headspritesect[room]; n >= 0; n = nextspritesect[n])
            {
                auto const &s = sprite[n];
                int const x = m.here.x-s.x, y = m.here.y-s.y;
                int const d = distance(m.here, {s.x, s.y, s.z, room});
                if (d >= closest) continue;
                Interest const kind = w.interest(n);
                if (kind == Tripwire)
                {
                    // Jump over a low beam. When dropping past a mine,
                    // keep the sideways speed needed to clear the beam
                    // before landing, even if the route turns here.
                    if (d > 1800 || p.swimming || m.here.z < s.z-w.height*4 || m.here.z > s.z+w.height/2 ||
                        !visible(m.here, {s.x, s.y, s.z, room})) continue;
                    int const along = dmulscale14(x, cosine(s.ang), y, sine(s.ang));
                    int const side = dmulscale14(y, cosine(s.ang), -x, sine(s.ang));
                    int const speed = dmulscale14(m.motion.y, cosine(s.ang), -m.motion.x, sine(s.ang));
                    if (along < -50 || klabs(side) > 1180 || side*speed > 0 || klabs(speed) < 20) continue;
                    if (s.z-m.here.z < w.height) c.jump = true;
                    closest = d;
                    evade = (s.ang + (speed > 0 ? 512 : -512)) & 2047;
                    continue;
                }
                if (kind == FallingBomb)
                {
                    // The whistle warns of a vertical drop while the bomb
                    // is still well above eye level. Move clear of the
                    // landing point if it's on the same accessible floor.
                    if (d > 4200 || klabs(getflorzofslope(room, s.x, s.y)-m.here.z) > w.height*2 ||
                        !visible(m.here, {s.x, s.y, m.here.z, room})) continue;
                    closest = d;
                    evade = getangle(x, y);
                    continue;
                }
                if (klabs(s.z-m.here.z) > w.height*3/2) continue;
                if (kind == Blast)
                {
                    // A grenade may have stopped or bounced. Move away
                    // from the blast itself, even if it is our own. Include
                    // a short braking distance before the danger zone.
                    int const radius = w.propRadius ? w.propRadius(n) : 0;
                    if (d > (radius > 0 ? radius : w.blastClearance)+1280 ||
                        (d > 1800 && klabs(difference(getangle(-x, -y), p.angle)) > 512) ||
                        !visible(m.here, {s.x, s.y, s.z, room})) continue;
                    closest = d;
                    evade = getangle(x, y);
                    continue;
                }
                if (kind != Projectile || s.owner == p.sprite || klabs(s.z-m.here.z) > w.height) continue;
                if (dmulscale14(x, cosine(s.ang), y, sine(s.ang)) <= 0) continue;
                int const offset = dmulscale14(y, cosine(s.ang), -x, sine(s.ang));
                if (klabs(offset) >= 640 || klabs(difference(getangle(-x, -y), p.angle)) > 495 ||
                    !visible(m.here, {s.x, s.y, s.z, room})) continue;
                closest = d;
                evade = (s.ang + (offset < 0 ? -512 : 512)) & 2047;
            }
        };
        scan(m.here.sector);
        auto const &room = sector[m.here.sector];
        int prev = -1;
        for (int i = room.wallptr, end = i+room.wallnum; i < end; ++i)
        {
            int const next = wall[i].nextsector;
            if (next != prev && (unsigned)next < (unsigned)numsectors && distance(m.here, middle(i)) < closest)
                scan(next);
            prev = next;
        }
        if (evade < 0) return;
        m.evade = evade;
        m.evadeUntil = m.delay(w.hz, 145, 145);
        m.pause = 0;
    }
    int const delta = difference(m.evade, p.angle);
    c.forward = bound(c.forward/3 + cosine(delta)/16, -1024, 1024);
    c.right = bound(c.right/3 + sine(delta)/16, -1024, 1024);
    c.crouch = false;
}

// Sidestep onto a medkit or gun while keeping the opponent in view.
// In a fight, consider only supplies within one short, clear run. The
// longer routes (stairs, doors, etc.) are for when we break contact.
bool resupply(World const &w, Player const &p, Mind &m, Command &c)
{
    bool const hurt = p.health < 48 && !p.healing;
    bool const armed = p.style != Melee && p.style != Pistol;
    if (!hurt && armed && !p.needsCharge) return false;
    if (m.tick >= m.nextSupply)
    {
        m.nextSupply = m.delay(w.hz, 370, 220);
        m.supply = -1;
        int best = 0;
        // A visible gun across two strips of lighting is just as close
        // as one in this sector. Search a small area around us. Validate
        // a straight run to the actual pickup before leaving the fight.
        constexpr int reach = 4800;
        int rooms[32] = {m.here.sector};
        int count = 1;
        uint8_t seen[bitmap_size(MAXSECTORS)] = {};
        bitmap_set(seen, m.here.sector);
        for (int j = 0; j < count; ++j)
        {
            int const s = rooms[j];
            for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
            {
                Interest const kind = w.interest(n);
                bool const useful = (kind == Health && hurt) || (kind == Weapon && !armed) ||
                                    (kind == Charge && p.needsCharge);
                if (!useful || m.avoided(-1, n)) continue;
                Point const at = center(n);
                int const d = distance(m.here, at);
                int const score = worth(kind, p) - d/48;
                if (score <= best || d < 380 || d > reach || reserved(w, p, at, n, kind) ||
                    !visible(m.here, at) || !clearWalk(w, m.here, at)) continue;
                m.supply = n;
                best = score;
            }
            auto const &room = sector[s];
            for (int i = room.wallptr, end = i+room.wallnum; i < end && count < (int)ARRAY_SIZE(rooms); ++i)
            {
                auto const &a = wall[i], &b = wall[a.point2];
                int const next = a.nextsector;
                if ((unsigned)next >= (unsigned)numsectors || bitmap_test(seen, next) || (a.cstat & (1|32))) continue;
                if ((a.x < m.here.x-reach && b.x < m.here.x-reach) || (a.x > m.here.x+reach && b.x > m.here.x+reach) ||
                    (a.y < m.here.y-reach && b.y < m.here.y-reach) || (a.y > m.here.y+reach && b.y > m.here.y+reach))
                    continue;
                bitmap_set(seen, next);
                rooms[count++] = next;
            }
        }
    }
    if (!active(m.supply)) return false;
    Interest const kind = w.interest(m.supply);
    if (kind != Health && kind != Weapon && !(kind == Charge && p.needsCharge)) return false;
    Point const at = center(m.supply);
    if (distance(m.here, at) < 380 || m.blocked > w.hz/4 || reserved(w, p, at, m.supply, kind))
    {
        m.skip(-1, m.supply, 6*w.hz);
        m.supply = -1;
        return false;
    }
    int const delta = difference(direction(m.here, at), p.angle);
    c.forward = cosine(delta)/16;
    c.right = sine(delta)/16;
    c.jump = c.crouch = false;
    return true;
}

// Spread across the approach to the same target. In particular, if a
// teammate is a little to our right, break left instead of repeatedly
// strafing across their line of fire. Pick a side once per strafe.
bool openStep(World const &w, Point from, int angle)
{
    Point step = from;
    step.x += cosine(angle)/16;
    step.y += sine(angle)/16;
    int16_t sec = step.sector;
    updatesector(step.x, step.y, &sec);
    step.sector = sec;
    return clearWalk(w, from, step);
}

int firingLane(World const &w, Player const &p, Mind const &m)
{
    if (w.rules == Deathmatch || p.style == Melee) return 0;
    int const angle = direction(m.here, m.last);
    int best = 4300, side = 0;
    for (auto const &ally : w.players)
    {
        if (ally.sprite == p.sprite || !alive(ally) || !allied(w, p, ally)) continue;
        Point const a = eye(ally);
        int const d = distance(m.here, a);
        if (d >= best || klabs(a.z-m.here.z) > w.height) continue;
        int const across = dmulscale14(a.y-m.here.y, cosine(angle), m.here.x-a.x, sine(angle));
        if (klabs(across) > 1400 || !visible(m.here, a)) continue;
        best = d;
        side = across ? (across > 0 ? -1 : 1) : (ally.sprite > p.sprite ? -1 : 1);
    }
    return side && openStep(w, m.here, angle + side*512) ? side : 0;
}

// Leave room for a person to walk through a doorway or fire past us.
// Move away from their crosshair without turning away from our target.
void giveRoom(World const &w, Player const &p, Mind &m, Command &c)
{
    if (w.rules == Deathmatch || p.swimming || c.jump || c.use || m.blocked) return;
    for (auto const &a : w.players)
    {
        if (!a.human || !alive(a) || !allied(w, p, a) || klabs(m.here.z-a.eyeZ) > w.height) continue;
        Point const other = eye(a);
        int const dx = m.here.x-other.x, dy = m.here.y-other.y;
        int const along = dmulscale14(dx, cosine(a.angle), dy, sine(a.angle));
        if (along <= 0 || along > (a.firing ? 3000 : 930)) continue;
        int const across = dmulscale14(dy, cosine(a.angle), -dx, sine(a.angle));
        if (klabs(across) > 540 || !visible(m.here, other)) continue;
        int const side = across < 0 ? -512 : 512;
        int angle = a.angle+side;
        if (!openStep(w, m.here, angle))
        {
            // In a narrow corridor keep going forward. Don't cross the shot.
            angle = a.angle;
            if (along > 930 || !openStep(w, m.here, angle)) continue;
        }
        m.pause = 0;
        c.forward = cosine(angle-p.angle)/16;
        c.right = sine(angle-p.angle)/16;
        return;
    }
}

// Make a deliberate weapon choice while lining up a shot or between
// bursts. A player running across the threshold cannot make us change
// back on every tick. An unsafe rocket at close range still takes priority.
int chooseWeapon(World const &w, Player const &p, Mind &m)
{
    if (m.tick < m.nextChoice || m.tick < m.nextSwitch || m.tick < m.ready ||
        p.firing || p.weaponBusy || m.pressed || p.style == Melee || p.style == Explosive) return -1;

    int const d = distance(m.here, m.last);
    int choice = -1;
    if (d > 1000 && d < 3800 && p.shortWeapon >= 0)
        choice = p.shortWeapon;
    else if (d > 5400 && p.longWeapon >= 0 &&
             klabs(difference(direction(m.here, m.last), p.angle)) < 100)
    {
        if (p.longExplosive)
        {
            Player launcher = p;
            launcher.style = Explosive;
            if (!safeShot(w, launcher, m, m.last)) return -1;
        }
        choice = p.longWeapon;
    }
    if (choice >= 0)
        m.nextChoice = m.delay(w.hz, 3200, 1750);
    return choice;
}

void aimAndShoot(World const &w, Player const &p, Mind &m, Command &c, Point const &aim, bool fetching)
{
    int const d = distance(m.here, m.last);
    bool const close = p.style == Explosive && d < w.blastClearance+350;
    bool const melee = p.style == Melee;
    int const turn = difference(direction(m.here, aim), p.angle);
    if (p.style == Explosive && p.close >= 0 &&
        (close || blastNearAlly(w, p, m.last, w.blastClearance) ||
         blastNearAlly(w, p, aim, w.blastClearance)))
        c.weapon = p.close;
    else if (c.weapon < 0 && !fetching) c.weapon = chooseWeapon(w, p, m);
    c.pitch = bound((int)((int64_t)(m.here.z-aim.z)*8/(d+1)), -100, 100);

    // Keep a burst going through a small tracking correction. Starting
    // a shot still needs a tighter aim, and every shot checks the lane.
    int const follow = m.pressed && m.tick < m.held && !melee && p.style != Explosive ?
        (p.style == Automatic ? 42 : 29) : 0;
    int const tolerance = (melee ? 130 : p.style == Shotgun ? 35 : 16) + 54000/(d+400) + follow;
    if (m.tick < m.ready || c.weapon >= 0 || klabs(turn) > tolerance) return;
    if (!safeShot(w, p, m, aim))
    {
        // Open a new firing lane around a teammate or a dangerous prop.
        if (!melee && !fetching && !close && !c.right)
        {
            m.pause = 0;
            m.sidestep = m.roll(2) ? 1 : -1;
            m.sidetime = m.delay(w.hz, 240, 235);
            c.right = m.sidestep*960;
        }
        return;
    }
    c.target = m.target;
    if (m.tick >= m.nextShot)
    {
        // Trigger times are measured in real time, independent of this
        // game's tick rate. Automatic weapons stay down through longer runs.
        // The sampled Dukematches have a median six-tick press at 30 Hz.
        // Team games have slightly longer presses and longer gaps. Leave
        // time between bursts to check a teammate's line of movement.
        bool const sustained = p.style == Automatic || melee ||
            ((p.style == Pistol || p.style == Missile) && m.roll(4-m.pace) == 0);
        int const length = sustained ? 320 : w.rules == Deathmatch ? 125 : 165;
        int const gap = sustained ? 140 : w.rules == Deathmatch ? 140 : 415;
        m.held = m.delay(w.hz, length, sustained ? 1040 : 210);
        m.nextShot = m.held + (m.delay(w.hz, gap, w.rules == Deathmatch ? 220 : 420) - m.tick);
    }
    c.fire = m.tick < m.held;
}

void combat(World const &w, Player const &p, Mind &m, Command &c, Point const &aim)
{
    int const d = distance(m.here, m.last);
    bool const close = p.style == Explosive && d < w.blastClearance+350;
    bool const melee = p.style == Melee;
    int ideal = melee ? p.range/2 : p.style == Shotgun ? 1700 : p.style == Explosive ? 4800 : 3100;
    if (!melee) ideal += (p.health < 30 ? 2300 : 0) - m.pace*350;
    if (m.tick >= m.sidetime)
    {
        m.sidetime = m.delay(w.hz, 155, 415);
        int const lane = firingLane(w, p, m);
        if (lane) m.sidestep = lane;
        else if (!m.roll(melee ? 4 : 9)) m.sidestep = 0;
        else m.sidestep = m.sidestep ? -m.sidestep : (m.roll(2) ? 1 : -1);
        m.advance = d > ideal+120 ? 1024 : d < ideal-120 ? -1024 : 0;
        if (!melee && m.roll(9) == 0) m.duck = m.delay(w.hz, 130, 280);
        if (!melee && m.roll(w.rules == TeamDeathmatch ? 6 : 8) == 0) c.jump = true;
        // Briefly settle on a distant target at the end of a strafe.
        // Do not stand still in melee range or while backing off hurt.
        if (!lane && !melee && d > 2600 && d > ideal-700 && m.tick >= m.nextPause && m.roll(2+m.pace) == 0)
        {
            m.pause = m.delay(w.hz, 230, 380);
            m.nextPause = m.pause + w.hz;
        }
    }
    int const turn = difference(direction(m.here, aim), p.angle);
    if (melee)
    {
        // Cut inside a moving opponent's turn. A constant forward press
        // while turning makes two players orbit each other indefinitely,
        // especially in water. Brake at striking distance.
        int const t = w.hz/8;
        Point intercept = m.last;
        intercept.x += bound((m.velocity.x - m.motion.x)*t, -900, 900);
        intercept.y += bound((m.velocity.y - m.motion.y)*t, -900, 900);
        int const delta = difference(direction(m.here, intercept), p.angle);
        int const speed = bound(distance(m.here, intercept) - p.range/3, 0, 1024);
        c.forward = cosine(delta)*speed/16384;
        c.right = sine(delta)*speed/16384;
        if (d < p.range*3/4) c.right = m.sidestep*380;
    }
    else
    {
        // Hold the diagonal through a short strafe instead of reversing
        // direction at every small change to the opponent's distance.
        c.forward = d > ideal+1100 ? 1024 : d < ideal-1100 ? -1024 : m.advance;
        if (klabs(turn) > 400) c.forward = 0;
        c.right = m.sidestep*1024;
    }
    c.crouch = m.tick < m.duck;
    bool const fetching = !p.swimming && resupply(w, p, m, c);
    bool const pressured = fetching || melee || d < 2300 || close || p.health < 38 || p.swimming;
    if (pressured) m.pause = 0;
    if (m.tick < m.pause)
    {
        c.forward = c.right = 0;
        c.jump = false;
    }
    aimAndShoot(w, p, m, c, aim, fetching);
    // In co-op, cover the advance from a clear line of fire. Settle
    // through one burst instead of weaving back through the squad.
    if (w.rules == Cooperative && !pressured && !c.jump && c.fire && !m.pressed &&
        m.tick >= m.nextPause)
    {
        m.pause = bound(m.held, m.tick+w.hz/3, m.tick+w.hz);
        m.nextPause = m.pause+w.hz/2;
        c.forward = c.right = 0;
    }
    // Keep strafing, but don't rush straight into the blast during
    // windup or when a rocket could hit a nearer obstacle.
    if (p.style == Explosive && !fetching && (c.fire || m.pressed || p.firing) && c.forward > 0)
        c.forward = 0;
}

Point leader(World const &w, Player const &p, Mind &m, int slot)
{
    int best = 0x7fffffff, lead = -1;
    bool first = true, escort = false;
    for (int i = 0; i < NNB_MAX_SLOTS; ++i)
    {
        auto const &a = w.players[i];
        if (a.sprite == p.sprite || !alive(a) || !allied(w, p, a)) continue;
        bool const moving = m.tick < m.activeUntil[i];
        if (w.rules == TeamDeathmatch && !moving) continue;
        // Don't form a ring of bots each waiting for the next one.
        if (!a.human)
        {
            escort = true;
            if (i > slot) continue;
            first = false;
        }
        // Follow a person exploring the level ahead of one waiting at
        // spawn. A nearby player still takes priority over a distant one.
        int score = distance(eye(a), m.here) + (a.human ? 0 : 1000000) + (moving ? 0 : 12000);
        if (score < best) { best = score; lead = i; }
    }
    if (lead < 0) return {};
    Point const target = eye(w.players[lead]);
    // If the party stays in one area, one bot checks the rooms ahead
    // while another guards the player. Strafing and firing in the same
    // room are different from moving on. Regroup as soon as the player
    // leaves the area, when hurt or before wandering out of earshot.
    if (w.rules == Cooperative && first && escort && p.health >= 50)
    {
        if (lead != m.guide || distance(target, m.rally) > 5400 || klabs(target.z-m.rally.z) > w.height*2)
        {
            m.guide = lead;
            m.rally = target;
            m.arrived = m.tick;
        }
        int const d = distance(m.here, target);
        if (d < 18000 && m.tick - m.arrived >= w.hz*7)
        {
            if (!m.scouting && m.tick >= m.nextScout && d < 3600)
            {
                m.scouting = m.tick + 12*w.hz;
                m.route = m.commit = 0;
            }
            if (m.tick < m.scouting) return {};
        }
    }
    if (m.scouting)
    {
        // Finish regrouping before setting off again. A single distance
        // threshold made the scout reverse direction on every crossing.
        m.scouting = 0;
        m.nextScout = m.tick + 9*w.hz;
        m.commit = m.route = 0;
    }
    return target;
}

// Duke and Redneck use a smaller wall distance than the collision
// radius of their player sprite. A wider probe starting in a corner can
// already overlap both walls, so every direction looks blocked.
int wallDistance(World const &w, Player const &p)
{
    return w.wallDistance > 0 ? w.wallDistance : sprite[p.sprite].clipdist*4;
}

// On a concave floor the next doorway can be on the other side of a
// corner. Probe a short move with normal collision on a copy
// of the view position. Never move a sprite or turn off its blocking bit.
Point aroundCorner(World const &w, Player const &p, Mind &m, Point at)
{
    if (m.tick < m.detourUntil && m.detour.sector >= 0 && distance(m.here, m.detour) > 320)
        return m.detour;
    int const d = distance(m.here, at);
    if (m.tick < m.probe || d < 550 || p.swimming) return at;
    m.probe = m.tick + w.hz/8;
    // Leave moving players to combat and giveRoom(). Once blocked,
    // also probe for solid props such as lamps or statues.
    auto panelIn = [](int s) {
        for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
            if ((sprite[n].cstat & (CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_ALIGNMENT)) ==
                (CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_ALIGNMENT_WALL)) return true;
        return false;
    };
    int const next = m.portal >= 0 ? wall[m.portal].nextsector : -1;
    int const mask = m.blocked || panelIn(m.here.sector) || ((unsigned)next < (unsigned)numsectors && panelIn(next)) ? CLIPMASK0 : 1;
    int len = bound(d, 650, 1680);
    int const heading = direction(m.here, at);
    int best = 0;
    Point step;
    bool panel = false;
    for (int offset : {0, 205, -205, 376, -376, 500, -500, 645, -645})
    {
        if (klabs(offset) > 500 && !panel) break;
        int angle = heading+offset;
        vec3_t pos = { m.here.x, m.here.y, m.here.z };
        int16_t sec = m.here.sector;
        int hit = clipmove(&pos, &sec, len*cosine(angle), len*sine(angle),
                           wallDistance(w, p), 4<<8, w.height/2, mask);
        Point const to = {pos.x, pos.y, pos.z, sec};
        int const travel = distance(m.here, to);
        if (!offset && (!hit || travel > len*3/4)) return at;
        // A freestanding wall sprite can have supports at both ends,
        // and a swinging door can still block the approach when open.
        // Back off and clear the whole obstacle in one run.
        if (!offset && (hit & 0xc000) == 0xc000)
            panel = (sprite[hit & 0x3fff].cstat & CSTAT_SPRITE_ALIGNMENT) == CSTAT_SPRITE_ALIGNMENT_WALL;
        if (!offset && w.door && (hit & 0xc000) == 0x8000)
        {
            int const obstacle = wall[hit & 0x3fff].nextsector;
            panel = (unsigned)obstacle < (unsigned)numsectors && w.door(obstacle) == DoorPanel;
        }
        if (panel) len = 2350;
        if (sec < 0 || travel < 460 || (w.danger && w.danger(sec)) ||
            getflorzofslope(sec, pos.x, pos.y)-m.here.z > w.height*4) continue;
        int score = travel + (d-distance(at, to))*2 - klabs(offset);
        if (panel)
        {
            if (!clearWalk(w, m.here, to)) continue;
            score = travel + (d-distance(at, to))/2;
            if (clearWalk(w, to, at)) score += len;
        }
        if (score > best)
        {
            best = score;
            step = to;
        }
    }
    if (step.sector < 0) return at;
    m.detour = step;
    m.roundingPanel = panel;
    m.probe = m.detourUntil = m.tick + (panel ? w.hz*2/3 : w.hz/3);
    return step;
}


// Remember a rough sound location. Never turn sound into a target or
// continue following a silent opponent through walls. Allies can also
// call out a room in which they have just made visual contact.
void listen(World const &w, Player const &p, Mind &m)
{
    if (m.tick < m.listen) return;
    m.listen = m.delay(w.hz, 200, 125);
    int best = 0x7fffffff;
    for (int i = 0; i < NNB_MAX_SLOTS; ++i)
    {
        auto const &other = w.players[i];
        if (other.sprite == p.sprite || !alive(other)) { m.sample[i] = {}; continue; }
        auto const pos = eye(other);
        auto const prev = m.sample[i];
        m.sample[i] = pos;
        int d = distance(m.here, pos);
        Point noise;
        if (allied(w, p, other))
        {
            if (other.firing || prev.sector < 0 || distance(prev, pos) > 300)
                m.activeUntil[i] = m.tick + w.hz*2;
            auto const &mate = minds[i];
            if (d > 20000) continue;
            if (other.human)
            {
                if (!other.firing) continue;
                // A friendly muzzle flash tells us where to look. Running
                // to the muzzle itself blocks the player's line of fire.
                if (d < 5200 && visible(m.here, pos))
                {
                    m.support = other.angle;
                    m.supportUntil = m.tick + w.hz/2;
                    continue;
                }
                if (w.rules == Cooperative) continue; // regroup via the leader
                noise = pos;
            }
            else
            {
                if (!mate.born || mate.tick - mate.seen > w.hz) continue;
                noise = mate.last;
            }
        }
        else
        {
            if (other.firing) d -= 10500;
            else if (prev.sector < 0 || distance(prev, pos) < 280 ||
                     klabs(pos.z - m.here.z) > w.height*3/2) continue;
            if (d > 10000) continue;
            noise = pos;
            noise.x += m.roll(641)-320;
            noise.y += m.roll(641)-320;
            if (!inside(noise.x, noise.y, noise.sector)) noise = pos;
        }
        if (d >= best) continue;
        best = d;
        if (m.heard.sector != noise.sector) m.route = 0;
        m.heard = noise;
        m.quiet = m.delay(w.hz, 2300, 1300);
    }
}

// Don't spend a whole life brawling at a common spawn. Run for a
// weapon, or break contact for a medkit when badly hurt. Give up if
// somebody gets there first or the route stops making progress.
bool seekSupplies(World const &w, Player const &p, Mind &m)
{
    bool const wounded = p.health < 30 && !p.healing;
    bool const unarmed = p.style == Melee && p.upgrade < 0 && w.rules != Cooperative;
    if (p.air >= 0 && p.air <= w.hz*6)
    {
        // When oxygen runs short, break off and go for a tank or a
        // breathable surface. Recheck after a switch opens a new path.
        auto breathing = [&]() {
            if (!active(m.goalItem)) return false;
            auto const kind = w.interest(m.goalItem);
            return kind == Air || kind == Surface;
        };
        if (!breathing() && m.tick >= m.provisionUntil)
        {
            m.provisionUntil = m.tick+w.hz;
            m.commit = 0;
            plan(w, p, m, {}, false);
        }
        return breathing();
    }
    if (p.swimming || (!unarmed && !wounded)) return false;
    // On maps with a single start, everyone may spawn in the same
    // melee. Some players make a break for the next room instead of
    // repeatedly trading blows on the spawn point.
    if (unarmed && m.tick == 1 && m.pace <= 0)
    {
        int nearby = 0;
        for (auto const &other : w.players)
            if (other.sprite != p.sprite && alive(other) && !allied(w, p, other) &&
                canPickOut(m, other) && distance(m.here, eye(other)) < 1300 && visible(m.here, eye(other))) ++nearby;
        if (nearby >= 2 && (m.pace < 0 || m.roll(2))) m.spreadUntil = m.delay(w.hz, 7300, 4200);
    }
    auto wanted = [&]()
    {
        if (!active(m.goalItem)) return false;
        Interest const item = w.interest(m.goalItem);
        return (wounded && item == Health) || (unarmed && item == Weapon);
    };
    if (m.tick >= m.nextProvision || (wounded && m.health >= 30))
    {
        m.nextProvision = m.delay(w.hz, 9000, 3300);
        m.commit = 0;
        plan(w, p, m, {}, false);
        if (wanted())
            m.provisionUntil = m.commit = m.tick + w.hz*8;
    }
    return (unarmed && m.tick < m.spreadUntil) || (m.tick < m.provisionUntil && wanted());
}

// Take the longest straight run over the next few steps. Test with
// the real hull and live floor heights immediately before using each
// segment, so a newly closed passage cancels the detour.
Point nextBend(World const &w, Player const &p, Mind &m)
{
    for (int n = bound(m.remaining-12, 0, m.remaining); n < m.remaining; ++n)
    {
        Point to = {m.path[n].x, m.path[n].y};
        if (distance(m.here, to) < 210) continue;
        int16_t sec = m.here.sector;
        updatesector(to.x, to.y, &sec);
        to.sector = sec;
        if (sec < 0 || (w.hurtsFeet && w.hurtsFeet(sec) && !w.hurtsFeet(m.here.sector)) ||
            !clearWalk(w, m.here, to)) continue;
        vec3_t pos = {m.here.x, m.here.y, m.here.z};
        sec = m.here.sector;
        if (!clipmove(&pos, &sec, (to.x-pos.x)*16384, (to.y-pos.y)*16384,
                      wallDistance(w, p), 4<<8, w.height/2, CLIPMASK0))
        {
            m.remaining = n;
            return to;
        }
    }
    return {};
}

// Some large rooms are winding trenches or contain rows of pillars. A
// sector route gives the right exit but no directions within the room.
// When short probes don't get us out, flood a small patch of walkable
// floor around the player. Rebuild on demand so moving walls are current.
Point bend(World const &w, Player const &p, Mind &m, Point const &at)
{
    m.remaining = 0;
    if (at.sector < 0 || distance(m.here, at) < 820) return {};
    constexpr int width = 49, count = width*width, start = count/2;
    uint16_t parent[count] = {}, queue[count] = {start};
    int const radius = bound(wallDistance(w, p), 136, 240);
    int const step = radius*2;
    int const x0 = m.here.x - width/2*step, y0 = m.here.y - width/2*step;
    auto point = [=](int n) { return Point{x0+n%width*step, y0+n/width*step, 0, -1}; };

    // Include neighbouring floor detail. Treat the outer edges as walls,
    // so stacked rooms and remote parts of the level never enter the grid.
    int rooms[32] = {m.here.sector}, total = 1;
    uint8_t open[bitmap_size(MAXSECTORS)] = {};
    bitmap_set(open, m.here.sector);
    for (int j = 0; j < total; ++j)
    {
        auto const &room = sector[rooms[j]];
        for (int i = room.wallptr; i < room.wallptr+room.wallnum && total < (int)ARRAY_SIZE(rooms); ++i)
        {
            auto const &a = wall[i], &b = wall[a.point2];
            int const next = a.nextsector;
            if ((unsigned)next >= (unsigned)numsectors || bitmap_test(open, next) ||
                (a.cstat & (1|32)) ||
                (room.floorz != sector[next].floorz &&
                 (next != w.objective.sector || klabs(room.floorz-sector[next].floorz) > w.height/4)) ||
                (w.hurtsFeet && w.hurtsFeet(next) && !w.hurtsFeet(m.here.sector)) ||
                (a.x < x0 && b.x < x0) || (a.x > x0+width*step && b.x > x0+width*step) ||
                (a.y < y0 && b.y < y0) || (a.y > y0+width*step && b.y > y0+width*step) ||
                !traversable(w, rooms[j], i)) continue;
            bitmap_set(open, next);
            rooms[total++] = next;
        }
    }
    for (int r = 0; r < total; ++r)
    {
        auto const &s = sector[rooms[r]];
        for (int i = s.wallptr; i < s.wallptr+s.wallnum; ++i)
        {
            auto const &a = wall[i], &b = wall[a.point2];
            if ((unsigned)a.nextsector < (unsigned)numsectors && bitmap_test(open, a.nextsector)
                && !(a.cstat & (1|32))) continue;
            int const left = bound(((a.x<b.x ? a.x : b.x)-x0+radius)/step, 0, width-1);
            int const top = bound(((a.y<b.y ? a.y : b.y)-y0+radius)/step, 0, width-1);
            int const right = bound(((a.x>b.x ? a.x : b.x)-x0+radius)/step, 0, width-1);
            int const bottom = bound(((a.y>b.y ? a.y : b.y)-y0+radius)/step, 0, width-1);
            for (int y = top; y <= bottom; ++y)
                for (int x = left; x <= right; ++x)
                    if (clipinsideboxline(x0+x*step, y0+y*step, a.x, a.y, b.x, b.y, radius))
                        parent[y*width+x] = UINT16_MAX;
        }
    }

    // A monitor can be in a shallow recess one small step up from
    // the room. Even a short detour around its partition is worthwhile.
    int const gain = at.sector == w.objective.sector ? radius : step*2;
    int tail = 1, best = start, cost = distance(m.here, at) - gain;
    parent[start] = UINT16_MAX;
    for (int j = 0; j < tail; ++j)
    {
        int const n = queue[j], d = distance(point(n), at);
        if (d < cost) { cost = d; best = n; }
        if (n < width || n >= count-width || !((n+1)%width) || !(n%width)) continue;
        for (int k : {n-1, n+1, n-width, n+width})
            if (!parent[k]) { parent[k] = n; queue[tail++] = k; }
    }

    // Reuse the queue to retrace the path in reverse order. Keep the
    // part closest to us, so the next waypoint is always at the end.
    int cells = 0;
    for (int n = best; n != start; n = parent[n]) queue[cells++] = n;
    m.remaining = bound(cells, 0, (int)ARRAY_SIZE(m.path));
    for (int i = 0; i < m.remaining; ++i)
    {
        Point const q = point(queue[cells-m.remaining+i]);
        m.path[i] = {q.x, q.y};
    }
    return nextBend(w, p, m);
}

// Where changes in elevation make a flat grid unsuitable, look for a
// run into open space. Include directions away from the destination.
Point seekSpace(World const &w, Player const &p, Mind const &m, Point const &at)
{
    Point result;
    int best = 0;
    for (int i = 0; i < 16; ++i)
    {
        int const angle = p.angle + i*128;
        vec3_t pos = {m.here.x, m.here.y, m.here.z};
        int16_t sec = m.here.sector;
        clipmove(&pos, &sec, 4200*cosine(angle), 4200*sine(angle),
                 wallDistance(w, p), 4<<8, w.height/2, 1);
        Point const to = {pos.x, pos.y, pos.z, sec};
        int const length = distance(m.here, to);
        if (sec < 0 || length < 1650 || (w.hurtsFeet && w.hurtsFeet(sec)) ||
            !clearWalk(w, m.here, to)) continue;
        int score = length*2;
        if (at.sector >= 0)
            score += distance(m.here, at)-distance(to, at) + (clearWalk(w, to, at) ? 2500 : 0);
        if (score <= best) continue;
        best = score;
        result = to;
    }
    if (result.sector >= 0) return result;

    // In a narrow dogleg there may be no long run in any direction.
    // Aim just past an inside corner of this room or the next one.
    // Stay a player radius clear of both walls as the corridor turns.
    int const next = m.portal >= 0 ? wall[m.portal].nextsector : -1;
    for (int s : {m.here.sector, next})
    {
        if ((unsigned)s >= (unsigned)numsectors) continue;
        auto const &r = sector[s];
        for (int i = r.wallptr; i < r.wallptr+r.wallnum; ++i)
        {
            auto const &a = wall[i], &b = wall[a.point2], &z = wall[b.point2];
            if (a.nextsector >= 0 || b.nextsector >= 0 ||
                klabs(b.x-m.here.x)+klabs(b.y-m.here.y) > 2500) continue;
            if ((int64_t)(b.x-a.x)*(z.y-b.y) >= (int64_t)(b.y-a.y)*(z.x-b.x)) continue;
            int const in = getangle(a.y-b.y, b.x-a.x);
            int const out = getangle(b.y-z.y, z.x-b.x);
            Point const corner = {b.x+(cosine(in)+cosine(out))/64,
                                  b.y+(sine(in)+sine(out))/64, m.here.z, s};
            int const length = distance(m.here, corner);
            if (length < 510 || length <= best || !inside(corner.x, corner.y, s) ||
                !clearWalk(w, m.here, corner)) continue;
            result = corner;
            best = length;
        }
    }
    return result;
}

// A player can move between several small sectors without getting around
// the corner of a building. Track progress in world space across portals.
int findRoom(World const &w, Player const &p, Mind &m, Command &c)
{
    if (p.swimming || m.tick < m.swingUntil || m.tick-m.seen < w.hz)
    {
        m.confined = {};
        m.bypassUntil = 0;
        return -1;
    }
    if (m.confined.sector < 0 || distance(m.here, m.confined) > 2050 ||
        klabs(m.here.z-m.confined.z) > w.height*2)
    {
        m.confined = m.here;
        m.confinedSince = m.tick;
    }
    int const confined = m.tick-m.confinedSince;
    bool const panel = distance(m.here, m.goal) < 5800 &&
        ((active(m.goalItem) && control(w.interest(m.goalItem))) ||
         (w.objective.sector >= 0 && m.goal.sector == w.objective.sector));
    if (m.tick >= m.bypassUntil && (confined >= w.hz || panel))
    {
        Point const at = !panel && m.portal >= 0 ? middle(m.portal) : m.goal;
        // Try a blocked route early, but rate-limit failed searches
        // without resetting the timer for the more general fallback.
        bool const early = confined < w.hz*3;
        if (early)
        {
            if (m.tick < m.nextSearch) return -1;
            // A panel can be just around the other side of a partition.
            // Find the way around before giving up on a nearby control.
            if (panel)
            {
                if (visible(m.here, at)) return -1;
            }
            else if (distance(m.here, at) < 3600 ||
                     (m.blocked < w.hz/5 && (m.here.sector != at.sector || visible(m.here, at)))) return -1;
        }
        m.nextSearch = m.tick+w.hz;
        m.bypass = bend(w, p, m, at);
        m.routeExit = at;
        m.extendUntil = m.bypass.sector >= 0 ? m.tick + w.hz*6 : 0;
        if (!m.extendUntil)
        {
            m.remaining = 0;
            if (early) return -1;
            m.bypass = seekSpace(w, p, m, at);
        }
        m.confinedSince = m.tick;
        if (m.bypass.sector >= 0)
        {
            m.startBend(w.hz);
            m.progress = m.pause = m.unstuck = m.blocked = m.commit = m.route = 0;
            m.anchor = {};
        }
    }
    if (m.tick >= m.bypassUntil) return -1;
    int const d = distance(m.here, m.bypass);
    // A blocked segment needs a new approach. Repeatedly choosing
    // the same segment here would also reset the recovery timer.
    if (m.blocked > w.hz/5)
    {
        m.bypassUntil = 0;
        return -1;
    }
    if (d < (m.remaining ? 210 : 240))
    {
        Point next = nextBend(w, p, m);
        if (next.sector >= 0 || !m.remaining || d < 28)
        {
            // At a tight corner, finish the sidestep before turning.
            // A long passage can also run beyond the edge of the patch.
            if (next.sector < 0 && m.tick < m.extendUntil && distance(m.here, m.routeExit) > 3200)
                next = bend(w, p, m, m.routeExit);
            if (next.sector < 0)
            {
                m.bypassUntil = 0;
                return -1;
            }
            m.bypass = next;
            m.startBend(w.hz);
            m.blocked = 0;
        }
    }
    int const angle = direction(m.here, m.bypass);
    if (m.remaining)
    {
        int const dx = m.bypass.x-m.here.x - m.motion.x*(w.hz/15);
        int const dy = m.bypass.y-m.here.y - m.motion.y*(w.hz/15);
        c.forward = bound(dmulscale14(dx, cosine(p.angle), dy, sine(p.angle))*2, -1024, 1024);
        c.right = bound(dmulscale14(dy, cosine(p.angle), -dx, sine(p.angle))*2, -1024, 1024);
        return angle;
    }
    c.forward = cosine(angle-p.angle)/16;
    c.right = sine(angle-p.angle)/16;
    return angle;
}

// Entering an underwater sector is not enough to surface. The player's
// hull can still be under the lip of the adjoining tunnel. Swim a little
// further until the same ceiling test as player movement clears the lip.
void swimClear(World const &w, Player const &p, Point const &from, Command &c)
{
    auto clear = [&](Point const &at)
    {
        vec3_t pos = {at.x, at.y, at.z};
        int top, ceilingHit, floor, floorHit;
        getzrange(&pos, at.sector, &top, &ceilingHit, &floor, &floorHit, wallDistance(w, p)-1, 1);
        return top <= getceilzofslope(at.sector, at.x, at.y);
    };
    if (clear(from)) return;
    for (int delta : {0, 256, -256, 512, -512, 768, -768, 1024})
    {
        Point to = from;
        to.x += cosine(p.angle+delta)/32;
        to.y += sine(p.angle+delta)/32;
        if (!inside(to.x, to.y, to.sector) || !clear(to) || !clearWalk(w, from, to)) continue;
        c.forward = cosine(delta)/24;
        c.right = sine(delta)/24;
        return;
    }
}

// Come to a stop on the near side of a moving edge. The game still
// applies the player's own acceleration, friction and collision.
void brake(Player const &p, Command &c, int dx, int dy, int limit)
{
    c.forward = bound(dmulscale14(dx, cosine(p.angle), dy, sine(p.angle))*2, -limit, limit);
    c.right = bound(dmulscale14(dy, cosine(p.angle), -dx, sine(p.angle))*2, -limit, limit);
}

// Wait clear of the edge to call the platform. Once aboard, stay
// on it and face the destination landing until the floors line up.
int rideLift(World const &w, Player const &p, Mind &m, Command &c)
{
    if (!w.lift || m.portal < 0 || p.swimming) return -1;
    auto const &a = wall[m.portal], &b = wall[a.point2];
    int const here = m.here.sector, next = a.nextsector;
    if ((unsigned)next >= (unsigned)numsectors) return -1;
    Lift const riding = w.lift(here);
    Lift const type = riding != NoLift ? riding : w.lift(next);
    if (type == NoLift) return -1;
    int const lift = riding != NoLift ? here : next;
    Point const edge = middle(m.portal);
    int const rise = getflorzofslope(here, edge.x, edge.y)-getflorzofslope(next, edge.x, edge.y);
    if (klabs(rise) < w.height/4 || distance(m.here, edge) > 1050) return -1;
    int const floor = sector[lift].floorz;
    if (m.lift != lift)
    {
        m.lift = lift;
        m.lastFloor = floor;
        m.liftUse = m.tick+w.hz/6;
    }
    if (m.lastFloor != floor)
    {
        // Waiting for a moving lift is progress. A stationary one
        // still needs the ordinary stuck timeout if Use failed.
        m.lastFloor = floor;
        m.liftUse = m.tick+w.hz/3;
        m.anchor = m.confined = {};
        m.blocked = m.unstuck = 0;
        m.check = m.progress = m.tick+w.hz;
        m.commit = m.tick+w.hz*2;
    }
    int const out = getangle(b.y-a.y, a.x-b.x);
    int const dx = edge.x-cosine(out)/32-m.here.x-m.motion.x*(w.hz/8);
    int const dy = edge.y-sine(out)/32-m.here.y-m.motion.y*(w.hz/8);
    brake(p, c, dx, dy, 680);
    int const aim = direction(m.here, edge);
    m.liningUp = true;
    c.use = type == ManualLift && m.tick >= m.liftUse && m.tick >= m.nextUse &&
            klabs(difference(aim, p.angle)) < 140;
    return aim;
}

// A wall charge can open an exit from an otherwise isolated spawn.
// Wait for a clear shot from outside the blast. Nearby charges can
// detonate one another, even if the one we aim at is far enough away.
int shootCharge(World const &w, Player const &p, Mind &m, Command &c, bool fighting)
{
    auto &task = m.breach;
    if (fighting || p.style == Melee || p.swimming || m.tick-m.seen < w.hz || m.tick < task.inspect)
        return -1;
    if (m.tick < task.clearUntil)
    {
        m.liningUp = true;
        c.pitch = task.pitch;
        return direction(m.here, task.impact);
    }
    if (klabs(m.motion.z) >= 512) return -1;
    int target = -1, best = 8200;
    for (int i = 0; i < crackCount; ++i)
    {
        int const n = cracks[i];
        if (!active(n) || w.interest(n) != Crack) continue;
        Point const at = center(n);
        int const d = distance(m.here, at);
        if (d >= 9000 || klabs(m.here.z-at.z) > w.height*2 || !visible(m.here, at)) continue;
        if (unsafeBlast(w, p, m, at, w.propRadius(n)+360))
        {
            target = -1;
            break;
        }
        if (d < best && !m.avoided(-1, n))
        {
            best = d;
            target = n;
        }
    }
    if (target < 0)
    {
        task.inspect = m.tick+w.hz/6;
        return -1;
    }
    if (target != task.target) task.patience = m.tick+w.hz*3;
    if (m.tick >= task.patience)
    {
        task.target = -1;
        m.skip(-1, target, w.hz*5);
        return -1;
    }
    task.target = target;
    task.impact = center(target);
    shootPanel(w, p, m, c, task.impact);
    if (p.weaponBusy || p.style == Explosive || p.speed || klabs(m.motion.x)+klabs(m.motion.y) > 30)
        c.fire = false;
    if (c.fire)
    {
        // Hold aim through the first few ticks of the firing animation.
        task.clearUntil = m.tick+w.hz/10;
        task.pitch = c.pitch;
    }
    return direction(m.here, task.impact);
}

void checkOpening(World const &w, Mind &m)
{
    auto &task = m.breach;
    // After the smoke clears, go through the new opening. Two
    // sides of a long obstacle can be part of the very same sector.
    if (!active(task.target) || w.interest(task.target) != Crack)
    {
        int const out = direction(m.here, task.impact);
        Point to = task.impact;
        to.x += cosine(out)/12;
        to.y += sine(out)/12;
        int16_t sec = to.sector;
        updatesector(to.x, to.y, &sec);
        if (sec >= 0 && (!w.danger || !w.danger(sec)))
        {
            to.sector = sec;
            task.exit = to;
            task.crossUntil = m.tick + w.hz*5;
        }
    }
    else m.skip(-1, task.target, w.hz*6);
    task.release = 0;
    task.target = -1;
    m.route = m.commit = 0;
    task.inspect = m.tick;
}

int crossOpening(World const &w, Player const &p, Mind &m, Command &c)
{
    auto &task = m.breach;
    int const d = distance(m.here, task.exit);
    int const heading = direction(m.here, task.exit);
    if (d < 430 || m.blocked > w.hz/3)
    {
        task.crossUntil = 0;
        return -1;
    }
    if (p.primed) c.weapon = p.close;
    for (int step = 400; step <= 1600 && step < d; step += 400)
    {
        int const x = m.here.x+cosine(heading)*step/16384;
        int const y = m.here.y+sine(heading)*step/16384;
        int16_t s = m.here.sector;
        updatesector(x, y, &s);
        if (s < 0 || (w.danger && w.danger(s))) break;
        int const rise = getflorzofslope(m.here.sector, m.here.x, m.here.y)-getflorzofslope(s, x, y);
        if (rise > w.height/2 && rise < w.jumpHeight) c.jump = true;
    }
    c.forward = cosine(heading-p.angle)/16;
    c.right = sine(heading-p.angle)/16;
    m.liningUp = true;
    m.anchor = m.confined = {};
    return heading;
}

// An impact charge needs a clear lane for the entire wind-up. The
// others can see the thrower's intention and stand clear of the blast.
int breach(World const &w, Player const &p, Mind &m, Command &c, bool fighting)
{
    if (!crackCount) return -1;
    if (!w.aimThrow) return w.propRadius ? shootCharge(w, p, m, c, fighting) : -1;
    if (w.rules != Cooperative) return -1;
    auto &task = m.breach;
    if (m.tick < task.clearUntil)
    {
        // Keep facing the target through the release animation. Wait
        // for the secondary explosions before going through the hole.
        c.fire = m.tick < task.release;
        c.pitch = task.pitch;
        m.liningUp = true;
        m.blocked = m.unstuck = 0;
        m.anchor = m.confined = {};
        return direction(m.here, task.impact);
    }
    if (task.release) checkOpening(w, m);
    if (fighting || p.swimming)
    {
        task.target = -1;
        return -1;
    }
    for (int i = 1; i <= count; ++i)
    {
        auto const &other = w.players[i];
        auto const &mate = minds[i];
        if (!alive(other) || p.sprite == other.sprite || mate.breach.target < 0 ||
            !visible(m.here, mate.breach.impact)) continue;
        int const d = distance(m.here, mate.breach.impact);
        if (d > 15000) continue;
        task.target = -1;
        int const heading = direction(m.here, mate.breach.impact);
        int const gap = d - distance(mate.here, mate.breach.impact);
        if (gap < 800)
        {
            c.forward = -cosine(heading-p.angle)/17;
            c.right = -sine(heading-p.angle)/17;
        }
        m.anchor = m.confined = {};
        m.blocked = 0;
        return heading;
    }
    if (m.tick < task.crossUntil && (p.demolition < 0 || m.tick < task.inspect))
        return crossOpening(w, p, m, c);
    if (p.demolition < 0)
    {
        task.target = -1;
        return -1;
    }
    if (task.target >= 0 && (m.tick >= task.patience || !active(task.target) || w.interest(task.target) != Crack))
    {
        m.skip(-1, task.target, w.hz*5);
        task.target = -1;
    }
    if (task.target < 0)
    {
        if (m.tick < task.inspect || m.tick-m.seen < w.hz) return -1;
        task.inspect = m.tick + w.hz/4;
        int best = 16500;
        for (int i = 0; i < crackCount; ++i)
        {
            int const n = cracks[i];
            if (!active(n) || m.avoided(-1, n) || w.interest(n) != Crack) continue;
            Point const at = center(n);
            int const d = distance(m.here, at);
            if (d >= best || klabs(m.here.z-at.z) > w.height*2 || !visible(m.here, at)) continue;
            best = d;
            task.target = n;
            task.impact = at;
            task.patience = m.tick + w.hz*6;
        }
        if (task.target < 0) return -1;
    }
    task.crossUntil = 0;
    int const d = distance(m.here, task.impact);
    int const heading = direction(m.here, task.impact);
    m.liningUp = true;
    m.anchor = m.confined = {};
    if (!p.primed) c.weapon = p.demolition;
    int const rise = m.here.z-task.impact.z;
    auto const plan = w.aimThrow(d, rise, task.impact.sector != m.here.sector);
    c.pitch = plan.pitch;
    bool exposed = false;
    if (w.propRadius)
        for (int n = headspritesect[m.here.sector]; n >= 0; n = nextspritesect[n])
        {
            int const range = w.propRadius(n);
            if (range > 0 && distance(m.here, center(n)) < range + 720)
            {
                exposed = true;
                break;
            }
        }
    bool const sight = visible(m.here, task.impact);
    // Approaching a high sill can hide the far side. Step back to
    // recover the sight line instead of throwing into the sill.
    if (exposed || d < plan.minRange || d > plan.maxRange || !sight)
    {
        int const speed = exposed || d < plan.minRange ? -760 : !sight ? -370 : 760;
        c.forward = cosine(heading-p.angle)*speed/16384;
        c.right = sine(heading-p.angle)*speed/16384;
    }
    else if (p.primed && klabs(m.motion.x)+klabs(m.motion.y) < 15 &&
             klabs(difference(heading, p.angle)) < 10 && sight &&
             !blastNearAlly(w, p, task.impact, 5400) && safeShot(w, p, m, task.impact))
    {
        task.release = m.tick + plan.hold;
        task.clearUntil = task.release + w.hz*3;
        task.pitch = c.pitch;
        c.fire = true;
    }
    return heading;
}

int navigate(World const &w, Player const &p, Mind &m, Command &c, int slot, bool equip)
{
    // Entering a shaft is not the same as reaching its transporter. Brake
    // over the opening and let gravity carry us down. Otherwise the pickup
    // cooldown and the search for an exit reverse us back onto the ledge.
    if (m.tick - m.entered < 2*w.hz && m.here.sector == m.goal.sector &&
        active(m.goalItem) && w.interest(m.goalItem) == Warp)
    {
        int const dx = m.goal.x-m.here.x - m.motion.x*(w.hz/8);
        int const dy = m.goal.y-m.here.y - m.motion.y*(w.hz/8);
        brake(p, c, dx, dy, 820);
        m.blocked = m.unstuck = m.pause = 0;
        m.anchor = {};
        return p.angle;
    }
    listen(w, p, m);
    Point dest;
    if (!equip)
    {
        if (m.tick - m.seen < 2*w.hz && distance(m.here, m.last) > 570) dest = m.last;
        else if (m.tick < m.quiet && distance(m.here, m.heard) > 540) dest = m.heard;
    }
    bool const hunt = dest.sector >= 0;
    if (!equip && !hunt && w.rules != Deathmatch)
    {
        Point const ally = leader(w, p, m, slot);
        if (ally.sector >= 0)
        {
            int const d = distance(m.here, ally);
            bool const coop = w.rules == Cooperative;
            bool const inSight = visible(m.here, ally) &&
                (!p.swimming || klabs(m.here.z-ally.z) < w.height);
            // In co-op stay with the human through the level. In TDM,
            // regroup periodically but also cover independent routes.
            if (coop ? !inSight || d > 2600 :
                d > 5900 && ((m.tick/w.hz + slot*3) % 12 < 4 || p.health < 40)) dest = ally;
            if (coop && inSight && d < 2600 && !p.swimming &&
                (p.style == Melee || p.health < 48) && resupply(w, p, m, c))
                return direction(m.here, center(m.supply));
            if (coop && inSight && d < 2600 && p.health >= 50)
            {
                m.anchor = m.confined = {};
                m.bypassUntil = 0;
                m.check = m.tick + w.hz;
                m.progress = m.route = m.commit = 0;
                // Step out of the doorway and watch different approaches
                // while the player stops to work a switch.
                if (d < 930)
                {
                    c.forward = -620;
                    c.right = slot & 1 ? 540 : -540;
                    return direction(m.here, ally);
                }
                if (m.tick < m.supportUntil) return m.support;
                int look = direction(m.here, ally) + (slot & 1 ? 720 : -720);
                return (look + sine(m.tick*73/w.hz+slot*611)/36) & 2047;
            }
        }
    }

    int const bypass = findRoom(w, p, m, c);
    if (bypass >= 0) return bypass;
    if (m.tick >= m.check)
    {
        if (m.anchor.sector >= 0 && distance(m.here, m.anchor) < 730)
        {
            m.skip(m.portal, m.goalItem, 8*w.hz);
            // Sliding along a corner can reset the one-tick blockage
            // counter indefinitely. Break away and face another exit.
            m.blocked = w.hz+1;
        }
        m.anchor = m.here;
        m.check = m.delay(w.hz, 1450, 330);
    }
    if (m.goalItem >= 0)
    {
        Interest const kind = active(m.goalItem) ? w.interest(m.goalItem) : Ignore;
        if (kind == Ignore || (kind == Key && w.card && (p.keys & w.card(m.goalItem))))
        {
            m.goalItem = -1;
            m.route = m.commit = 0;
        }
        else if (w.rules != Deathmatch && m.tick % (w.hz/4) == 0 &&
                 reserved(w, p, m.goal, m.goalItem, kind))
            m.skip(-1, m.goalItem, 3*w.hz);
        else if (m.goal.sector == m.here.sector && distance(m.here, m.goal) < 450 && !p.swimming &&
                 kind != Switch && kind != Dive && !control(kind) && kind != Key)
            m.skip(-1, m.goalItem, 12*w.hz);
    }
    if (m.tick >= m.route)
        plan(w, p, m, dest, dest.sector >= 0 && !hunt);

    if (active(m.goalItem) && m.goal.sector == m.here.sector)
    {
        Interest const kind = w.interest(m.goalItem);
        if (kind == Surface || kind == Dive)
        {
            // The player can be in this pool for a long time before
            // running short of air. Time the actual attempt to surface.
            if (++m.swimTicks > w.hz*5)
                m.skip(-1, m.goalItem, 6*w.hz);
            else
            {
                m.anchor = {};
                m.blocked = m.unstuck = 0;
                c.jump = kind == Surface;
                c.crouch = kind == Dive;
                if (c.jump) swimClear(w, p, m.here, c);
                return p.angle;
            }
        }
    }
    m.swimTicks = 0;
    if (m.button >= 0)
    {
        Point const panel = middle(m.button);
        if (w.passage(wall[m.button].lotag) < 0) m.skip(-1, -1, 2*w.hz);
        else if (distance(m.here, panel) < 1060 && klabs(m.here.z-m.goal.z) < w.height &&
                 clearWalk(w, m.here, m.goal))
        {
            m.liningUp = true;
            int16_t nearRoom, nearWall, nearSprite;
            int32_t d;
            neartag(m.here.x, m.here.y, m.here.z, m.here.sector, p.angle,
                    &nearRoom, &nearWall, &nearSprite, &d, 1280, 1, nullptr);
            c.use = nearWall == m.button;
            if (c.use) m.pressedTag = wall[m.button].lotag;
            return direction(m.here, panel);
        }
    }
    if (active(m.goalItem) && control(w.interest(m.goalItem)))
    {
        Point const panel = center(m.goalItem);
        if (distance(m.here, panel) < 1050 && visible(m.here, panel))
        {
            m.liningUp = true;
            int const heading = direction(m.here, panel);
            c.use = klabs(difference(heading, p.angle)) < 45;
            if (c.use && w.interest(m.goalItem) == DoorSwitch)
                m.pressedTag = sprite[m.goalItem].lotag;
            return heading;
        }
    }
    if (active(m.goalItem) && w.interest(m.goalItem) == ShootSwitch &&
        distance(m.here, m.goal) < (p.style == Melee ? p.range : 3700) && visible(m.here, m.goal))
    {
        shootPanel(w, p, m, c, m.goal);
        return direction(m.here, m.goal);
    }
    // A fan across a shaft is a floor sprite. Aiming at the vertical
    // centre of its artwork shoots over it. Crouch and look down far
    // enough to hit the grate before the bullet reaches the shaft wall.
    // After a warp underneath a fan it may instead be the ceiling
    // blocking our jump back onto the landing.
    if (w.breakable && !p.swimming &&
        (m.goal.sector < 0 || getflorzofslope(m.here.sector, m.here.x, m.here.y) - m.here.z > w.height*2))
    {
        for (int n = headspritesect[m.here.sector]; n >= 0; n = nextspritesect[n])
        {
            auto const &s = sprite[n];
            if ((s.cstat & CSTAT_SPRITE_ALIGNMENT) != CSTAT_SPRITE_ALIGNMENT_FLOOR ||
                klabs(s.z-m.here.z) > w.height*3/2 || w.interest(n) != Breakable) continue;
            bool const above = s.z < m.here.z;
            if (above && m.goal.sector >= 0) continue;
            Point panel = {s.x, s.y, s.z, m.here.sector};
            int const d = distance(m.here, panel);
            if (d > 710) continue;
            int const angle = d > 140 ? direction(m.here, panel) : p.angle;
            panel.x = m.here.x + cosine(angle)/48;
            panel.y = m.here.y + sine(angle)/48;
            shootPanel(w, p, m, c, panel);
            c.crouch = !above;
            c.pitch = above ? 180 : -180;
            m.blocked = m.progress = 0;
            return angle;
        }
    }
    int const lift = rideLift(w, p, m, c);
    if (lift >= 0) return lift;
    m.lift = -1;
    int const vent = climbVent(w, p, m, c);
    if (vent >= 0) return vent;
    Point at = waypoint(m, w, p, c, slot);
    // The approach beside a raised key is useful on a shelf. A key
    // lying on a walkable floor may require actual sprite contact.
    if (active(m.goalItem) && w.interest(m.goalItem) == Key &&
        sprite[m.goalItem].sectnum == m.here.sector && clearWalk(w, m.here, center(m.goalItem)))
        at = center(m.goalItem);
    if (dest.sector == m.here.sector && visible(m.here, dest)) at = dest;
    if (at.sector < 0)
    {
        // A rotating door or lift can temporarily leave a player in a
        // sector with no passable edges. Face and try its widest shared
        // edge rather than continuing to push into the back wall.
        auto const &room = sector[m.here.sector];
        int best = 0, heading = p.angle, sill = -1;
        for (int i = room.wallptr, end = i+room.wallnum; i < end; ++i)
        {
            auto const &a = wall[i], &b = wall[a.point2];
            if ((unsigned)a.nextsector >= (unsigned)numsectors) continue;
            int width = klabs(b.x-a.x)+klabs(b.y-a.y);
            if (w.danger && w.danger(a.nextsector)) continue;
            Point const edge = middle(i);
            int const floor = getflorzofslope(a.nextsector, edge.x, edge.y);
            int const rise = getflorzofslope(m.here.sector, edge.x, edge.y) - floor;
            // A jump can carry the feet over a high lip even when it
            // isn't a reliable walking route. Try this only if the
            // regular search found no exit, e.g. at the foot of a shaft.
            bool const ledge = !p.swimming && rise >= w.height && rise <= 2*w.height && !(a.cstat & (1|32)) &&
                floor-getceilzofslope(a.nextsector, edge.x, edge.y) >= w.height+w.headroom;
            if (sill >= 0 && !ledge) continue;
            if (width <= best && (sill >= 0 || !ledge)) continue;
            best = width;
            sill = ledge ? i : -1;
            heading = getangle(b.y-a.y, a.x-b.x);
        }
        if (sill >= 0)
        {
            Point const edge = middle(sill);
            int const d = distance(m.here, edge);
            if (d > 260) heading = direction(m.here, edge);
            c.jump = d < 720;
            m.blocked = 0;
        }
        else c.use = best && klabs(difference(heading, p.angle)) < 128;
        c.forward = best ? cosine(heading-p.angle)/18 : 650;
        c.right = best ? sine(heading-p.angle)/18 : 0;
        return heading;
    }
    int const d = distance(m.here, at);
    if (m.tick < m.swingUntil)
    {
        // Leave the door room to swing out into the passage.
        if (d < 1220 && m.swingUntil-m.tick > w.hz/6) c.forward = -530;
        m.blocked = 0;
        return direction(m.here, at);
    }
    if (m.goalItem >= 0 && w.interest(m.goalItem) == Switch && distance(m.here, m.goal) < 950 &&
        (!p.swimming || klabs(m.here.z-m.goal.z) < 1600))
    {
        m.liningUp = true;
        if (klabs(difference(direction(m.here, m.goal), p.angle)) < 46) c.use = true;
    }
    // A bot can be moving very fast and still fail to make progress,
    // e.g. circling an occupied spawn, a ledge or an inaccessible pickup.
    if (m.portal != m.lastPortal || m.goalItem != m.lastItem || !m.progress || d+175 < m.best)
    {
        m.lastPortal = m.portal;
        m.lastItem = m.goalItem;
        m.best = d;
        m.progress = m.tick + w.hz*3/2;
    }
    else if (m.tick >= m.progress)
    {
        m.skip(m.portal, m.goalItem, 6*w.hz);
        m.blocked = w.hz/3;
    }
    if (!m.liningUp && !c.use && !c.fire && !c.jump && !c.crouch) at = aroundCorner(w, p, m, at);
    int heading = direction(m.here, at);
    // At a sharp turn, take a moment to look into the new room before
    // committing. A heard or spotted opponent takes priority.
    if (m.tick - m.seen < w.hz/2 || p.swimming || c.jump || c.fire || m.blocked) m.pause = 0;
    else if (m.tick >= m.nextPause && m.tick > w.hz && m.tick >= m.detourUntil &&
             (c.use || (m.portal >= 0 && klabs(difference(heading, p.angle)) > 350)))
    {
        m.pause = m.delay(w.hz, 160, c.use ? 210 : 360);
        m.nextPause = m.delay(w.hz, 1800, 2300);
    }
    if (m.tick < m.pause)
    {
        m.anchor = {};
        m.progress = 0;
        return heading;
    }
    // Account for momentum and brake while lining up a doorway. With a
    // full-speed forward key held through a turn a player circles its jamb.
    bool const open = !m.liningUp && !p.swimming && !c.use && !c.fire && !c.jump && !c.crouch &&
        !m.blocked && m.tick >= m.detourUntil;
    bool const crossing = open && m.portal >= 0 && at.sector != m.here.sector;
    Point coast = m.here;
    int const lead = w.hz/8;
    if (crossing)
    {
        // Correct a sideways slide at a threshold. Forward momentum
        // carries us through it, so do not brake and reverse just before
        // crossing the seam between two rooms.
        int const side = bound(dmulscale14(m.motion.y, cosine(heading), -m.motion.x, sine(heading))*lead,
                               -d/2, d/2);
        coast.x -= side*sine(heading)/16384;
        coast.y += side*cosine(heading)/16384;
    }
    else
    {
        coast.x += m.motion.x*lead;
        coast.y += m.motion.y*lead;
    }
    int const delta = difference(direction(coast, at), p.angle);
    int const speed = bound(d*3/4, crossing ? 1050 : 540, 1440);
    // Strafe-run on long, clear approaches. Keep the velocity on the
    // route while checking either side of the room. Face the doorway
    // again before a jump, a use action or the final approach.
    if (open && m.tick-m.seen > w.hz/4 && (d > 1000 || crossing) && klabs(delta) < 440)
    {
        // Keep the side that already faces the corridor. A player coming
        // out of a bend needn't turn through ninety degrees to strafe-run.
        if (m.tick >= m.nextGlance || (klabs(delta) > 160 && delta*m.glance > 0))
        {
            int const side = klabs(delta) > 95 ? (delta > 0 ? -1 : 1) : (m.roll(2) ? 1 : -1);
            m.glance = side * (226 + m.roll(56));
            m.nextGlance = m.delay(w.hz, 1150, 900);
        }
        heading += m.glance * bound(d-1000, 0, 480) / 480;
        // The demos show sustained forward/strafe key combinations.
        // Steer gently with the mouse during a run. Re-evaluating the
        // keys on every floor seam makes the player zigzag instead.
        if (m.tick >= m.runUntil || klabs(difference(delta, m.runDirection)) > 188)
        {
            m.runDirection = klabs(delta) < 92 ? 0 : (delta > 0 ? 1 : -1)*(klabs(delta) < 398 ? 256 : 512);
            m.runUntil = m.tick + w.hz/5;
        }
        m.running = true;
        c.forward = klabs(m.runDirection) < 512 ? 1024 : 0;
        c.right = m.runDirection ? (m.runDirection > 0 ? 1024 : -1024) : 0;
    }
    else
    {
        m.runUntil = 0;
        c.forward = bound(cosine(delta)*speed/16384, -760, 1024);
        c.right = bound(sine(delta)*speed/16384, -1024, 1024);
    }
    if (p.swimming)
    {
        // Aim for the opening, not the floor of a deep pool. A purely
        // horizontal waypoint (e.g. the centre of an edge) has no target
        // depth. Don't interpret its default z as an order to dive.
        int depth = at.z;
        if (m.portal >= 0 && w.underwater && w.underwater(m.here.sector))
        {
            Point const edge = middle(m.portal);
            int top, floor, nextTop, nextFloor;
            getzsofslope(m.here.sector, edge.x, edge.y, &top, &floor);
            getzsofslope(edge.sector, edge.x, edge.y, &nextTop, &nextFloor);
            if (nextTop > top) top = nextTop;
            if (nextFloor < floor) floor = nextFloor;
            depth = top + (floor-top)/2;
            if (m.goalItem >= 0 && m.goal.sector == edge.sector && floor-top > w.height)
                depth = bound(m.goal.z, top+w.height/3, floor-w.height/3);
        }
        int const coastZ = m.here.z + m.motion.z*2;
        c.jump = coastZ > depth + 820;
        c.crouch = coastZ < depth - 820;
    }
    return heading;
}


// Get clear of a hazardous floor before fighting or waiting for the
// party. Cross the closest safe edge at right angles and keep going
// until our feet are clear of the lip, even across a sector boundary.
void leaveHazard(World const &w, Player const &p, Mind &m, Command &c)
{
    if (p.swimming) return;
    if (m.tick >= m.escapeUntil)
    {
        // Keep moving off an arrival pad. Turning back at the first
        // narrow threshold can immediately teleport us to the start.
        bool const warp = m.landed == m.here.sector && m.tick - m.entered < w.hz;
        if (!warp && (!w.danger || !w.danger(m.here.sector))) return;
        auto const &room = sector[m.here.sector];
        int best = 0x7fffffff;
        for (int i = room.wallptr, end = i+room.wallnum; i < end; ++i)
        {
            auto const &a = wall[i], &b = wall[a.point2];
            if (!traversable(w, m.here.sector, i) || (a.cstat&1)) continue;
            Point at = middle(i);
            int const d = distance(m.here, at);
            if (d >= best) continue;
            int const out = getangle(b.y-a.y, a.x-b.x);
            at.x += cosine(out)/20;
            at.y += sine(out)/20;
            // A retracted door can have a wide edge yet only a few
            // units of floor on the far side. Check the landing too.
            int16_t sec = at.sector;
            updatesector(at.x, at.y, &sec);
            at.sector = sec;
            if (!clearWalk(w, m.here, at)) continue;
            m.escape = direction(m.here, at);
            best = d;
        }
        if (best == 0x7fffffff) return;
        m.escapeUntil = m.tick+(warp ? w.hz/2 : w.hz/3);
        m.progress = m.route = m.commit = m.unstuck = m.blocked = 0;
    }
    int const delta = difference(m.escape, p.angle);
    c.forward = cosine(delta)/16;
    c.right = sine(delta)/16;
    c.crouch = false;
}

int approach(int cur, int want, int rate)
{
    return cur + bound(want-cur, -rate, rate);
}

// The sector floor can lie far below a solid platform or a fan that
// spans a shaft. Ask collision about the actual landing surface before
// braking. A nearby player or the far side of the lip isn't a platform.
bool steepDrop(World const &w, Mind const &m, int x, int y, int sec)
{
    int const start = getflorzofslope(m.here.sector, m.here.x, m.here.y);
    int const limit = start + w.height*4;
    if (getflorzofslope(sec, x, y) <= limit || softLanding(w, sec)) return false;
    vec3_t pos = {x, y, m.here.z};
    int ceiling, ceilingHit, floor, floorHit;
    getzrange(&pos, sec, &ceiling, &ceilingHit, &floor, &floorHit, 0, CLIPMASK0);
    int const n = floorHit - 49152;
    return floor > limit || !active(n) ||
           (sprite[n].cstat & CSTAT_SPRITE_ALIGNMENT) != CSTAT_SPRITE_ALIGNMENT_FLOOR;
}

void steer(World const &w, Player const &p, Mind &m, Command &c, int heading, bool engaged)
{
    if (m.tick >= m.nextAim)
    {
        m.nextAim = m.delay(w.hz, 85, 180);
        m.error = m.roll(29) - 14;
    }
    int const delta = difference(heading + (engaged ? m.error : 0), p.angle);
    // A switch or fan needs a tighter aim than an open doorway, even
    // before we are close enough to press use or pull the trigger.
    bool const deliberate = m.liningUp || m.blocked || c.use || c.jump || c.fire || c.crouch || p.swimming;
    int const maxTurn = (engaged ? 2160 : 1770)/w.hz;
    // A player can keep a heading while adjusting the movement keys.
    // Avoid tracing every change in a waypoint or tiny movement of a
    // target with the mouse. Look again for a new threat or a sharp turn.
    int const tolerance = engaged ? (m.turn ? 13 : 20) : deliberate ? 3 : 80;
    bool const settled = m.tick < m.lookUntil && klabs(delta) < (engaged ? 32 : 280);
    if (klabs(delta) <= tolerance || (engaged ? m.tick < m.orient || settled : !deliberate && settled))
    {
        if (m.turn && (engaged || !deliberate))
            m.lookUntil = engaged ? m.delay(w.hz, 40, 100) : m.delay(w.hz, 135, 205);
        m.turn = 0;
    }
    else
    {
        int const gain = engaged ? (klabs(delta) > 115 ? 9 : 7) : deliberate ? 12 : klabs(delta) > 480 ? 7 : 4;
        int desired = delta * gain/w.hz;
        // Aiming at the last position alone trails a strafing target by
        // several frames. Track part of its apparent angular speed. This
        // is a mouse movement, separate from leading a slow projectile.
        if (engaged && p.style != Melee && klabs(delta) < 230)
        {
            int const relative = dmulscale14(m.velocity.y-m.motion.y, cosine(heading),
                                             m.motion.x-m.velocity.x, sine(heading));
            int const follow = relative * 180 / (distance(m.here, m.last)+240);
            desired += bound(follow, -maxTurn/2, maxTurn/2);
        }
        m.turn = approach(m.turn, bound(desired, -maxTurn, maxTurn), 22000/(w.hz*w.hz)+1);
        c.turn = klabs(m.turn) < klabs(delta) ? m.turn : delta;
    }
    giveRoom(w, p, m, c);
    dodge(w, p, m, c);

    // Stuck at a jamb or a blocking actor. Try the use key, then a short
    // side step or jump, then blacklist this route for several seconds.
    if (m.blocked > w.hz/5)
    {
        bool const door = c.use;
        c.use = true;
        if (m.blocked > w.hz/3 && !engaged && !door) c.jump = true;
        if (m.blocked > w.hz)
        {
            m.skip(m.portal, m.goalItem, m.delay(w.hz, 3500, 2500)-m.tick);
            m.unstuck = m.delay(w.hz, 235, 190);
            m.detourUntil = m.probe = 0;
            m.sidestep = m.roll(2) ? 1 : -1;
            m.blocked = m.route = 0;
        }
    }
    if (m.tick < m.unstuck)
    {
        c.right = m.sidestep*960;
        c.forward = 400;
        if (!engaged) c.turn = m.turn = m.sidestep*maxTurn;
    }
    leaveHazard(w, p, m, c);
    if (!p.swimming && (c.forward || c.right))
    {
        int dx, dy;
        movement(c, p.angle, 480, dx, dy);
        int16_t sec = m.here.sector;
        updatesector(m.here.x+dx, m.here.y+dy, &sec);
        if (sec >= 0 && w.hurtsFeet && w.hurtsFeet(sec) && !c.crouch && !c.use) c.jump = true;
        if (sec >= 0 && sec != m.here.sector && ((w.danger && w.danger(sec)) ||
            steepDrop(w, m, m.here.x+dx, m.here.y+dy, sec)))
        {
            c.forward = -c.forward/2;
            c.right = -c.right/2;
            m.route = 0;
        }
    }
    // Direction keys can change quickly in a firefight. Inertia is
    // applied separately by the game's own movement code.
    bool const quick = m.running || (engaged && p.style != Melee);
    c.forward = m.forward = approach(m.forward, c.forward, (quick ? 43000 : 15800)/w.hz);
    c.right = m.right = approach(m.right, c.right, (quick ? 43000 : 17200)/w.hz);
    if (c.use && m.tick >= m.nextUse)
    {
        m.nextUse = m.delay(w.hz, 740, 130);
        // Wait for this gate to open once. Repeatedly pressing use
        // against a locked exit must not keep the route alive forever.
        if (m.portal >= 0 && m.operated != m.portal)
        {
            m.operated = m.portal;
            m.check = m.progress = m.tick + w.hz*2;
            m.blocked = 0;
        }
    }
    else c.use = false;
    if (!p.swimming)
    {
        if (c.jump && m.tick >= m.nextJump) m.nextJump = m.delay(w.hz, 950, 690);
        else c.jump = false;
    }
}
} // namespace

void reset()
{
    if (!count) return;
    mapped = false;
    // The local host can vary its opponents without perturbing the game's
    // synchronized random stream. Tests can fix the seed for comparisons.
    auto const seed = getenv("NNB_BOTSEED");
    matchSeed = seed ? (uint32_t)strtoul(seed, nullptr, 10) : timerGetTicks();
    for (int i = 1; i <= count; ++i) minds[i] = Mind{};
}

void movement(Command const &c, int angle, int maxSpeed, int &dx, int &dy)
{
    dx = (int)((int64_t)dmulscale14(c.forward, cosine(angle), -c.right, sine(angle))*maxSpeed/1024);
    dy = (int)((int64_t)dmulscale14(c.forward, sine(angle), c.right, cosine(angle))*maxSpeed/1024);
}

Command think(World const &w, int slot)
{
    Command c;
    if ((unsigned)slot >= NNB_MAX_SLOTS) return c;
    Player const &p = w.players[slot];
    Mind &m = minds[slot];
    if (!m.random)
    {
        m.random = (0x9e3779b9u * (slot+1)) ^ matchSeed;
        if (!m.random) m.random = slot+1;
    }
    ++m.tick;
    if (!alive(p))
    {
        if (!m.dead) m.dead = m.delay(w.hz, 700, 1150);
        if (m.tick >= m.dead)
        {
            c.use = true;
            m.dead = m.delay(w.hz, 320, 280);
        }
        m.born = 0;
        return c;
    }
    if (!m.born)
    {
        uint32_t seed = m.random;
        m = Mind{};
        m.random = seed;
        m.pace = slot%3 - 1;
        m.tick = m.born = 1;
        m.nextLook = 1 + m.roll(w.hz/10+1);
        m.nextProvision = m.pace > 0 ? 3*w.hz : 1;
    }
    static char const *const trace = getenv("NNB_BOTLOG");
    if (!mapped)
    {
        mapRoutes(w);
        if (trace) printf("Bot map mode=%d sectors=%d hz=%d\n", int(w.rules), numsectors, w.hz);
    }
    Point const pos = eye(p);
    if (m.here.sector >= 0)
    {
        int d = distance(m.here, pos);
        if (d < 1200)
        {
            if (trace && m.travel < INT32_MAX - d) m.travel += d;
            m.motion.x = (m.motion.x + pos.x-m.here.x)/2;
            m.motion.y = (m.motion.y + pos.y-m.here.y)/2;
            m.motion.z = bound(pos.z-m.here.z, -2048, 2048);
        }
        else
        {
            m.motion = {};
            m.commit = m.quiet = m.escapeUntil = 0;
            m.bypassUntil = m.unstuck = m.pause = m.checkUntil = 0;
            m.confined = m.anchor = {};
            m.landed = warpAt(w, pos.sector) >= 0 ? pos.sector : -1;
            m.seen = -10000;
            m.target = -1;
        }
        if (d < 8 && klabs(m.forward)+klabs(m.right) > 450 &&
            (!p.swimming || klabs(m.motion.z) < 128)) ++m.blocked;
        else m.blocked = 0;
    }
    if (m.here.sector != pos.sector)
    {
        m.entered = m.tick;
        m.swimTicks = 0;
        if (m.landed != pos.sector) m.landed = -1;
        m.operated = m.unlocking = -1;
        m.route = m.progress = 0;
        if (!m.roundingPanel || m.tick >= m.detourUntil || !clearWalk(w, pos, m.detour))
            m.probe = m.detourUntil = 0;
    }
    if (p.swimming != m.submerged)
    {
        // Water links can take effect again on the very next tick.
        // Get a breath and reorient before choosing to dive again.
        if (!p.swimming) m.nextDive = m.tick+2*w.hz;
        m.submerged = p.swimming;
        m.commit = m.route = m.provisionUntil = 0;
        m.goalItem = -1;
        m.anchor = {};
    }
    m.here = pos;
    m.visited[pos.sector] = m.tick;
    Point aim;
    int const previous = m.target;
    bool const engaged = contact(w, p, m, aim);
    if (trace && engaged && m.target != previous)
    {
        int opponent = -1;
        for (int i = 0; i < NNB_MAX_SLOTS; ++i)
            if (w.players[i].sprite == m.target) opponent = i;
        printf("Bot contact slot=%d tick=%d target=%d opponent=%d team=%d tile=%d\n",
               slot, m.tick, m.target, opponent, opponent < 0 ? -1 : w.players[opponent].team, int(sprite[m.target].picnum));
    }
    // When hit from outside the field of view, look over a shoulder.
    // A noise can suggest a direction but only sight can supply a target.
    // Don't read the attacker's coordinates out of the damage event.
    bool const hurt = p.health < m.health;
    if (hurt)
    {
        m.pause = 0;
        m.nextPause = m.tick+w.hz;
    }
    if (engaged) m.checkUntil = 0;
    else if (hurt && m.tick >= m.nextCheck && m.tick-m.seen > w.hz/3 &&
             !p.swimming && !(w.danger && w.danger(pos.sector)))
    {
        m.listen = 0;
        listen(w, p, m);
        int const noise = m.quiet > m.tick ? direction(pos, m.heard) : p.angle;
        m.shoulder = klabs(difference(noise, p.angle)) > 390 ? noise : p.angle+790+m.roll(468);
        m.checkFrom = m.delay(w.hz, 80, 110);
        m.checkUntil = m.checkFrom+w.hz*4/5;
        m.nextCheck = m.checkUntil+w.hz;
    }
    int heading;
    m.pressedTag = 0;
    m.running = m.liningUp = false;
    int const demolition = breach(w, p, m, c, engaged);
    bool const fetching = demolition < 0 && seekSupplies(w, p, m);
    m.health = p.health;
    bool aiming = demolition < 0 && engaged && !fetching;
    if (demolition >= 0)
        heading = demolition;
    else if (aiming)
    {
        m.check = m.tick+w.hz;
        m.anchor = m.confined = {};
        m.bypassUntil = 0;
        m.progress = m.route = m.commit = m.detourUntil = 0;
        combat(w, p, m, c, aim);
        heading = direction(m.here, aim);
    }
    else
    {
        heading = navigate(w, p, m, c, slot, fetching);
        if (m.tick >= m.checkFrom && m.tick < m.checkUntil && !c.use && !c.fire && !c.jump && !m.blocked)
        {
            heading = m.shoulder;
            if (!c.forward && !c.right) c.right = (slot & 1 ? 1 : -1)*870;
        }
        // Return fire while backing to cover. Keep looking at the route
        // when lining up a jump or switch, or too far away to hit back.
        if (engaged && !c.use && !c.jump && !c.fire && m.tick >= m.swingUntil &&
            (p.style == Melee ? distance(m.here, aim) < p.range :
             klabs(difference(direction(m.here, aim), p.angle)) < 480))
        {
            aiming = true;
            heading = direction(m.here, aim);
            aimAndShoot(w, p, m, c, aim, true);
        }
    }

    // A pickup or automatic upgrade must not undo the decision to
    // holster a launcher while the enemy is close to us or a teammate.
    if (demolition < 0 && c.weapon < 0 && p.upgrade >= 0 && (!p.upgradeExplosive || m.tick-m.seen > w.hz ||
        (distance(pos, m.last) > 3200 && !blastNearAlly(w, p, m.last, w.blastClearance))))
        c.weapon = p.upgrade;
    if (c.weapon >= 0 && m.tick >= m.nextSwitch)
    {
        // Release the trigger and let the current shot finish. In
        // Duke and RR a request made during the firing animation is
        // discarded. Don't start the cooldown until we can select.
        m.nextShot = m.held = 0;
        c.fire = false;
        if (p.weaponBusy) c.weapon = -1;
        else m.nextSwitch = m.delay(w.hz, 1150, 300);
    }
    else c.weapon = -1;
    if (p.healing && p.health < 60 && m.tick >= m.nextHeal)
    {
        c.heal = true;
        m.nextHeal = m.delay(w.hz, 850, 220);
    }
    // Spend a powerup when a fight starts. Give healing priority and
    // release the shared inventory key between presses. Some games also
    // ignore weapon selections on the tick a powerup is used.
    if (p.combatItem >= 0 && engaged && m.tick >= m.ready && m.tick >= m.nextItem &&
        !c.heal && !c.use && c.weapon < 0 && demolition < 0)
    {
        c.item = p.combatItem;
        m.nextItem = m.delay(w.hz, 4500, 1700);
        m.nextHeal = m.tick+2;
    }
    else if (c.heal && m.nextItem < m.tick+2) m.nextItem = m.tick+2;
    steer(w, p, m, c, heading, aiming);
    if (c.use && m.pressedTag && w.passage)
    {
        int const door = w.passage(m.pressedTag);
        if ((unsigned)door < (unsigned)numsectors && sector[door].floorz == sector[door].ceilingz)
        {
            m.released = door;
            m.runThrough = m.tick + w.hz*5;
            m.route = m.tick + w.hz/5;
            // A previously shut door is worth another try.
            for (auto &a : m.avoid)
                if (a.wall >= 0 && wall[a.wall].nextsector == door) a.wall = -1;
        }
    }
    if (w.adapt) w.adapt(w, slot, m.tick-m.entered, c);
    bool const started = c.fire && !m.pressed;
    m.pressed = c.fire;
    if (!trace) return c;
    m.shots += c.fire;
    m.jumps += c.jump;
    m.uses += c.use;
    m.moving += klabs(c.forward)+klabs(c.right) > 64;
    m.strafing += klabs(c.right) > 520;
    m.aimed += engaged;
    m.bursts += started;
    if (m.tick == 1 || m.tick % w.hz == 0 || *trace == '2')
    {
        printf("Bot input slot=%d mode=%d team=%d hp=%d tick=%d sector=%d pos=%d,%d "
                   "travel=%d target=%d fire=%d use=%d jump=%d goal=%d wall=%d style=%d "
                   "actor=%d dest=%d angle=%d sound=%d moving=%d strafe=%d aim=%d bursts=%d "
                   "z=%d swim=%d forward=%d right=%d turn=%d shoot=%d duck=%d select=%d keys=%d cloak=%d hidden=%d item=%d\n",
                   slot, int(w.rules), p.team, p.health, m.tick, pos.sector, pos.x, pos.y,
                   m.travel, engaged ? m.target : -1, m.shots, m.uses, m.jumps, m.goalItem, m.portal, int(p.style), p.sprite,
                   m.goal.sector, p.angle, m.tick < m.quiet ? m.heard.sector : -1,
                   m.moving, m.strafing, m.aimed, m.bursts,
                   pos.z, int(p.swimming), c.forward, c.right, c.turn, int(c.fire), int(c.crouch), c.weapon, p.keys, int(p.cloaked),
                   !!(sprite[p.sprite].cstat & 32768), c.item);
        fflush(stdout);
    }
    return c;
}
}
