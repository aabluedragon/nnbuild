#include "nnbasync.h"
#include "nnbfire.h"
#include "nnbzpledger.h"
#include "nnbtimestamp.h"

#include <cassert>
#include <initializer_list>

static void checkImpacts()
{
    // Two previews drawn in their creation millisecond vanished. Setting
    // the low bit made their first age -1 and retired them immediately.
    for (uint32_t now : {216961664u, 216964082u, 216964083u, UINT32_MAX, 0u, 1u})
    {
        uint32_t const start = NNB_ActiveTimestamp(now);
        assert(start != 0 && now - start == (now == 0 ? 1u : 0u));
        assert(now + 100u - start <= 101u);
    }

    nnb_zpledger_t effects{};
    int32_t first;
    int const pistol = NNB_ZP_SHOT | 2595;
    int const pistolSound = NNB_ZP_SOUND | 3;
    // The pistol's sound at 844 was presented a second time at 856.
    // A rescheduled callback owns the original sample, including when
    // world prediction sees the weapon before player prediction does.
    nnb_firefeedback_t f;
    assert(NNB_FirePressed(f, 843, 1, 1) == 1);
    assert(NNB_FirePreview(f, 1, 1, 1000));
    NNB_FireSoundPlayed(f, 3);
    effects.clear();
    assert(!effects.replay(844, pistolSound, NNB_FireSoundOrigin(f, 3, 844)));
    assert(NNB_FireConfirmSound(f, 1, 3, 844, 1201, true));
    effects.note(844, pistolSound, f.shot);
    assert(!NNB_FirePressed(f, 844, 0, 1));
    ++effects.pass;
    effects.from = 852;
    assert(NNB_FireSoundOrigin(f, 3, 856) == 843);
    assert(NNB_FireSoundOrigin(f, 4, 856) < 0);
    assert(effects.replay(856, pistolSound, NNB_FireSoundOrigin(f, 3, 856)));
    NNB_FireConfirm(f, 1, 1, 856, 1610);
    assert(effects.match(856, pistolSound, first, NNB_FireSoundOrigin(f, 3, 856)));
    assert(first == 844 && NNB_FireSoundOrigin(f, 3, 857) < 0);
    ++effects.pass;
    effects.from = 857;
    assert(!effects.replay(861, pistolSound));

    // At 5 FPS the host replaced the pressed row at 706 before the
    // client's next simulation step. Its weapon predictor had already
    // run the shot at 707. The host actually fired at 714.
    effects.clear();
    effects.from = 705;
    effects.note(707, pistolSound, 706);
    effects.note(707, pistol, 706);
    effects.note(707, NNB_ZP_PUFF);
    assert(!effects.shownAt(714, pistolSound, 706)); // a held gun may fire again
    effects.postpone(706);
    ++effects.pass; // replay old input before extending the weapon state
    assert(!effects.shownAt(714, pistolSound, 713)); // another trigger
    assert(effects.shownAt(714, pistolSound, 706));
    assert(!effects.shownAt(721, pistolSound, 706));
    assert(effects.replay(714, pistol, 706));
    for (int key : {pistolSound, pistol, (int)NNB_ZP_PUFF})
        assert(effects.match(714, key, first) && first == 707);

    // A heavily delayed client received the firing row before it could
    // predict any smoke. Do not jump from 599 past the shot at 613.
    effects.clear();
    effects.trigger = 612;
    assert(effects.pendingImpact(599, 615));
    assert(effects.pendingImpact(613, 621));
    assert(!effects.pendingImpact(614, 622));
    assert(!effects.pendingImpact(599, 628));
    effects.clear();
    assert(!effects.pendingImpact(599, 615));

    // A 990 ms delay expired the local animation. The acknowledged
    // press at 543 still started the sound at 519, not again at 544.
    f = {};
    assert(NNB_FirePressed(f, 519, 1, 1) == 1);
    assert(NNB_FirePreview(f, 1, 1, 1000));
    NNB_FireSoundPlayed(f, 3);
    assert(!NNB_FireAccepted(f, 518));
    assert(!NNB_FireAccepted(f, 544));
    assert(NNB_FireAccepted(f, 543));
    assert(!NNB_FireAccepted(f, 544));
    assert(NNB_FireAge(f, 1, 1990) < 0);
    assert(NNB_FireOrigin(f, 1, 544) == 519);
    assert(NNB_FireConfirmSound(f, 1, 3, 544, 1990, true));
    assert(!NNB_FireConfirmSound(f, 1, 3, 545, 1991, true));
    assert(NNB_FireConfirmSound(f, 1, 3, 544, 1991));
    assert(!NNB_FireConfirmSound(f, 1, 3, 545, 1992));

    // The host had already returned rows through 728 at input 722.
    // Trigger 749 and shot 750 were both outside the old match window.
    f = {};
    assert(NNB_FirePressed(f, 722, 1, 1));
    assert(NNB_FirePreview(f, 1, 1, 1000, 0, 729));
    NNB_FireSoundPlayed(f, 3);
    assert(!NNB_FireAccepted(f, 728));
    assert(NNB_FireOrigin(f, 1, 728) < 0);
    assert(NNB_FireAccepted(f, 749));
    assert(NNB_FireOrigin(f, 1, 750) == 722);
    assert(NNB_FireConfirmSound(f, 1, 3, 750, 1900, true));

    // Host input 759 was already accepted when the next click at 774
    // arrived. The local simulation had not processed shot 760 yet.
    f = {};
    assert(NNB_FirePressed(f, 755, 1, 1));
    assert(NNB_FirePreview(f, 1, 1, 1000));
    NNB_FireSoundPlayed(f, 3);
    assert(NNB_FireAccepted(f, 759));
    assert(!NNB_FirePressed(f, 756, 0, 1));
    assert(NNB_FirePressed(f, 774, 1, 1));
    assert(NNB_FirePreview(f, 1, 1, 1600));
    NNB_FireSoundPlayed(f, 3);
    assert(NNB_FireOrigin(f.at(760), 1, 760) == 755);
    NNB_FireConfirm(f.at(760), 1, 1, 760, 1602);
    assert(NNB_FireConfirmSound(f.at(760), 1, 3, 760, 1603));
    assert(f.shot == 774 && f.confirmed < 0 && f.sound == 3);
    assert(NNB_FireOrigin(f.at(775), 1, 775) == 774);
    assert(NNB_FireAccepted(f, 783));
    assert(NNB_FireOrigin(f.at(784), 1, 784) == 774);
    NNB_FireConfirm(f.at(784), 1, 1, 784, 2200);
    assert(!NNB_FireConfirmSound(f.at(789), 1, 3, 789, 2300));
    assert(NNB_FireConfirmSound(f.at(784), 1, 3, 784, 2301));

    // A real 640 ms interruption plus a slow draw put this replay 896 ms
    // after the click. The view timeout must not erase the shot identity.
    f = {};
    effects.clear();
    assert(NNB_FirePressed(f, 550, 1, 1) == 1);
    assert(NNB_FirePreview(f, 1, 1, 1000));
    NNB_FireSoundPlayed(f, 3);
    effects.note(551, pistolSound, 550);
    effects.note(551, pistol, 550);
    effects.note(551, NNB_ZP_PUFF);
    ++effects.pass;
    effects.from = 563;
    assert(NNB_FireAge(f, 1, 1896) < 0);
    assert(NNB_FireOrigin(f, 1, 565) == 550);
    assert(NNB_FireOrigin(f, 2, 565) < 0 && NNB_FireOrigin(f, 1, 575) < 0);
    assert(effects.replay(565, pistolSound, NNB_FireSoundOrigin(f, 3, 565)));
    assert(effects.replay(565, pistol, NNB_FireOrigin(f, 1, 565)));
    for (int key : {pistolSound, pistol, (int)NNB_ZP_PUFF})
        assert(effects.match(565, key, first) && first == 551);

    for (int delay : {1, 4, 5, 6, 8, 15, 23})
    {
        // A 5 ms click at input 527. The host actually fired at 533.
        // The next prediction started after 528 and used to show a
        // second puff once the shot moved more than three ticks.
        effects.clear();
        effects.from = 527;
        effects.note(528, pistol, 527);
        effects.note(528, NNB_ZP_PUFF);
        ++effects.pass;
        effects.from = 529;
        assert(effects.replay(528 + delay, pistol, 527));
        assert(!effects.replay(528 + delay, pistol, 527)); // a second pellet
        ++effects.run;
        assert(effects.match(528 + delay, pistol, first, 527) && first == 528);
        assert(effects.match(528 + delay, NNB_ZP_PUFF, first) && first == 528);
        assert(!effects.match(528 + delay, NNB_ZP_PUFF, first));
        ++effects.run;
        assert(effects.match(528 + delay, pistol, first) && first < 0);
        assert(effects.match(528 + delay, NNB_ZP_PUFF, first) && first < 0);
    }

    // Games without a trigger identifier still pair the eight-tick
    // confirmation window with the same preview. A different press,
    // even one in the same window, must produce its own effect.
    effects.clear();
    effects.note(823, pistol);
    effects.note(823, NNB_ZP_PUFF);
    effects.from = 827;
    ++effects.pass;
    assert(effects.replay(829, pistol));
    assert(effects.match(829, pistol, first) && first == 823);
    assert(effects.match(829, NNB_ZP_PUFF, first) && first == 823);
    effects.note(837, pistol, 836);
    ++effects.pass;
    assert(!effects.replay(841, pistol, 840));
    assert(!effects.replay(846, pistol));

    // A real snapshot took Duke from 676 to 686 in one picture,
    // bypassing the match callback and leaving two visible sprites.
    effects.clear();
    effects.note(679, pistol, 668);
    effects.note(679, NNB_ZP_PUFF);
    assert(effects.pendingImpact(676, 686));
    assert(!effects.pendingImpact(676, 710));
    assert(!effects.pendingImpact(700, 710));
    assert(effects.match(679, pistol, first, 668));
    assert(effects.match(679, NNB_ZP_PUFF, first));
    assert(!effects.pendingImpact(676, 686));
    int const confirmed = effects.lastShot;
    effects.note(688, pistol, 687);
    effects.note(688, NNB_ZP_PUFF);
    int const skipped = effects.lastShot;
    uint32_t const group = effects.currentShot();
    effects.note(716, pistol, 715);
    effects.note(716, NNB_ZP_PUFF);
    effects.jumped(676, 710);
    assert(!effects.skipped(confirmed, effects.shown[confirmed].group));
    assert(effects.skipped(skipped, group));
    assert(!effects.skipped(effects.lastShot, effects.currentShot()));
    assert(effects.match(716, pistol, first) && first == 716);
    for (int i = 0; i < NNB_ZP_SHOWN; ++i)
        effects.note(800 + i, pistol);
    assert(!effects.skipped(skipped, group));

    // Each pellet retains a separate match even on a retimed burst.
    effects.clear();
    for (int i = 0; i < 7; ++i)
    {
        effects.note(16, pistol, 15);
        effects.note(16, i % 2 ? NNB_ZP_BLOOD : NNB_ZP_PUFF);
    }
    ++effects.pass;
    for (int i = 0; i < 7; ++i)
        assert(effects.replay(26, pistol, 15));
    for (int i = 0; i < 7; ++i)
    {
        assert(effects.match(26, pistol, first, 15) && first == 16);
        assert(effects.match(26, i % 2 ? NNB_ZP_BLOOD : NNB_ZP_PUFF, first) && first == 16);
    }
    assert(!effects.match(26, pistol, first));
    assert(!effects.match(26, NNB_ZP_PUFF, first));
}

