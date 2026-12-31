// What a player does to the world, shown at once (every game): --zeroping
// environment, and the shooter's own projectiles (--zeroping projectiles).
//
// The match plays a player's input a round trip after the player made it
// (glue/nnbasync.h): a door opens, a switch turns, an item goes, an enemy
// falls, a turret turns, a rocket leaves the gun that much later on the
// player's screen. The player's own body does not wait (each game predicts
// it), nor its gun and what its bullets hit (nnbzeroping.h): this is the rest.
//
// How: the run ahead. When this player has done something the match has not
// played yet (a key in its inputs, an item within reach), or what it set off
// is still going, this computer runs the match on: from the newest tick the
// match has played to this player's newest input, with the game's own code,
// the others' inputs as far as they have come, and none after that (they stand
// where this player sees them). It is run twice: with this player's inputs
// (the run) and without them (the run without). What differs between the two
// at their end is this player's doing, in every game alike, whatever the game
// does with it: a sector that moves, a wall that turns, a light, a sprite
// taken, hurt, killed, set going, a sector object turned. Each run starts
// from the match's state, written before and taken back after, in place (the
// state stream's own writing and taking, nnbstream.h): nothing of a run is
// left in the match.
//
// What was found to be this player's doing stays so from run to run (it is
// "touched") until the match has caught up with it (the match's sprite,
// sector, wall is as the run had it: the door is open in both) or some
// seconds after it last differed. While touched it is drawn as the run has it
// at its end, blended between its two last ticks as the player's own view is,
// in place of the match's: the picture shows it in the player's time, as the
// player's own body. So are the sprites the run makes of the player's doing
// (an enemy's gibs, a barrel's explosion; the player's own projectiles, with
// --zeroping projectiles), followed by their owners. The sounds the run makes
// and the run without does not, and the game's messages to this player, are
// given at once; the match's own, a round trip later, are left out (the zero
// ping ledger, nnbzeroping.h). So are the match's copies of the sprites shown:
// the match makes them later, and the run's go on being drawn in their place.
//
// Nothing of it is in the match: the match goes on from the host's inputs as
// before, and a guess that turns out wrong (another player took the item
// first) is put right by the match a round trip later. The runs cost a state
// written and taken twice (0.1 to 5 ms, by game) and the ticks run: they are
// made only when there is something to show, once for each new tick or input
// at most, and within a share of the time (NNB_AHEAD_BUDGET_PCT).
//
// A projectile is shown from the run while the match has not made it (a
// stand-in), then the match's own, which the host moved on by the shooter's
// lag (nnbrewind.h), as the run has it: from the stand-in's last place drawn,
// it slides over to it (NNB_ZpCatchUpBy).
//
// What a game passes: nnb_aheadgame_t. In the game, while g_nnbAhead is set
// (a run), nothing may be done that is not part of its state: no sound (the
// game passes each to NNB_AheadHeard), no message (NNB_AheadQuote), no
// network, no demo, no records of ticks. In the match, it asks
// NNB_AheadPlayedBefore / NNB_AheadQuotedBefore before a sound or a message.
// The engine's function that makes sprites calls NNB_ZpSpawn (nnbzeroping.h),
// which tells this module.
//
// Header-only; included by nnbzeroping.h.
#pragma once
#ifndef nnbahead_h_
#define nnbahead_h_

#include <math.h>
#include "nnbspriteblend.h"
#include "nnbcarframe.h"
#include "nnbfire.h"
#include "nnbrewind.h"
#include "nnbtimestamp.h"
#include "nnbstreamtiming.h"
#include "nnbzpfields.h"
#include "nnbzeroping.h"

extern int g_nnbAhead;   // mmulti.cpp: 1 while the match is run ahead on this computer, 2 for the run without
extern uint32_t g_nnbStateLoads;   // engine.cpp: states loaded in place (glue/nnbresync.h)

enum
{
    NNB_AHEAD_MAXTICKS    = 16,     // ticks run ahead at most
    NNB_AHEAD_TSPRITES    = 1024,   // tsprites shown as the run has them (each of two ticks)
    NNB_AHEAD_SECTORS     = 128,
    NNB_AHEAD_WALLS       = 1024,
    NNB_AHEAD_SOUNDS      = 96,     // sounds and messages of one run
    NNB_AHEAD_KEEP_TICKS  = 120,    // what differed is shown from the run at most this many ticks after
    NNB_AHEAD_BUDGET_PCT  = 10,     // of the time
    NNB_AHEAD_OWNERS      = 6,      // how far back a sprite's owners are followed
    NNB_AHEAD_HANDOVER_MS = 150,    // a sprite let go slides back to the match's in this time
    NNB_AHEAD_SPAWNS      = 1024,   // sprites made in one run, or by the match between two pictures
    NNB_AHEAD_CARRY       = 8,      // ticks what a run shows is carried on past its end, at most (runs left out)
    NNB_AHEAD_REWIND      = 64,     // the match going back more ticks than this: started again
    NNB_AHEAD_HANDOVERS   = 16,     // the match's projectiles taking over from stand-ins between two runs
    NNB_AHEAD_BORN        = 16,     // sprites made in a run's last tick, where they start
    NNB_AHEAD_SPLIT_MS    = 4,      // runs that take this long on average go in two parts (NNB_AheadFrame)
    NNB_AHEAD_DRAWN       = 128,    // the run's sprites drawn in a picture, for the next to go on from
};

// The pending inputs can affect the world directly, or move the player
// close enough to interact with something. Aim alone does neither.
enum
{
    NNB_AHEAD_WHY_KEYS = 1,   // a key that does something to the world
    NNB_AHEAD_WHY_MOVE = 2,   // a step, jump or crouch
    NNB_AHEAD_WHY_USE  = 3,   // one activation, already latched while held
};

// The zero ping ledger's keys of this module (nnbzeroping.h has 1 to 5).
enum
{
    NNB_ZP_QUOTE  = 6 << 24,   // a message to this player
    NNB_ZP_ENV    = 7 << 24,   // a sound of something this player did
    NNB_ZP_SPRITE = 8 << 24,   // a sprite made by this player's doing
    // A sound of another player's body (a cry of pain, a scream) by this
    // player's doing: the low bits are that player's number, not the sound's.
    // The game picks a cry by chance, and the run's pick (its random numbers
    // a little ahead of the match's) is often another than the match's: the
    // two did not pair up and both were heard, a cry twice for one hit.
    NNB_ZP_VOICE  = 9 << 24,
    // A tint of the screen (a hit, a pickup) that a game keeps outside the
    // state of the match (PowerSlave's TintPalette): the low bits are its
    // red, green and blue. Each run ran the tick of the hit again and added
    // the tint again, picture after picture, until the match had the tick:
    // the screen went far redder than in a game alone.
    NNB_ZP_TINT   = 10 << 24,
    NNB_ZP_FRAGMENT = 11 << 24, // flying offspring, never a new weapon launch
};

// A heard record of a tint (NNB_AheadTint), not of a message.
enum { NNB_AHEAD_TINT_BIT = 1 << 24 };

struct nnb_aheadstep_t
{
    vec3_t delta;     // distance per tick of a missile that skips movement ticks
    int moveAfter;    // number of ticks at the muzzle before the first movement
};

typedef struct nnb_aheadgame_t
{
    // The match's state, written (kept by the game) and taken back in place.
    // restore() leaves everything that is this computer's own as it was
    // before save(): the prediction, the sync check, the sounds heard, the
    // places the picture blends from.
    bool (*save)(void);
    bool (*restore)(void);
    int32_t (*tick)(void);       // the next tick the match runs
    int32_t (*inputEnd)(void);   // one past this player's newest input
    // Runs the match's next tick: the others' inputs as far as they have come
    // (none after that), this player's own when <mine>, else none. False: the
    // run stops here (the level ends, nothing to run).
    bool (*runTick)(bool mine);
    int (*me)(void);             // this player's sprite (-1: none)
    int (*intent)(int32_t from, int32_t to); // NNB_AHEAD_WHY_* or 0
    bool (*nearby)(void);                    // a potential contact along the player's path
    // The game's own sprite pass on tsprite[0..spritesortcnt), as it would
    // draw them from where this player's view was drawn last, <smoothratio>
    // into the last tick (65536: the tick finished; 0: its start, where a
    // sprite made in it is blended from).
    void (*analyze)(int smoothratio);
    // A sound (not a looping one) at a place, now. <i>: what made it.
    // False: the game did not play it (one it leaves to the match, a voice
    // already talking, no channel free); the match then plays it itself.
    bool (*playSound)(int num, int i, int32_t x, int32_t y, int32_t z, int sect);
    void (*showQuote)(int num);  // NULL: none
    // Optional:
    int (*ownerOf)(int i);       // NULL: sprite[i].owner
    bool (*mayShow)(int i);      // whether sprite <i> may be drawn as the run has it (not a player alive: it stood still there)
    bool (*isProjectile)(int i); // a projectile (drawn with --zeroping projectiles only)
    uint64_t (*spriteHash)(int i, uint64_t h);   // the game's own data of sprite <i>, in a hash
    // The game's own of a run at its two last ticks (<stage> 0: before the
    // last, 1: after it), in the run without this player's inputs or not:
    // the view of a player on a vehicle (Shadow Warrior's turrets).
    void (*record)(int stage, bool without);
    int (*playerOf)(int i);      // the player whose body sprite <i> is (-1: none); NULL: no voices (NNB_ZP_VOICE)
    // A count that changes with every input of another player's that comes
    // (its sum of their inputs, say): a run run in two parts, after two
    // pictures, is of one set of the others' inputs. NULL: one part.
    uint32_t (*inputsSeen)(void);
    // A tint of the screen given from a run (NNB_AheadTint): NULL, none.
    void (*showTint)(int r, int g, int b);
    int ticksPerSecond;
    nnb_zplinkfn_t linkedRooms;
    nnb_aheadstep_t (*launchStep)(int);
    bool (*worldView)();       // moving geometry may carry the camera even without input
    bool (*catchingUp)(int32_t tick, int32_t inputEnd); // enough confirmed ticks ready for a burst
    // A projectile can travel through several different car poses before
    // we draw the very first one. Capture the geometry with each sample.
    nnb_carframe_t (*train)(int sect);
    // Number of completed scripted guidance steps, zero for ordinary shots.
    int (*guidedAge)(int i) = nullptr;
} nnb_aheadgame_t;

typedef struct
{
    int32_t tick;
    int32_t num;
    int16_t i, sect;
    int32_t x, y, z;
    bool    quote, mine;
} nnb_aheadsound_t;

typedef struct
{
    int16_t    sect;
    bool       have0;
    sectortype s[2];
    sectortype match;   // while drawn
} nnb_aheadsect_t;

typedef struct
{
    int16_t  wall;
    bool     have0;
    walltype w[2];
    walltype match;
} nnb_aheadwall_t;

// A predicted tick can reach a pickup before the eased, interpolated player
// has got there. Compare against the last body position actually drawn,
// before third-person offsets. This only gates speculative text. Real pickup
// rules, inventory changes and the match's eventual notice are untouched.
struct nnb_pickupview_t
{
    vec3_t pos;
    nnb_carframe_t car;
    bool valid;

    bool reached(vec3_t const &player, vec3_t const &item) const
    {
        if (!valid)
            return false;
        // A_FindPlayer in Duke and Redneck. Use the actual contact distance
        // from the script's tick, including height, rather than a fixed radius
        // that is wrong for mods. Follow the train between these two samples.
        auto distance = [&](vec3_t const &p) {
            return klabs(p.x - item.x) + klabs(p.y - item.y) + (klabs(p.z - item.z + (28 << 8)) >> 4);
        };
        auto shown = pos;
        car.place(shown);
        return distance(shown) <= distance(player);
    }
};

typedef struct nnb_ahead_t
{
    nnb_aheadgame_t const *game;
    int log;                      // testing aid: NNB_AHEADLOG=1

    // Last simulated tick where the player's inputs made a difference.
    // This is the end of the prediction window, not the snapshot at its
    // start. Only after playing this tick can the match take over again.
    int32_t touchedSprite[MAXSPRITES];
    int32_t touchedSect[MAXSECTORS];
    int32_t touchedWall[MAXWALLS];
    int     numTouched;
    // Since when the match has equalled what the run showed (the tick + 1;
    // 0: it does not).
    int32_t caughtSprite[MAXSPRITES];
    int32_t caughtSect[MAXSECTORS];
    int32_t caughtWall[MAXWALLS];
    // The match's sprites that are copies of what a run showed (made later by
    // the match): the tick it was made, -1: none.
    int32_t held[MAXSPRITES];
    int32_t matchTickNow;         // the tick the match runs now (NNB_AheadMatchTick)
    uint32_t viewFromRunAt;       // when the player's own view was last drawn as the run has it (NNB_AheadViewFromRun)
    int     numHeld;
    bool    hasNewProjectile;     // a local projectile still waiting for its match sprite

    // The runs.
    int32_t  runFrom, runTo;      // the ticks of the last run
    int32_t  runInputEnd;         // the end of this player's inputs then (runTo is capped)
    int32_t  runTick;             // the tick being run
    uint32_t runId;
    uint32_t newIn[MAXSPRITES];   // runId (in the run) or runId|1<<31 (the run without): made in it
    int32_t  born[MAXSPRITES];    // the tick it was made in
    // What made it, when that is not its owner (NNB_AheadCause): the vase
    // whose pieces these are. -1: its owner says.
    int16_t  cause[MAXSPRITES];
    // Its tile at the end of the tick it was made in (-1: that tick has not
    // ended), in the run and in the match alike: what a run showed and the
    // match's copy of it are known by it. (By the tile they have when they
    // are compared, an animated one, Shadow Warrior's star, was another
    // tile in the match, a picture or more after it was made, than at the
    // end of a run's tick: never taken for the one shown, it was drawn
    // again from the hand, and the run's beside it.)
    int16_t  bornPic[MAXSPRITES];
    // The muzzle position before any movement or lag compensation. A
    // launch recorded in the match and one from a predictive run can use
    // the same slot and run number. Keep their origins distinct.
    struct firedat_t { int32_t x, y, z; uint32_t run; int16_t sect; bool match; nnb_carframe_t car; } firedAt[MAXSPRITES];
    int16_t  made[NNB_AHEAD_SPAWNS];   // made in the run, in the tick being run
    int      numMade;
    // Keep just the fields used for confirmation. A sample of a moving
    // sector needs its wall pose from the same tick as the sprite.
    struct
    {
        vec3_t pos;
        nnb_carframe_t car;
        int16_t statnum, picnum;
        uint16_t cstat;
        int32_t hiddenUntil;   // tick after a predicted removal, zero otherwise
    } endSprite[MAXSPRITES];
    uint64_t hashWithout[2][MAXSPRITES];
    int16_t picWithout[MAXSPRITES]; // original occupant at the end of the comparison
    uint64_t sectWithout[2][MAXSECTORS];
    uint64_t wallWithout[2][MAXWALLS];
    bool     haveWithout;
    nnb_aheadsound_t heard[2][NNB_AHEAD_SOUNDS];
    int      numHeard[2];

    // The sprites the match has made since the last picture.
    int16_t  matchMade[NNB_AHEAD_SPAWNS];
    int      numMatchMade;
    bool     matchMadeLost;      // more than the list holds: all are looked at

    // The last run, as it is drawn.
    // <pic>: its sprite's own tile (the drawn one can be a view of it).
    // <born>: the tick the run made it in (-1: the match's): a projectile
    // that ends in a tick and one made in the same tick get the same sprite
    // (PowerSlave's flames, one after another), and the picture of the new
    // one is not blended from where the old one was (it swept back along the
    // whole stream from the far end).
    // The run's sprites the last picture drew (the first tsprite of each),
    // and how fast they went there: the picture after a new run goes on from
    // them (NNB_AheadAddTsprites). Two lists, the last picture's and this.
    // <when>: the moment drawn, as a handover's <at>.
    struct drawn_t
    {
        int16_t owner, tile;
        int16_t sect;
        int32_t born, x, y, z;
        float vx, vy, vz;
        double at;
        uint32_t runs;
        bool moving;
        int64_t when;
        nnb_spriteoffset_t offset;
    } drawn[2][NNB_AHEAD_DRAWN];
    int numDrawn[2], drawnNow;
    // <by>: what made the sprite, as the run had it (NNB_AheadOwner).
    struct ts_t
    {
        int16_t owner;
        bool made;
        int16_t pic;
        tspritetype t;
        int32_t born;
        int16_t by;
        int16_t flight;  // 1-based local path, 0 for other sprites
        nnb_carframe_t car;
    } ts[2][NNB_AHEAD_TSPRITES];
    // Several game ticks may elapse before the first picture of a shot. Keep
    // the actual poses for that interval. Replaying a prediction must keep
    // the same visual clock, including for several missiles fired together.
    struct launch_t
    {
        int32_t tick;
        int16_t pic, ordinal;
        double started;
        int32_t press;
        bool retimed;
        int16_t initialWait; // ticks at the muzzle on the first presentation
        struct
        {
            vec3_t pos;
            int32_t phase;
            int16_t sector;
            double time;
            nnb_spriteoffset_t offset;
        } picture;
    } previous[NNB_AHEAD_BORN];
    struct flight_t
    {
        launch_t launch;
        nnb_aheadstep_t step;
        // A replay of the confirmed sprite already includes the server's
        // latency compensation. Store its samples at that age in the same
        // timeline as the local launch, including the intervening rooms.
        int32_t confirmed;
        int16_t owner, matchOwner, advance, count;
        bool ended, missing, waiting;
        bool needsAppearance;   // use the game's own missile until its first rendered sample
        bool guided;
        enum { history = NNB_AHEAD_MAXTICKS + NNB_ZP_PATH + NNB_AHEAD_CARRY };
        tspritetype poses[history];
        nnb_carframe_t cars[history];
        tspritetype &pose(int n) { return poses[n % history]; }
        nnb_carframe_t &car(int n) { return cars[n % history]; }
        tspritetype drawn(int n)
        {
            auto t = pose(n);
            car(n).placeSprite(t);
            return t;
        }
    } flight[NNB_AHEAD_BORN];
    int numFlights, numPrevious;
    // Actual turns made between the muzzle and the first confirmation.
    // Retain these only until the next picture pairs each shot with its preview.
    struct
    {
        int32_t tick;
        int16_t sprite, count;
        uint16_t made;
        nnb_zppoint_t point[NNB_ZP_PATH];
    } guidedPath[NNB_AHEAD_BORN];
    int numGuidedPaths;
    double pictureTime, drawnTime;
    // Index in ts[1] of each tsprite added to the picture. The identifying
    // tile is the one at birth, even when the picture is an animation frame.
    int addedFrom, numAdded;
    int16_t addedSlot[NNB_AHEAD_TSPRITES];
    int      numTs[2];
    // The match's own projectiles that take over from a stand-in: where the
    // stand-in was drawn last, and when (in ticks of this player's, 65536 a
    // tick); slid over from there once a run has them (NNB_AheadHandOver).
    // <drawn>: the stand-in as the last picture drew it, and going on as it
    // went (<v> a ms, from <ms>): the slide is worked out at the next
    // picture (pend), from where it would be then.
    // <born>: the stand-in's (its record in drawn[]).
    struct handover_t { int16_t sprite, sect; int32_t tick; int32_t x, y, z; int64_t at; bool drawn; float vx, vy, vz; double ms; int32_t born; } handover[NNB_AHEAD_HANDOVERS];
    int      numHandover;
    struct pend_t { int16_t sprite, sect; int32_t tick; int32_t x, y, z; float vx, vy, vz; double at; uint32_t ms; int32_t born; } pend[NNB_AHEAD_HANDOVERS];
    int      numPend;
    // Made in the run's last tick (not in ts[0]): where the game draws them
    // at the start of that tick, blended from as from ts[0].
    struct start_t { int16_t owner; int32_t x, y, z; int16_t sect; nnb_carframe_t car; } start[NNB_AHEAD_BORN];
    int      numStart;
    // How far the match moved this player's own projectiles on for its lag
    // (NNB_FfMoved), in ms: the slide over from a stand-in takes three times
    // as long (a third faster than it flies, at most half).
    uint16_t movedOnMs[MAXSPRITES];
    uint8_t  hide[(MAXSPRITES + 7) >> 3];   // the match's not drawn
    uint8_t  attached[(MAXSPRITES + 7) >> 3]; // fixed to the geometry being interpolated
    uint8_t  hitscan[(MAXSPRITES + 7) >> 3]; // impact drawn by the shot preview
    uint8_t  ours[(MAXSPRITES + 7) >> 3];   // the run's own, in the record being made
    nnb_aheadsect_t sect[NNB_AHEAD_SECTORS];
    int      numSect;
    nnb_aheadwall_t wall[NNB_AHEAD_WALLS];
    int      numWall;
    bool     shown;               // there is something to draw
    int      smooth;              // of the picture being drawn (0..65536)
    bool     drawing;
    bool     putOff;              // the next NNB_AheadFrame runs nothing (NNB_AheadPutOff)
    int      killTelling;         // inside a game's account of a kill (NNB_AheadKillTold)

    // Time spent, for the budget.
    double   spentMs;
    double   totalMs;   // all the time runs took (testing aid: NNB_FRAMELOG)
    uint32_t spentSince;
    uint32_t runs, skipped;
    int32_t  actionUntil;  // last input through which a delayed shot can still start
    int      actionRuns;   // bounded extra passes after a short press on a busy client
    uint32_t seenLoads;    // last server state checked for launches between pictures
    double   msWithout, msWith, msRestore;   // testing aid: of the last run
    double   msNotes;                        // testing aid: of those, the notes at the run's end (not its ticks)
    // A two-part run compares against a first pass made before rendering.
    // Only resume it if the match is still where it was then.
    bool     half;
    bool     ranSincePicture;                   // a speculative pass already ran since the last presentation
    bool     startAfterPicture, splitInterrupted;
    int32_t  halfFrom, halfTo, halfInputEnd;
    int32_t  deferredInputEnd;  // comparison that ran out of drawing time
    uint32_t halfSeen, halfLoads;
    int      halfFields;
    double   halfMs, halfSaveMs;                // testing aid: the first part's
    double   avgMs;                             // what a run takes, on average (both parts)

    // A message the run gave, kept for the game's display (NNB_AheadKeepQuote).
    int      quoteNum;            // -1: none
    int32_t  quoteTick;
    int      quoteMatchLeft;
    nnb_pickupview_t pickupView;

    nnb_carframe_t train(int sect) const
    {
        return game && game->train ? game->train(sect) : nnb_carframe_t{};
    }
} nnb_ahead_t;

