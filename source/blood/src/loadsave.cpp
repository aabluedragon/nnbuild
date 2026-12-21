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
#include <stdio.h>
#include "build.h"
#include "compat.h"
#include "crc32.h"
#include "lz4.h"
#include "mmulti.h"
#include "nnbstate.h"   // nnb_scratch_t, nnb_spare_t
#include "common_game.h"
#include "config.h"
#include "ai.h"
#include "asound.h"
#include "blood.h"
#include "demo.h"
#include "globals.h"
#include "db.h"
#include "messages.h"
#include "menu.h"
#include "network.h"
#include "loadsave.h"
#include "resource.h"
#include "screen.h"
#include "sectorfx.h"
#include "seq.h"
#include "sfx.h"
#include "sound.h"
#include "view.h"
#include "weather.h"
#include "player.h"
#ifdef NOONE_EXTENSIONS
#include "nnexts.h"
#endif

#define LZ4_THRESHOLD_SIZE (0x8000)

GAMEOPTIONS gSaveGameOptions[kMaxLoadSaveSlot];
int gSaveGameProfileSkill[kMaxLoadSaveSlot];
char *gSaveGamePic[kMaxLoadSaveSlot];
unsigned int gSavedOffset = 0;

LoadSave LoadSave::head(123);
FILE *LoadSave::hSFile = NULL;
int LoadSave::hLFile = -1;
bool LoadSave::bNetSnapshot = false;
bool LoadSave::bNetRepair = false;
bool LoadSave::bNetRepairFailed = false;
char *LoadSave::pMemSave = NULL;
int LoadSave::nMemSaveSize = 0;
int LoadSave::nMemSaveCap = 0;
const char *LoadSave::pMemLoad = NULL;
int LoadSave::nMemLoadSize = 0;
int LoadSave::nMemLoadPos = 0;

// The bytes of a saved game come from a file, or from memory for the state of
// a network match (LoadNetSnapshot).
void LoadSave::RawRead(void *pData, int nSize)
{
    if (pMemLoad)
    {
        if (nSize < 0 || nSize > nMemLoadSize - nMemLoadPos)
            ThrowError("Error reading the state of the network game.");
        memcpy(pData, pMemLoad + nMemLoadPos, nSize);
        nMemLoadPos += nSize;
        return;
    }
    dassert(hLFile != -1);
    if (kread(hLFile, pData, nSize) != nSize)
        ThrowError("Error reading save file.");
}

void LoadSave::RawWrite(void const *pData, int nSize)
{
    if (bNetSnapshot && hSFile == NULL)
    {
        if (nMemSaveSize + nSize > nMemSaveCap)
        {
            nMemSaveCap = max(nMemSaveCap * 2, nMemSaveSize + nSize + 0x10000);
            pMemSave = (char *)Xrealloc(pMemSave, nMemSaveCap);
        }
        memcpy(pMemSave + nMemSaveSize, pData, nSize);
        nMemSaveSize += nSize;
        return;
    }
    dassert(hSFile != NULL);
    if (fwrite(pData, 1, nSize, hSFile) != (size_t)nSize)
        ThrowError("File error #%d writing save file.", errno);
}

void LoadSave::Save(void)
{
    ThrowError("Pure virtual function called");
}

void LoadSave::Load(void)
{
    ThrowError("Pure virtual function called");
}

void LoadSave::Read(void *pData, int nSize)
{
    // (A state taken in place is not packed block by block: Write.)
    while (nSize >= LZ4_THRESHOLD_SIZE && !bNetRepair)
    {
        int nCompSize;
        RawRead((void *)&nCompSize, sizeof(nCompSize));
        nCompSize = B_LITTLE32(nCompSize);
        if (nCompSize >= nSize || nCompSize < 0)
            ThrowError("Error reading size file compress offset.");
        if (nCompSize == 0) // uncompressed data
            break;

        void *pIn = Xaligned_alloc(16, nCompSize);
        if (!pIn)
        {
            ThrowError("File error #%d could not allocate %d bytes.", errno, nCompSize);
            return;
        }
        RawRead(pIn, nCompSize);
        LZ4_decompress_safe((const char *)pIn, (char *)pData, nCompSize, nSize);
        Xaligned_free(pIn);
        return;
    }
    RawRead(pData, nSize);
}

void LoadSave::Write(void const *pData, int nSize)
{
    // NNBuild: the state a player takes in place (state sync) goes as its
    // difference from the last one, which the network layer packs as a whole
    // (glue/nnbresync.h). Packed block by block, two states that differ in a
    // few bytes would share almost none.
    while (nSize >= LZ4_THRESHOLD_SIZE && !bNetRepair)
    {
        int nCompSize = LZ4_compressBound(nSize);
        void *pOut = Xaligned_alloc(16, nCompSize);
        if (!pOut)
        {
            nCompSize = 0;
            RawWrite((void *)&nCompSize, sizeof(nCompSize));
            break;
        }
        nCompSize = LZ4_compress_fast((const char *)pData, (char *)pOut, nSize, nCompSize, lz4CompressionLevel);
        const char bBadRatio = nCompSize >= nSize; // compressed size is bigger than uncompressed, store as uncompressed data
        if (bBadRatio)
        {
            nCompSize = 0;
            RawWrite((void *)&nCompSize, sizeof(nCompSize));
            Xaligned_free(pOut);
            break;
        }

        int nCompSizeBSwap = B_LITTLE32(nCompSize);
        RawWrite((void *)&nCompSizeBSwap, sizeof(nCompSizeBSwap));
        RawWrite(pOut, nCompSize);
        Xaligned_free(pOut);
        return;
    }
    RawWrite(pData, nSize);
}

// The copies' memory is kept from one state to the next (nnb_scratch_t): the
// state of a network match is written and read many times a second (the
// match run ahead, the state stream).
static char *PartsBuffer(int nWhich, int nSize)
{
    static nnb_scratch_t scratch[2];
    char *const p = (char *)NNB_Scratch(&scratch[nWhich], (size_t)max(nSize, 1));
    if (!p)
        ThrowError("Out of memory for a state of the match.");
    return p;
}

void LoadSave::WriteParts(void const *pArray, int nCount, int nStride, int nFrom, int nBytes)
{
    char *pBuffer = PartsBuffer(0, nCount * nBytes);
    for (int i = 0; i < nCount; i++)
        memcpy(pBuffer + i * nBytes, (char const *)pArray + i * nStride + nFrom, nBytes);
    Write(pBuffer, nCount * nBytes);
}

