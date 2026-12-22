#pragma once

#ifndef timer_h_
#define timer_h_

#include "compat.h"

// for compatibility
#define timerUninit()

enum buildtimertype
{
    TIMER_AUTO = 0,
    TIMER_QPC,
    TIMER_SDL,
    TIMER_RDTSC,
    NUMTIMERS,
};

uint64_t timerGetPerformanceCounter(void);
uint64_t timerGetPerformanceFrequency(void);

int  timerInit(int const tickspersecond);
void timerUpdateClock(void);

int      timerGetClockRate(void);
double   timerGetFractionalTicks(void);
uint32_t timerGetTicks(void);
uint32_t timer120(void);
uint64_t timerGetNanoTicks(void);
uint64_t timerGetNanoTickRate(void);

void (*timerSetCallback(void (*callback)(void)))(void);

// NNBuild: moves the clock back by <units> (negative: forward), not at once
// but a little at each timerUpdateClock: back at most an eighth of the time
// that passed, forward at most a quarter. A network player's input clock is
// the clock its own view is predicted and drawn by, so moving it at once
// made the view jump (by a quarter of a tick, or by whole ticks, a few
// times a minute on a line whose delay varies). A move larger than
// TIMER_SLEW_ATONCE units, as after a stall, is made at once.
enum { TIMER_SLEW_ATONCE = 16 };
void timerSlewClock(int32_t units);
void timerSlewClockStop(void);      // what is still to move is dropped
int  timerClockSlewing(void);       // part of a move is still to be made

#endif /* timer_h_ */
