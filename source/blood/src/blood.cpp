//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 Nuke.YKT

This file is part of NBlood.

NBlood is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------
#include "build.h"
#include "mmulti.h"
#include "compat.h"
#include "renderlayer.h"
#include "crc32.h"
#include "vfs.h"
#include "fx_man.h"
#include "common.h"
#include "common_game.h"
#include "gamedefs.h"

#include "ai.h"
#include "asound.h"
#include "db.h"
#include "blood.h"
#include "chatpipe.h"
#include "choke.h"
#include "config.h"
#include "controls.h"
#include "credits.h"
#include "demo.h"
#include "matchdemo.h"
#include "dude.h"
#include "endgame.h"
#include "eventq.h"
#include "fire.h"
#include "fx.h"
#include "gib.h"
#include "getopt.h"
#include "globals.h"
#include "gui.h"
#include "levels.h"
#include "loadsave.h"
#include "menu.h"
#include "nnbskin.h"
#include "nnbimport.h"
#include "mirrors.h"
#include "music.h"
#include "nnbjs.h"
#include "nnbstreamtiming.h"
#include "nnbtickinput.h"
#include "nnbloadprogress.h"
#include "nnbloadui.h"
#include "nnbxfer.h"
#include "network.h"
#include "nnbbots.h"
#include "nnbround.h"
#include "netargs.h"   // NNBuild: unified multiplayer flag help text
#include "osdcmds.h"
#include "replace.h"
#include "resource.h"
#include "qheap.h"
#include "screen.h"
#include "sectorfx.h"
#include "seq.h"
#include "sfx.h"
#include "sound.h"
#include "tile.h"
#include "trig.h"
#include "triggers.h"
#include "view.h"
#include "nnbzeroping.h"
#include "warp.h"
#include "weapon.h"
#include "weather.h"
#include "nnbsynccheck.h"   // NNBuild: the desync check every game uses (its test switch)
#ifdef NOONE_EXTENSIONS
#include "nnexts.h"
#endif

#ifdef _WIN32
# include <shellapi.h>
# include "winbits.h"
#else
# ifndef GEKKO
#  include <sys/ioctl.h>
# endif
#endif /* _WIN32 */

const char* AppProperName = APPNAME;
const char* AppTechnicalName = APPBASENAME;

char SetupFilename[BMAX_PATH] = SETUPFILENAME;
int32_t gNoSetup = 0, gCommandSetup = 0;
static char const *gStartupCommands[16];   // -cmd
static int gNumStartupCommands;

INPUT_MODE gInputMode;

#ifdef USE_QHEAP
unsigned int nMaxAlloc = 0x4000000;
#endif

bool bCustomName = false;
char bAddUserMap = false;
char bUseInternalMap = false, bUseInternalE = 0, bUseInternalL = 0;
bool bNoDemo = false;
bool bQuickNetStart = false;
bool bQuickStart = false;
bool bNoAutoLoad = false;

int gMusicPrevLoadedEpisode = -1;
int gMusicPrevLoadedLevel = -1;

char gUserMapFilename[BMAX_PATH];
char gPName[MAXPLAYERNAME];

short BloodVersion = 0x115;

int gNetPlayers;

char *pUserTiles = NULL;
char *pUserSoundRFF = NULL;
char *pUserRFF = NULL;

static void BloodCrossplaySanitizePlainBuildMap(void)
{
    for (int i = 0; i < numsectors; i++)
        sector[i].extra = -1;

    for (int i = 0; i < numwalls; i++)
        wall[i].extra = -1;

    for (int i = 0; i < kMaxSprites; i++)
    {
        spritetype * const pSprite = &sprite[i];
        pSprite->extra = -1;

        if ((unsigned)pSprite->statnum >= (unsigned)kMaxStatus)
            continue;

        pSprite->type = 0;
        pSprite->inittype = 0;
        pSprite->flags = 0;

        if (pSprite->statnum != kStatDecoration)
            ChangeSpriteStat(i, kStatDecoration);
    }
}

static int BloodCrossplayMapNameHasExtension(char const *mapName)
{
    char const *base = mapName;
    if (char const *slash = Bstrrchr(mapName, '/'))
        base = slash + 1;
    if (char const *slash = Bstrrchr(base, '\\'))
        base = slash + 1;
    return Bstrchr(base, '.') != NULL;
}

static int BloodCrossplayLoadPlainBuildMap(char const *mapName, vec3_t *startPos, int16_t *startAng, int16_t *startSector, char *resolvedMapName, size_t resolvedMapNameSize)
{
    Bstrncpyz(resolvedMapName, mapName, resolvedMapNameSize);
    int loadStatus = engineLoadBoardNative(resolvedMapName, 0, startPos, startAng, startSector);

    if (loadStatus < 0 && !BloodCrossplayMapNameHasExtension(mapName))
    {
        Bsnprintf(resolvedMapName, resolvedMapNameSize, "%s.MAP", mapName);
        loadStatus = engineLoadBoardNative(resolvedMapName, 0, startPos, startAng, startSector);
    }

    return loadStatus;
}

// The art a map of another game is drawn with. For a demo of one: the state it
// begins with has the numbers the tiles get here.
void G_LoadLevelArt(const char *pzLevel)
{
    char zMap[BMAX_PATH];
    vec3_t pos;
    int16_t nAng, nSector;
    NNB_ClearSkinBodies();
    artCrossplayResetLevel();
    dbInit();
    if (BloodCrossplayLoadPlainBuildMap(pzLevel, &pos, &nAng, &nSector, zMap, sizeof(zMap)) < 0)
        return;
    artCrossplayCaptureMapSprites();
    artCrossplayPrepareForeignMapArt(zMap);
    artCrossplayApplyMapTileRemap();
}

double g_gameUpdateTime, g_gameUpdateAndDrawTime;
double g_gameUpdateAvgTime = 0.001;

int gSaveGameNum;
bool gQuitGame;
int gQuitRequest;
bool gPaused;
bool gSaveGameActive;
int gCacheMiss;

int gMenuPicnum = 2518; // default menu picnum
char gMenuColor = 0;
int gStatsPicnum = kLoadScreen;
char gStatsColor = 0;

char gGameTitle[32] = "BLOOD";

char bVanilla = 0;
char bDemoState = 0;

bool gNetPortOverride = false;
char gNetMapOverride[BMAX_PATH] = "";
bool gNetRetry = false;
int32_t gChatPipeUse = false;   // a CVAR_BOOL is 32-bit (net_chatpipe)

int gMultiModeInit = -1;
int gMultiScoreLimit = -1;
int gMultiTimeLimit = -1;
bool gMultiModeNoExit = false;
bool gMultiModeNoFlag = false;
int gMultiEpisodeInit = -1;
int gMultiLevelInit = -1;
int gMultiDiffInit = -1;
int gMultiMonsters = -1;
int gMultiWeapons = -1;
int gMultiItems = -1;
int gMultiSpawnLocation = -1;
int gMultiSpawnProtection = -1;
int gMultiSpawnWeapon = -1;   // NNBuild: -mp_spawnweap
int gMultiSecondWind = -1;
bool gMultiChaseView = false;
bool gMultiHolstering = false;
bool gMultiSpectating = false;

enum gametokens
{
    T_INCLUDE = 0,
    T_INTERFACE = 0,
    T_LOADGRP = 1,
    T_MODE = 1,
    T_CACHESIZE = 2,
    T_ALLOW = 2,
    T_NOAUTOLOAD,
    T_INCLUDEDEFAULT,
    T_MUSIC,
    T_SOUND,
    T_FILE,
    //T_CUTSCENE,
    //T_ANIMSOUNDS,
    //T_NOFLOORPALRANGE,
    T_ID,
    T_MINPITCH,
    T_MAXPITCH,
    T_PRIORITY,
    T_TYPE,
    T_DISTANCE,
    T_VOLUME,
    T_DELAY,
    T_RENAMEFILE,
    T_GLOBALGAMEFLAGS,
    T_ASPECT,
    T_FORCEFILTER,
    T_FORCENOFILTER,
    T_TEXTUREFILTER,
    T_RFFDEFINEID,
    T_TILEFROMTEXTURE,
    T_IFCRC, T_IFMATCH, T_CRC32,
    T_SIZE,
    T_SURFACE,
    T_VOXEL,
    T_VIEW,
    T_SHADE,
};

int blood_globalflags;

void app_crashhandler(void)
{
    // NUKE-TODO:
}

extern "C" void M32RunScript(const char* s);
void M32RunScript(const char *s)
{
    UNREFERENCED_PARAMETER(s);
}

void ShutDown(void)
{
    if (!in3dmode())
        return;
    NNBJS_Shutdown();   // NNBuild: fire "shutdown" and close the script runtime
    CONFIG_WriteSetup(0);
    netDeinitialize();
    sndTerm();
    sfxTerm();
    scrUnInit();
    CONTROL_Shutdown();
    KB_Shutdown();
    OSD_Cleanup();
    // PORT_TODO: Check argument
    if (syncstate)
        printf("A packet was lost! (syncstate)\n");
    for (int i = 0; i < kMaxLoadSaveSlot; i++)
    {
        if (gSaveGamePic[i])
            Resource::Free(gSaveGamePic[i]);
    }
    DO_FREE_AND_NULL(pUserTiles);
    DO_FREE_AND_NULL(pUserSoundRFF);
    DO_FREE_AND_NULL(pUserRFF);
}

void QuitGame(void)
{
    ShutDown();
    exit(0);
}

void PrecacheDude(spritetype *pSprite)
{
    DUDEINFO *pDudeInfo = getDudeInfo(pSprite->type);
    seqPrecacheId(pDudeInfo->seqStartID);
    seqPrecacheId(pDudeInfo->seqStartID+5);
    seqPrecacheId(pDudeInfo->seqStartID+1);
    seqPrecacheId(pDudeInfo->seqStartID+2);
    switch (pSprite->type)
    {
    case kDudeCultistTommy:
    case kDudeCultistTommyProne:
    case kDudeCultistShotgun:
    case kDudeCultistShotgunProne:
    case kDudeCultistTesla:
    case kDudeCultistTNT:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        seqPrecacheId(pDudeInfo->seqStartID+9);
        seqPrecacheId(pDudeInfo->seqStartID+13);
        seqPrecacheId(pDudeInfo->seqStartID+14);
        seqPrecacheId(pDudeInfo->seqStartID+15);
        // Cultist falling tiles
        for (int i = 0; i < 5; i++)
        {
            tilePrecacheTile(2890+i, 0);
            tilePrecacheTile(2895+i, 0);
            tilePrecacheTile(2900+i, 0);
        }
        break;
    case kDudeZombieButcher:
    case kDudeGillBeast:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        seqPrecacheId(pDudeInfo->seqStartID+9);
        seqPrecacheId(pDudeInfo->seqStartID+10);
        seqPrecacheId(pDudeInfo->seqStartID+11);
        break;
    case kDudeGargoyleStatueFlesh:
    case kDudeGargoyleStatueStone:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+6);
        fallthrough__;
    case kDudeGargoyleFlesh:
    case kDudeGargoyleStone:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        seqPrecacheId(pDudeInfo->seqStartID+9);
        break;
    case kDudePhantasm:
    case kDudeHellHound:
    case kDudeSpiderBrown:
    case kDudeSpiderRed:
    case kDudeSpiderBlack:
    case kDudeTchernobog:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        break;
    case kDudeSpiderMother:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        pDudeInfo = getDudeInfo(kDudeSpiderBrown);
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        pDudeInfo = getDudeInfo(kDudeSpiderRed);
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        break;
    case kDudeCerberusTwoHead:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        fallthrough__;
    case kDudeHand:
    case kDudeBoneEel:
    case kDudeBat:
    case kDudeRat:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        break;
    case kDudeCultistBeast:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        break;
    case kDudeZombieAxeBuried:
        seqPrecacheId(pDudeInfo->seqStartID+12);
        seqPrecacheId(pDudeInfo->seqStartID+9);
        fallthrough__;
    case kDudeZombieAxeLaying:
        seqPrecacheId(pDudeInfo->seqStartID+10);
        fallthrough__;
    case kDudeZombieAxeNormal:
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        seqPrecacheId(pDudeInfo->seqStartID+11);
        seqPrecacheId(pDudeInfo->seqStartID+13);
        seqPrecacheId(pDudeInfo->seqStartID+14);
        break;
    }
}

void PrecacheThing(spritetype *pSprite) {
    switch (pSprite->type) {
        case kThingGlassWindow: // worthless...
        case kThingFluorescent:
            seqPrecacheId(12);
            break;
        case kThingSpiderWeb:
            seqPrecacheId(15);
            break;
        case kThingMetalGrate:
            seqPrecacheId(21);
            break;
        case kThingFlammableTree:
            seqPrecacheId(25);
            seqPrecacheId(26);
            break;
        case kTrapMachinegun:
            seqPrecacheId(38);
            seqPrecacheId(40);
            seqPrecacheId(28);
            break;
        case kThingObjectGib:
        //case kThingObjectExplode: weird that only gib object is precached and this one is not
            break;
    }
    tilePrecacheTile(pSprite->picnum);
}

void PreloadTiles(void)
{
    nPrecacheCount = 0;
    int skyTile = -1;
    memset(gotpic,0,sizeof(gotpic));
    // Fonts
    for (int i = 0; i < kFontNum; i++)
    {
        for (int j = 0; j < 96; j++)
        {
            tilePrecacheTile(gFont[i].tile + j, 0);
        }
    }
    for (int i = 0; i < numsectors; i++)
    {
        tilePrecacheTile(sector[i].floorpicnum, 0);
        tilePrecacheTile(sector[i].ceilingpicnum, 0);
        if ((sector[i].ceilingstat&1) != 0 && skyTile == -1)
            skyTile = sector[i].ceilingpicnum;
    }
    for (int i = 0; i < numwalls; i++)
    {
        tilePrecacheTile(wall[i].picnum, 0);
        if (wall[i].overpicnum >= 0)
            tilePrecacheTile(wall[i].overpicnum, 0);
    }
    for (int i = 0; i < kMaxSprites; i++)
    {
        if (sprite[i].statnum < kMaxStatus)
        {
            spritetype *pSprite = &sprite[i];
            switch (pSprite->statnum)
            {
            case kStatDude:
                PrecacheDude(pSprite);
                break;
            case kStatThing:
                PrecacheThing(pSprite);
                break;
            default:
                tilePrecacheTile(pSprite->picnum);
                break;
            }
        }
    }

    // Precache common SEQs
    for (int i = 0; i < 100; i++)
    {
        seqPrecacheId(i);
    }

    tilePrecacheTile(1147); // water drip
    tilePrecacheTile(1160); // blood drip

    // Player SEQs
    seqPrecacheId(dudeInfo[31].seqStartID+6);
    seqPrecacheId(dudeInfo[31].seqStartID+7);
    seqPrecacheId(dudeInfo[31].seqStartID+8);
    seqPrecacheId(dudeInfo[31].seqStartID+9);
    seqPrecacheId(dudeInfo[31].seqStartID+10);
    seqPrecacheId(dudeInfo[31].seqStartID+14);
    seqPrecacheId(dudeInfo[31].seqStartID+15);
    seqPrecacheId(dudeInfo[31].seqStartID+12);
    seqPrecacheId(dudeInfo[31].seqStartID+16);
    seqPrecacheId(dudeInfo[31].seqStartID+17);
    seqPrecacheId(dudeInfo[31].seqStartID+18);

    // Player cultist model for bloodbath
    if (gGameOptions.nGameType != kGameTypeSinglePlayer)
    {
        DUDEINFO *pDudeInfo = getDudeInfo(kDudeCultistTommy);
        seqPrecacheId(pDudeInfo->seqStartID);
        seqPrecacheId(pDudeInfo->seqStartID+5);
        seqPrecacheId(pDudeInfo->seqStartID+1);
        seqPrecacheId(pDudeInfo->seqStartID+2);
        seqPrecacheId(pDudeInfo->seqStartID+6);
        seqPrecacheId(pDudeInfo->seqStartID+7);
        seqPrecacheId(pDudeInfo->seqStartID+8);
        seqPrecacheId(pDudeInfo->seqStartID+9);
        seqPrecacheId(pDudeInfo->seqStartID+13);
        seqPrecacheId(pDudeInfo->seqStartID+14);
        seqPrecacheId(pDudeInfo->seqStartID+15);
        for (int i = 0; i < 5; i++)
        {
            tilePrecacheTile(2890+i, 0);
            tilePrecacheTile(2895+i, 0);
            tilePrecacheTile(2900+i, 0);
        }
    }

    if (skyTile > -1 && skyTile < kMaxTiles)
    {
        for (int i = 1; i < gSkyCount; i++)
            tilePrecacheTile(skyTile+i, 0);
    }

    WeaponPrecache();
    viewPrecacheTiles();
    fxPrecache();
    gibPrecache();

    gameHandleEvents();
}

#ifdef USE_OPENGL
void PrecacheExtraTextureMaps(int nTile)
{
    // PRECACHE
    if (useprecache && bpp > 8)
    {
        for (int type = 0; type < 2 && !KB_KeyPressed(sc_Space); type++)
        {
            if (TestBitString(precachehightile[type], nTile))
            {
                for (int k = 0; k < MAXPALOOKUPS - RESERVEDPALS && !KB_KeyPressed(sc_Space); k++)
                {
                    // this is the CROSSHAIR_PAL, see screens.cpp
                    if (k == MAXPALOOKUPS - RESERVEDPALS - 1)
                        break;
#ifdef POLYMER
                    if (videoGetRenderMode() != REND_POLYMER || !polymer_havehighpalookup(0, k))
#endif
                        polymost_precache(nTile, k, type);
                }

#ifdef USE_GLEXT
                if (r_detailmapping)
                    polymost_precache(nTile, DETAILPAL, type);

                if (r_glowmapping)
                    polymost_precache(nTile, GLOWPAL, type);
#endif
#ifdef POLYMER
                if (videoGetRenderMode() == REND_POLYMER)
                {
                    if (pr_specularmapping)
                        polymost_precache(nTile, SPECULARPAL, type);

                    if (pr_normalmapping)
                        polymost_precache(nTile, NORMALPAL, type);
                }
#endif
            }
        }
    }
}
#endif

void PreloadCache(void)
{
    char tempbuf[128];
    if (gDemo.bPlaying || NNB_DemoWatched())
        return;
    gSysRes.PurgeCache();
    gSoundRes.PurgeCache();
    gSysRes.PrecacheSounds();
    gSoundRes.PrecacheSounds();
    if (MusicRestartsOnLoadToggle)
        sndTryPlaySpecialMusic(MUS_LOADING);
    PreloadTiles();
    bool const network = gGameOptions.nGameType != kGameTypeSinglePlayer && !g_forceHeadless;
    uint32_t const started = timerGetTicks();
    nnb_loadprogress_t progress{ started - (network ? 80u : 0u), network ? 80u : 250u, network };
    int cnt = 0;

    for (int i=0; i<kMaxTiles && !KB_KeyPressed(sc_Space); i++)
    {
        if (TestBitString(gotpic, i))
        {
            if (waloff[i] == 0)
                tileLoad((int16_t)i);

#ifdef USE_OPENGL
            PrecacheExtraTextureMaps(i);
#endif

            MUSIC_Update();

            if ((++cnt & 7) == 0)
                gameHandleEvents();

            if (network || videoGetRenderMode() != REND_CLASSIC)
                progress.update(cnt, nPrecacheCount, timerGetTicks, [&](int pct) {
                    gameHandleEvents();
                    if (network)
                    {
                        char const *title = levelGetTitle();
                        NNB_LevelProgress("Loading textures", cnt, nPrecacheCount, started, false,
                                          title ? title : gGameOptions.zLevelName);
                    }
                    Bsprintf(tempbuf, "Loaded %d%% (%d/%d textures)\n", pct, cnt, nPrecacheCount);
                    viewLoadingScreenUpdate(network ? nullptr : tempbuf, network ? -1 : pct);
                    videoNextPage();
                }, network && cnt == nPrecacheCount);
        }
    }
    memset(gotpic,0,sizeof(gotpic));
}