void LoadSave::ReadParts(void *pArray, int nCount, int nStride, int nFrom, int nBytes)
{
    char *pBuffer = PartsBuffer(1, nCount * nBytes);
    Read(pBuffer, nCount * nBytes);
    for (int i = 0; i < nCount; i++)
        memcpy((char *)pArray + i * nStride + nFrom, pBuffer + i * nBytes, nBytes);
}

// The parts of the structures with pointers that the state of a network match
// holds (WriteParts). A PLAYER starts with three pointers; nothing after them
// is aligned to more than 4 bytes, so the rest is laid out alike in 32-bit and
// 64-bit programs, but for the padding at the end. XSPRITE is packed and has
// one pointer, aiState. A SEQINST starts with two pointers. The sizes are
// checked here: a pointer (or a long, a size_t) added to the part kept, or a
// field that changes the layout, must be dealt with in the state's code, and
// the number below changed with it.
#define kNetPlayerBytes  ((int)(offsetof(PLAYER, pPosture) + sizeof(((PLAYER *)0)->pPosture) - offsetof(PLAYER, input)))
#define kNetXSpriteGap   ((int)offsetof(XSPRITE, aiState))
#define kNetXSpriteAfter ((int)(offsetof(XSPRITE, aiState) + sizeof(AISTATE *)))
EDUKE32_STATIC_ASSERT(offsetof(PLAYER, input) == 3 * sizeof(void *));
EDUKE32_STATIC_ASSERT(offsetof(PLAYER, pPosture) + sizeof(((PLAYER *)0)->pPosture) - offsetof(PLAYER, input) == 1668);
EDUKE32_STATIC_ASSERT(offsetof(XSPRITE, aiState) == 54 && sizeof(XSPRITE) - sizeof(AISTATE *) == 58);
EDUKE32_STATIC_ASSERT(offsetof(SEQINST, nSeq) == 2 * sizeof(void *));
EDUKE32_STATIC_ASSERT(offsetof(SEQINST, isPlaying) + 1 - offsetof(SEQINST, nSeq) == 12);

int LoadSave::NetPlayerSize(void)  { return kNetPlayerBytes; }
int LoadSave::NetXSpriteSize(void) { return (int)sizeof(XSPRITE) - (int)sizeof(AISTATE *); }

void LoadSave::LoadGame(char *pzFile)
{
    const char bDemoWasPlayed = gDemo.bPlaying;
    const char bGameWasStarted = gGameStarted;
    if (gDemo.bPlaying || gDemo.bRecording)
        gDemo.Close();

    gViewPos = VIEWPOS_0;
    gViewIndex = myconnectindex;
    sndKillAllSounds();
    sfxKillAllSounds();
    ambKillAll();
    seqKillAll();
    if (!gGameStarted)
    {
        memset(xvel,0,sizeof(xvel[0])*kMaxSprites);
        memset(yvel,0,sizeof(yvel[0])*kMaxSprites);
        memset(zvel,0,sizeof(zvel[0])*kMaxSprites);
        memset(xsprite, 0, sizeof(XSPRITE)*kMaxXSprites);
        memset(sprite, 0, sizeof(spritetype)*kMaxSprites);
        memset(qsprite_filler,0,sizeof(qsprite_filler[0])*kMaxSprites);
        memset(qsector_filler,0,sizeof(qsector_filler[0])*kMaxSectors);
        automapping = 1;
    }
    if (!pMemLoad)
    {
        hLFile = kopen4load(pzFile, 0);
        if (hLFile == -1)
            ThrowError("Error loading save file.");
    }
    LoadSave *rover = head.next;
    while (rover != &head)
    {
        rover->Load();
        rover = rover->next;
    }
    if (!pMemLoad)
    {
        kclose(hLFile);
        hLFile = -1;
    }
    // A saved game is always made in a running game, so gGameStarted is set by
    // now. A player who joins a running match has not loaded a level before:
    // load the palette lookups the level start would have loaded.
    if (!gGameStarted || (bNetSnapshot && !bGameWasStarted))
        scrLoadPLUs();
    InitSectorFX();
    viewInitializePrediction();
    PreloadCache();
    if (!VanillaMode()) // set reverb sound effect state
        sfxSetReverb(packItemActive(gMe, kPackDivingSuit) || powerupCheck(gMe, kPwUpReflectShots));
    ambInit();
#ifdef YAX_ENABLE
    yax_update(numyaxbunches > 0 ? 2 : 1);
#endif
    calc_sector_reachability();
    NNB_LagReset(&gNetLag);
    gNetFifoClock = 0;
    gNetFifoTail = 0;
    memset(gNetFifoHead, 0, sizeof(gNetFifoHead));
    viewResetPrediction();
    gNetFifoMasterTail = 0;
    netAsyncReset();   // NNBuild: async inputs are numbered with the ticks
    netResyncNewCount();   // NNBuild: and a state on its way to a player is of the old numbering (state sync)
    memset(gFifoInput, 0, sizeof(gFifoInput));
    memset(gChecksum, 0, sizeof(gChecksum));
    netSyncReset();
    gNetLag.jitter = 0;
    for (int i = connecthead; i >= 0; i = connectpoint2[i]) // NNBuild: the players in the game, whatever their numbers (they are not 0..n-1 after someone left)
        if (gPlayer[i].pSprite)
            playerSetRace(&gPlayer[i], gPlayer[i].lifeMode);
    if (VanillaMode())
        viewSetMessage("");
    else
        gGameMessageMgr.Clear();
    viewSetErrorMessage("");
    viewResizeView(gViewSize);
    if (!gGameStarted)
    {
        netWaitForEveryone(0);
        memset(gPlayerReady, 0, sizeof(gPlayerReady));
    }
    gFrameTicks = 0;
    gFrame = 0;
    gCacheMiss = 0;
    gFrameRate = 0;
    totalclock = 0;
    gPaused = 0;
    gGameStarted = 1;
    gWeather.Restart();
    gWeather.LoadPreset(gGameOptions.uMapCRC);

#ifdef USE_STRUCT_TRACKERS
    Bmemset(sectorchanged, 0, sizeof(sectorchanged));
    Bmemset(spritechanged, 0, sizeof(spritechanged));
    Bmemset(wallchanged, 0, sizeof(wallchanged));
#endif

#ifdef USE_OPENGL
    Polymost_prepare_loadboard();
#endif

#ifdef POLYMER
    if (videoGetRenderMode() == REND_POLYMER)
        polymer_loadboard();

    // this light pointer nulling needs to be outside the videoGetRenderMode check
    // because we might be loading the savegame using another renderer but
    // change to Polymer later
    for (int i=0; i<kMaxSprites; i++)
    {
        gPolymerLight[i].lightptr = NULL;
        gPolymerLight[i].lightId = -1;
    }
#endif

    if (gGameOptions.nEpisode >= gEpisodeCount || gGameOptions.nLevel >= gEpisodeInfo[gGameOptions.nEpisode].nLevels
        || Bstrcasecmp(gEpisodeInfo[gGameOptions.nEpisode].levelsInfo[gGameOptions.nLevel].Filename, gGameOptions.zLevelName) != 0)
    {
        if (!gSysRes.Lookup(gGameOptions.zLevelName, "MAP"))
        {
            gGameOptions.nEpisode = 0;
            gGameOptions.nLevel = 0;
        }
        else
        {
            levelAddUserMap(gGameOptions.zLevelName);
        }
    }

    if ((MusicRestartsOnLoadToggle && !bNetSnapshot) // a player joining the match is no reason to start the song again
        || bDemoWasPlayed
        || !bGameWasStarted
        || (gMusicPrevLoadedEpisode != gGameOptions.nEpisode || gMusicPrevLoadedLevel != gGameOptions.nLevel))
    {
        levelTryPlayMusicOrNothing(gGameOptions.nEpisode, gGameOptions.nLevel);
    }
    gMusicPrevLoadedEpisode = gGameOptions.nEpisode;
    gMusicPrevLoadedLevel = gGameOptions.nLevel;

    if (!bNetSnapshot) // the profiles are part of the state every machine loads; sending one now would change it on some machines only
        netBroadcastPlayerInfo(myconnectindex);
    //sndPlaySong(gGameOptions.zLevelSong, 1);

    if ((gGameOptions.nGameType == kGameTypeSinglePlayer) && (numplayers == 1)) // if single-player, update the game options/player profile by loading the current set settings
    {
        if (gTimeSlowed)
        {
            timerInit(CLOCKTICKSPERSECOND);
            gTimeSlowed = false;
        }
        gGameOptions.bQuadDamagePowerup = gQuadDamagePowerup;
        gGameOptions.nBeastVision = gBeastVision;
        gGameOptions.nDamageInvul = gDamageInvul;
        gGameOptions.nProjectileBehavior = gProjectileBehavior;
        gGameOptions.bNapalmFalloff = gNapalmFalloff;
        gGameOptions.nEnemyBehavior = gEnemyBehavior;
        gGameOptions.bEnemyRandomTNT = gEnemyRandomTNT;
        gGameOptions.nWeaponsVer = gWeaponsVer;
        gGameOptions.nAmmoScale = gAmmoScale;
        gGameOptions.bSectorBehavior = gSectorBehavior;
        gGameOptions.nHitscanProjectiles = gHitscanProjectiles;
        gGameOptions.nGoreBehavior = gGoreBehavior;
        gGameOptions.nPlayerSpeed = gPlayerModSpeed;
        gGameOptions.nRandomizerMode = gRandomizerMode;
        Bmemcpy(gGameOptions.szRandomizerSeed, gzRandomizerSeed, sizeof(gGameOptions.szRandomizerSeed));
    }
}

