//-------------------------------------------------------------------------
// Demos of Redneck Rampage: recording a match and watching it again, with the
// recorder, the player and the panel every game shares (glue/nnbdemo.h).
//
// demo.cpp is the other kind: the recordings of 1997 (demo1.dmo and on, which
// the game data itself has and the title screen shows) and Rednukem's .edm
// files. They are still played; new ones are no longer made.
//-------------------------------------------------------------------------
#pragma once

#include "mmulti.h"     // g_nnbDemoMode, g_nnbDemoRecord, g_nnbDemoPlay

// In every tick (G_DoMoveThings, game.cpp).
void RR_DemoTickBegin(void);
void RR_DemoTickInputs(void);
void RR_DemoTickEnd(void);
void RR_DemoCut(void);          // something other than the players' inputs changes the world
void RR_DemoNewCount(void);     // the count of ticks starts again
void RR_DemoStop(void);         // the recording ends
void RR_DemoToggle(void);       // recording on or off, from the next tick on

// Plays the demo asked for (g_nnbDemoPlay). Whether one was.
bool RR_PlayDemoFile(void);

static inline bool RR_DemoWatching(void) { return g_nnbDemoMode == NNB_DEMOMODE_PLAY; }
bool RR_DemoQuiet(void);        // ticks are run on the way to another moment: no sound, no words
int  RR_DemoSmooth(void);       // how far the picture is between two ticks, of 65536

// net.cpp: the whole state of the match, and back; the check value of the world.
uint8_t *   Net_DemoState(int32_t *size);
const char *Net_DemoLoad(const uint8_t *data, int32_t size, bool newLevel);
uint32_t    Net_DemoCheck(void);
// The rules of a match with a host hold (g_netServer), or not.
void        Net_DemoHost(bool on);
