#define NET_PREDICT_CPP_

#include <vector>
#include "duke3d.h"
#include "oldnet.h"
#include "net_predict.h"
#include "conlabels.h"
#include "nnbmouseview_eduke.h"
#include "nnbtrainview.h"
#include "viewtrace.h"
#include "nnbzeroping.h"
#include "nnbcontact.h"

// Without initializing value as done here, menu sounds might be missing.
int32_t oldnet_predictcontext = NOT_PREDICTABLE;

CREATE_PREDICTED_LINKED_LIST(spritesect);
CREATE_PREDICTED_LINKED_LIST(spritestat);
int32_t predicted_Numsprites;
int16_t predicted_tailspritefree;

ActorData_t  backupActor;
int32_t      backupSeed;
randomseed_t backupRandom;

// Where the prediction compares the player.
// NNBuild: prediction only changes what a player sees: it runs the game ahead
// on a copy (sprites, players, every per-actor game variable). A headless
// server shows nothing; on Ion Fury the copy alone took about 70 MB, and the
// copy's game logic ran every tick on a server's one core.
static inline bool Net_PredictionOff(void)
{
    return numplayers < 2 || g_forceHeadless || g_nnbDemoMode == NNB_DEMOMODE_PLAY;
}

// Presentation lives on the local timeline. A host snapshot can replay any
// input still in the FIFO, including a tick this client already predicted.
struct PresentedEffects
{
    int32_t tick = -1;
    std::vector<uint64_t> effects;
};
static PresentedEffects s_effects[MOVEFIFOSIZ];

static PresentedEffects *Net_EffectsForTick(void)
{
    extern int g_nnbSimDepth, g_nnbLocalDepth;
    int32_t const tick = oldnet_predicting == PREDICTSTATE_PROCESS ? g_dukePredict.cursor
                         : numplayers > 1 && g_nnbSimDepth && !g_nnbLocalDepth ? movefifoplc - 1 : -1;
    if (tick < 0)
        return nullptr;

    auto &entry = s_effects[tick & (MOVEFIFOSIZ - 1)];
    if (entry.tick != tick)
    {
        entry.tick = tick;
        entry.effects.clear();
    }
    return &entry;
}

static uint64_t Net_EffectKey(NetEffect effect, int source, int detail)
{
    return (uint64_t(effect) << 48) | (uint64_t(uint16_t(source)) << 32) | uint32_t(detail);
}

bool Net_CanPresentEffect(NetEffect effect, int source, int detail)
{
    extern int g_nnbSimDepth;
    if (g_nnbAhead || oldnet_predicting == PREDICTSTATE_CORRECT || (!oldnet_predicting && g_nnbSimDepth && Net_ResyncQuiet()))
        return false;
    auto const entry = Net_EffectsForTick();
    return !entry || std::find(entry->effects.begin(), entry->effects.end(), Net_EffectKey(effect, source, detail)) == entry->effects.end();
}

void Net_EffectPresented(NetEffect effect, int source, int detail)
{
    auto const entry = Net_EffectsForTick();
    if (entry)
    {
        entry->effects.push_back(Net_EffectKey(effect, source, detail));
        static bool const trace = getenv("NNB_EFFECTLOG") != nullptr;
        if (trace)
            LOG_F(INFO, "Presentation effect %d: tick %d, sprite %d, value %d", (int)effect, entry->tick, source, detail);
    }
}

// The status bar of this player: the item it chose (inventory left and right)
// and the time the row of items stays up, as the prediction has them
// (P_HandleSharedKeys runs on the predicted player), at once; the match has
// them the round trip later. The rest is the match's. <buf>: room for the
// copy; else the match's own player.
DukePlayer_t *Net_HudPlayer(int snum, DukePlayer_t *buf)
{
    DukePlayer_t *const p = g_player[snum].ps;
    if (snum != myconnectindex || !p || Net_PredictionOff() || predictedPlayer.i != p->i
        || (unsigned)predictedPlayer.inven_icon >= ICON_MAX
        || (predictedPlayer.inven_icon == p->inven_icon && predictedPlayer.invdisptime == p->invdisptime))
        return p;
    *buf = *p;
    buf->inven_icon = predictedPlayer.inven_icon;
    buf->invdisptime = predictedPlayer.invdisptime;
    return buf;
}

void Net_ResetEffects(void)
{
    for (auto &entry : s_effects)
    {
        entry.tick = -1;
        entry.effects.clear();
    }
}

static void Net_PredictWhere(DukePlayer_t const *p, nnb_predictat_t *at)
{
    at->x = p->pos.x;
    at->y = p->pos.y;
    at->z = p->pos.z;
    at->ang = p->q16ang;
    at->horiz = p->q16horiz;
}

// One tick of prediction: tick <tick> of this player's input on the copy.
// Ion Fury's player script (actor APLAYER, scripts/player.con) changes the
// player's jump every tick, after the engine has moved the player; the
// prediction does not run that script (it would play sounds, spawn things
// and change shared state), so a jump went higher than the game's and a
// landing did not dip, and the view was pulled back at every tick of a jump.
// These are its rules for the jump, applied at the same point of the tick
// to the predicted player and its own copy of the per-player variable.
static bool const s_predLogOn = getenv("NNB_PREDLOG") != nullptr;   // testing aid (below)

// Fury's touch event pushes furniture, then its actor tick moves it and
// damps the impulse. Leaving the collider at its last confirmed position
// made every pending step hit it again. Only move the prediction's sprites
// and journaled variables. Damage, sounds and debris belong to the game.
static void Net_PredictFuryProps(DukePlayer_t const *p, int touchedSprite)
{
    for (int i = headspritestat[STAT_ACTOR]; i >= 0; i = nextspritestat[i])
    {
        auto const &s = sprite[i];
        if (!(s.cstat & CSTAT_SPRITE_BLOCK) || (unsigned)s.sectnum >= (unsigned)numsectors ||
            (unsigned)s.picnum >= MAXTILES || klabs(s.x - p->pos.x) > 1280 || klabs(s.y - p->pos.y) > 1280)
            continue;

        auto const get = [i](char const *name) { return Gv_GetVarByLabel(name, 0, i, myconnectindex); };
        if (get("actor_moveable") != 1 || A_CheckEnemySprite(&sprite[i]))
            continue;

        int const weight = max(1, get("prop_heavy"));
        int const damping = get("prop_adjustmass");
        // Aftershock's bike script adds a second impulse even when walking.
        bool const bikeScript = i == touchedSprite && Gv_GetVarByLabel("p_input_bike", INT32_MIN, i, myconnectindex) != INT32_MIN;
        auto const moveAxis = [&](char const *name, int32_t velocity) {
            int const previous = get(name);
            int64_t speed = previous;
            if (i == touchedSprite)
            {
                auto const impulse = [&](int shift) {
                    int const push = (velocity >> shift) / weight;
                    return klabs(push) >= 2 ? push : 0;
                };
                speed += impulse(15);
                if (bikeScript)
                    speed += impulse(14);
            }
            speed /= weight;
            if (!speed && !previous)
                return 0;
            // A_MoveSprite converts movement to fixed point for clipmove.
            int const limit = INT32_MAX / (TICSPERFRAME << 11);
            speed = clamp<int64_t>(speed, -limit, limit);
            int const next = damping > 0 ? speed * damping / (1LL + damping) : speed >> 1;
            Gv_SetVarByLabel(name, klabs(next) >= 2 ? next : 0, i, myconnectindex);
            return (int)speed;
        };
        int const dx = moveAxis("actor_moveable_xv", p->vel.x);
        int const dy = moveAxis("actor_moveable_yv", p->vel.y);
        if (!dx && !dy)
            continue;

        // The player is nonblocking for its own clipmove, but a prop must
        // still collide with that body when it moves.
        int const saved = sprite[p->i].cstat;
        sprite[p->i].cstat = original_sprite[p->i].cstat;
        A_MoveSprite(i, dx, dy, 0, CLIPMASK0);
        sprite[p->i].cstat = saved;
    }
}