void EndLevel(void)
{
    gViewPos = VIEWPOS_0;
    gViewIndex = myconnectindex;
    gGameMessageMgr.Clear();
    sndKillAllSounds();
    sfxKillAllSounds();
    ambKillAll();
    seqKillAll();
}

int G_TryMapHack(const char* mhkfile)
{
    int const failure = engineLoadMHK(mhkfile);

    if (!failure)
        LOG_F(INFO, "Loaded map hack file \"%s\"", mhkfile);

    return failure;
}

void G_LoadMapHack(char* outbuf, const char* filename)
{
    if (filename != NULL)
        Bstrcpy(outbuf, filename);

    append_ext_UNSAFE(outbuf, ".mhk");

    if (G_TryMapHack(outbuf) && usermaphacks != NULL)
    {
        auto pMapInfo = (usermaphack_t*)bsearch(&g_loadedMapHack, usermaphacks, num_usermaphacks,
            sizeof(usermaphack_t), compare_usermaphacks);
        if (pMapInfo)
            G_TryMapHack(pMapInfo->mhkfile);
    }
}

#ifdef POLYMER
void G_RefreshLights(void)
{
    if (Numsprites && videoGetRenderMode() == REND_POLYMER)
    {
        int statNum = 0;

        do
        {
            int spriteNum = headspritestat[statNum++];

            while (spriteNum >= 0)
            {
                actDoLight(spriteNum);
                spriteNum = nextspritestat[spriteNum];
            }
        }
        while (statNum < MAXSTATUS);
    }
}

void G_Polymer_UnInit(void)
{
    int32_t i;

    for (i = 0; i < kMaxSprites; i++)
        DeleteLight(i);
}
#endif // POLYMER


PLAYER gPlayerTemp[kMaxPlayers];
int gHealthTemp[kMaxPlayers];
int gChokeCounter[kMaxPlayers];

vec3_t startpos;
int16_t startang, startsectnum;

int gDoQuickSave = 0;

// NNBuild: how many levels have been started. A player who joins a running
// match takes the host's number. BLOOD_SYNCDUMP writes it, so that the lines
// of a level that is played a second time are not taken for the first.
int gLevelStartCount = 0;

void StartLevel(GAMEOPTIONS *pOpt)
{
    const char bTriggerAutosave = gAutosave && !gDemo.bRecording && !gDemo.bPlaying && (pOpt->nGameType == kGameTypeSinglePlayer) && (pOpt->uGameFlags&kGameFlagContinuing); // if demo isn't active and not in multiplayer session and we switched to new level
    EndLevel();
    gInput = {};
    gStartNewGame = 0;
    ready2send = 0;
    gMusicPrevLoadedEpisode = pOpt->nEpisode;
    gMusicPrevLoadedLevel = pOpt->nLevel;
    if (gDemo.bRecording && gGameStarted)
        gDemo.Close();
    // The host's packet describes the destination before levelSetupOptions
    // installs it. Continuing a campaign already updated the game options.
    char const *destination = levelGetTitle();
    if (pOpt->nGameType != kGameTypeSinglePlayer && !(pOpt->uGameFlags & kGameFlagContinuing))
        destination = gPacketStartGame.userMap ? NNB_XferBaseName(gPacketStartGame.userMapName)
            : levelGetTitle(gPacketStartGame.episodeId, gPacketStartGame.levelId);
    netWaitForEveryone(0, destination ? destination : "Multiplayer match");
    VanillaModeUpdate();
    r_mirrormodemulti = 0;
    if (pOpt->nGameType == kGameTypeSinglePlayer)
    {
        if (!(pOpt->uGameFlags&kGameFlagContinuing))
            levelSetupOptions(pOpt->nEpisode, pOpt->nLevel);

        EPISODEINFO* pEpis = &gEpisodeInfo[pOpt->nEpisode];
        LEVELINFO* pMap = &pEpis->levelsInfo[pOpt->nLevel];

        if (pEpis->cutsceneASmkPath[0] && pEpis->cutALevel == pOpt->nLevel)  pOpt->uGameFlags |= kGameFlagPlayIntro;
        if (pMap->cutVideo[0])                                               pOpt->uGameFlags |= kGameFlagPlayScene;

        if ((pOpt->uGameFlags & kGameFlagPlayIntro) || (pOpt->uGameFlags & kGameFlagPlayScene))
        {
            if (gDemo.bPlaying == 0 && !Bstrlen(pOpt->szUserMap))
                levelPlayIntroScene(pOpt->nEpisode, pOpt->nLevel);
        }

        ///////
        pOpt->bQuadDamagePowerup = gQuadDamagePowerup;
        pOpt->nBeastVision = gBeastVision;
        pOpt->nDamageInvul = gDamageInvul;
        pOpt->nProjectileBehavior = gProjectileBehavior;
        pOpt->bNapalmFalloff = gNapalmFalloff;
        pOpt->nEnemyBehavior = gEnemyBehavior;
        pOpt->bEnemyRandomTNT = gEnemyRandomTNT;
        pOpt->nWeaponsVer = gWeaponsVer;
        pOpt->nAmmoScale = gAmmoScale;
        pOpt->bSectorBehavior = gSectorBehavior;
        pOpt->nHitscanProjectiles = gHitscanProjectiles;
        pOpt->nGoreBehavior = gGoreBehavior;
        pOpt->nPlayerSpeed = gPlayerModSpeed;
        pOpt->nRandomizerMode = gRandomizerMode;
        Bstrncpyz(pOpt->szRandomizerSeed, gzRandomizerSeed, sizeof(pOpt->szRandomizerSeed));
        pOpt->nRandomizerCheat = -1;
        ///////
    }
    else if (!(pOpt->uGameFlags&kGameFlagContinuing))
    {
        pOpt->nEpisode = gPacketStartGame.episodeId;
        pOpt->nLevel = gPacketStartGame.levelId;
        pOpt->nGameType = gPacketStartGame.gameType;
        pOpt->uNetGameFlags = gPacketStartGame.uNetGameFlags;
        pOpt->nDifficulty = gPacketStartGame.difficulty;
        pOpt->nMonsterSettings = gPacketStartGame.monsterSettings;
        if (pOpt->nMonsterSettings <= 1)
            pOpt->nMonsterRespawnTime = 3600; // default (30 secs)
        else if (pOpt->nMonsterSettings == 2)
            pOpt->nMonsterRespawnTime = 15 * kTicRate; // 15 secs
        else
            pOpt->nMonsterRespawnTime = (pOpt->nMonsterSettings - 2) * 30 * kTicRate, pOpt->nMonsterSettings = ClipRange(pOpt->nMonsterSettings, 0, 2);
        pOpt->nEnemyQuantity = gPacketStartGame.monsterQuantity;
        pOpt->nEnemyHealth = gPacketStartGame.monsterHealth;
        pOpt->nEnemySpeed = gPacketStartGame.monsterSpeed;
        pOpt->nWeaponSettings = gPacketStartGame.weaponSettings;
        pOpt->nItemSettings = gPacketStartGame.itemSettings;
        pOpt->nRespawnSettings = gPacketStartGame.respawnSettings;
        pOpt->bFriendlyFire = gPacketStartGame.bFriendlyFire;
        pOpt->nKeySettings = gPacketStartGame.keySettings;
        pOpt->bItemWeaponSettings = gPacketStartGame.itemWeaponSettings;
        pOpt->bAutoTeams = gPacketStartGame.bAutoTeams;
        pOpt->nSpawnProtection = gPacketStartGame.nSpawnProtection;
        pOpt->nSpawnWeapon = gPacketStartGame.nSpawnWeapon;
        if (gPacketStartGame.userMap)
            levelAddUserMap(gNetMapOverride[0] != '\0' ? gNetMapOverride : gPacketStartGame.userMapName);
        else
            levelSetupOptions(pOpt->nEpisode, pOpt->nLevel);

        ///////
        pOpt->bQuadDamagePowerup = gPacketStartGame.bQuadDamagePowerup;
        pOpt->nBeastVision = gPacketStartGame.nBeastVision;
        pOpt->nDamageInvul = gPacketStartGame.nDamageInvul;
        pOpt->nProjectileBehavior = gPacketStartGame.nProjectileBehavior;
        pOpt->bNapalmFalloff = gPacketStartGame.bNapalmFalloff;
        pOpt->nEnemyBehavior = gPacketStartGame.nEnemyBehavior;
        pOpt->bEnemyRandomTNT = gPacketStartGame.bEnemyRandomTNT;
        pOpt->nWeaponsVer = gPacketStartGame.nWeaponsVer;
        pOpt->nAmmoScale = gPacketStartGame.nAmmoScale;
        pOpt->bSectorBehavior = gPacketStartGame.bSectorBehavior;
        pOpt->nHitscanProjectiles = gPacketStartGame.nHitscanProjectiles;
        pOpt->nGoreBehavior = gPacketStartGame.nGoreBehavior;
        pOpt->nPlayerSpeed = gPacketStartGame.nPlayerSpeed;
        pOpt->nRandomizerMode = gPacketStartGame.randomizerMode;
        Bstrncpyz(pOpt->szRandomizerSeed, gPacketStartGame.szRandomizerSeed, sizeof(pOpt->szRandomizerSeed));
        pOpt->nRandomizerCheat = -1;
        pOpt->bEnemyShuffle = false;
        pOpt->bPitchforkOnly = false;
        pOpt->bPermaDeath = 0;
        pOpt->bDamage2X = 0;
        pOpt->uSpriteBannedFlags = gPacketStartGame.uSpriteBannedFlags;
        ///////
    }
    if (pOpt->nGameType != kGameTypeSinglePlayer)
    {
        gBlueFlagDropped = false;
        gRedFlagDropped = false;
        gView = gMe;
        gViewIndex = myconnectindex;
        r_mirrormodemulti = 4; // set active flag
        if (pOpt->uNetGameFlags&kNetGameFlagMirrorHoriz)
            r_mirrormodemulti |= 1;
        if (pOpt->uNetGameFlags&kNetGameFlagMirrorVert)
            r_mirrormodemulti |= 2;
    }
    // A natural level exit uses the continuation path in competitive
    // matches too. Only the campaign carries a loadout to the next map.
    bool const carryLoadout = (pOpt->uGameFlags & kGameFlagContinuing) && pOpt->nGameType < kGameTypeBloodBath;
    if (carryLoadout)
    {
        for (int i = connecthead; i >= 0; i = connectpoint2[i])
        {
            if (!gPlayer[i].pXSprite)
                continue;
            memcpy(&gPlayerTemp[i],&gPlayer[i],sizeof(PLAYER));
            gHealthTemp[i] = gPlayer[i].pXSprite->health;
        }
    }
    drawLoadingScreen(gStatsPicnum);
    if (numplayers > 1 && !g_forceHeadless && !NNB_DemoWatched())
    {
        NNB_MapWaitProgress(levelGetTitle(), false, timerGetTicks());
        videoNextPage();
    }
    NNB_ClearSkinBodies();
    artCrossplayResetLevel();
    char crossplayMapName[BMAX_PATH];
    Bstrncpyz(crossplayMapName, pOpt->zLevelName, sizeof(crossplayMapName));
    int loadStatus = dbLoadMap(pOpt->zLevelName,(int*)&startpos.x,(int*)&startpos.y,(int*)&startpos.z,&startang,&startsectnum,(unsigned int*)&pOpt->uMapCRC);
    if (loadStatus && artCrossplayForeignDataCount() > 0)
    {
        vec3_t nativeStartPos = startpos;
        int16_t nativeStartAng = startang;
        int16_t nativeStartSector = startsectnum;

        dbInit();
        int const nativeLoadStatus = BloodCrossplayLoadPlainBuildMap(pOpt->zLevelName, &nativeStartPos, &nativeStartAng, &nativeStartSector, crossplayMapName, sizeof(crossplayMapName));
        if (nativeLoadStatus >= 0)
        {
            startpos = nativeStartPos;
            startang = nativeStartAng;
            startsectnum = nativeStartSector;
            pOpt->uMapCRC = 0;
            BloodCrossplaySanitizePlainBuildMap();
            LOG_F(INFO, "Crossplay: loaded plain Build map %s in Blood visual compatibility mode.", crossplayMapName);
            loadStatus = 0;
        }
        else
            LOG_F(ERROR, "Crossplay: could not load plain Build map %s in Blood compatibility mode (status %d).", pOpt->zLevelName, nativeLoadStatus);
    }
    if (loadStatus)
    {
        gQuitGame = true;
        return;
    }
    artCrossplayCaptureMapSprites();
    artCrossplayPrepareForeignMapArt(crossplayMapName);
    artCrossplayApplyMapTileRemap();
    gWeather.Restart();
    gWeather.LoadPreset(pOpt->uMapCRC);
    char levelName[BMAX_PATH];
    G_LoadMapHack(levelName, pOpt->zLevelName);
    wsrand(pOpt->uMapCRC);
    gKillMgr.Clear();
    gSecretMgr.Clear();
    gLevelTime = 0;
    automapping = 1;

    int modernTypesErased = 0;
    for (int i = 0; i < kMaxSprites; i++)
    {
        spritetype *pSprite = &sprite[i];
        XSPRITE *pXSprite = NULL;
        if (xspriRangeIsFine(pSprite->extra))
            pXSprite = &xsprite[pSprite->extra];
        if (pSprite->statnum < kMaxStatus && pSprite->extra > 0) {
            
            if ((pXSprite->lSkill & (1 << pOpt->nEnemyQuantity)) || (pXSprite->lS && pOpt->nGameType == kGameTypeSinglePlayer)
                || (pXSprite->lB && pOpt->nGameType == kGameTypeBloodBath) || (pXSprite->lT && pOpt->nGameType == kGameTypeTeams)
                || (pXSprite->lC && pOpt->nGameType == kGameTypeCoop)) {
                
                DeleteSprite(i);
                continue;
            }
            if ((pOpt->uNetGameFlags&kNetGameFlagNoTeamFlags) && (pSprite->type == kItemFlagABase || pSprite->type == kItemFlagBBase || pSprite->type == kItemFlagA || pSprite->type == kItemFlagB)) {
                DeleteSprite(i);
                continue;
            }
            
            #ifdef NOONE_EXTENSIONS
            if (!gModernMap && nnExtEraseModernStuff(pSprite, pXSprite))
            {
               modernTypesErased++;
               continue;
            }
            #endif
        }
        if (!VanillaMode() && (pSprite->statnum >= 0) && (pSprite->statnum < kMaxStatus)) // randomize sprites and replace guns akimbo with quad damage icon
        {
            const bool bRandomEnemy = (pOpt->nRandomizerMode & 1) && IsDudeSprite(pSprite) && !IsPlayerSprite(pSprite); // if randomizer is set to enemies or enemies+weapons mode and sprite is a dude
            const bool bRandomItem = pOpt->nRandomizerMode > 0;
            if (bRandomEnemy) // if randomizer enemy, randomize non-player enemy
            {
                dbRandomizerMode(pSprite);
                if (pXSprite) // randomly scale enemies
                    dbRandomizerModeScale(pSprite, pXSprite);
            }
            else if (bRandomItem) // randomize pickups
                dbRandomizerMode(pSprite);
        }
        if (dbIsBannedSprite(pSprite, pXSprite)) // if sprite is banned type, remove sprite
        {
            DeleteSprite(i);
            continue;
        }
    }
    if (pOpt->bEnemyShuffle)
        dbShuffleEnemy();

    #ifdef NOONE_EXTENSIONS
    if (!gModernMap)
        OSD_Printf("> Modern types erased: %d.\n", modernTypesErased);
    #endif

    scrLoadPLUs();
    startpos.z = getflorzofslope(startsectnum,startpos.x,startpos.y);
    for (int i = 0; i < kMaxHumanPlayers; i++) {
        gStartZone[i].x = startpos.x;
        gStartZone[i].y = startpos.y;
        gStartZone[i].z = startpos.z;
        gStartZone[i].sectnum = startsectnum;
        gStartZone[i].ang = startang;

        #ifdef NOONE_EXTENSIONS
        // Create spawn zones for players in teams mode.
        if (gModernMap && i <= kMaxHumanPlayers / 2) {
            gStartZoneTeam1[i].x = startpos.x;
            gStartZoneTeam1[i].y = startpos.y;
            gStartZoneTeam1[i].z = startpos.z;
            gStartZoneTeam1[i].sectnum = startsectnum;
            gStartZoneTeam1[i].ang = startang;

            gStartZoneTeam2[i].x = startpos.x;
            gStartZoneTeam2[i].y = startpos.y;
            gStartZoneTeam2[i].z = startpos.z;
            gStartZoneTeam2[i].sectnum = startsectnum;
            gStartZoneTeam2[i].ang = startang;
        }
        #endif
    }
    InitSectorFX();
    warpInit();
    actInit(false);
    evInit();
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if ((numplayers > 1) || (pOpt->nGameType != kGameTypeSinglePlayer))
            gProfile[i] = gProfileNet[i]; // gProfileNet should always be the latest profile from remote players
        if (!(pOpt->uGameFlags&kGameFlagContinuing)) // if new game
        {
            if (numplayers == 1)
            {
                gProfile[i].nAutoAim = gAutoAim;
                gProfile[i].nWeaponSwitch = gWeaponSwitch;
                gProfile[i].bWeaponFastSwitch = gWeaponFastSwitch;
                gProfile[i].nWeaponHBobbing = gWeaponHBobbing;
            }
            playerInit(i,0);
        }
        else if (!carryLoadout)
        {
            if (pOpt->nGameType == kGameTypeTeams && !VanillaMode())
                playerResetScores(i);
            playerReset(&gPlayer[i]);
        }
        playerStart(i, 1);
        gChokeCounter[i] = 0;
    }
    nnbround::reset();
    playerInitRoundCheck();
    if (carryLoadout)
    {
        for (int i = connecthead; i >= 0; i = connectpoint2[i])
        {
            PLAYER *pPlayer = &gPlayer[i];
            if (!pPlayer->pXSprite)
                continue;
            if ((gHealthTemp[i] == 0) || pOpt->bPitchforkOnly) // if player is dead, or if pitchfork start mode is on, reset player between levels
            {
                playerReset(pPlayer); // reset ammo, weapons, etc
                if (pPlayer->pDudeInfo != NULL) // if dude info is available, reset health
                    pPlayer->pXSprite->health = pPlayer->pDudeInfo->startHealth<<4;
                continue;
            }
            pPlayer->pXSprite->health &= 0xf000;
            pPlayer->pXSprite->health |= gHealthTemp[i];
            pPlayer->weaponQav = gPlayerTemp[i].weaponQav;
            pPlayer->curWeapon = gPlayerTemp[i].curWeapon;
            pPlayer->weaponState = gPlayerTemp[i].weaponState;
            pPlayer->weaponAmmo = gPlayerTemp[i].weaponAmmo;
            pPlayer->qavCallback = gPlayerTemp[i].qavCallback;
            pPlayer->qavLoop = gPlayerTemp[i].qavLoop;
            pPlayer->weaponTimer = gPlayerTemp[i].weaponTimer;
            pPlayer->nextWeapon = gPlayerTemp[i].nextWeapon;
            pPlayer->lastWeapon = gPlayerTemp[i].lastWeapon;
            if (!VanillaMode()) // reset problematic weapon states
                playerResetWeaponState(pPlayer, false);
        }
    }
    pOpt->uGameFlags &= ~(kGameFlagContinuing|kGameFlagEnding);
    scrSetDac();
    PreloadCache();
    InitMirrors();
    gFrameClock = 0;
    trInit();
    if (!VanillaMode() && !packItemActive(gMe, kPackDivingSuit)) // if diving suit is not active, turn off reverb sound effect
        sfxSetReverb(0);
    ambInit();
    netResetState();
    gCacheMiss = 0;
    gFrame = 0;
    if (!gDemo.bPlaying)
        gGameMenuMgr.Deactivate();
    levelTryPlayMusicOrNothing(pOpt->nEpisode, pOpt->nLevel);
    viewSetMessage("");
    viewSetErrorMessage("");
    viewResizeView(gViewSize);
    if (!VanillaMode())
        viewClearInterpolations();
    netWaitForEveryone(0, levelGetTitle() ? levelGetTitle() : gGameOptions.zLevelName, true);
    totalclock = 0;
    gPaused = 0;
    gDoQuickSave = 0;
    gGameStarted = 1;
    ready2send = 1;
    gAutosaveInCurLevel = false;
    gLevelStartCount++;
    if (pOpt->nGameType != kGameTypeSinglePlayer || numplayers > 1)
        LOG_F(INFO, "Blood net: level %s started (episode %d level %d, game type %d, %d player(s))", pOpt->zLevelName, pOpt->nEpisode+1, pOpt->nLevel+1, pOpt->nGameType, numplayers);
    if (bTriggerAutosave && !pOpt->bPermaDeath)
        AutosaveGame(true); // create autosave at start of the new level
}