// One for the whole program, in the engine (engine.cpp), as glue/nnbzeroping.h's.
extern nnb_ahead_t *g_nnbAheadState;

static inline nnb_ahead_t &NNB_Ahead()
{
    auto &a = g_nnbAheadState;
    if (!a)
    {
        a = (nnb_ahead_t *)calloc(1, sizeof(nnb_ahead_t));
        for (auto &t : a->touchedSprite) t = -1;
        for (auto &t : a->touchedSect) t = -1;
        for (auto &t : a->touchedWall) t = -1;
        for (auto &t : a->held) t = -1;
        for (auto &t : a->bornPic) t = -1;
        a->runFrom = a->runTo = a->runInputEnd = -1;
        a->deferredInputEnd = a->actionUntil = -1;
        a->quoteNum = -1;
        a->log = getenv("NNB_AHEADLOG") ? atoi(getenv("NNB_AHEADLOG")) : 0;
    }
    return *a;
}

static inline nnb_carframe_t NNB_AheadTrainFrame(int sect)
{
    return g_nnbAheadState ? g_nnbAheadState->train(sect) : nnb_carframe_t{};
}

static inline void NNB_AheadPlayerDrawn(int sect, vec3_t pos)
{
    if (!g_nnbAhead && g_nnbAheadState)
        g_nnbAheadState->pickupView = { pos, g_nnbAheadState->train(sect), true };
}

static inline bool NNB_AheadBit(uint8_t const *b, int i) { return (b[i >> 3] >> (i & 7)) & 1; }
static inline void NNB_AheadSetBit(uint8_t *b, int i) { b[i >> 3] |= (uint8_t)(1 << (i & 7)); }

static inline void NNB_AheadForgetShown(nnb_ahead_t &a)
{
    a.hasNewProjectile = false;
    a.numFlights = a.numPrevious = 0;
    a.numTs[0] = a.numTs[1] = a.numSect = a.numWall = 0;
    memset(a.hide, 0, sizeof(a.hide));
    a.shown = false;
}

// Nothing is shown ahead any more (a new count of ticks, a level, the option
// off).
static inline void NNB_AheadReset(void)
{
    auto &a = NNB_Ahead();
    a.half = false;
    a.ranSincePicture = false;
    a.deferredInputEnd = -1;
    a.actionUntil = -1;
    a.actionRuns = 0;
    a.numGuidedPaths = 0;
    a.seenLoads = g_nnbStateLoads;
    a.startAfterPicture = a.splitInterrupted = false;
    a.pickupView.valid = false;
    if (!a.numTouched && !a.numHeld && !a.shown && a.runFrom < 0)
        return;
    if (a.log && (a.numTouched || a.numHeld))
        fprintf(stderr, "ahead: everything let go (%d touched, %d held) at %u ms\n", a.numTouched, a.numHeld, (unsigned)timerGetTicks());
    for (auto &t : a.touchedSprite) t = -1;
    for (auto &t : a.touchedSect) t = -1;
    for (auto &t : a.touchedWall) t = -1;
    for (auto &t : a.held) t = -1;
    memset(a.caughtSprite, 0, sizeof(a.caughtSprite));
    memset(a.caughtSect, 0, sizeof(a.caughtSect));
    memset(a.caughtWall, 0, sizeof(a.caughtWall));
    a.numTouched = a.numHeld = 0;
    a.numMatchMade = 0;
    a.matchMadeLost = false;
    a.numHandover = 0;
    a.numStart = 0;
    a.numDrawn[0] = a.numDrawn[1] = 0;
    a.numPend = 0;
    a.runFrom = a.runTo = a.runInputEnd = -1;
    a.quoteNum = -1;
    NNB_AheadForgetShown(a);
}

// ---------------------------------------------------------------------------
// What the game tells this module.
// ---------------------------------------------------------------------------

// The engine has made sprite <i> (NNB_ZpSpawn).
static inline void NNB_AheadSpawned(int i)
{
    if ((unsigned)i >= MAXSPRITES)
        return;
    auto &a = NNB_Ahead();
    if (!g_nnbAhead)
    {
        if (a.runFrom < 0)
            return;
        a.movedOnMs[i] = 0;
        a.firedAt[i].match = false;
        // Keep the actual launch tick through a burst of confirmed inputs.
        // The next picture can be several ticks later, even without loss.
        a.born[i] = a.matchTickNow;
        a.bornPic[i] = -1;
        // A predicted deletion hides the old occupant only. The next
        // allocation in the match may already be visible between runs.
        if (a.touchedSprite[i] >= 0 && (a.endSprite[i].statnum == MAXSTATUS || (a.endSprite[i].cstat & 32768)))
        {
            bitmap_clear(a.hide, i);
            a.touchedSprite[i] = -1;
            a.caughtSprite[i] = 0;
            a.numTouched--;
        }
        // Held, and made after: the one held has gone, and this is another
        // in its place (PowerSlave's flames, one after another: the new
        // one's hand-over from its stand-in was left out, and it leapt on by
        // the shooter's lag, 1000 units). Made again by its own tick, run
        // again after the host's state was taken, it is still the one held.
        if (a.held[i] >= 0 && a.matchTickNow > a.held[i])
        {
            a.held[i] = -1;
            a.numHeld--;
        }
        if (a.numMatchMade < NNB_AHEAD_SPAWNS)
            a.matchMade[a.numMatchMade++] = (int16_t)i;
        else
            a.matchMadeLost = true;
        return;
    }
    a.bornPic[i] = -1;
    // The run can recycle a thrown object's slot for one of its pieces.
    // Only the weapon code can mark the replacement as another launch.
    if (g_nnbAhead == 1 && !a.firedAt[i].match)
        a.firedAt[i].run = ~a.runId;
    bitmap_clear(a.hitscan, i);
    a.newIn[i] = a.runId | (g_nnbAhead == 2 ? 1u << 31 : 0);
    a.born[i] = a.runTick;
    a.cause[i] = -1;
    if (g_nnbAhead == 1 && a.numMade < NNB_AHEAD_SPAWNS)
        a.made[a.numMade++] = (int16_t)i;
}

static inline bool NNB_AheadMade(nnb_ahead_t const &a, int i) { return a.newIn[i] == a.runId; }

// The weapon preview owns the direct spark and puff. The world prediction
// can run before that preview has registered a tile, and a puff can change
// tile during a replay. Mark the exact instances, never all smoke in a room.
static inline void NNB_AheadHitscanImpact(int spark, int puff)
{
    if (g_nnbAhead == 1 && (NNB_ZpShown() & NNB_ZPF_HITSCAN))
    {
        auto &a = NNB_Ahead();
        if ((unsigned)spark < MAXSPRITES) NNB_AheadSetBit(a.hitscan, spark);
        if ((unsigned)puff < MAXSPRITES) NNB_AheadSetBit(a.hitscan, puff);
    }
}

// Two pictures of a run (the tick before last, the last) are of the same
// thing: the same sprite, made in the same tick (or the match's).
static inline bool NNB_AheadSameTs(nnb_ahead_t::ts_t const &x, nnb_ahead_t::ts_t const &y) { return x.owner == y.owner && x.born == y.born; }

// The tile sprite <i> is known by (bornPic): the one it had at the end of
// the tick it was made in, else (one made before the run, or the match's
// when its list was full) the one it has.
static inline int NNB_AheadPic(nnb_ahead_t const &a, int i) { return a.bornPic[i] >= 0 ? a.bornPic[i] : sprite[i].picnum; }

// A player's projectile <i> has just been made, before the match moves it on
// by that player's lag (the game's catch-up, nnbrewind.h, which runs it on
// several ticks at once and so animates it): it is known by the tile it has
// now. In the run and in the match alike, whether it is moved on or not.
static inline void NNB_AheadFired(int i)
{
    if ((unsigned)i >= MAXSPRITES || !g_nnbAheadState || sprite[i].statnum == MAXSTATUS)
        return;
    auto &a = *g_nnbAheadState;
    if (a.bornPic[i] < 0)
        a.bornPic[i] = sprite[i].picnum;
    if (g_nnbAhead == 1 || (!g_nnbAhead && a.runFrom >= 0))
        a.firedAt[i] = { sprite[i].x, sprite[i].y, sprite[i].z, a.runId, sprite[i].sectnum, !g_nnbAhead, a.train(sprite[i].sectnum) };
}

// The match is about to run a tick (NNB_ZpTick): what it made in the one
// before has its tile of then.
static inline void NNB_AheadMatchTick(void)
{
    if (g_nnbAhead || !g_nnbAheadState)
        return;
    auto &a = *g_nnbAheadState;
    a.matchTickNow = a.game ? a.game->tick() : -1;   // (every game counts the tick on after it)
    for (int k = 0; k < a.numMatchMade; k++)
    {
        int const i = a.matchMade[k];
        if (a.bornPic[i] < 0 && sprite[i].statnum != MAXSTATUS)
            a.bornPic[i] = sprite[i].picnum;
    }
}

// Sprite <i>, made just now, is a piece of sprite <cause> (what a thing that
// breaks throws, a vase's shards), or what it gave off (a missile's flames):
// the game's code that makes them says so, where their owner names nothing
// (Blood's gibs and effects). A piece of something this player broke in the
// run is then shown with it: the vase went at once, its pieces only came
// with the match, a round trip later. And the match's own is known as the
// run's was (NNB_AheadSeeMade), and as what a projectile drawn sliding in
// made (NNB_ZpCatchTsprites).
static inline void NNB_AheadCause(int i, int cause)
{
    if ((unsigned)i >= MAXSPRITES || (unsigned)cause >= MAXSPRITES || i == cause)
        return;
    if (!g_nnbAhead)
    {
        NNB_Zp().cause1[i] = (int16_t)(cause + 1);
        return;
    }
    if (!g_nnbAheadState)
        return;
    auto &a = *g_nnbAheadState;
    if ((a.newIn[i] & ~(1u << 31)) == a.runId)
        a.cause[i] = (int16_t)cause;
}

static inline int NNB_AheadOwner(nnb_ahead_t const &a, int i)
{
    int const owner = a.game && a.game->ownerOf ? a.game->ownerOf(i) : sprite[i].owner;
    if (owner >= 0 && owner != i)
        return owner;
    if (NNB_AheadMade(a, i))
        return a.cause[i] >= 0 ? a.cause[i] : owner;
    int const cause = NNB_Zp().cause1[i] - 1;   // (the match's)
    return cause >= 0 ? cause : owner;
}

// Where sprite <i> of the run comes from: 0 nothing of this player's; 1 its
// doing (something touched, or the match's copy of something shown); 2 one of
// its projectiles or what that made. Followed through the sprites made in the
// run. <fields>: what is shown (NNB_ZPF_...).
// What the player's gun makes itself (the shot, its spark and smoke) is the
// zero ping ledger's (nnbzeroping.h); what that makes besides, of another kind
// than the ledger stands for (Ion Fury's spark throws bits), is the run's.
static inline int NNB_AheadShotMade(int i)
{
    return (NNB_ZpShown() & NNB_ZPF_HITSCAN) && !NNB_ZpIsKind(sprite[i].picnum) ? 1 : 0;
}

// A projectile, as the game says; not one of the kinds the ledger stands for
// (Duke's hitscan spark is a projectile to the game).
static inline bool NNB_AheadIsProjectile(nnb_ahead_t const &a, int i)
{
    return a.game->isProjectile && a.game->isProjectile(i) && !NNB_ZpIsKind(sprite[i].picnum);
}

static inline int NNB_AheadOrigin(nnb_ahead_t const &a, int i, int me, int fields)
{
    if ((unsigned)i < MAXSPRITES && NNB_AheadBit(a.hitscan, i))
        return 0;
    int via = 0;
    int const first = i;
    for (int depth = 0; depth < NNB_AHEAD_OWNERS && (unsigned)i < MAXSPRITES; depth++)
    {
        if (i == me)
            return depth > 1 ? (via ? via : NNB_AheadShotMade(first)) : 0;   // (what the player makes itself is the gun's)
        // A sprite of the match's touched or held. (Not one the run made: in
        // the place of one of those the run let go, it is not that one.)
        bool const made = NNB_AheadMade(a, i);
        if (!made && (a.touchedSprite[i] >= 0 || a.held[i] >= 0))
            return (fields & NNB_ZPF_ENVIRONMENT) || a.held[i] >= 0 ? 1 : 0;
        if (!made)
            return 0;
        if (!via && NNB_AheadIsProjectile(a, i))
        {
            if (!(fields & NNB_ZPF_PROJECTILES))
                return 0;
            via = 2;
            // A projectile the player fires itself.
            if (depth == 0 && NNB_AheadOwner(a, i) == me)
                return 2;
        }
        int const o = NNB_AheadOwner(a, i);
        if (o == i)
            return 0;
        i = o;
    }
    return 0;
}

// The key in the ledger of a sound <num> made by sprite <i>: this player's own,
// another player's voice, or a sound of the world.
static inline int32_t NNB_AheadSoundKey(nnb_ahead_t const &a, int num, int i)
{
    if (i >= 0 && i == a.game->me())
        return NNB_ZP_SOUND | num;
    int const p = i >= 0 && a.game->playerOf ? a.game->playerOf(i) : -1;
    return p >= 0 ? (int32_t)NNB_ZP_VOICE | p : (int32_t)NNB_ZP_ENV | num;
}

// A kill is the match's to tell. In a run, this player's shot may kill a
// player the match will not see killed (that player had moved, or had more
// health than the run knew), and a player may die by the others' stand-in
// inputs; a message or a sound given early from the run is then a lie ("You
// killed X", "X killed you") that cannot be taken back. While a game tells of
// a kill (its obituary, its kill notice, its announcer), it holds one of
// these: the run's messages and sounds are left out, and the match's own are
// given when the match has the kill. A game also keeps its kill notices that
// live outside its saved state (Duke's KILLED / KILLED BY) out of runs and
// out of ticks run again, and sends no message about a kill to the others
// from either (Shadow Warrior's killer told everyone, in every run).
struct NNB_AheadKillTold
{
    NNB_AheadKillTold() { NNB_Ahead().killTelling++; }
    ~NNB_AheadKillTold() { NNB_Ahead().killTelling--; }
    NNB_AheadKillTold(NNB_AheadKillTold const &) = delete;
    NNB_AheadKillTold &operator=(NNB_AheadKillTold const &) = delete;
};

// A sound the game would start in a run: <num>, made by sprite <i> (-1: by a
// place) at <x, y, z> in sector <sect>. The game plays nothing itself while
// g_nnbAhead is set.
static inline void NNB_AheadHeard(int num, int i, int32_t x, int32_t y, int32_t z, int sect)
{
    auto &a = NNB_Ahead();
    if (a.killTelling)
        return;
    if (!g_nnbAhead || !a.game || num < 0 || num > 0xffffff)
        return;
    int const r = g_nnbAhead == 2;
    if (a.numHeard[r] >= NNB_AHEAD_SOUNDS)
        return;
    bool mine = false;
    if (!r && (unsigned)i < MAXSPRITES)
        mine = NNB_AheadOrigin(a, i, a.game->me(), NNB_ZpShown()) != 0;
    a.heard[r][a.numHeard[r]++] = { a.runTick, num, (int16_t)i, (int16_t)sect, x, y, z, false, mine };
}

// A message to this player in a run.
static inline void NNB_AheadQuote(int num)
{
    auto &a = NNB_Ahead();
    if (!g_nnbAhead || num < 0 || num > 0xffffff || a.killTelling)
        return;
    int const r = g_nnbAhead == 2;
    if (a.numHeard[r] < NNB_AHEAD_SOUNDS)
        a.heard[r][a.numHeard[r]++] = { a.runTick, num, -1, -1, 0, 0, 0, true, false };
}

static inline int32_t NNB_AheadTintKey(int r, int g, int b)
{
    return (clamp(r, 0, 255) << 16) | (clamp(g, 0, 255) << 8) | clamp(b, 0, 255);
}

// A tint of the screen in a run, for a game that keeps it outside the state
// of the match: the game adds nothing itself while g_nnbAhead is set. Given
// once, as a message is (NNB_AheadGive, the game's showTint), and left out
// by the match's tick when it comes (NNB_AheadTintedBefore).
static inline void NNB_AheadTint(int r, int g, int b)
{
    auto &a = NNB_Ahead();
    if (!g_nnbAhead || a.killTelling)
        return;
    int const w = g_nnbAhead == 2;
    if (a.numHeard[w] < NNB_AHEAD_SOUNDS)
        a.heard[w][a.numHeard[w]++] = { a.runTick, NNB_AHEAD_TINT_BIT | NNB_AheadTintKey(r, g, b), -1, -1, 0, 0, 0, true, false };
}

// For a game whose message to its player is part of the player's state (so
// the match's own cannot be left out): the game's showQuote keeps the run's
// message here, and its display shows it in place of the player's until the
// match gives its own (that one, or a newer one), or for <life> ticks.
// <now>: this player's own count of ticks (its inputs); <matchLeft>: the ticks
// the player's message has left in the match.
static inline void NNB_AheadKeepQuote(int num, int32_t now, int matchLeft)
{
    auto &a = NNB_Ahead();
    a.quoteNum = num, a.quoteTick = now, a.quoteMatchLeft = matchLeft;
}

// The display's message: false, the player's own; true, <num> with <left>
// ticks to go.
static inline bool NNB_AheadQuoteOver(int matchNum, int matchLeft, bool shownBefore, int32_t now, int life, int *num, int *left)
{
    auto &a = NNB_Ahead();
    if (a.quoteNum < 0)
        return false;
    int const l = life - (int)(now - a.quoteTick);
    // A longer lifetime usually means a new quote. When two pickups are
    // close together, confirmation of the first mustn't displace the second.
    if (l <= 1 || (matchNum == a.quoteNum && matchLeft > 1) || (matchLeft > a.quoteMatchLeft && !shownBefore))
    {
        a.quoteNum = -1;
        return false;
    }
    a.quoteMatchLeft = matchLeft;
    *num = a.quoteNum, *left = l;
    return true;
}

