// Runtime side of async input recovery. All games send the range on their
// usual reliable input channel and keep their own input codecs.
#pragma once

#include "nnbasync.h"
#include "nnbloadui.h"
#include "timer.h"

template <typename Counter, typename Read, typename Send, typename Acc>
static inline void NNB_AsyncPlayerCatchUp(nnb_asyncowed_t *owed, int channels, Counter &next,
                                         int32_t simulated, int32_t received, int ringSize,
                                         Read read, Send send, Acc acc, int lead,
                                         nnb_asyncclock_t &clock, nnb_asyncresume_t link)
{
    bool const recovering = NNB_AsyncCatchUp(owed, channels, next, simulated, received, ringSize,
                                             read, send, acc, lead, link);
    if (recovering)
    {
        // A report about a backlog can say we are 127 ticks late even
        // after we have caught up. Do not fast-forward a live player.
        timerSlewClockStop();
        NNB_AsyncClockReset(&clock);
        clock.hold = true;
    }
    NNB_CatchUpProgress(simulated, (int32_t)next, received);
}
