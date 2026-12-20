// The program that holds Shadow Warrior alone (the makefile's "voidsw").
//
// In the combined program the engine's entry point is the game selector
// (source/nnbuild/src/gameselect.cpp), which starts the chosen game and passes
// the engine's callbacks on to it. For that, this game's own copies carry the
// prefix "SW_". A program with Shadow Warrior alone has no selector, so here
// the engine's names lead straight to the game.
//
// The web build is such a program: the WebAssembly tools cannot join several
// games into one (docs/src/building/web.md). The makefile leaves this file out
// of the combined program.

#include "build.h"
#include "baselayer.h"
#include "nnbstandalone.h"

int32_t SW_app_main(int32_t argc, char const * const * argv);   // game.cpp
const char *SW_G_DefaultDefFile(void);                           // common.cpp
void SW_faketimerhandler(void);                                  // network.cpp

int app_main(int argc, char const * const * argv)
{
    return NNB_StandaloneMain(argc, argv, "sw", SW_app_main);
}

const char *G_DefaultDefFile(void)
{
    return SW_G_DefaultDefFile();
}

void faketimerhandler(void)
{
    SW_faketimerhandler();
}


// ---- What the combined program gets from the Duke Nukem 3D runtime -----------
//
// Shadow Warrior's code calls into two things that are part of the Duke
// runtime (source/nnbuild/src) and so are missing from a program that holds
// Shadow Warrior alone. Here they answer "there is none".

// Script mods (source/glue/nnbjs.h): no scripts are run.
#include "nnbjs.h"

void NNBJS_SetGenericMode(int) { }
void NNBJS_Init(void) { }
void NNBJS_Shutdown(void) { }
void NNBJS_RunFrame(int) { }
void NNBJS_DispatchCommands(void) { }
void NNBJS_SetServices(const nnbjs_services_t *) { }
int NNBJS_QueueServerCommand(int, const char *) { return 0; }
int NNBJS_IsServerCommandText(const char *text) { return NNBJS_ServerCommandSyntax(text); } // a player without scripts still sends "!cmd" to the host
void NNBJS_FireChat(const char *, int, const char *) { }

