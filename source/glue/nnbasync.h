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
//   newest input with only a sustained turn (held buttons and movement go on), or a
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

#include <cmath>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <type_traits>
#include "nnbpacket.h"
#include "nnbstreamtiming.h"

enum
{
    NNB_ASYNC_LEAD_LOW = 1,      // ticks early an input should arrive, at worst
    NNB_ASYNC_LEAD_HIGH = 2,     // earlier than this is input lag for nothing (others see us later)
    NNB_ASYNC_HOLD_TICKS = 15,   // half a second of stand-ins keep the held buttons
    NNB_ASYNC_NOREPORT = -128,   // the lead byte when no input came since the last report
    NNB_ASYNC_NOLEAD = 0x7fffffff,
    NNB_ASYNC_EARLY_REPORT = 8,  // an extra report this many ticks into a count
    NNB_ASYNC_RESUME_TICKS = 32, // a long gap, beyond the host's held controls and a normal input batch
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
// The host. A stand-in repeats walking and a sustained turn. A single mouse
// delta is used only once. Both used to lose what a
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
// Store at least a full input window. A 3-4 second stall can deliver over
// a hundred commands at once. Losing the first held steps made the host
// walk them twice and left the client predicting a permanent correction.
enum { NNB_ASYNC_OWED_N = 4, NNB_ASYNC_BASE_RING = 256 };

static inline int32_t NNB_AsyncOwedAdd(int32_t a, int64_t b)
{
    int64_t const v = (int64_t)a + b;
    return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v;
}

// For an accessor's set: a value into a 16-bit field.
static inline int16_t NNB_AsyncClamp16(int32_t v)
{
    return (int16_t)(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
}

// A dropped input may be repaid after the player lets go. Remember
// the player's full step in this game's units. A final tiny analog input
// must not stretch a running correction over thousands of ticks. Small corrections
// fit on the next tick. Several missed steps used to accelerate a Blood
// player to eleven times walking speed in one tick. Spread the excess,
// retaining a full step as a lower bound to avoid a tail after release.
struct nnb_movebudget_t
{
    int64_t step;

    void observe(int32_t x, int32_t y)
    {
        int64_t const mx = std::abs((int64_t)x), my = std::abs((int64_t)y);
        int64_t const speed = mx > my ? mx : my;
        if (speed > step)
            step = speed;
    }

    // Return the unpaid part including any rounding to a narrow field.
    template <typename Row, typename Acc>
    int64_t apply(Row &row, int k, int64_t debt, Acc) const
    {
        if (!debt)
            return 0;
        int64_t amount = debt;
        if (step && std::abs(debt) > step)
        {
            int64_t const share = (std::abs(debt) + 5) / 6;
            // A whole burst may arrive at once. Never send more than two
            // missed steps through collision on top of the live input.
            amount = share < step ? step : share > 2 * step ? 2 * step : share;
            if (debt < 0)
                amount = -amount;
        }
        int32_t const raw = Acc::get(row, k);
        Acc::set(row, k, NNB_AsyncOwedAdd(raw, amount));
        return debt + raw - Acc::get(row, k);
    }
};

typedef struct
{
    int32_t tick[NNB_ASYNC_BASE_RING];                       // (-1: none)
    int32_t v[NNB_ASYNC_BASE_RING][NNB_ASYNC_OWED_N];
    int32_t lastAim[2];
    uint8_t steadyAim[2];
    uint32_t lastFire, pressedFire, heldFire[NNB_ASYNC_HOLD_TICKS];
    int32_t moveTick, moveX, moveY;
    nnb_movebudget_t walk;
    // Keep the entire difference here. A game input may have only
    // 16-bit movement fields. Narrow only the part used on one tick.
    int32_t owed[NNB_ASYNC_OWED_N];
    double turnCos, turnSin;
    int turnSteps;
} nnb_asyncbase_t;

static inline void NNB_AsyncBaseReset(nnb_asyncbase_t *b)
{
    for (int i = 0; i < NNB_ASYNC_BASE_RING; i++)
        b->tick[i] = -1;
    for (int k = 0; k < 2; ++k)
        b->lastAim[k] = b->steadyAim[k] = 0;
    b->lastFire = b->pressedFire = 0;
    for (auto &held : b->heldFire)
        held = 0;
    b->moveTick = b->moveX = b->moveY = b->turnSteps = 0;
    b->turnCos = b->turnSin = 0;
    b->walk = {};
    for (auto &value : b->owed)
        value = 0;
}

// A suspended client may have thousands of unmade inputs, even after it
// loaded the current world. Acknowledge [first,end) on the same ordered
// channel as its real inputs. No world state, slot or future tick comes
// from the client. Keep both ends' last real input for the delta codec.
struct nnb_asyncresume_t
{
    int epoch = -1; // only enabled by a verified key from a supporting host
    uint8_t type = 0;
    void (*send)(uint8_t *, int) = nullptr;

    void sendRange(int32_t first, int32_t end) const
    {
        uint8_t packet[10];
        auto w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, type);
        NNB_Put8(&w, epoch);
        NNB_Put32(&w, first);
        NNB_Put32(&w, end);
        send(packet, w.len);
    }
};

// The host has already chosen the input of every tick in the range.
// Only advance this sender's numbering. Never run ticks or modify a
// confirmed row, even when the range is much larger than the input ring.
static inline bool NNB_AsyncAcceptResume(nnb_asyncin_t &in, nnb_asyncbase_t &base, int32_t hostEnd,
                                         int epoch, nnb_reader_t r)
{
    int const count = NNB_Get8(&r);
    int32_t const first = (int32_t)NNB_Get32(&r), end = (int32_t)NNB_Get32(&r);
    if (!r.ok || r.pos != r.len || count != epoch || first < 0 || first != in.next ||
        (int64_t)end - first < NNB_ASYNC_RESUME_TICKS || end > hostEnd)
        return false;
    in.next = end;
    in.minlead = NNB_ASYNC_NOLEAD;
    in.lastlead = 0;
    in.missing = NNB_ASYNC_HOLD_TICKS;
    NNB_AsyncBaseReset(&base);
    if (getenv("NNB_ASYNCLOG"))
        fprintf(stderr, "Async input: accepted resume from %d to %d (host %d)\n", first, end, hostEnd);
    return true;
}

// Only samples received from the player establish a steady turn. A repeated
// stand-in never supplies evidence for the next one.
template <typename Row, typename Acc>
static inline void NNB_AsyncObserveAim(nnb_asyncbase_t *b, int axes, Row const &in, Acc)
{
    for (int k = 0; k < axes; ++k)
    {
        int32_t const value = Acc::get(in, k);
        // Device polling gives even a held turn slightly different
        // fixed-point deltas. Accept up to 1% variation. Reversals and
        // a transition to or from zero always reset the run.
        if (100 * std::abs((int64_t)value - b->lastAim[k]) > std::abs((int64_t)value))
            b->steadyAim[k] = 0;
        if (value && b->steadyAim[k] < 9)
            ++b->steadyAim[k];
        b->lastAim[k] = value;
    }
}

// A very short click can straddle two input samples only milliseconds
// apart. Do not extend it for half a second while waiting for a release.
// Each observed interval of a held trigger permits one missing interval.
static inline uint32_t NNB_AsyncUnheldFire(nnb_asyncbase_t const &b, int missing)
{
    if (missing <= 0 || missing > NNB_ASYNC_HOLD_TICKS)
        return b.lastFire;
    return b.lastFire & ~b.heldFire[missing - 1];
}

// Most games send world-space movement. Repeating the last vector during
// a steady turn sent the player straight ahead, then applied the difference
// from an entire curve at once. Learn rotation from two or more consecutive
// steps at the same speed. Relative forward/strafe input (Blood) stays
// constant on that path and needs no rotation.
template <typename Row, typename Acc>
static inline void NNB_AsyncObserveInput(nnb_asyncbase_t *b, int32_t tick, Row const &in, Acc acc, uint32_t fire = 0)
{
    NNB_AsyncObserveAim(b, Acc::aimAxes, in, acc);
    // Keep primary and secondary triggers independent. Only actual rows
    // establish a hold. Stand-ins never extend their own lifetime.
    for (int i = NNB_ASYNC_HOLD_TICKS - 1; i > 0; --i)
        b->heldFire[i] = fire & b->heldFire[i - 1];
    b->heldFire[0] = fire & b->lastFire;
    b->pressedFire = fire & ~b->lastFire;
    b->lastFire = fire;
    int32_t const x = Acc::get(in, Acc::aimAxes), y = Acc::get(in, Acc::aimAxes + 1);
    b->walk.observe(x, y);
    double const px = b->moveX, py = b->moveY;
    double const speed2 = (double)x * x + (double)y * y, prev2 = px * px + py * py;
    double const cross = px * y - py * x, dot = px * x + py * y;
    if ((uint32_t)tick - (uint32_t)b->moveTick == 1 && dot > 0 && speed2 >= .97 * prev2 &&
        speed2 <= 1.03 * prev2 && std::fabs(cross) > .015 * prev2 && std::fabs(cross) < .5 * prev2)
    {
        double const length = std::sqrt(speed2 * prev2);
        double const c = dot / length, s = cross / length;
        if (!b->turnSteps || std::fabs(b->turnSin - s) > .0125)
        {
            b->turnSteps = 1;
            b->turnCos = c;
            b->turnSin = s;
        }
        else
        {
            if (b->turnSteps < NNB_ASYNC_HOLD_TICKS)
                ++b->turnSteps;
            b->turnCos += (c - b->turnCos) / b->turnSteps;
            b->turnSin += (s - b->turnSin) / b->turnSteps;
        }
    }
    else
        b->turnSteps = 0;
    b->moveTick = tick;
    b->moveX = x;
    b->moveY = y;
}

// Host: the stand-in <in> of the player's tick <tick> is made; before what is
// carried into it is added.
template <typename Row, typename Acc>
static inline void NNB_AsyncStandInMade(nnb_asyncbase_t *b, int32_t tick, int n, Row &in, Acc, int axes, int missing)
{
    // Three identical real deltas distinguish a held turn from a flick.
    // Extrapolate at most the observed run minus one tick, capped at eight.
    // Recording that value in the baseline prevents paying it back twice.
    for (int k = 0; k < axes; ++k)
        if (b->steadyAim[k] >= 3 && missing > 0 && missing < b->steadyAim[k])
            Acc::set(in, k, b->lastAim[k]);
    // Measure from the last real row's number. A late packet resets
    // 'missing' even when the newest command is several ticks behind.
    if (n == axes + 2 && b->turnSteps >= 2 && missing > 0 && missing <= NNB_ASYNC_HOLD_TICKS)
    {
        uint32_t const ahead = (uint32_t)tick - (uint32_t)b->moveTick;
        double x = b->moveX, y = b->moveY;
        for (int j = 0; j < b->turnSteps && (uint32_t)j < ahead; ++j)
        {
            double const oldX = x;
            x = oldX * b->turnCos - y * b->turnSin;
            y = oldX * b->turnSin + y * b->turnCos;
        }
        Acc::set(in, axes, NNB_AsyncOwedAdd(0, std::llround(x)));
        Acc::set(in, axes + 1, NNB_AsyncOwedAdd(0, std::llround(y)));
    }
    // A neutral row needs no storage. Once a connection goes quiet these
    // would otherwise evict the nonzero part of that very same gap.
    bool moved = false;
    for (int k = 0; k < n; ++k)
        moved |= Acc::get(in, k) != 0;
    int const i = tick & (NNB_ASYNC_BASE_RING - 1);
    if (!moved)
    {
        if (b->tick[i] == tick)
            b->tick[i] = -1;
        return;
    }
    b->tick[i] = tick;
    for (int k = 0; k < n; k++)
        b->v[i][k] = Acc::get(in, k);
}

// Host: the player's input <late> of tick <tick> came after its stand-in
// went out: what it has more or less than that stand-in goes into <carry>.
// Neutral stand-ins have no entry.
template <typename Row, typename Acc>
static inline void NNB_AsyncCarryLate(nnb_asyncbase_t *b, int32_t tick, int n, Row const &late, Acc)
{
    int const i = tick & (NNB_ASYNC_BASE_RING - 1);
    bool const known = b->tick[i] == tick;
    for (int k = 0; k < n; k++)
        b->owed[k] = NNB_AsyncOwedAdd(b->owed[k], (int64_t)Acc::get(late, k) - (known ? b->v[i][k] : 0));
}

// Fresh mouse and key input always applies in full. Only the host
// distributes late aim differences over future ticks. Both peers
// distribute a burst of delayed movement in the same way.
template <typename Row, typename Acc>
static inline int32_t NNB_AsyncApplyOwed(Row &in, int k, int32_t debt, Acc acc, nnb_movebudget_t walk, bool host)
{
    if (!debt)
        return 0;
    if (k >= Acc::aimAxes)
        return NNB_AsyncOwedAdd(0, walk.apply(in, k, debt, acc));
    int32_t const raw = Acc::get(in, k);
    if (!host)
    {
        Acc::set(in, k, NNB_AsyncOwedAdd(raw, debt));
        return NNB_AsyncOwedAdd(debt, (int64_t)raw - Acc::get(in, k));
    }
    int64_t const magnitude = debt < 0 ? -(int64_t)debt : debt;
    int64_t const speed = raw < 0 ? -(int64_t)raw : raw;
    int64_t const moving = (speed + 2) / 3, idle = (magnitude + 7) / 8;
    int64_t const limit = moving > idle ? moving : idle;
    int64_t const step = magnitude < limit ? magnitude : limit;
    Acc::set(in, k, NNB_AsyncOwedAdd(raw, debt < 0 ? -step : step));
    return NNB_AsyncOwedAdd(debt, (int64_t)raw - Acc::get(in, k));
}

// Host: apply the correction and keep the unpaid input at full width.
// Each game transfers its one-shot buttons separately.
template <typename Row, typename Acc>
static inline void NNB_AsyncTakeCarry(nnb_asyncbase_t *b, int n, Row &in, Acc acc)
{
    for (int k = 0; k < n; k++)
        b->owed[k] = NNB_AsyncApplyOwed(in, k, b->owed[k], acc, b->walk, true);
}

// The player. Its prediction must do as the host does: from the host's tick
// that lacks a turn or a step, run on with its own next input alone, it went
// back by what was lacked, and on again when the host's next tick came with
// it. Preserve all motion already seen on this player's screen while the
// host works through those inputs.
typedef struct
{
    int32_t v[NNB_ASYNC_OWED_N];   // what no row of the player's took yet
    int32_t lastAim[2];             // newest input as sampled, before carry
    uint32_t sampled[2];            // running local turn, modulo 2^32
    uint32_t heldFire, newFire;     // trigger buttons of the actual local controls
    bool haveAim, starting;        // initial lead can span several bounded input batches
    bool recovering;               // ignore lead reports about pre-suspension inputs
    nnb_movebudget_t walk;
} nnb_asyncowed_t;

static inline void NNB_AsyncOwedReset(nnb_asyncowed_t *o)
{
    *o = {};
}

// Several overdue rows can be generated in one poll. A newly pressed
// trigger belongs to the newest row. Applying it retroactively to the
// whole batch can turn one short click into two predicted shots. Preserve
// a tap even if the device reports its release before the final row.
// Triggers held since the previous batch keep firing at their normal rate.
static inline uint32_t NNB_AsyncTriggers(nnb_asyncowed_t &o, int rows, uint32_t buttons)
{
    if (rows > 1)
    {
        o.newFire |= buttons & ~o.heldFire;
        o.heldFire &= buttons;
        return o.heldFire;
    }
    o.heldFire = buttons;
    buttons |= o.newFire;
    o.newFire = 0;
    return buttons;
}

// Player, before the host's input of tick T for this player takes the place
// of its own in its ring: <mine> is its own row of tick T as it predicted
// with it (null when it has not made input T yet), <host> the host's, <next>
// its row of tick T+1 when it has made that input (else null).
template <typename Row, typename Acc>
static inline void NNB_AsyncOwedHostRow(nnb_asyncowed_t *o, int n, Row const *mine, Row const &host, Row *next, Acc acc)
{
    for (int k = 0; k < n; k++)
    {
        if (!mine)
        {
            o->v[k] = NNB_AsyncOwedAdd(o->v[k], -(int64_t)Acc::get(host, k));
            continue;
        }
        int64_t const difference = (int64_t)Acc::get(*mine, k) - Acc::get(host, k);
        if (next && k >= Acc::aimAxes)
        {
            // The older remainder was already projected onto later
            // rows. Only the new difference belongs to this input.
            o->v[k] = NNB_AsyncOwedAdd(o->v[k], o->walk.apply(*next, k, difference, acc));
            continue;
        }
        o->v[k] = NNB_AsyncOwedAdd(o->v[k], difference);
        if (next)
            o->v[k] = NNB_AsyncApplyOwed(*next, k, o->v[k], acc, o->walk, false);
    }
}

// Player, when it puts its own new input <own> in its ring at <row>: when
// <hostHere> (the host's input of that tick came first, and stays), the host
// will carry what it has into a later tick; otherwise the row gets what is
// owed.
template <typename Row, typename Acc>
static inline void NNB_AsyncOwedMade(nnb_asyncowed_t *o, int n, Row *row, bool hostHere, Row const &own, Acc acc)
{
    for (int k = 0; k < Acc::aimAxes; ++k)
    {
        o->lastAim[k] = Acc::get(own, k);
        o->sampled[k] += (uint32_t)o->lastAim[k];
    }
    if (n >= Acc::aimAxes + 2)
        o->walk.observe(Acc::get(own, Acc::aimAxes), Acc::get(own, Acc::aimAxes + 1));
    o->haveAim = true;
    for (int k = 0; k < n; k++)
    {
        if (hostHere)
            o->v[k] = NNB_AsyncOwedAdd(o->v[k], Acc::get(own, k));
        else
            o->v[k] = NNB_AsyncApplyOwed(*row, k, o->v[k], acc, o->walk, false);
    }
}

// A burst of host rows can pass the last input we made. Until another local
// tick is available, the missing part of the turn has nowhere to go in the
// prediction ring. Include it at the camera's endpoint. At the start of the
// interpolation interval also include any older turn paid by its final row:
// only this tick's newly sampled aim should be interpolated across the tick.
struct nnb_asyncaim_t
{
    int32_t pending[2]{}, carried[2]{};