// TODO: when starting to use buildvfs in SaveGame(), remove this function and use buildvfs_exists() instead
static int file_exists(char const* path)
{
#ifdef _WIN32
    return GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES;
#else
    struct Bstat st;
    return !Bstat(path, &st);
#endif
}

// The state of a running network match, written to memory. Every machine in
// the match calls this at the same tick and loads the result again
// (LoadNetSnapshot): loading a saved game re-initialises part of the state
// (actInit, aiInit), so only machines that all went through a load agree.
char *LoadSave::SaveNetSnapshot(int *pnSize)
{
    dassert(hSFile == NULL);
    bNetSnapshot = true;
    pMemSave = NULL;
    nMemSaveSize = nMemSaveCap = 0;
    LoadSave *rover = head.next;
    while (rover != &head)
    {
        rover->Save();
        rover = rover->next;
    }
    bNetSnapshot = false;
    char *pData = pMemSave;
    *pnSize = nMemSaveSize;
    pMemSave = NULL;
    nMemSaveSize = nMemSaveCap = 0;
    return pData;
}

void LoadSave::LoadNetSnapshot(const char *pData, int nSize)
{
    bNetSnapshot = true;
    pMemLoad = pData;
    nMemLoadSize = nSize;
    nMemLoadPos = 0;
    LoadGame(NULL);
    pMemLoad = NULL;
    nMemLoadSize = nMemLoadPos = 0;
    bNetSnapshot = false;
}

// NNBuild: state sync. The state of the match at the tick the host has run
// to, for one player to take in place (bNetRepair in loadsave.h says what is
// different about it). Writing it changes nothing in the game: the host plays
// on from where it is. NULL if it could not be written.
// A state's block given back (GiveNetRepairMemory) for the next one: the
// match run ahead writes one many times a second (nnb_spare_t).
static nnb_spare_t s_netSpare;

void LoadSave::GiveNetRepairMemory(void *pBlock, int nCap) { NNB_SpareGive(&s_netSpare, pBlock, (size_t)nCap); }

char *LoadSave::SaveNetRepair(int *pnSize, int nHead, int *pnCap)
{
    dassert(hSFile == NULL);
    bNetSnapshot = bNetRepair = true;
    bNetRepairFailed = false;
    // One block of the size the last state had (it hardly changes while a
    // level runs), with some to spare: megabytes are not copied again and
    // again as it grows.
    static int nLastSize;
    size_t nCap = 0;
    pMemSave = (char *)NNB_SpareTake(&s_netSpare, (size_t)nHead + nLastSize + nLastSize / 16 + 0x10000, &nCap);
    if (!pMemSave)
    {
        bNetSnapshot = bNetRepair = false;
        *pnSize = 0;
        return NULL;
    }
    nMemSaveCap = (int)nCap;
    nMemSaveSize = nHead;
    LoadSave *rover = head.next;
    while (rover != &head)
    {
        rover->Save();
        rover = rover->next;
    }
    bNetSnapshot = bNetRepair = false;
    char *pData = pMemSave;
    *pnSize = nLastSize = nMemSaveSize - nHead;
    if (pnCap)
        *pnCap = nMemSaveCap;
    pMemSave = NULL;
    nMemSaveSize = nMemSaveCap = 0;
    if (bNetRepairFailed)
    {
        Xfree(pData);
        *pnSize = 0;
        return NULL;
    }
    return pData;
}

