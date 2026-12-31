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
//   bool Ahead_CanReach(int, vec3_t)   game-specific contact test inside the broad search
//   bool Ahead_NotNow(void)             the game's own reasons for no run now
//   bool Ahead_IsBomb(int i)            a thrown thing that flies as a
//                                       projectile does
//   int Ahead_GuidedAge(int i)          scripted guidance steps, zero otherwise
//   Ahead_OwnerOf                       optional owner override for scripted effects
//   NNB_AHEAD_EXTKEYS                   game-specific extended action bits
//
// It has the rest: the callbacks, Net_AheadQuoteOver (the message the HUD
// shows), Net_AheadFrame (once a frame, before the picture) and
// Net_AheadAfterPicture (right after it).
#pragma once
#ifndef nnbahead_eduke_h_
#define nnbahead_eduke_h_

#include "nnbahead.h"
#include "nnbmovingwalls.h"
#include "viewtrace.h"

static bool Ahead_Restore(void) { return Net_AheadRestore(); }
static int32_t Ahead_Tick(void) { return movefifoplc; }
static int32_t Ahead_InputEnd(void) { return g_player[myconnectindex].movefifoend; }
static bool Ahead_RunTick(bool) { return G_AheadTick(); }

static int Ahead_Me(void)
{
    auto const p = g_player[myconnectindex].ps;
    return p && (unsigned)p->i < MAXSPRITES ? p->i : -1;
}

static int Ahead_Intent(int32_t from, int32_t to)
{
    if (g_player[myconnectindex].ps->newowner >= 0)  // moving can exit a camera
        return NNB_AHEAD_WHY_KEYS;
    constexpr uint32_t actions = BIT(SK_FIRE) | BIT(SK_QUICK_KICK) | BIT(SK_INVENTORY) | BIT(SK_MEDKIT)
                               | BIT(SK_HOLODUKE) | BIT(SK_JETPACK) | BIT(SK_STEROIDS) | BIT(SK_NIGHTVISION);
    bool moving = false, usingKey = false;
    for (int32_t t = from; t < to; t++)
    {
        auto const &in = inputfifo[t & (MOVEFIFOSIZ - 1)][myconnectindex];
        if ((in.bits & actions) || (in.extbits & (NNB_AHEAD_EXTKEYS)))
            return NNB_AHEAD_WHY_KEYS;
        // CheckSectors latches Open until the key is released. Cashman and
        // viewscreens are exceptions where a held key has a continuous effect.
        if (in.bits & BIT(SK_OPEN))
        {
            if (ud.cashman)
                return NNB_AHEAD_WHY_KEYS;
            if (t <= 0 || !(inputfifo[(t - 1) & (MOVEFIFOSIZ - 1)][myconnectindex].bits & BIT(SK_OPEN)))
                usingKey = true;
        }
        if (in.fvel || in.svel || (in.bits & (BIT(SK_JUMP) | BIT(SK_CROUCH))))
            moving = true;
    }
    if (usingKey)
        return NNB_AHEAD_WHY_USE;
    return moving ? NNB_AHEAD_WHY_MOVE : 0;
}

static bool Ahead_Nearby()
{
    int const me = Ahead_Me();
    vec3_t const at = Ahead_ViewPos();
    for (int stat : { STAT_ACTOR, STAT_ZOMBIEACTOR })
        for (int i = headspritestat[stat]; i >= 0; i = nextspritestat[i])
            if (i != me && sprite[i].picnum != APLAYER && klabs(sprite[i].x - at.x) < 1280
                && klabs(sprite[i].y - at.y) < 1280 && Ahead_CanReach(i, at))
                return true;
    return false;
}

