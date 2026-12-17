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

    // At 200 ms the game can still be waiting for this input. Keep the
    // opening pose visible until the game starts the same swing.
    nnb_firefeedback_t view;
    assert(NNB_FirePressed(view, 100, 1, 13) == 1);
    assert(NNB_FirePreview(view, 13, 13, 1000));
    assert(NNB_FireViewFrame(view, 13, 90, 1001, NNB_FIRE_VIEW_READY, 0) == 0);
    assert(NNB_FireViewFrame(view, 13, 98, 1199, NNB_FIRE_VIEW_READY, 0) == 0);
    // An earlier swing restored by a snapshot is outside this press.
    assert(NNB_FireViewFrame(view, 13, 98, 1200, 2, 0) == 0);
    NNB_FireConfirm(view, 13, 13, 100, 1220);
    assert(NNB_FireViewFrame(view, 13, 100, 1221, 0, 0) == -1);
    assert(NNB_FireViewFrame(view, 13, 99, 1230, NNB_FIRE_VIEW_READY, 0) == -1);

    // A sequence preview can advance through several poses. Never rewind
    // it to the first game frame when the game catches up.
    assert(NNB_FirePressed(view, 101, 0, 13) == 0);
    assert(NNB_FirePressed(view, 102, 1, 13) == 1);
    assert(NNB_FirePreview(view, 13, 5, 1300, 6));
    assert(NNB_FireViewFrame(view, 13, 99, 1301, NNB_FIRE_VIEW_READY, 0) == 0);
    assert(NNB_FireViewFrame(view, 13, 101, 1370, NNB_FIRE_VIEW_READY, 6) == 6);
    assert(NNB_FireViewFrame(view, 13, 102, 1371, 2, 6) == 6);
    assert(NNB_FireViewFrame(view, 13, 103, 1375, 5, 6) == 6);
    assert(NNB_FireViewFrame(view, 13, 104, 1380, 6, 6) == -1);
    assert(NNB_FireViewFrame(view, 13, 105, 1390, 1, 6) == -1);

    // The local clock can advance while the same attack is visible on the
    // game clock. A same-frame confirmation must not stop that progress.
    view = {};
    assert(NNB_FirePressed(view, 100, 1, 3) == 1);
    assert(NNB_FirePreview(view, 3, 5, 1500));
    assert(NNB_FireViewFrame(view, 3, 97, 1500, NNB_FIRE_VIEW_READY, 0) == 0);
    NNB_FireConfirm(view, 3, 5, 100, 1560);
    assert(NNB_FireViewFrame(view, 3, 100, 1560, 0, 2) == 2);
    assert(NNB_FireViewFrame(view, 3, 101, 1590, 1, 3) == 3);
    assert(NNB_FireViewFrame(view, 3, 100, 1620, 0, 4) == 4);
    assert(NNB_FireViewFrame(view, 3, 103, 1630, 4, 4) == -1);

    // A weapon put away during the input window ends its preview.
    view = {};
    assert(NNB_FirePressed(view, 32, 1, 3) == 1);
    assert(NNB_FirePreview(view, 3, 3, 2000));
    assert(NNB_FireViewFrame(view, 3, 30, 2001, NNB_FIRE_VIEW_READY, 1) == 1);
    assert(NNB_FireViewFrame(view, 3, 31, 2010, NNB_FIRE_VIEW_BLOCKED, 1) == -1);
    assert(NNB_FireViewFrame(view, 3, 32, 2020, NNB_FIRE_VIEW_READY, 1) == -1);

    // A rejected or lost press eventually returns to the game's idle pose.
    view = {};
    assert(NNB_FirePressed(view, 40, 1, 3) == 1);
    assert(NNB_FirePreview(view, 3, 3, 2000));
    assert(NNB_FireViewFrame(view, 3, 41, 2070, NNB_FIRE_VIEW_READY, 1) == 1);
    assert(NNB_FireViewFrame(view, 3, 40 + NNB_FIRE_MATCH_TICKS + 1, 2150, NNB_FIRE_VIEW_READY, 1) == -1);
}