// A player takes the host's state in place: between two ticks of a running
// match, in the level it is in. Nothing of what LoadGame() does around a
// saved game is wanted here: the sounds play on, the view, the menu, the
// clock and the input of this computer stay, and the tick counts are the
// caller's to set (netResyncLoad, network.cpp).
void LoadSave::LoadNetRepair(const char *pData, int nSize, bool bNewLevel)
{
    // This computer's own, though a saved game holds it: its clock, the map
    // as far as this player has seen it, what its last picture drew.
    ClockTicks const nMyClock = totalclock;
    static char myShow2dSector[sizeof(show2dsector)], myShow2dWall[sizeof(show2dwall)], myShow2dSprite[sizeof(show2dsprite)];
    static char myGotpic[sizeof(gotpic)], myGotsector[sizeof(gotsector)];
    memcpy(myShow2dSector, show2dsector, sizeof(show2dsector));
    memcpy(myShow2dWall, show2dwall, sizeof(show2dwall));
    memcpy(myShow2dSprite, show2dsprite, sizeof(show2dsprite));
    memcpy(myGotpic, gotpic, sizeof(gotpic));
    memcpy(myGotsector, gotsector, sizeof(gotsector));
    auto const myAutomapping = automapping;
    // And two things its pictures keep in the map itself, where the host's
    // state has the host's (or none, from a host with no window). The light
    // on the sectors (sectorfx.cpp): with lights that flicker slowly the
    // next pictures would be drawn with the host's. And how far each model's
    // animation has run, which the renderer keeps with the sprite: it would
    // start again. Since the state stream a state is taken ten times a
    // second, and neither may show.
    if (!bNewLevel)
        SectorLightingNote();
    static uint32_t myAnimTims[kMaxSprites];
    static int16_t myAnimCur[kMaxSprites];
    for (int i = 0; i < kMaxSprites; i++)
    {
        myAnimTims[i] = spriteext[i].mdanimtims;
        myAnimCur[i] = spriteext[i].mdanimcur;
    }

    bNetSnapshot = bNetRepair = true;
    pMemLoad = pData;
    nMemLoadSize = nSize;
    nMemLoadPos = 0;
    seqKillAll();   // the running seqs let go of their files; the state's take them again (SeqLoadSave::Load)
    LoadSave *rover = head.next;
    while (rover != &head)
    {
        rover->Load();
        rover = rover->next;
    }
    pMemLoad = NULL;
    nMemLoadSize = nMemLoadPos = 0;
    bNetSnapshot = bNetRepair = false;

    totalclock = nMyClock;
    if (!bNewLevel)
    {
    memcpy(show2dsector, myShow2dSector, sizeof(show2dsector));
    memcpy(show2dwall, myShow2dWall, sizeof(show2dwall));
    memcpy(show2dsprite, myShow2dSprite, sizeof(show2dsprite));
    memcpy(gotpic, myGotpic, sizeof(gotpic));
    memcpy(gotsector, myGotsector, sizeof(gotsector));
    automapping = myAutomapping;
    SectorLightingPutBack();
    for (int i = 0; i < kMaxSprites; i++)
    {
        spriteext[i].mdanimtims = myAnimTims[i];
        spriteext[i].mdanimcur = myAnimCur[i];
    }
    }

    // What the game keeps outside its saved game and makes from it. The
    // engine's count of sprites; and each player's own entry in the table of
    // dudes, which playerSetRace() fills from the player's kind and skill
    // (it also sets the sprite's clipdist, which is the state's to say).
    Numsprites = 0;
    for (int i = 0; i < kMaxSprites; i++)
        if (sprite[i].statnum < kMaxStatus)
            Numsprites++;
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (!gPlayer[i].pSprite)
            continue;

        auto const nClipDist = gPlayer[i].pSprite->clipdist;
        playerSetRace(&gPlayer[i], gPlayer[i].lifeMode);
        gPlayer[i].pSprite->clipdist = nClipDist;
    }
    gGameStarted = 1;
}

void LoadSave::SaveGame(char *pzFile)
{
    // TODO: use buildvfs_open_write() etc (probably in the whole file?)
    char fileNameTmp[BMAX_PATH+4];
    const char* saveFileName = pzFile;
    bool saveFileExists = file_exists(saveFileName);
    if (saveFileExists)
    {
        // write to a different file first, so in case the game crashes while saving
        // (which would result in a corrupted savegame) at least the old savegame is preserved
        strcpy(fileNameTmp, pzFile);
        strcat(fileNameTmp, "_tmp");
        saveFileName = fileNameTmp;
    }

    hSFile = fopen(saveFileName, "wb");
    if (hSFile == NULL)
        ThrowError("File error #%d creating save file.", errno);
    LoadSave *rover = head.next;
    while (rover != &head)
    {
        rover->Save();
        rover = rover->next;
    }
    fclose(hSFile);
    hSFile = NULL;
    if (saveFileExists)
    {
        // the savegame was written successfully, so we can rename the saved file
        // to the requested name (from gameXXX.sav_tmp to gameXXX.sav)
#ifdef _WIN32
        _unlink(pzFile);
#endif
        rename(saveFileName, pzFile);
    }
}

class MyLoadSave : public LoadSave
{
public:
    virtual void Load(void);
    virtual void Save(void);
};