// The match starts sound <num> in its tick <tick> (made by sprite <i>): true
// when it was given before (it is then not played again).
static inline bool NNB_AheadPlayedBefore(int num, int i, int32_t tick)
{
    if (g_nnbAhead || num < 0 || num > 0xffffff || !(NNB_ZpShown() & (NNB_ZPF_ENVIRONMENT | NNB_ZPF_PROJECTILES)))
        return false;
    auto &a = NNB_Ahead();
    if (a.killTelling)
        return false;
    if (!a.game || a.runFrom < 0)
        return false;
    int32_t const key = NNB_AheadSoundKey(a, num, (unsigned)i < MAXSPRITES ? i : -1);
    int32_t const press = key == (NNB_ZP_SOUND | num)
        ? NNB_FireSoundOrigin(NNB_FireFeedback().at(tick), num, tick) : -1;
    return NNB_ZpMatch(tick, key, press);
}

// The match tints the screen in its tick <tick>: true when a run gave that
// tint before (it is then not given again).
static inline bool NNB_AheadTintedBefore(int r, int g, int b, int32_t tick)
{
    if (g_nnbAhead || !(NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) || NNB_Ahead().killTelling)
        return false;
    return NNB_Ahead().runFrom >= 0 && NNB_ZpMatch(tick, NNB_ZP_TINT | NNB_AheadTintKey(r, g, b));
}

static inline bool NNB_AheadQuotedBefore(int num, int32_t tick)
{
    if (g_nnbAhead || num < 0 || num > 0xffffff || !(NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) || NNB_Ahead().killTelling)
        return false;
    return NNB_Ahead().runFrom >= 0 && NNB_ZpMatchOrOwn(tick, NNB_ZP_QUOTE | num);
}

// ---------------------------------------------------------------------------
// The runs.
// ---------------------------------------------------------------------------

static inline uint64_t NNB_AheadHashBytes(void const *p, size_t n, uint64_t h)
{
    auto b = (uint8_t const *)p;
    for (; n >= 8; b += 8, n -= 8)
    {
        uint64_t v;
        memcpy(&v, b, 8);
        h = (h ^ v) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    for (; n; n--)
        h = (h ^ *b++) * 0x100000001b3ull;
    return h;
}

static inline uint64_t NNB_AheadSpriteHash(nnb_ahead_t const &a, int i)
{
    if (sprite[i].statnum == MAXSTATUS)
        return 0;
    uint64_t h = NNB_AheadHashBytes(&sprite[i], sizeof(spritetype), 0xcbf29ce484222325ull);
    if (a.game->spriteHash)
        h = a.game->spriteHash(i, h);
    return h | 1;
}

static inline uint64_t NNB_AheadSectHash(int s) { return NNB_AheadHashBytes(&sector[s], sizeof(sectortype), 0xcbf29ce484222325ull); }
static inline uint64_t NNB_AheadWallHash(int w) { return NNB_AheadHashBytes(&wall[w], sizeof(walltype), 0xcbf29ce484222325ull); }

static inline void NNB_AheadTouchSprite(nnb_ahead_t &a, int i)
{
    if (a.touchedSprite[i] < 0 && a.log >= 2)
        fprintf(stderr, "ahead: sprite %d (tile %d) touched in tick %d at %u ms\n", i, (int)sprite[i].picnum, (int)a.runTick, (unsigned)timerGetTicks());
    if (a.touchedSprite[i] < 0)
    {
        // A predicted impact can delete the sprite before the first
        // record, with no comparison run to recover its original tile.
        a.endSprite[i].picnum = sprite[i].picnum;
        a.endSprite[i].hiddenUntil = 0;
        a.numTouched++;
    }
    a.touchedSprite[i] = a.runTick;
}

// A rocket that is already in the starting snapshot hits in *both* runs.
// The comparison alone then misses the victim and all its pieces. The
// game knows who actually dealt lethal damage. Connect just that victim
// to this player's impact, following normal sprite ownership for the
// pieces. The match still owns damage, frags, messages and death sounds.
static inline void NNB_AheadDestroyed(int victim, int source)
{
    if (g_nnbAhead != 1 || (unsigned)victim >= MAXSPRITES || source < 0 ||
        !(NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) || !g_nnbAheadState)
        return;
    auto &a = *g_nnbAheadState;
    if (!a.game || source != a.game->me() || victim == source || NNB_AheadMade(a, victim))
        return;
    NNB_AheadTouchSprite(a, victim);
}

static inline void NNB_AheadTouchSect(nnb_ahead_t &a, int i)
{
    if (a.touchedSect[i] < 0)
    {
        if (a.log)
            fprintf(stderr, "ahead: sector %d touched in tick %d at %u ms\n", i, (int)a.runTick, (unsigned)timerGetTicks());
        a.numTouched++;
    }
    a.touchedSect[i] = a.runTick;
}

static inline void NNB_AheadTouchWall(nnb_ahead_t &a, int i)
{
    if (a.touchedWall[i] < 0)
    {
        if (a.log)
            fprintf(stderr, "ahead: wall %d (tile %d) touched in tick %d at %u ms\n", i, (int)wall[i].picnum, (int)a.runTick, (unsigned)timerGetTicks());
        a.numTouched++;
    }
    a.touchedWall[i] = a.runTick;
}

// Each portal shares endpoints with a wall in the adjoining sector.
// Drawing only the moving side can leave a gap behind it.
static inline void NNB_AheadTouchGeometry(nnb_ahead_t &a, int i)
{
    NNB_AheadTouchSect(a, i);
    for (int w = sector[i].wallptr, end = w + sector[i].wallnum; w < end; ++w)
    {
        NNB_AheadTouchWall(a, w);
        int const back = wall[w].nextwall;
        if ((unsigned)back < (unsigned)numwalls && (unsigned)wall[back].point2 < (unsigned)numwalls)
            NNB_AheadTouchWall(a, wall[back].point2);
    }
}

// The run without, at the end of slot <s> (0: before its last tick, 1: after).
static inline void NNB_AheadNoteWithout(nnb_ahead_t &a, int s)
{
    if (a.game->record)
        a.game->record(s, true);
    // Compare the original occupants only. An allocation in either
    // simulation means the match sprite in that slot no longer exists.
    for (int i = 0; i < MAXSPRITES; i++)
    {
        a.hashWithout[s][i] = a.newIn[i] == (a.runId | (1u << 31)) ? 0 : NNB_AheadSpriteHash(a, i);
        if (s == 1 && a.hashWithout[s][i])
            a.picWithout[i] = sprite[i].picnum;
    }
    for (int i = 0; i < numsectors; i++)
        a.sectWithout[s][i] = NNB_AheadSectHash(i);
    for (int i = 0; i < numwalls; i++)
        a.wallWithout[s][i] = NNB_AheadWallHash(i);
}

// After the run's last tick is kept (ts[1]): the sprites made in it, not
// there before it (a rocket just fired), where the game would draw them at
// the start of the tick (from where they were made). Blended from there,
// they fly out; else each stood still where the tick left it, a picture or
// two, until the next run.
static inline void NNB_AheadNoteBorn(nnb_ahead_t &a)
{
    a.numStart = 0;
    int16_t born[NNB_AHEAD_BORN];
    int numBorn = 0;
    for (int k = 0; k < a.numTs[1] && numBorn < NNB_AHEAD_BORN; k++)
    {
        int const o = a.ts[1][k].owner;
        if (!a.ts[1][k].made || (unsigned)o >= MAXSPRITES)
            continue;
        bool before = false;
        for (int m = 0; m < a.numTs[0] && !before; m++)
            before = NNB_AheadSameTs(a.ts[0][m], a.ts[1][k]);
        for (int b = 0; b < numBorn && !before; b++)
            before = born[b] == o;
        if (!before)
            born[numBorn++] = (int16_t)o;
    }
    if (!numBorn)
        return;
    spritesortcnt = 0;
    for (int b = 0; b < numBorn; b++)
        renderAddTSpriteFromSprite(born[b]);
    a.game->analyze(0);
    for (int j = 0; j < spritesortcnt && a.numStart < NNB_AHEAD_BORN; j++)
    {
        int const o = tsprite[j].owner;
        bool first = false;
        for (int b = 0; b < numBorn; b++)
            if (born[b] == o)
                first = true, born[b] = -1;
        if (!first)
            continue;
        int32_t x = tsprite[j].x, y = tsprite[j].y, z = tsprite[j].z;
        // Drawn where it ends: from where it was fired, as far from there as
        // the game draws it from its sprite.
        auto const &f = a.firedAt[o];
        bool const fired = !f.match && f.run == a.runId;
        if (fired)
            for (int k = 0; k < a.numTs[1]; k++)
                if (a.ts[1][k].owner == o)
                {
                    auto const &t1 = a.ts[1][k].t;
                    if (t1.x == x && t1.y == y && t1.z == z)
                        x = f.x + (x - sprite[o].x), y = f.y + (y - sprite[o].y), z = f.z + (z - sprite[o].z);
                    break;
                }
        a.start[a.numStart++] = { (int16_t)o, x, y, z, fired ? f.sect : tsprite[j].sectnum,
                                  fired ? f.car : a.train(tsprite[j].sectnum) };
    }
}

// The run, at slot <s>: what differs from the run without is touched; the
// sprites, sectors and walls shown are kept as the game draws them.
static inline void NNB_AheadRecord(nnb_ahead_t &a, int s, int fields)
{
    auto const &g = *a.game;
    if (s == 0)
        memset(a.attached, 0, sizeof(a.attached));
    if (g.record)
        g.record(s, false);
    int const me = g.me();
    bool const env = (fields & NNB_ZPF_ENVIRONMENT) && a.haveWithout;

    // Sprites.
    int const keepCount = spritesortcnt;
    spritesortcnt = 0;
    if (s == 1)
    {
        a.hasNewProjectile = false;
        memset(a.hide, 0, sizeof(a.hide));
    }
    memset(a.ours, 0, sizeof(a.ours));
    static int16_t later[MAXSPRITES];
    int numLater = 0;
    // What the run changed of the match's sprites first: a sprite made in
    // the run is shown by what made it (NNB_AheadOrigin), which can come
    // after it in the list (a vase and its pieces).
    if (env)
        for (int i = 0; i < MAXSPRITES; i++)
            if (i != me && (NNB_AheadMade(a, i) ? a.hashWithout[s][i] != 0
                           : NNB_AheadSpriteHash(a, i) != a.hashWithout[s][i]
                             && (!g.mayShow || sprite[i].statnum == MAXSTATUS || g.mayShow(i))))
                NNB_AheadTouchSprite(a, i);
    for (int i = 0; i < MAXSPRITES; i++)
    {
        bool const made = NNB_AheadMade(a, i);
        if (i == me || (!made && NNB_ZpIsHidden(i)))
            continue;
        auto const &obj = sprite[i];
        bool const alive = obj.statnum != MAXSTATUS;
        bool const tracked = a.touchedSprite[i] >= 0 || (!made && a.held[i] >= 0);
        // Deleting a prop can erase its tile (SW poisons the freed sprite)
        // or immediately reuse the slot for debris. Remember the original
        // separately from whatever the shot made in its place.
        if (s == 1 && (made || !alive) && tracked)
        {
            NNB_AheadSetBit(a.hide, i);
            auto &end = a.endSprite[i];
            int16_t const pic = env && a.hashWithout[s][i] ? a.picWithout[i] : end.picnum;
            end = { {}, {}, MAXSTATUS, pic, 0, a.runTick + 1 };
        }
        if (!alive)
            continue;
        bool const ours = made ? NNB_AheadOrigin(a, i, me, fields) != 0 : tracked;
        if (!ours)
            continue;
        if (s == 1 && !made)
        {
            NNB_AheadSetBit(a.hide, i);   // the match's own is drawn as the run has it, or is gone
            auto &end = a.endSprite[i];
            // A replay can temporarily miss the impact, e.g. a napalm
            // shot already in flight but not yet seen in a snapshot.
            // Don't redraw the intact prop between the explosion and
            // its tick in the match. A real allocation releases the slot
            // in AheadSpawned, and a rejected hit can then show normally.
            if (!(obj.cstat & 32768) && a.touchedSprite[i] >= 0 &&
                a.runFrom < end.hiddenUntil && obj.picnum == end.picnum)
                continue;
            bool const hidden = (obj.cstat & 32768) != 0;
            int16_t const pic = hidden && env && a.hashWithout[s][i] ? a.picWithout[i] : obj.picnum;
            end = { obj.xyz, a.train(obj.sectnum), (int16_t)obj.statnum, pic,
                    (uint16_t)obj.cstat, hidden ? a.runTick + 1 : 0 };
        }
        NNB_AheadSetBit(a.ours, i);
        if ((unsigned)obj.sectnum >= (unsigned)numsectors || (obj.cstat & 32768))
            continue;
        // Projectiles first, the rest after: when there are more than
        // there is room for (the smoke of many rockets), what is left out
        // is not the rocket.
        if (NNB_AheadIsProjectile(a, i))
        {
            if (s == 1 && made)
                a.hasNewProjectile = true;
            if (spritesortcnt < min(NNB_AHEAD_TSPRITES / 2, maxspritesonscreen - 1))
                renderAddTSpriteFromSprite(i);
        }
        else if (numLater < MAXSPRITES)
            later[numLater++] = (int16_t)i;
    }
    for (int k = 0; k < numLater && spritesortcnt < min(NNB_AHEAD_TSPRITES / 2, maxspritesonscreen - 1); k++)
        renderAddTSpriteFromSprite(later[k]);
    if (spritesortcnt)
        g.analyze(65536);
    a.numTs[s] = 0;
    for (int j = 0; j < spritesortcnt && a.numTs[s] < NNB_AHEAD_TSPRITES; j++)
    {
        int const o = tsprite[j].owner;
        // Only what the run's own make: the game's pass also adds a picture
        // of its own for sprites it did not get (Ion Fury's skull over each
        // pickup to come back, NNBuild's), drawn by the match's pass as well.
        // (Two skulls spun over a pickup this player had taken.)
        if ((unsigned)o >= MAXSPRITES || !NNB_AheadBit(a.ours, o))
            continue;
        bool const made = NNB_AheadMade(a, o);
        a.ts[s][a.numTs[s]++] = { (int16_t)o, made, (int16_t)NNB_AheadPic(a, o), tsprite[j], made ? a.born[o] : -1, (int16_t)NNB_AheadOwner(a, o), 0, a.train(tsprite[j].sectnum) };
    }
    if (s == 1)
        NNB_AheadNoteBorn(a);
    spritesortcnt = keepCount;

    // Sectors and walls.
    if (env)
    {
        for (int i = 0; i < numsectors; i++)
            if (NNB_AheadSectHash(i) != a.sectWithout[s][i])
                NNB_AheadTouchSect(a, i);
        for (int i = 0; i < numwalls; i++)
            if (NNB_AheadWallHash(i) != a.wallWithout[s][i])
                NNB_AheadTouchWall(a, i);
    }
    if (s == 0)
        a.numSect = a.numWall = 0;
    int n = 0;
    for (int i = 0; i < numsectors && a.numTouched; i++)
    {
        if (a.touchedSect[i] < 0)
            continue;
        if (s == 0)
        {
            if (a.numSect < NNB_AHEAD_SECTORS)
            {
                auto &o = a.sect[a.numSect++];
                o.sect = (int16_t)i;
                o.have0 = true;
                o.s[0] = sector[i];
            }
            continue;
        }
        for (; n < a.numSect && a.sect[n].sect < i; n++)
            ;
        if (n < a.numSect && a.sect[n].sect == i)
            a.sect[n].s[1] = sector[i];
        else if (a.numSect < NNB_AHEAD_SECTORS)
        {
            // Touched in the last tick: no blend.
            memmove(&a.sect[n + 1], &a.sect[n], sizeof(a.sect[0]) * (a.numSect - n));
            a.numSect++;
            auto &o = a.sect[n];
            o.sect = (int16_t)i;
            o.have0 = false;
            o.s[0] = o.s[1] = sector[i];
        }
    }
    n = 0;
    for (int i = 0; i < numwalls && a.numTouched; i++)
    {
        if (a.touchedWall[i] < 0)
            continue;
        if (s == 0)
        {
            if (a.numWall < NNB_AHEAD_WALLS)
            {
                auto &o = a.wall[a.numWall++];
                o.wall = (int16_t)i;
                o.have0 = true;
                o.w[0] = wall[i];
            }
            continue;
        }
        for (; n < a.numWall && a.wall[n].wall < i; n++)
            ;
        if (n < a.numWall && a.wall[n].wall == i)
            a.wall[n].w[1] = wall[i];
        else if (a.numWall < NNB_AHEAD_WALLS)
        {
            memmove(&a.wall[n + 1], &a.wall[n], sizeof(a.wall[0]) * (a.numWall - n));
            a.numWall++;
            auto &o = a.wall[n];
            o.wall = (int16_t)i;
            o.have0 = false;
            o.w[0] = o.w[1] = wall[i];
        }
    }
}

static inline void NNB_AheadPose(tspritetype &, int32_t, int32_t, int32_t, int16_t, int);

// Some games schedule weapon callbacks without a separate trigger ID.
// When the host substitutes a neutral input, the same shot can be moved
// several times or even disappear for one replay. Keep the trajectories
// which were already on screen and could have come from this input.
static inline void NNB_AheadDelayedTrigger(int32_t tick)
{
    if (!g_nnbAheadState)
        return;
    auto &a = *g_nnbAheadState;
    for (int n = 0; n < a.numFlights; ++n)
    {
        auto &f = a.flight[n];
        if (f.confirmed < 0 && f.launch.press < 0 && f.launch.started >= 0. && f.count >= 2
            && tick <= f.launch.tick && f.launch.tick - tick < NNB_AHEAD_MAXTICKS)
            f.waiting = true;
    }
}

// Preserve simultaneous projectiles in spawn order. Sprite indices are local
// to one simulated world and may change when a newer snapshot is loaded.
static inline nnb_ahead_t::flight_t *NNB_AheadLaunch(nnb_ahead_t &a, int i, int32_t press = -1, bool match = false)
{
    auto const &origin = a.firedAt[i];
    if (origin.match != match || origin.run != a.runId || !NNB_AheadIsProjectile(a, i))
        return nullptr;
    nnb_ahead_t::launch_t launch = { a.born[i], a.bornPic[i], 0, -1., press, false, 0, {} };
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto const &existing = a.flight[j];
        if (!existing.waiting && existing.launch.tick == launch.tick && existing.launch.pic == launch.pic)
        {
            if (existing.owner == i) return nullptr;
            ++launch.ordinal;
        }
    }
    int slot = a.numFlights;
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto const &old = a.flight[j];
        if (old.waiting && old.launch.press == press && old.launch.pic == launch.pic && old.launch.ordinal == launch.ordinal
            && (press >= 0 || (launch.tick >= old.launch.tick && launch.tick - old.launch.tick <= NNB_AHEAD_CARRY)))
        {
            slot = j;
            launch.started = old.launch.started;
            launch.picture = old.launch.picture;
            launch.initialWait = old.launch.initialWait;
            launch.retimed = old.launch.retimed || launch.tick != old.launch.tick;
            break;
        }
    }
    if (slot >= NNB_AHEAD_BORN)
        return nullptr;
    for (int j = 0; slot == a.numFlights && j < a.numPrevious; ++j)
    {
        auto const &old = a.previous[j];
        if (old.tick == launch.tick && old.pic == launch.pic && old.ordinal == launch.ordinal)
        {
            launch.started = old.started;
            launch.picture = old.picture;
            launch.initialWait = old.initialWait;
            launch.retimed = old.retimed;
            break;
        }
    }
    auto &f = a.flight[slot];
    f.launch = launch;
    f.owner = (int16_t)i;
    f.step = a.game->launchStep ? a.game->launchStep(i) : nnb_aheadstep_t{};
    f.guided = a.game->guidedAge && a.game->guidedAge(i) > 0;
    f.confirmed = -1;
    f.matchOwner = -1;
    f.advance = 0;
    f.count = 0;
    f.ended = f.missing = f.waiting = f.needsAppearance = false;
    if (slot == a.numFlights)
        ++a.numFlights;
    return &f;
}

