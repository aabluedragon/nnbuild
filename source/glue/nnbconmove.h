// How fast an actor of the game's script (CON) goes up or down when it moves
// by one of the script's moves with getv: for things the zero-ping code shows
// at once (glue/nnbzeroping.h) that the match makes as script actors, so that
// they move as the match's would. Duke Nukem 3D (and the games of its
// program) and Redneck Rampage alike: the puff of smoke a bullet leaves on a
// wall (SMALLSMOKE, "move SMOKEVEL 8 -16" with "geth getv" in both scripts)
// rises.
//
// Both programs' VM_Move bring the actor's z speed half the way to 16 times
// the move's second value every tick, and their A_MoveSprite move it by half
// that speed a tick: at full speed 8 times the move's value a tick.
//
// Include after the game's own headers (label, labeltype, labelcode,
// apScript, g_labelCnt, LABEL_MOVE, REALGAMETICSPERSEC).
#pragma once
#ifndef nnbconmove_h_
#define nnbconmove_h_

#include <stdint.h>

// The z speed, in z units a second (less than 0: up), of an actor that moves
// by the script's move <name>; 0 if the script has no such move.
static inline int32_t NNB_ConMoveZPerSecond(const char *name)
{
    if (!label || !labeltype || !labelcode || !apScript)
        return 0;
    for (int i = 0; i < g_labelCnt; i++)
        if ((labeltype[i] & LABEL_MOVE) && !Bstrcasecmp(&label[i << 6], name))
            return (int32_t)apScript[labelcode[i] + 1] * 8 * REALGAMETICSPERSEC;
    return 0;
}

#endif