static void checkTriggerBatch()
{
    nnb_asyncowed_t owed{};
    unsigned const fire = 4, alt = 64;

    // A six millisecond click was sampled at inputs 800..805 in 0.2 ms.
    // Backdating it to row 800 let the pistol predict shots at 801 and
    // 806. Only the newest row belongs to this new press.
    for (int rows = 6; rows; --rows)
        assert(NNB_AsyncTriggers(owed, rows, fire) == (rows == 1 ? fire : 0));
    assert(!NNB_AsyncTriggers(owed, 1, 0));

    for (int count = 2; count <= 16; ++count)
    {
        // A release between two polls in the same frame keeps the tap.
        for (int n = count; n; --n)
            assert(NNB_AsyncTriggers(owed, n, n == count ? fire : 0) == (n == 1 ? fire : 0));
        assert(!NNB_AsyncTriggers(owed, 1, 0));

        // An automatic weapon that was already firing keeps all its ticks.
        // A new secondary trigger has its own edge.
        assert(NNB_AsyncTriggers(owed, 1, fire) == fire);
        for (int n = count; n; --n)
            assert(NNB_AsyncTriggers(owed, n, fire | alt) == (n == 1 ? fire | alt : fire));
        assert(NNB_AsyncTriggers(owed, 2, alt) == alt);
        assert(!NNB_AsyncTriggers(owed, 1, 0));
    }

    assert(!NNB_AsyncTriggers(owed, 4, fire));
    NNB_AsyncOwedReset(&owed);
    assert(!NNB_AsyncTriggers(owed, 1, 0));
}

