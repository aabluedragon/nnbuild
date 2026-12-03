#define NET_PREDICT_CPP_

#include <vector>
#include "duke3d.h"
#include "oldnet.h"
#include "net_predict.h"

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
    return numplayers < 2 || g_forceHeadless;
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
        P_ProcessInput(myconnectindex);
        G_MovePlayerSprite(myconnectindex);
    }

    *g_player[myconnectindex].inputBits = backupInput;

    Net_PredictWhere(&predictedPlayer, at);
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
static intptr_t *s_actorCopy[MAXGAMEVARS];      // the prediction's copy of a variable
static uint8_t   s_actorCopyLive[MAXGAMEVARS];  // that copy holds this tick's prediction
static std::vector<int16_t> s_actorCopied;      // variables copied this tick

void Gv_JournalActor(int const id, int const)
{
    if ((unsigned)id >= MAXGAMEVARS || s_actorCopyLive[id])
        return;
    auto &var = aGameVars[id];
    if (var.flags & (GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK))
        return;   // never kept apart from the game (Net_UsePredictedPointers)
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

static void Net_ResetPredictionData(void)
{
    DukePlayer_t *p  = g_player[myconnectindex].ps;
    predictedPlayer  = *p;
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
    auto oq16ang      = predictedPlayer.oq16ang;
    auto oq16horiz    = predictedPlayer.oq16horiz;
    auto oq16horizoff = predictedPlayer.oq16horizoff;
    auto opos         = predictedPlayer.opos;
    auto orotscrnang  = predictedPlayer.orotscrnang;
    auto olook_ang    = predictedPlayer.olook_ang;
    auto scream_voice = predictedPlayer.scream_voice;

    // The copy holds more than the player (sprites, game variables), so it
    // always starts again from the game.
    nnb_predictat_t actual;
    Net_PredictWhere(p, &actual);
    NNB_PredictCheck(&g_dukePredict, movefifoplc, &actual, true);
    { double const r0 = timerGetFractionalTicks(); Net_ResetPredictionData(); g_predictResetMs += timerGetFractionalTicks() - r0; }
    Net_DoPrediction(PREDICTSTATE_CORRECT);

    // Annoying Hacks to stop clobbering. Will need to figure out better ways to fix these.
    // If that's even possible given this mess. May just be the poison we need.
    predictedPlayer.scream_voice = scream_voice;

    // Check if pos is different from opos, if so, restore predicted opos.
    // This is to prevent jitter from moving sectors & corrected mispredictions,
    // while preventing teleports from being interp'd.
    if (p->opos != p->pos)
        predictedPlayer.opos = opos;

    if (p->oq16ang != p->q16ang)
        predictedPlayer.oq16ang = oq16ang;

    if (p->oq16horiz != p->q16horiz)
        predictedPlayer.oq16horiz = oq16horiz;

    if (p->oq16horizoff != p->q16horizoff)
        predictedPlayer.oq16horizoff = oq16horizoff;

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
void        Net_InitializePrediction(void)
{
    if (Net_PredictionOff() || (g_player[myconnectindex].ps == NULL))
        return;

    if (using_predicted_pointers)
        OSD_Printf("^02Prediction Code Error! Tried to init prediction while currently using predicted pointers!\n");

    originalPlayer        = g_player[myconnectindex].ps;
    Net_ForgetFuryDraw();
    oldnet_predictcontext = NOT_PREDICTABLE;  // Must be initialized to NOT_PREDICTABLE.
    Net_InitializeGameVarPointers();
    Net_UseOriginalPointers();
    Net_ResetPredictionData();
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

// NNBuild: Ion Fury draws from the game's own state, the prediction only moves the view.
// Its player script (the APLAYER actor: most of the weapon logic, press_alt
// and the like counting down) is not run by the prediction, so the predicted
// weapon ran on without it (the baton held at frames 51/52 instead of 48/49).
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

static bool Net_FuryDrawVar(int i)
{
    return !(aGameVars[i].flags & (GAMEVAR_SPECIAL | GAMEVAR_NOMULTI | GAMEVAR_PTR_MASK));
}

// After Net_SwapPredictedLinkedLists and Net_UsePredictedPointers.
void Net_BeginFuryDraw(void)
{
    if (!FURY || Net_PredictionOff() || furyDrawing || !originalPlayer)
        return;
    furyDrawing = true;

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
                intptr_t const game = original_pValues[i][p];
                if (!(furyDrawKeeps[i] & 2) || game != furyDrawLast_pValues[i][p])
                    furyDraw_pValues[i][p] = game;
                furyDrawLast_pValues[i][p] = game;
            }
            Bmemcpy(furyDrawStart_pValues[i], furyDraw_pValues[i], sizeof(intptr_t) * MAXPLAYERS);
            var.pValues = furyDraw_pValues[i];
        }
        else
        {
            intptr_t const game = predicted_lValue[i];  // swapped: the game's value is there now
            if (!(furyDrawKeeps[i] & 1) || game != furyDrawLast_lValue[i])
                furyDraw_lValue[i] = game;
            furyDrawLast_lValue[i] = game;
            furyDrawStart_lValue[i] = furyDraw_lValue[i];
            furySaved_lValue[i] = var.lValue;
            var.lValue = furyDraw_lValue[i];
        }
    }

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
    furyDrawPlayer.pyoff = v.pyoff; furyDrawPlayer.opyoff = v.opyoff;
    furyDrawPlayer.truefz = v.truefz; furyDrawPlayer.truecz = v.truecz;
    furyDrawPlayer.on_ground = v.on_ground; furyDrawPlayer.spritebridge = v.spritebridge; furyDrawPlayer.sbs = v.sbs;
    furyDrawPlayer.jumping_counter = v.jumping_counter; furyDrawPlayer.jumping_toggle = v.jumping_toggle;
    furyDrawPlayer.falling_counter = v.falling_counter; furyDrawPlayer.hard_landing = v.hard_landing;
    g_player[myconnectindex].ps = &furyDrawPlayer;
}