static void Net_PredictFuryPlayerScript(DukePlayer_t *const p)
{
    int const playerNum = myconnectindex;
    bool const jumpKey = TEST_SYNC_KEY(g_player[playerNum].inputBits->bits, SK_JUMP);

    // Both Fury campaigns cancel Duke's idle animation in player_idle_timers.
    // A joining player can predict several ticks before the first APLAYER
    // update arrives. Without this, those ticks block the gun and play
    // Duke's knuckle sounds, which don't exist in Fury.
    p->crack_time = 777;
    p->knuckle_incs = 0;

    // fix_jump_physics: a jump also starts on landing while jump is held (a
    // hop), and just after walking off an edge. Its counters are per-player
    // variables; the prediction has its own copy of them.
    {
        auto const startJump = [p](int32_t &fallcount) {
            fallcount += 2;
            p->jumping_counter = 181;
            p->vel.z = -181;
            p->jumping_toggle = 1;
            p->falling_counter = 0;
        };
        int32_t fallcount = Gv_GetVarByLabel("fallcount", 0, p->i, playerNum);
        int32_t cancel    = Gv_GetVarByLabel("cancel_rejump", 0, p->i, playerNum);
        int32_t lastz     = Gv_GetVarByLabel("p_lastz", 0, p->i, playerNum);
        int const lotag   = (unsigned)p->cursectnum < MAXSECTORS ? sector[p->cursectnum].lotag : 0;
        auto const floorDist = [p](int n) { return actor[p->i].floorz - sprite[p->i].z <= (n << 8); };

        if (lotag != ST_1_ABOVE_WATER && lotag != ST_2_UNDERWATER && actor[p->i].t_data[0] >= 2)
        {
            if (p->jumping_counter == 0)
            {
                if (p->pos.z > lastz)
                {
                    if (floorDist(4))
                    {
                        if (fallcount == 0)
                            fallcount = 1;
                        if (p->jumping_toggle != 0)
                            fallcount += 2;
                        if (fallcount == 1)
                        {
                            if (jumpKey)
                            {
                                fallcount++;
                                p->jumping_counter = 181;
                                p->vel.z = -181;
                                p->jumping_toggle = 1;
                            }
                        }
                        else if (jumpKey)
                        {
                            p->jumping_toggle = 1;
                            if (floorDist(1) && cancel == 0)
                                startJump(fallcount);
                            cancel = 1;
                        }
                        else
                        {
                            cancel = 0;
                            if (p->jumping_toggle == 0)
                                fallcount = 0;
                        }
                    }
                    else
                    {
                        cancel = 0;
                        if (fallcount <= 1 && p->jumping_toggle == 0 && jumpKey)
                            startJump(fallcount);
                        fallcount++;
                    }
                }
                else if (floorDist(2) && p->jumping_toggle == 0 && fallcount > 0)
                    fallcount = 0;
            }
            else
                fallcount = 10;
        }
        lastz = p->pos.z;
        Gv_SetVarByLabel("fallcount", fallcount, p->i, playerNum);
        Gv_SetVarByLabel("cancel_rejump", cancel, p->i, playerNum);
        Gv_SetVarByLabel("p_lastz", lastz, p->i, playerNum);
    }

    // A jump's lift ends once its counter passes 720 (the engine's own goes
    // on to 1280).
    if (p->jumping_counter > 720)
        p->jumping_counter = 0;

    // In the air with the head at the ceiling: pushed down by a tick of
    // gravity, so the player does not stick to it.
    if (!p->on_ground && p->pos.z - 1024 <= p->truecz)
    {
        p->pos.z += g_spriteGravity;
        p->vel.z += g_spriteGravity;
    }

    // Landing: falling sets p_need_land_z to 30; then each tick on the
    // ground pushes the player down by (p_need_land_z - 15) * 32, one less
    // each tick, and the fall stops below 256: a short dip. Jumping or a
    // water floor (lotag 1) ends it.
    int32_t land = Gv_GetVarByLabel("p_need_land_z", 0, p->i, playerNum);
    bool const falling = p->jumping_counter == 0 && !p->on_ground && p->vel.z > 2048;
    if (falling)
        land = 30;
    if ((unsigned)p->cursectnum < MAXSECTORS && sector[p->cursectnum].lotag == ST_1_ABOVE_WATER)
        land = 0;
    if (p->jumping_counter > 348)
        land = 0;
    else if (p->on_ground && land != 0)
    {
        int32_t const push = (land - 15) << 5;
        land--;
        int32_t v = p->vel.z + push;
        if (v < 256)
            v = 0;
        p->vel.z = v;
    }
    Gv_SetVarByLabel("p_need_land_z", land, p->i, playerNum);

    // How high a step the player climbs: lower while rising (its
    // PLAYER_AUTOSTEP_JUMP 5120 against PLAYER_AUTOSTEP 6144), the bridge
    // value while crouching.
    bool const ducking = p->on_ground && TEST_SYNC_KEY(g_player[playerNum].inputBits->bits, SK_CROUCH);
    if (ducking)
        p->autostep = p->autostep_sbw;
    else
        p->autostep = p->vel.z < 0 ? 5120 : 6144;

    // The drag of player.con (actor APLAYER, after the cyclone's): on a tick
    // its p_lastxv/p_lastyv (one pair for each player in a network game,
    // gamevars.cpp, g_furyEachPlayerVars) is 0, it takes the player's
    // velocity in; on the next ticks it shifts the pair down by 4 bits and
    // takes that off the velocity: a sixteenth of it, a 256th, ... and then
    // again from the start (a negative pair stays at -1, as there). Left
    // out, the predicted velocity was up to 6% too high every few ticks while
    // the player sped up, and the view was put back by up to 170 units when
    // the match's came (Ion Fury moved in fits).
    if (Gv_GetVarByLabel("p_eol", 0, -1, -1) == 0)
    {
        int32_t lastX = Gv_GetVarByLabel("p_lastxv", INT32_MIN, p->i, playerNum);
        int32_t lastY = Gv_GetVarByLabel("p_lastyv", INT32_MIN, p->i, playerNum);
        if (lastX != INT32_MIN && lastY != INT32_MIN)   // (a script without the pair: nothing)
        {
            auto const drag = [](int32_t &last, int32_t &v) {
                if (last == 0)
                    last = v;
                else
                {
                    last >>= 4;
                    v -= last;
                }
            };
            drag(lastX, p->vel.x);
            drag(lastY, p->vel.y);
            Gv_SetVarByLabel("p_lastxv", lastX, p->i, playerNum);
            Gv_SetVarByLabel("p_lastyv", lastY, p->i, playerNum);
        }
    }

    // How fast the player runs (player_weapon_mods, weapons.con, then the
    // slope rule of player.con): the script works it out again every tick.
    // The prediction kept the last tick's for all the ticks it runs ahead,
    // and every change (the Electrifryer's swing, health over the maximum
    // going down, running up or down a slope) moved those ticks when the
    // game's came, by up to 200 units. Pulling an object and the minigun's
    // spin have rules of their own: the game's value stays then.
    {
        int32_t const kRunningSpeed = 51200, kMaxHealth = 100, kWeaponShocker = 0, kWeaponMinigun = 4;
        if (Gv_GetVarByLabel("p_dragobj", -1, p->i, playerNum) < 0 && p->curr_weapon != kWeaponMinigun
            && (unsigned)p->i < MAXSPRITES)
        {
            auto const &s = sprite[p->i];
            int32_t speed = kRunningSpeed;
            if (s.extra > kMaxHealth)
                speed += (s.extra - kMaxHealth) << 4;
            if (int32_t const loose = Gv_GetVarByLabel("footloose", 0, p->i, playerNum))
                if (loose > 0)
                    speed += min(loose, 5) << 11;
            if (p->curr_weapon == kWeaponShocker && !ducking)
            {
                int32_t kick = p->kickback_pic;
                if (Gv_GetVarByLabel("weapon_fire", 0, p->i, playerNum) > 0 && kick > 63)
                    kick = 8;
                if (kick > 10)
                    speed += 8192;
            }
            int const sect = s.sectnum;
            if (Gv_GetVarByLabel("slope_run", 1, p->i, playerNum) == 1 && (unsigned)sect < (unsigned)numsectors
                && (sector[sect].floorstat & 2) && p->pos.z > getflorzofslope(sect, s.x, s.y) - 9216 - 480)
            {
                auto const &w = wall[sector[sect].wallptr];
                int up = getangle(w.x - wall[w.point2].x, w.y - wall[w.point2].y) + 1536;
                if (sector[sect].floorheinum < 0)
                    up += 1024;
                up &= 2047;
                int att = getangle(p->vel.x, p->vel.y) - up;
                if (att > 1023)
                    att -= 2048;
                if (att < -1023)
                    att += 2048;
                int32_t t = klabs(sector[sect].floorheinum) * klabs(att);
                if (t == 0)
                    t = 1;
                speed -= t / (Gv_GetVarByLabel("akira", 0, p->i, playerNum) ? 2048 : 512);
            }
            p->runspeed = speed;
        }

        // The Electrifryer's swing (player_weapon_shocker, weapons.con), after
        // the run speed, which reads the count first: while the count
        // (kickback_pic, after the game's own step of 1) is under 16, the
        // script adds 2 more a tick (3 under 8) once baton_next is not 0, then
        // 1 more; it leaves baton_next at 15 after two strikes, else at 8 (an
        // early swing keeps it), and counts it down while the weapon rests.
        // Fire held past 63 swings again from 8. Stepped by 1 alone, the
        // prediction went 1, 2, 3 where the game went 2, 7, 11, 15: the run
        // boost over 10 came 6 ticks late, and the game's put the view back
        // at every swing while running.
        if (p->curr_weapon == kWeaponShocker && (unsigned)p->i < MAXSPRITES && sprite[p->i].extra > 0)
        {
            int32_t const fire = Gv_GetVarByLabel("weapon_fire", INT32_MIN, p->i, playerNum);
            int32_t next = Gv_GetVarByLabel("baton_next", INT32_MIN, p->i, playerNum);
            int32_t strikes = Gv_GetVarByLabel("baton_strikes", INT32_MIN, p->i, playerNum);
            int32_t early = Gv_GetVarByLabel("baton_early", INT32_MIN, p->i, playerNum);
            if (fire != INT32_MIN && next != INT32_MIN && strikes != INT32_MIN && early != INT32_MIN)   // (a script without them: nothing)
            {
                int32_t kick = p->kickback_pic;
                if (fire > 0 && kick > 63)
                {
                    kick = 8, strikes = early = 0;
                    Gv_SetVarByLabel("release_fire", 0, p->i, playerNum);
                    Gv_SetVarByLabel("baton_strikes", 0, p->i, playerNum);
                    Gv_SetVarByLabel("baton_early", 0, p->i, playerNum);
                }
                if (kick == 0)
                {
                    if (next > 0)
                        next--;
                }
                else
                {
                    if (kick < 16)
                    {
                        if (next != 0)
                            next = -1, kick += (kick < 8) + 2;
                    }
                    else
                        next = 0;
                    if (strikes >= 2)
                        next = 15;
                    else if (early != 1)
                        next = 8;
                    if (kick < 16)
                        kick++;
                }
                p->kickback_pic = kick;
                Gv_SetVarByLabel("baton_next", next, p->i, playerNum);
            }
        }
    }
}