void DoQuickLoad(const bool bIgnoreMenu)
{
    if (!gGameMenuMgr.m_bActive || bIgnoreMenu)
    {
        if (gQuickLoadSlot != kLoadSaveNull)
        {
            QuickLoadGame();
            return;
        }
        if (gLockManualSaving && gAutosaveInCurLevel) // if quicksave slot is not set, and manual saving is locked, load autosave
        {
            gQuickLoadSlot = kLoadSaveSlotSpawn;
            QuickLoadGame();
            return;
        }
        gGameMenuMgr.Push(&menuLoadGame,-1);
    }
}

static void DoQuickSave(void)
{
    if (gGameStarted && !gGameMenuMgr.m_bActive && gPlayer[myconnectindex].pXSprite && gPlayer[myconnectindex].pXSprite->health != 0)
    {
        if (gLockManualSaving || gGameOptions.bPermaDeath) // if manual saving is locked
        {
            viewSetMessage("Quicksaving is locked!");
            viewSetMessage(gGameOptions.bPermaDeath ? "Game is in permadeath mode..." : "Change lock save settings to save...");
            return;
        }
        QuickSaveGame();
    }
}

static int DoRestoreSave(void)
{
    if (gGameOptions.nGameType != kGameTypeSinglePlayer || numplayers > 1) // in multiplayer game, do not save
        return 0;
    if (gGameOptions.bPermaDeath)
        return 0;
    if (LoadSavedInCurrentSession(gQuickLoadSlot)) // if quickload is set to save from current session, load save
    {
        QuickLoadGame();
        return 1;
    }
    else if (LoadSavedInCurrentSession(kLoadSaveSlotQuick)) // if quicksaved has saved in session, load save
    {
        gQuickLoadSlot = kLoadSaveSlotQuick;
        QuickLoadGame();
        return 1;
    }
    else if (gAutosaveInCurLevel) // if autosaved in session, load autosave
    {
        gQuickLoadSlot = kLoadSaveSlotSpawn;
        QuickLoadGame();
        return 1;
    }
    return 0;
}

void LocalKeys(void)
{
    char alt = keystatus[sc_LeftAlt] | keystatus[sc_RightAlt];
    char ctrl = keystatus[sc_LeftControl] | keystatus[sc_RightControl];
    char shift = keystatus[sc_LeftShift] | keystatus[sc_RightShift];
    if (BUTTON(gamefunc_See_Chase_View) && !alt && !shift)
    {
        CONTROL_ClearButton(gamefunc_See_Chase_View);
        if (gGameOptions.uNetGameFlags&kNetGameFlagNoChaseView)
        {
            gViewPos = VIEWPOS_0;
            viewSetMessage("Chase view is off in this match");
        }
        else if (gViewPos > VIEWPOS_0)
            gViewPos = VIEWPOS_0;
        else
            gViewPos = VIEWPOS_1;
    }
    if (BUTTON(gamefunc_See_Coop_View))
    {
        CONTROL_ClearButton(gamefunc_See_Coop_View);
        if ((gGameOptions.nGameType == kGameTypeCoop) || ((gGameOptions.uNetGameFlags&kNetGameFlagSpectatingAllow) && gMe && !gMe->pXSprite->health)) // only allow spectating if co-op or spectating is allowed and player is dead
        {
            int nNext = gViewIndex;
            do
            {
                nNext = connectpoint2[nNext];
                if (nNext < 0)
                    nNext = connecthead;
            } while (nNext != gViewIndex &&
                     (!gPlayer[nNext].pSprite || (nNext == myconnectindex && gGameOptions.nGameType != kGameTypeCoop)));
            gViewIndex = nNext;
            gView = &gPlayer[gViewIndex];
            if (gGameOptions.nGameType != kGameTypeCoop) // inform other players we're spectating
                netBroadcastNotifySpectating(gMe->nPlayer);
        }
        else if (gGameOptions.nGameType == kGameTypeTeams)
        {
            do
            {
                gViewIndex = connectpoint2[gViewIndex];
                if (gViewIndex == -1)
                    gViewIndex = connecthead;
            } while ((gViewIndex != myconnectindex) &&
                     (!gPlayer[gViewIndex].pSprite || !IsTargetTeammate(gMe, gPlayer[gViewIndex].pSprite)));
            gView = &gPlayer[gViewIndex];
        }
    }
    if (gDoQuickSave)
    {
        keyFlushScans();
        CONTROL_ClearButton(gamefunc_Quick_Save);
        CONTROL_ClearButton(gamefunc_Quick_Load);
        if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && !gGameOptions.bPermaDeath && !gDemo.bPlaying && !gDemo.bRecording) // if not in multiplayer session and not in demo playback, allow quicksave
        {
            switch (gDoQuickSave)
            {
            case 1:
                DoQuickSave();
                break;
            case 2:
                DoQuickLoad();
                break;
            case 3:
                AutosaveGame(false);
                break;
            }
        }
        gDoQuickSave = 0;
        return;
    }
    if (BUTTON(gamefunc_Quick_Save))
    {
        keyFlushScans();
        CONTROL_ClearButton(gamefunc_Quick_Save);
        if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && !gDemo.bPlaying && !gDemo.bRecording)
            return DoQuickSave();
    }
    if (BUTTON(gamefunc_Quick_Load))
    {
        keyFlushScans();
        CONTROL_ClearButton(gamefunc_Quick_Load);
        if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && !gGameOptions.bPermaDeath)
            return DoQuickLoad();
    }
    char key;
    if ((key = keyGetScan()) != 0)
    {
        if ((alt || shift) && gGameOptions.nGameType != kGameTypeSinglePlayer && key >= sc_F1 && key <= sc_F10)
        {
            char fk = key - sc_F1;
            if (alt)
            {
                netBroadcastTaunt(myconnectindex, fk);
            }
            else
            {
                gPlayerMsg.Set(CommbatMacro[fk]);
                gPlayerMsg.Send();
            }
            keyFlushScans();
            keystatus[key] = 0;
            CONTROL_ClearButton(gamefunc_See_Chase_View);
            return;
        }
        else if (alt && (gGameOptions.nGameType != kGameTypeSinglePlayer) && (key == sc_F11) && !VanillaMode()) // secret cultist speak hotkey
        {
            netBroadcastTauntRandom(myconnectindex);
            keyFlushScans();
            keystatus[key] = 0;
            return;
        }
        switch (key)
        {
        case sc_kpad_Period:
        case sc_Delete:
            if (ctrl && alt)
            {
                gQuitGame = 1;
                return;
            }
            break;
        case sc_Escape:
            keyFlushScans();
            if (gGameStarted && !gDemo.bRecording && ((gPlayer[myconnectindex].pXSprite && gPlayer[myconnectindex].pXSprite->health != 0) || gGameOptions.nGameType != kGameTypeSinglePlayer))
            {
                if (!gGameMenuMgr.m_bActive)
                    gGameMenuMgr.Push(&menuMainWithSave,-1);
            }
            else
            {
                if (!gGameMenuMgr.m_bActive)
                    gGameMenuMgr.Push(&menuMain,-1);
            }
            return;
        case sc_F1:
            keyFlushScans();
            if (gGameOptions.nGameType == kGameTypeSinglePlayer)
                gGameMenuMgr.Push(&menuHelp,-1);
            break;
        case sc_F2:
            keyFlushScans();
            if (!gGameMenuMgr.m_bActive && (gGameOptions.nGameType == kGameTypeSinglePlayer) && !gLockManualSaving && !gGameOptions.bPermaDeath && !gDemo.bRecording)
                gGameMenuMgr.Push(&menuSaveGame,-1);
            else if ((gLockManualSaving || gGameOptions.bPermaDeath) && (gGameOptions.nGameType == kGameTypeSinglePlayer)) // if manual saving is locked and not currently in multiplayer
            {
                viewSetMessage("Saving is locked!");
                viewSetMessage(gGameOptions.bPermaDeath ? "Game is in permadeath mode..." : "Change lock save settings to save...");
            }
            break;
        case sc_F3:
            keyFlushScans();
            if (!gGameMenuMgr.m_bActive && gGameOptions.nGameType == kGameTypeSinglePlayer)
                gGameMenuMgr.Push(&menuLoadGame,-1);
            break;
        case sc_F4:
            keyFlushScans();
            if (!gGameMenuMgr.m_bActive)
                gGameMenuMgr.Push(&menuOptionsSound,-1);
            return;
        case sc_F5:
            keyFlushScans();
            if (!gGameMenuMgr.m_bActive)
                gGameMenuMgr.Push(&menuOptions,-1);
            return;
        case sc_F6:
            keyFlushScans();
            CONTROL_ClearButton(gamefunc_Quick_Save);
            if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && !gDemo.bPlaying && !gDemo.bRecording)
                DoQuickSave();
            break;
        case sc_F8:
            keyFlushScans();
            if (!gGameMenuMgr.m_bActive)
                gGameMenuMgr.Push(&menuOptionsDisplayMode, -1);
            return;
        case sc_F9:
            keyFlushScans();
            CONTROL_ClearButton(gamefunc_Quick_Load);
            if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && !gGameOptions.bPermaDeath)
                DoQuickLoad();
            break;
        case sc_F10:
            keyFlushScans();
            if (!gGameMenuMgr.m_bActive)
                gGameMenuMgr.Push(&menuQuit,-1);
            break;
        case sc_F11:
            break;
        case sc_F12:
            videoCaptureScreen("blud0000.tga", 0);
            break;
        }
    }
    else if (CONTROL_JoystickEnabled)
    {
        static int32_t joyold = 0;
        int32_t joy = JOYSTICK_GetControllerButtons() == (1 << CONTROLLER_BUTTON_START);
        if (joy && !joyold)
        {
            JOYSTICK_ClearAllButtons();
            if (gGameStarted && !gDemo.bRecording && ((gPlayer[myconnectindex].pXSprite && gPlayer[myconnectindex].pXSprite->health != 0) || gGameOptions.nGameType != kGameTypeSinglePlayer))
            {
                if (!gGameMenuMgr.m_bActive)
                    gGameMenuMgr.Push(&menuMainWithSave,-1);
            }
            else
            {
                if (!gGameMenuMgr.m_bActive)
                    gGameMenuMgr.Push(&menuMain,-1);
            }
        }
        joyold = joy;
        return;
    }
}

bool gRestartGame = false;

// NNBuild: a host without a window (--headless) draws nothing, but the main
// loop does its work once per frame and would run round at full speed, which
// takes a whole processor core. Such a host sleeps a little in every round and
// counts every round as a frame.
static bool headlessFrame(void)
{
    idle(2);
    return true;
}

// NNBuild: two aids for testing the network game, both off unless asked for in
// the environment. Blood's own check (CalcGameChecksum, compared by glue/nnbsynccheck.h) covers the players and the
// random numbers only.
//   BLOOD_SYNCDUMP=1       after every tick write checksums of the whole state to
//                          syncdump.txt: the files of two machines in one match
//                          must have equal lines for equal level times.
//   BLOOD_DESYNC_AT=<n>    at level time n spoil the random numbers on this
//                          machine, to see that a loss of sync is noticed.
//   NNB_DESYNC_AT=<n>      the same at this machine's n-th tick, as in every
//                          game (glue/nnbsynccheck.h): a player that came
//                          into a running match counts from there, however
//                          long the level has been going.
//   NNB_DESYNC_EVERY=<n>   a player (not the host) spoils its random numbers
//                          again every n ticks: the host's state has to put
//                          it right every time (state sync, network.cpp).
//   BLOOD_ENDLEVEL_AT=<n>  end the level at level time n, as its exit does. Give
//                          it to every machine of a match.
// The random numbers are those the game plays with (wrand: the monsters, the
// weapons). The other generator (qrand) serves the picture and the sound, and
// is each machine's own: it is not in the checksums.
static void netTestHooks(void)
{
    static int nDump = -1, nDesyncAt = -1, nDesyncAtTick = 0, nMyTicks = 0, nDesyncEvery = 0, nEndLevelAt = -1;
    static FILE *pDump = NULL;
    if (nDump < 0)
    {
        const char *pzDump = getenv("BLOOD_SYNCDUMP"), *pzEndLevel = getenv("BLOOD_ENDLEVEL_AT");
        nDump = pzDump && atoi(pzDump) > 0;
        const char *pzDesyncAt = getenv("BLOOD_DESYNC_AT");
        nDesyncAt = pzDesyncAt ? atoi(pzDesyncAt) : 0;
        nDesyncAtTick = NNB_SyncTestFaultTick(NULL);   // glue/nnbsynccheck.h
        nDesyncEvery = NNB_SyncTestFaultEvery();
        nEndLevelAt = pzEndLevel ? atoi(pzEndLevel) : 0;
    }
    if (nEndLevelAt > 0 && gLevelTime == nEndLevelAt && !(gGameOptions.uGameFlags&kGameFlagContinuing))
    {
        LOG_F(WARNING, "BLOOD_ENDLEVEL_AT: ending the level at level time %d", gLevelTime);
        levelEndLevel(kLevelExitNormal);
    }
    if (nDesyncAt > 0 && gLevelTime == nDesyncAt)
    {
        LOG_F(WARNING, "BLOOD_DESYNC_AT: spoiling the random numbers at level time %d", gLevelTime);
        wrandomseed ^= 0x55555555;
    }
    if (nDesyncAtTick > 0 && ++nMyTicks == nDesyncAtTick)
    {
        LOG_F(WARNING, "NNB_DESYNC_AT: spoiling the random numbers at this computer's tick %d (level time %d)", nMyTicks, gLevelTime);
        wrandomseed ^= 0x55555555;
    }
    // A game that keeps going its own way (other data, a faulty mod): a
    // player, not the host, spoils its random numbers again every n ticks.
    // Not in the ticks run again after the host's state was taken (state
    // sync): those are of the past.
    if (nDesyncEvery > 0 && myconnectindex != connecthead && gLevelTime > 0 && (gLevelTime % nDesyncEvery) == 0 && !netResyncTickAgain())
    {
        LOG_F(WARNING, "NNB_DESYNC_EVERY: spoiling the random numbers at level time %d", gLevelTime);
        wrandomseed ^= 0x55555555;
    }
    if (!nDump)
        return;
    if (!pDump && !(pDump = fopen("syncdump.txt", "w")))
    {
        nDump = 0;
        return;
    }
    // What the picture is made with, and not the game, is left out: the shades
    // and palettes that the sector lights set while drawing.
    unsigned int nSprites = 0, nXSprites = 0, nVel = 0, nSectors = 0, nXSectors = 0, nWalls = 0, nXWalls = 0, nPlayers = 0, nAI = 0;
    int nSpriteCount = 0, nMonsters = 0, nHunting = 0;
    for (int i = 0; i < kMaxSprites; i++)
    {
        if (sprite[i].statnum >= kMaxStatus)
            continue;
        nSpriteCount++;
        // The monsters, and how many of them are after somebody: a test of
        // what they think needs some that do.
        if (sprite[i].statnum == kStatDude && !IsPlayerSprite(&sprite[i]) && sprite[i].extra > 0 && sprite[i].extra < kMaxXSprites)
        {
            // Check the actual damage scaling even before a hit. It lives
            // outside the transferred state and must agree on late joins.
            if (sprite[i].type >= kDudeBase && sprite[i].type < kDudeMax)
            {
                auto const &damage = dudeInfo[sprite[i].type - kDudeBase].curDamage;
                nAI = Bcrc32(damage, sizeof(damage), nAI);
            }
            nMonsters++;
            if (xsprite[sprite[i].extra].target >= 0)
                nHunting++;
        }
        uspritetype spr; // a copy that is not tracked: a write to a tracked one outside the map's arrays marks memory at random
        memcpy(&spr, &sprite[i], sizeof(spr));
        spr.shade = 0;
        nSprites = Bcrc32(&spr, sizeof(spr), nSprites);
        int const vel[3] = { xvel[i], yvel[i], zvel[i] };
        nVel = Bcrc32(vel, sizeof(vel), nVel);
        if (spr.extra > 0 && spr.extra < kMaxXSprites)
        {
            // aiState, an address in this program, is left out: the sums are
            // the same in 32-bit and 64-bit programs
            XSPRITE const &xspr = xsprite[spr.extra];
            size_t const nGap = offsetof(XSPRITE, aiState), nAfter = nGap + sizeof(xspr.aiState);
            nXSprites = Bcrc32(&xspr, nGap, nXSprites);
            nXSprites = Bcrc32((char const *)&xspr + nAfter, sizeof(XSPRITE) - nAfter, nXSprites);
            // What a dude thinks: its AI state as its number in the list of
            // them, and what the AI keeps of it next to the sprite.
            int const ai[8] = { aiStateNumber(xspr.aiState), cumulDamage[spr.extra], gDudeSlope[spr.extra], gDudeExtra[spr.extra].clock,
                                gDudeExtra[spr.extra].teslaHit, (int)gDudeExtra[spr.extra].sfx_priority,
                                gDudeExtra[spr.extra].stats.thinkTime, gDudeExtra[spr.extra].stats.active };
            nAI = Bcrc32(ai, sizeof(ai), nAI);
            nAI = Bcrc32(&gSpriteHit[spr.extra], sizeof(SPRITEHIT), nAI);
        }
    }
    for (int i = 0; i < numsectors; i++)
    {
        usectortype sec;
        memcpy(&sec, &sector[i], sizeof(sec));
        sec.ceilingshade = sec.floorshade = 0;
        sec.ceilingpal = sec.floorpal = 0;
        sec.visibility = 0;
        nSectors = Bcrc32(&sec, sizeof(sec), nSectors);
        if (sec.extra > 0 && sec.extra < kMaxXSectors)
        {
            XSECTOR xsec = xsector[sec.extra];
            xsec.shade = 0; // the sector lights keep these three while drawing (DoSectorLighting)
            xsec.floorpal = xsec.ceilpal = 0;
            nXSectors = Bcrc32(&xsec, sizeof(xsec), nXSectors);
        }
    }
    for (int i = 0; i < numwalls; i++)
    {
        uwalltype wal;
        memcpy(&wal, &wall[i], sizeof(wal));
        wal.shade = 0;
        wal.pal = 0;
        nWalls = Bcrc32(&wal, sizeof(wal), nWalls);
        if (wal.extra > 0 && wal.extra < kMaxXWalls)
            nXWalls = Bcrc32(&xwall[wal.extra], sizeof(XWALL), nXWalls);
    }
    for (int i = connecthead; i >= 0; i = connectpoint2[i]) // after the three addresses the structure starts with, up to the padding at its end
        nPlayers = Bcrc32((char *)&gPlayer[i] + offsetof(PLAYER, input), LoadSave::NetPlayerSize(), nPlayers) + i;
    fprintf(pDump, "L=%d level=%d.%d#%d rng=%08x players=%d ply=%08x sprites=%d spr=%08x xspr=%08x vel=%08x sec=%08x xsec=%08x wall=%08x xwall=%08x ai=%08x seq=%08x monsters=%d,%d",
            gLevelTime, gGameOptions.nEpisode+1, gGameOptions.nLevel+1, gLevelStartCount, (unsigned int)wrandomseed, numplayers, nPlayers, nSpriteCount, nSprites, nXSprites, nVel, nSectors, nXSectors, nWalls, nXWalls, nAI, seqSyncSum(), nMonsters, nHunting);
    for (int i = connecthead; i >= 0; i = connectpoint2[i]) // where each player is, its health and its frags, for a test to see them play
        if (gPlayer[i].pSprite)
            fprintf(pDump, " p%d=%d,%d,%d,%d", i, (int)gPlayer[i].pSprite->x, (int)gPlayer[i].pSprite->y, (int)(gPlayer[i].pXSprite->health>>4), gPlayer[i].fragCount);
    fputc('\n', pDump);
    fflush(pDump);
}

