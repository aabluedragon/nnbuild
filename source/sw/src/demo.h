//-------------------------------------------------------------------------
// Demos of Shadow Warrior: recording a match and watching it again, with the
// recorder, the player and the panel every game shares (glue/nnbdemo.h).
//-------------------------------------------------------------------------

#ifndef sw_demo_h_
#define sw_demo_h_

#include "mmulti.h"     // g_nnbDemoMode, g_nnbDemoRecord, g_nnbDemoPlay

// Around every tick (domovethings, player.cpp), and in it once its inputs are there.
void SW_DemoTickBegin(void);
void SW_DemoTickInputs(void);
void SW_DemoTickEnd(void);
void SW_DemoCut(void);          // something other than the players' inputs changes the world
void SW_DemoNewCount(void);     // the count of ticks starts again
void SW_DemoStop(void);         // the recording ends

// Plays the demo asked for (g_nnbDemoPlay). Whether one was.
bool SW_PlayDemoFile(void);

static inline bool SW_DemoWatching(void) { return g_nnbDemoMode == NNB_DEMOMODE_PLAY; }
int SW_DemoQuiet(void);         // ticks are run on the way to another moment: no sound, no words
int SW_DemoSmooth(void);        // how far the picture is between two ticks, of 65536

// latejoin.cpp: the whole state of the match, and back.
uint8_t *SW_DemoState(int32_t *size);
const char *SW_DemoLoad(const uint8_t *bytes, int32_t size, bool newLevel);
void SW_DemoEndLevel(void);       // the demo's level is taken down, if it has one (latejoin.cpp)

#endif