// Testing aid (NNB_PREDLOG): what the prediction had of each tick, to say
// which of it the match had otherwise when its place differs.
struct PredLogTick { int32_t tick, runspeed, kick, velx, vely, velz, x, y, z, ang, jump, fall, autostep; int16_t weapon, sect; int32_t ground; };
static PredLogTick s_predLog[NNB_PREDICT_RING];
// And the place each tick was given the first time it was predicted (the
// furthest ahead: what the view showed of it), against the match's.
static struct { int32_t tick, base, x, y, z; } s_predFirst[NNB_PREDICT_RING];
static struct { int n, wrong, wide; double sum, lead; int32_t most; } s_predSum;

static PredLogTick Net_PredLogOf(DukePlayer_t const *p, int32_t tick)
{
    return { tick, p->runspeed, p->kickback_pic, p->vel.x, p->vel.y, p->vel.z, p->pos.x, p->pos.y, p->pos.z, fix16_to_int(p->q16ang),
             p->jumping_counter, p->falling_counter, p->autostep, p->curr_weapon, p->cursectnum, (int32_t)p->on_ground };
}

static void Net_PredLogCheck(DukePlayer_t const *p, int32_t last)
{
    {
        auto const &f = s_predFirst[last & (NNB_PREDICT_RING - 1)];
        if (f.tick == last)
        {
            int32_t const d = (int32_t)sqrt((double)(f.x - p->pos.x) * (f.x - p->pos.x) + (double)(f.y - p->pos.y) * (f.y - p->pos.y));
            s_predSum.n++;
            s_predSum.lead += last - f.base;
            s_predSum.wrong += d > 0;
            s_predSum.wide += d >= 16;
            s_predSum.sum += d;
            s_predSum.most = max(s_predSum.most, d);

            if (s_predSum.n == 300)
            {
                LOG_F(INFO, "predlog: summary: of %d ticks predicted %.1f ahead, %d were off (%d by 16 or more), %.1f units on average, %d at most",
                      s_predSum.n, s_predSum.lead / s_predSum.n, s_predSum.wrong, s_predSum.wide, s_predSum.sum / s_predSum.n, s_predSum.most);
                s_predSum = {};
            }
        }
    }
    auto const &w = s_predLog[last & (NNB_PREDICT_RING - 1)];
    if (w.tick != last)
        return;
    auto const m = Net_PredLogOf(p, last);
    if (!memcmp(&w, &m, sizeof(w)))
        return;
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "predlog: tick %d differs:", last);
#define PL(f) if (w.f != m.f && n < (int)sizeof(buf) - 40) n += snprintf(buf + n, sizeof(buf) - n, " " #f " %d/%d", (int)w.f, (int)m.f)
    PL(x); PL(y); PL(z); PL(velx); PL(vely); PL(velz); PL(runspeed); PL(ang); PL(weapon); PL(kick); PL(jump); PL(fall); PL(autostep); PL(sect); PL(ground);
#undef PL
    LOG_F(INFO, "%s (predicted/match)", buf);
}

static void Net_ProcessPrediction(int32_t tick, nnb_predictat_t *at)
{
    input_t backupInput = *g_player[myconnectindex].inputBits;

    *g_player[myconnectindex].inputBits = inputfifo[tick & (MOVEFIFOSIZ - 1)][myconnectindex];

    // Clear bits that could cause trouble
    g_player[myconnectindex].inputBits->bits &= ~(BIT(SK_PAUSE) | BIT(SK_MULTIFLAG) | BIT(SK_GAMEQUIT));

    g_player[myconnectindex].ps = &predictedPlayer;

    P_HandleSharedKeys(myconnectindex);
    if (ud.pause_on == 0)
    {
        //X_OnEvent(EVENT_FAKEDOMOVETHINGS, g_player[myconnectindex].ps->i, myconnectindex, -1);
        int touchedSprite = -1;
        P_ProcessInput(myconnectindex, &touchedSprite);
        if (FURY)
            Net_PredictFuryProps(&predictedPlayer, touchedSprite);
        G_MovePlayerSprite(myconnectindex);
        if (!FURY)
            P_PredictAccessSwitch(myconnectindex);
        if (NNB_ZpShown() & NNB_ZPF_ENVIRONMENT)
            G_PredictWaterTransport(myconnectindex);   // under water and out at once (--zeroping environment)
        if (FURY)
            Net_PredictFuryPlayerScript(&predictedPlayer);
    }

    *g_player[myconnectindex].inputBits = backupInput;

    Net_PredictWhere(&predictedPlayer, at);
    if (s_predLogOn)
    {
        s_predLog[tick & (NNB_PREDICT_RING - 1)] = Net_PredLogOf(&predictedPlayer, tick);
        auto &f = s_predFirst[tick & (NNB_PREDICT_RING - 1)];
        if (f.tick != tick)
            f = { tick, movefifoplc, predictedPlayer.pos.x, predictedPlayer.pos.y, predictedPlayer.pos.z };
    }
}

// ---- Per-actor variables: copied only when the prediction writes them -----
// Ion Fury has ~550 per-actor variables of MAXSPRITES values each; copying all
// of them for the prediction every tick moved 30-60 MB a tick and slowed
// multiplayer (badly in a browser). Now the prediction (and the drawing, which
// uses its view) reads the game's own arrays, and a variable is copied only
// when it first writes one of its values in a tick (GV_ACTOR_WRITE): from then
// on, that variable's array is the prediction's copy whenever the predicted
// pointers are in use, until the next tick starts the prediction again from
// the game (Net_ResetPredictionData). Usually it writes none.
bool g_gvActorJournal;                          // predicted pointers in use
int g_predictCopies;                            // NNB_FPSLOG: variables copied
int g_predictSnapZ;                             // NNB_FPSLOG: largest view correction (z)
int g_predictSnapXY;                            // NNB_FPSLOG: largest view correction (x/y)
static intptr_t *s_actorCopy[MAXGAMEVARS];      // the prediction's copy of a variable
static uint8_t   s_actorCopyLive[MAXGAMEVARS];  // that copy holds this tick's prediction
static std::vector<int16_t> s_actorCopied;      // variables copied this tick

static bool g_gvWatchJournal;                   // the picture of a player not predicted here is drawn
static void Net_WatchJournal(int id);

// The match run ahead's log (gamevars.h): every write, the first value of a
// cell last in, taken back last.
bool g_gvAheadLog, g_localPredictionCheckpoint;
struct AheadUndo
{
    int32_t id, sprite;
    intptr_t value;
};
static std::vector<AheadUndo> s_aheadUndo;