int gBloodSimDepth;   // NNBuild (network.h)

void ProcessFrame(void)
{
    // NNBuild: a tick a player runs again after it took a state of the host's
    // makes no sound and says nothing (network.cpp). Whichever way this tick
    // is left. A tick of the match run ahead (glue/nnbahead.h, net_ahead.cpp)
    // is none of the match's: it leaves the records alone (lag compensation,
    // the demo, the sync check, the ledger of what was shown), and the
    // picture's and the sounds' own.
    bool const bAhead = g_nnbAhead != 0;
    struct TickAgain
    {
        bool b;
        TickAgain(bool bAhead) : b(!bAhead) { if (b) netResyncTickBegin(); gBloodSimDepth++; }
        ~TickAgain() { gBloodSimDepth--; if (b) netResyncTickEnd(); }
    } tickAgain(bAhead);
    struct DemoTick     // and the demo being recorded (matchdemo.cpp) has every tick that was run
    {
        bool b;
        DemoTick(bool bAhead) : b(!bAhead) { if (b) BL_DemoTickBegin(); }
        ~DemoTick() { if (b) BL_DemoTickEnd(); }
    } demoTick(bAhead);
    VanillaModeUpdate();
    {
        // Testing aid: NNB_TESTDELIRIUM=<frame> gives every player the
        // Delirium Shroom at that frame (the dizzy view, with its blur in the
        // GL renderer). On every computer of a match, in the simulation.
        static int const testDelirium = getenv("NNB_TESTDELIRIUM") ? atoi(getenv("NNB_TESTDELIRIUM")) : 0;
        if (testDelirium > 0 && gFrame == testDelirium)
        {
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
                powerupActivate(&gPlayer[p], kPwUpDeliriumShroom);
            LOG_F(INFO, "Testing aid: every player has the Delirium Shroom (frame %d)", gFrame);
        }
        // NNB_TESTAT=<player>,<frame>,<x>,<y>,<z>,<angle> puts that player
        // there, facing that way, at that frame (as in Duke Nukem 3D and
        // Redneck Rampage, glue/nnbtestat_eduke.h). On every computer of the
        // match. NNB_LINKLOG=1 lists the level's links once, by type (9: water
        // under the floor; where to put a player for a dive).
        static int ats[4][6], haveAt = -1;
        if (haveAt < 0)
        {
            haveAt = 0;
            for (char const *e = getenv("NNB_TESTAT"); e && *e && haveAt < 4; e = strchr(e, ';') ? strchr(e, ';') + 1 : "")
                if (sscanf(e, "%d,%d,%d,%d,%d,%d", &ats[haveAt][0], &ats[haveAt][1], &ats[haveAt][2], &ats[haveAt][3], &ats[haveAt][4], &ats[haveAt][5]) == 6)
                    haveAt++;
        }
        for (int n = 0; n < haveAt; n++)
        {
            int const *const at = ats[n];
            if (gFrame != at[1] || (unsigned)at[0] >= (unsigned)kMaxPlayers || !gPlayer[at[0]].pSprite)
                continue;
            PLAYER *const pPlayer = &gPlayer[at[0]];
            spritetype *const pSprite = pPlayer->pSprite;
            int16_t nSect = pSprite->sectnum;
            updatesector(at[2], at[3], &nSect);
            if (nSect < 0)
                continue;
            pSprite->x = at[2], pSprite->y = at[3], pSprite->z = at[4], pSprite->ang = at[5] & 2047;
            if (nSect != pSprite->sectnum)
                ChangeSpriteSect(pSprite->index, nSect);
            xvel[pSprite->index] = yvel[pSprite->index] = 0;
            zvel[pSprite->index] = 1;   // (a dude that does not move is not moved: it falls from there)
            pPlayer->q16ang = fix16_from_int(at[5] & 2047);
            pPlayer->angold = pSprite->ang;    // don't apply the test warp as a second turn in playerProcess
        }
        static bool const linkLog = getenv("NNB_LINKLOG") != nullptr;
        static int linkLogged = -1;
        if (linkLog && !bAhead && linkLogged != gGameOptions.nLevel)
        {
            linkLogged = gGameOptions.nLevel;
            fprintf(stderr, "linklog: level %d, %d sectors\n", gGameOptions.nLevel, numsectors);
            for (int i = 0; i < numsectors; i++)
                if (gUpperLink[i] >= 0)
                    fprintf(stderr, "linklog: sector %d link %d under it: marker %d at %d %d %d, floor %d, wall %d at %d %d\n", i, sprite[gUpperLink[i]].type, gUpperLink[i],
                            sprite[gUpperLink[i]].x, sprite[gUpperLink[i]].y, sprite[gUpperLink[i]].z, sector[i].floorz,
                            sector[i].wallptr, wall[sector[i].wallptr].x, wall[sector[i].wallptr].y);
        }
    }
    if (!bAhead)
    {
        netRewindRecord();   // NNBuild, lag compensation: where every player is at the start of this tick
        NNB_ZpTick();
        if (netAsync() && numplayers >= 2)
            NNB_ZpMatchPlayed(gFifoInput[gNetFifoTail&255][myconnectindex].syncFlags.zpMatch);   // the host's --zeroping projectiles, environment
    }
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (gDemo.bRecording) // quantize to demo formatted input
        {
            gFifoInput[gNetFifoTail&255][i].strafe >>= 8;
            gFifoInput[gNetFifoTail&255][i].strafe <<= 8;
            gFifoInput[gNetFifoTail&255][i].forward >>= 8;
            gFifoInput[gNetFifoTail&255][i].forward <<= 8;
            const int mturn = fix16_to_int(gFifoInput[gNetFifoTail&255][i].q16turn)<<2;
            gFifoInput[gNetFifoTail&255][i].q16turn = fix16_from_int(mturn)>>2;
            const int mlook = ClipRange(fix16_to_int(gFifoInput[gNetFifoTail&255][i].q16mlook*4), -256, 255);
            gFifoInput[gNetFifoTail&255][i].q16mlook = fix16_from_int(mlook/4);
        }
        gPlayer[i].input.buttonFlags = gFifoInput[gNetFifoTail&255][i].buttonFlags;
        gPlayer[i].input.buttonFlags.inMenu = 0; // menu indicators do not reset restTime
        gPlayer[i].input.syncFlags.run = gFifoInput[gNetFifoTail&255][i].syncFlags.run;
        gPlayer[i].input.keyFlags.word |= gFifoInput[gNetFifoTail&255][i].keyFlags.word;
        gPlayer[i].input.useFlags.byte |= ctrlUseKeys(gFifoInput[gNetFifoTail&255][i].useFlags);   // NNBuild: (the byte's other bits are not keys: lag compensation, network.cpp)
        if (gFifoInput[gNetFifoTail&255][i].newWeapon)
            gPlayer[i].input.newWeapon = gFifoInput[gNetFifoTail&255][i].newWeapon;
        gPlayer[i].input.forward = gFifoInput[gNetFifoTail&255][i].forward;
        gPlayer[i].input.q16turn = gFifoInput[gNetFifoTail&255][i].q16turn;
        gPlayer[i].input.strafe = gFifoInput[gNetFifoTail&255][i].strafe;
        gPlayer[i].input.q16mlook = gFifoInput[gNetFifoTail&255][i].q16mlook;
    }
    gNetFifoTail++;
    if (!(gFrame & 7))
        netRecordChecksum(gFrame);
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (gPlayer[i].input.keyFlags.quit)
        {
            gPlayer[i].input.keyFlags.quit = 0;
            // NNBuild: decided before the logoff. netPlayerQuit turns a player
            // who is left alone into a single-player game (myconnectindex 0),
            // so a client leaving a server where only the host's spectator
            // remained went on as if somebody else had left: no quit, and a
            // view of its own removed player (sector -1, a weather.cpp or
            // gameutil.cpp assertion on the way out).
            const bool bMe = i == myconnectindex && !BL_DemoWatching();
            netBroadcastPlayerLogoff(i);
            if (bMe)
            {
                // netBroadcastMyLogoff(gQuitRequest == 2);
                gQuitGame = true;
                gRestartGame = gQuitRequest == 2;
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
        }
        if (gPlayer[i].input.keyFlags.restart) // if restart requested from ProcessInput()
        {
            const char bSinglePlayer = (gGameOptions.nGameType == kGameTypeSinglePlayer) && (numplayers == 1);
            gPlayer[i].input.keyFlags.restart = 0;
            if (BL_DemoWatching())  // (the level that starts now, or the game that is loaded, is in the demo)
                return;
            if (gGameOptions.bPermaDeath && bSinglePlayer) // quit to main menu
            {
                gQuitGame = true;
                gRestartGame = true;
                return;
            }
            if (gPlayer[i].input.keyFlags.action && bSinglePlayer) // if pressed action key
            {
                if (DoRestoreSave()) // attempt to load last save, if fail then restart current level
                    return;
            }
            levelRestart(); // pitchfork restart
            return;
        }
        if (gPlayer[i].input.keyFlags.pause)
        {
            gPlayer[i].input.keyFlags.pause = 0;
            if (gGameOptions.nGameType == kGameTypeSinglePlayer && numplayers == 1)
                gPaused = !gPaused;
        }
    }
    viewClearInterpolations();
    if (!gDemo.bPlaying)
    {
        if (gPaused || gEndGameMgr.at0 || (!BL_DemoWatching() && gGameOptions.nGameType == kGameTypeSinglePlayer && (gGameMenuMgr.m_bActive || (!gDemo.bRecording && ((osd->flags & OSD_DRAW) == OSD_DRAW)))))
            return;
        if (gDemo.bRecording)
            gDemo.Write(gFifoInput[(gNetFifoTail-1)&255]);
        else if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && (numplayers == 1) && !BL_DemoWatching()) // always use current global settings for player while in single-player
            playerTakeSettings(&gProfile[myconnectindex]);
    }
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        PLAYER *pPlayer = &gPlayer[i];
        if (!pPlayer->pSprite)
            continue;
        viewBackupView(i);
        playerProcess(pPlayer);
        if (pPlayer->hand == 1)
        {
            gChokeCounter[i] += (kTicsPerFrame<<1);
            while (gChokeCounter[i] >= kTicsPerSec)
            {
                gChoke.Process(pPlayer);
                gChokeCounter[i] -= kTicsPerSec;
            }
        }
    }
    trProcessBusy();
    evProcess((int)gFrameClock);
    seqProcess(kTicsPerFrame);
    DoSectorPanning();
    actProcessSprites();
    actPostProcess();
    playerHideSpectators();
    if (!bAhead)
    {
#ifdef POLYMER
        G_RefreshLights();
#endif
        viewCorrectPrediction();
        sndProcess();
        ambProcess();
        viewUpdateDelirium();
        viewUpdateShake();
        sfxUpdate3DSounds();
    }
    gLevelTime++;
    gFrame++;
    if (!bAhead && !netResyncTickAgain() && gNetMode == NETWORK_CLIENT)
        viewWorldTick();
    gFrameClock += kTicsPerFrame;
    if (!bAhead)
        netTestHooks();
    if ((gGameOptions.uGameFlags&kGameFlagContinuing) && !gStartNewGame && !BL_DemoWatching() && !bAhead)
    {
        ready2send = 0;
        if (gNetPlayers > 1 && gNetMode == NETWORK_SERVER && gPacketMode == PACKETMODE_1 && myconnectindex == connecthead)
        {
            while (gNetFifoMasterTail < gNetFifoTail)
            {
                gameHandleEvents();
                netMasterUpdate();
            }
        }
        if (gDemo.bRecording)
            gDemo.Close();
        sndFadeSong(4000);
        seqKillAll();
        if (gGameOptions.uGameFlags&kGameFlagEnding)
        {
            if (gGameOptions.nGameType == kGameTypeSinglePlayer)
            {
                if (gGameOptions.uGameFlags&kGameFlagPlayOutro)
                    levelPlayEndScene(gGameOptions.nEpisode, gGameOptions.nLevel);
                gGameMenuMgr.Deactivate();
                gGameMenuMgr.Push(&menuCredits,-1);
            }
            gGameOptions.uGameFlags &= ~(kGameFlagContinuing|kGameFlagEnding);
            gRestartGame = 1;
            gQuitGame = 1;
        }
        else
        {
            gEndGameMgr.Setup();
            viewResizeView(gViewSize);
        }
    }
}

SWITCH switches[] = {
    { "?", 0, 0 },
    { "help", 0, 0 },
    { "h", 0, 0 },           // NNBuild: -h / --help
    { "broadcast", 1, 0 },
    { "advertise", 80, 1 },  // NNBuild: advertise this server to a masterserver
    { "lobbylist", 81, 1 },  // NNBuild: query a masterserver's server list
    { "joinlobby", 82, 1 },  // NNBuild: query masterserver + join first server
    { "masteraddr", 157, 1 }, // NNBuild: lobby for the server browser
    { "netfile", 83, 1 },    // NNBuild: host offers this file to joiners
    { "startnow", 91, 0 },   // NNBuild: host starts the match alone; players join while it runs
    { "sn", 91, 0 },
    { "latejoin", 92, 0 },   // NNBuild: host lets players join while the match runs
    { "lj", 92, 0 },
    { "async", 120, 0 },     // NNBuild: host: async netplay, the default (glue/nnbasync.h)
    { "as", 120, 0 },
    { "lockstep", 121, 0 },  // NNBuild: host: lockstep netplay, every tick waits for every player
    { "lck", 121, 0 },
    { "staterate", 122, 1 }, // NNBuild: host: how many times a second the state of the match goes to every player (glue/nnbstream.h)
    { "statekb", 123, 1 },   // NNBuild: host: at most this many KB a second of it to each player
    { "nolagcomp", 124, 0 }, // NNBuild: host: no lag compensation (glue/nnbrewind.h)
    { "no-lagcomp", 124, 0 },
    { "zeroping", 126, kOptOnOff }, // NNBuild: this player's own shots are shown at once, the default (glue/nnbzeroping.h)
    { "zp", 126, kOptOnOff },
    { "headless", 84, 0 },   // NNBuild: windowless server (engine sets g_forceHeadless)
    { "dedicated", 84, 0 },
    { "dd", 84, 0 },
    { "console", 84, 0 },
    { "noinstancechecking", 84, 0 }, // handled by Blood_app_main before parsing
    { "l", 4, 2 },           // NNBuild: -l / --level <level> or <episode> <level>
    { "map", 2, 1 },
    { "masterslave", 3, 0 },
    { "level", 4, 2 },
    { "volume", 86, 1 },     // NNBuild canonical: --volume <e> selects the episode
    { "v", 86, 1 },
    { "color", 87, 1 },      // NNBuild shared player-colour selector
    { "window", 88, 0 },     // NNBuild shared video-mode selectors
    { "fullscreen", 89, 0 },
    { "resolution", 90, 1 },
    { "nodudes", 5, 1 },
    { "monsters", 85, 1 },   // NNBuild canonical: --monsters <n> (0 = none, 1+ = skill)
    { "mnst", 85, 1 },
    //{ "playback", 6, 1 },
    //{ "record", 7, 1 },
    { "validate", 44, 1 },
    { "robust", 8, 0 },
    { "setupfile", 9, 1 },
    { "skill", 10, 1 },
    { "s", 11, 1 },
    //{ "8250", 12, 0 },
    { "ini", 13, 1 },
    { "noaim", 14, 0 },
    //{ "f", 15, 1 },
    { "control", 16, 1 },
    { "vector", 17, 1 },
    { "quick", 18, 0 },
    { "nologo", 18, 0 },   // NNBuild: canonical cross-game name for skip-intro (alias of -quick)
    //{ "getopt", 19, 1 },
    { "auto", 20, 0 },
    { "pname", 21, 1 },
    { "name", 21, 1 },       // NNBuild: canonical cross-game name (player name)
    { "noresend", 22, 0 },
    { "silentaim", 23, 0 },
    { "nodemo", 25, 0 },
    { "art", 26, 1 },
    { "snd", 27, 1 },
    { "rff", 28, 1 },
#ifdef USE_QHEAP
    { "maxalloc", 29, 1 },
#endif
    { "server", 30, 1 },
    { "client", 31, 1 },
    { "noautoload", 32, 0 },
    { "usecwd", 33, 0 },
    { "cachesize", 34, 1 },
    { "g", 35, 1 },
    { "grp", 35, 1 },
    { "game_dir", 36, 1 },
    { "cfg", 9, 1 },
    { "setup", 37, 0 },
    { "nosetup", 38, 0 },
    { "port", 39, 1 },
    { "h", 40, 1 },
    { "mh", 41, 1 },
    { "j", 42, 1 },
    { "c", 43, 1 },
    { "conf", 43, 1 },
    { "noconsole", 43, 0 },
    { "mp_mode", 45, 1 },
    { "mp_score", 46, 1 },
    { "mp_time", 47, 1 },
    { "mp_noexit", 48, 0 },
    { "mp_noflag", 49, 0 },
    { "mp_level", 50, 2 },
    { "mp_diff", 51, 1 },
    { "mp_dudes", 52, 1 },
    { "mp_weaps", 53, 1 },
    { "mp_items", 54, 1 },
    { "mp_spawn", 55, 1 },
    { "mp_protect", 56, 1 },
    { "mp_spawnweap", 125, 1 },   // NNBuild: the weapon players start a life with (the menu's "spawn with weapon")
    { "mp_secwind", 57, 1 },
    { "mp_chaseview", 58, 0 },
    { "mp_holstering", 59, 0 },
    { "mp_spectating", 60, 0 },
    { "mp_map", 61, 1 },
    { "mp_mapclient", 62, 1 },
    { "netretry", 63, 0 },
    { "clientport", 64, 1 },
    { "chatpipe", 65, 1 },
    { "cmd", 93, 1 },        // NNBuild: -cmd <console command>, run once the settings are read
    { "noweb", 94, 0 },      // NNBuild: host, take no players from web browsers
    { "servername", 95, 1 }, // NNBuild: the name this server shows in the lobby
    { "no-web", 94, 0 },
    { NULL, 0, 0 }
};