int main()
{
    checkImpacts();
    checkTriggerBatch();
    nnb_asyncclock_t clock;
    NNB_AsyncClockReset(&clock);
    int const readyLeads[] = {1, 2, NNB_ASYNC_NOREPORT};
    for (int lead : readyLeads)
    {
        NNB_AsyncClockReport(&clock, lead);
        assert(NNB_AsyncClockUpdate(&clock, false) == 0);
    }

    // Drop a backlog of seven ticks to the target range in a few reports.
    // The report in flight after a clock adjustment describes the old lead.
    NNB_AsyncClockReport(&clock, 7);
    assert(NNB_AsyncClockUpdate(&clock, false) == 3);
    // Both reports made during the slew and the first one after it
    // describe an earlier lead. Never adjust twice for the same delay.
    NNB_AsyncClockReport(&clock, 7);
    assert(NNB_AsyncClockUpdate(&clock, true) == 0);
    NNB_AsyncClockReport(&clock, 6);
    assert(NNB_AsyncClockUpdate(&clock, true) == 0);
    NNB_AsyncClockReport(&clock, 5);
    assert(NNB_AsyncClockUpdate(&clock, false) == 0);
    NNB_AsyncClockReport(&clock, 4);
    assert(NNB_AsyncClockUpdate(&clock, false) == 1);
    NNB_AsyncClockReport(&clock, 4);
    assert(NNB_AsyncClockUpdate(&clock, false) == 0);
    NNB_AsyncClockReport(&clock, -2);
    assert(NNB_AsyncClockUpdate(&clock, false) == -3);
    assert(NNB_AsyncClockUpdate(&clock, false) == 0);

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