void MyLoadSave::Load(void)
{
    psky_t *pSky = tileSetupSky(0);
    int id;
    Read(&id, sizeof(id));
    if (id != 0x5653424e/*'VSBN'*/)
        ThrowError("Old saved game found");
    short version;
    Read(&version, sizeof(version));
    if (version != BYTEVERSION)
        ThrowError("Incompatible version of saved game found!");
    uint32_t uINICRC;
    Read(&uINICRC, sizeof(uINICRC));
    // (not for the state of a network match: there the name is the host's spelling of its own file)
    if (!bNetSnapshot && uINICRC != Bcrc32(pINISelected->zName, (unsigned int)BMAX_PATH, 0))
        ThrowError("Not using the same INI as saved game!");
    short nSkill;
    Read(&nSkill, sizeof(nSkill));
    Read(&gGameOptions, sizeof(gGameOptions));
    Read(&numsectors, sizeof(numsectors));
    Read(&numwalls, sizeof(numwalls));
    Read(&numsectors, sizeof(numsectors));
    int nNumSprites;
    Read(&nNumSprites, sizeof(nNumSprites));
    memset(sector, 0, sizeof(sector[0])*kMaxSectors);
    memset(wall, 0, sizeof(wall[0])*kMaxWalls);
    memset(sprite, 0, sizeof(sprite[0])*kMaxSprites);
    memset(spriteext, 0, sizeof(spriteext[0])*kMaxSprites);
    memset(qsprite_filler,0,sizeof(qsprite_filler[0])*kMaxSprites);
    memset(qsector_filler,0,sizeof(qsector_filler[0])*kMaxSectors);
    Read(sector, sizeof(sector[0])*numsectors);
    Read(wall, sizeof(wall[0])*numwalls);
    Read(sprite, sizeof(sprite[0])*kMaxSprites);
    Read(spriteext, sizeof(spriteext[0])*kMaxSprites);
    Read(qsector_filler, sizeof(qsector_filler[0])*numsectors);
    Read(qsprite_filler, sizeof(qsprite_filler[0])*kMaxSprites);
    Read(&randomseed, sizeof(randomseed));
    Read(&parallaxtype, sizeof(parallaxtype));
    char showinvisibilitytemp; // don't set to current showinvisibility var
    Read(&showinvisibilitytemp, sizeof(showinvisibilitytemp));
    Read(&pSky->horizfrac, sizeof(pSky->horizfrac));
    Read(&pSky->yoffs, sizeof(pSky->yoffs));
    Read(&pSky->yscale, sizeof(pSky->yscale));
    Read(&gVisibility, sizeof(gVisibility));
    Read(&g_visibility, sizeof(g_visibility));
    Read(&parallaxvisibility, sizeof(parallaxvisibility));
    Read(pSky->tileofs, sizeof(pSky->tileofs));
    Read(&pSky->lognumtiles, sizeof(pSky->lognumtiles));
    Read(headspritesect, sizeof(headspritesect));
    Read(headspritestat, sizeof(headspritestat));
    Read(prevspritesect, sizeof(prevspritesect));
    Read(prevspritestat, sizeof(prevspritestat));
    Read(nextspritesect, sizeof(nextspritesect));
    Read(nextspritestat, sizeof(nextspritestat));
    Read(show2dsector, sizeof(show2dsector));
    Read(show2dwall, sizeof(show2dwall));
    Read(show2dsprite, sizeof(show2dsprite));
    Read(&automapping, sizeof(automapping));
    Read(gotpic, sizeof(gotpic));
    Read(gotsector, sizeof(gotsector));
    Read(&gFrameClock, sizeof(gFrameClock));
    Read(&gFrameTicks, sizeof(gFrameTicks));
    Read(&gFrame, sizeof(gFrame));
    ClockTicks nGameClock;
    Read(&totalclock, sizeof(totalclock));
    totalclock = nGameClock;
    Read(&gLevelTime, sizeof(gLevelTime));
    Read(&gPaused, sizeof(gPaused));
    Read(baseWall, sizeof(baseWall[0])*numwalls);
    // The state of a network match holds the whole table: sprites made later
    // take numbers above nNumSprites, and what is left there from earlier
    // levels differs from machine to machine.
    Read(baseSprite, sizeof(baseSprite[0])*(bNetSnapshot ? kMaxSprites : nNumSprites));
    Read(baseFloor, sizeof(baseFloor[0])*numsectors);
    Read(baseCeil, sizeof(baseCeil[0])*numsectors);
    Read(velFloor, sizeof(velFloor[0])*numsectors);
    Read(velCeil, sizeof(velCeil[0])*numsectors);
    Read(&gHitInfo, sizeof(gHitInfo));
    Read(&byte_1A76C6, sizeof(byte_1A76C6));
    Read(&byte_1A76C8, sizeof(byte_1A76C8));
    Read(&byte_1A76C7, sizeof(byte_1A76C7));
    Read(&byte_19AE44, sizeof(byte_19AE44));
    Read(gStatCount, sizeof(gStatCount));
    Read(nextXSprite, sizeof(nextXSprite));
    Read(nextXWall, sizeof(nextXWall));
    Read(nextXSector, sizeof(nextXSector));
    memset(xsprite, 0, sizeof(xsprite[0])*kMaxXSprites);
    if (bNetRepair)
    {
        // NNBuild: a state taken in place has the whole table at a fixed
        // place (Save), and each dude's AI state as its number (aistates.h).
        ReadParts(xsprite, kMaxXSprites, sizeof(XSPRITE), 0, kNetXSpriteGap);
        ReadParts(xsprite, kMaxXSprites, sizeof(XSPRITE), kNetXSpriteAfter, (int)sizeof(XSPRITE) - kNetXSpriteAfter);
        int16_t *pStates = (int16_t *)Xmalloc(kMaxXSprites * sizeof(int16_t));
        Read(pStates, kMaxXSprites * sizeof(int16_t));
        for (int i = 0; i < kMaxXSprites; i++)
            xsprite[i].aiState = aiStateByNumber(pStates[i]);
        Xfree(pStates);
    }
    else
    for (int nSprite = 0; nSprite < kMaxSprites; nSprite++)
    {
        int nXSprite = sprite[nSprite].extra;
        if (nXSprite > 0)
        {
            if (bNetSnapshot) // no address of the program that wrote it (actInit gives the dudes their AI states again)
            {
                ReadParts(&xsprite[nXSprite], 1, sizeof(XSPRITE), 0, kNetXSpriteGap);
                ReadParts(&xsprite[nXSprite], 1, sizeof(XSPRITE), kNetXSpriteAfter, (int)sizeof(XSPRITE) - kNetXSpriteAfter);
                xsprite[nXSprite].aiState = NULL;
            }
            else
                Read(&xsprite[nXSprite], sizeof(XSPRITE));
        }
    }
    memset(xwall, 0, sizeof(xwall));
    for (int nWall = 0; nWall < numwalls; nWall++)
    {
        int nXWall = wall[nWall].extra;
        if (nXWall > 0)
            Read(&xwall[nXWall], sizeof(XWALL));
    }
    memset(xsector, 0, sizeof(xsector));
    for (int nSector = 0; nSector < numsectors; nSector++)
    {
        int nXSector = sector[nSector].extra;
        if (nXSector > 0)
            Read(&xsector[nXSector], sizeof(XSECTOR));
    }
    // (A state taken in place has the whole tables: a fixed place for what follows.)
    Read(xvel, (bNetRepair ? kMaxSprites : nNumSprites)*sizeof(xvel[0]));
    Read(yvel, (bNetRepair ? kMaxSprites : nNumSprites)*sizeof(yvel[0]));
    Read(zvel, (bNetRepair ? kMaxSprites : nNumSprites)*sizeof(zvel[0]));
    Read(&gMapRev, sizeof(gMapRev));
    Read(&gSongId, sizeof(gSongId));
    Read(&gSkyCount, sizeof(gSkyCount));
    Read(&gFogMode, sizeof(gFogMode));
#ifdef NOONE_EXTENSIONS
    Read(&gModernMap, sizeof(gModernMap));
#endif
#ifdef YAX_ENABLE
    Read(&numyaxbunches, sizeof(numyaxbunches));
#endif
    psky_t skyInfo;
    Read(&skyInfo, sizeof(skyInfo));

    *tileSetupSky(0) = skyInfo;
    if (!bNetRepair) // (a state taken in place: the cheats are this computer's own, and the player is the state's)
        gCheatMgr.ResetCheats();

}

