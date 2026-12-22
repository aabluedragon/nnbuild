// Async netplay (server-authoritative), every game's default since 1.0.38:
// the host runs the match's ticks at its own pace and never waits for a
// player; each player feels its own connection only. --lockstep (-lck) gives
// the old way, where every tick waits for every player's input
// (glue/nnblockstep.h).
//
// A player's inputs are numbered like the ticks (0 at every start of the tick
// numbering), and input n is meant for tick n.
// - An input that reaches the host before its tick is sent fills that tick.
// - A tick sent without the player's input gets a stand-in: the player's
//   newest input without its turning (held buttons and movement go on), or a
//   still input once nothing has come from the player for
//   NNB_ASYNC_HOLD_TICKS (one who went away does not run on firing).
// - An input that comes after its tick was sent fills no later tick: that
//   pushed every later input back for good, so a match's input lag grew with
//   each hitch. What it did that the stand-in did not (its turning, the
//   buttons it pressed) goes into the player's next tick instead; each game
//   has its own rule for that.
// - With the tick inputs the host tells each player how early its inputs
//   arrived at worst lately (its lead); the player moves its clock to keep
//   them arriving NNB_ASYNC_LEAD_LOW to NNB_ASYNC_LEAD_HIGH ticks early.
// - A player puts its own input in its game at once and predicts its own
//   player from it; the host's tick inputs then replace it with the input the
//   match used (the same, unless the stand-in took its place).
//
// Header-only, no engine headers needed.
#pragma once
#ifndef nnbasync_h_
#define nnbasync_h_

#include <stdint.h>

enum
{
    NNB_ASYNC_LEAD_LOW = 1,      // ticks early an input should arrive, at worst
    NNB_ASYNC_LEAD_HIGH = 2,     // earlier than this is input lag for nothing (others see us later)
    NNB_ASYNC_HOLD_TICKS = 15,   // half a second of stand-ins keep the held buttons
    NNB_ASYNC_NOREPORT = -128,   // the lead byte when no input came since the last report
    NNB_ASYNC_NOLEAD = 0x7fffffff,
    NNB_ASYNC_EARLY_REPORT = 8,  // an extra report this many ticks into a count
};

// Whether the host's tick <tick> (counted from the start of the count: a
// level, a player let in) carries the leads, on the host and on the players:
// every <every> ticks (a power of two), and in async also at tick
// NNB_ASYNC_EARLY_REPORT. A player whose clock starts behind (all its inputs
// come late, as they do at the start of a count over a slow connection) then
// moves it after a quarter of a second, not after a second.
static inline bool NNB_AsyncReportDue(int32_t tick, int32_t every, int async)
{
    return (tick & (every - 1)) == 0 || (async && tick == NNB_ASYNC_EARLY_REPORT);
}

// The host's account of one player's inputs.
typedef struct
{
    int32_t next;      // the number of the player's next input
    int32_t minlead;   // the least lead since the last report (NNB_ASYNC_NOLEAD: none)
    int32_t lastlead;  // the lead of the newest input
    int32_t missing;   // ticks sent since an input last came from the player
    int32_t late, standins;   // since the last report, for NNB_ASYNCLOG
} nnb_asyncin_t;

// A new tick numbering (a level, a player taken in): inputs count from 0.
static inline void NNB_AsyncInReset(nnb_asyncin_t *s)
{
    s->next = 0;
    s->minlead = NNB_ASYNC_NOLEAD;
    s->lastlead = 0;
    s->missing = 0;
    s->late = s->standins = 0;
}

// Host: the player's next input came while <tick> is the next tick to send.
// Returns its number; it is late if its tick has an input already.
static inline int32_t NNB_AsyncArrived(nnb_asyncin_t *s, int32_t tick)
{
    int32_t const n = s->next++;
    if (n - tick < s->minlead)
        s->minlead = n - tick;
    s->lastlead = n - tick;
    s->missing = 0;
    return n;
}

// Host: a tick goes out without the player's input. Whether its stand-in
// keeps the player's held buttons and movement (otherwise: a still input).
static inline bool NNB_AsyncStandInHolds(nnb_asyncin_t *s)
{
    s->standins++;
    return ++s->missing <= NNB_ASYNC_HOLD_TICKS;
}

// Host: the byte that tells the player its lead: the least of the report's
// inputs. When some came late, the lead of the newest instead (or one short,
// when that one came in time): the older ones may have been sent before the
// player's last move of its clock, or in a burst after a stall of its game,
// and moving the clock by them moved it too far (a player at 60 ms each way
// came back from 17 ticks early over 10 seconds after a join).
static inline int8_t NNB_AsyncLeadByte(nnb_asyncin_t const *s)
{
    int32_t v = s->minlead;
    if (v == NNB_ASYNC_NOLEAD)
        return NNB_ASYNC_NOREPORT;
    if (v < NNB_ASYNC_LEAD_LOW)
        v = s->lastlead < NNB_ASYNC_LEAD_LOW ? s->lastlead : NNB_ASYNC_LEAD_LOW - 1;
    return (int8_t)(v < -127 ? -127 : v > 127 ? 127 : v);
}

