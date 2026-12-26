// How fast an actor of the game's script (CON) goes up or down when it moves
// by one of the script's moves with getv: for things the zero-ping code shows
// at once (glue/nnbzeroping.h) that the match makes as script actors, so that
// they move as the match's would. Duke Nukem 3D (and the games of its
// program) and Redneck Rampage alike: the puff of smoke a bullet leaves on a
// wall (SMALLSMOKE, "move SMOKEVEL 8 -16" with "geth getv" in both scripts)
// rises.
//
// Both programs' VM_Move bring zvel halfway to 16 times the second
// operand. X_AlterAng then closes another fifth of the gap. A_MoveSprite
// applies the full zvel to STAT_MISC and half to ordinary actors.
//
// Include after the game's own headers (label, labeltype, labelcode,
// apScript, g_labelCnt, LABEL_MOVE, REALGAMETICSPERSEC).
#pragma once
#ifndef nnbconmove_h_
#define nnbconmove_h_

#include <stdint.h>

static inline int32_t NNB_ConMoveZTarget(const char *name)
{
    if (!label || !labeltype || !labelcode || !apScript)
        return 0;
    for (int i = 0; i < g_labelCnt; i++)
        if ((labeltype[i] & LABEL_MOVE) && !Bstrcasecmp(&label[i << 6], name))
            return (int16_t)apScript[labelcode[i] + 1] * 16;
    return 0;
}

static inline int32_t NNB_ConMoveZPerSecond(const char *name)
{
    return NNB_ConMoveZTarget(name) / 2 * REALGAMETICSPERSEC;
}

#endif