void Gv_AheadLogArray(int const id, intptr_t const *const values)
{
    if (!g_gvAheadLog || (unsigned)id >= MAXGAMEVARS || !aGameVars[id].pValues)
        return;
    intptr_t const *const was = aGameVars[id].pValues;
    for (int i = 0; i < MAXSPRITES; i++)
        if (was[i] != values[i])
            s_aheadUndo.push_back({ id, i, was[i] });
}

void Gv_AheadUndo(void)
{
    for (size_t n = s_aheadUndo.size(); n-- > 0;)
    {
        auto const &u = s_aheadUndo[n];
        aGameVars[u.id].pValues[u.sprite] = u.value;
    }
    s_aheadUndo.clear();
}

void Gv_AheadForget(void) { s_aheadUndo.clear(); }

void Gv_JournalActor(int const id, int const spriteNum)
{
    if (g_gvAheadLog)
    {
        if ((unsigned)id < MAXGAMEVARS && aGameVars[id].pValues)
            s_aheadUndo.push_back({ id, spriteNum, aGameVars[id].pValues[spriteNum] });
        return;
    }
    if ((unsigned)id >= MAXGAMEVARS || (s_actorCopyLive[id] && !g_gvWatchJournal))
        return;
    auto &var = aGameVars[id];
    if (var.flags & (GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
        return;   // never kept apart from the game (Net_UsePredictedPointers)
    if (g_gvWatchJournal)
        return Net_WatchJournal(id);
    if (!s_actorCopy[id])
        s_actorCopy[id] = (intptr_t *)Xmalloc(sizeof(intptr_t) * MAXSPRITES);
    Bmemcpy(s_actorCopy[id], var.pValues, sizeof(intptr_t) * MAXSPRITES);
    var.pValues = s_actorCopy[id];
    s_actorCopyLive[id] = 1;
    s_actorCopied.push_back((int16_t)id);
    g_predictCopies++;
}

// Net_UsePredictedPointers: this tick's copies are the arrays again.
static void Net_ActorJournalBegin(void)
{
    for (int16_t const id : s_actorCopied)
        aGameVars[id].pValues = s_actorCopy[id];
    g_gvActorJournal = true;
}

// Net_UseOriginalPointers has given every variable the game's array back.
static void Net_ActorJournalEnd(void)
{
    g_gvActorJournal = false;
}

// Start the prediction's values again from the game (a new tick, a new game).
static void Net_ActorJournalReset(void)
{
    for (int16_t const id : s_actorCopied)
        s_actorCopyLive[id] = 0;
    s_actorCopied.clear();
}

static nnb_poseaim_t g_poseAim;
static bool s_repredictTrigger;

void Net_PostponeTrigger(int32_t tick)
{
    NNB_AheadDelayedTrigger(tick);
    auto &event = NNB_FireFeedback().at(tick);
    // The host can move a press several times. Each replacement still
    // belongs to the original click, including its launch and its sample.
    if (event.accepted < 0 && NNB_FireOrigin(event, event.weapon, tick) >= 0)
    {
        event.postponed = true;
        NNB_Zp().effects.postpone(event.shot);
    }
    else
        NNB_Zp().effects.postpone(tick);
    if (movefifoplc <= tick && tick < g_dukePredict.cursor)
        s_repredictTrigger = true;
}

fix16_t Net_InputHeading(void)
{
    return g_poseAim.aim.heading(predictedPlayer.q16ang);
}

static nnb_trainview_t g_trainView;

static void Net_ResetPredictionData(void)
{
    s_repredictTrigger = false;
    g_poseAim = {};
    Net_CaptureAim(g_poseAim, g_dukePredict.cursor);
    DukePlayer_t *p  = g_player[myconnectindex].ps;
    NNB_ZpBegin(movefifoplc);
    predictedPlayer  = *p;
    g_trainView = nnb_trainview_t::capture(p->cursectnum);
    predicted_pActor = actor[p->i];

    memcpy(predicted_sprite, original_sprite, sizeof(predicted_sprite));

    Gv_PredictEachPlayerArrays(myconnectindex);

    reset_predicted_linked_list(spritesect);
    reset_predicted_linked_list(spritestat);
    predicted_Numsprites     = Numsprites;
    predicted_tailspritefree = tailspritefree;

    // Per-actor variables are not copied: the prediction changes the game's
    // own and takes the changes back (Net_ActorJournal*). Its changes start
    // again from the game here.
    Net_ActorJournalReset();

    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (aGameVars[i].flags & (/*GAMEVAR_READONLY |*/ GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
            continue;

        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
            Bmemcpy(predicted_pValues[i], original_pValues[i], sizeof(intptr_t) * MAXPLAYERS);
        else if (aGameVars[i].flags & GAMEVAR_PERACTOR)
            continue;
        else
            predicted_lValue[i] = aGameVars[i].lValue;
    }
}

double g_predictCorrectMs, g_predictProcessMs, g_predictResetMs;   // NNB_FPSLOG

struct PredictionView
{
    vec3_t from, to;
    int32_t tick;
    int16_t sprite, owner, dead;
    nnb_trainview_t train;
};

static nnb_predictease_t g_predictionEase;
static nnb_drawfraction_t g_cameraFraction;
static nnb_drawgap_t g_cameraGap;
static nnb_drawaim_t g_cameraAim;

int Net_CameraRatio(int ratio)
{
    return NNB_PredictDrawRatio(g_cameraFraction, g_dukePredict.cursor, (int32_t)ototalclock, ratio);
}

static PredictionView Net_PredictionView(void)
{
    auto const &p = predictedPlayer;
    PredictionView view{ p.opos, p.pos, g_dukePredict.cursor, p.i, p.newowner, p.dead_flag,
                         p.cursectnum == g_trainView.sectorId ? g_trainView : nnb_trainview_t{} };
    if (ud.viewbob && !p.over_shoulder_on)
    {
        view.from.z += p.opyoff;
        view.to.z += p.pyoff;
    }
    return view;
}

static void Net_EasePredictionChange(PredictionView const &before)
{
    auto const after = Net_PredictionView();
    if (before.sprite != after.sprite || before.owner != after.owner || before.dead != after.dead)
    {
        NNB_PredictEaseStop(&g_predictionEase);
        return;
    }
    // What the correction moved of the view (glue/nnbpredict.h), so the
    // player's new movement still appears at once.
    nnb_predictview_t b = { before.tick, { before.from.x, before.from.y, before.from.z }, { before.to.x, before.to.y, before.to.z } };
    // At the head of the input queue the game's previous position and
    // heading are still in the car's previous pose. Carry only the endpoint.
    bool const confirmed = after.tick == movefifoplc;
    before.train.align(b, after.train, confirmed ? nullptr : &g_cameraAim, confirmed);
    nnb_predictview_t const a = { after.tick, { after.from.x, after.from.y, after.from.z }, { after.to.x, after.to.y, after.to.z } };
    auto fraction = g_cameraFraction;
    int const ratio = NNB_PredictDrawRatio(fraction, after.tick, (int32_t)ototalclock, calc_smoothratio(totalclock, ototalclock));
    if (NNB_PredictEaseChange(&g_predictionEase, timerGetClockSampleMs(), &b, &a, ratio, 1024, 64 << 8,
                              fraction.sameInput(movefifoplc)))
    {
        viewtrace_correction(after.tick);
        // Testing aid: NNB_PREDLOG=1 says what each correction moved, where
        // the player was (its sector's lotag: a lift, a door) and how far the
        // nearest other player was.
        static bool const predLog = getenv("NNB_PREDLOG") != nullptr;
        if (predLog)
        {
            auto const &pp = predictedPlayer;
            int nearest = INT32_MAX;
            int i;
            TRAVERSE_CONNECT(i)
                if (i != myconnectindex)
                    nearest = min<int>(nearest, ldist(&sprite[g_player[i].ps->i], &sprite[pp.i]));
            int const sect = pp.cursectnum;
            LOG_F(INFO, "predlog: tick %d moved %d %d %d (to %d %d %d), sector %d lotag %d, on ground %d, nearest player %d, at %u ms",
                  after.tick, before.to.x - after.to.x, before.to.y - after.to.y, before.to.z - after.to.z, after.to.x, after.to.y, after.to.z,
                  sect, (unsigned)sect < MAXSECTORS ? sector[sect].lotag : -1, pp.on_ground, nearest, (unsigned)timerGetTicks());
        }
    }
}

void Net_EaseCamera(vec3_t &pos, int16_t &sectnum, fix16_t &ang, fix16_t &horiz)
{
    double const now = timerGetClockSampleMs();
    // With no pending input p.opos and p.pos include the train step already.
    if (g_dukePredict.cursor > movefifoplc)
        g_trainView.draw(sectnum, pos, &ang);
    if (Net_AheadDoorPosition(pos, sectnum))
        NNB_PredictEaseStop(&g_predictionEase);
    nnb_viewpath_t const path{pos.x, pos.y};
    NNB_PredictEaseCamera(&g_predictionEase, now, &pos.x, &pos.y, &pos.z, &sectnum);
    if (predictedPlayer.dead_flag || predictedPlayer.transporter_hold || predictedPlayer.newowner >= 0)
    {
        g_cameraGap = {};
        g_cameraAim = {};
    }
    else
    {
        auto const &p = predictedPlayer;
        NNB_PredictDrawAim(g_cameraAim, g_dukePredict.cursor, now, g_cameraFraction.ratio, p.oq16ang, p.q16ang,
                           p.oq16horiz + p.oq16horizoff, p.q16horiz + p.q16horizoff, ang, horiz,
                           g_poseAim.aim);
        bool liveMouse = false;
        if (g_poseAim.tick >= 0 && !(ud.gm & (MODE_MENU | MODE_TYPE)) && !ud.limit_hit && !ud.pause_on)
        {
            bool const trip = (unsigned)p.curr_weapon < MAX_WEAPONS && p.kickback_pic > 1 && p.kickback_pic < 4
                           && *aplWeaponWorksLike[p.curr_weapon] == TRIPBOMB_WEAPON;
            bool const turn = !BUTTON(gamefunc_Strafe) && !p.fist_incs && !p.hard_landing && !p.access_incs && !p.knee_incs && !trip;
            bool const underwater = (unsigned)p.cursectnum < MAXSECTORS && sector[p.cursectnum].lotag == ST_2_UNDERWATER;
            liveMouse = NNB_DrawLocalMouse(g_cameraAim, g_poseAim.tick == g_player[myconnectindex].movefifoend,
                                           g_cameraFraction.ratio, 0, turn, underwater, ang, horiz);
        }
        auto const &body = originalPlayer ? *originalPlayer : p;
        static nnb_traingap_t trainGap;
        trainGap.carry(g_cameraGap, sectnum);
        NNB_PredictDrawGap(g_cameraGap, g_dukePredict.cursor, 1000. / REALGAMETICSPERSEC,
                           pos.x, pos.y, pos.z, ang, horiz, sectnum, !liveMouse, 0,
                           { movefifoplc, body.i, body.pos.x, body.pos.y, body.pos.z },
                           { p.pos.x - (double)p.opos.x, p.pos.y - (double)p.opos.y, g_cameraFraction.ratio });
        path.clip(g_cameraGap, pos.x, pos.y, pos.z, sectnum, [&](auto block) {
            for (int PLAYING_PLAYERS(i))
            {
                auto const *other = g_player[i].ps;
                if (i != myconnectindex && other && !other->dead_flag && (unsigned)other->i < MAXSPRITES)
                    block(G_PlayerViewContact(i));
            }
        });
    }
}

void Net_CorrectPrediction(void)
{
    if (Net_PredictionOff())
        return;
    double const t0 = timerGetFractionalTicks();
    struct Timed { double t0; ~Timed() { g_predictCorrectMs += timerGetFractionalTicks() - t0; } } timed{ t0 };

    DukePlayer_t *p = g_player[myconnectindex].ps;

#if 0
    if (ud.config.PredictionDebug)
    {
        // Print mismatched data here.
    }
#endif

    // Save some crap for interpolation or bugfixing purposes.
    auto orotscrnang  = predictedPlayer.orotscrnang;
    auto olook_ang    = predictedPlayer.olook_ang;
    auto scream_voice = predictedPlayer.scream_voice;
    auto const view   = Net_PredictionView();

    // The copy holds more than the player (sprites, game variables), so it
    // always starts again from the game.
    nnb_predictat_t actual;
    Net_PredictWhere(p, &actual);
    if (s_predLogOn)
        Net_PredLogCheck(p, movefifoplc - 1);
    NNB_PredictCheck(&g_dukePredict, movefifoplc, &actual, true);
    { double const r0 = timerGetFractionalTicks(); Net_ResetPredictionData(); g_predictResetMs += timerGetFractionalTicks() - r0; }
    // Testing aid (NNB_FPSLOG): how far this correction moved the view of the
    // ticks already predicted (what a player sees as a jerk).
    static int const snapLog = getenv("NNB_FPSLOG") ? 1 : 0;
    static nnb_predictat_t oldAt[NNB_PREDICT_RING];
    static int32_t oldTick[NNB_PREDICT_RING];
    if (snapLog)
    {
        memcpy(oldAt, g_dukePredict.at, sizeof(oldAt));
        memcpy(oldTick, g_dukePredict.tick, sizeof(oldTick));
    }
    Net_DoPrediction(PREDICTSTATE_CORRECT);
    if (snapLog)
    {
        for (int32_t t = movefifoplc; t < g_player[myconnectindex].movefifoend; t++)
        {
            int const sl = t & (NNB_PREDICT_RING - 1);
            if (oldTick[sl] == t && g_dukePredict.tick[sl] == t)
            {
                g_predictSnapZ = max(g_predictSnapZ, klabs(oldAt[sl].z - g_dukePredict.at[sl].z));
                g_predictSnapXY = max(g_predictSnapXY, max(klabs(oldAt[sl].x - g_dukePredict.at[sl].x), klabs(oldAt[sl].y - g_dukePredict.at[sl].y)));
            }
        }
    }

    predictedPlayer.scream_voice = scream_voice;

    Net_EasePredictionChange(view);

    // Keep an already displayed tick's interpolation origin. If replay moved
    // to a different tick, its own previous angle starts that tick's turn.
    if (view.tick != g_dukePredict.cursor)
        return;
    if (p->orotscrnang != p->rotscrnang)
        predictedPlayer.orotscrnang = orotscrnang;

    if (p->olook_ang != p->look_ang)
        predictedPlayer.olook_ang = olook_ang;
}

void Net_InitializeStructPointers(void)
{
    original_sprite = sprite;
}

static void Net_InitializeGameVarPointers(void)
{
    // Init GameVar original pointers here
    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (aGameVars[i].flags & (/*GAMEVAR_READONLY |*/ GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
            continue;

        // Store original addresses
        if (aGameVars[i].flags & (GAMEVAR_PERPLAYER | GAMEVAR_PERACTOR))
            original_pValues[i] = aGameVars[i].pValues;

        // Allocate memory for predicted values
        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
        {
            if (!predicted_pValues[i])
                predicted_pValues[i] = (intptr_t *)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
        }

    }
}

static bool using_predicted_pointers;
int g_furyRecoilVar = -1;
static bool furyRecoilWritten;
static bool furyHasBob;
static int32_t furyRecoilTick = -1;

void Net_FuryRecoilWritten(void)
{
    extern int g_nnbSimDepth;
    int32_t const tick = movefifoplc - 1;
    if (g_nnbSimDepth && !oldnet_predicting && tick > furyRecoilTick)
    {
        furyRecoilTick = tick;
        furyRecoilWritten = true;
    }
}

static void Net_InitializePredictionData(void)
{
    if (Net_PredictionOff() || (g_player[myconnectindex].ps == NULL))
        return;

    if (using_predicted_pointers)
        OSD_Printf("^02Prediction Code Error! Tried to init prediction while currently using predicted pointers!\n");

    originalPlayer        = g_player[myconnectindex].ps;
    g_furyRecoilVar        = FURY ? hash_find(&h_gamevars, "weapon_recoilamt") : -1;
    furyHasBob = FURY && C_FindLabelId("do_weapon_bob", LABEL_STATE) >= 0;
    oldnet_predictcontext = NOT_PREDICTABLE;  // Must be initialized to NOT_PREDICTABLE.
    Net_InitializeGameVarPointers();
    Net_UseOriginalPointers();
    Net_ResetPredictionData();
}

void Net_InitializePrediction(void)
{
    g_cameraFraction = {};
    g_cameraGap = {};
    g_cameraAim = {};
    Net_ForgetFuryDraw();
    NNB_PredictEaseStop(&g_predictionEase);
    Net_InitializePredictionData();
}

// Re-predict the local input head after a state or input replacement.
// The old and new paths are compared at the same tick, even when a snapshot
// arrived between simulation ticks or the client rewound to take it.
static void Net_RepredictKeepView(bool newState)
{
    auto const view = Net_PredictionView();
    if (newState)
        NNB_PredictReset(&g_dukePredict, movefifoplc);
    else
        NNB_PredictRestartFrom(&g_dukePredict, movefifoplc);
    if (Net_PredictionOff() || (g_player[myconnectindex].ps == NULL))
        return;
    auto const orotscrnang  = predictedPlayer.orotscrnang;
    auto const olook_ang    = predictedPlayer.olook_ang;
    auto const scream_voice = predictedPlayer.scream_voice;
    if (newState)
        Net_InitializePredictionData();
    else
        Net_ResetPredictionData();
    if (view.tick == movefifoplc)
    {
        predictedPlayer.orotscrnang  = orotscrnang;
        predictedPlayer.olook_ang    = olook_ang;
    }
    predictedPlayer.scream_voice = scream_voice;
    if (view.tick > movefifoplc)
        Net_DoPrediction(PREDICTSTATE_CORRECT, view.tick);
    // The local drawing variables have their own clock. Restarting them on
    // every snapshot restarts the script's recoil decay with the host's value.
    if (view.sprite != predictedPlayer.i || (view.dead == 0) != (predictedPlayer.dead_flag == 0))
        Net_ForgetFuryDraw();
    Net_EasePredictionChange(view);
}

void Net_InitializePredictionKeepView(void)
{
    Net_RepredictKeepView(true);
}

void Net_UsePredictedPointers(void)
{
    if (Net_PredictionOff())
        return;

    g_player[myconnectindex].ps = &predictedPlayer;

    sprite = predicted_sprite;

    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (aGameVars[i].flags & (/*GAMEVAR_READONLY |*/ GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
            continue;

        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
            aGameVars[i].pValues = predicted_pValues[i];
    }

    Net_ActorJournalBegin();
    using_predicted_pointers = true;
}

void Net_UseOriginalPointers(void)
{
    if (Net_PredictionOff())
        return;

    g_player[myconnectindex].ps = originalPlayer;

    sprite = original_sprite;

    // Switch to Original GameVars here
    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (aGameVars[i].flags & (/*GAMEVAR_READONLY |*/ GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
            continue;

        if (aGameVars[i].flags & (GAMEVAR_PERPLAYER | GAMEVAR_PERACTOR))
            aGameVars[i].pValues = original_pValues[i];
    }
    Net_ActorJournalEnd();

    using_predicted_pointers = false;
}

// Ion Fury's HUD needs the game's weapon script state (alternate fire, reloads,
// and the player actor's counters). The view comes from prediction, and
// P_DisplayWeapon uses the predicted animation clock for ordinary attacks.
// And its drawing code keeps values of its own from frame to frame in game
// variables (smooth_weaponcount, the baton's smoothed frame): in the predicted
// copy, reset from the game every tick, those jumped back each tick, and the
// weapon shook. So while drawing, the local player is the game's own with the
// predicted view, and the game variables are a copy of the game's: a value the
// drawing code changed stays in the copy until the game itself changes it, and
// nothing the drawing code writes reaches the game (the other computers do not
// run this computer's drawing). Per-actor variables stay the predicted copy
// (the drawing code writes a few: animations of other actors).
static DukePlayer_t furyDrawPlayer;
static intptr_t furyDraw_lValue[MAXGAMEVARS], furyDrawLast_lValue[MAXGAMEVARS], furyDrawStart_lValue[MAXGAMEVARS], furySaved_lValue[MAXGAMEVARS];
static intptr_t *furyDraw_pValues[MAXGAMEVARS], *furyDrawLast_pValues[MAXGAMEVARS], *furyDrawStart_pValues[MAXGAMEVARS];
static uint8_t furyDrawKeeps[MAXGAMEVARS];  // the drawing code changed this one: bit 0 global, bit 1 per-player
static bool furyDrawing;
static bool furyDrawQuoteKept;   // the drawing code changed the quote fields (ftq, fta)
static int16_t furyDrawQuoteFtq, furyDrawQuoteFta, furyDrawQuoteGameFtq, furyDrawQuoteGameFta, furyDrawQuoteStartFtq, furyDrawQuoteStartFta;

static bool Net_FuryDrawVar(int i)
{
    return !(aGameVars[i].flags & (GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK));
}

// The arrays are not copied: a script's drawing events write a few of them,
// which also its tick events change (Ion Fury queues the messages it shows in
// display_quote while drawing, and counts them down in EVENT_WORLD). Those are
// marked (Gv_NoteArrayWrite), and the host's states leave them as they are on
// this computer (Net_ResyncLoad). Each is named once in the log.
static void Net_DrawWritesBegin(void)
{
    g_gvDrawWrites = true;
}

static void Net_DrawWritesEnd(void)
{
    g_gvDrawWrites = false;
    static uint8_t said[MAXGAMEARRAYS];
    for (int i = 0; i < g_gameArrayCount; i++)
        if (g_gameArrayDrawn[i] && !said[i])
        {
            said[i] = 1;
            LOG_F(INFO, "Net: the drawing code writes the array %s: it is this computer's own", aGameArrays[i].szLabel);
        }
}

// The game variables become the drawing code's copy. <predicted>: the
// prediction's pointers are in use, and the game's own values are beside them.
static intptr_t *furySaved_pValues[MAXGAMEVARS];
static void Net_DrawVarsBegin(bool const predicted)
{
    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (!Net_FuryDrawVar(i))
            continue;
        auto &var = aGameVars[i];
        if (var.flags & GAMEVAR_PERACTOR)
            continue;
        if (var.flags & GAMEVAR_PERPLAYER)
        {
            if (!furyDraw_pValues[i])
            {
                furyDraw_pValues[i] = (intptr_t *)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
                furyDrawLast_pValues[i] = (intptr_t *)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
                furyDrawStart_pValues[i] = (intptr_t *)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
                furyDrawKeeps[i] &= ~2;
            }
            for (int p = 0; p < MAXPLAYERS; p++)
            {
                intptr_t const game = predicted ? original_pValues[i][p] : var.pValues[p];
                // Consecutive shots can write the same recoil amount. A
                // fresh write starts the decay again, even if the value agrees.
                bool const recoil = furyRecoilWritten && i == g_furyRecoilVar && p == myconnectindex;
                if (recoil || !(furyDrawKeeps[i] & 2) || game != furyDrawLast_pValues[i][p])
                    furyDraw_pValues[i][p] = game;
                furyDrawLast_pValues[i][p] = game;
            }
            Bmemcpy(furyDrawStart_pValues[i], furyDraw_pValues[i], sizeof(intptr_t) * MAXPLAYERS);
            furySaved_pValues[i] = var.pValues;
            var.pValues = furyDraw_pValues[i];
        }
        else
        {
            intptr_t const game = predicted ? predicted_lValue[i] : var.lValue;  // swapped: the game's value is there now
            if (!(furyDrawKeeps[i] & 1) || game != furyDrawLast_lValue[i])
                furyDraw_lValue[i] = game;
            furyDrawLast_lValue[i] = game;
            furyDrawStart_lValue[i] = furyDraw_lValue[i];
            furySaved_lValue[i] = var.lValue;
            var.lValue = furyDraw_lValue[i];
        }
    }
    furyRecoilWritten = false;
}

static void Net_DrawVarsEnd(void)
{
    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (!Net_FuryDrawVar(i))
            continue;
        auto &var = aGameVars[i];
        if (var.flags & GAMEVAR_PERACTOR)
            continue;
        if (var.flags & GAMEVAR_PERPLAYER)
        {
            if (var.pValues != furyDraw_pValues[i])
                continue;
            if (Bmemcmp(furyDrawStart_pValues[i], furyDraw_pValues[i], sizeof(intptr_t) * MAXPLAYERS))
                furyDrawKeeps[i] |= 2;
            var.pValues = furySaved_pValues[i];
        }
        else
        {
            furyDraw_lValue[i] = var.lValue;
            if (furyDraw_lValue[i] != furyDrawStart_lValue[i])
                furyDrawKeeps[i] |= 1;
            var.lValue = furySaved_lValue[i];
        }
    }
}

// The quote on screen (ftq, fta) as the drawing code left it, while the
// game has not changed it since: Ion Fury's EVENT_DISPLAYSTART turns the
// keycard quotes into its own ("DOOR UNLOCKED") and echoes it once. On a
// fresh copy every frame it saw the old quote again and echoed it again,
// every frame.
// The game counts fta down every tick: the quote is known by ftq alone,
// and fta is kept only where the drawing code changed it (it clears some
// quotes: ftq and fta 0).
static void Net_DrawQuoteBegin(DukePlayer_t &drawn, DukePlayer_t const &game)
{
    if (furyDrawQuoteKept && game.ftq == furyDrawQuoteGameFtq)
    {
        drawn.ftq = furyDrawQuoteFtq;
        if (furyDrawQuoteFta != furyDrawQuoteGameFta)
            drawn.fta = furyDrawQuoteFta;
    }
    else
        furyDrawQuoteKept = false;
    furyDrawQuoteStartFtq = drawn.ftq;
    furyDrawQuoteStartFta = drawn.fta;
}

static void Net_DrawQuoteEnd(DukePlayer_t const &drawn, DukePlayer_t const &game)
{
    if (drawn.ftq == furyDrawQuoteStartFtq && drawn.fta == furyDrawQuoteStartFta)
        return;
    furyDrawQuoteKept = true;
    furyDrawQuoteFtq = drawn.ftq;
    furyDrawQuoteFta = drawn.fta;
    furyDrawQuoteGameFtq = game.ftq;
    furyDrawQuoteGameFta = game.fta;
}

static int furyDrawView = -1;       // the player whose picture the kept values are of

// Ion Fury's script puts a message in its list of messages on screen only
// when it sees it with 99 ticks or more left (sectors.con, EVENT_DISPLAYSTART),
// and clears it either way. A picture after two ticks or more saw 98 or less,
// and the message was lost: a match often runs a few ticks in one frame. A
// message new to this computer's drawing (another one, or the same one again
// with more time left than a frame ago: a second pickup of the same thing) is
// given with 99 at least.
// Zero ping (glue/nnbahead.h): the message a run gives this player goes into
// the list at once (Net_AheadQuoteForList), and the match's own, when it
// comes, does not go in again (Net_AheadMatchQuoteEarly). (Drawn at the top
// in Duke's way, beside the list, it was shown twice.)
static int16_t furySeenQuoteFtq, furySeenQuoteFta;
static bool const s_fireLogOn = getenv("NNB_FIRELOG") && atoi(getenv("NNB_FIRELOG")) > 0;   // testing aid
static bool Net_FuryQuoteFresh(DukePlayer_t const &game)
{
    bool const fresh = game.ftq > 0 && game.fta > 1 && (game.ftq != furySeenQuoteFtq || game.fta > furySeenQuoteFta);
    furySeenQuoteFtq = game.ftq, furySeenQuoteFta = game.fta;
    return fresh;
}

static void Net_FuryQuoteForList(DukePlayer_t &drawn, bool const fresh)
{
    if (fresh && drawn.ftq > 0)
    {
        if (Net_AheadMatchQuoteEarly(drawn.ftq))
        {
            if (s_fireLogOn)
                fprintf(stderr, "list message %d: the match's, in the list already, at %u ms\n", drawn.ftq, (unsigned)timerGetTicks());
            drawn.ftq = drawn.fta = 0;
        }
        else
            drawn.fta = max<int16_t>(drawn.fta, 99);
        return;
    }
    int const q = Net_AheadQuoteForList();
    if (q > 0)
    {
        if (s_fireLogOn)
            fprintf(stderr, "list message %d: the run's, at %u ms\n", q, (unsigned)timerGetTicks());
        drawn.ftq = q, drawn.fta = 100;
    }
}

// Original Fury runs do_weapon_bob at display frequency with confirmed
// key flags. Aftershock runs it in the player actor, on confirmed ticks.
// Neither clock follows the predicted camera. Advance the visual part
// once per picture, independent of input replays and packet delivery.
// Keep the script's footsteps, animation, recoil and weapon selection.
static struct
{
    double time, sway, lean;
    bool reverse;
    int x, y, strafe, phase;
    vec2_t fraction;
} furyMotion;

void Net_FuryWeaponOffsets(bool begin)
{
    if (!furyDrawing || !furyHasBob)
        return;

    int const p = myconnectindex, i = predictedPlayer.i;
    auto const get = [=](char const *name) { return Gv_GetVarByLabel(name, 0, i, p); };
    auto const set = [=](char const *name, int v) { Gv_SetVarByLabel(name, v, i, p); };
    auto &m = furyMotion;
    m.fraction = {};
    if (!begin)
    {
        set("weapon_xoffset2", m.x);
        set("gun_pos2", m.y);
        set("weapon_strafe", m.strafe);
        set("weapon_sway2", m.phase);
        return;
    }
    m.x = get("weapon_xoffset2");
    m.y = get("gun_pos2");
    m.strafe = get("weapon_strafe");
    m.phase = get("weapon_sway2");

    double const now = timerGetFractionalTicks();
    double const elapsed = now - m.time;
    m.time = now;
    if (elapsed < 0 || elapsed > 200 || (unsigned)i >= MAXSPRITES || get("akira") || predictedPlayer.dead_flag)
    {
        m.sway = m.lean = 0;
        m.reverse = false;
        return;
    }
    auto const &input = g_dukePredict.cursor > movefifoplc
        ? inputfifo[(g_dukePredict.cursor - 1) & (MOVEFIFOSIZ - 1)][p] : *g_player[p].inputBits;
    int const side = !!(input.extbits & EXTBIT_STRAFELEFT) - !!(input.extbits & EXTBIT_STRAFERIGHT);
    bool const forward = !!(input.extbits & EXTBIT_MOVEFORWARD) != !!(input.extbits & EXTBIT_MOVEBACKWARD);
    double const ticks = elapsed * REALGAMETICSPERSEC / 1000.;
    double const shift = ticks * (side * m.lean < 0 ? 8 : 4);
    m.lean += clamp(24. * side - m.lean, -shift, shift);

    // Use the scripts' speed curve and the midpoint of their randomized
    // step length. Rendering must never consume the simulation RNG.
    int speed = 4 * clamp((int)sprite[i].xvel, 0, 136);
    if (speed > 96)
        speed -= 40;
    if (speed && (side || forward) && predictedPlayer.on_ground && ud.weaponsway)
    {
        double const limit = speed < 64 ? 1792. / 3. : 1792.;
        m.sway = clamp(m.sway, -limit, limit) + (m.reverse ? -speed : speed) * ticks;
        if (m.sway > limit) { m.sway = 2 * limit - m.sway; m.reverse = true; }
        if (m.sway < -limit) { m.sway = -2 * limit - m.sway; m.reverse = false; }
    }
    else
        m.sway *= exp(-elapsed / 50.);

    double const swing = m.sway / 150.;
    int const x = (int)lround(swing), y = klabs(x) * 2 / 3;
    int const lean = (int)lround(m.lean);
    set("weapon_sway2", (int)m.sway);
    set("weapon_xoffset2", x);
    set("gun_pos2", 64 - y);
    set("weapon_strafe", lean);

    // The base script rounds the sway twice and draws the result directly.
    // Keep its whole offsets for recoil, landing and weapon-specific states.
    // Put the lost fraction back at the script's final 16.16 draw scale.
    double const scale = 65536. * ud.weaponscale / 100.;
    double const dx = predictedPlayer.transporter_hold ? 0. : (m.lean - lean) / 2.;
    double const dy = predictedPlayer.transporter_hold ? 0. : (fabs(m.lean) * 2. / 3. - klabs(lean) * 2 / 3) / 2.;
    m.fraction.x = (int)lround((swing - x + dx) * scale);
    m.fraction.y = (int)lround((fabs(swing) * 2. / 3. - y + dy) * scale);
}

void Net_FuryDrawWeaponPosition(int32_t &x, int32_t &y)
{
    if (furyDrawing)
    {
        x += furyMotion.fraction.x;
        y += furyMotion.fraction.y;
    }
}

// After Net_SwapPredictedLinkedLists and Net_UsePredictedPointers.
void Net_BeginFuryDraw(void)
{
    if (!FURY || Net_PredictionOff() || furyDrawing || !originalPlayer)
        return;
    if (furyDrawView != myconnectindex)
        Net_ForgetFuryDraw();
    furyDrawView = myconnectindex;
    furyDrawing = true;
    Net_DrawWritesBegin();
    Net_DrawVarsBegin(true);

    // The game's player, seen from where the prediction has it.
    DukePlayer_t const &v = predictedPlayer;
    furyDrawPlayer = *originalPlayer;
    furyDrawPlayer.pos = v.pos; furyDrawPlayer.opos = v.opos; furyDrawPlayer.vel = v.vel;
    furyDrawPlayer.q16ang = v.q16ang; furyDrawPlayer.oq16ang = v.oq16ang; furyDrawPlayer.q16angvel = v.q16angvel;
    furyDrawPlayer.q16horiz = v.q16horiz; furyDrawPlayer.oq16horiz = v.oq16horiz;
    furyDrawPlayer.q16horizoff = v.q16horizoff; furyDrawPlayer.oq16horizoff = v.oq16horizoff;
    furyDrawPlayer.look_ang = v.look_ang; furyDrawPlayer.olook_ang = v.olook_ang;
    furyDrawPlayer.rotscrnang = v.rotscrnang; furyDrawPlayer.orotscrnang = v.orotscrnang;
    furyDrawPlayer.cursectnum = v.cursectnum;
    furyDrawPlayer.bobposx = v.bobposx; furyDrawPlayer.bobposy = v.bobposy;
    // Walking drives both the view and the gun. Using the last confirmed
    // sway here makes the gun start and stop a round trip after the view.
    furyDrawPlayer.bobcounter = v.bobcounter;
    furyDrawPlayer.weapon_sway = v.weapon_sway;
    furyDrawPlayer.pyoff = v.pyoff; furyDrawPlayer.opyoff = v.opyoff;
    furyDrawPlayer.truefz = v.truefz; furyDrawPlayer.truecz = v.truecz;
    furyDrawPlayer.on_ground = v.on_ground; furyDrawPlayer.spritebridge = v.spritebridge; furyDrawPlayer.sbs = v.sbs;
    furyDrawPlayer.jumping_counter = v.jumping_counter; furyDrawPlayer.jumping_toggle = v.jumping_toggle;
    furyDrawPlayer.falling_counter = v.falling_counter; furyDrawPlayer.hard_landing = v.hard_landing;
    bool const freshQuote = Net_FuryQuoteFresh(*originalPlayer);
    if (freshQuote)
        furyDrawQuoteKept = false;
    Net_DrawQuoteBegin(furyDrawPlayer, *originalPlayer);
    Net_FuryQuoteForList(furyDrawPlayer, freshQuote);
    g_player[myconnectindex].ps = &furyDrawPlayer;
}

// Before Net_SwapPredictedLinkedLists and Net_UseOriginalPointers.
void Net_EndFuryDraw(void)
{
    if (!furyDrawing)
        return;
    furyDrawing = false;
    Net_DrawWritesEnd();
    Net_DrawVarsEnd();
    Net_DrawQuoteEnd(furyDrawPlayer, *originalPlayer);
    g_player[myconnectindex].ps = &predictedPlayer;
}

// The picture of a player who is not predicted here: one watched in the match
// (K), or any in a demo. What the drawing code and the scripts' drawing events
// write (Ion Fury moves a dead player's eye, player.con) must not reach the
// game: the other computers do not draw this picture, and the demo was not
// recorded with it. The players, the sprites and the game variables are put
// back after it; what the drawing code keeps for itself stays in its copy, as
// above.
static bool watchDrawing;
static int watchView;
static DukePlayer_t watchPlayers[MAXPLAYERS];
static ActorData_t watchActors[MAXPLAYERS];
static spritetype watchSprites[MAXSPRITES];
static std::vector<std::pair<int16_t, intptr_t *>> watchActorVars;

void Net_BeginWatchDraw(int const view)
{
    if (furyDrawing || watchDrawing || (unsigned)view >= MAXPLAYERS || !g_player[view].ps)
        return;
    if (furyDrawView != view)
        Net_ForgetFuryDraw();
    furyDrawView = watchView = view;
    watchDrawing = true;
    for (int p = 0; p < MAXPLAYERS; p++)
        if (g_player[p].ps)
        {
            watchPlayers[p] = *g_player[p].ps;
            if ((unsigned)g_player[p].ps->i < MAXSPRITES)
                watchActors[p] = actor[g_player[p].ps->i];
        }
    Bmemcpy(watchSprites, sprite, sizeof(watchSprites));
    Net_DrawWritesBegin();
    Net_DrawVarsBegin(false);
    Net_DrawQuoteBegin(*g_player[view].ps, watchPlayers[view]);
    g_gvWatchJournal = g_gvActorJournal = true;
}

void Net_EndWatchDraw(void)
{
    if (!watchDrawing)
        return;
    watchDrawing = false;
    g_gvWatchJournal = g_gvActorJournal = false;
    for (auto const &v : watchActorVars)
    {
        Bfree(aGameVars[v.first].pValues);
        aGameVars[v.first].pValues = v.second;
    }
    watchActorVars.clear();
    Net_DrawWritesEnd();
    Net_DrawVarsEnd();
    Net_DrawQuoteEnd(*g_player[watchView].ps, watchPlayers[watchView]);
    Bmemcpy(sprite, watchSprites, sizeof(watchSprites));
    for (int p = 0; p < MAXPLAYERS; p++)
        if (g_player[p].ps)
        {
            *g_player[p].ps = watchPlayers[p];
            if ((unsigned)g_player[p].ps->i < MAXSPRITES)
                actor[g_player[p].ps->i] = watchActors[p];
        }
}

// A per-actor variable the drawing code is about to write: it gets a copy.
static void Net_WatchJournal(int const id)
{
    for (auto const &v : watchActorVars)
        if (v.first == id)
            return;
    auto &var = aGameVars[id];
    auto const copy = (intptr_t *)Xmalloc(sizeof(intptr_t) * MAXSPRITES);
    Bmemcpy(copy, var.pValues, sizeof(intptr_t) * MAXSPRITES);
    watchActorVars.emplace_back((int16_t)id, var.pValues);
    var.pValues = copy;
}

// A new game or player life starts with fresh local drawing state.
void Net_ForgetFuryDraw(void)
{
    furyRecoilWritten = false;
    furyRecoilTick = -1;
    furyMotion = {};
    Bmemset(furyDrawKeeps, 0, sizeof(furyDrawKeeps));
    for (int i = 0; i < MAXGAMEVARS; i++)
    {
        DO_FREE_AND_NULL(furyDraw_pValues[i]);
        DO_FREE_AND_NULL(furyDrawLast_pValues[i]);
        DO_FREE_AND_NULL(furyDrawStart_pValues[i]);
    }
}

void Net_SwapPredictedLinkedLists(void)
{
    swap_predicted_linked_list(spritesect);
    swap_predicted_linked_list(spritestat);
    std::swap(Numsprites, predicted_Numsprites);
    std::swap(tailspritefree, predicted_tailspritefree);

    for (int i = g_gameVarCount - 1; i >= 0; i--)
    {
        if (aGameVars[i].flags & (/*GAMEVAR_READONLY |*/ GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
            continue;

        if (!(aGameVars[i].flags & (GAMEVAR_PERPLAYER | GAMEVAR_PERACTOR)))
            std::swap(aGameVars[i].lValue, predicted_lValue[i]);
    }
}

void Net_DoPrediction(int state, int32_t endTick)
{
    if (Net_PredictionOff())
        return;

    // A packet can remove a predicted trigger and put it on a later
    // tick before the simulation advances. Extending the stale weapon
    // state fired both shots in a single pass. Rebuild just the interval
    // already predicted, then process genuinely new input normally.
    if (state == PREDICTSTATE_PROCESS && s_repredictTrigger &&
        g_dukePredict.cursor < min(endTick, g_player[myconnectindex].movefifoend))
        Net_RepredictKeepView(false);

    extern void G_StateLeakCheck(bool after, int kind, char const *tag);   // testing aid: NNB_STATELEAK
    G_StateLeakCheck(false, 2, state == PREDICTSTATE_CORRECT ? "correct" : "predict");
    struct LeakAfter { int s; ~LeakAfter() { G_StateLeakCheck(true, 2, s == PREDICTSTATE_CORRECT ? "correct" : "predict"); } } leakAfter{ state };

    oldnet_predicting = state;

    int16_t pSpriteNum = g_player[myconnectindex].ps->i;

    Net_UsePredictedPointers();

    // Backup data
    backupActor  = actor[pSpriteNum];
    backupSeed   = randomseed;
    backupRandom = g_random;

    // The projectile settings are the game's own, not a predicted copy, and
    // the player's scripts change them: Ion Fury's revolver takes its bullets'
    // random damage away while its recoil lasts and gives it back once the
    // recoil has gone, from the player's (predicted) variables. A predicted
    // shot could take it away on this computer only, and the game's random
    // numbers parted at the next hit.
    static ProjectileSettings backupProjectiles;
    Proj_SaveSettings(backupProjectiles);

    // Change to predicted sprite/actor
    sprite[pSpriteNum].cstat &= ~257;
    actor[pSpriteNum] = predicted_pActor;

    Net_SwapPredictedLinkedLists();

    // Process
    NNB_PredictAdvance(&g_dukePredict, min(endTick, g_player[myconnectindex].movefifoend), Net_ProcessPrediction);
    Net_CaptureAim(g_poseAim, g_dukePredict.cursor);
    // -------

    Net_SwapPredictedLinkedLists();

    // Save modifications to predicted actor
    predicted_pActor = actor[pSpriteNum];

    Net_UseOriginalPointers();

    // Restore from backup
    actor[pSpriteNum] = backupActor;

    randomseed = backupSeed;
    g_random   = backupRandom;
    Proj_RestoreSettings(backupProjectiles);

    oldnet_predicting = PREDICTSTATE_OFF;
}