// Host: the next report starts.
static inline void NNB_AsyncNewReport(nnb_asyncin_t *s)
{
    s->minlead = NNB_ASYNC_NOLEAD;
    s->late = s->standins = 0;
}

// Player, at a report: how many ticks to move its clock back (negative:
// forward) so that its inputs arrive early enough and no earlier. Late, it
// moves forward at once by as much as it is short. When early, trim half
// the surplus above the target range. A hitch can leave several surplus
// ticks, and draining them one at a time leaves input queued for seconds.
static inline int32_t NNB_AsyncClockShift(int32_t lead)
{
    if (lead == NNB_ASYNC_NOREPORT)
        return 0;
    if (lead < NNB_ASYNC_LEAD_LOW)
        return lead - NNB_ASYNC_LEAD_LOW;
    if (lead > NNB_ASYNC_LEAD_HIGH)
    {
        int32_t const over = lead - NNB_ASYNC_LEAD_HIGH;
        return (over + 1) / 2;
    }
    return 0;
}

// A player's side of it: the host's newest report, and whether to let one go
// by. A move of the clock shows in the host's reports only a report later (the
// least lead of a stretch is that of its inputs sent before the move), so the
// report after a move is not acted on: acting on it moved the clock twice for
// one shortfall (from 5 ticks late to 7 early, in a test at 120 ms).
typedef struct
{
    int32_t report;   // the host's newest report (NNB_ASYNC_NOREPORT: none)
    bool fresh;       // not acted on yet
    bool hold;        // the clock moved: let the next report go by
} nnb_asyncclock_t;

static inline void NNB_AsyncClockReset(nnb_asyncclock_t *c)
{
    c->report = NNB_ASYNC_NOREPORT;
    c->fresh = c->hold = false;
}

// Player: the host's report came (the lead byte of the tick inputs).
static inline void NNB_AsyncClockReport(nnb_asyncclock_t *c, int32_t lead)
{
    c->report = lead;
    c->fresh = true;
}

// Player, at each of its inputs: ticks to move its clock back (negative:
// forward); not 0 only for a report not acted on yet. (Acting on a report at
// once, not at the player's next round tick, takes up to a report's worth of
// ticks off coming in time at the start of a level.) The games move the
// clock over a few ticks (timerSlewClock, so their predicted view does not
// jump); <moving>: the last move is not made yet. A report then, and the
// first after it, is not acted on (it tells of inputs sent before the move).
static inline int32_t NNB_AsyncClockUpdate(nnb_asyncclock_t *c, bool moving)
{
    if (!c->fresh)
        return 0;
    c->fresh = false;
    if (moving || c->hold)
    {
        c->hold = moving;
        return 0;
    }
    int32_t const shift = NNB_AsyncClockShift(c->report);
    c->hold = shift != 0;
    return shift;
}

// What a late input carries into the player's next tick, and what the
// player's prediction must know of it: up to NNB_ASYNC_OWED_N values of an
// input, each game's own (Duke: its turning, its looking, its walking forward
// and sideways). A game reads and writes them through an accessor <acc>, an
// object with
//   static int32_t get(Row const &row, int k)
//   static void    set(Row &row, int k, int32_t v)   (v clamped to the field)
//
// The host. A stand-in has no turning (the late input turned once already, a
// tick later) and repeats the last input's walking. Both used to lose what a
// late input did that its stand-in did not: its turning was carried into the
// player's next tick, but not its walking, so a player that started, stopped
// or changed its way while its inputs were late (a line that stalls a moment)
// was somewhere else in the match than on its own screen, and its view was
// pulled there: back or forward by a few hundred units at once. So the host
// keeps what each tick's stand-in had of the values (NNB_AsyncStandInMade),
// and the late input carries the difference (NNB_AsyncCarryLate) into the
// player's next tick (NNB_AsyncTakeCarry). Walking is speed given to the
// player (or, in PowerSlave, its way for the tick), so given a few ticks
// later it takes the player about as far: the match ends up where the player
// saw itself go.
enum { NNB_ASYNC_OWED_N = 4, NNB_ASYNC_BASE_RING = 64 };

static inline int32_t NNB_AsyncOwedAdd(int32_t a, int32_t b)
{
    int64_t const v = (int64_t)a + b;
    return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v;
}

