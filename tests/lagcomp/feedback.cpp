#include "nnbasync.h"
#include "nnbfire.h"

#include <cassert>

int main()
{
    nnb_asyncclock_t clock;
    NNB_AsyncClockReset(&clock);
    int const readyLeads[] = {1, 2, NNB_ASYNC_NOREPORT};
    for (int lead : readyLeads)
    {
        NNB_AsyncClockReport(&clock, lead);
        assert(NNB_AsyncClockUpdate(&clock) == 0);
    }

    // Drop a backlog of seven ticks to the target range in a few reports.
    // The report in flight after a clock adjustment describes the old lead.
    NNB_AsyncClockReport(&clock, 7);
    assert(NNB_AsyncClockUpdate(&clock) == 3);
    NNB_AsyncClockReport(&clock, 7);
    assert(NNB_AsyncClockUpdate(&clock) == 0);
    NNB_AsyncClockReport(&clock, 4);
    assert(NNB_AsyncClockUpdate(&clock) == 1);
    NNB_AsyncClockReport(&clock, 4);
    assert(NNB_AsyncClockUpdate(&clock) == 0);
    NNB_AsyncClockReport(&clock, -2);
    assert(NNB_AsyncClockUpdate(&clock) == -3);

    nnb_firefeedback_t feedback;
    assert(NNB_FirePressed(feedback, 11, 1, 3) == 1);
    assert(NNB_FirePressed(feedback, 12, 1, 3) == 0);
    assert(NNB_FirePreview(feedback, 3, 5, 100, 2));
    NNB_FireSoundPlayed(feedback, 42);
    assert(NNB_FireAge(feedback, 3, 117) == 17);
    assert(NNB_FireAge(feedback, 4, 117) == -1);
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 11, 121));
    assert(!NNB_FireConfirmSound(feedback, 4, 42, 12, 121));
    assert(NNB_FireConfirmSound(feedback, 3, 42, 13, 135, true));
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 15, 151, true));
    assert(!NNB_FirePreview(feedback, 3, 5, 220));
    NNB_FireConfirm(feedback, 3, 5, 13, 240);
    assert(NNB_FireConfirmSound(feedback, 3, 42, 13, 240));
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 13, 241));
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 14, 242));

    assert(NNB_FirePressed(feedback, 14, 0, 3) == 0);
    assert(NNB_FirePressed(feedback, 15, 1, 3) == 1);
    assert(NNB_FirePreview(feedback, 3, 5, 250));
    NNB_FireSoundPlayed(feedback, 42);
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 15 + NNB_FIRE_MATCH_TICKS + 1, 560));
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 16, 250 + NNB_FIRE_MATCH_MS));

    // A respawn or weapon switch can reuse the same sound.
    assert(NNB_FirePressed(feedback, 16, 1, -1) == 0);
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 16, 260));
    assert(NNB_FirePressed(feedback, 17, 0, 3) == 0);
    assert(NNB_FirePressed(feedback, 18, 1, 3) == 1);
    assert(NNB_FirePreview(feedback, 3, 5, 280));
    NNB_FireSoundPlayed(feedback, 42);
    assert(NNB_FirePressed(feedback, 19, 1, 4) == 0);
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 19, 290));

    // Level transitions and late joins start a new input count.
    assert(NNB_FirePressed(feedback, 0, 1, 3) == 1);
    assert(feedback.shot == -1);
    assert(!NNB_FireConfirmSound(feedback, 3, 42, 0, 570));
}