// Playing Duke Nukem 3D's levels, enemies and items inside Shadow Warrior
// (the NNB_DukeAI_* bridge, declared where it is used in game.cpp). That mode
// starts from the game selector's options and needs Duke's data and code, so
// it cannot be reached here; every question about Duke gets the answer the
// combined program gives when no Duke data is loaded.
extern "C"
{
int NNB_DukeAI_BeginLevel(int) { return 0; }
void NNB_DukeAI_WriteState(void (*)(void const *, size_t, void *), void *) { }
int NNB_DukeAI_ReadState(int (*)(void *, size_t, void *), void *) { return 0; }
int NNB_DukeAI_SpawnMapActor(int) { return 0; }
void NNB_DukeAI_RunTic(void) { }
void NNB_DukeAI_SetPlayerCount(int) { }
void NNB_DukeAI_ForgetPlayer(int) { }
void NNB_DukeAI_SetPlayer(int, int, int32_t, int32_t, int32_t, int32_t, int16_t) { }
void NNB_DukeAI_SetPlayerUseKey(int, int) { }
void NNB_DukeAI_SetPlayerFireKey(int, int) { }
void NNB_DukeAI_SetPlayerHealth(int, int) { }
void NNB_DukeAI_SetPlayerHoriz(int, int32_t) { }
int NNB_DukeAI_SomethingOnPlayer(int) { return -1; }
int NNB_DukeAI_TakePlayerDamageFor(int) { return 0; }
int NNB_DukeAI_TakeEarthquake(void) { return 0; }
void NNB_DukeAI_BeginPlayerSprite(int) { }
int NNB_DukeAI_PlayerStatnum(void) { return 0; }
int NNB_DukeAI_PlayerTileNumber(void) { return 0; }

int NNB_DukeAI_IsEnemyTile(int) { return 0; }
int NNB_DukeAI_IsAdoptableTile(int) { return 0; }
int NNB_DukeAI_HasActorCode(int) { return 0; }
int NNB_DukeAI_ActorDrawsOffsetFrames(int) { return 0; }
int NNB_DukeAI_TileIsTripmine(int) { return 0; }
int NNB_DukeAI_TileIsLaserLine(int) { return 0; }
int NNB_DukeAI_TileIsFireExt(int) { return 0; }
int NNB_DukeAI_MirrorTile(void) { return 0; }
int NNB_DukeAI_MapSpriteSolidBits(int, int, int) { return 0; }
int NNB_DukeAI_MapSpriteSpawnLotag(int, int mapLotag) { return mapLotag; }

int NNB_DukeAI_SpriteIsAlive(int) { return 0; }
int NNB_DukeAI_SpriteIsEnemy(int) { return 0; }
int NNB_DukeAI_SpriteIsNoShade(int) { return 0; }
int NNB_DukeAI_SpriteHealth(int) { return 0; }
int NNB_DukeAI_ShotCount(void) { return 0; }
void NNB_DukeAI_DamageActor(int, int, int, int, int) { }
void NNB_DukeAI_QueueMapObjectDamage(int, int, int, int, int, int, int) { }
int NNB_DukeAI_DisplayPicnum(int, int32_t, int32_t, int32_t, uint16_t *, int *viewtypeStep)
{
    if (viewtypeStep) *viewtypeStep = 0;
    return -1;
}

void NNB_DukeAI_ActorState(int, int *outStat, int *outAction, int *outMove, int *outCurFrame, int *outStayput)
{
    if (outStat) *outStat = 0;
    if (outAction) *outAction = 0;
    if (outMove) *outMove = 0;
    if (outCurFrame) *outCurFrame = 0;
    if (outStayput) *outStayput = 0;
}
void NNB_DukeAI_WatchSprite(int) { }
void NNB_DukeAI_WatchedState(int *outStat, int *outXvel, int *outZvel, int *outCurFrame, int *outHitag)
{
    if (outStat) *outStat = 0;
    if (outXvel) *outXvel = 0;
    if (outZvel) *outZvel = 0;
    if (outCurFrame) *outCurFrame = 0;
    if (outHitag) *outHitag = 0;
}
void NNB_DukeAI_WatchedPos(int *outX, int *outY, int *outZ, int *outAng, int *outAction, int *outMove)
{
    if (outX) *outX = 0;
    if (outY) *outY = 0;
    if (outZ) *outZ = 0;
    if (outAng) *outAng = 0;
    if (outAction) *outAction = 0;
    if (outMove) *outMove = 0;
}
int NNB_DukeAI_WatchedFloorDist(void) { return 0; }
int NNB_DukeAI_WatchedPicnum(void) { return 0; }

char const *NNB_DukeAI_SoundFilename(int) { return NULL; }
int NNB_DukeAI_HighestSoundIndex(void) { return 0; }
int NNB_DukeAI_DrinkingSound(void) { return -1; }
int NNB_DukeAI_MonitorSound(void) { return -1; }
int NNB_DukeAI_WaterSound(void) { return -1; }
int NNB_DukeAI_UrinateSound(void) { return -1; }
int NNB_DukeAI_FlushSound(void) { return -1; }
int NNB_DukeAI_PissReliefSound(void) { return -1; }
void NNB_DukeAI_SetSoundHook(int (*)(int soundNum, int spriteNum)) { }
void NNB_DukeAI_SetSoundCheckHook(int (*)(int soundNum, int spriteNum)) { }
void NNB_DukeAI_SetMapTriggerHook(void (*)(int hitag)) { }
void NNB_DukeAI_SetRadiusDamageHook(void (*)(int spriteNum, int x, int y, int z, int sectnum, int radius, int damage)) { }

int NNB_DukeAI_PlayerSkinCount(void) { return 0; }
char const *NNB_DukeAI_PlayerSkinName(int) { return ""; }
int NNB_DukeAI_PlayerSkinUsable(int) { return 0; }
int NNB_DukeAI_PlayerSkinTile(int, int, int, int) { return -1; }

int NNB_DukeAI_VolumeCount(void) { return 0; }
char const *NNB_DukeAI_VolumeName(int) { return NULL; }
int NNB_DukeAI_MaxLevelsPerVolume(void) { return 0; }
int NNB_DukeAI_LevelInfo(int, int, char const **, char const **, char const **, int *, int *) { return 0; }
}
