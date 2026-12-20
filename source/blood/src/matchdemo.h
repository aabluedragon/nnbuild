//-------------------------------------------------------------------------
// Demos of Blood: recording a match and watching it again, with the recorder,
// the player and the panel every game shares (glue/nnbdemo.h).
//
// demo.cpp is the other kind: the .DEM files of 1997, which the game data
// itself has some of (they play behind the main menu).
//-------------------------------------------------------------------------
#pragma once

#include "mmulti.h"     // g_nnbDemoMode, g_nnbDemoRecord, g_nnbDemoPlay

// Around every tick (ProcessFrame, blood.cpp).
void BL_DemoTickBegin(void);
void BL_DemoTickEnd(void);
void BL_DemoCut(void);          // something other than the players' inputs changes the world
void BL_DemoNewCount(void);     // the count of ticks starts again
void BL_DemoStop(void);         // the recording ends

// Plays the demo asked for (g_nnbDemoPlay). Whether one was.
bool BL_PlayDemoFile(void);

static inline bool BL_DemoWatching(void) { return g_nnbDemoMode == NNB_DEMOMODE_PLAY; }
bool BL_DemoQuiet(void);        // ticks are run on the way to another moment: no sound, no words
int BL_DemoSmooth(void);        // how far the picture is between two ticks, of 65536

// network.cpp: the whole state of the match, and back; the check value of the world.
uint8_t *netDemoState(int32_t *pnSize);
const char *netDemoLoad(const uint8_t *pData, int32_t nSize, bool bNewLevel);
uint32_t netDemoCheck(void);