// For an accessor's set: a value into a 16-bit field.
static inline int16_t NNB_AsyncClamp16(int32_t v)
{
    return (int16_t)(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
}

typedef struct
{
    int32_t tick[NNB_ASYNC_BASE_RING];                       // (-1: none)
    int32_t v[NNB_ASYNC_BASE_RING][NNB_ASYNC_OWED_N];
} nnb_asyncbase_t;

static inline void NNB_AsyncBaseReset(nnb_asyncbase_t *b)
{
    for (int i = 0; i < NNB_ASYNC_BASE_RING; i++)
        b->tick[i] = -1;
}

// Host: the stand-in <in> of the player's tick <tick> is made; before what is
// carried into it is added.
template <typename Row, typename Acc>
static inline void NNB_AsyncStandInMade(nnb_asyncbase_t *b, int32_t tick, int n, Row const &in, Acc)
{
    int const i = tick & (NNB_ASYNC_BASE_RING - 1);
    b->tick[i] = tick;
    for (int k = 0; k < n; k++)
        b->v[i][k] = Acc::get(in, k);
}

// Host: the player's input <late> of tick <tick> came after its stand-in
// went out: what it has more or less than that stand-in goes into <carry>.
// (A stand-in no longer known, of more than NNB_ASYNC_BASE_RING ticks ago, was
// a still one: no player's stand-in holds that long.)
template <typename Row, typename Acc>
static inline void NNB_AsyncCarryLate(nnb_asyncbase_t const *b, int32_t tick, int n, Row &carry, Row const &late, Acc)
{
    int const i = tick & (NNB_ASYNC_BASE_RING - 1);
    bool const known = b->tick[i] == tick;
    for (int k = 0; k < n; k++)
        Acc::set(carry, k, NNB_AsyncOwedAdd(Acc::get(carry, k), NNB_AsyncOwedAdd(Acc::get(late, k), known ? -b->v[i][k] : 0)));
}

// Host: a tick's input <in> (the player's own or a stand-in) takes what was
// carried; the carry's values are then 0.
template <typename Row, typename Acc>
static inline void NNB_AsyncTakeCarry(int n, Row &in, Row &carry, Acc)
{
    for (int k = 0; k < n; k++)
    {
        Acc::set(in, k, NNB_AsyncOwedAdd(Acc::get(in, k), Acc::get(carry, k)));
        Acc::set(carry, k, 0);
    }
}

// The player. Its prediction must do as the host does: from the host's tick
// that lacks a turn or a step, run on with its own next input alone, it went
// back by what was lacked, and on again when the host's next tick came with
// it (a mouse turn jumped up to 17 degrees each time an input came late, as
// one does now and then over a line that varies). So the player moves what
// the host's tick lacks into its own next input at once, as the host will.
typedef struct
{
    int32_t v[NNB_ASYNC_OWED_N];   // what no row of the player's took yet
} nnb_asyncowed_t;

static inline void NNB_AsyncOwedReset(nnb_asyncowed_t *o)
{
    for (int k = 0; k < NNB_ASYNC_OWED_N; k++)
        o->v[k] = 0;
}

// Player, before the host's input of tick T for this player takes the place
// of its own in its ring: <mine> is its own row of tick T as it predicted
// with it (null when it has not made input T yet), <host> the host's, <next>
// its row of tick T+1 when it has made that input (else null).
template <typename Row, typename Acc>
static inline void NNB_AsyncOwedHostRow(nnb_asyncowed_t *o, int n, Row const *mine, Row const &host, Row *next, Acc)
{
    for (int k = 0; k < n; k++)
    {
        if (!mine)
        {
            o->v[k] = NNB_AsyncOwedAdd(o->v[k], -Acc::get(host, k));   // (some of what it was owed)
            continue;
        }
        int32_t const lacks = NNB_AsyncOwedAdd(Acc::get(*mine, k), -Acc::get(host, k));
        if (next)
            Acc::set(*next, k, NNB_AsyncOwedAdd(Acc::get(*next, k), lacks));
        else
            o->v[k] = NNB_AsyncOwedAdd(o->v[k], lacks);
    }
}

// Player, when it puts its own new input <own> in its ring at <row>: when
// <hostHere> (the host's input of that tick came first, and stays), the host
// will carry what it has into a later tick; otherwise the row gets what is
// owed.
template <typename Row, typename Acc>
static inline void NNB_AsyncOwedMade(nnb_asyncowed_t *o, int n, Row *row, bool hostHere, Row const &own, Acc)
{
    for (int k = 0; k < n; k++)
    {
        if (hostHere)
            o->v[k] = NNB_AsyncOwedAdd(o->v[k], Acc::get(own, k));
        else
        {
            Acc::set(*row, k, NNB_AsyncOwedAdd(Acc::get(*row, k), o->v[k]));
            o->v[k] = 0;
        }
    }
}

#endif