// Record the game's own rendered position. In particular Shadow Warrior
// advances a star every second tick and interpolates its intermediate pose.
// Only the shooter's live missiles need this pass. It never advances a
// projectile, plays a sound or changes the authoritative simulation.
static inline void NNB_AheadStartFlights(nnb_ahead_t &a, int32_t from)
{
    int kept = 0;
    a.numPrevious = 0;
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto &f = a.flight[j];
        if (f.confirmed < 0 || f.confirmed >= from)
        {
            // While the host carries a late click forward, an entire
            // replay can contain no trigger at all. Retain the last
            // trajectory until the same press is simulated again.
            if (f.confirmed < 0 && f.count >= 2 && f.launch.started >= 0. && from - f.launch.tick <= NNB_AHEAD_CARRY)
            {
                auto const &event = NNB_FireFeedback().at(f.launch.tick);
                bool const postponed = event.postponed && event.shot == f.launch.press && event.confirmed < 0
                                       && from - event.firstOpen <= NNB_FIRE_MATCH_TICKS;
                if (f.launch.press < 0 ? f.waiting : postponed)
                {
                    f.waiting = true;
                    if (kept != j)
                        a.flight[kept] = f;
                    ++kept;
                    continue;
                }
            }
            a.previous[a.numPrevious++] = f.launch;
            continue;
        }
        if (a.held[f.matchOwner] != f.confirmed)
            continue;
        f.owner = f.matchOwner;
        f.ended = f.missing = f.waiting = false;
        // Keep only the history preceding this run. Re-simulate the rest.
        f.count = (int16_t)min<int>(f.count, from - f.confirmed + f.advance + 1);
        if (kept != j)
            a.flight[kept] = f;
        ++kept;
    }
    a.numFlights = kept;
}

static inline void NNB_AheadMuzzlePose(nnb_ahead_t::flight_t &f, nnb_ahead_t::firedat_t const &origin, tspritetype const &t)
{
    f.car(f.count) = origin.car;
    auto &start = f.pose(f.count++);
    start = t;
    start.x = origin.x;
    start.y = origin.y;
    start.z = origin.z;
    start.sectnum = origin.sect;
}

// A late packet can leave a gap between the last preview and a confirmed
// sample. Fill it once, in simulation time, including any portal crossing.
static inline void NNB_AheadAppendPose(nnb_ahead_t::flight_t &f, tspritetype const &t, int age, nnb_carframe_t car = {})
{
    if (!f.count || age <= 0 || age > NNB_AHEAD_KEEP_TICKS + f.history)
        return;
    if (f.count < age)
    {
        int const last = f.count - 1;
        auto const p = f.drawn(last);
        for (int n = max<int>(f.count, age + 1 - f.history); n < age; ++n)
        {
            auto &gap = f.pose(n);
            gap = t;
            // Both gap endpoints are now in this simulation tick's car.
            f.car(n) = car;
            NNB_AheadPose(gap, p.x, p.y, p.z, p.sectnum, ((n - last) << 16) / (age - last));
        }
    }
    f.pose(age) = t;
    f.car(age) = car;
    f.count = (int16_t)(age + 1);
}

static inline void NNB_AheadSampleFlights(nnb_ahead_t &a)
{
    int const keep = spritesortcnt;
    spritesortcnt = 0;
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto &f = a.flight[j];
        int const i = f.owner;
        if (f.ended || f.waiting)
            continue;
        if (sprite[i].statnum == MAXSTATUS || !NNB_AheadIsProjectile(a, i)
            || (f.confirmed < 0 ? a.born[i] != f.launch.tick : NNB_AheadMade(a, i))
            || (sprite[i].cstat & 32768) || (unsigned)sprite[i].sectnum >= (unsigned)numsectors)
            f.ended = true;
        else if (spritesortcnt < maxspritesonscreen - 1)
            renderAddTSpriteFromSprite(i);
    }
    if (spritesortcnt)
        a.game->analyze(65536);
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto &f = a.flight[j];
        if (f.ended || f.waiting)
            continue;
        for (int k = 0; k < spritesortcnt; ++k)
        {
            auto const &t = tsprite[k];
            if (t.owner != f.owner || !t.xrepeat || !t.yrepeat)
                continue;
            if (!f.count)
                NNB_AheadMuzzlePose(f, a.firedAt[f.owner], t);
            // The first sample from the game's animation pass supplies
            // the directional tile and shading for a missed launch.
            if (f.needsAppearance)
            {
                for (int n = 0; n < min<int>(f.count, f.history); ++n)
                {
                    auto &pose = f.pose(n);
                    auto const xyz = pose.xyz;
                    auto const sectorNumber = pose.sectnum;
                    pose = t;
                    pose.xyz = xyz;
                    pose.sectnum = sectorNumber;
                }
                f.needsAppearance = false;
            }
            int const age = a.runTick - (f.confirmed < 0 ? f.launch.tick : f.confirmed) + f.advance + 1;
            NNB_AheadAppendPose(f, t, age, a.train(t.sectnum));
            break;
        }
    }
    spritesortcnt = keep;
}

// If a short flight ended between two pictures, the final tick alone
// contains only the explosion. Keep its earlier poses until presentation
// reaches the contact. No extra entry if the sprite survived this run.
static inline void NNB_AheadBindFlights(nnb_ahead_t &a)
{
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto &f = a.flight[j];
        if (f.count < 2)
            continue;
        int32_t const born = f.confirmed < 0 ? f.launch.tick : -1;
        int k = f.waiting ? a.numTs[1] : 0;
        for (; k < a.numTs[1]; ++k)
            if (a.ts[1][k].owner == f.owner && a.ts[1][k].born == born && a.ts[1][k].t.statnum == f.pose(f.count-1).statnum)
                break;
        if (k == a.numTs[1])
        {
            if ((!f.ended && !f.waiting) || k >= NNB_AHEAD_TSPRITES)
                continue;
            f.missing = true;
            a.ts[1][a.numTs[1]++] = { f.owner, born >= 0, f.launch.pic, f.pose(f.count-1), born, -1, 0, f.car(f.count-1) };
        }
        a.ts[1][k].flight = (int16_t)(j + 1);
    }
}

static inline void NNB_AheadNoteMade(nnb_ahead_t &a, int fields)
{
    int const me = a.game->me();
    for (int k = 0; k < a.numMade; k++)
    {
        int const i = a.made[k];
        if (sprite[i].statnum == MAXSTATUS || !NNB_AheadMade(a, i))
            continue;
        if (a.bornPic[i] < 0)
            a.bornPic[i] = sprite[i].picnum;
        int const origin = NNB_AheadOrigin(a, i, me, fields);
        auto const &event = NNB_FireFeedback().at(a.born[i]);
        // A fragment can share the original's owner, tile and status
        // (Blood's napalm splits into two smaller napalm balls). Give
        // those actors their own effects, without spending a fire press.
        auto const &launch = a.firedAt[i];
        bool const fragment = origin && NNB_AheadIsProjectile(a, i) && (launch.match || launch.run != a.runId);
        int32_t const press = origin == 2 && !fragment ? NNB_FireOrigin(event, event.weapon, a.born[i]) : -1;
        if (origin)
            NNB_ZpAhead(a.born[i], (fragment ? NNB_ZP_FRAGMENT : NNB_ZP_SPRITE) | (a.bornPic[i] & 0xffff), press);
        if (origin == 2 && !fragment)
            NNB_AheadLaunch(a, i, press);
    }
    if (a.numFlights)
        NNB_AheadSampleFlights(a);
    a.numMade = 0;
}

// The game draws this player's own view as the run has it (a turret it
// works, Shadow Warrior): the runs are not left out for time as readily.
static inline void NNB_AheadViewFromRun(void)
{
    if (g_nnbAheadState)
        g_nnbAheadState->viewFromRunAt = NNB_ActiveTimestamp(timerGetTicks());
}

// <smooth>: from the run's tick before last (0) to its last (65536), and on
// past it as far as the player's own view has moved on since the run (a run
// left out for the time it takes).
static inline int32_t NNB_AheadBlend(int32_t a0, int32_t a1, int smooth) { return a0 + (int32_t)((((int64_t)a1 - a0) * smooth) >> 16); }

static inline bool NNB_AheadWarp(int32_t x, int32_t y, int32_t z, int16_t sect, tspritetype const &to)
{
    if (sect == to.sectnum)
        return false;
    return llabs((int64_t)to.x - x) > 4096 || llabs((int64_t)to.y - y) > 4096 || llabs((int64_t)to.z - z) > (4096 << 4)
        || NNB_ZpTrorTransition({ x, y, z, sect, 0 }, { to.x, to.y, to.z, to.sectnum, 0 });
}

// Keep positions in the coordinate space where they were simulated. Only
// use the near sector as a search seed when the path actually crossed a wall.
static inline void NNB_AheadPose(tspritetype &t, int32_t x, int32_t y, int32_t z, int16_t sect, int smooth)
{
    if (NNB_AheadWarp(x, y, z, sect, t))
    {
        // The last two samples can straddle a translated portal. The
        // next picture may be past the second sample. Carry the velocity
        // in the destination room until the next run, including during
        // the wall check below. A teleport with no transform still snaps.
        nnb_zppoint_t sample = { x, y, z, sect, 0 };
        bool const linked = smooth > 0 && NNB_ZpLinkSample({ x, y, z, sect, 0 },
            { t.x, t.y, t.z, t.sectnum, 0 }, smooth, sample);
        if (!linked && smooth >= 65536)
            return;
        if (smooth > 65536)
        {
            int16_t actual = sample.sect;
            updatesectorz(sample.x, sample.y, sample.z, &actual);
            if ((unsigned)actual < (unsigned)numsectors)
                sample.sect = actual;
        }
        t.x = sample.x, t.y = sample.y, t.z = sample.z, t.sectnum = sample.sect;
        return;
    }
    t.x = NNB_AheadBlend(x, t.x, smooth);
    t.y = NNB_AheadBlend(y, t.y, smooth);
    t.z = NNB_AheadBlend(z, t.z, smooth);
    if (sect != t.sectnum || (smooth > 65536 && (x != t.x || y != t.y || z != t.z)))
    {
        int16_t actual = smooth < 65536 ? sect : t.sectnum;
        updatesectorz(t.x, t.y, t.z, &actual);
        if ((unsigned)actual < (unsigned)numsectors)
            t.sectnum = actual;
    }
}

// A replay of a retimed trigger may still end below a portal that the
// displayed missile has already reached. Check the two sides separately.
// A single visibility test across translated coordinates can alternately
// stop the missile on the ceiling and draw it outside either room.
static inline bool NNB_AheadClearFlight(tspritetype const &last, tspritetype &t)
{
    nnb_zppoint_t a = { last.x, last.y, last.z, last.sectnum, 0 };
    nnb_zppoint_t b = { t.x, t.y, t.z, last.sectnum, 0 };
    if ((unsigned)a.sect >= (unsigned)numsectors)
        return false;
    int hops = 0;
    for (; a.z != b.z && hops < NNB_AHEAD_CARRY; ++hops)
    {
        bool const down = b.z > a.z;
        int const cf = down ? YAX_FLOOR : YAX_CEILING;
        nnb_zplink_t link = {};
        int next = g_nnbZp.linkedRooms ? g_nnbZp.linkedRooms(a.sect, cf, b, &link) : -1;
        if (next < 0)
        {
            next = yax_getneighborsect(b.x, b.y, a.sect, cf);
            if ((unsigned)next >= (unsigned)numsectors)
                break;
            link.entryZ = down ? getflorzofslope(a.sect, b.x, b.y) : getceilzofslope(a.sect, b.x, b.y);
            link.exitZ = down ? getceilzofslope(next, b.x, b.y) : getflorzofslope(next, b.x, b.y);
            if (link.entryZ != link.exitZ)
                break;
        }
        if ((unsigned)next >= (unsigned)numsectors || next == a.sect
            || (down ? link.entryZ < a.z || link.entryZ > b.z : link.entryZ > a.z || link.entryZ < b.z))
            break;
        auto crossing = [&](int32_t p, int32_t q) {
            return (int32_t)(p + ((int64_t)q - p) * ((int64_t)link.entryZ - a.z) / ((int64_t)b.z - a.z));
        };
        int32_t const x = crossing(a.x, b.x), y = crossing(a.y, b.y);
        if (!inside(x, y, a.sect))
            break;
        int const sign = down ? 1 : -1;
        if (!inside(x + link.dx, y + link.dy, next)
            || !cansee(a.x, a.y, a.z, a.sect, x, y, link.entryZ - sign, a.sect))
            return false;
        a = { x + link.dx, y + link.dy, link.exitZ, (int16_t)next, 0 };
        b.x += link.dx;
        b.y += link.dy;
        b.z += link.exitZ - link.entryZ;
        b.sect = a.sect;
    }
    if (hops)
    {
        int16_t actual = a.sect;
        updatesectorz(b.x, b.y, b.z, &actual);
        if ((unsigned)actual >= (unsigned)numsectors)
            return false;
        t.x = b.x, t.y = b.y, t.z = b.z, t.sectnum = actual;
    }
    return (unsigned)t.sectnum < (unsigned)numsectors && cansee(a.x, a.y, a.z, a.sect, t.x, t.y, t.z, t.sectnum);
}

// A replay may change the target's movement or the random phase of a
// spiral. Compare the two paths at the *same* flight age. Extrapolating
// the previous velocity here would damp the script's intended turns.
static inline void NNB_AheadGuidePicture(nnb_ahead_t::flight_t &f, tspritetype &t, int phase, double now)
{
    auto &last = f.launch.picture;
    int const first = max(0, f.count - (int)f.history);
    int const k = min(last.phase >> 16, f.count - 2);
    int const sector = t.sectnum;
    if (last.time > 0 && now >= last.time && now - last.time < NNB_AHEAD_EASE_MS &&
        phase >= last.phase && k >= first &&
        sector == last.sector && (unsigned)sector < (unsigned)numsectors &&
        f.pose(k).sectnum == sector && f.pose(k+1).sectnum == sector && !f.car(k).valid() && !f.car(k+1).valid())
    {
        int32_t dx = 0, dy = 0, dz = 0;
        // A draw beyond the latest sample can continue an existing
        // correction, but cannot measure a new one until that step arrives.
        if (last.phase <= (f.count - 1) * 65536)
        {
            auto prior = f.pose(k+1);
            auto const &start = f.pose(k);
            NNB_AheadPose(prior, start.x, start.y, start.z, sector, last.phase - k * 65536);
            dx = last.pos.x - prior.x;
            dy = last.pos.y - prior.y;
            dz = last.pos.z - prior.z;
            NNB_SpriteBlend(last.offset, last.time, true, dx, dy, dz);
        }
        NNB_SpriteBlend(last.offset, now, false, dx, dy, dz);
        if (dx || dy || dz)
        {
            int32_t const x = t.x + dx, y = t.y + dy, z = t.z + dz;
            if (inside(x, y, sector) == 1 && z >= getceilzofslope(sector, x, y) && z <= getflorzofslope(sector, x, y)
                && cansee(t.x, t.y, t.z, sector, x, y, z, sector))
                t.xyz = { x, y, z };
            else
                last.offset = {};
        }
    }
    else
        last.offset = {};
    last.pos = t.xyz;
    last.sector = t.sectnum;
    last.phase = phase;
    last.time = now;
}

static inline bool NNB_AheadFlightPose(nnb_ahead_t &a, int flight, tspritetype &t, int *segmentEnd = nullptr)
{
    auto &f = a.flight[flight - 1];
    if (f.launch.started < 0.)
    {
        f.launch.started = a.pictureTime;
        f.launch.initialWait = (int16_t)f.step.moveAfter;
    }
    double const elapsed = max(0., a.pictureTime - f.launch.started);
    int const end = f.count - 1;
    // Show the muzzle pose on the first picture even when one render spans
    // several simulation ticks. Confirmation must not restart this clock.
    // A replay can move a star from an odd tick to an even one. Its new
    // samples then contain a different number of stationary poses. Keep
    // the time since first movement constant across the change, including
    // when the same throw is moved several times before confirmation.
    int const offset = (f.step.moveAfter - f.launch.initialWait) * 65536;
    double const clock = elapsed * (a.game->ticksPerSecond * 65536. / 1000.) + offset;
    int const first = max(0, f.count - (int)f.history);
    // The local input clock can lag behind the match after a long frame.
    // A confirmed missile already has its own trajectory. Carry that on
    // until the next sample, with the same wall and distance limits as a
    // retimed throw. Time spent at the limit cannot become a jump later.
    bool const independent = f.confirmed >= 0 || f.waiting || f.launch.retimed;
    // A split prediction can finish a fraction of a tick behind the
    // flight clock. Allow a guided preview one wall-checked step so it
    // keeps moving until the next scripted turn is sampled.
    int const carry = independent ? NNB_AHEAD_CARRY * 65536 : max(f.guided ? 65536 : 0, a.smooth - 65536);
    int const start = f.step.moveAfter;
    bool const atMuzzle = !f.ended && end <= start && f.pose(end).x == f.pose(0).x
                          && f.pose(end).y == f.pose(0).y && f.pose(end).z == f.pose(0).z;
    // A known launch velocity covers two movement ticks before a new
    // simulation is needed. The first real sample must still cover this
    // interval if it arrives after we have shown part of the second tick.
    int limit = end * 65536 + (f.ended ? 0 : carry);
    if (atMuzzle)
        limit = (start + 2) * 65536;
    else if (!f.ended && end == start + 1)
        limit = max(limit, (start + 2) * 65536);
    int const phase = (int)clamp<double>(clock, first * 65536, limit);
    if (!f.ended && clock > limit)
        f.launch.started = a.pictureTime - (phase - offset) * (1000. / (a.game->ticksPerSecond * 65536.));
    if (f.ended && phase >= end * 65536)
        return !f.missing;
    int const k = clamp(phase >> 16, first, end - 1);
    if (segmentEnd)
        *segmentEnd = k + 1;
    // The local view rides the interpolated car. Convert both ends of
    // this particular segment before blending or testing wall contact.
    vec3_t previous = f.drawn(k).xyz;
    int16_t sectorNumber = f.pose(k).sectnum;
    int fraction = phase - k * 65536;
    t = f.drawn(k+1);
    t.owner = f.owner;
    // At a slow draw rate the missile may have no movement samples yet.
    // Extrapolate from its own first movement tick. Advancing a skip-2
    // missile one tick early made it jump back when its next samples came.
    if (atMuzzle && phase > start * 65536)
    {
        // Use the same wall and portal checks as a measured segment.
        // Its endpoint is the muzzle, with a slope from the weapon.
        previous = { t.x - f.step.delta.x, t.y - f.step.delta.y, t.z - f.step.delta.z };
        sectorNumber = t.sectnum;
        fraction = 65536 + phase - start * 65536;
    }
    auto const last = t;
    NNB_AheadPose(t, previous.x, previous.y, previous.z, sectorNumber, fraction);
    if (fraction > 65536 && !NNB_AheadClearFlight(last, t))
    {
        // The carried path reached a wall before the next simulation.
        // Keep the last clear point. Resetting to the start of this
        // segment visibly pulled the rocket away from the impact.
        int lo = 65536, hi = fraction;
        t = last;
        // Stop at the same fixed-point step on every picture. A fixed
        // iteration count made the endpoint drift back as hi increased.
        while (hi - lo > 1)
        {
            int const mid = (lo + hi) / 2;
            auto probe = last;
            NNB_AheadPose(probe, previous.x, previous.y, previous.z, sectorNumber, mid);
            if (NNB_AheadClearFlight(last, probe))
                lo = mid, t = probe;
            else
                hi = mid;
        }
    }
    if (f.guided)
        NNB_AheadGuidePicture(f, t, phase, a.pictureTime);
    return true;
}


static inline int NNB_AheadAdvancedTicks(nnb_ahead_t const &a, int i)
{
    return (a.movedOnMs[i] * a.game->ticksPerSecond + 500) / 1000;
}