// Another player stood still in the run: only its death is shown from it.
static bool Ahead_MayShow(int i)
{
    // A missile following us turns differently in the run without our
    // input. It still belongs to the other player. Taking it over here
    // skips part of its flight, then fights its scripted turns.
    if (sprite[i].statnum == STAT_PROJECTILE && sprite[i].owner != Ahead_Me() && Ahead_GuidedAge(i) > 0)
        return false;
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

void Net_AheadQuoteOver(int32_t *fta, int32_t *ftq)
{
    int num, left;
    if (NNB_AheadQuoteOver(*ftq, *fta, Net_AheadMatchQuoteEarly(*ftq), Ahead_InputEnd(), 100, &num, &left))
        *fta = left, *ftq = num;
    if (*fta > 1 && viewtrace_file())
        fprintf(viewtrace_file(), "Q %d %d %d\n", (int)*ftq, (int)*fta, Ahead_InputEnd());
}

// The player whose body sprite <i> is (its number is in the sprite's yvel).
static int Ahead_PlayerOf(int i)
{
    if ((unsigned)i >= MAXSPRITES || sprite[i].picnum != APLAYER || (unsigned)sprite[i].yvel >= MAXPLAYERS)
        return -1;
    int const p = sprite[i].yvel;
    return g_player[p].ps && g_player[p].ps->i == i ? p : -1;
}

// Player-only prediction tests every pending step against the last known
// walls. At a moving door this can put the player on alternate sides
// of the door each time a new angle arrives. Use the same two simulation
// ticks for both the door and the player it can push. Keep aim independent.
struct AheadDoorPose
{
    vec3_t pos;
    int16_t sect;
    bool nearDoor, valid;
};
static AheadDoorPose s_doorPose[2];
static bool s_startedAtDoor;
static int32_t s_doorUntil = -1;

static bool Ahead_MovingDoor(vec3_t const &at, bool record)
{
    bool doorInReach = false;
    for (int i = headspritestat[STAT_EFFECTOR]; i >= 0; i = nextspritestat[i])
    {
        if ((sprite[i].lotag != SE_11_SWINGING_DOOR && sprite[i].lotag != SE_15_SLIDING_DOOR) || !actor[i].t_data[4])
            continue;
        int const sn = sprite[i].sectnum;
        if ((unsigned)sn >= (unsigned)numsectors)
            continue;
        auto const &s = sector[sn];
        if ((int64_t)at.z < (int64_t)s.ceilingz - (64 << 8) || (int64_t)at.z > (int64_t)s.floorz + (64 << 8))
            continue;
        for (int w = s.wallptr, end = w + s.wallnum; w < end; ++w)
            if (clipinsidebox(at.xy, w, 640))
            {
                if (!record)
                    return true;
                NNB_AheadTouchGeometry(NNB_Ahead(), sn);
                doorInReach = true;
                break;
            }
    }
    return doorInReach;
}

static bool Ahead_DoorView()
{
    return (NNB_ZpShown() & NNB_ZPF_ENVIRONMENT) &&
           ((NNB_Ahead().shown && s_doorPose[1].nearDoor) || Ahead_MovingDoor(g_player[myconnectindex].ps->pos, false));
}

static bool Ahead_Save()
{
    if (!Net_AheadSave())
        return false;
    // On the way out, the player-only prediction may already be well
    // clear of the door on the *wrong* side of it. Keep the world pose
    // until the confirmed player has finished passing through as well.
    // At high latency a fast door can finish its entire swing before
    // the match has even started opening it. Neither endpoint will show
    // a moving door then, but the door between them still pushed us.
    if (!NNB_Ahead().shown)
        s_doorUntil = -1;
    s_startedAtDoor = (NNB_ZpShown() & NNB_ZPF_ENVIRONMENT)
                      && (Ahead_Tick() < s_doorUntil || Ahead_MovingDoor(g_player[myconnectindex].ps->pos, false));
    return true;
}

bool Net_AheadDoorPosition(vec3_t &pos, int16_t &sect)
{
    // On the first normal frame the movement predictor can finally see
    // the open doorway. Discard its last correction from the closed
    // position as well. That position was never shown to the player.
    static bool wasAtDoor = false;
    bool const leaving = wasAtDoor;
    wasAtDoor = false;
    auto const &a = NNB_Ahead();
    auto const &v = s_doorPose[0], &w = s_doorPose[1];
    if (!a.drawing || !v.valid || !w.valid || !(v.nearDoor || w.nearDoor))
        return leaving;
    int32_t const x = NNB_AheadBlend(v.pos.x, w.pos.x, a.smooth);
    int32_t const y = NNB_AheadBlend(v.pos.y, w.pos.y, a.smooth);
    int16_t room = w.sect;
    updatesectorz(x, y, pos.z, &room);
    if (room < 0)
        return leaving;
    pos.x = x;
    pos.y = y;
    sect = room;
    wasAtDoor = true;
    return true;
}

// In a split run a picture can be drawn between these callbacks. Keep
// the last complete camera choice until both passes have finished.
static int s_aheadCamera = -2;   // -2 uses the match, -1 exits the viewscreen
static void Ahead_Record(int stage, bool without)
{
    auto const ps = g_player[myconnectindex].ps;
    if (!without)
    {
        auto &v = s_doorPose[stage];
        v = {};
        if (ps && ps->newowner < 0 && !ps->dead_flag && !ps->transporter_hold &&
            (NNB_ZpShown() & NNB_ZPF_ENVIRONMENT))
        {
            bool const moving = Ahead_MovingDoor(ps->pos, true);
            if (moving)
                s_doorUntil = NNB_Ahead().runTick + stage;
            v = { ps->pos, ps->cursectnum, moving || s_startedAtDoor, true };
        }
    }
    if (stage != 1)
        return;
    static int comparison = -2;
    int const camera = ps ? ps->newowner : -2;
    if (without)
        comparison = camera;
    else
        s_aheadCamera = NNB_Ahead().haveWithout && comparison != -2 && camera != comparison ? camera : -2;
}

// The camera the view of this player is drawn from: the run's when its inputs
// the match has not run yet switch it (a use at a viewscreen, the next camera,
// a step away from it), else <match>. A switch of cameras was seen the round
// trip later.
int Net_AheadCamera(int match)
{
    auto const &a = NNB_Ahead();
    int const c = s_aheadCamera;
    if (!a.shown || g_nnbAhead || c == -2)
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
    Ahead_Save, Ahead_Restore, Ahead_Tick, Ahead_InputEnd, Ahead_RunTick, Ahead_Me, Ahead_Intent, Ahead_Nearby, Ahead_Analyze, Ahead_PlaySound,
    Ahead_ShowQuote, Ahead_OwnerOf, Ahead_MayShow, Ahead_IsProjectile, Ahead_SpriteHash, Ahead_Record, Ahead_PlayerOf, Ahead_InputsSeen, nullptr,
    REALGAMETICSPERSEC, nullptr, nullptr, Ahead_DoorView,
    [](int32_t tick, int32_t end) {
        return NNB_StreamCatchingUp(tick, g_player[connecthead].movefifoend, end, g_lag.jitter);
    },
    NNB_TrainShotFrame, Ahead_GuidedAge,
};

// Right after a picture (the main loop): the second part of a run.
void Net_AheadAfterPicture(void) { NNB_AheadAfterPicture(g_edukeAhead); }
double Net_AheadTotalMs(void) { return NNB_AheadTotalMs(); }   // testing aid (NNB_FRAMELOG)

void Net_AheadFrame(bool beforeDraw)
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
    NNB_AheadFrame(g_edukeAhead, beforeDraw ? NNBAheadPhase::BeforeDraw : NNBAheadPhase::Input);
}

#endif