void PrintHelp(void)
{
    char tempbuf[128];
    static char const s[] = "Usage: " APPBASENAME " [files] [options]\n"
        "Example: " APPBASENAME " -usecwd -cfg myconfig.cfg -map nukeland.map\n\n"
        "Files can be of type [grp|zip|map|def]\n"
        "\n"
        "-art [file.art]\tSpecify an art base file name\n"
        "-auto\t\tAutomatic Network start. Implies -quick\n"
        "-cachesize #\tSet cache size in kB\n"
        "-cfg [file.cfg]\tUse an alternate configuration file\n"
        "-client [host]\tConnect to a multiplayer game\n"
        "-game_dir [dir]\tSpecify game data directory\n"
        "-g [file.grp]\tLoad additional game data\n"
        "-h [file.def]\tLoad an alternate definitions file\n"
        "-ini [file.ini]\tSpecify an INI file name (default is blood.ini)\n"
        "-j [dir]\t\tAdd a directory to " APPNAME "'s search list\n"
        "-map [file.map]\tLoad an external map file\n"
        "-level [E M]\tLoad an internal map (e.g: 1 3)\n"
        "-mh [file.def]\tInclude an additional definitions module\n"
        "-noautoload\tDisable loading from autoload directory\n"
        "-nodemo\t\tNo Demos\n"
        "-nodudes\tNo monsters\n"
        "-pname\t\tOverride player name setting from config file\n"
        "-validate\t\tRun DOS 1.21 compatibility unit test\n"
        "-rff\t\tSpecify an RFF file for Blood game resources\n"
        "-server [players]\tStart a multiplayer server\n"
        "-startnow\tServer: start the match alone; players join while it runs\n"
        "-latejoin\tServer: start with one other player; more join while the match runs\n"
#ifdef STARTUP_SETUP_WINDOW
        "-setup/nosetup\tEnable or disable startup window\n"
#endif
        "-skill [0-4]\tSet player handicap; Range:0..4; Default:2; (NOT difficulty level.)\n"
        "-snd\t\tSpecify an RFF Sound file name\n"
        "-usecwd\t\tRead data and configuration from current directory\n"
        ;
    static char const s_extras[] = "Usage: " APPBASENAME " [files] [options]\n"
        "Example: " APPBASENAME " -usecwd -cfg myconfig.cfg -map nukeland.map\n\n"
        "Files can be of type [grp|zip|map|def]\n"
        "\n"
        "-mp_mode [0-2]\tSet game mode for multiplayer (0: co-op, 1: bloodbath, 2: teams)\n"
        "-mp_score [1-255]\tSet score/lives limit for multiplayer\n"
        "-mp_time [1-60]\tSet the time length for multiplayer\n"
        "-mp_noexit\tDisables the exit button for multiplayer\n"
        "-mp_noflag\tRemoves the flag for multiplayer teams mode\n"
        "-mp_level [E M]\tSet level for multiplayer (e.g: 1 3)\n"
        "-mp_diff [0-4]\tSet difficulty for multiplayer (0-4)\n"
        "-mp_dudes [0-2]\tSet monster settings for multiplayer (0: none, 1: spawn, 2: respawn)\n"
        "-mp_weaps [0-3]\tSet weapon settings for multiplayer (0: don't respawn, 1: permanent, 2: respawn, 3: respawn with markers)\n"
        "-mp_items [0-2]\tSet item settings for multiplayer (0: don't respawn, 1: respawn, 2: respawn with markers)\n"
        "-mp_spawn [0-2]\tSet the spawn location logic for multiplayer (0: random, 1: smart random, 2: distance)\n"
        "-mp_protect [0-3]\tSet the spawn protect length for multiplayer\n"
        "-mp_spawnweap [0-13]\tSet the weapon players spawn with for multiplayer (0: pitchfork, 1: flare pistol, 2: sawed-off, 3: tommy gun ... 12: random, 13: all weapons)\n"
        "-mp_secwind [0-1]\tSet second wind logic for multiplayer\n"
        "-mp_chaseview\tEnable chase view mode for multiplayer\n"
        "-mp_holstering\tEnable holstering for multiplayer\n"
        "-mp_spectating\tEnable spectating for multiplayer\n"
        "-mp_map [map]\tSet user map path for multiplayer (e.g: filename.map)\n"
        "-mp_mapclient [map]\tOverride user map for multiplayer clients (e.g: filename.map)\n"
        "-netretry\t\tReattempts client connection automatically (hold down escape to end loop)\n"
        "-clientport\tSets the local port used for network binding for clients\n"
#if defined(_WIN32) // Windows only
        "-chatpipe [0-1]\tSet the chatpipe functionality\n"
#endif
        ;
#ifdef WM_MSGBOX_WINDOW
    Bsnprintf(tempbuf, sizeof(tempbuf), APPNAME " %s", s_buildRev);
    wm_msgbox(tempbuf, s);
    wm_msgbox(tempbuf, s_extras);
#else
    LOG_F(INFO, "%s", s);
    LOG_F(INFO, "%s", s_extras);
#endif
#if 0
    puts("Blood Command-line Options:");
    // NUKE-TODO:
    puts("-?            This help");
    //puts("-8250         Enforce obsolete UART I/O");
    puts("-auto         Automatic Network start. Implies -quick");
    //puts("-getopt       Use network game options from file.  Implies -auto");
    puts("-broadcast    Set network to broadcast packet mode");
    puts("-masterslave  Set network to master/slave packet mode");
    //puts("-net          Net mode game");
    //puts("-noaim        Disable auto-aiming");
    //puts("-nocd         Disable CD audio");
    puts("-nodudes      No monsters");
    puts("-nodemo       No Demos");
    puts("-robust       Robust network sync checking");
    puts("-skill        Set player handicap; Range:0..4; Default:2; (NOT difficulty level.)");
    puts("-quick        Skip Intro screens and get right to the game");
    puts("-pname        Override player name setting from config file");
    puts("-map          Specify a user map");
    puts("-validate     Run DOS 1.21 compatibility unit test");
    puts("-art          Specify an art base file name");
    puts("-snd          Specify an RFF Sound file name");
    puts("-RFF          Specify an RFF file for Blood game resources");
    puts("-ini          Specify an INI file name (default is blood.ini)");
#endif
    fputs(NNB_BOTARGS_HELP NNB_NETARGS_HELP, stdout);   // NNBuild: unified multiplayer flags
    exit(0);
}

void ParseOptions(void)
{
    int option;
    char bCustomModDir = 0;
    while ((option = GetOptions(switches)) != -1)
    {
        switch (option)
        {
        case -3:
            ThrowError("Invalid argument: %s", OptFull);
            fallthrough__;
        case 29:
#ifdef USE_QHEAP
            if (OptArgc < 1)
                ThrowError("Missing argument");
            nMaxAlloc = atoi(OptArgv[0]);
            if (!nMaxAlloc)
                nMaxAlloc = 0x2000000;
            break;
#endif
        case 0:
            PrintHelp();
            break;
        //case 19:
        //    byte_148eec = 1;
        case 20: // auto
            bQuickNetStart = 1;
            bQuickStart = 1;
            break;
        case 25:
            bNoDemo = 1;
            break;
        case 18:
            bQuickStart = 1;
            break;
        //case 12:
        //    EightyTwoFifty = 1;
        //    break;
        case 1:
            gPacketMode = PACKETMODE_2;
            break;
        case 80:  // NNBuild: -advertise <masteraddr>
            if (OptArgc >= 1) Net_SetAdvertise(OptArgv[0]);
            break;
        case 81:  // NNBuild: -lobbylist <masteraddr>
            if (OptArgc >= 1) Net_QueryLobby(OptArgv[0]);
            break;
        case 82:  // NNBuild: -joinlobby <masteraddr>
            if (OptArgc >= 1) Net_JoinLobby(OptArgv[0]);
            break;
        case 83:  // NNBuild: -netfile <path> (host offers file to joiners)
            if (OptArgc >= 1) Net_AddNetFile(OptArgv[0]);
            break;
        case 157:
            Net_SetMasterAddr(OptArgv[0]);
            break;
        case 84:  // Startup already handled the headless and instance switches.
            break;
        case 91:  // NNBuild: --startnow: do not wait for players; they join the running match
            gNetStartNow = true;
            gNetLateJoin = true;
            bQuickNetStart = 1; // as -auto: no waiting in the menu either
            bQuickStart = 1;
            break;
        case 92:  // NNBuild: --latejoin: players may join the running match
            gNetLateJoin = true;
            break;
        case 120: // NNBuild: --async (the default)
            gNetAsyncChoice = 1;
            break;
        case 121: // NNBuild: --lockstep
            gNetAsyncChoice = 0;
            break;
        case 122: // NNBuild: --staterate <n>, also as --staterate=<n>: what the number means is said in one place for every game
        {
            if (OptArgc < 1)
                ThrowError("Missing argument");
            nnb_netarg_ctx const cx = {};
            NNB_NetArg(&cx, "--staterate", OptArgv[0]);
            break;
        }
        case 123: // NNBuild: --statekb <n>
        {
            if (OptArgc < 1)
                ThrowError("Missing argument");
            nnb_netarg_ctx const cx = {};
            NNB_NetArg(&cx, "--statekb", OptArgv[0]);
            break;
        }
        case 124: // NNBuild: --nolagcomp
        {
            nnb_netarg_ctx const cx = {};
            NNB_NetArg(&cx, "--nolagcomp", NULL);
            break;
        }
        case 126: // NNBuild: --zeroping [<fields>], also as --zeroping=<fields> (glue/nnbzpfields.h)
        {
            nnb_netarg_ctx const cx = {};
            char arg[64];
            Bsnprintf(arg, sizeof(arg), OptArgc ? "--zeroping=%s" : "--zeroping", OptArgc ? OptArgv[0] : "");
            NNB_NetArg(&cx, arg, NULL);
            break;
        }
        case 125: // NNBuild: -mp_spawnweap <n>: what the menu's "spawn with weapon" offers, for a host started without the menu
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiSpawnWeapon = ClipRange(atoi(OptArgv[0]), 0, 13);
            break;

        case 21:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            strcpy(gPName, OptArgv[0]);
            bCustomName = 1;
            break;
        case 2:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            strcpy(gUserMapFilename, OptArgv[0]);
            bAddUserMap = 1;
            bNoDemo = 1;
            break;
        case 3:
            gPacketMode = PACKETMODE_1;
            break;
        case 4:
            // NNBuild: --level accepts the canonical single-number form (level in the
            // selected/first episode) as well as Blood's original "<episode> <level>" pair.
            if (OptArgc < 1)
                ThrowError("Missing argument");
            if (OptArgc >= 2)
                bUseInternalE = ClipRange(atoi(OptArgv[0]), 1, kMaxEpisodes)-1;
            bUseInternalL = ClipRange(atoi(OptArgv[OptArgc >= 2 ? 1 : 0]), 1, kMaxLevels)-1;
            bUseInternalMap = 1;
            bNoDemo = 1;
            break;
        case 86:  // NNBuild canonical: --volume <e> selects the episode (Blood is episodic)
            if (OptArgc >= 1)
                bUseInternalE = ClipRange(atoi(OptArgv[0]), 1, kMaxEpisodes)-1;
            bUseInternalMap = 1;
            bNoDemo = 1;
            break;
        case 87:  // NNBuild shared player-colour selector
            if (OptArgc >= 1)
                gPlayerColorPreference = ClipRange(atoi(OptArgv[0]), 0, 7);
            break;
        case 88:
            gSetup.fullscreen = 0;
            break;
        case 89:
            gSetup.fullscreen = 1;
            break;
        case 90:
            if (OptArgc >= 1)
            {
                int width = 0, height = 0;
                if (sscanf(OptArgv[0], "%dx%d", &width, &height) == 2 && width >= 320 && height >= 200)
                    gSetup.xdim = width, gSetup.ydim = height;
            }
            break;
        case 30:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gNetPlayers = ClipRange(atoi(OptArgv[0]), 1, kMaxPlayers);
            gNetMode = NETWORK_SERVER;
            break;
        case 31:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gNetMode = NETWORK_CLIENT;
            strncpy(gNetAddress, OptArgv[0], sizeof(gNetAddress)-1);
            break;
        case 14:
            gAutoAim = 0;
            break;
        case 22:
            bNoResend = 0;
            break;
        case 23:
            bSilentAim = 1;
            break;
        case 5:
            gGameOptions.nMonsterSettings = 0;
            break;
        case 85:  // NNBuild: --monsters <n> / -mnst <n>; 0 = no monsters, 1+ = skill
        {
            int const n = (OptArgc >= 1) ? (int)strtol(OptArgv[0], NULL, 0) : 0;  // 1-based: 0 = none, 1 = first skill
            if (n <= 0)
                gGameOptions.nMonsterSettings = 0;
            else
            {
                gGameOptions.nMonsterSettings = 1;
                gSkill = ClipRange(n - 1, 0, 4);
            }
            break;
        }
        case 8:
            gRobust = 1;
            break;
        case 13:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            levelOverrideINI(OptArgv[0]);
            bNoDemo = 1;
            if (!bCustomModDir) // reset custom mod directory if given ini command (and only if game_dir argument has not been parsed before)
                Bsprintf(g_modDir,"/");
            break;
        case 26:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            pUserTiles = (char*)malloc(strlen(OptArgv[0])+1);
            if (!pUserTiles)
                return;
            strcpy(pUserTiles, OptArgv[0]);
            break;
        case 27:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            pUserSoundRFF = (char*)malloc(strlen(OptArgv[0])+1);
            if (!pUserSoundRFF)
                return;
            strcpy(pUserSoundRFF, OptArgv[0]);
            break;
        case 28:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            pUserRFF = (char*)malloc(strlen(OptArgv[0])+1);
            if (!pUserRFF)
                return;
            strcpy(pUserRFF, OptArgv[0]);
            break;
        case 9:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            strcpy(SetupFilename, OptArgv[0]);
            break;
        case 10:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gSkill = ClipRange(strtoul(OptArgv[0], NULL, 0), 0, 4);
            break;
        case 15:
            break;
        case -2:
        {
            const char *k = strrchr(OptFull, '.');
            if (k)
            {
                if (!Bstrcasecmp(k, ".map"))
                {
                    strcpy(gUserMapFilename, OptFull);
                    bAddUserMap = 1;
                    bNoDemo = 1;
                }
                else if (!Bstrcasecmp(k, ".grp") || !Bstrcasecmp(k, ".zip") || !Bstrcasecmp(k, ".pk3") || !Bstrcasecmp(k, ".pk4"))
                {
                    G_AddGroup(OptFull);
                }
                else if (!Bstrcasecmp(k, ".def"))
                {
                    clearDefNamePtr();
                    g_defNamePtr = dup_filename(OptFull);
                    LOG_F(INFO, "Using DEF file \"%s\".", g_defNamePtr);
                    continue;
                }
            }
            else
            {
                strcpy(gUserMapFilename, OptFull);
                bAddUserMap = 1;
                bNoDemo = 1;
            }
            break;
        }
        case 11:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gSkill = ClipRange(strtoul(OptArgv[0], NULL, 0), 0, 4);
            gGameOptions.nDifficulty = gSkill;
            gGameOptions.nEnemyQuantity = gSkill;
            gGameOptions.nEnemyHealth = gSkill;
            break;
        case 32:
            LOG_F(INFO, "Autoload disabled");
            bNoAutoLoad = true;
            break;
        case 33:
            g_useCwd = true;
            break;
        case 34:
        {
            if (OptArgc < 1)
                ThrowError("Missing argument");
            uint32_t j = strtoul(OptArgv[0], NULL, 0);
            MAXCACHE1DSIZE = j<<10;
            LOG_F(INFO, "Cache size: %dkB", j);
            break;
        }
        case 35:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            G_AddGroup(OptArgv[0]);
            break;
        case 36:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            Bstrncpyz(g_modDir, OptArgv[0], sizeof(g_modDir));
            G_AddPath(OptArgv[0]);
            bCustomModDir = 1;
            break;
        case 37:
            gCommandSetup = true;
            break;
        case 38:
            gNoSetup = true;
            gCommandSetup = false;
            break;
        case 39:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gNetPort = strtoul(OptArgv[0], NULL, 0);
            gNetPortOverride = true;
            break;
        case 40:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            G_AddDef(OptArgv[0]);
            break;
        case 41:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            G_AddDefModule(OptArgv[0]);
            break;
        case 42:
            if (OptArgc < 1)
                ThrowError("Missing argument");
            G_AddPath(OptArgv[0]);
            break;
        case 43: // conf, noconsole
            break;
        case 44: // validate
            gDemoRunValidation = true;
            bQuickStart = true;
            bNoDemo = false;
            gNoSetup = true;
            gCommandSetup = false;
            levelOverrideINI("TEST.INI");
            strcpy(g_modDir, "/validatedemos");
            break;
        case 45: // mp_mode
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiModeInit = ClipRange(atoi(OptArgv[0]), 0, 2);
            break;
        case 46: // mp_score
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiScoreLimit = ClipRange(atoi(OptArgv[0]), 1, 255);
            break;
        case 47: // mp_time
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiTimeLimit = ClipRange(atoi(OptArgv[0]), 1, 60);
            break;
        case 48: // mp_noexit
            gMultiModeNoExit = true;
            break;
        case 49: // mp_noflag
            gMultiModeNoFlag = true;
            break;
        case 50: // mp_level
            if (OptArgc < 2)
                ThrowError("Missing argument");
            gMultiEpisodeInit = ClipRange(atoi(OptArgv[0]), 1, kMaxEpisodes)-1;
            gMultiLevelInit = ClipRange(atoi(OptArgv[1]), 1, kMaxLevels)-1;
            break;
        case 51: // mp_difficulty
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiDiffInit = ClipRange(atoi(OptArgv[0]), 0, 4);
            break;
        case 52: // mp_dudes
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiMonsters = ClipRange(atoi(OptArgv[0]), 0, 2);
            break;
        case 53: // mp_weaps
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiWeapons = ClipRange(atoi(OptArgv[0]), 0, 3);
            break;
        case 54: // mp_items
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiItems = ClipRange(atoi(OptArgv[0]), 0, 2);
            break;
        case 55: // mp_spawn
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiSpawnLocation = ClipRange(atoi(OptArgv[0]), 0, 2);
            break;
        case 56: // mp_protect
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiSpawnProtection = ClipRange(atoi(OptArgv[0]), 0, 3);
            break;
        case 57: // mp_secwind
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gMultiSecondWind = ClipRange(atoi(OptArgv[0]), 0, 1);
            break;
        case 58: // mp_chaseview
            gMultiChaseView = true;
            break;
        case 59: // mp_holstering
            gMultiHolstering = true;
            break;
        case 60: // mp_spectating
            gMultiSpectating = true;
            break;
        case 61: // mp_map
            if (OptArgc < 1)
                ThrowError("Missing argument");
            Bstrncpyz(zUserMapName, OptArgv[0], sizeof(zUserMapName));
            break;
        case 62: // mp_mapclient
            if (OptArgc < 1)
                ThrowError("Missing argument");
            Bstrncpyz(gNetMapOverride, OptArgv[0], sizeof(gNetMapOverride));
            break;
        case 63: // netretry
            gNetRetry = true;
            break;
        case 64: // clientport
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gNetPortLocal = strtoul(OptArgv[0], NULL, 0);
            break;
        case 94: // NNBuild: --noweb
            mmulti_allowwebplayers(0);
            break;
        case 95: // NNBuild: --servername <name>: the lobby shows this instead of the host's player name
            if (OptArgc >= 1) Bstrncpyz(gNetServerName, OptArgv[0], sizeof(gNetServerName));
            break;
        case 93: // NNBuild: -cmd <console command>
            if (OptArgc < 1)
                ThrowError("Missing argument");
            if (gNumStartupCommands < (int)ARRAY_SIZE(gStartupCommands))
                gStartupCommands[gNumStartupCommands++] = OptArgv[0];
            break;
        case 65: // chatpipe
#if defined(_WIN32) // Windows only
            if (OptArgc < 1)
                ThrowError("Missing argument");
            gChatPipeUse = OptArgv[0][0] == '1';
#else
            ThrowError("Chatpipe not supported on this platform");
#endif
            break;
        }
    }
    // NNBuild: -map starts a game of one's own on a map. A host means the map of
    // its match with it, as -mp_map (its match ran as a single-player game,
    // and the players who joined were dropped); a player gets the host's.
    if (bAddUserMap && gNetMode != NETWORK_NONE)
    {
        if (gNetMode == NETWORK_SERVER && !zUserMapName[0])
            Bstrncpyz(zUserMapName, gUserMapFilename, sizeof(zUserMapName));
        bAddUserMap = 0;
    }
#if 0
    if (bAddUserMap)
    {
        char zNode[BMAX_PATH];
        char zDir[BMAX_PATH];
        char zFName[BMAX_PATH];
        _splitpath(gUserMapFilename, zNode, zDir, zFName, NULL);
        strcpy(g_modDir, zNode);
        strcat(g_modDir, zDir);
        strcpy(gUserMapFilename, zFName);
    }
#endif
}