// On a slow client a missile can be born and advanced by the server
// between two draws. Use the actual muzzle position recorded before lag
// compensation. The next prediction binds this same flight as usual.
static inline nnb_ahead_t::flight_t *NNB_AheadLateLaunch(nnb_ahead_t &a, int i, int32_t tick, int32_t press)
{
    auto const &origin = a.firedAt[i];
    if (!origin.match || a.born[i] != tick || (unsigned)origin.sect >= (unsigned)numsectors
        || !(NNB_ZpShown() & NNB_ZPF_PROJECTILES))
        return nullptr;
    int const age = a.game->tick() - tick;
    if (age <= 0 || age > NNB_AHEAD_MAXTICKS)
        return nullptr;
    auto *f = NNB_AheadLaunch(a, i, press, true);
    if (!f)
        return nullptr;
    tspritetype t = {};
    renderMakeTSpriteFromSprite(&t, i);
    NNB_AheadMuzzlePose(*f, origin, t);
    NNB_AheadAppendPose(*f, t, age + NNB_AheadAdvancedTicks(a, i), a.train(t.sectnum));
    f->needsAppearance = true;
    a.shown = true;
    if (a.log)
        fprintf(stderr, "ahead: late launch at tick %d tile %d sprite %d\n", (int)tick, a.bornPic[i], i);
    return f;
}

static inline void NNB_AheadConfirmPath(nnb_ahead_t &a, nnb_ahead_t::flight_t &f)
{
    // Index zero is the muzzle. The first point was recorded after the
    // game's normal movement, then one point per lag-compensation step.
    // A retimed launch may have a different timeline. Never splice those.
    if (!f.guided || f.count < 2 || f.count > f.history || f.launch.tick != f.confirmed
        || (unsigned)f.matchOwner >= MAXSPRITES)
        return;
    for (int j = a.numGuidedPaths - 1; j >= 0; --j)
    {
        auto const &path = a.guidedPath[j];
        if (path.tick != f.confirmed || path.sprite != f.matchOwner || path.count != f.advance + 1
            || path.made != NNB_Zp().madeAs[f.matchOwner])
            continue;
        for (int k = 1; k <= path.count; ++k)
        {
            if (k == f.count)
            {
                f.pose(k) = f.pose(k - 1);
                ++f.count;
            }
            auto const &p = path.point[k - 1];
            auto &t = f.pose(k);
            t.xyz = { p.x, p.y, p.z };
            t.sectnum = p.sect;
            f.car(k) = a.train(p.sect);
        }
        break;
    }
}

static inline void NNB_AheadSeeMade(nnb_ahead_t &a, int i, int32_t tick, int me)
{
    if (sprite[i].statnum == MAXSTATUS || a.held[i] >= 0)
        return;
    // Made in a tick that has ended: its tile then.
    if (a.bornPic[i] < 0)
        a.bornPic[i] = sprite[i].picnum;
    int const pic = a.bornPic[i];
    // Of this player's doing: its owners lead to it, or to something touched
    // or held. As a run has it (NNB_AheadOrigin): not what the player makes
    // itself (the gun's), but a projectile it fires; not what the ledger
    // stands for (and has left out of the picture).
    bool ours = false, via = false;
    for (int k = i, depth = 0; depth < NNB_AHEAD_OWNERS && (unsigned)k < MAXSPRITES; depth++)
    {
        via = via || NNB_AheadIsProjectile(a, k);
        int const o = NNB_AheadOwner(a, k);
        if (o == me)
        {
            ours = depth > 0 ? via || NNB_AheadShotMade(i) : via;
            break;
        }
        if ((unsigned)o < MAXSPRITES && (a.touchedSprite[o] >= 0 || a.held[o] >= 0))
        {
            ours = true;
            break;
        }
        if (o == k)
            break;
        k = o;
    }
    if (!ours || NNB_ZpIsHidden(i))
        return;
    // The effect ledger matches one key per tick. Multiple missiles of
    // the same kind (throwing stars) each need an individual successor.
    nnb_ahead_t::flight_t *successor = nullptr;
    auto const &event = NNB_FireFeedback().at(tick);
    bool const projectile = NNB_AheadIsProjectile(a, i);
    bool const launch = projectile && a.firedAt[i].match;
    int32_t const press = launch ? NNB_FireOrigin(event, event.weapon, tick) : -1;
    if (launch)
        for (int j = 0; j < a.numFlights; ++j)
        {
            auto &f = a.flight[j];
            if (f.confirmed >= 0 || f.count < 2 || f.launch.pic != pic
                || (press >= 0 && f.launch.press >= 0 ? press != f.launch.press : abs(tick - f.launch.tick) > NNB_ZP_NEAR))
                continue;
            if (!successor || abs(tick - f.launch.tick) < abs(tick - successor->launch.tick)
                || (f.launch.tick == successor->launch.tick && f.owner == i))
                successor = &f;
        }
    int const kind = projectile && !launch ? NNB_ZP_FRAGMENT : NNB_ZP_SPRITE;
    if (!NNB_ZpMatch(tick, kind | (pic & 0xffff), press) && !successor)
    {
        if (!launch)
            return;
        successor = NNB_AheadLateLaunch(a, i, tick, press);
        if (!successor)
            return;
    }
    a.held[i] = tick;
    a.numHeld++;
    if (successor)
    {
        successor->matchOwner = (int16_t)i;
        successor->confirmed = tick;
        if (successor->waiting && tick != successor->launch.tick)
        {
            successor->launch.tick = tick;
            successor->launch.retimed = true;
        }
        successor->advance = (int16_t)(NNB_AheadAdvancedTicks(a, i) + max(0, tick - successor->launch.tick));
        NNB_AheadConfirmPath(a, *successor);
        a.movedOnMs[i] = 0;
        if (a.log)
            fprintf(stderr, "ahead: sprite %d continues flight of %d tile %d at tick %d (+%d)\n", i, successor->owner, pic, tick, successor->advance);
        return;
    }
    // A stand-in of it was drawn last: what is drawn now slides over from
    // there (by the sprite's own tile: a rocket is drawn as one of its views).
    // From now on the run has the match's own, moved on by the shooter's lag
    // (nnbrewind.h) and on to this player's time: the slide is from where the
    // stand-in was last drawn to where the next run has it at that moment.
    // (The run's of the same number first: it is the same one as a rule, the
    // match making it as the run did. Of eight of the cobra snake's parts,
    // one tile all, the nearest was another part: seven slid by 400 units.)
    int best = -1;
    int64_t bestD = INT64_MAX;
    for (int k = 0; k < a.numTs[1]; k++)
        if (a.ts[1][k].made && a.ts[1][k].pic == pic && (launch || !a.ts[1][k].flight))
        {
            int64_t const dx = a.ts[1][k].t.x - sprite[i].x, dy = a.ts[1][k].t.y - sprite[i].y;
            int64_t const d = a.ts[1][k].owner == i ? -1 : dx * dx + dy * dy;
            if (d < bestD)
                bestD = d, best = k;
        }
    if (best >= 0 && NNB_AheadIsProjectile(a, i) && a.numHandover < NNB_AHEAD_HANDOVERS)
    {
        auto const &t1 = a.ts[1][best];
        int32_t x = t1.t.x, y = t1.t.y, z = t1.t.z;
        int16_t sect = t1.t.sectnum;
        // Where the last picture drew it (NNB_AheadKeepWay): one made in
        // the run's last tick and drawn past it was further on than the
        // run's two ticks have it, and the match's rocket, slid over from
        // there, stepped back 200 units.
        // (At the moment it was drawn: a run since has moved the count of
        // ticks on, and the slide was 960 units long.)
        bool drawn = false;
        int64_t at = (int64_t)(a.runInputEnd - 2) * 65536 + a.smooth;
        nnb_ahead_t::drawn_t const *dr = nullptr;
        for (int m = 0; m < a.numDrawn[a.drawnNow] && !drawn; m++)
        {
            auto const &d = a.drawn[a.drawnNow][m];
            if (d.owner == t1.owner && d.born == t1.born)
                x = d.x, y = d.y, z = d.z, sect = d.sect, at = d.when, drawn = true, dr = &d;
        }
        for (int m = 0; m < a.numTs[0] && !drawn; m++)   // as it was drawn: blended (NNB_AheadAddTsprites)
            if (NNB_AheadSameTs(a.ts[0][m], t1))
            {
                auto const &before = a.ts[0][m].t;
                auto pose = t1.t;
                NNB_AheadPose(pose, before.x, before.y, before.z, before.sectnum, a.smooth);
                x = pose.x, y = pose.y, z = pose.z, sect = pose.sectnum;
                break;
            }
        a.handover[a.numHandover++] = { (int16_t)i, sect, tick, x, y, z, at, dr && dr->moving, dr ? dr->vx : 0.f, dr ? dr->vy : 0.f, dr ? dr->vz : 0.f, dr ? dr->at : 0.0,
                                        t1.born };
    }
    else
        best = -1;
    if (a.log)
        fprintf(stderr, "ahead: the match's sprite %d (tile %d) of tick %d was shown before%s at %u ms\n", i, pic, (int)tick,
                best >= 0 ? ", slides from the stand-in" : "", (unsigned)timerGetTicks());
}

// A snapshot can skip the tick that would have told us how far the server
// advanced a new missile. Measure its lead along the predicted step, in
// ticks, within the game's lag compensation limit. Never compare positions
// across a portal. A stationary projectile needs no adjustment either.
static inline int NNB_AheadSnapshotAdvance(nnb_ahead_t::flight_t &f, int age, int rate)
{
    int const k = min<int>(age, f.count - 1);
    auto const &p = f.pose(k - 1);
    auto const &q = f.pose(k);
    auto const &m = sprite[f.owner];
    if (q.sectnum != p.sectnum || q.sectnum != m.sectnum)
        return 0;
    double const dx = (double)q.x - p.x, dy = (double)q.y - p.y, dz = ((double)q.z - p.z) / 16.;
    double const step = dx * dx + dy * dy + dz * dz;
    if (!step)
        return 0;
    double const dot = dx * (m.x - (double)q.x) + dy * (m.y - (double)q.y) + dz * (m.z - (double)q.z) / 16.;
    return (int)clamp<double>(k + dot / step - age + 0.5, 0, NNB_FfSteps(NNB_REWIND_MAX, rate));
}

// A complete state can contain a shot whose spawn code never ran here.
// Match only the same local missile in the same slot. Otherwise a drawing
// between the load and the next prediction can show two copies of it.
static inline void NNB_AheadConfirmedFlights(nnb_ahead_t &a, int32_t tick, int me)
{
    bool const loaded = a.seenLoads != g_nnbStateLoads;
    a.seenLoads = g_nnbStateLoads;
    for (int j = 0; j < a.numFlights; ++j)
    {
        auto &f = a.flight[j];
        int const i = f.confirmed >= 0 ? f.matchOwner : f.owner;
        if (f.count < 2 || f.ended || (unsigned)i >= MAXSPRITES || sprite[i].statnum == MAXSTATUS || !NNB_AheadIsProjectile(a, i))
            continue;
        auto const &m = sprite[i];
        auto const &last = f.pose(f.count - 1);
        if (m.statnum != last.statnum)
            continue;
        if (f.confirmed < 0 && loaded && tick >= f.launch.tick && tick - f.launch.tick <= NNB_AHEAD_MAXTICKS
            && a.held[i] < 0 && m.picnum == f.launch.pic && NNB_AheadOwner(a, i) == me && !NNB_ZpIsHidden(i))
        {
            // A turning missile can be well off the tangent of an early
            // sample. Prefer its own simulation clock over a projection.
            int const age = tick - f.launch.tick + 1;
            int const steps = f.guided && a.game->guidedAge ? a.game->guidedAge(i) : 0;
            int const rate = a.game->ticksPerSecond;
            f.advance = (int16_t)(steps >= age && steps - age <= NNB_FfSteps(NNB_REWIND_MAX, rate)
                ? steps - age : NNB_AheadSnapshotAdvance(f, age, rate));
            f.matchOwner = (int16_t)i;
            f.confirmed = a.held[i] = f.launch.tick;
            f.waiting = false;
            a.numHeld++;
            if (a.log)
                fprintf(stderr, "ahead: restored sprite %d continues flight of %d tile %d at tick %d (+%d)\n",
                        i, f.owner, f.launch.pic, f.launch.tick, f.advance);
        }
        // Confirmed ticks can overtake our last prediction during a stall.
        // Keep the new position even if there is no local input to run yet.
        if (f.confirmed < 0 || tick < f.confirmed || a.held[i] != f.confirmed)
            continue;
        int const age = tick - f.confirmed + f.advance + 1;
        if (age < f.count)
            continue;
        auto t = last;
        t.x = m.x;
        t.y = m.y;
        t.z = m.z;
        t.sectnum = m.sectnum;
        NNB_AheadAppendPose(f, t, age, a.train(t.sectnum));
    }
}

// The match's sprites made since the last picture: one of this player's
// doing that a run showed is left out (held), and the run's is drawn in its
// place.
static inline void NNB_AheadSeeMatch(nnb_ahead_t &a, int32_t tick)
{
    int const me = a.game->me();
    if (a.matchMadeLost)
        for (int i = 0; i < MAXSPRITES; i++)
            NNB_AheadSeeMade(a, i, tick, me);
    else
        for (int k = 0; k < a.numMatchMade; k++)
        {
            int const i = a.matchMade[k];
            // Use the slot's most recent creation in case an earlier
            // occupant died or was replayed before this frame. A restored
            // state can also move the end of the match back in time.
            int32_t const born = a.born[i];
            NNB_AheadSeeMade(a, i, born >= 0 && born <= tick ? born : tick, me);
        }
    a.numMatchMade = 0;
    a.numGuidedPaths = 0;
    a.matchMadeLost = false;
    NNB_AheadConfirmedFlights(a, tick, me);
}

// Held too long, or gone: let go (at a run).
static inline void NNB_AheadForgetHeld(nnb_ahead_t &a, int32_t tick)
{
    if (a.numHeld)
        for (int i = 0; i < MAXSPRITES; i++)
            if (a.held[i] >= 0 && (sprite[i].statnum == MAXSTATUS || tick - a.held[i] > NNB_AHEAD_KEEP_TICKS))
            {
                a.held[i] = -1;
                a.numHeld--;
            }
}

// What is touched and has come about in the match as the run had it, or
// has not differed for some time, is let go.
// Caught up, and for long enough: the match draws between its last two ticks,
// from further back still in a frame that ran two of them, so the first tick
// it equals the run's picture it does not look so yet.
static inline bool NNB_AheadCaughtLong(int32_t &since, bool caught, int32_t from)
{
    if (!caught)
    {
        since = 0;
        return false;
    }
    if (!since)
        since = from + 1;
    return from + 1 - since >= 2;
}

static inline void NNB_AheadLetGo(nnb_ahead_t &a, int32_t from)
{
    if (!a.numTouched)
        return;
    // Once the match has played the triggering inputs, purely animated
    // objects need no more full-world simulations. In Fury a single Use
    // press could otherwise keep simulating rain and insects for seconds.
    // Keep the riders of moving doors/lifts and active projectiles together.
    bool const spritesOnly = !(a.numSect || a.numWall || a.numFlights || a.numHeld);
    for (int i = 0; i < MAXSPRITES; i++)
    {
        int32_t const t = a.touchedSprite[i];
        if (t < 0)
            continue;
        // After the match has played the affected inputs, let it animate
        // stationary props again. A flashing light or a looping animation
        // may never have the same shade or frame several ticks apart.
        auto const &e = a.endSprite[i];
        auto const &m = sprite[i];
        // The run can be several train steps ahead of the match. Compare
        // the two positions on the same car, including when a held sprite
        // times out. Using the world delta here flings a respawn marker
        // down the aisle for the duration of the handover.
        auto pos = e.pos;
        if (e.car.valid() && m.statnum != MAXSTATUS)
        {
            auto const car = a.train(m.sectnum);
            if (car.valid() && e.car.wallId == car.wallId)
                e.car.place(pos);
        }
        bool caught = false;
        if (from > a.runFrom && a.runFrom >= 0 && from - t > 1)
            caught = e.statnum == MAXSTATUS
                     ? m.statnum == MAXSTATUS
                     : m.statnum == e.statnum && m.x == pos.x && m.y == pos.y && m.z == pos.z && m.cstat == e.cstat;
        caught = NNB_AheadCaughtLong(a.caughtSprite[i], caught, from);
        bool const confirmed = spritesOnly && from - t >= 3 && (m.statnum == MAXSTATUS || !NNB_AheadIsProjectile(a, i));
        if (!caught && !confirmed && from - t <= NNB_AHEAD_KEEP_TICKS)
            continue;
        if (a.log >= 2)
            fprintf(stderr, "ahead: sprite %d (tile %d) let go (%s) at tick %d, %u ms\n", i, (int)m.picnum, caught ? "caught up" : "by time", (int)from,
                    (unsigned)timerGetTicks());
        a.caughtSprite[i] = 0;
        a.touchedSprite[i] = -1;
        a.numTouched--;
        // Moving still: slides back to the match's.
        if (!caught && m.statnum != MAXSTATUS && m.statnum == e.statnum && m.picnum == e.picnum &&
            (pos.x != m.x || pos.y != m.y || pos.z != m.z))
            NNB_ZpCatchUpBy(i, from, pos.x - m.x, pos.y - m.y, pos.z - m.z, NNB_AHEAD_HANDOVER_MS, true);
    }
    for (int k = 0; k < a.numSect; k++)
    {
        int const i = a.sect[k].sect;
        int32_t const t = a.touchedSect[i];
        if (t < 0)
            continue;
        auto const &e = a.sect[k].s[1];
        // Still moving at the run's end (a lift, a long door): let go by time
        // only after four times as long, since letting go of it then makes it
        // jump back by the ticks the run is ahead. Nor is it caught up when
        // the match has come to where the run ended (runs left out, the
        // picture carried on past it): it moves on in the match too.
        bool const moving = a.sect[k].s[0].ceilingz != e.ceilingz || a.sect[k].s[0].floorz != e.floorz;
        bool const caught = NNB_AheadCaughtLong(a.caughtSect[i], from > t && from > a.runFrom && (!moving || from < a.runTo)
                            && e.ceilingz == sector[i].ceilingz && e.floorz == sector[i].floorz, from);
        if (caught || from - t > NNB_AHEAD_KEEP_TICKS * (moving ? 4 : 1))
        {
            if (a.log)
                fprintf(stderr, "ahead: sector %d let go (%s) at tick %d, %u ms\n", i, caught ? "caught up" : "by time", (int)from, (unsigned)timerGetTicks());
            a.caughtSect[i] = 0;
            a.touchedSect[i] = -1;
            a.numTouched--;
        }
    }
    for (int k = 0; k < a.numWall; k++)
    {
        int const i = a.wall[k].wall;
        int32_t const t = a.touchedWall[i];
        if (t < 0)
            continue;
        auto const &e = a.wall[k].w[1];
        bool const moving = a.wall[k].w[0].x != e.x || a.wall[k].w[0].y != e.y;
        bool const caught = NNB_AheadCaughtLong(a.caughtWall[i], from > t && from > a.runFrom && (!moving || from < a.runTo)
                            && e.x == wall[i].x && e.y == wall[i].y && e.cstat == wall[i].cstat, from);
        if (caught || from - t > NNB_AHEAD_KEEP_TICKS)
        {
            a.caughtWall[i] = 0;
            a.touchedWall[i] = -1;
            a.numTouched--;
        }
    }
    // (What was touched but never recorded: let go by time. A sector the run
    // shows moving is let go above.)
    for (int i = 0; i < numsectors; i++)
        if (a.touchedSect[i] >= 0 && from - a.touchedSect[i] > NNB_AHEAD_KEEP_TICKS * 4)
            a.touchedSect[i] = -1, a.caughtSect[i] = 0, a.numTouched--;
    for (int i = 0; i < numwalls; i++)
        if (a.touchedWall[i] >= 0 && from - a.touchedWall[i] > NNB_AHEAD_KEEP_TICKS)
            a.touchedWall[i] = -1, a.caughtWall[i] = 0, a.numTouched--;
    if (a.numTouched < 0)
        a.numTouched = 0;
}