void MyLoadSave::Save(void)
{
    psky_t *pSky = tileSetupSky(0);
    int nNumSprites = 0;
    int id = 0x5653424e/*'VSBN'*/;
    Write(&id, sizeof(id));
    short version = BYTEVERSION;
    Write(&version, sizeof(version));
    uint32_t uINICRC = Bcrc32(pINISelected->zName, (unsigned int)BMAX_PATH, 0);
    Write(&uINICRC, sizeof(uINICRC));
    short nSkill = (short)gProfile[myconnectindex].skill;
    Write(&nSkill, sizeof(nSkill));
    for (int nSprite = 0; nSprite < kMaxSprites; nSprite++)
    {
        if (sprite[nSprite].statnum < kMaxStatus && nSprite > nNumSprites)
            nNumSprites = nSprite;
    }
    nNumSprites++;
    Write(&gGameOptions, sizeof(gGameOptions));
    Write(&numsectors, sizeof(numsectors));
    Write(&numwalls, sizeof(numwalls));
    Write(&numsectors, sizeof(numsectors));
    Write(&nNumSprites, sizeof(nNumSprites));
    Write(sector, sizeof(sector[0])*numsectors);
    Write(wall, sizeof(wall[0])*numwalls);
    Write(sprite, sizeof(sprite[0])*kMaxSprites);
    Write(spriteext, sizeof(spriteext[0])*kMaxSprites);
    Write(qsector_filler, sizeof(qsector_filler[0])*numsectors);
    Write(qsprite_filler, sizeof(qsprite_filler[0])*kMaxSprites);
    Write(&randomseed, sizeof(randomseed));
    Write(&parallaxtype, sizeof(parallaxtype));
    char showinvisibilitytemp = 0; // don't set to current showinvisibility var
    Write(&showinvisibilitytemp, sizeof(showinvisibilitytemp));
    Write(&pSky->horizfrac, sizeof(pSky->horizfrac));
    Write(&pSky->yoffs, sizeof(pSky->yoffs));
    Write(&pSky->yscale, sizeof(pSky->yscale));
    Write(&gVisibility, sizeof(gVisibility));
    Write(&g_visibility, sizeof(g_visibility));
    Write(&parallaxvisibility, sizeof(parallaxvisibility));
    Write(pSky->tileofs, sizeof(pSky->tileofs));
    Write(&pSky->lognumtiles, sizeof(pSky->lognumtiles));
    Write(headspritesect, sizeof(headspritesect));
    Write(headspritestat, sizeof(headspritestat));
    Write(prevspritesect, sizeof(prevspritesect));
    Write(prevspritestat, sizeof(prevspritestat));
    Write(nextspritesect, sizeof(nextspritesect));
    Write(nextspritestat, sizeof(nextspritestat));
    Write(show2dsector, sizeof(show2dsector));
    Write(show2dwall, sizeof(show2dwall));
    Write(show2dsprite, sizeof(show2dsprite));
    Write(&automapping, sizeof(automapping));
    Write(gotpic, sizeof(gotpic));
    Write(gotsector, sizeof(gotsector));
    Write(&gFrameClock, sizeof(gFrameClock));
    Write(&gFrameTicks, sizeof(gFrameTicks));
    Write(&gFrame, sizeof(gFrame));
    ClockTicks nGameClock = totalclock;
    Write(&nGameClock, sizeof(nGameClock));
    Write(&gLevelTime, sizeof(gLevelTime));
    Write(&gPaused, sizeof(gPaused));
    Write(baseWall, sizeof(baseWall[0])*numwalls);
    Write(baseSprite, sizeof(baseSprite[0])*(bNetSnapshot ? kMaxSprites : nNumSprites));
    Write(baseFloor, sizeof(baseFloor[0])*numsectors);
    Write(baseCeil, sizeof(baseCeil[0])*numsectors);
    Write(velFloor, sizeof(velFloor[0])*numsectors);
    Write(velCeil, sizeof(velCeil[0])*numsectors);
    Write(&gHitInfo, sizeof(gHitInfo));
    Write(&byte_1A76C6, sizeof(byte_1A76C6));
    Write(&byte_1A76C8, sizeof(byte_1A76C8));
    Write(&byte_1A76C7, sizeof(byte_1A76C7));
    Write(&byte_19AE44, sizeof(byte_19AE44));
    Write(gStatCount, sizeof(gStatCount));
    Write(nextXSprite, sizeof(nextXSprite));
    Write(nextXWall, sizeof(nextXWall));
    Write(nextXSector, sizeof(nextXSector));
    if (bNetRepair)
    {
        // NNBuild: a state taken in place has the whole table, so that what
        // follows it has the same place in every state of a level, and each
        // dude's AI state as its number in the list of them (aistates.h):
        // loading does not make it again.
        WriteParts(xsprite, kMaxXSprites, sizeof(XSPRITE), 0, kNetXSpriteGap);
        WriteParts(xsprite, kMaxXSprites, sizeof(XSPRITE), kNetXSpriteAfter, (int)sizeof(XSPRITE) - kNetXSpriteAfter);
        int16_t *pStates = (int16_t *)Xcalloc(kMaxXSprites, sizeof(int16_t));
        for (int nSprite = 0; nSprite < kMaxSprites; nSprite++)
        {
            int const nXSprite = sprite[nSprite].extra;
            if (sprite[nSprite].statnum >= kMaxStatus || nXSprite <= 0 || nXSprite >= kMaxXSprites)
                continue;
            int const nState = aiStateNumber(xsprite[nXSprite].aiState);
            if (nState < 0)
            {
                // A state the list does not have: no state can be written
                // that another program would read right. Said once.
                static bool bSaid = false;
                if (!bSaid)
                    LOG_F(ERROR, "State sync: the AI state of sprite %d (type %d) is not in aistates.h; run source/blood/aistates.sh",
                          nSprite, (int)sprite[nSprite].type);
                bSaid = bNetRepairFailed = true;
                continue;
            }
            pStates[nXSprite] = (int16_t)nState;
        }
        Write(pStates, kMaxXSprites * sizeof(int16_t));
        Xfree(pStates);
    }
    else
    for (int nSprite = 0; nSprite < kMaxSprites; nSprite++)
    {
        int nXSprite = sprite[nSprite].extra;
        if (nXSprite > 0)
        {
            if (bNetSnapshot) // the same for 32-bit and 64-bit programs (WriteParts)
            {
                WriteParts(&xsprite[nXSprite], 1, sizeof(XSPRITE), 0, kNetXSpriteGap);
                WriteParts(&xsprite[nXSprite], 1, sizeof(XSPRITE), kNetXSpriteAfter, (int)sizeof(XSPRITE) - kNetXSpriteAfter);
            }
            else
                Write(&xsprite[nXSprite], sizeof(XSPRITE));
        }
    }
    for (int nWall = 0; nWall < numwalls; nWall++)
    {
        int nXWall = wall[nWall].extra;
        if (nXWall > 0)
            Write(&xwall[nXWall], sizeof(XWALL));
    }
    for (int nSector = 0; nSector < numsectors; nSector++)
    {
        int nXSector = sector[nSector].extra;
        if (nXSector > 0)
            Write(&xsector[nXSector], sizeof(XSECTOR));
    }
    Write(xvel, (bNetRepair ? kMaxSprites : nNumSprites)*sizeof(xvel[0]));
    Write(yvel, (bNetRepair ? kMaxSprites : nNumSprites)*sizeof(yvel[0]));
    Write(zvel, (bNetRepair ? kMaxSprites : nNumSprites)*sizeof(zvel[0]));
    Write(&gMapRev, sizeof(gMapRev));
    Write(&gSongId, sizeof(gSongId));
    Write(&gSkyCount, sizeof(gSkyCount));
    Write(&gFogMode, sizeof(gFogMode));
#ifdef NOONE_EXTENSIONS
    Write(&gModernMap, sizeof(gModernMap));
#endif
#ifdef YAX_ENABLE
    Write(&numyaxbunches, sizeof(numyaxbunches));
#endif
    psky_t skyInfo = *tileSetupSky(0);
    Write(&skyInfo, sizeof(skyInfo));
}

