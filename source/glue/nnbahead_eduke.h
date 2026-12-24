// NNBuild: the match run ahead (glue/nnbahead.h, which says how it works), the
// part Duke Nukem 3D, Ion Fury and Redneck Rampage share: their code comes
// from the same EDuke32, with the same players, inputs, sprites and messages.
//
// Included once, by the game's own file (Duke Nukem 3D and Ion Fury:
// nnbuild/src/net_ahead.cpp; Redneck Rampage: rr/src/net_ahead.cpp), after its
// headers and after it has these:
//
//   bool G_AheadTick(void)              one of the game's own ticks, as a run
//                                       has it (game.cpp)
//   bool Net_AheadSave(void)            the match's state kept, and taken back
//   bool Net_AheadRestore(void)         in place (the game's net code)
//   void Ahead_Analyze(void)            the game's sprite pass for the picture
//   void Ahead_PlaySound(int num, int i, int32_t x, int32_t y, int32_t z, int sect)
//   vec3_t Ahead_ViewPos(void)          where this player's view is
//   bool Ahead_NotNow(void)             the game's own reasons for no run now
//   bool Ahead_IsBomb(int i)            a thrown thing that flies as a
//                                       projectile does
//   NNB_AHEAD_KEYS                      the input bits that do something to
//                                       the world (bits), and
//   NNB_AHEAD_EXTKEYS                   those of extbits (0: none)
//
// It has the rest: the callbacks, Net_AheadQuoteOver (the message the HUD
// shows), Net_AheadFrame (once a frame, before the picture) and
// Net_AheadAfterPicture (right after it).
#pragma once
#ifndef nnbahead_eduke_h_
#define nnbahead_eduke_h_

#include "nnbahead.h"

static bool Ahead_Save(void) { return Net_AheadSave(); }
static bool Ahead_Restore(void) { return Net_AheadRestore(); }
static int32_t Ahead_Tick(void) { return movefifoplc; }
static int32_t Ahead_InputEnd(void) { return g_player[myconnectindex].movefifoend; }
static bool Ahead_RunTick(bool) { return G_AheadTick(); }

static int Ahead_Me(void)
{
    auto const p = g_player[myconnectindex].ps;
    return p && (unsigned)p->i < MAXSPRITES ? p->i : -1;
}

// A key that does something to the world, in this player's inputs not
// played yet; or something it may take or hurt near where its view is.
static int Ahead_Triggered(int32_t from, int32_t to)
{
    bool active = false;
    for (int32_t t = from; t < to; t++)
    {
        auto const &in = inputfifo[t & (MOVEFIFOSIZ - 1)][myconnectindex];
        if ((in.bits & (NNB_AHEAD_KEYS)) || (in.extbits & (NNB_AHEAD_EXTKEYS)))
            return NNB_AHEAD_WHY_KEYS;
        // Auto-run and mouse aiming stay set even when standing still.
        // With no movement or action, the two runs would play the same
        // interaction. Existing effects are still advanced by NNB_AheadFrame.
        if (in.fvel || in.svel || in.q16avel || in.q16horz || (in.bits & ~(BIT(SK_RUN) | BIT(SK_AIMMODE))))
            active = true;
    }
    int const me = Ahead_Me();
    if (me < 0)
        return 0;
    if (g_player[myconnectindex].ps->newowner >= 0)   // (looking through a camera: a step leaves it)
        return NNB_AHEAD_WHY_KEYS;
    if (!active)
        return 0;
    vec3_t const at = Ahead_ViewPos();
    for (int stat : { STAT_ACTOR, STAT_ZOMBIEACTOR })
        for (int i = headspritestat[stat]; i >= 0; i = nextspritestat[i])
            if (i != me && sprite[i].picnum != APLAYER && klabs(sprite[i].x - at.x) < 1280 && klabs(sprite[i].y - at.y) < 1280)
                return NNB_AHEAD_WHY_NEAR;
    return 0;
}

// Another player stood still in the run: only its death is shown from it.
static bool Ahead_MayShow(int i)
{
    return sprite[i].picnum != APLAYER || sprite[i].extra <= 0;
}

static bool Ahead_IsProjectile(int i)
{
    return sprite[i].statnum == STAT_PROJECTILE || Ahead_IsBomb(i);
}

static uint64_t Ahead_SpriteHash(int i, uint64_t h)
{
    return NNB_AheadHashBytes(&actor[i], sizeof(actor[i]), h);
}

// The game's message is its player's state (fta, ftq): the match gives its
// own too. Until it does, the display shows this one (Net_AheadQuoteOver).
static void Ahead_ShowQuote(int q)
{
    NNB_AheadKeepQuote(q, Ahead_InputEnd(), g_player[myconnectindex].ps->fta);
}

void Net_AheadQuoteOver(int32_t *fta, int32_t *ftq)
{
    int num, left;
    if (NNB_AheadQuoteOver(*ftq, *fta, Ahead_InputEnd(), 100, &num, &left))
        *fta = left, *ftq = num;
}