// One run: <without> the run without this player's inputs. False: it could
// not be made.
static inline bool NNB_AheadRun(nnb_ahead_t &a, int32_t from, int32_t to, bool without, int fields, double deadline = 0)
{
    auto const &g = *a.game;
    double const t0 = timerGetFractionalTicks();
    a.runId = (a.runId + 1) & 0x7fffffff;
    if (!a.runId)
        a.runId = 1;
    a.numHeard[without] = 0;
    if (!without)
    {
        NNB_AheadStartFlights(a, from);
    }
    g_nnbAhead = without ? 2 : 1;
    int ran = 0;
    for (int32_t t = from; t < to; t++)
    {
        // A comparison has produced no visible effects yet. An unusually
        // expensive tick can yield the rest to rendering without publishing
        // partial geometry, sounds or sprite ownership.
        if (deadline > 0 && timerGetFractionalTicks() >= deadline)
            break;
        a.runTick = t;
        if (t == to - 1)
        {
            double const n0 = timerGetFractionalTicks();
            if (without)
                NNB_AheadNoteWithout(a, 0);
            else
                NNB_AheadRecord(a, 0, fields);
            a.msNotes += timerGetFractionalTicks() - n0;
        }
        a.numMade = 0;
        if (!g.runTick(!without))
            break;
        ran++;
        if (!without)
            NNB_AheadNoteMade(a, fields);
    }
    if (ran == to - from)
    {
        double const n0 = timerGetFractionalTicks();
        if (without)
            NNB_AheadNoteWithout(a, 1);
        else
        {
            NNB_AheadRecord(a, 1, fields);
            NNB_AheadBindFlights(a);
        }
        a.msNotes += timerGetFractionalTicks() - n0;
    }
    g_nnbAhead = 0;
    double const t1 = timerGetFractionalTicks();
    bool const back = g.restore();
    double const t2 = timerGetFractionalTicks();
    (without ? a.msWithout : a.msWith) = t2 - t0;
    a.msRestore = t2 - t1;
    if (without)
        a.haveWithout = back && ran == to - from;
    else if (ran != to - from)
        NNB_AheadForgetShown(a);
    return back;
}

// The sounds and messages of the run that the run without did not have.
static inline void NNB_AheadGive(nnb_ahead_t &a, int fields)
{
    auto const &g = *a.game;
    bool used[NNB_AHEAD_SOUNDS] = {};
    for (int k = 0; k < a.numHeard[0]; k++)
    {
        auto const &h = a.heard[0][k];
        bool mine = h.mine;
        if (!mine && (fields & NNB_ZPF_ENVIRONMENT) && a.haveWithout)
        {
            mine = true;
            for (int m = 0; m < a.numHeard[1] && mine; m++)
            {
                auto const &w = a.heard[1][m];
                if (!used[m] && w.tick == h.tick && w.num == h.num && w.i == h.i && w.quote == h.quote)
                    used[m] = true, mine = false;
            }
        }
        if (!mine)
            continue;
        if (h.quote && (h.num & NNB_AHEAD_TINT_BIT))
        {
            int const c = h.num & 0xffffff;
            if (g.showTint && NNB_ZpAhead(h.tick, NNB_ZP_TINT | c))
                g.showTint(c >> 16, (c >> 8) & 255, c & 255);
            continue;
        }
        if (h.quote)
        {
            if (g.showQuote && NNB_ZpAhead(h.tick, NNB_ZP_QUOTE | h.num))
            {
                g.showQuote(h.num);
                if (a.log)
                    fprintf(stderr, "ahead: message %d of tick %d given at %u ms\n", h.num, (int)h.tick, (unsigned)timerGetTicks());
            }
            continue;
        }
        // Noted as given only when it was heard: one the game did not play
        // (Duke's talk, a loop, no channel free) is the match's to play. Noted
        // all the same, the match left it out and it was never heard (the
        // dancers' "Shake it, baby" in Duke Nukem 3D).
        int const key = NNB_AheadSoundKey(a, h.num, h.i);
        auto &feedback = NNB_FireFeedback().at(h.tick);
        int32_t const press = key == (NNB_ZP_SOUND | h.num)
            ? NNB_FireSoundOrigin(feedback, h.num, h.tick) : -1;
        if (NNB_ZpShownBefore(h.tick, key, press))
            continue;
        // The trigger preview can precede both the weapon prediction
        // and this run. Whichever receives the first callback records
        // that sample, even when it moved past the original input tick.
        bool const previewed = press >= 0 && NNB_FireConfirmSound(feedback, feedback.weapon, h.num,
                                                                  h.tick, timerGetTicks(), true);
        if (previewed || g.playSound(h.num, h.i, h.x, h.y, h.z, h.sect))
        {
            NNB_ZpNote(h.tick, key, previewed ? press : -1);
            if (a.log)
                fprintf(stderr, "ahead: sound %d of tick %d (by %d) given at %u ms\n", h.num, (int)h.tick, h.i, (unsigned)timerGetTicks());
        }
    }
}

// Once a picture, before it is drawn.
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
extern "C" char __data_start[], _end[];   // (GNU ld: the program's data and bss)
#endif

// Testing aid, NNB_AHEADLEAK=1 (Linux): what a run leaves changed that is not
// the match's state put back, in the whole of the program's data: a copy of
// it before the state is written (stage 0), compared after it was taken back
// (stage 1). Each place found is said once: an offset from __data_start
// (nm gives the symbol: its address less __data_start's).
static inline void NNB_AheadLeak(int stage)
{
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    static int on = -1;
    static uint8_t *copy;
    static size_t said[4096];
    static int numSaid;
    if (on < 0)
        on = getenv("NNB_AHEADLEAK") ? atoi(getenv("NNB_AHEADLEAK")) : 0;
    if (!on)
        return;
    uint8_t *const data = (uint8_t *)__data_start;
    size_t const size = (size_t)(_end - __data_start);
    if (!copy && !(copy = (uint8_t *)malloc(size)))
        return;
    if (stage == 0)
    {
        memcpy(copy, data, size);
        return;
    }
    size_t const zpFrom = (uint8_t *)&g_nnbZp - data, zpTo = zpFrom + sizeof(g_nnbZp);   // (its own, as it should)
    size_t const saidFrom = (uint8_t *)said - data, saidTo = saidFrom + sizeof(said);       // (this aid's own)
    size_t k = 0;
    while (k < size)
    {
        if ((k & 7) == 0 && k + 8 <= size && *(uint64_t *)(data + k) == *(uint64_t *)(copy + k))
        {
            k += 8;
            continue;
        }
        if (data[k] == copy[k] || (k >= zpFrom && k < zpTo) || (k >= saidFrom && k < saidTo) || data + k == (uint8_t *)&numSaid)
        {
            k++;
            continue;
        }
        size_t end = k + 1, last = k;
        while (end < size && end - last < 32)
        {
            if (data[end] != copy[end])
                last = end;
            end++;
        }
        bool known = false;
        for (int j = 0; j < numSaid && !known; j++)
            known = said[j] == k;
        if (!known && numSaid < 4096)
        {
            said[numSaid++] = k;
            fprintf(stderr, "aheadleak: +0x%zx %zu bytes (was %02x, is %02x)\n", k, last + 1 - k, copy[k], data[k]);
        }
        k = last + 1;
    }
#else
    (void)stage;
#endif
}

// After a run: the match's own projectiles that took over from a stand-in
// (NNB_AheadSeeMade) slide over to where the run has them from where the
// stand-in was drawn last, both taken at that moment. (The match's own was
// moved on by the shooter's lag; the stand-in, made in the run, was not: the
// rocket leapt forward by those ticks halfway.)
static inline void NNB_AheadHandOver(nnb_ahead_t &a)
{
    for (int h = 0; h < a.numHandover; h++)
    {
        auto const &o = a.handover[h];
        int k1 = -1, k0 = -1;
        for (int k = 0; k < a.numTs[1] && k1 < 0; k++)
            if (a.ts[1][k].owner == o.sprite)
                k1 = k;
        if (k1 < 0)   // (not drawn in this run: it hit something)
            continue;
        for (int k = 0; k < a.numTs[0] && k0 < 0; k++)
            if (NNB_AheadSameTs(a.ts[0][k], a.ts[1][k1]))
                k0 = k;
        auto t1 = a.ts[1][k1].t;
        if (k0 >= 0)
        {
            auto const &t0 = a.ts[0][k0].t;
            int const at = (int)clamp<int64_t>(o.at - (int64_t)(a.runInputEnd - 2) * 65536, -NNB_AHEAD_CARRY * 65536, 2 * 65536);
            NNB_AheadPose(t1, t0.x, t0.y, t0.z, t0.sectnum, at);
        }
        int32_t const x = t1.x, y = t1.y, z = t1.z;
        uint32_t const ms = clamp<uint32_t>(3u * a.movedOnMs[o.sprite], NNB_AHEAD_HANDOVER_MS, 4 * NNB_AHEAD_HANDOVER_MS);
        a.movedOnMs[o.sprite] = 0;
        // From where the stand-in, drawn moving, would be at the next
        // picture (NNB_AheadKeepWay): a run comes after pictures carried on
        // past the last, and what it has differs most there. (From the
        // moment it was drawn last, a grenade on its way down after six
        // ticks carried on fell 220 units in one picture.)
        if (o.drawn && a.numPend < NNB_AHEAD_HANDOVERS)
        {
            a.pend[a.numPend++] = { o.sprite, o.sect, o.tick, o.x, o.y, o.z, o.vx, o.vy, o.vz, o.ms, ms, o.born };
            if (a.log)
                fprintf(stderr, "ahead: sprite %d slides over from the stand-in in %u ms, from the next picture at %u ms\n", o.sprite, ms,
                        (unsigned)timerGetTicks());
            continue;
        }
        // A fallback without a sampled route has no trajectory to replay
        // across a warp. Never subtract positions in different room spaces.
        if (NNB_AheadWarp(o.x, o.y, o.z, o.sect, t1))
            continue;
        NNB_ZpCatchUpBy(o.sprite, o.tick, o.x - x, o.y - y, o.z - z, ms, true);
        if (a.log)
            fprintf(stderr, "ahead: sprite %d slides over from the stand-in by %d %d %d in %u ms at %u ms\n", o.sprite, o.x - x, o.y - y, o.z - z,
                    ms, (unsigned)timerGetTicks());
    }
    a.numHandover = 0;
}

// For a moment no run (the match runs ticks again after taking the host's
// state, nnbresync.h; the game is paused): what was shown stays, carried on
// as the view moves (NNB_AheadDrawBegin), and the next run goes on from it.
// (Let go there, every rocket, door and lift of this player's dropped back to
// the match's, a round trip behind, as often as the state stream ran ticks
// again: a rocket leapt back mid-air and flew on a round trip late.)
// A run ahead the game has just had done took so long that this player's
// next input fell due meanwhile: the game makes it now, before the picture,
// and the run for it waits until after the picture (the next call of
// NNB_AheadFrame runs nothing; what was run is drawn on a tick further,
// NNB_AheadDrawBegin). Left until after the picture, the input was not there
// for it: the picture was drawn at the end of the tick its clock had passed,
// the view and what moves held still, and the next picture leapt (Ion Fury,
// whose run takes 10 to 20 ms, a third of the pictures after one).
static inline double NNB_AheadTotalMs(void) { return NNB_Ahead().totalMs; }
static inline bool NNB_AheadRanSince(uint32_t runs) { return NNB_Ahead().runs != runs; }
static inline uint32_t NNB_AheadRuns(void) { return NNB_Ahead().runs; }
static inline void NNB_AheadPutOff(void) { NNB_Ahead().putOff = true; }

static inline void NNB_AheadHold(void)
{
    // (Nothing to do: the hand-overs the match made meanwhile are seen in the
    // next run, NNB_AheadSeeMatch.)
}

// Whether the match is still as it was at a run's first part: no tick of it
// run, no state taken in place, nothing more of the others' inputs come.
// (Else what the run without left to compare with is of another match.)
static inline bool NNB_AheadHalfStill(nnb_ahead_t const &a, nnb_aheadgame_t const &g, int32_t from, int fields)
{
    return from == a.halfFrom && fields == a.halfFields && g_nnbStateLoads == a.halfLoads && g.inputsSeen && g.inputsSeen() == a.halfSeen;
}

static inline void NNB_AheadDiscardHalf(nnb_ahead_t &a)
{
    if (a.log)
        fprintf(stderr, "ahead: first part of ticks %d to %d left (the match moved on) at %u ms\n", (int)a.halfFrom, (int)a.halfTo, (unsigned)timerGetTicks());
    a.half = a.haveWithout = false;
    a.splitInterrupted = true;
    if (a.halfInputEnd <= a.actionUntil)
        a.deferredInputEnd = a.halfInputEnd;
}

// A throw can leave the hand several ticks after the trigger was
// released. If its comparison missed a frame, reserve a complete pass
// before the real projectile overtakes it. The next completed pass clears
// deferredInputEnd. A long frame can advance the input clock past the
// carry limit while the match still hasn't run the launch tick. Allow one
// complete pass if that work is still in the prediction window.
static inline bool NNB_AheadRetryAction(nnb_ahead_t const &a, int32_t from, int32_t inputEnd)
{
    int32_t const end = a.deferredInputEnd;
    if (end < 0 || end > a.actionUntil || inputEnd < end)
        return false;
    bool const pending = from < end && end - from <= NNB_AHEAD_MAXTICKS;
    return inputEnd - end < (pending ? NNB_AHEAD_MAXTICKS : NNB_AHEAD_CARRY);
}

// A charged weapon can fire well after its initial animation. Look for an
// actual press or release in the last prediction window. Checking the whole
// outstanding input queue instead would give held fire unlimited priority.
static inline bool NNB_AheadRecentTrigger(nnb_aheadgame_t const &g, int32_t inputEnd)
{
    if (inputEnd <= 0)
        return false;
    bool const down = g.intent(inputEnd - 1, inputEnd) == NNB_AHEAD_WHY_KEYS;
    int32_t const first = max(0, inputEnd - NNB_AHEAD_MAXTICKS);
    for (int32_t t = inputEnd - 2; t >= first; --t)
        if ((g.intent(t, t + 1) == NNB_AHEAD_WHY_KEYS) != down)
            return true;
    return false;
}

// A comparison has no visible effects yet. If it stalls, keep the last
// complete pose and let the match advance before doing a second simulation.
// Never skip a new press, a moving view or the last update a pose can cover.
static inline double NNB_AheadComparisonBudget(nnb_ahead_t const &a, nnb_aheadgame_t const &g,
                                               int32_t inputEnd, bool split, bool activating)
{
    if (activating || a.runInputEnd < 0 || inputEnd <= 0 || inputEnd < a.runInputEnd
        || inputEnd - a.runInputEnd >= NNB_AHEAD_CARRY || (g.worldView && g.worldView()))
        return 0;
    for (int32_t t = a.runInputEnd; t < inputEnd; ++t)
        if (g.intent(t, t + 1) == NNB_AHEAD_WHY_KEYS && (!t || g.intent(t - 1, t) != NNB_AHEAD_WHY_KEYS))
            return 0;

    if (split && g.intent(inputEnd - 1, inputEnd) != NNB_AHEAD_WHY_KEYS)
        return clamp(a.avgMs, 10.0, 20.0);
    // Whole runs and held actions get two game ticks. Let the next
    // attempt finish even if the machine remains slow.
    return a.deferredInputEnd < 0 ? 2000.0 / max(1, g.ticksPerSecond) : 0;
}

// A run of ticks [from, to) with this player's inputs up to <inputEnd>, from a
// copy of the match taken back after it: whole (part 0), or its run without
// (part 1) and, after the next picture, the run (part 2).
static inline void NNB_AheadRunPart(nnb_ahead_t &a, nnb_aheadgame_t const &g, int32_t from, int32_t to, int32_t inputEnd,
                                    int fields, int part, bool compare = true, bool activating = false)
{
    double const t0 = timerGetFractionalTicks();
    NNB_AheadLeak(0);   // testing aid
    if (!g.save())
        return;
    a.ranSincePicture = true;
    double const tSaved = timerGetFractionalTicks();
    bool ok = true, expired = false;
    if (part != 2)
    {
        NNB_ZpBegin(from);
        a.haveWithout = false;
        a.msWithout = 0;
        a.msNotes = 0;
        a.halfMs = a.halfSaveMs = 0;
        if (compare && (fields & NNB_ZPF_ENVIRONMENT))
        {
            double const budget = NNB_AheadComparisonBudget(a, g, inputEnd, part == 1, activating);
            double const deadline = budget > 0 ? t0 + budget : 0;
            ok = NNB_AheadRun(a, from, to, true, fields, deadline);
            expired = deadline > 0 && (!a.haveWithout || (part == 0 && timerGetFractionalTicks() >= deadline));
        }
    }
    if ((part == 1 || expired) && ok)
    {
        NNB_AheadLeak(1);   // testing aid
        a.halfMs = timerGetFractionalTicks() - t0;
        a.halfSaveMs = tSaved - t0;
        a.spentMs += a.halfMs;
        a.totalMs += a.halfMs;
        if (!a.haveWithout || expired)
        {
            a.haveWithout = false;
            a.deferredInputEnd = inputEnd;
            a.halfMs = a.halfSaveMs = 0;
            a.skipped++;
            timerUpdateClock();
            if (a.log)
                fprintf(stderr, "ahead: deferred comparison for input %d before publishing effects\n", (int)inputEnd);
            return;
        }
        a.half = true;
        a.halfFrom = from, a.halfTo = to, a.halfInputEnd = inputEnd, a.halfFields = fields;
        a.halfLoads = g_nnbStateLoads, a.halfSeen = g.inputsSeen();
        if (a.log)
            fprintf(stderr, "ahead: first part of ticks %d to %d in %.2f ms (save %.2f) at %u ms\n", (int)from, (int)to, a.halfMs, a.halfSaveMs, (unsigned)timerGetTicks());
        return;
    }
    int32_t const keepFrom = a.runFrom;
    a.runFrom = from;
    if (ok)
        ok = NNB_AheadRun(a, from, to, false, fields);
    NNB_AheadLeak(1);   // testing aid
    a.runTo = to, a.runInputEnd = inputEnd;
    a.deferredInputEnd = -1;
    if (!ok)
    {
        // The game could not take its state back: nothing of it is shown.
        NNB_AheadReset();
        fprintf(stderr, "Zero ping: the run ahead could not take the match's state back\n");
        return;
    }
    // A comparison that was interrupted, or whose inputs changed during
    // the draw, did not deliver an action and cannot use up a launch pass.
    if (a.actionRuns > 0 && inputEnd <= a.actionUntil)
        --a.actionRuns;
    NNB_AheadGive(a, fields);
    NNB_AheadHandOver(a);
    a.shown = a.numTs[1] || a.numSect || a.numWall || a.numTouched || a.numHeld ||
              (g.worldView && g.worldView());
    a.runs++;
    double const ms = timerGetFractionalTicks() - t0;
    a.spentMs += ms;
    a.totalMs += ms;
    a.avgMs = a.avgMs > 0 ? a.avgMs * 0.9 + (ms + a.halfMs) * 0.1 : ms + a.halfMs;
    // The picture is drawn for the moment it is shown at, and the run took
    // <ms>: the clock the game blends a picture by would be behind by that
    // until the game reads the time again (at its next pass). The first
    // picture after each run was drawn for a moment already gone and the
    // next one leapt on (a turret turned in fits). The game reads its clock
    // for the picture after this.
    timerUpdateClock();
    if (a.log)
        fprintf(stderr, "ahead: ran ticks %d to %d in %.2f ms (save %.2f, run without %.2f, run %.2f, of which taking back %.2f, notes %.2f; in two parts: %.2f of it before, save %.2f) (was from %d): %d tsprites, %d sectors, %d walls, %d touched, %d held, sounds %d/%d, %u skipped at %u ms\n",
                (int)from, (int)to, ms + a.halfMs, tSaved - t0, a.msWithout, a.msWith, a.msRestore, a.msNotes, a.halfMs, a.halfSaveMs, (int)keepFrom, a.numTs[1], a.numSect, a.numWall, a.numTouched, a.numHeld,
                a.numHeard[0], a.numHeard[1], a.skipped, (unsigned)timerGetTicks());
    a.halfMs = a.halfSaveMs = 0;
}

enum class NNBAheadPhase { Input, BeforeDraw, AfterDraw };
static inline void NNB_AheadFrame(nnb_aheadgame_t const &g, NNBAheadPhase phase, bool panelView = false);