void LoadSavedInfo(void)
{
    int const bakpathsearchmode = pathsearchmode;
    pathsearchmode = 1;
    const int nNameMin = strlen("##.sav"); // length offset for string numbers
    auto pList = klistpath((g_modDir[0] != '/') ? g_modDir : "./", "game00*.sav", BUILDVFS_FIND_FILE);
    for (auto pIterator = pList; pIterator != NULL; pIterator = pIterator->next)
    {
        int hFile = kopen4loadfrommod(pIterator->name, 0);
        if (hFile == -1)
            ThrowError("Error loading save file header.");
        int id = 0;
        short version = 0;
        short nSkill = 0, nSlot = 0;
        uint32_t uINICRC = 0;
        if ((uint32_t)kread(hFile, &id, sizeof(id)) != sizeof(id))
        {
            kclose(hFile);
            continue;
        }
        if (id != 0x5653424e/*'VSBN'*/)
        {
            kclose(hFile);
            continue;
        }
        kread(hFile, &version, sizeof(version));
        if (version != BYTEVERSION)
        {
            kclose(hFile);
            continue;
        }
        nSlot = strlen(pIterator->name);
        if (nSlot < nNameMin) // unexpected size, abort
        {
            kclose(hFile);
            continue;
        }
        nSlot = Batoi(&pIterator->name[nSlot-nNameMin]);
        if (nSlot > kLoadSaveSlot10) // slot id too big, skip
        {
            kclose(hFile);
            continue;
        }
        kread(hFile, &uINICRC, sizeof(uINICRC));
        if (uINICRC != Bcrc32(pINISelected->zName, (unsigned int)BMAX_PATH, 0))
        {
            kclose(hFile);
            continue;
        }
        kread(hFile, &nSkill, sizeof(nSkill));
        if ((uint32_t)kread(hFile, &gSaveGameOptions[nSlot], sizeof(gSaveGameOptions[0])) != sizeof(gSaveGameOptions[0]))
            ThrowError("Error reading save file.");
        LoadUpdateSaveGame(nSlot, nSkill);
        kclose(hFile);
    }
    klistfree(pList);
    pathsearchmode = bakpathsearchmode;
}

