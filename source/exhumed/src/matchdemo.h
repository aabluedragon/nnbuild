//-------------------------------------------------------------------------
// Demos of Powerslave / Exhumed: recording a match and watching it again, with
// the recorder, the player and the panel every game shares (glue/nnbdemo.h).
//-------------------------------------------------------------------------
#ifndef __matchdemo_h__
#define __matchdemo_h__

#include "compat.h"
#include "mmulti.h"     // g_nnbDemoMode, g_nnbDemoRecord, g_nnbDemoPlay

// Around every GameMove() (exhumed.cpp): its inputs are in sPlayerInput.
void ExDemo_TickBegin(void);
void ExDemo_TickEnd(void);
void ExDemo_Cut(void);          // something other than the players' inputs changes the world
void ExDemo_NewCount(void);     // the count of ticks starts again
void ExDemo_Stop(void);         // the recording ends
void ExDemo_LevelLoaded(void);  // a level was loaded, or a running match joined

// Plays the demo asked for (g_nnbDemoPlay). Whether one was.
bool ExDemo_PlayFile(void);

static inline bool ExDemo_Watching(void) { return g_nnbDemoMode == NNB_DEMOMODE_PLAY; }
bool ExDemo_Quiet(void);        // ticks are run on the way to another moment: no sound, no flashes

// nnbnet.cpp: the whole state of the match, and back; the check value of the
// world; who plays. (Between DemoEnter and DemoLeave the game's logic finds the
// match as it was played.)
uint8_t *   ExNet_DemoState(int32_t *size);
const char *ExNet_DemoLoad(const uint8_t *data, int32_t size, bool newLevel);
uint32_t    ExNet_DemoCheck(void);
int32_t     ExNet_DemoTickNumber(void);
int         ExNet_DemoRosterWrite(uint8_t *out, int size);
bool        ExNet_DemoRosterRead(const uint8_t *data, int size);
void        ExNet_DemoEnter(void);      // and the places for lag compensation are noted
void        ExNet_DemoLeave(void);
bool        ExNet_DemoSpectates(int nPlayer);
#endif