    // World-space movement uses the same endpoint as the local camera.
    // The carried portion is already in this pose. Only add the turn that
    // has no prediction row yet, wrapping in the engine's 16.16 angle.
    int32_t heading(uint32_t predicted) const
    {
        return (predicted + (uint32_t)pending[0]) & ((2048u << 16) - 1);
    }
};

template <typename Read, typename Acc>
static inline nnb_asyncaim_t NNB_AsyncAimAt(nnb_asyncowed_t const &o, int32_t tick, int32_t made,
                                             int32_t received, int ringSize, Read read, Acc)
{
    nnb_asyncaim_t aim{};
    if (!o.haveAim || tick <= 0 || tick < made || (int64_t)received - tick >= ringSize)
        return aim;
    for (int k = 0; k < Acc::aimAxes; ++k)
    {
        int64_t pending = o.v[k];
        // OwedHostRow has already subtracted later host inputs which this
        // prediction hasn't run yet. They must not move this picture.
        for (int32_t t = tick; t < received; ++t)
            pending += Acc::get(read(t), k);
        aim.pending[k] = NNB_AsyncOwedAdd(0, pending);
        int32_t const raw = tick == made ? o.lastAim[k] : 0;
        aim.carried[k] = NNB_AsyncOwedAdd(Acc::get(read(tick - 1), k), -(int64_t)raw);
    }
    return aim;
}

// Keep the camera correction with the pose that consumed the input. A packet
// can replace a row between prediction and drawing (even the first draw).
// Reading the new row there adds a turn the old pose already contains.
struct nnb_poseaim_t
{
    int32_t tick = -1;
    uint32_t sampled[2]{};
    int32_t last[2]{};
    nnb_asyncaim_t aim{};
};

// Call at the end of prediction, clearing the cache whenever prediction
// starts again from the game. An extension of an existing prediction only
// consumes the new rows, even if the host revised an earlier one meanwhile.
template <typename Read, typename Acc>
static inline void NNB_AsyncCaptureAim(nnb_poseaim_t &pose, nnb_asyncowed_t const &o, int32_t tick,
                                      int32_t made, int32_t received, int ringSize, Read read, Acc acc)
{
    if (!o.haveAim || tick <= 0 || tick < made || (int64_t)received - tick >= ringSize)
    {
        pose = {};
        return;
    }

    bool const extend = pose.tick >= 0 && tick >= pose.tick && tick - pose.tick < ringSize;
    if (!extend)
        pose.aim = NNB_AsyncAimAt(o, tick, made, received, ringSize, read, acc);
    for (int k = 0; k < Acc::aimAxes; ++k)
    {
        if (pose.tick != tick)
            pose.last[k] = Acc::get(read(tick - 1), k);
        if (extend)
        {
            int64_t change = (int32_t)(o.sampled[k] - pose.sampled[k]);
            for (int32_t t = pose.tick; t < tick; ++t)
                change -= Acc::get(read(t), k);
            pose.aim.pending[k] = NNB_AsyncOwedAdd(pose.aim.pending[k], change);
            int32_t const raw = tick == made ? o.lastAim[k] : 0;
            pose.aim.carried[k] = NNB_AsyncOwedAdd(pose.last[k], -(int64_t)raw);
        }
        pose.sampled[k] = o.sampled[k];
    }
    pose.tick = tick;
}

// A late join starts at a tick the host has already sent. One trip to
// receive that tick and another to return our first input can cost more
// than a hundred stand-ins while the periodic clock reports settle. Fill
// just the initial gap with neutral rows. Never synthesize a pressed key,
// mouse delta or movement. Also used to restart a suspended input clock.
static inline int NNB_AsyncInitialLead(int rttMs, int ticksPerSecond)
{
    if (rttMs < 0 || ticksPerSecond <= 0 || rttMs >= 500)
        return 0;  // 500 ms is also ENet's initial, unmeasured RTT
    int const travel = (rttMs * ticksPerSecond + 999) / 1000;
    // Even a measured sub-millisecond LAN link has the host's current
    // tick and the client's first sampling interval to account for.
    return travel <= 1 ? NNB_ASYNC_LEAD_HIGH : travel > 10 ? 12 : travel + NNB_ASYNC_LEAD_HIGH;
}

// A snapshot can pass ticks for which this client never sampled an input
// (e.g. while rebuilding its renderer). Hosts normally count one input
// per packet. Account for confirmed ticks in order or, after suspension,
// as a single range. A stand-in's turn can itself be paying off a real
// mouse delta, and echoing it pays that turn twice.
// The same can happen before the first snapshot arrives. In a long join
// or after a suspension the host may already have sent a full catch-up
// window. Waiting for simulation to advance first deadlocks the two
// clocks at that distance, since the tick loop waits for local inputs.
// Only use queued rows while they all fit in the ring. Leave ordinary
// short bursts alone so the input sampler can still split a held turn.
// Return true while re-establishing the input clock. Ignore stale lead
// reports for that period, including the last batch sent to an older host.
template <typename Counter, typename Read, typename Send, typename Acc>
static inline bool NNB_AsyncCatchUp(nnb_asyncowed_t *owed, int channels, Counter &next,
                                    int32_t simulated, int32_t received, int ringSize,
                                    Read read, Send send, Acc acc, int initialLead = 0,
                                    nnb_asyncresume_t link = {})
{
    int32_t start = (int32_t)next;
    int64_t const backlog = (int64_t)received - start;
    bool const recovering = owed->recovering || (owed->haveAim && backlog >= NNB_ASYNC_RESUME_TICKS);
    // Let the game take a verified state first. Advancing the local
    // input counter through a wrapped ring would let it simulate stale
    // rows. Never speculate a range from wall time or an unverified key.
    bool const atLiveTick = (int64_t)received - simulated <= NNB_STREAM_JUMP_TICKS;
    if (recovering && atLiveTick && backlog >= NNB_ASYNC_RESUME_TICKS && link.epoch >= 0 && link.send)
    {
        link.sendRange(start, received);
        // PowerSlave keeps its confirmed and predicted rows separately.
        // Copy just the unplayed tail, bounded by the snapshot distance.
        for (int32_t t = simulated; t < received; ++t)
            (void)read(t);
        // Stand-ins are now final. Do not subtract their movement a
        // second time on the first live input, even after ring wrap.
        // The pose cache measures turns relative to this running total.
        // Resetting it within one ring of an existing pose adds a turn
        // in the opposite direction when that pose is extended.
        auto const horizontal = owed->sampled[0], vertical = owed->sampled[1];
        NNB_AsyncOwedReset(owed);
        owed->sampled[0] = horizontal;
        owed->sampled[1] = vertical;
        owed->haveAim = true;
        if (getenv("NNB_ASYNCLOG"))
            fprintf(stderr, "Async input: resumed from %d to %d (simulated %d)\n", start, received, simulated);
        next = start = received;
    }
    // Rebuild the measured lead even after a shorter snapshot jump.
    // Otherwise an input made from the newest tick is already late by
    // the time it reaches the host, until the next lead report arrives.
    if (atLiveTick && (recovering || (owed->haveAim && backlog >= NNB_STREAM_JUMP_TICKS)))
        owed->starting = true;
    bool const joining = (!owed->haveAim || owed->starting) && start > 0 && received > 0 && initialLead > 0;
    owed->starting = joining;
    int32_t const target = (joining || backlog >= NNB_STREAM_JUMP_TICKS) && backlog <= ringSize ? received : simulated;
    // Older hosts count one input per packet. Bound the work and the
    // reliable queue, but drain more than 16 per tick after a long pause.
    int const batch = recovering && atLiveTick && link.epoch < 0 ? 64 : 16;
    for (int i = 0; i < batch && (int32_t)next < target && (int32_t)next < received; ++i)
    {
        auto &row = read((int32_t)next);
        using Row = typename std::remove_reference<decltype(row)>::type;
        Row input{};
        if (received - (int32_t)next <= ringSize)
            for (int k = Acc::aimAxes; k < channels; ++k)
                Acc::set(input, k, Acc::get(row, k));
        NNB_AsyncOwedMade(owed, channels, &row, true, input, acc);
        send((int32_t)next, input);
        ++next;
    }
    if (joining && (int32_t)next >= received)
    {
        while ((int64_t)next - start < batch && (int64_t)next - received < initialLead &&
               (int64_t)next - simulated < ringSize / 2 && next < INT32_MAX)
        {
            auto &row = read((int32_t)next);
            using Row = typename std::remove_reference<decltype(row)>::type;
            Row neutral{};
            // The game can supply a neutral absolute heading or item
            // sentinel. Predict the same values that went over the wire.
            send((int32_t)next, neutral);
            row = neutral;
            NNB_AsyncOwedMade(owed, channels, &row, false, neutral, acc);
            ++next;
        }
        // A key frame may have arrived after several dozen ordered
        // ticks. Finish the initial lead even if those filled a batch.
        owed->starting = (int64_t)next - received < initialLead && next < INT32_MAX;
    }
    if ((int32_t)next != start && getenv("NNB_ASYNCLOG"))
        fprintf(stderr, "Async input: accounted for ticks %d through %d (simulated %d, received %d)\n",
                (int)start, (int)next - 1, (int)simulated, (int)received);
    owed->recovering = recovering && ((int32_t)next < received || owed->starting);
    return recovering;
}

#endif