void LoadAutosavedInfo(void)
{
    int const bakpathsearchmode = pathsearchmode;
    pathsearchmode = 1;
    const int nNameMin = strlen("#.sav"); // length offset for string numbers
    auto pList = klistpath((g_modDir[0] != '/') ? g_modDir : "./", "gameautosave*.sav", BUILDVFS_FIND_FILE);
    for (auto pIterator = pList; pIterator != NULL; pIterator = pIterator->next)
    {
        int hFile = kopen4loadfrommod(pIterator->name, 0);
        if (hFile == -1)
            ThrowError("Error loading save file header.");
        int id = 0;
        short version = 0;
        short nSkill = 0, nSlot = 0;
        uint32_t uINICRC = 0;
        if ((uint32_t)kread(hFile, &id, sizeof(id)) != sizeof(id))
        {
            kclose(hFile);
            continue;
        }
        if (id != 0x5653424e/*'VSBN'*/)
        {
            kclose(hFile);
            continue;
        }
        kread(hFile, &version, sizeof(version));
        if (version != BYTEVERSION)
        {
            kclose(hFile);
            continue;
        }
        nSlot = strlen(pIterator->name);
        if (nSlot < nNameMin) // unexpected size, abort
        {
            kclose(hFile);
            continue;
        }
        nSlot = kLoadSaveSlotAutosave + Batoi(&pIterator->name[nSlot-nNameMin]);
        if (nSlot < kLoadSaveSlotAutosave || nSlot > kLoadSaveSlotKey) // slot id too small/big, skip
        {
            kclose(hFile);
            continue;
        }
        kread(hFile, &uINICRC, sizeof(uINICRC));
        if (uINICRC != Bcrc32(pINISelected->zName, (unsigned int)BMAX_PATH, 0))
        {
            kclose(hFile);
            continue;
        }
        kread(hFile, &nSkill, sizeof(nSkill));
        if ((uint32_t)kread(hFile, &gSaveGameOptions[nSlot], sizeof(gSaveGameOptions[0])) != sizeof(gSaveGameOptions[0]))
            ThrowError("Error reading save file.");
        LoadUpdateSaveGame(nSlot, nSkill);
        kclose(hFile);
    }
    klistfree(pList);
    pathsearchmode = bakpathsearchmode;
}

bool LoadSavedInCurrentSession(int nSlot)
{
    if ((nSlot < kLoadSaveSlot0) || (nSlot >= kMaxLoadSaveSlot))
        return false;
    if (gSaveGameOptions[nSlot].nEpisode != gGameOptions.nEpisode)
        return false;
    if (gSaveGameOptions[nSlot].nLevel != gGameOptions.nLevel)
        return false;
    if (gSaveGameOptions[nSlot].nDifficulty != gGameOptions.nDifficulty)
        return false;
    if (gSaveGameOptions[nSlot].nEnemyHealth != gGameOptions.nEnemyHealth)
        return false;
    if (gSaveGameOptions[nSlot].nEnemyQuantity != gGameOptions.nEnemyQuantity)
        return false;
    if (gSaveGameProfileSkill[nSlot] != gProfile[myconnectindex].skill)
        return false;
    if (gSaveGameOptions[nSlot].nEnemySpeed != gGameOptions.nEnemySpeed)
        return false;
    if (gSaveGameOptions[nSlot].bEnemyShuffle != gGameOptions.bEnemyShuffle)
        return false;
    if (gSaveGameOptions[nSlot].bPitchforkOnly != gGameOptions.bPitchforkOnly)
        return false;
    if (gSaveGameOptions[nSlot].bPermaDeath != gGameOptions.bPermaDeath)
        return false;
    if (gSaveGameOptions[nSlot].bDamage2X != gGameOptions.bDamage2X)
        return false;
    if (gSaveGameOptions[nSlot].uSpriteBannedFlags != gGameOptions.uSpriteBannedFlags)
        return false;
    if (gSaveGameOptions[nSlot].nRandomizerCheat != gGameOptions.nRandomizerCheat)
        return false;
    if (Bstrncmp(gSaveGameOptions[nSlot].zLevelName, gGameOptions.zLevelName, sizeof(gSaveGameOptions[nSlot].zLevelName)))
        return false;
    return true;
}

void LoadUpdateSaveGame(int nSlot, int nSkill)
{
    gSaveGameProfileSkill[nSlot] = nSkill;
    Bstrncpyz(strRestoreGameStrings[gSaveGameOptions[nSlot].nSaveGameSlot], gSaveGameOptions[nSlot].szUserGameName, sizeof(strRestoreGameStrings[gSaveGameOptions[nSlot].nSaveGameSlot]));

    char nDifficulty = gSaveGameOptions[nSlot].nDifficulty;
    if (gSaveGameOptions[nSlot].nDifficulty != gSaveGameOptions[nSlot].nEnemyHealth)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].nDifficulty != gSaveGameOptions[nSlot].nEnemyQuantity)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].nDifficulty != (char)gSaveGameProfileSkill[nSlot])
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].nEnemySpeed)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].bEnemyShuffle)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].bPitchforkOnly)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].bPermaDeath)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].bDamage2X)
        nDifficulty = 5;
    else if (gSaveGameOptions[nSlot].uSpriteBannedFlags)
        nDifficulty = 5;
    restoreGameDifficulty[gSaveGameOptions[nSlot].nSaveGameSlot] = nDifficulty;
}

static MyLoadSave *myLoadSave;


void LoadSaveSetup(void)
{
    void ActorLoadSaveConstruct(void);
    void AILoadSaveConstruct(void);
    void EndGameLoadSaveConstruct(void);
    void EventQLoadSaveConstruct(void);
    void LevelsLoadSaveConstruct(void);
    void MessagesLoadSaveConstruct(void);
    void MirrorLoadSaveConstruct(void);
    void PlayerLoadSaveConstruct(void);
    void SeqLoadSaveConstruct(void);
    void TriggersLoadSaveConstruct(void);
    void ViewLoadSaveConstruct(void);
    void WarpLoadSaveConstruct(void);
    void WeaponLoadSaveConstruct(void);
#ifdef NOONE_EXTENSIONS
    void nnExtLoadSaveConstruct(void);
#endif
    myLoadSave = new MyLoadSave();
    
    // NoOne: Seq must be in top of AI because of AISTATE callbacks (and seq callbacks in general).
    // Ex: cultist throwing TNT - if you saved the game while it plays animation
    // before fire trigger seq flag, you will get assertion fail on load since
    // target == -1 after aiInitSprite() call.

    // Another reason is that it just spawns the wrong animation.
    // Ex: save the game when some dude moves, load it and quckly
    // use ONERING cheat. You will see that dude plays moving
    // animation, but have idle AISTATE after aiInitSprite()
    // call. In vanilla they just stand still.

    SeqLoadSaveConstruct();
    ActorLoadSaveConstruct();
    AILoadSaveConstruct();
    EndGameLoadSaveConstruct();
    EventQLoadSaveConstruct();
    LevelsLoadSaveConstruct();
    MessagesLoadSaveConstruct();
    MirrorLoadSaveConstruct();
    PlayerLoadSaveConstruct();
    TriggersLoadSaveConstruct();
    ViewLoadSaveConstruct();
    WarpLoadSaveConstruct();
    WeaponLoadSaveConstruct();
#ifdef NOONE_EXTENSIONS
    nnExtLoadSaveConstruct();
#endif
}