// Each page flip can start one expensive pass. Keeping both passes after
// flips also keeps them on opposite sides of the next input and camera sample.
static inline void NNB_AheadAfterPicture(nnb_aheadgame_t const &g)
{
    auto &a = NNB_Ahead();
    if (g_nnbAhead || a.game != &g)
        return;
    a.ranSincePicture = false;
    if (a.half)
    {
        int const fields = NNB_ZpShown() & (NNB_ZPF_ENVIRONMENT | NNB_ZPF_PROJECTILES);
        int32_t const from = g.tick();
        if (NNB_AheadHalfStill(a, g, from, fields))
        {
            a.half = false;
            a.splitInterrupted = false;
            NNB_AheadRunPart(a, g, from, a.halfTo, a.halfInputEnd, fields, 2);
            return;
        }
        NNB_AheadDiscardHalf(a);
    }
    if (a.startAfterPicture)
    {
        a.startAfterPicture = false;
        NNB_AheadFrame(g, NNBAheadPhase::AfterDraw);
    }
}

static inline void NNB_AheadFrame(nnb_aheadgame_t const &g, NNBAheadPhase phase, bool panelView)
{
    auto &a = NNB_Ahead();
    a.game = &g;
    g_nnbZp.linkedRooms = g.linkedRooms;
    if (g_nnbAhead)
        return;
    int const fields = NNB_ZpShown() & (NNB_ZPF_ENVIRONMENT | NNB_ZPF_PROJECTILES);
    static bool const off = getenv("NNB_AHEADOFF") && atoi(getenv("NNB_AHEADOFF")) > 0;   // testing aid: no run ahead
    // A switching weapon can need the real panel state machine even if
    // neither projectile nor environment prediction is enabled. Keep the
    // selected fields unchanged so this does not enable any world effects.
    if ((!fields && !panelView) || off || g.me() < 0)
    {
        NNB_AheadReset();
        return;
    }
    int32_t const from = g.tick();
    int32_t to = g.inputEnd();
    if (to - from > NNB_AHEAD_MAXTICKS)
        to = from + NNB_AHEAD_MAXTICKS;
    // The count of ticks started again (a new level, a new game): nothing
    // shown is of it. Gone back a few ticks (the match took the host's state,
    // nnbstream.h, ten times a second on a real network): what is shown
    // stays, and the next run starts from there. Reset then, every door, lift
    // and rocket of this player's dropped back to the match's (a round trip
    // behind), and stayed there: its doing was then before the run's ticks.
    if (from < a.runFrom - NNB_AHEAD_REWIND)
        NNB_AheadReset();
    // Once for each new input of this player's (as its own view moves on),
    // or when the match has moved on a few ticks without one: the picture of
    // the last run stays meanwhile.
    // The match's copies of what a run showed are left out of the picture
    // the moment the match makes them, run or not. (Looked at only at the
    // next run, a star the match had just thrown was drawn beside the run's
    // for up to a tick, from the hand.)
    NNB_AheadSeeMatch(a, from - 1);
    // A run's second part comes right after the next picture
    // (NNB_AheadAfterPicture), while the match stays as it was.
    if (a.half)
    {
        if (NNB_AheadHalfStill(a, g, from, fields))
            return;
        NNB_AheadDiscardHalf(a);
    }
    if (a.putOff)
    {
        a.putOff = false;
        if (a.runInputEnd >= 0 && from >= a.runFrom && from - a.runFrom < 3)
            return;
    }
    int32_t const inputEnd = g.inputEnd();
    if (inputEnd == a.runInputEnd && from - a.runFrom < 3 && from >= a.runFrom)
        return;

    NNB_AheadForgetHeld(a, from - 1);
    NNB_AheadLetGo(a, from);
    // Let real ticks drain first. At a slow draw rate this can also be the
    // only picture between a short press and its confirmation. Allow the
    // outstanding launch to spend one of its reserved passes for that draw.
    bool const retryAction = NNB_AheadRetryAction(a, from, inputEnd);
    bool const finishLaunch = phase == NNBAheadPhase::BeforeDraw && !a.numFlights && a.actionRuns > 0
                              && (inputEnd <= a.actionUntil || retryAction);
    if (g.catchingUp(from, inputEnd) && !finishLaunch)
    {
        a.skipped++;
        return;
    }
    // Both the trigger and the input which released it can have left the
    // window by the time the weapon actually fires (SW stars in particular).
    // Allow a short follow-through, then retain active flights up to their
    // confirmation. Dropping the history on release jumped a Duke rocket by
    // an entire catch-up distance on the first server-confirmed picture.
    int why = to > from ? g.intent(from, to) : 0;
    // A one-shot activation needs a comparison exactly when first seen. The
    // same input stays in the prediction window for a round trip. Replaying
    // it like automatic fire takes up the next shot's entire launch budget.
    // Touched doors and lifts are advanced below even after the press.
    if (why == NNB_AHEAD_WHY_USE && from < a.runTo)
        why = a.runTo < to ? g.intent(a.runTo, to) : 0;
    bool const activating = why == NNB_AHEAD_WHY_USE;
    if (why == NNB_AHEAD_WHY_KEYS)
    {
        if (inputEnd > a.actionUntil)
            a.actionRuns = 5;
        a.actionUntil = inputEnd + max(1, g.ticksPerSecond / 3);
    }
    bool const awaitingAction = retryAction || (a.actionUntil > 0 && inputEnd <= a.actionUntil);
    // The local movement predictor already turns the view. Nearby actors
    // only warrant two extra world simulations if we could move into them.
    // Previously a turn beside a decoration could stall Fury for 50 ms.
    bool const worldView = panelView || (g.worldView && g.worldView());
    // Not all projectiles use a sampled flight. PowerSlave's cobra is
    // simulated as a group of sprites. After a delayed press the action
    // can expire before the host creates them. Keep simulating through
    // that gap so neither the snake nor its moving sound gets restarted.
    bool const active = a.numHeld || a.numFlights || a.hasNewProjectile || awaitingAction || activating ||
        (why == NNB_AHEAD_WHY_MOVE && (fields & NNB_ZPF_ENVIRONMENT) && g.nearby());
    // A snapshot can arrive before the first local input after a stall.
    // Keep the visual clock of a recent flight through that empty interval.
    if (to <= from && a.numFlights && from - a.runTo <= NNB_AHEAD_MAXTICKS)
        return;
    if (to <= from || (!a.numTouched && !active && !worldView))
    {
        NNB_AheadForgetShown(a);
        a.runFrom = from, a.runTo = to, a.runInputEnd = inputEnd;
        return;
    }

    uint32_t const now = timerGetTicks();
    // While this player's own view is the run's (Shadow Warrior's turret,
    // net_ahead.cpp), a run left out is the view standing still.
    bool const viewIsRuns = worldView || (a.viewFromRunAt && now - a.viewFromRunAt < 250);
    // The end of one split prediction can be followed by the first half of
    // the next in the input loop, before another picture is presented. Give
    // expensive runs one pass per picture. Input and camera prediction still
    // advance immediately, including views driven by a predicted turret.
    if (a.ranSincePicture && a.avgMs >= NNB_AHEAD_SPLIT_MS)
        return;
    // A run at every other input of this player's, the picture of the last
    // carried on meanwhile (NNB_AheadDrawBegin), unless a key that does
    // something to the world was pressed in the newest. A run is a few game
    // ticks run twice from a copy of the match: in Ion Fury 10 ms, after each
    // of its inputs (30 a second) whenever anything was near (in Ion Fury,
    // nearly always). A picture waits for it: one in every two or three came
    // late, and moving about and aiming went in fits; at a screen's rate of
    // 120 or 144 a second, a picture was missed at every run.
    bool const retry = a.deferredInputEnd >= 0 && inputEnd >= a.deferredInputEnd && inputEnd - a.deferredInputEnd < 2;
    if (!viewIsRuns && !activating && !retryAction && a.runInputEnd >= 0 && from >= a.runFrom && (retry || inputEnd - a.runInputEnd == 1)
        && !(g.intent(inputEnd - 1, inputEnd) == NNB_AHEAD_WHY_KEYS &&
             (inputEnd < 2 || g.intent(inputEnd - 2, inputEnd - 1) != NNB_AHEAD_WHY_KEYS)))
        return;

    // The budget: at most a share of the time. What was spent fades with a
    // time constant of a second, so that spending at a steady rate of r ms a
    // second it comes to r: the share is BUDGET_PCT of the time. (Halving it
    // once a second, it came to 2r, and the share was half of that.)
    uint32_t const dt = now - a.spentSince;
    if (dt > 0)
    {
        a.spentMs *= dt >= 10000 ? 0.0 : exp(-(double)dt / 1000.0);
        a.spentSince = now;
    }
    static int const budgetPct = getenv("NNB_AHEADBUDGET") ? atoi(getenv("NNB_AHEADBUDGET")) : NNB_AHEAD_BUDGET_PCT;   // testing aid: another share
    // While this player's own view is the run's, a larger share. (At 3.4 ms
    // a run, 40 a second, a turret's runs came to the share and every few
    // seconds one was left out for 80 ms: the aim stood still and then leapt
    // on by 28 degrees.)
    bool const overBudget = a.spentMs > budgetPct * (viewIsRuns ? 4 : 1) * 10.0;
    // A single slow frame shouldn't suppress the entire next shot. Reserve
    // a few passes for its launch. Holding fire never replenishes them.
    // A long frame can consume the whole budget for a second. A projectile
    // only has CARRY ticks of travel beyond the last simulated pose. Refresh
    // halfway through that window so it never sits at its end waiting for
    // the budget to recover. Ended flights only need their existing poses.
    bool refreshFlight = false, refreshAction = false;
    if (overBudget && a.runInputEnd >= 0 && inputEnd - a.runInputEnd >= NNB_AHEAD_CARRY / 2)
    {
        // Redneck dynamite leaves the hand on frame 12. Five fast passes
        // can all land before then. Space the remaining checks like the
        // refreshes for a projectile already in flight.
        refreshAction = awaitingAction && !a.actionRuns && NNB_AheadRecentTrigger(g, inputEnd);
        for (int j = 0; j < a.numFlights; ++j)
            if (!a.flight[j].ended)
            {
                refreshFlight = true;
                break;
            }
    }
    bool const refreshView = worldView && (a.runInputEnd < 0 || inputEnd - a.runInputEnd >= 2);
    bool const priority = budgetPct > 0 && (activating || retryAction || (awaitingAction && a.actionRuns > 0)
                                            || refreshAction || refreshFlight || refreshView);
    if (overBudget && !priority)
    {
        a.skipped++;
        return;
    }
    // In two parts when there is a run without (environment) and the game
    // can tell when the others' inputs come: a picture waits for half as
    // long. (A run of Ion Fury's, 10 ms, made the picture after it late at
    // any screen rate over 60 a second, and often at 60.) Not while this
    // player's own view is the run's: it would be a picture behind. Not for
    // runs that take little time (Shadow Warrior's, 1.7 ms): two parts copy
    // the match twice, and two pictures wait instead of one.
    static bool const onePart = getenv("NNB_AHEADONEPART") && atoi(getenv("NNB_AHEADONEPART")) > 0;   // testing aid: whole runs
    // At low frame rates every packet can invalidate the comparison part
    // before the next picture. Finish the retry in one pass so a newly
    // launched projectile doesn't sit at the muzzle for several pictures.
    bool launching = false;
    for (int j = 0; j < a.numFlights; ++j)
        if (a.flight[j].count < 3 && !a.flight[j].ended)
            launching = true;
    // Once only previously touched objects remain, keep advancing them
    // (especially doors and lifts) without looking for new differences.
    // Ambient animations and lighting can otherwise keep the comparison
    // alive indefinitely after the player has stopped interacting.
    // A passing train needs one simulation for its pose. The second pass
    // only identifies changes caused by interaction with the world.
    bool const compare = worldView && a.avgMs >= NNB_AHEAD_SPLIT_MS
        ? activating || awaitingAction || a.numFlights || a.numHeld || (active && !overBudget && (inputEnd & 1) == 0)
        : (active || (viewIsRuns && !worldView));
    // Three input ticks between runs can put an entire launch between
    // pictures. Do both halves together before an update can replace it.
    bool const delayedFrame = awaitingAction && a.runInputEnd >= 0 && inputEnd - a.runInputEnd >= 3;
    bool const twoParts = !delayedFrame && compare && (fields & NNB_ZPF_ENVIRONMENT) && g.inputsSeen && !viewIsRuns && !onePart
                          && !a.splitInterrupted && !retryAction && !launching && !(overBudget && priority && !activating) && a.avgMs >= NNB_AHEAD_SPLIT_MS;
    if (twoParts)
    {
        // A long comparison started immediately after presentation often
        // spans another network tick. Its result has to be discarded and
        // both passes repeated. Put these passes on either side of the
        // same draw. Shorter comparisons still use time between frames.
        bool const longRun = a.avgMs >= 2 * NNB_AHEAD_SPLIT_MS;
        if (phase != (longRun ? NNBAheadPhase::BeforeDraw : NNBAheadPhase::AfterDraw))
        {
            a.startAfterPicture = !longRun;
            return;
        }
    }
    a.splitInterrupted = false;
    a.startAfterPicture = false;
    NNB_AheadRunPart(a, g, from, to, inputEnd, fields, twoParts ? 1 : 0, compare, activating);
    if (a.log >= 3)   // testing aid: what is touched, by tile, once a second
    {
        static uint32_t last;
        if (timerGetTicks() - last >= 1000)
        {
            last = timerGetTicks();
            char line[512];
            int len = snprintf(line, sizeof(line), "ahead: touched tiles:");
            int counted[MAXSPRITES / 64] = {};
            (void)counted;
            for (int i = 0; i < MAXSPRITES && len < (int)sizeof(line) - 24; i++)
                if (a.touchedSprite[i] >= 0)
                    len += snprintf(line + len, sizeof(line) - len, " %d:%d%s", i, (int)a.endSprite[i].picnum, a.endSprite[i].statnum == MAXSTATUS ? "(gone)" : "");
            fprintf(stderr, "%s\n", line);
        }
    }
}

// After the match moved projectile <i> (tile <picnum>, made in tick <tick> at
// <fx>,<fy>,<fz> by player <player>) on by <steps> ticks (NNB_FfMove, which
// said <hitAt>): what the picture does of it. Other players' projectiles,
// and this player's own when the run ahead did not show them, slide from
// where they were made to where they are, as fast as they would have flown
// (glue/nnbzeroping.h); this player's own the run showed is slid over by the
// run (NNB_AheadSeeMatch).
static inline void NNB_FfMoved(int i, int picnum, int player, bool mine, int32_t tick, int32_t fx, int32_t fy, int32_t fz, int steps, int hitAt,
                               int ticksASecond, nnb_zppoint_t const *path = nullptr, int pathCount = 0)
{
    static bool const log = getenv("NNB_FIRELOG") && atoi(getenv("NNB_FIRELOG")) > 0;   // testing aid
    if (hitAt)
    {
        if (log)
            fprintf(stderr, "projectile caught up: tick %d player %d tile %d hit something at step %d of %d\n", (int)tick, player, picnum, hitAt, steps);
        return;
    }
    if (!mine || !(NNB_ZpShown() & NNB_ZPF_PROJECTILES))
    {
        uint32_t const ms = steps * 1000 / ticksASecond;
        if (pathCount > 1)
            NNB_ZpCatchUpPath(i, tick, path, pathCount, ms);
        else
            NNB_ZpCatchUp(i, tick, fx, fy, fz, ms);
    }
    else if ((unsigned)i < MAXSPRITES)
    {
        auto &a = NNB_Ahead();
        a.movedOnMs[i] = (uint16_t)min(steps * 1000 / max(ticksASecond, 1), 65535);
        if (path && pathCount > 1 && pathCount <= NNB_ZP_PATH && a.numGuidedPaths < NNB_AHEAD_BORN
            && a.game && a.game->guidedAge && a.game->guidedAge(i) > 0)
        {
            auto &p = a.guidedPath[a.numGuidedPaths++];
            p.sprite = (int16_t)i;
            p.made = NNB_Zp().madeAs[i];
            p.tick = tick;
            p.count = (int16_t)pathCount;
            memcpy(p.point, path, sizeof(*path) * pathCount);
        }
        NNB_ZpCatchUpMadeAgain(i, tick);   // (its hand-over from the stand-in, NNB_AheadHandOver)
    }
    if (log)
        fprintf(stderr, "projectile caught up: tick %d player %d tile %d by %d ticks, %d units\n", (int)tick, player, picnum, steps,
                (int)sqrt((double)(sprite[i].x - fx) * (sprite[i].x - fx) + (double)(sprite[i].y - fy) * (sprite[i].y - fy)));
}

// ---------------------------------------------------------------------------
// The picture.
// ---------------------------------------------------------------------------

// Testing aid: NNB_AHEADWATCH=<sector> prints that sector's heights as drawn
// in every frame (to see that the picture neither jumps nor stalls when the
// run lets go of it).
// NNB_AHEADWATCH=auto: the sector the run touched last, from then on.
static inline void NNB_AheadWatch(nnb_ahead_t const &a)
{
    static char const *const env = getenv("NNB_AHEADWATCH");
    static int watch = !env ? -1 : !strcmp(env, "auto") ? -2 : atoi(env);
    static int const autoWatch = watch == -2;
    if (autoWatch && a.numSect > 0)
        watch = a.sect[a.numSect - 1].sect;
    if (watch < 0 || watch >= numsectors || g_nnbAhead)
        return;
    bool const ahead = a.drawing && a.touchedSect[watch] >= 0;
    fprintf(stderr, "watch: at %.1f ms sector %d drawn ceiling %d floor %d (%s)\n", timerGetFractionalTicks(), watch, (int)sector[watch].ceilingz,
            (int)sector[watch].floorz, ahead ? "ahead" : "match");
}

// A sector's height carried on past the run's end goes no further than where
// the doors and lifts of Build's games stop: the nearest height the way it
// moves of a sector next to it, or its own other plane. <last>: the run's,
// <carried>: on from it.
static inline int32_t NNB_AheadCarryHeight(int sect, int32_t last, int32_t carried, int32_t other)
{
    if (carried == last)
        return carried;
    bool const up = carried < last;
    bool have = up ? other < last : other > last;
    int32_t stop = other;
    auto const consider = [&](int32_t h) {
        if ((up ? h < last : h > last) && (!have || (up ? h > stop : h < stop)))
            stop = h, have = true;
    };
    for (int w = sector[sect].wallptr, end = w + sector[sect].wallnum; w < end; w++)
    {
        int const n = wall[w].nextsector;
        if ((unsigned)n < (unsigned)numsectors && n != sect)
            consider(sector[n].ceilingz), consider(sector[n].floorz);
    }
    return !have ? carried : up ? max<int32_t>(carried, stop) : min<int32_t>(carried, stop);
}

// Before the rooms are drawn (after the game has blended its own sectors and
// walls): the touched ones as the run has them. <smoothratio>: as the
// player's own view is blended (0..65536) between its two newest inputs: by
// this computer's clock, not the match's ticks (they come a round trip later
// and unevenly: what the run shows stood still while the match waited for a
// tick, and went back when it came).
//
// When runs are left out (in a web browser a run of a large level can take
// longer than a picture, and the runs have a share of the time), what the
// last one shows is carried on, as far as the player's own view has moved on
// since it, up to NNB_AHEAD_CARRY ticks, and stays there after that. Taken no
// further than one tick, a door, a lift, a rocket went back a tick at every
// tick of the player's and then leapt forward at the next run.
static inline void NNB_AheadDrawBegin(int smoothratio)
{
    auto &a = NNB_Ahead();
    if (!g_nnbAhead && !a.drawing)
        a.pictureTime = timerGetFractionalTicks();
    int32_t const since = a.game && a.runInputEnd >= 0 ? clamp(a.game->inputEnd() - a.runInputEnd, 0, NNB_AHEAD_CARRY + 1) : 0;
    a.smooth = min<int32_t>(clamp(smoothratio, 0, 65536) + since * 65536, (NNB_AHEAD_CARRY + 1) * 65536);
    if (a.log >= 2 && !g_nnbAhead)   // testing aid: the blend of each picture
        fprintf(stderr, "ahead: picture at %.1f ms blends %d (%d ticks since the run and %d)\n", timerGetFractionalTicks(), a.smooth, since, smoothratio);
    if (!a.shown || a.drawing || g_nnbAhead)
    {
        NNB_AheadWatch(a);
        return;
    }
    a.drawing = true;
    for (int k = 0; k < a.numSect; k++)
    {
        auto &o = a.sect[k];
        auto &s = sector[o.sect];
        o.match = s;
        s = o.s[1];
        s.ceilingz = NNB_AheadBlend(o.s[0].ceilingz, o.s[1].ceilingz, a.smooth);
        s.floorz = NNB_AheadBlend(o.s[0].floorz, o.s[1].floorz, a.smooth);
        if (a.smooth > 65536)
        {
            s.ceilingz = NNB_AheadCarryHeight(o.sect, o.s[1].ceilingz, s.ceilingz, o.s[1].floorz);
            s.floorz = NNB_AheadCarryHeight(o.sect, o.s[1].floorz, s.floorz, o.s[1].ceilingz);
        }
    }
    for (int k = 0; k < a.numWall; k++)
    {
        auto &o = a.wall[k];
        auto &w = wall[o.wall];
        o.match = w;
        w = o.w[1];
        w.x = NNB_AheadBlend(o.w[0].x, o.w[1].x, a.smooth);
        w.y = NNB_AheadBlend(o.w[0].y, o.w[1].y, a.smooth);
    }
    NNB_AheadWatch(a);
}