#if defined(_WIN32) && defined(DEBUGGINGAIDS)
// See FILENAME_CASE_CHECK in cache1d.c
static int32_t check_filename_casing(void)
{
    return 1;
}
#endif

// Separate input from world simulation on an async client. If a single
// world tick takes the whole frame budget, every row covered by the
// sample must still reach prediction before the next picture.
static bool PublishClientInputs()
{
    if (!ready2send || gQuitGame || gStartNewGame)
        return false;
    // ClockTicks compares whole ticks. After a clock rebase the input
    // deadline can still be a fraction of a tick ahead in that same tick.
    // Only take the accumulated controls if a row will actually use them.
    auto const overdue = totalclock - gNetFifoClock;
    auto const batch = NNB_InputBatch((int32_t)overdue, 0, kTicsPerFrame,
                                      kTicsPerSec * kTicsPerFrame);
    if (!batch.rows)
        return false;
    if (batch.restart)
        gNetFifoClock = totalclock;
    GINPUT pending = gInput;
    gInput = {};
    if (!VanillaMode() && ctrlContinuousTurn())
    {
        // The camera already includes this unsent part (viewUsePredictedAim).
        // Charging it to earlier ticks makes a held turn lurch each time
        // a long frame is followed by a short one.
        gInput.q16turn = batch.remainder(pending.q16turn, overdue.toScale16(), kTicsPerFrame);
        pending.q16turn -= gInput.q16turn;
    }
    for (int rows = batch.rows; rows > 0 && ready2send && !gStartNewGame && !gQuitGame; --rows)
    {
        netGetInput(ctrlNetworkSample(pending, rows), rows);
        gNetFifoClock += kTicsPerFrame;
    }
    return true;
}

void gameRefreshViewInput()
{
    bool const client = netAsync() && myconnectindex != connecthead;
    if (client)
        timerUpdateClock();
    ctrlRefreshViewInput();
    if (client && !gPaused && PublishClientInputs() && !gStartNewGame && !gQuitGame)
        viewUpdatePrediction();
}

