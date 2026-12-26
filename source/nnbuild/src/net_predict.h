#ifndef NET_PREDICT_H
#define NET_PREDICT_H

#include "build.h"
#include "player.h"

#ifdef NET_PREDICT_CPP_
#define NET_PREDICT_EXTERN
#else
#define NET_PREDICT_EXTERN extern
#endif

enum
{
    PREDICTSTATE_OFF     = 0,
    PREDICTSTATE_PROCESS = 1,
    PREDICTSTATE_CORRECT = 2,
};

// Set in oldnet_predictcontext in unpredictable functions.
#define NOT_PREDICTABLE -1

#define CREATE_PREDICTED_LINKED_LIST(name)     \
    decltype(head##name) predicted_head##name; \
    decltype(prev##name) predicted_prev##name; \
    decltype(next##name) predicted_next##name

#define swap_predicted_linked_list(name) \
    std::swap(head##name, predicted_head##name), std::swap(prev##name, predicted_prev##name), std::swap(next##name, predicted_next##name)

#define reset_predicted_linked_list(name)                                                                                                           \
    memcpy(predicted_head##name, head##name, sizeof(predicted_head##name)), memcpy(predicted_prev##name, prev##name, sizeof(predicted_prev##name)), \
    memcpy(predicted_next##name, next##name, sizeof(predicted_next##name))

// Variable Externs
extern int32_t oldnet_predictcontext;  // Must set to player number on code branches that are able to predict sounds and other effects.

NET_PREDICT_EXTERN int32_t oldnet_predicting;  // Check if oldnet_predicting is non-zero and return in code branches you want to avoid going into during prediction.
// The count of predicted ticks, the record of where each put the player and
// the check are the ones every game shares (glue/nnbpredict.h); its cursor is
// the tick being predicted.
#include "nnbpredict.h"
NET_PREDICT_EXTERN nnb_predict_t g_dukePredict;

NET_PREDICT_EXTERN DukePlayer_t *originalPlayer;
NET_PREDICT_EXTERN DukePlayer_t  predictedPlayer;

NET_PREDICT_EXTERN spritetype predicted_sprite[MAXSPRITES];
NET_PREDICT_EXTERN spritetype *original_sprite;

NET_PREDICT_EXTERN ActorData_t predicted_pActor;

NET_PREDICT_EXTERN intptr_t *original_pValues[MAXGAMEVARS];
NET_PREDICT_EXTERN intptr_t *predicted_pValues[MAXGAMEVARS];
NET_PREDICT_EXTERN intptr_t  predicted_lValue[MAXGAMEVARS];

// Functions
void Net_InitializeStructPointers(void);
void Net_CorrectPrediction(void);
void Net_PostponeTrigger(int32_t tick);
void Net_InitializePrediction(void);
void Net_InitializePredictionKeepView(void);   // A streamed state or a player joining the running match.
int Net_CameraRatio(int ratio);
struct nnb_contact_t G_PlayerViewContact(int index);
fix16_t Net_InputHeading(void);
void Net_EaseCamera(vec3_t &pos, int16_t &sectnum, fix16_t &ang, fix16_t &horiz);
void Net_SwapPredictedLinkedLists(void);
void Net_DoPrediction(int state, int32_t endTick = INT32_MAX);
void Net_UsePredictedPointers(void);
void Net_UseOriginalPointers(void);
void Net_BeginFuryDraw(void);
void Net_FuryWeaponOffsets(bool smooth);
void Net_FuryDrawWeaponPosition(int32_t &x, int32_t &y);
void Net_EndFuryDraw(void);
void Net_ForgetFuryDraw(void);
void Net_BeginWatchDraw(int view);             // NNBuild: a picture of a player not predicted here: it changes nothing
void Net_EndWatchDraw(void);
extern int g_furyRecoilVar;
void Net_FuryRecoilWritten(void);

enum class NetEffect : uint8_t { Sound, WeaponFlash, ScriptFlash, ProjectileFlash, WaterChange };
bool Net_CanPresentEffect(NetEffect effect, int source, int detail);
void Net_EffectPresented(NetEffect effect, int source, int detail);
void Net_ResetEffects(void);
// The player as this computer's status bar shows it (net_predict.cpp): for
// this player, the match's with its choice of item as the prediction has it.
DukePlayer_t *Net_HudPlayer(int snum, DukePlayer_t *buf);

// Returns true if we're in a valid predictable state and context for the local player.
// Predictable sounds and display events for the local player come from prediction.
extern int g_nnbAhead;   // the match run ahead (glue/nnbahead.h): nothing of it is heard or seen as it runs
static inline bool Net_InPredictableState(int32_t spriteNum = -1)
{
    if (g_nnbAhead)
        return false;
    if (numplayers > 1)
    {
        auto const p = g_player[myconnectindex].ps;
        // Do not predict during correction phase, lest we annihilate our ears/eyes.
        if (oldnet_predicting == PREDICTSTATE_CORRECT)
            return false;

        // Predictable state, but we're not predicting, so block.
        if ((oldnet_predictcontext == myconnectindex) && (spriteNum == -1 || spriteNum == p->i) && (oldnet_predicting == PREDICTSTATE_OFF))
            return false;
    }

    return true;
}

// Template trickery

// [JM] Taken from this tutorial: https://github.com/isocpp/CppCoreGuidelines/blob/master/CppCoreGuidelines.md#e19-use-a-final_action-object-to-express-cleanup-if-no-suitable-resource-handle-is-available
//      Uses a struct's destructor as a clever way of performing an action when a function returns or the current scope is left.
template <typename A> struct final_action
{  // slightly simplified
    A act;
    final_action(A a) : act { a }
    {
    }
    ~final_action()
    {
        act();
    }
};

template <typename A> final_action<A> finally(A act)  // deduce action type
{
    return final_action<A> { act };
}

// Put at the highest point of predictable code branches.
#define SET_PREDICTION_CONTEXT(playerNum)                  \
    oldnet_predictcontext = playerNum;                     \
    auto onexit           = finally(                       \
    [&]                                          \
    {                                            \
        oldnet_predictcontext = NOT_PREDICTABLE; \
    })

// Put at the start of functions that cannot be predicted.
// Returns immediately if predicting. Automatically handles reverting to old context value on any return.
// Follow up with a value in parenthesis to return desired value when bailing during prediction. Eg: UNPREDICTABLE_FUNCTION(0);
#define UNPREDICTABLE_FUNCTION                            \
    auto const pcontext_old = oldnet_predictcontext;      \
    oldnet_predictcontext   = NOT_PREDICTABLE;            \
    auto onexit             = finally(                    \
    [&]                                       \
    {                                         \
        oldnet_predictcontext = pcontext_old; \
    });                                       \
    if (oldnet_predicting)                                \
    return

#endif