// Ion Fury shows its messages in a list its script keeps (it takes a new one
// from ftq when a picture starts): the run's message goes into the list once,
// as soon as it is given, and the match's own, when it comes, does not go in
// again.
static int s_listQuoteTaken = -1;
static int32_t s_listQuoteTakenAt;

// The run's message not yet put in the list (noted as put in), or -1.
int Net_AheadQuoteForList(void)
{
    auto const &a = NNB_Ahead();
    if (a.quoteNum < 0 || (a.quoteNum == s_listQuoteTaken && a.quoteTick == s_listQuoteTakenAt))
        return -1;
    s_listQuoteTaken = a.quoteNum, s_listQuoteTakenAt = a.quoteTick;
    return a.quoteNum;
}

// The match gives this player message <q> in its tick (P_DoQuote): whether a
// run gave it first (NNB_AheadQuotedBefore, which also notes the match's own,
// so that a run behind the match does not give it again).
static struct { int num; bool early; } s_matchQuote = { -1, false };
void Net_AheadMatchQuote(int q)
{
    s_matchQuote.num = q;
    s_matchQuote.early = NNB_AheadQuotedBefore(q, movefifoplc - 1);
}

// The player's message <num> from the match is the last one it gave, and a
// run gave that first.
bool Net_AheadMatchQuoteEarly(int num)
{
    return s_matchQuote.num == num && s_matchQuote.early;
}

// The player whose body sprite <i> is (its number is in the sprite's yvel).
static int Ahead_PlayerOf(int i)
{
    if ((unsigned)i >= MAXSPRITES || sprite[i].picnum != APLAYER || (unsigned)sprite[i].yvel >= MAXPLAYERS)
        return -1;
    int const p = sprite[i].yvel;
    return g_player[p].ps && g_player[p].ps->i == i ? p : -1;
}

// The camera this player looks through (a viewscreen's, its newowner) at the
// end of the run (0) and of the run without its inputs (1); -2: none recorded
// (a run that did not get to its end).
static int s_aheadCamera[2] = { -2, -2 };
static void Ahead_Record(int stage, bool without)
{
    auto const ps = g_player[myconnectindex].ps;
    s_aheadCamera[without] = stage == 1 && ps ? ps->newowner : -2;
}

// The camera the view of this player is drawn from: the run's when its inputs
// the match has not run yet switch it (a use at a viewscreen, the next camera,
// a step away from it), else <match>. A switch of cameras was seen the round
// trip later.
int Net_AheadCamera(int match)
{
    auto const &a = NNB_Ahead();
    int const c = s_aheadCamera[0], w = s_aheadCamera[1];
    if (!a.shown || g_nnbAhead || c == -2 || w == -2 || c == w)
        return match;
    return c == -1 || ((unsigned)c < MAXSPRITES && sprite[c].statnum != MAXSTATUS) ? c : match;
}

// The others' inputs come with the host's ticks: the sum of their counts.
static uint32_t Ahead_InputsSeen(void)
{
    uint32_t n = 0;
    for (int p = 0; p < MAXPLAYERS; p++)
        if (p != myconnectindex)
            n += (uint32_t)g_player[p].movefifoend;
    return n;
}

static nnb_aheadgame_t const g_edukeAhead = {
    Ahead_Save, Ahead_Restore, Ahead_Tick, Ahead_InputEnd, Ahead_RunTick, Ahead_Me, Ahead_Triggered, Ahead_Analyze, Ahead_PlaySound,
    Ahead_ShowQuote, nullptr, Ahead_MayShow, Ahead_IsProjectile, Ahead_SpriteHash, Ahead_Record, Ahead_PlayerOf, Ahead_InputsSeen, nullptr,
    REALGAMETICSPERSEC, nullptr, nullptr,
};

// Right after a picture (the main loop): the second part of a run.
void Net_AheadAfterPicture(void) { NNB_AheadAfterPicture(g_edukeAhead); }
double Net_AheadTotalMs(void) { return NNB_AheadTotalMs(); }   // testing aid (NNB_FRAMELOG)

void Net_AheadFrame(void)
{
    bool const notNow = numplayers < 2 || ud.multimode < 2 || myconnectindex == connecthead || Ahead_NotNow();
    if (NNB_Ahead().log >= 2)   // testing aid: why it runs or not, once a second
    {
        static uint32_t last;
        if (timerGetTicks() - last >= 1000)
        {
            last = timerGetTicks();
            fprintf(stderr, "ahead: numplayers %d me %d host %d pause %d quiet %d not now %d fields %d match %d tick %d end %d\n", numplayers,
                    myconnectindex, connecthead, ud.pause_on, (int)Net_ResyncQuiet(), (int)notNow, NNB_ZpShown(), g_nnbZpMatch, movefifoplc,
                    g_player[myconnectindex].movefifoend);
        }
    }
    if (notNow)
    {
        NNB_AheadReset();
        return;
    }
    if (ud.pause_on || Net_ResyncQuiet())
    {
        NNB_AheadHold();
        return;
    }
    NNB_AheadFrame(g_edukeAhead);
}

#endif