int Blood_app_main(int argc, char const * const * argv)
{
    if (!nnbots::prepare(nnbots::Caleb, argc, argv)) return 1;
    char buffer[BMAX_PATH];
    margc = argc;
    margv = argv;
#ifdef _WIN32
#ifndef DEBUGGINGAIDS
    if (!G_CheckCmdSwitch(argc, argv, "-noinstancechecking") && !windowsCheckAlreadyRunning())
    {
#ifdef EDUKE32_STANDALONE
        if (!wm_ynbox(APPNAME, "It looks like " APPNAME " is already running.\n\n"
#else
        if (!wm_ynbox(APPNAME, "It looks like the game is already running.\n\n"
#endif
                      "Are you sure you want to start another copy?"))
            return 3;
    }
#endif

    G_ExtPreInit(argc, argv);

#ifdef DEBUGGINGAIDS
    extern int32_t (*check_filename_casing_fn)(void);
    check_filename_casing_fn = check_filename_casing;
#endif
#endif

#ifdef __APPLE__
    if (!g_useCwd)
    {
        char cwd[BMAX_PATH];
        char *homedir = Bgethomedir();
        if (homedir)
            Bsnprintf(cwd, sizeof(cwd), "%s/Library/Logs/" APPBASENAME ".log", homedir);
        else
            Bstrcpy(cwd, APPBASENAME ".log");
        OSD_SetLogFile(cwd);
        Xfree(homedir);
    }
    else
#endif
    OSD_SetLogFile(APPBASENAME ".log");

    OSD_SetFunctions(NULL,
                     NULL,
                     NULL,
                     NULL,
                     NULL,
                     GAME_clearbackground,
                     BGetTime,
                     GAME_onshowosd);

    wm_setapptitle(APPNAME);

    LOG_F(INFO, APPNAME " %s", s_buildRev);
    PrintBuildInfo();

    memcpy(&gGameOptions, &gSingleGameOptions, sizeof(GAMEOPTIONS));
    bool parseArgs = true;
#if defined(_WIN32)
    const char *arglastslash = argv[1];
    if ((argc == 2) && (argv[1][0] != '-')) // if not provided any arguments and dragged folder over executable, automatically add as a potential mod path
    {
        const size_t arglen = strlen(argv[1]);
        for (size_t i = arglen-1; i > 0; i--) // find last directory path name in argument 
        {
            if ((argv[1][i] == '\\') || (argv[1][i] == '/')) // found the slash, abort
            {
                arglastslash = &argv[1][i+1];
                break;
            }
        }
        G_AddPath(arglastslash);
        parseArgs = false;
    }
#endif
    if (parseArgs)
        ParseOptions();
    G_ExtInit();

    if (!g_useCwd)
        G_AddSearchPaths();

    if (gChatPipeUse)
        ChatPipe_Create();

    // used with binds for fast function lookup
    hash_init(&h_gamefuncs);
    for (bssize_t i=NUMGAMEFUNCTIONS-1; i>=0; i--)
    {
        if (gamefunctions[i][0] == '\0')
            continue;

        char *str = Bstrtolower(Xstrdup(gamefunctions[i]));
        hash_add(&h_gamefuncs,gamefunctions[i],i,0);
        hash_add(&h_gamefuncs,str,i,0);
        Xfree(str);
    }
    
#ifdef STARTUP_SETUP_WINDOW
    int const readSetup =
#endif
    CONFIG_ReadSetup();
    if (bCustomName)
        strcpy(szPlayerName, gPName);

    if (enginePreInit())
    {
#ifdef WM_MSGBOX_WINDOW
        wm_msgbox("Build Engine Initialization Error",
                  "There was a problem initializing the Build engine: %s", engineerrstr);
#endif
        LOG_F(ERROR, "app_main: There was a problem initializing the Build engine: %s", engineerrstr);
        Bexit(2);
    }

    if (Bstrcmp(SetupFilename, SETUPFILENAME))
        LOG_F(INFO, "Using config file \"%s\".", SetupFilename);

    ScanINIFiles();

#ifdef STARTUP_SETUP_WINDOW
    // NNBuild: -nosetup (gNoSetup) also skips the forced first-run window
    // (missing config, readSetup<0) so `-game blood -nosetup` launches directly.
    if ((readSetup < 0 && !gNoSetup) || (!gNoSetup && (configversion != BYTEVERSION || gSetup.forcesetup)) || gCommandSetup)
    {
        if (quitevent || !startwin_run())
        {
            engineUnInit();
            Bexit(0);
        }
        Bstrcpy(gSetup.lastini, pINISelected->zName);
    }
    if (readSetup >= 0)
        gSetup.firstlaunch = 0;
#endif

#if defined(_WIN32)
    if (!parseArgs) // forcefully set game content directory to dragged folder
    {
        Bstrncpyz(g_modDir, arglastslash, sizeof(g_modDir));
        gNoSetup = true; // set this so the content directory is not written to cfg on exit
    }
#endif
    G_LoadGroups(!bNoAutoLoad && !gSetup.noautoload);

    //if (!g_useCwd)
    //    G_CleanupSearchPaths();

    LOG_F(INFO, "Initializing OSD...");

    //Bsprintf(tempbuf, HEAD2 " %s", s_buildRev);
    OSD_SetVersion("Blood", 10, 0);
    OSD_SetParameters(0, 0, 0, 12, 2, 12, OSD_ERROR, OSDTEXT_RED, OSDTEXT_DARKRED, gamefunctions[gamefunc_Show_Console][0] == '\0' ? OSD_PROTECTED : 0);
    registerosdcommands();

    auto const hasSetupFilename = strcmp(SetupFilename, SETUPFILENAME);

    // Not neccessary ?
    // CONFIG_SetDefaultKeys(keydefaults, true);

    system_getcvars();

#ifdef USE_QHEAP
    Resource::heap = new QHeap(nMaxAlloc);
#endif
    gSysRes.Init(pUserRFF ? pUserRFF : "BLOOD.RFF");
    gGuiRes.Init("GUI.RFF");
    gSoundRes.Init(pUserSoundRFF ? pUserSoundRFF : "SOUNDS.RFF");

    HookReplaceFunctions();

    LOG_F(INFO, "Initializing Build 3D engine");
    scrInit();

    LOG_F(INFO, "Creating standard color lookups");
    scrCreateStdColors();
    
    LOG_F(INFO, "Loading tiles");
    if (pUserTiles)
    {
        strcpy(buffer,pUserTiles);
        strcat(buffer,"000.ART"); // NNBuild: the engine puts the file number over these digits; it does not expand "%03i" (see tile.cpp)
        if (!tileInit(0,buffer))
            ThrowError("User specified ART files not found");
    }
    else
    {
        if (!tileInit(0,NULL))
            ThrowError("TILES###.ART files not found");
    }

    LoadExtraArts();
    
    if (tileGetCRC32(2046) != kSplashScreenCRC) // if menu pic has been changed, use over plasma pak default
        gMenuPicnum = 2046;

    levelLoadDefaults();

    loaddefinitionsfile(BLOODWIDESCREENDEF);
    loaddefinitions_game(BLOODWIDESCREENDEF, FALSE);
    loaddefinitionsfile(NOTBLOODDEF);
    loaddefinitions_game(NOTBLOODDEF, FALSE);

    const char *deffile = G_DefFile();
    uint32_t stime = timerGetTicks();
    if (!loaddefinitionsfile(deffile))
    {
        uint32_t etime = timerGetTicks();
        LOG_F(INFO, "Definitions file \"%s\" loaded in %d ms.", deffile, etime-stime);
    }
    loaddefinitions_game(deffile, FALSE);
    if (!bNoAutoLoad && !gSetup.noautoload) // autoload notblood#.def files
    {
        for (int i = 7; i >= 0; i--) // scan for 0-7 def files
        {
            char tempFilename[16] = "";
            sprintf(tempFilename, "notblood%d.def", i);
            stime = timerGetTicks();
            if (loaddefinitionsfile(tempFilename) != 0) // def file not found, skip
                continue;
            uint32_t etime = timerGetTicks();
            LOG_F(INFO, "Definitions file \"%s\" loaded in %d ms.\n", tempFilename, etime-stime);
            loaddefinitions_game(tempFilename, FALSE);
        }
    }

    powerupInit();
    LOG_F(INFO, "Loading cosine table");
    trigInit(gSysRes);
    LOG_F(INFO, "Initializing view subsystem");
    viewInit();
    LOG_F(INFO, "Initializing dynamic fire");
    FireInit();
    LOG_F(INFO, "Initializing weapon animations");
    WeaponInit();
    LoadSaveSetup();
    LoadSavedInfo();
    LoadAutosavedInfo();
    gDemo.LoadDemoInfo();
    LOG_F(INFO, "There are %d demo(s) in the loop", gDemo.nDemosFound);
    LOG_F(INFO, "Loading control setup");
    ctrlInit();
    timerInit(CLOCKTICKSPERSECOND);
    enginecompatibilitymode = ENGINE_19960925;

    if (!hasSetupFilename)
        Bsnprintf(buffer, ARRAY_SIZE(buffer), APPBASENAME "_cvars.cfg");
    else
    {
        char const * const ext = strchr(SetupFilename, '.');
        if (ext != nullptr)
            Bsnprintf(buffer, ARRAY_SIZE(buffer), "%.*s_cvars.cfg", int(ext - SetupFilename), SetupFilename);
        else
            Bsnprintf(buffer, ARRAY_SIZE(buffer), "%s_cvars.cfg", SetupFilename);
    }

    if (OSD_Exec(buffer))
    {
        // temporary fallback to unadorned "settings.cfg"

        if (!hasSetupFilename)
            Bsnprintf(buffer, ARRAY_SIZE(buffer), "settings.cfg");
        else
        {
            char const * const ext = strchr(SetupFilename, '.');
            if (ext != nullptr)
                Bsnprintf(buffer, ARRAY_SIZE(buffer), "%.*s_settings.cfg", int(ext - SetupFilename), SetupFilename);
            else
                Bsnprintf(buffer, ARRAY_SIZE(buffer), "%s_settings.cfg", SetupFilename);
        }

        OSD_Exec(buffer);
    }
    CONFIG_MoveWebKeysOffCtrl();

    // PORT-TODO: CD audio init

    LOG_F(INFO, "Initializing network users");
    if (gNetPortOverride) // do this after cfg has loaded
        Bsnprintf(zNetPortBuffer, sizeof(zNetPortBuffer), "%d", gNetPort);
    netInitialize(true);
    scrSetGameMode(gSetup.fullscreen, gSetup.xdim, gSetup.ydim, gSetup.bpp);
    if (gCustomPalette || gCustomPaletteGrayscale || gCustomPaletteInvert) // load modified palette
        scrCustomizePalette(gCustomPalette % ARRAY_SSIZE(srcCustomPaletteStr), gCustomPaletteCIEDE2000, gCustomPaletteGrayscale, gCustomPaletteInvert);
    scrSetGamma(gGamma);
    gGameMessageMgr.SetState(gMessageState);
    gWeather.Initialize();
    viewResizeView(gViewSize);
    vsync = videoSetVsync(vsync);
    if (g_forceHeadless) // NNBuild: nobody listens to a host without a window
        SoundToggle = MusicToggle = 0;
    else
    {
        LOG_F(INFO, "Initializing sound system");
        sndInit();
    }
    sfxInit();
    gChoke.Init(518, playerHandChoke);
    if (bAddUserMap)
    {
        levelAddUserMap(gUserMapFilename);
        gStartNewGame = 1;
    }
    if (bUseInternalMap)
    {
        bUseInternalE = ClipRange(bUseInternalE, 0, gEpisodeCount-1);
        bUseInternalL = ClipRange(bUseInternalL, 0, gEpisodeInfo[bUseInternalE].nLevels-1);
        levelSetupOptions(bUseInternalE, bUseInternalL);
        levelRestart();
    }
    SetupMenus();
    videoSetViewableArea(0, 0, xdim - 1, ydim - 1);

    OSD_Exec("autoexec.cfg");
    NNB_ApplyRequestedSkin();
    // -cmd <console command> on the command line: after the saved settings, so
    // that it wins over them (the web page's ?cmd= uses it).
    for (int i = 0; i < gNumStartupCommands; i++)
        OSD_Dispatch(gStartupCommands[i]);
    bloodScriptInit();  // NNBuild: --js, the script runtime with this game's services (scripting.cpp)

    if (!bQuickStart && !gSetup.quickstart)
        credLogosDos();
    scrSetDac();
RESTART:
    if (gNetStartNow && gNetMode == NETWORK_SERVER)
        bQuickNetStart = 1;
    netResetState();
    gViewIndex = myconnectindex;
    gMe = gView = &gPlayer[myconnectindex];
    netBroadcastPlayerInfo(myconnectindex);
    if (gNetJoining)   // NNBuild: the host's match is running: take its state instead of waiting for a start
        netLateJoinClient();
    else
    {
        if (numplayers >= 2)   // NNBuild: only announce the wait when it's an actual network game
            LOG_F(INFO, "Waiting for network players!");
        netWaitForEveryone(0);
    }
    if (gRestartGame)
    {
        // Network error
        gQuitGame = false;
        gRestartGame = false;
        netDeinitialize();
        netResetToSinglePlayer();
        goto RESTART;
    }
    UpdateNetworkMenus();
    if (gNetMode == NETWORK_NONE)
        BL_PlayDemoFile();      // the demo asked for, if one is (matchdemo.cpp)
    if (!gDemo.bRecording && gDemo.nDemosFound > 0 && gGameOptions.nGameType == kGameTypeSinglePlayer && !bNoDemo)
        gDemo.SetupPlayback(NULL);
    viewSetCrosshairColor(CrosshairColors.r, CrosshairColors.g, CrosshairColors.b);
    gQuitGame = 0;
    gRestartGame = 0;
    VanillaModeUpdate();
    if (gGameOptions.nGameType != kGameTypeSinglePlayer)
    {
        KB_ClearKeysDown();
        KB_FlushKeyboardQueue();
        keyFlushScans();
    }
    else if (gDemo.bPlaying && !bAddUserMap && !bUseInternalMap && !bNoDemo)
        gDemo.Playback();
    if (gDemo.nDemosFound > 0)
        gGameMenuMgr.Deactivate();
    if (g_forceHeadless && gNetMode == NETWORK_SERVER && !gGameStarted)
    {
        // The server's connection wait has finished. Start with the
        // configured rules without asking a windowless host to use a menu.
        bQuickNetStart = false;
        StartNetGame(nullptr);
    }
    else if (!bAddUserMap && !bUseInternalMap && !gGameStarted)
    {
        gGameMenuMgr.Push(&menuMain, -1);
        if (gGameOptions.nGameType != kGameTypeSinglePlayer)
            gGameMenuMgr.Push(&menuNetStart, 1);
        else if (NNB_StartInSettings())
            gGameMenuMgr.Push(&menuOptions, -1);
        else if (gSetup.firstlaunch)
            gGameMenuMgr.Push(&menuFirstLaunch, -1);
    }
    ready2send = 1;
    static bool frameJustDrawn;
    static int nGammaMenu = !gSetup.quickstart ? 0 : 40;
    while (!gQuitGame)
    {
        bool bDraw;
        if (gGameStarted)
        {
            char gameUpdate = false;
            double const gameUpdateStartTime = timerGetFractionalTicks();
            if (!gPaused)
                viewUpdatePrediction();
            if (numplayers == 1)
                gNetLag.jitter = 0;
            ctrlGetInput();
            bool const remoteClock = netAsync() && myconnectindex != connecthead;
            // A picture can publish inputs after the last simulation pass.
            // Service the corresponding host ticks without waiting for a
            // further local sample (especially at low refresh rates).
            bool const pendingWorld = remoteClock && gNetFifoHead[connecthead] > gNetFifoTail &&
                                      NNB_LockstepDue(&gNetLag, gNetFifoHead[myconnectindex], gNetFifoTail);
            bool const inputDue = remoteClock ? (int32_t)(totalclock - gNetFifoClock) >= 0 : totalclock >= gNetFifoClock;
            if (ready2send && (inputDue || pendingWorld))
            {
                do
                {
                    if (!frameJustDrawn)
                        break;
                    frameJustDrawn = false;
                    GINPUT pending = {};
                    bool const networkInput = numplayers > 1;
                    if (remoteClock)
                        PublishClientInputs();
                    else
                    {
                        pending = gInput;
                        gInput = {};
                    }
                    do
                    {
                        // ctrlGetInput already integrated all the time since
                        // the last sample. Share it across the ticks due now.
                        // Repeating it on each tick multiplied turns and clicks.
                        if (!remoteClock)
                        {
                            int const due = 1 + (int32_t)(totalclock - gNetFifoClock) / kTicsPerFrame;
                            netGetInput(networkInput ? ctrlNetworkSample(pending, due) : pending);
                            gNetFifoClock += kTicsPerFrame;
                        }
                        // The lockstep loop every game shares (glue/nnblockstep.h).
                        while (NNB_LockstepDue(&gNetLag, gNetFifoHead[myconnectindex], gNetFifoTail) && !gStartNewGame && !gQuitGame)
                        {
                            uint32_t present = 0;
                            for (int i = connecthead; i >= 0; i = connectpoint2[i])
                                present |= 1u << i;
                            // Async player: what the match used for our own
                            // player comes with the host's tick inputs.
                            if (netAsync() && myconnectindex != connecthead)
                                present &= ~(1u << myconnectindex);
                            if (!NNB_LockstepReady(present, gNetFifoTail, [](int p) { return gNetFifoHead[p]; }))
                                break;
                            faketimerhandler();
                            // NNBuild: the state stream (network.cpp). A player
                            // takes the host's state of this tick, if it is
                            // here; the tick to run is then the state's, which
                            // may be an earlier one (run again, at once) or,
                            // for a computer far behind, a later one whose
                            // inputs may not be here yet.
                            if (netStreamTick()
                                && !(NNB_LockstepDue(&gNetLag, gNetFifoHead[myconnectindex], gNetFifoTail)
                                     && NNB_LockstepReady(present, gNetFifoTail, [](int p) { return gNetFifoHead[p]; })))
                                break;
                            netLateJoinBeforeTick(); // NNBuild: a newcomer comes in right before the tick it was named for
                            ProcessFrame();
                            netStreamAfterTick(); // NNBuild: the host's state goes to the players when one is due
                            netResyncSlowTick(); // NNBuild: a test's slow machine (NNB_SLOW_TICK)
                            if (remoteClock && NNB_StreamFrameDue(timerGetFractionalTicks() - gameUpdateStartTime, netAheadHold()))
                                break;
                        }
                        // NNBuild: a computer that does not keep up with the
                        // match is in this loop longer every time (each round
                        // has the ticks of the round before to make up for),
                        // seconds in the end, with no frame in between. The
                        // state sync, once a frame otherwise (below), has to
                        // go on here: it is what brings that computer back.
                        if (totalclock >= gNetFifoClock && ready2send)
                            netResyncUpdate();
                    } while (!remoteClock && totalclock >= gNetFifoClock && ready2send);
                    // A clock adjustment can end the loop early.
                    if (!remoteClock && networkInput && ready2send && !gStartNewGame)
                    {
                        gInput.q16turn = fix16_sadd(gInput.q16turn, pending.q16turn);
                        gInput.q16mlook = fix16_sadd(gInput.q16mlook, pending.q16mlook);
                    }
                    gameUpdate = true;
                } while (0);
            }
            if (gameUpdate)
            {
                // NNBuild: this player's new input predicted before a picture
                // is drawn. The blend starts again from the tick before at
                // once (gNetFifoClock went on), and a picture drawn in this
                // round of the loop, before the prediction at its top, showed
                // the view a tick back and then leapt on (80-120 units).
                if (!gPaused)
                    viewUpdatePrediction();
                // NNBuild, zero ping: the match run ahead with this new input
                // (net_ahead.cpp), now, right after a picture: in the time
                // before the next one. Run as the picture was due, it put that
                // picture off by as long as it took. (viewDrawScreen asks
                // again: nothing is run twice.)
                netAheadFrame();
                g_gameUpdateTime = timerGetFractionalTicks() - gameUpdateStartTime;
                if (g_gameUpdateAvgTime < 0.f)
                    g_gameUpdateAvgTime = g_gameUpdateTime;
                g_gameUpdateAvgTime = ((GAMEUPDATEAVGTIMENUMSAMPLES-1.f)*g_gameUpdateAvgTime+g_gameUpdateTime)/((float) GAMEUPDATEAVGTIMENUMSAMPLES);
            }
            bDraw = g_forceHeadless ? headlessFrame() : engineFPSLimit() != 0;
            if (gQuitRequest && gQuitGame)
                videoClearScreen(0);
            else
            {
                if (bDraw && !g_forceHeadless)
                {
                    viewDrawScreen();
                    g_gameUpdateAndDrawTime = timerGetFractionalTicks() - gameUpdateStartTime;
                }
            }
        }
        else
        {
            bDraw = g_forceHeadless ? headlessFrame() : engineFPSLimit() != 0;
            if (bDraw && !g_forceHeadless)
            {
                videoClearScreen(gMenuColor);
                if (gGameMenuMgr.m_bActive && (nGammaMenu < 40))
                    nGammaMenu += 5;
                else if (!gGameMenuMgr.m_bActive && (nGammaMenu > 0))
                    nGammaMenu -= 1;
                static ClockTicks oclock = gFrameClock; gFrameClock = totalclock;
                rotatesprite(160<<16,100<<16,65536,0,gMenuPicnum,gViewDim ? nGammaMenu : 0,0,0xa,0,0,xdim-1,ydim-1);
                gFrameClock = oclock;
            }
            if (gQuitRequest && !gQuitGame)
                netBroadcastMyLogoff(gQuitRequest == 2);
        }
#ifdef __EMSCRIPTEN__
        // Chrome stops scheduling animation frames for a hidden tab.
        // gameHandleEvents normally pumps ENet only on drawn frames.
        // Drain the socket on background wakes too, before the state
        // service below, without drawing or synthesizing player input.
        if (!bDraw && gNetMode == NETWORK_CLIENT)
            netGetPackets();
#endif
        if (bDraw)
        {
            if (gameHandleEvents() && quitevent)
            {
                KB_KeyDown[sc_Escape] = 1;
                quitevent = 0;
            }
            MUSIC_Update();
            CONTROL_BindsEnabled = gInputMode == INPUT_MODE_0;
            switch (gInputMode)
            {
            case INPUT_MODE_1:
            {
                const char bQuickLoadFromMenu = !gGameStarted && (gGameOptions.nGameType == kGameTypeSinglePlayer) && !gGameOptions.bPermaDeath && keyGetState(sc_F9);
                if (gGameMenuMgr.m_bActive)
                    gGameMenuMgr.Process();
                if (bQuickLoadFromMenu)
                    DoQuickLoad(true);
                break;
            }
            case INPUT_MODE_0:
                LocalKeys();
                break;
            default:
                break;
            }
            if (gQuitGame)
                continue;
            if ((gInputMode == INPUT_MODE_0) && gNetNotifyProfileUpdate)
            {
                viewSetMessage("Settings will update on next spawn.", 8, MESSAGE_PRIORITY_INI); // 8: gold
                gNetNotifyProfileUpdate = false;
            }

            if (g_forceHeadless && gNetMode == NETWORK_SERVER)
                OSD_PollStdin();
            OSD_DispatchQueued();
            NNBJS_RunFrame(gGameStarted && !gPaused && gInputMode != INPUT_MODE_1); // NNBuild: scripts' timers, events, player commands
            NNBJS_DispatchCommands();
            netCheckRound();

            if (!gGameStarted)
                ctrlGetInput();

            switch (gInputMode)
            {
            case INPUT_MODE_1:
                if (gGameMenuMgr.m_bActive)
                {
                    if (gGameStarted && gViewDim) // dim background
                        viewDimScreen();
                    gGameMenuMgr.Draw();
                    if (bQuickNetStart && gGameMenuMgr.pActiveMenu == &menuNetStart)
                    {
                        bQuickNetStart = false;
                        if (myconnectindex == connecthead)
                            StartNetGame(NULL);
                    }
                }
                break;
            case INPUT_MODE_2:
                gPlayerMsg.ProcessKeys();
                gPlayerMsg.Draw();
                break;
            case INPUT_MODE_3:
            {
                EPISODEINFO* pEpis = &gEpisodeInfo[gGameOptions.nEpisode];
                LEVELINFO* pMap = &pEpis->levelsInfo[gGameOptions.nLevel];
                if (!pMap->showEndScr)
                {
                    switch (gGameOptions.nGameType)
                    {
                        case kGameTypeSinglePlayer:
                        case kGameTypeCoop:
                            if (numplayers > 1)
                                netWaitForEveryone(0);

                            gEndGameMgr.Finish();
                            break;
                        default:
                            gEndGameMgr.ProcessKeys();
                            gEndGameMgr.Draw();
                            break;
                    }
                }
                else
                {
                    gEndGameMgr.ProcessKeys();
                    gEndGameMgr.Draw();
                }
                break;
            }
            default:
                break;
            }
            frameJustDrawn = true;
            if (!g_forceHeadless)
            {
                videoNextPage();
                netAheadAfterPicture();
            }
        }
        //scrNextPage();
        if (TestBitString(gotpic, 2342))
        {
            FireProcess();
            ClearBitString(gotpic, 2342);
        }
        //if (byte_148e29 && gStartNewGame)
        //{
        //    gStartNewGame = 0;
        //    gQuitGame = 1;
        //}
        if (g_nnbDemoPlay[0] && gNetMode == NETWORK_NONE)   // a demo is asked for in the running game: from the start (RESTART, above)
        {
            gGameMenuMgr.Deactivate();
            gQuitGame = gRestartGame = true;
            break;
        }
        netLateJoinUpdate(); // Finish roster changes before switching maps.
        if (gStartNewGame)
            StartLevel(&gGameOptions);
        netResyncUpdate();   // NNBuild: state sync, the host's state repairs a player's in place
    }
    ready2send = 0;
    BL_DemoStop();
    if (gDemo.bRecording)
        gDemo.Close();
    if (gRestartGame)
    {
        UpdateDacs(0, true);
        sndStopSong();
        FX_StopAllSounds();
        gQuitGame = 0;
        gQuitRequest = 0;
        gRestartGame = 0;
        gGameStarted = 0;
        VanillaModeUpdate();
        levelSetupOptions(0,0);
        while (gGameMenuMgr.m_bActive)
        {
            gGameMenuMgr.Process();
            if (engineFPSLimit())
            {
                gameHandleEvents();
                videoClearScreen(0);
                gGameMenuMgr.Draw();
                videoNextPage();
            }
        }
        if (gGameOptions.nGameType != kGameTypeSinglePlayer)
        {
            if (!gDemo.bRecording && gDemo.nDemosFound > 0 && gGameOptions.nGameType == kGameTypeSinglePlayer && !bNoDemo)
                gDemo.NextDemo();
            videoSetViewableArea(0,0,xdim-1,ydim-1);
            scrSetDac();
        }
        goto RESTART;
    }
    ShutDown();

    return 0;
}

static int32_t S_DefineAudioIfSupported(char *fn, const char *name)
{
#if !defined HAVE_FLAC || !defined HAVE_VORBIS
    const char *extension = Bstrrchr(name, '.');
# if !defined HAVE_FLAC
    if (extension && !Bstrcasecmp(extension, ".flac"))
        return -2;
# endif
# if !defined HAVE_VORBIS
    if (extension && !Bstrcasecmp(extension, ".ogg"))
        return -2;
# endif
#endif
    Bstrncpy(fn, name, BMAX_PATH);
    return 0;
}

// Returns:
//   0: all OK
//  -1: ID declaration was invalid:
static int32_t S_DefineMusic(const char *ID, const char *name)
{
    int32_t sel = MUS_FIRST_SPECIAL;

    Bassert(ID != NULL);

    if (!Bstrcmp(ID,"intro"))
    {
        sel = MUS_INTRO;
    }
    else if (!Bstrcmp(ID,"loading"))
    {
        sel = MUS_LOADING;
    }
    else
    {
        sel = levelGetMusicIdx(ID);
        if (sel < 0)
            return -1;
    }

    int nEpisode = sel/kMaxLevels;
    int nLevel = sel%kMaxLevels;
    return S_DefineAudioIfSupported(gEpisodeInfo[nEpisode].levelsInfo[nLevel].Song, name);
}

static int parsedefinitions_game(scriptfile *, int);

static void parsedefinitions_game_include(const char * fileName, scriptfile * /*pScript*/, const char * /*cmdtokptr*/, int const firstPass)
{
    scriptfile *included = scriptfile_fromfile(fileName);

    if (included)
    {
        parsedefinitions_game(included, firstPass);
        scriptfile_close(included);
    }
}

#if 0
static void parsedefinitions_game_animsounds(scriptfile *pScript, const char * blockEnd, char const * fileName, dukeanim_t * animPtr)
{
    Bfree(animPtr->sounds);

    size_t numPairs = 0, allocSize = 4;

    animPtr->sounds = (animsound_t *)Xmalloc(allocSize * sizeof(animsound_t));
    animPtr->numsounds = 0;

    int defError = 1;
    uint16_t lastFrameNum = 1;

    while (pScript->textptr < blockEnd)
    {
        int32_t frameNum;
        int32_t soundNum;

        // HACK: we've reached the end of the list
        //  (hack because it relies on knowledge of
        //   how scriptfile_* preprocesses the text)
        if (blockEnd - pScript->textptr == 1)
            break;

        // would produce error when it encounters the closing '}'
        // without the above hack
        if (scriptfile_getnumber(pScript, &frameNum))
            break;

        defError = 1;

        if (scriptfile_getsymbol(pScript, &soundNum))
            break;

        // frame numbers start at 1 for us
        if (frameNum <= 0)
        {
            LOG_F(ERROR, "%s:%d: error: frame number must be greater than zero",
                         pScript->filename, scriptfile_getlinum(pScript, pScript->ltextptr));
            break;
        }

        if (frameNum < lastFrameNum)
        {
            LOG_F(ERROR, "%s:%d: error: frame numbers must be in (not necessarily strictly) ascending order",
                         pScript->filename, scriptfile_getlinum(pScript, pScript->ltextptr));
            break;
        }

        lastFrameNum = frameNum;

        if ((unsigned)soundNum >= MAXSOUNDS && soundNum != -1)
        {
            LOG_F(ERROR, "%s:%d: error: sound number #%d invalid",
                         pScript->filename, scriptfile_getlinum(pScript, pScript->ltextptr),
                         soundNum);
            break;
        }

        if (numPairs >= allocSize)
        {
            allocSize *= 2;
            animPtr->sounds = (animsound_t *)Xrealloc(animPtr->sounds, allocSize * sizeof(animsound_t));
        }

        defError = 0;

        animsound_t & sound = animPtr->sounds[numPairs];
        sound.frame = frameNum;
        sound.sound = soundNum;

        ++numPairs;
    }

    if (!defError)
    {
        animPtr->numsounds = numPairs;
        // LOG_F(ERROR, "Defined sound sequence for hi-anim \"%s\" with %d frame/sound pairs",
        //           hardcoded_anim_tokens[animnum].text, numpairs);
    }
    else
    {
        DO_FREE_AND_NULL(animPtr->sounds);
        LOG_F(ERROR, "Failed defining sound sequence for anim \"%s\".", fileName);
    }
}

#endif

static int parsedefinitions_game(scriptfile *pScript, int firstPass)
{
    int   token;
    char *pToken;

    static const tokenlist tokens[] =
    {
        { "include",         T_INCLUDE          },
        { "#include",        T_INCLUDE          },
        { "includedefault",  T_INCLUDEDEFAULT   },
        { "#includedefault", T_INCLUDEDEFAULT   },
        { "loadgrp",         T_LOADGRP          },
        { "cachesize",       T_CACHESIZE        },
        { "noautoload",      T_NOAUTOLOAD       },
        { "music",           T_MUSIC            },
        { "sound",           T_SOUND            },
        //{ "cutscene",        T_CUTSCENE         },
        //{ "animsounds",      T_ANIMSOUNDS       },
        { "renamefile",      T_RENAMEFILE       },
        { "globalgameflags", T_GLOBALGAMEFLAGS  },
        { "rffdefineid",     T_RFFDEFINEID      },
        { "tilefromtexture", T_TILEFROMTEXTURE  },
    };

    static const tokenlist soundTokens[] =
    {
        { "id",       T_ID },
        { "file",     T_FILE },
        { "minpitch", T_MINPITCH },
        { "maxpitch", T_MAXPITCH },
        { "priority", T_PRIORITY },
        { "type",     T_TYPE },
        { "distance", T_DISTANCE },
        { "volume",   T_VOLUME },
    };

#if 0
    static const tokenlist animTokens [] =
    {
        { "delay",         T_DELAY },
        { "aspect",        T_ASPECT },
        { "sounds",        T_SOUND },
        { "forcefilter",   T_FORCEFILTER },
        { "forcenofilter", T_FORCENOFILTER },
        { "texturefilter", T_TEXTUREFILTER },
    };
#endif

    do
    {
        token  = getatoken(pScript, tokens, ARRAY_SIZE(tokens));
        pToken = pScript->ltextptr;

        switch (token)
        {
        case T_LOADGRP:
        {
            char *fileName;

            pathsearchmode = 1;
            if (!scriptfile_getstring(pScript,&fileName) && firstPass)
            {
                if (initgroupfile(fileName) == -1)
                    LOG_F(WARNING, "Could not find file \"%s\".", fileName);
                else
                {
                    LOG_F(INFO, "Using file \"%s\" as game data.", fileName);
                    if (!bNoAutoLoad && !gSetup.noautoload)
                        G_DoAutoload(fileName);
                }
            }

            pathsearchmode = 0;
        }
        break;
        case T_CACHESIZE:
        {
            int32_t cacheSize;

            if (scriptfile_getnumber(pScript, &cacheSize) || !firstPass)
                break;

            if (cacheSize > 0)
                MAXCACHE1DSIZE = cacheSize << 10;
        }
        break;
        case T_INCLUDE:
        {
            char *fileName;

            if (!scriptfile_getstring(pScript, &fileName))
                parsedefinitions_game_include(fileName, pScript, pToken, firstPass);

            break;
        }
        case T_INCLUDEDEFAULT:
        {
            parsedefinitions_game_include(G_DefaultDefFile(), pScript, pToken, firstPass);
            break;
        }
        case T_NOAUTOLOAD:
            if (firstPass)
                bNoAutoLoad = true;
            break;
        case T_MUSIC:
        {
            char *tokenPtr = pScript->ltextptr;
            char *musicID  = NULL;
            char *fileName = NULL;
            char *musicEnd;

            if (scriptfile_getbraces(pScript, &musicEnd))
                break;

            while (pScript->textptr < musicEnd)
            {
                switch (getatoken(pScript, soundTokens, ARRAY_SIZE(soundTokens)))
                {
                    case T_ID: scriptfile_getstring(pScript, &musicID); break;
                    case T_FILE: scriptfile_getstring(pScript, &fileName); break;
                }
            }

            if (!firstPass)
            {
                if (musicID==NULL)
                {
                    LOG_F(ERROR, "%s:%d: error: missing ID for music definition",
                                 pScript->filename, scriptfile_getlinum(pScript, tokenPtr));
                    break;
                }

                if (fileName == NULL || check_file_exist(fileName))
                    break;

                if (S_DefineMusic(musicID, fileName) == -1)
                    LOG_F(ERROR, "%s:%d: error: invalid music ID",
                                 pScript->filename, scriptfile_getlinum(pScript, tokenPtr));
            }
        }
        break;

        case T_RFFDEFINEID:
        {
            char *resName = NULL;
            char *resType = NULL;
            char *rffName = NULL;
            int resID;

            if (scriptfile_getstring(pScript, &resName))
                break;

            if (scriptfile_getstring(pScript, &resType))
                break;

            if (scriptfile_getnumber(pScript, &resID))
                break;

            if (scriptfile_getstring(pScript, &rffName))
                break;

            if (!firstPass)
            {
                if (!Bstrcasecmp(rffName, "SYSTEM"))
                    gSysRes.AddExternalResource(resName, resType, resID);
                else if (!Bstrcasecmp(rffName, "SOUND"))
                    gSoundRes.AddExternalResource(resName, resType, resID);
            }
        }
        break;

        case T_TILEFROMTEXTURE:
        {
            char *texturetokptr = pScript->ltextptr, *textureend;
            int32_t tile = -1;
            int32_t havesurface = 0, havevox = 0, haveview = 0, haveshade = 0;
            int32_t surface = 0, vox = 0, view = 0, shade = 0;
            int32_t tile_crc32 = 0;
            vec2_t  tile_size{};
            uint8_t have_crc32 = 0;
            uint8_t have_size = 0;

            static const tokenlist tilefromtexturetokens[] =
            {
                { "surface", T_SURFACE },
                { "voxel",   T_VOXEL },
                { "ifcrc",   T_IFCRC },
                { "view",    T_VIEW },
                { "shade",   T_SHADE },
            };

            if (scriptfile_getsymbol(pScript,&tile)) break;
            if (scriptfile_getbraces(pScript,&textureend)) break;
            while (pScript->textptr < textureend)
            {
                int32_t token = getatoken(pScript,tilefromtexturetokens,ARRAY_SIZE(tilefromtexturetokens));
                switch (token)
                {
                case T_IFCRC:
                    scriptfile_getsymbol(pScript, &tile_crc32);
                    have_crc32 = 1;
                    break;
                case T_IFMATCH:
                {
                    char *ifmatchend;

                    static const tokenlist ifmatchtokens[] =
                    {
                        { "crc32",           T_CRC32 },
                        { "size",            T_SIZE },
                    };

                    if (scriptfile_getbraces(pScript,&ifmatchend)) break;
                    while (pScript->textptr < ifmatchend)
                    {
                        int32_t token = getatoken(pScript,ifmatchtokens,ARRAY_SIZE(ifmatchtokens));
                        switch (token)
                        {
                        case T_CRC32:
                            scriptfile_getsymbol(pScript, &tile_crc32);
                            have_crc32 = 1;
                            break;
                        case T_SIZE:
                            scriptfile_getsymbol(pScript, &tile_size.x);
                            scriptfile_getsymbol(pScript, &tile_size.y);
                            have_size = 1;
                            break;
                        default:
                            break;
                        }
                    }
                    break;
                }
                case T_SURFACE:
                    havesurface = 1;
                    scriptfile_getsymbol(pScript, &surface);
                    break;
                case T_VOXEL:
                    havevox = 1;
                    scriptfile_getsymbol(pScript, &vox);
                    break;
                case T_VIEW:
                    haveview = 1;
                    scriptfile_getsymbol(pScript, &view);
                    break;
                case T_SHADE:
                    haveshade = 1;
                    scriptfile_getsymbol(pScript, &shade);
                    break;
                }
            }

            if (!firstPass)
            {
                if (EDUKE32_PREDICT_FALSE((unsigned)tile >= MAXUSERTILES))
                {
                    LOG_F(ERROR, "%s:%d: error: missing or invalid 'tile number' for texture definition",
                                 pScript->filename, scriptfile_getlinum(pScript, texturetokptr));
                    break;
                }

                if (have_crc32)
                {
                    int32_t const orig_crc32 = tileGetCRC32(tile);
                    if (orig_crc32 != tile_crc32)
                    {
                        // LOG_F(INFO, "CRC32 of tile %d doesn't match! CRC32: %d, Expected: %d", tile, orig_crc32, tile_crc32);
                        break;
                    }
                }

                if (have_size)
                {
                    vec2_16_t const orig_size = tileGetSize(tile);
                    if (orig_size.x != tile_size.x && orig_size.y != tile_size.y)
                    {
                        // LOG_F(INFO, "Size of tile %d doesn't match! Size: (%d, %d), Expected: (%d, %d)", tile, orig_size.x, orig_size.y, tile_size.x, tile_size.y);
                        break;
                    }
                }

                if (havesurface)
                    surfType[tile] = surface;
                if (havevox)
                    voxelIndex[tile] = vox;
                if (haveshade)
                    tileShade[tile] = shade;
                if (haveview)
                    picanm[tile].extra = view&7;
            }
        }
        break;

#if 0
        case T_CUTSCENE:
        {
            char *fileName = NULL;

            scriptfile_getstring(pScript, &fileName);

            char *animEnd;

            if (scriptfile_getbraces(pScript, &animEnd))
                break;

            if (!firstPass)
            {
                dukeanim_t *animPtr = Anim_Find(fileName);

                if (!animPtr)
                {
                    animPtr = Anim_Create(fileName);
                    animPtr->framedelay = 10;
                    animPtr->frameflags = 0;
                }

                int32_t temp;

                while (pScript->textptr < animEnd)
                {
                    switch (getatoken(pScript, animTokens, ARRAY_SIZE(animTokens)))
                    {
                        case T_DELAY:
                            scriptfile_getnumber(pScript, &temp);
                            animPtr->framedelay = temp;
                            break;
                        case T_ASPECT:
                        {
                            double dtemp, dtemp2;
                            scriptfile_getdouble(pScript, &dtemp);
                            scriptfile_getdouble(pScript, &dtemp2);
                            animPtr->frameaspect1 = dtemp;
                            animPtr->frameaspect2 = dtemp2;
                            break;
                        }
                        case T_SOUND:
                        {
                            char *animSoundsEnd = NULL;
                            if (scriptfile_getbraces(pScript, &animSoundsEnd))
                                break;
                            parsedefinitions_game_animsounds(pScript, animSoundsEnd, fileName, animPtr);
                            break;
                        }
                        case T_FORCEFILTER:
                            animPtr->frameflags |= CUTSCENE_FORCEFILTER;
                            break;
                        case T_FORCENOFILTER:
                            animPtr->frameflags |= CUTSCENE_FORCENOFILTER;
                            break;
                        case T_TEXTUREFILTER:
                            animPtr->frameflags |= CUTSCENE_TEXTUREFILTER;
                            break;
                    }
                }
            }
            else
                pScript->textptr = animEnd;
        }
        break;
        case T_ANIMSOUNDS:
        {
            char *tokenPtr     = pScript->ltextptr;
            char *fileName     = NULL;

            scriptfile_getstring(pScript, &fileName);
            if (!fileName)
                break;

            char *animSoundsEnd = NULL;

            if (scriptfile_getbraces(pScript, &animSoundsEnd))
                break;

            if (firstPass)
            {
                pScript->textptr = animSoundsEnd;
                break;
            }

            dukeanim_t *animPtr = Anim_Find(fileName);

            if (!animPtr)
            {
                LOG_F(ERROR, "%s:%d: error: expected animation filename",
                             pScript->filename, scriptfile_getlinum(pScript, tokenPtr));
                break;
            }

            parsedefinitions_game_animsounds(pScript, animSoundsEnd, fileName, animPtr);
        }
        break;
        case T_SOUND:
        {
            char *tokenPtr = pScript->ltextptr;
            char *fileName = NULL;
            char *musicEnd;

            double volume = 1.0;

            int32_t soundNum = -1;
            int32_t maxpitch = 0;
            int32_t minpitch = 0;
            int32_t priority = 0;
            int32_t type     = 0;
            int32_t distance = 0;

            if (scriptfile_getbraces(pScript, &musicEnd))
                break;

            while (pScript->textptr < musicEnd)
            {
                switch (getatoken(pScript, soundTokens, ARRAY_SIZE(soundTokens)))
                {
                    case T_ID:       scriptfile_getsymbol(pScript, &soundNum); break;
                    case T_FILE:     scriptfile_getstring(pScript, &fileName); break;
                    case T_MINPITCH: scriptfile_getsymbol(pScript, &minpitch); break;
                    case T_MAXPITCH: scriptfile_getsymbol(pScript, &maxpitch); break;
                    case T_PRIORITY: scriptfile_getsymbol(pScript, &priority); break;
                    case T_TYPE:     scriptfile_getsymbol(pScript, &type);     break;
                    case T_DISTANCE: scriptfile_getsymbol(pScript, &distance); break;
                    case T_VOLUME:   scriptfile_getdouble(pScript, &volume);   break;
                }
            }

            if (!firstPass)
            {
                if (soundNum==-1)
                {
                    LOG_F(ERROR, "%s:%d: error: missing ID for sound definition",
                                 pScript->filename, scriptfile_getlinum(pScript, tokenPtr));
                    break;
                }

                if (fileName == NULL || check_file_exist(fileName))
                    break;

                // maybe I should have just packed this into a sound_t and passed a reference...
                if (S_DefineSound(soundNum, fileName, minpitch, maxpitch, priority, type, distance, volume) == -1)
                    LOG_F(ERROR, "%s:%d: error: invalid sound ID",
                                 pScript->filename, scriptfile_getlinum(pScript, tokenPtr));
            }
        }
        break;
#endif
        case T_GLOBALGAMEFLAGS: scriptfile_getnumber(pScript, &blood_globalflags); break;
        case T_EOF: return 0;
        default: break;
        }
    }
    while (1);

    return 0;
}

int loaddefinitions_game(const char *fileName, int32_t firstPass)
{
    scriptfile *pScript = scriptfile_fromfile(fileName);

    if (pScript)
        parsedefinitions_game(pScript, firstPass);

    for (char const * m : g_defModules)
        parsedefinitions_game_include(m, NULL, "null", firstPass);

    if (pScript)
        scriptfile_close(pScript);

    scriptfile_clearsymbols();

    return 0;
}

INICHAIN *pINIChain;
INICHAIN const*pINISelected;
int nINICount = 0;

const char *pzCrypticArts[] = {
    "CPART07.AR_", "CPART15.AR_"
};

INIDESCRIPTION gINIDescription[] = {
    { "BLOOD: One Unit Whole Blood", "BLOOD.INI", NULL, 0 },
    { "Cryptic Passage", "CRYPTIC.INI", pzCrypticArts, ARRAY_SSIZE(pzCrypticArts) },
    { "Death Wish", "DW.INI", NULL, 0 },
};

bool AddINIFile(const char *pzFile, bool bForce = false)
{
    char *pzFN;
    struct Bstat st;
    static INICHAIN *pINIIter = NULL;
    if (!bForce)
    {
        if (findfrompath(pzFile, &pzFN)) return false; // failed to resolve the filename
        if (Bstat(pzFN, &st))
        {
            Xfree(pzFN);
            return false;
        } // failed to stat the file
        Xfree(pzFN);
        IniFile *pTempIni = new IniFile(pzFile);
        if (!pTempIni->FindSection("Episode1"))
        {
            delete pTempIni;
            return false;
        }
        delete pTempIni;
    }
    if (!pINIChain)
        pINIIter = pINIChain = new INICHAIN;
    else
        pINIIter = pINIIter->pNext = new INICHAIN;
    pINIIter->pNext = NULL;
    pINIIter->pDescription = NULL;
    Bstrncpy(pINIIter->zName, pzFile, BMAX_PATH);
    for (int i = 0; i < ARRAY_SSIZE(gINIDescription); i++)
    {
        if (!Bstrncasecmp(pINIIter->zName, gINIDescription[i].pzFilename, BMAX_PATH))
        {
            pINIIter->pDescription = &gINIDescription[i];
            break;
        }
    }
    return true;
}

void ScanINIFiles(void)
{
    nINICount = 0;
    BUILDVFS_FIND_REC *pINIList = klistpath("/", "*.ini", BUILDVFS_FIND_FILE);
    pINIChain = NULL;
    bool bINIExists = false;
    for (auto pIter = pINIList; pIter; pIter = pIter->next)
    {
        if (!Bstrncasecmp(BloodIniFile, pIter->name, BMAX_PATH))
        {
            bINIExists = true;
        }
        AddINIFile(pIter->name);
    }

    if ((bINIOverride && !bINIExists) || !pINIList)
    {
        AddINIFile(BloodIniFile, true);
    }
    klistfree(pINIList);
    pINISelected = pINIChain;
    for (auto pIter = pINIChain; pIter; pIter = pIter->pNext)
    {
        if (!bINIOverride && !Bstrncasecmp(gSetup.lastini, pIter->zName, BMAX_PATH))
        {
            pINISelected = pIter;
            break;
        }
        else if (!Bstrncasecmp(BloodIniFile, pIter->zName, BMAX_PATH)) // fallback to selecting blood.ini if last ini was not found
            pINISelected = pIter;
    }
}

bool LoadArtFile(const char *pzFile)
{
    int hFile = kopen4loadfrommod(pzFile, 0);
    if (hFile == -1)
    {
        LOG_F(ERROR, "Can't open extra art file:\"%s\"", pzFile);
        return false;
    }
    artheader_t artheader;
    int nStatus = artReadHeader(hFile, pzFile, &artheader);
    if (nStatus != 0)
    {
        kclose(hFile);
        LOG_F(ERROR, "Error reading extra art file:\"%s\"", pzFile);
        return false;
    }
    for (int i = artheader.tilestart; i <= artheader.tileend; i++)
        tileDelete(i);
    artReadManifest(hFile, &artheader);
    artPreloadFile(hFile, &artheader);
    for (int i = artheader.tilestart; i <= artheader.tileend; i++)
        tileUpdatePicSiz(i);
    kclose(hFile);
    return true;
}

void LoadExtraArts(void)
{
    if (!pINISelected->pDescription)
        return;
    for (int i = 0; i < pINISelected->pDescription->nArts; i++)
    {
        const bool bFoundArt = LoadArtFile(pINISelected->pDescription->pzArts[i]);
        if (!bFoundArt)
            ThrowError("Cound not find %s", pINISelected->pDescription->pzArts[i]);
    }
}

void VanillaModeUpdate(void)
{
    const bool bSinglePlayer = (gGameOptions.nGameType == kGameTypeSinglePlayer) && (numplayers == 1);

    bVanilla = 0;
    bDemoState = gDemo.bPlaying || gDemo.bRecording;

    if (gVanilla == 2) // vanilla mode override, always return true (except for multiplayer)
        bVanilla = bSinglePlayer ? 2 : 0;
    else  // fallback on single-player global vanilla mode settings
        bVanilla = bDemoState || (gVanilla && bSinglePlayer);
}

bool WeaponsNotBlood(void) {
    return gGameOptions.nWeaponsVer == 1; // notblood's enhanced weapon behavior
}

bool WeaponsV10x(void) {
    return gGameOptions.nWeaponsVer == 2; // V1.0x style weapon behavior
}

bool ProjectilesNotBlood(void) {
    return gGameOptions.nProjectileBehavior == 1; // notblood's projectile collision
}

bool ProjectilesRaze(void) {
    return gGameOptions.nProjectileBehavior == 2; // raze's projectile collision
}

bool EnemiesNBlood(void) {
    return gGameOptions.nEnemyBehavior >= 1; // nblood's enemies
}

bool EnemiesNotBlood(void) {
    return gGameOptions.nEnemyBehavior == 2; // notblood's enemies
}

bool fileExistsRFF(int id, const char *ext) {
    return gSysRes.Lookup(id, ext);
}

int sndTryPlaySpecialMusic(int nMusic)
{
    int nEpisode = nMusic/kMaxLevels;
    int nLevel = nMusic%kMaxLevels;
    if (!sndPlaySong(gEpisodeInfo[nEpisode].levelsInfo[nLevel].Song, true))
    {
        strncpy(gGameOptions.zLevelSong, gEpisodeInfo[nEpisode].levelsInfo[nLevel].Song, BMAX_PATH);
        return 0;
    }
    return 1;
}

void sndPlaySpecialMusicOrNothing(int nMusic)
{
    int nEpisode = nMusic/kMaxLevels;
    int nLevel = nMusic%kMaxLevels;
    if (sndTryPlaySpecialMusic(nMusic))
    {
        sndStopSong();
        strncpy(gGameOptions.zLevelSong, gEpisodeInfo[nEpisode].levelsInfo[nLevel].Song, BMAX_PATH);
    }
}