// While the run's sectors are drawn: how much higher (less) or lower the
// floor of sector <sect> under (x, y) is drawn than the match has it, for
// something at height <z> that stands on it (no more than <reach> above the
// match's floor). 0: not drawn otherwise, or <z> not on it.
//
// What stands on a lift this player has started rides it as it is drawn: the
// player's own view (each game, after its view is placed) and the match's
// sprites (NNB_AheadAddTsprites). Else the lift rises the round trip before
// the view does (the view sinks into the floor), or sinks under a player.
static inline int32_t NNB_AheadFloorMoved(int sect, int32_t x, int32_t y, int32_t z, int32_t reach)
{
    auto const &a = NNB_Ahead();
    if (!a.drawing || (unsigned)sect >= (unsigned)numsectors)
        return 0;
    for (int k = 0; k < a.numSect; k++)
        if (a.sect[k].sect == sect)
        {
            int32_t const match = getflorzofslopeptr((usectorptr_t)&a.sect[k].match, x, y);
            int32_t const drawn = getflorzofslope(sect, x, y);
            // A player can ride a fast lift farther than <reach> from the
            // match's floor in one prediction run. Accept the drawn floor as
            // well: otherwise the camera alternates between riding the lift
            // and staying behind as the lift crosses that threshold.
            bool const nearMatch = z <= match + 256 && match - z <= reach;
            bool const nearDrawn = z <= drawn + 256 && drawn - z <= reach;
            if (!nearMatch && !nearDrawn)
                return 0;
            return drawn - match;
        }
    return 0;
}

// The same for a player's view (at <z>, no higher above its floor than a
// player's eyes are when standing).
enum { NNB_AHEAD_VIEWREACH = 72 << 8 };
static inline int32_t NNB_AheadViewFloorMoved(int sect, int32_t x, int32_t y, int32_t z)
{
    int32_t const dz = NNB_AheadFloorMoved(sect, x, y, z, NNB_AHEAD_VIEWREACH);
    if (dz)
        NNB_AheadViewFromRun();   // (the view rides a lift as the run has it: a run left out, it stood still)
    return dz;
}

// After the picture: the match's sectors and walls back.
static inline void NNB_AheadDrawEnd(void)
{
    auto &a = NNB_Ahead();
    if (!a.drawing)
        return;
    a.drawing = false;
    for (int k = a.numWall - 1; k >= 0; k--)
        wall[a.wall[k].wall] = a.wall[k].match;
    for (int k = a.numSect - 1; k >= 0; k--)
        sector[a.sect[k].sect] = a.sect[k].match;
}

// In the game's sprite pass, first thing (NNB_ZpHideTsprites): the match's
// sprites drawn as the run has them, or gone in it, are left out.
static inline void NNB_AheadHideTsprites(void)
{
    auto &a = NNB_Ahead();
    if (!a.shown || g_nnbAhead)
        return;
    for (int j = spritesortcnt - 1; j >= 0; j--)
    {
        int const o = tsprite[j].owner;
        if ((unsigned)o >= MAXSPRITES || (!NNB_AheadBit(a.hide, o) && a.held[o] < 0))
            continue;
        bool pending = false;
        for (int n = 0; a.firedAt[o].match && n < a.numFlights; ++n)
            if (a.flight[n].needsAppearance && a.flight[n].matchOwner == o)
            {
                pending = true;
                break;
            }
        if (!pending)
            tsprite[j] = tsprite[--spritesortcnt];
    }
}

// Last thing in it (NNB_ZpAddTsprites, before the projectiles catching up are
// moved): the run's, blended between its two last ticks.
static inline bool NNB_ZpCatching(int i);   // nnbzeroping.h

// The run's sprites added to the picture: what it drew of them before a new
// run came goes on as it went. A run ahead is not made for every picture
// (in Ion Fury one in three ticks: a run takes 15 ms), and the picture of
// the last is carried on past its end meanwhile; a sprite made in its last
// tick has no tick before to go by, and went on at what its first tick
// moved it (an Ion Fury grenade 80% as fast as it flew), and at the next
// run leapt the rest (280 units). Whatever a new run has otherwise than the
// last picture's way (a bounce the run ahead saw only now) is eased away:
// <offset> is how far it is drawn off, going to nothing in
// NNB_AHEAD_EASE_MS.
static inline void NNB_AheadKeepWay(nnb_ahead_t &a)
{
    // Portals and mirrors draw the same world multiple times in one frame.
    double const now = a.pictureTime;
    if (now != a.drawnTime)
    {
        a.drawnTime = now;
        a.drawnNow ^= 1;
        a.numDrawn[a.drawnNow] = 0;
    }
    auto const *prev = a.drawn[a.drawnNow ^ 1];
    int const numPrev = a.numDrawn[a.drawnNow ^ 1];
    for (int h = a.numPend - 1; h >= 0; h--)   // (not drawn since: it is let be)
        if (now - a.pend[h].at > 300)
            a.pend[h] = a.pend[--a.numPend];
    auto *cur = a.drawn[a.drawnNow];
    int &numCur = a.numDrawn[a.drawnNow];
    for (int j = a.addedFrom; j < spritesortcnt && j - a.addedFrom < a.numAdded; j++)
    {
        int const owner = tsprite[j].owner;
        auto const &entry = a.ts[1][a.addedSlot[j - a.addedFrom]];
        // A live flight has its own presentation clock. In Blood the
        // explosion reuses the missile's slot, even while the last few
        // pictures of the missile are still being presented.
        // A vehicle and its attachments share the same interpolation.
        // Easing each piece on its own makes it swing away in a turn.
        if (entry.flight || entry.car.valid() ||
            (!entry.made && (unsigned)owner < MAXSPRITES && NNB_AheadBit(a.attached, owner)))
            continue;
        int32_t const born = entry.born;
        bool first = true;
        for (int m = 0; m < numCur && first; m++)
            first = !(cur[m].owner == owner && cur[m].born == born);
        if (!first || numCur >= NNB_AHEAD_DRAWN)
            continue;
        auto const *p = (nnb_ahead_t::drawn_t const *)nullptr;
        for (int m = 0; m < numPrev && !p; m++)
            if (prev[m].owner == owner && prev[m].born == born)
                p = &prev[m];
        // A matched piece of debris changes from a predicted birth tick
        // to the match's sprite. Preserve its trajectory across that boundary.
        // Projectiles already have their own handover below.
        if (!p && born < 0 && (unsigned)owner < MAXSPRITES && a.held[owner] >= 0
            && !NNB_AheadIsProjectile(a, owner))
            for (int m = 0; m < numPrev && !p; ++m)
                if (prev[m].owner == owner && prev[m].tile == entry.pic && prev[m].born >= 0
                    && abs(prev[m].born - a.held[owner]) <= NNB_ZP_NEAR)
                    p = &prev[m];
        // The match's own taking over from a stand-in: it slides over from
        // where the stand-in would be now (NNB_AheadHandOver).
        for (int h = 0; h < a.numPend; h++)
            if (a.pend[h].sprite == owner)
            {
                // From the stand-in as the last picture drew it, if it did
                // (else as it was when the match's was seen, pictures ago:
                // a grenade's fall then went on as it was, and it was drawn
                // 300 units off).
                auto o = a.pend[h];
                for (int m = 0; m < numPrev; m++)
                    if (prev[m].owner == owner && prev[m].born == o.born && prev[m].moving)
                    {
                        o.x = prev[m].x, o.y = prev[m].y, o.z = prev[m].z, o.sect = prev[m].sect;
                        o.vx = prev[m].vx, o.vy = prev[m].vy, o.vz = prev[m].vz, o.at = prev[m].at;
                        break;
                    }
                double const dt = clamp(now - o.at, 0.0, 250.0);
                int32_t const ex = o.x + (int32_t)(o.vx * dt), ey = o.y + (int32_t)(o.vy * dt), ez = o.z + (int32_t)(o.vz * dt);
                if (!NNB_AheadWarp(ex, ey, ez, o.sect, tsprite[j]))
                    NNB_ZpCatchUpBy(owner, o.tick, ex - tsprite[j].x, ey - tsprite[j].y, ez - tsprite[j].z, o.ms, true);
                if (a.log)
                    fprintf(stderr, "ahead: sprite %d slides over from the stand-in by %d %d %d in %u ms at %.1f ms\n", owner, ex - tsprite[j].x,
                            ey - tsprite[j].y, ez - tsprite[j].z, o.ms, now);
                a.pend[h] = a.pend[--a.numPend];
                break;
            }
        double const dt = p ? now - p->at : 0;
        bool const continuous = p && dt >= 0 && dt < 200 && !NNB_AheadWarp(p->x, p->y, p->z, p->sect, tsprite[j]);
        nnb_spriteoffset_t offset = continuous ? p->offset : nnb_spriteoffset_t{};
        int32_t dx = 0, dy = 0, dz = 0;
        bool const revised = continuous && p->moving && p->runs != a.runs && (born >= 0 || !NNB_ZpCatching(owner));
        if (revised)
        {
            dx = p->x + (int32_t)(p->vx * dt) - tsprite[j].x;
            dy = p->y + (int32_t)(p->vy * dt) - tsprite[j].y;
            dz = p->z + (int32_t)(p->vz * dt) - tsprite[j].z;
        }
        if (NNB_SpriteBlend(offset, now, revised, dx, dy, dz) && a.log >= 2)
            fprintf(stderr, "ahead: sprite %d of tick %d eased back on its way by %d %d %d at %.1f ms\n", owner, (int)born, dx, dy, dz, now);
        if (dx || dy || dz)
            for (int k = j; k < spritesortcnt && k - a.addedFrom < a.numAdded; k++)
                if (tsprite[k].owner == owner && a.ts[1][a.addedSlot[k - a.addedFrom]].born == born
                    && !a.ts[1][a.addedSlot[k - a.addedFrom]].flight)
                {
                    tsprite[k].x += dx;
                    tsprite[k].y += dy;
                    if (k == j || (unsigned)tsprite[k].sectnum >= (unsigned)numsectors
                        || tsprite[k].z < getflorzofslope(tsprite[k].sectnum, tsprite[k].x, tsprite[k].y) - 256)
                        tsprite[k].z += dz;
                }
        auto &c = cur[numCur++];
        c = { (int16_t)owner, entry.pic, tsprite[j].sectnum, born, tsprite[j].x, tsprite[j].y, tsprite[j].z, 0, 0, 0,
              now, a.runs, false, (int64_t)(a.runInputEnd - 2) * 65536 + a.smooth, offset };
        if (continuous && dt > 0.5)
        {
            c.vx = (float)((c.x - p->x) / dt), c.vy = (float)((c.y - p->y) / dt), c.vz = (float)((c.z - p->z) / dt);
            c.moving = true;
        }
    }
}

static inline void NNB_AheadAddTsprites(nnb_zpcull_t &cull)
{
    auto &a = NNB_Ahead();
    a.addedFrom = spritesortcnt;
    a.numAdded = 0;
    if (!a.shown || g_nnbAhead)
    {
        a.numDrawn[0] = a.numDrawn[1] = 0;
        return;
    }
    // Record which segment is on screen. Use it after all children
    // (including the run's smoke) have been added to the picture.
    struct { int sprite, end; } trail[NNB_AHEAD_BORN] = {};
    // A real launch can arrive between two prediction passes. Until
    // the next one has sampled its appearance, move the original rendered
    // sprite along the path and keep the game's view-dependent animation.
    for (int n = 0; n < a.numFlights; ++n)
    {
        auto &f = a.flight[n];
        if (!f.needsAppearance || f.ended || f.matchOwner < 0 || a.held[f.matchOwner] != f.confirmed)
            continue;
        for (int j = 0; j < spritesortcnt; ++j)
        {
            auto &t = tsprite[j];
            if (t.owner != f.matchOwner || t.statnum != f.pose(0).statnum)
                continue;
            tspritetype pose = t;
            if (NNB_AheadFlightPose(a, n + 1, pose, &trail[n].end))
            {
                t.xyz = pose.xyz;
                t.sectnum = pose.sectnum;
                trail[n].sprite = j;
            }
            break;
        }
    }
    // The match's own on a floor drawn as the run has it ride it
    // (NNB_AheadFloorMoved).
    if (a.drawing && a.numSect)
        for (int j = 0; j < spritesortcnt; j++)
        {
            auto &t = tsprite[j];
            if ((unsigned)t.sectnum >= (unsigned)numsectors || (unsigned)t.picnum >= MAXTILES)
                continue;
            int32_t bottom = t.z;
            if (t.cstat & 128)   // (its z is its middle)
                bottom += (tilesiz[t.picnum].y * t.yrepeat) << 1;
            t.z += NNB_AheadFloorMoved(t.sectnum, t.x, t.y, bottom, 4 << 8);
        }
    int from = 0;
    // A sprite made in the run's last tick: where its first tsprite (the
    // sprite) is drawn off the run's end, the others the game adds for it go
    // as well (a grenade's shadow; z only those off the floor). (Each started
    // where the sprite did: the shadow went from the grenade's height down
    // through the floor.)
    struct { int32_t dx, dy, dz; bool set; } off[NNB_AHEAD_BORN] = {};
    for (int k = 0; k < a.numTs[1] && spritesortcnt < maxspritesonscreen; k++)
    {
        auto const &e = a.ts[1][k];
        // A confirmation can arrive after this picture was recorded.
        // Re-adding a touched copy would bypass NNB_ZpHideTsprites.
        if (!e.made && NNB_ZpIsHidden(e.owner))
            continue;
        if (spritesortcnt - a.addedFrom >= NNB_AHEAD_TSPRITES)
            break;
        auto &t = tsprite[spritesortcnt];
        t = e.t;
        e.car.placeSprite(t);
        vec3_t const endPos = t.xyz;
        int segmentEnd = 0;
        if (e.flight && !NNB_AheadFlightPose(a, e.flight, t, &segmentEnd))
            continue;
        // The same sprite before the last tick (the tsprites come in the same
        // order), or where one made in it starts.
        bool before = e.flight != 0;
        for (int m = from; !before && m < a.numTs[0]; m++)
            if (NNB_AheadSameTs(a.ts[0][m], e))
            {
                auto p = a.ts[0][m].t;
                a.ts[0][m].car.placeSprite(p);
                NNB_AheadPose(t, p.x, p.y, p.z, p.sectnum, a.smooth);
                from = m + 1;
                before = true;
                break;
            }
        for (int b = 0; b < a.numStart && b < NNB_AHEAD_BORN && !before; b++)
            if (a.start[b].owner == e.owner)
            {
                before = true;
                if (off[b].set)
                {
                    t.x += off[b].dx;
                    t.y += off[b].dy;
                    if ((unsigned)t.sectnum >= (unsigned)numsectors || t.z < getflorzofslope(t.sectnum, t.x, t.y) - 256)
                        t.z += off[b].dz;
                    break;
                }
                vec3_t start = { a.start[b].x, a.start[b].y, a.start[b].z };
                a.start[b].car.place(start);
                NNB_AheadPose(t, start.x, start.y, start.z, a.start[b].sect, a.smooth);
                off[b] = { t.x - endPos.x, t.y - endPos.y, t.z - endPos.z, true };
            }
        // A later position may be in an occluded room. Cull in this pose's
        // sector, after selecting the segment, not in the last tick's sector.
        if ((unsigned)t.sectnum >= (unsigned)numsectors || !bitmap_test(gotsector, t.sectnum))
            continue;
        // A state load can deliver a missile and part of its trail without
        // running any spawn callbacks. Its puffs can then be in both lists
        // until the next replay. Keep the predicted animation only for the
        // same slot, source, tile and position. A reused slot is not enough.
        if (e.made && !e.flight && (unsigned)e.owner < MAXSPRITES && (unsigned)e.by < MAXSPRITES
            && (a.held[e.by] >= 0 || a.touchedSprite[e.by] >= 0))
        {
            auto const &m = sprite[e.owner];
            if (m.statnum == t.statnum && m.picnum == e.pic && m.sectnum == t.sectnum
                && m.x == t.x && m.y == t.y && NNB_AheadOwner(a, e.owner) == e.by)
                for (int j = 0; j < a.addedFrom; ++j)
                    if (tsprite[j].owner == e.owner)
                        cull.hide(j);
        }
        if (segmentEnd)
            trail[e.flight - 1] = { spritesortcnt, segmentEnd };
        a.addedSlot[a.numAdded++] = (int16_t)k;
        ++spritesortcnt;
    }
    NNB_AheadKeepWay(a);
    for (int n = 0; n < a.numFlights; ++n)
    {
        auto &f = a.flight[n];
        int const end = trail[n].end;
        if (!end && !(f.guided && f.ended && f.missing))
            continue;
        int const i = f.matchOwner;
        bool const same = i >= 0 && (a.held[i] == f.confirmed || (a.touchedSprite[i] >= 0 && sprite[i].picnum == f.launch.pic));
        if (!end)
        {
            // A slow frame can show the predicted impact before the match
            // retires its last missile light. There is no longer a moving
            // tip to clip against. Keep the smoke and explosion intact.
            nnb_zptrail_t const route = { f.launch.pic, {}, {}, n, f.launch.started, -1 };
            cull.trail(f.owner, same ? i : -1, route, 0, 0, 0);
            continue;
        }
        auto const p = f.drawn(end - 1), q = f.drawn(end);
        // A portal displacement is not the direction of travel.
        if (NNB_AheadWarp(p.x, p.y, p.z, p.sectnum, q))
            continue;
        vec3_t const step = { q.x - p.x, q.y - p.y, q.z - p.z };
        int const head = trail[n].sprite;
        nnb_zptrail_t const route = { f.launch.pic, tsprite[head].xyz, step, n, f.launch.started, head };
        cull.trail(f.owner, same ? i : -1, route, step.x, step.y, step.z >> 4);
    }
}

// Whether tsprite <j> of the picture is of a sprite the run made (after
// NNB_AheadAddTsprites): not the match's of that number.
static inline bool NNB_AheadTsMade(int j)
{
    auto &a = NNB_Ahead();
    int const k = j - a.addedFrom;
    if (k < 0 || k >= a.numAdded || k >= NNB_AHEAD_TSPRITES)
        return false;
    auto const &entry = a.ts[1][a.addedSlot[k]];
    return entry.born >= 0 || entry.flight;
}

// What made the sprite tsprite <j> of the picture is (after
// NNB_AheadAddTsprites): as the run had it for one of the run's, else the
// match's.
static inline int NNB_AheadTsMaker(int j, bool *fromRun)
{
    auto &a = NNB_Ahead();
    int const k = j - a.addedFrom;
    bool const added = k >= 0 && k < a.numAdded && k < NNB_AHEAD_TSPRITES;
    if (fromRun)
        *fromRun = added;
    if (added)
    {
        auto const &entry = a.ts[1][a.addedSlot[k]];
        return entry.flight ? -1 : entry.by;
    }
    int const i = tsprite[j].owner;
    return (unsigned)i < MAXSPRITES ? NNB_AheadOwner(a, i) : -1;
}

#endif