// Before Net_SwapPredictedLinkedLists and Net_UseOriginalPointers.
void Net_EndFuryDraw(void)
{
    if (!furyDrawing)
        return;
    furyDrawing = false;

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
            var.pValues = predicted_pValues[i];
        }
        else
        {
            furyDraw_lValue[i] = var.lValue;
            if (furyDraw_lValue[i] != furyDrawStart_lValue[i])
                furyDrawKeeps[i] |= 1;
            var.lValue = furySaved_lValue[i];
        }
    }
    g_player[myconnectindex].ps = &predictedPlayer;
}

// The variables are made again (a new game, a loaded game): start again.
void Net_ForgetFuryDraw(void)
{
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

void Net_DoPrediction(int state)
{
    if (Net_PredictionOff())
        return;

    oldnet_predicting = state;

    int16_t pSpriteNum = g_player[myconnectindex].ps->i;

    Net_UsePredictedPointers();

    // Backup data
    backupActor  = actor[pSpriteNum];
    backupSeed   = randomseed;
    backupRandom = g_random;

    // Change to predicted sprite/actor
    sprite[pSpriteNum].cstat &= ~257;
    actor[pSpriteNum] = predicted_pActor;

    Net_SwapPredictedLinkedLists();

    // Process
    NNB_PredictAdvance(&g_dukePredict, g_player[myconnectindex].movefifoend, Net_ProcessPrediction);
    // -------

    Net_SwapPredictedLinkedLists();

    // Save modifications to predicted actor
    predicted_pActor = actor[pSpriteNum];

    Net_UseOriginalPointers();

    // Restore from backup
    actor[pSpriteNum] = backupActor;

    randomseed = backupSeed;
    g_random   = backupRandom;

    oldnet_predicting = PREDICTSTATE_OFF;
}