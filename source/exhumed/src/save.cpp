//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 sirlemonhead, Nuke.YKT

This file is part of PCExhumed.

PCExhumed is free software; you can redistribute it and/or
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

#include "save.h"
#include "matchdemo.h"
#include "sound.h"
#include "status.h"
#include "init.h"
#include "menu.h"
#include <stdio.h>
#include <assert.h>
#include "exhumed.h"
#include "kexbreak.h"
#include "player.h"
#include "view.h"
#include "snake.h"
#include "lighting.h"
#include "crc32.h"

const char kSaveSig[] = "EXSV";
const uint16_t kSaveVersion = 10008;   // NNBuild: all pitched, jointed KEX Cobra records are serialized
// EXSN v6 retains every reusable body/chunk/gun allocator entry and all
// revised KEX projectile records. A staging level's unwritten pool tail could
// otherwise leak into a rejoin respawn. v7: the image travels in the state
// container every game shares (glue/nnbstate.h), whose format is this
// version; the image itself no longer starts with "EXSN" and the version.
// 12: room for eight players in addition to the headless coordinator.
static uint16_t const kNetworkSnapshotVersion = 12;  // 11: lag compensation (glue/nnbrewind.h, nnbnet.cpp): an input says how old its view was and a shot that hits at once is tried against that, which a build of before would not do, so the two would part; 10: the state stream (1.0.40, glue/nnbstream.h): the host sends this state all the time, which a 1.0.39 player would not take, and the lights of a torch are marked in it (lighting.cpp, kFlashTorch); 9: every player's temperature and manacles, the traps' intervals (1.0.39, state sync); 8: the state of the match says whether it is async (ASYN, nnbnet.cpp)
static int s_networkSnapshot;

// State sync (nnbnet.cpp): the image written to memory and read from it, and
// whether it is being taken in place by a player in the match.
static uint8_t *s_memOut;
static int32_t s_memOutSize, s_memOutCap;
static int s_memOutOn, s_memOutFailed;
static const uint8_t *s_memIn;
static int32_t s_memInSize, s_memInPos;
static int s_memInOn, s_memInShort;
static int s_inPlace;
static int s_aheadLoad;   // NNBuild: LoadNetworkSnapshotInPlace's bAhead
// Testing aid (WriteStateSums): each value written is summed instead.
static FILE *s_sumsFile;
static uint32_t s_sumsTick;
static int s_sumsModule, s_sumsValue;

static char const *Exhumed_SaveTestFilename(void)
{
    char const *const overrideName = Bgetenv("NNB_EX_SAVE_TEST_FILE");
    return overrideName && overrideName[0] ? overrideName : "exsave";
}

void testsave()
{
    LoadSave::SaveGame(Exhumed_SaveTestFilename());
    StatusMessage(300, "Saved game");
}

void testload()
{
    LoadSave::LoadGame(Exhumed_SaveTestFilename());
    StatusMessage(300, "Loaded game");
}

LoadSave LoadSave::head(123);

buildvfs_fd LoadSave::hSFile = buildvfs_fd_invalid;
buildvfs_fd LoadSave::hLFile = buildvfs_fd_invalid;

void LoadSave::Save()
{
    bail2dos("Pure virtual function called");
}

void LoadSave::Load()
{
    bail2dos("Pure virtual function called");
}

void LoadSave::Read(void* pData, int nSize)
{
    if (s_memInOn)
    {
        // (As many of something as a count of -1 says: none was written.)
        if (nSize < 0)
            return;
        // An image that ends early leaves zeros; its loader says so.
        if (nSize > s_memInSize - s_memInPos)
        {
            s_memInShort = 1;
            s_memInPos = s_memInSize;
            if (pData && nSize > 0)
                memset(pData, 0, nSize);
            return;
        }
        if (pData)
            memcpy(pData, s_memIn + s_memInPos, nSize);
        s_memInPos += nSize;
        return;
    }

    assert(hLFile != buildvfs_fd_invalid);

    int nActualRead = buildvfs_read(hLFile, pData, nSize);
    if (nActualRead != nSize)
        bail2dos("Error reading save file.");
  //  if (buildvfs_read(hLFile, pData, nSize) != nSize)
   //     bail2dos("Error reading save file.");
}

void LoadSave::ReadMine(void* pData, int nSize)
{
    // (After the match run ahead the image is this computer's own of a moment
    // ago: its own values are taken back too.)
    Read(s_inPlace && !s_aheadLoad ? NULL : pData, nSize);
}

void LoadSave::Write(void* pData, int nSize)
{
    if (s_sumsFile)
    {
        fprintf(s_sumsFile, "%u %d.%d %d %08x", s_sumsTick, s_sumsModule, s_sumsValue++, nSize,
                (unsigned)Bcrc32(pData, nSize, 0));
        // (A small value in full, after its checksum.)
        if (nSize <= 96)
        {
            fputc(' ', s_sumsFile);
            for (int i = 0; i < nSize; i++)
                fprintf(s_sumsFile, "%02x", ((const uint8_t *)pData)[i]);
        }
        fputc('\n', s_sumsFile);
        return;
    }
    if (s_memOutOn)
    {
        if (s_memOutFailed || nSize < 0)
            return;
        if (nSize > s_memOutCap - s_memOutSize)
        {
            int32_t nCap = s_memOutCap ? s_memOutCap : (1 << 20);
            while (nSize > nCap - s_memOutSize)
                nCap *= 2;
            uint8_t *const pGrown = (uint8_t *)realloc(s_memOut, nCap);
            if (!pGrown)
            {
                s_memOutFailed = 1;
                return;
            }
            s_memOut = pGrown;
            s_memOutCap = nCap;
        }
        memcpy(s_memOut + s_memOutSize, pData, nSize);
        s_memOutSize += nSize;
        return;
    }

    assert(hSFile != buildvfs_fd_invalid);

    if (buildvfs_write(hSFile, pData, nSize) != nSize)
        bail2dos("Error writing save file");
}

int savegame(int nSlot)
{
    char filename[BMAX_PATH];

    if (nSlot < 0 || nSlot >= 10) {
        return 0;
    }

    sprintf(filename, "save%1d.gam", nSlot);

    buildvfs_fd hFile = buildvfs_open_write(filename);
    if (hFile != -1)
    {
#if 1 // TODO
        buildvfs_write(hFile, &numsectors, sizeof(numsectors));
        buildvfs_write(hFile, sector, sizeof(SECTOR) * numsectors);
        buildvfs_write(hFile, &numwalls, sizeof(numwalls));
        buildvfs_write(hFile, wall, sizeof(WALL) * numwalls);
        buildvfs_write(hFile, sprite, sizeof(SPRITE) * kMaxSprites);
        buildvfs_write(hFile, headspritesect, sizeof(headspritesect));
        buildvfs_write(hFile, prevspritesect, sizeof(prevspritesect));
        buildvfs_write(hFile, nextspritesect, sizeof(nextspritesect));
        buildvfs_write(hFile, headspritestat, sizeof(headspritestat));
        buildvfs_write(hFile, prevspritestat, sizeof(prevspritestat));
        buildvfs_write(hFile, nextspritestat, sizeof(nextspritestat));
        buildvfs_write(hFile, startumost, sizeof(startumost));
        buildvfs_write(hFile, startdmost, sizeof(startdmost));
/*
        buildvfs_write(hFile, &brightness, 2);
        buildvfs_write(hFile, &visibility, 4);
        buildvfs_write(hFile, &parallaxtype, 1);
        buildvfs_write(hFile, &parallaxyoffs, 4);
        buildvfs_write(hFile, pskyoff, 512);
        buildvfs_write(hFile, &pskybits, 2);
        buildvfs_write(hFile, &inita, 2);
        buildvfs_write(hFile, &initsect, 2);
        buildvfs_write(hFile, &initx, 4);
        buildvfs_write(hFile, &inity, 4);
        buildvfs_write(hFile, &initz, 4);
        buildvfs_write(hFile, &levelnum, 2);
*/
#endif
        buildvfs_close(hFile);
    }

    return 1; // CHECKME
}

int loadgame(int nSlot)
{
    char filename[BMAX_PATH];

    if (nSlot < 0 || nSlot >= 10) {
        return 0;
    }

    sprintf(filename, "save%1d.gam", nSlot);

    buildvfs_fd hFile = buildvfs_open_read(filename);
    if (hFile != -1)
    {
#if 1 // TODO
        buildvfs_read(hFile, &numsectors, sizeof(numsectors));
        buildvfs_read(hFile, sector, sizeof(SECTOR) * numsectors);
        buildvfs_read(hFile, &numwalls, sizeof(numwalls));
        buildvfs_read(hFile, wall, sizeof(WALL) * numwalls);
        buildvfs_read(hFile, sprite, sizeof(SPRITE) * kMaxSprites);
        buildvfs_read(hFile, headspritesect, sizeof(headspritesect));
        buildvfs_read(hFile, prevspritesect, sizeof(prevspritesect));
        buildvfs_read(hFile, nextspritesect, sizeof(nextspritesect));
        buildvfs_read(hFile, headspritestat, sizeof(headspritestat));
        buildvfs_read(hFile, prevspritestat, sizeof(prevspritestat));
        buildvfs_read(hFile, nextspritestat, sizeof(nextspritestat));
        buildvfs_read(hFile, startumost, sizeof(startumost));
        buildvfs_read(hFile, startdmost, sizeof(startdmost));

        #if 0
        buildvfs_read(hFile, &brightness, 2);
        buildvfs_read(hFile, &visibility, 4);
        buildvfs_read(hFile, &parallaxtype, 1);
        buildvfs_read(hFile, &parallaxyoffs, 4);
        buildvfs_read(hFile, pskyoff, 512);
        buildvfs_read(hFile, &pskybits, 2);
        buildvfs_read(hFile, &inita, 2);
        buildvfs_read(hFile, &initsect, 2);
        buildvfs_read(hFile, &initx, 4);
        buildvfs_read(hFile, &inity, 4);
        buildvfs_read(hFile, &initz, 4);
        buildvfs_read(hFile, &levelnum, 2);

        lPlayerXVel = 0;
        lPlayerYVel = 0;
        nPlayerDAng = 0;
        #endif
#endif
        close(hFile);
    }

    return 1; // CHECKME
}

class MyLoadSave : public LoadSave
{
public:
    virtual void Load();
    virtual void Save();
};

int LoadSave::IsNetworkSnapshot()
{
    return s_networkSnapshot;
}

int LoadSave::IsInPlace()
{
    return s_inPlace;
}

// The world was read anew: what draws it looks at it from the start.
static void Exhumed_StateLoaded(void)
{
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
    /*
    for (int i = 0; i < kMaxSprites; i++)
    {
        gPolymerLight[i].lightptr = NULL;
        gPolymerLight[i].lightId = -1;
    }
    */
#endif
}

static void Exhumed_LoadStateFile(const char *pzFile, char const *expectedSignature,
                                  uint16_t versionExpected, int networkSnapshot)
{
    char const *const filename = pzFile && pzFile[0] ? pzFile : "save3.gam";

    s_networkSnapshot = networkSnapshot;

    LoadSave::hLFile = buildvfs_open_read(filename);
    if (LoadSave::hLFile == buildvfs_fd_invalid) {
        bail2dos("Error loading save file %s.", filename);
    }

    // (A network snapshot has no signature: the container it came in was
    // checked already.)
    if (expectedSignature)
    {
        char actualSignature[4];
        buildvfs_read(LoadSave::hLFile, &actualSignature, sizeof(actualSignature));
        if (memcmp(actualSignature, expectedSignature, sizeof(actualSignature)) != 0) {
            bail2dos("Invalid save file signature");
        }

        uint16_t version;
        buildvfs_read(LoadSave::hLFile, &version, 2);
        if (version != versionExpected) {
            bail2dos("Invalid save file version");
        }
    }

    StopAllSounds();
    KexWall_ClipEnd();
    memset(sprite, 0, sizeof(spritetype) * kMaxSprites);
    automapping = 1;

    ClearStatusMessage();

    LoadSave* rover = LoadSave::head.next;
    while (rover != &LoadSave::head)
    {
        rover->Load();
        rover = rover->next;
    }

    buildvfs_close(LoadSave::hLFile);
    LoadSave::hLFile = buildvfs_fd_invalid;
    s_networkSnapshot = 0;
    Exhumed_StateLoaded();
}

const char* LoadSave::LoadDemoSnapshot(const uint8_t* pImage, int32_t nSize)
{
    if (!pImage || nSize <= 0)
        return "it holds no image of the world";

    s_networkSnapshot = 1;
    s_memIn = pImage;
    s_memInSize = nSize;
    s_memInPos = 0;
    s_memInShort = 0;
    s_memInOn = 1;

    StopAllSounds();
    KexWall_ClipEnd();
    memset(sprite, 0, sizeof(spritetype) * kMaxSprites);
    ClearStatusMessage();

    for (LoadSave* rover = LoadSave::head.next; rover != &LoadSave::head; rover = rover->next)
        rover->Load();

    int const bad = s_memInShort || s_memInPos != s_memInSize;
    s_memInOn = 0;
    s_memIn = NULL;
    s_networkSnapshot = 0;
    Exhumed_StateLoaded();
    return bad ? "a state in it does not fit this program" : NULL;
}

void LoadSave::LoadGame(const char* pzFile)
{
    Exhumed_LoadStateFile(pzFile, kSaveSig, kSaveVersion, 0);
}

void LoadSave::LoadNetworkSnapshot(const char* pzFile)
{
    Exhumed_LoadStateFile(pzFile, NULL, kNetworkSnapshotVersion, 1);
}

static void Exhumed_SaveStateFile(const char *pzFile, char const *signature,
                                  uint16_t version, int networkSnapshot)
{
    char const *const filename = pzFile && pzFile[0] ? pzFile : "save3.gam";

    s_networkSnapshot = networkSnapshot;

    // Never capture one of the temporary height-selected portal rewires used
    // during clipping/rendering as permanent map topology.
    KexWall_ClipEnd();
    LoadSave::hSFile = buildvfs_open_write(filename);
    if (LoadSave::hSFile == buildvfs_fd_invalid) {
        bail2dos("Error creating save file");
    }

    if (signature)
    {
        buildvfs_write(LoadSave::hSFile, signature, 4);
        buildvfs_write(LoadSave::hSFile, &version, 2);
    }

    LoadSave* rover = LoadSave::head.next;
    while (rover != &LoadSave::head)
    {
        rover->Save();
        rover = rover->next;
    }

    buildvfs_close(LoadSave::hSFile);
    LoadSave::hSFile = buildvfs_fd_invalid;
    s_networkSnapshot = 0;
}

void LoadSave::SaveGame(const char* pzFile)
{
    Exhumed_SaveStateFile(pzFile, kSaveSig, kSaveVersion, 0);
}

void LoadSave::SaveNetworkSnapshot(const char* pzFile)
{
    Exhumed_SaveStateFile(pzFile, NULL, kNetworkSnapshotVersion, 1);
}

uint32_t LoadSave::NetworkSnapshotFormat()
{
    return kNetworkSnapshotVersion;
}

// The EXSN image in memory: what SaveNetworkSnapshot writes to a file. The
// host writes it between two ticks while the match runs (state sync), so
// nothing here may change the game.
// A block SaveNetworkSnapshotMemory made, given back to be used again (the
// match run ahead's, nnbnet.cpp: one is written several times a second).
static uint8_t* s_memSpare;
static int32_t s_memSpareCap;

void LoadSave::GiveNetworkSnapshotMemory(uint8_t* pBlock, int32_t nCap)
{
    if (!pBlock)
        return;
    if (s_memSpare && s_memSpareCap >= nCap)
    {
        free(pBlock);
        return;
    }
    free(s_memSpare);
    s_memSpare = pBlock;
    s_memSpareCap = nCap;
}

uint8_t* LoadSave::SaveNetworkSnapshotMemory(int32_t nHead, int32_t* pSize, int32_t* pCap)
{
    // (As big as the last one and a little more: the block is not grown
    // again and again while it is written.)
    static int32_t nLastCap;
    *pSize = *pCap = 0;
    if (nHead < 0)
        return NULL;
    s_networkSnapshot = 1;
    KexWall_ClipEnd();
    s_memOutCap = nLastCap > nHead ? nLastCap : nHead + (1 << 20);
    // (A block given back, if it is big enough: a new one costs the pages'
    // first touch, every time.)
    if (s_memSpare && s_memSpareCap >= s_memOutCap)
    {
        s_memOut = s_memSpare;
        s_memOutCap = s_memSpareCap;
        s_memSpare = NULL;
    }
    else
        s_memOut = (uint8_t *)malloc(s_memOutCap);
    s_memOutSize = nHead;
    s_memOutFailed = s_memOut == NULL;
    s_memOutOn = 1;

    for (LoadSave* rover = LoadSave::head.next; rover != &LoadSave::head; rover = rover->next)
        rover->Save();

    s_memOutOn = 0;
    s_networkSnapshot = 0;
    uint8_t *pImage = s_memOut;
    s_memOut = NULL;
    if (s_memOutFailed || s_memOutSize <= nHead)
    {
        free(pImage);
        return NULL;
    }
    *pSize = s_memOutSize - nHead;
    *pCap = s_memOutCap;
    nLastCap = s_memOutSize + (64 << 10);
    return pImage;
}

// A player in the match takes the host's image in place (state sync). The
// world becomes the host's. What is this computer's own stays: every module
// steps over those values (ReadMine), and what depends on who is looking is
// put right below. Sounds and music go on playing and nothing is drawn or
// reset: this runs between two frames of a running match.
const char* LoadSave::LoadNetworkSnapshotInPlace(const uint8_t* pImage, int32_t nSize, int bStream, int bSoundsLater, int bAhead)
{
    if (!pImage || nSize <= 0)
        return "it holds no image of the world";

    // Where this player looks is its own while it lives (the mouse and the
    // look keys move it outside the match's ticks, and it travels in the
    // player's input). While it is dead the match moves it, for every
    // computer alike.
    int const nMe = nLocalPlayer;
    fix16_t const myPan = nVertPan[nMe], myDestPan = nDestVertPan[nMe];

    s_networkSnapshot = 1;
    s_inPlace = 1;
    s_aheadLoad = bAhead;
    s_memIn = pImage;
    s_memInSize = nSize;
    s_memInPos = 0;
    s_memInShort = 0;
    s_memInOn = 1;

    KexWall_ClipEnd();

    // What this computer hears goes on (a loaded game's sounds are stopped):
    // only a sound of a sprite that is not the same one after the load is.
    // (bSoundsLater: the state is of a tick gone by and the ticks since are
    // run again at once. A sprite made in them is not there now and is there
    // again after them: the caller looks then, or its sound would be cut.)
    // (bAhead: this computer's own state of a moment ago, after the match run
    // ahead, glue/nnbahead.h: it played and stopped nothing.)
    if (!bAhead)
        SoundResyncNote();

    for (LoadSave* rover = LoadSave::head.next; rover != &LoadSave::head; rover = rover->next)
        rover->Load();

    int const bad = s_memInShort || s_memInPos != s_memInSize;
    if (!bAhead && (!bSoundsLater || bad))
        SoundResyncStopStray();

    s_memInOn = 0;
    s_memIn = NULL;
    s_inPlace = 0;
    s_aheadLoad = 0;
    s_networkSnapshot = 0;

    // The match run ahead: all that was this computer's is as it was (the
    // map as drawn, the view, the status bar); what follows is for a state of
    // the host's.
    if (bAhead)
        return (s_memInShort || s_memInPos != s_memInSize) ? "its image of the world does not fit this program" : NULL;

#ifdef USE_STRUCT_TRACKERS
    Bmemset(sectorchanged, 0, sizeof(sectorchanged));
    Bmemset(spritechanged, 0, sizeof(spritechanged));
    Bmemset(wallchanged, 0, sizeof(wallchanged));
#endif
#ifdef USE_OPENGL
    Polymost_prepare_loadboard();
#endif
#ifdef POLYMER
    // (Not for a state of the state stream: this builds all of the map's
    // buffers again, which is too much several times a second. Polymer looks
    // at every sector and wall it draws for changes by itself, as it does
    // for what a tick of the game changes.)
    if (videoGetRenderMode() == REND_POLYMER && !bStream)
        polymer_loadboard();
#endif

    // (The world is then part the host's and part not: the caller asks for
    // another state.)
    if (bad)
        return "its image of the world does not fit this program";

    // The torches of the other players light the walls around them, and
    // which players these are is not the same on the host.
    OwnTorchFlashes();

    if ((unsigned)nMe < (unsigned)kMaxPlayers)
    {
        if (PlayerList[nMe].nHealth > 0 && !ExDemo_Watching())
        {
            nVertPan[nMe] = myPan;
            nDestVertPan[nMe] = myDestPan;
        }
        // The place sounds are heard from and the weapon is lit by: this
        // player's, as its own tick leaves it (FuncPlayer).
        int const nSprite = PlayerList[nMe].nSprite;
        if ((unsigned)nSprite < (unsigned)kMaxSprites)
        {
            initx = sprite[nSprite].x;
            inity = sprite[nSprite].y;
            initz = sprite[nSprite].z;
            initsect = sprite[nSprite].sectnum;
            inita = sprite[nSprite].ang;
        }
    }
    // The cobra this computer's view follows may not be in the host's world.
    if (nSnakeCam >= 0)
    {
        int const nSprite = SnakeList[nSnakeCam].nSprites[0];
        if ((unsigned)nSprite >= (unsigned)kMaxSprites || sprite[nSprite].statnum >= MAXSTATUS)
            nSnakeCam = -1;
    }
    // The status bar shows this player's health, magic and air as they are
    // now. The picture of its item goes on moving if it is still the right
    // one: a state can come several times a second (the state stream), and
    // SetMagicFrame would start it again every time.
    SetHealthFrame(0);
    SetMagicFrameKeepItem();
    SetAirFrame();
    return NULL;
}

void LoadSave::WriteStateSums(FILE* fp, uint32_t nTick)
{
    if (!fp)
        return;
    s_networkSnapshot = 1;
    KexWall_ClipEnd();
    s_sumsFile = fp;
    s_sumsTick = nTick;
    s_sumsModule = 0;
    for (LoadSave* rover = LoadSave::head.next; rover != &LoadSave::head; rover = rover->next)
    {
        s_sumsValue = 0;
        rover->Save();
        s_sumsModule++;
    }
    s_sumsFile = NULL;
    s_networkSnapshot = 0;

    // Every sprite in the world, field by field: the one value above says
    // only that some sprite differs.
    for (int i = 0; i < kMaxSprites; i++)
    {
        spritetype const &spr = sprite[i];
        if (spr.statnum >= MAXSTATUS)
            continue;
        fprintf(fp, "%u s%d %d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d 0\n", nTick, i,
                spr.x, spr.y, spr.z, spr.cstat, spr.picnum, spr.shade, spr.pal, spr.clipdist, spr.blend,
                spr.xrepeat, spr.yrepeat, spr.xoffset, spr.yoffset, spr.sectnum, spr.statnum, spr.ang, spr.owner,
                spr.xvel, spr.yvel, spr.zvel, spr.lotag, spr.hitag, spr.extra);
    }
}

void MyLoadSave::Load()
{
    psky_t* pSky = tileSetupSky(0);
    int numsprites = 0;

    // (ReadMine: this computer's own, kept when the host's state is taken in
    // place, state sync.)
    ReadMine(&GameStats, sizeof(GameStats));

    Read(&numsectors, sizeof(numsectors));
    Read(&numwalls,   sizeof(numwalls));

    Read(sector, sizeof(sector[0]) * numsectors);
    Read(wall,   sizeof(wall[0])   * numwalls);
    Read(sprite, sizeof(sprite[0]) * kMaxSprites);

    Read(&parallaxtype, sizeof(parallaxtype));
    Read(&showinvisibility, sizeof(showinvisibility));
    Read(&pSky->horizfrac,  sizeof(pSky->horizfrac));
    Read(&pSky->yoffs,  sizeof(pSky->yoffs));
    Read(&pSky->yscale, sizeof(pSky->yscale));
    Read(&parallaxvisibility, sizeof(parallaxvisibility));
    Read(pSky->tileofs, sizeof(pSky->tileofs));
    Read(&pSky->lognumtiles, sizeof(pSky->lognumtiles));

    Read(headspritesect, sizeof(headspritesect));
    Read(headspritestat, sizeof(headspritestat));
    Read(prevspritesect, sizeof(prevspritesect));
    Read(prevspritestat, sizeof(prevspritestat));
    Read(nextspritesect, sizeof(nextspritesect));
    Read(nextspritestat, sizeof(nextspritestat));
    // The map as far as this player has seen it, and what its view drew.
    ReadMine(show2dsector, sizeof(show2dsector));
    ReadMine(show2dwall,   sizeof(show2dwall));
    ReadMine(show2dsprite, sizeof(show2dsprite));
    ReadMine(&automapping, sizeof(automapping));
    ReadMine(gotpic,    sizeof(gotpic));
    ReadMine(gotsector, sizeof(gotsector));

    // Where the local player is (LoadNetworkSnapshotInPlace sets it).
    ReadMine(&initx, sizeof(initx));
    ReadMine(&inity, sizeof(inity));
    ReadMine(&initz, sizeof(initz));
    ReadMine(&inita, sizeof(inita));
    ReadMine(&initsect, sizeof(initsect));

    Read(nBodyGunSprite, sizeof(nBodyGunSprite));
    ReadMine(&movefifoend, sizeof(movefifoend));
    ReadMine(&movefifopos, sizeof(movefifopos));
    Read(&nCurBodyGunNum, sizeof(nCurBodyGunNum));

    ReadMine(&nAmbientChannel, sizeof(nAmbientChannel));   // a sound of this computer's
    Read(&nStopSound,  sizeof(nStopSound));
    Read(&nStoneSound, sizeof(nStoneSound));
    Read(&nSwitchSound, sizeof(nSwitchSound));
    Read(&nElevSound, sizeof(nElevSound));
    ReadMine(&nCreepyTimer, sizeof(nCreepyTimer));   // starts again with every sound this computer plays
    Read(&nCreaturesLeft, sizeof(nCreaturesLeft));

    Read(&nClockVal, sizeof(nClockVal));
    Read(&nRedTicks, sizeof(nRedTicks));
    Read(&nAlarmTicks,  sizeof(nAlarmTicks));
    Read(&nButtonColor, sizeof(nButtonColor));
    Read(&nEnergyChan,  sizeof(nEnergyChan));
    Read(&lCountDown,   sizeof(lCountDown));
    Read(&nEnergyTowers, sizeof(nEnergyTowers));
    // This computer's clocks and the ticks its loop still owes; its view.
    ReadMine(&moveframes, sizeof(moveframes));
    ReadMine(&flash, sizeof(flash));
    //Read(&localclock, sizeof(localclock));
    Read(&totalmoves, sizeof(totalmoves));
    ReadMine(&tclocks,  sizeof(tclocks));
    ReadMine(&tclocks2, sizeof(tclocks2));
    ReadMine(&ototalclock, sizeof(ototalclock));
    ReadMine(&totalclock,  sizeof(totalclock));

    ReadMine(&nSnakeCam,  sizeof(nSnakeCam));
    ReadMine(&nBestLevel, sizeof(nBestLevel));
    ReadMine(&levelnew,   sizeof(levelnew));
    Read(&levelnum,   sizeof(levelnum));

#ifdef YAX_ENABLE
    Read(&numyaxbunches, sizeof(numyaxbunches));
#endif
    psky_t skyInfo;
    Read(&skyInfo, sizeof(skyInfo));

    *tileSetupSky(0) = skyInfo;
}

void MyLoadSave::Save()
{
    psky_t* pSky = tileSetupSky(0);

    Write(&GameStats, sizeof(GameStats));

    Write(&numsectors, sizeof(numsectors));
    Write(&numwalls,   sizeof(numwalls));

    Write(sector, sizeof(sector[0]) * numsectors);
    Write(wall,   sizeof(wall[0])   * numwalls);
    Write(sprite, sizeof(sprite[0]) * kMaxSprites);

    Write(&parallaxtype, sizeof(parallaxtype));
    Write(&showinvisibility, sizeof(showinvisibility));
    Write(&pSky->horizfrac,  sizeof(pSky->horizfrac));
    Write(&pSky->yoffs,  sizeof(pSky->yoffs));
    Write(&pSky->yscale, sizeof(pSky->yscale));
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
    Write(gotpic,    sizeof(gotpic));
    Write(gotsector, sizeof(gotsector));

    Write(&initx, sizeof(initx));
    Write(&inity, sizeof(inity));
    Write(&initz, sizeof(initz));
    Write(&inita, sizeof(inita));
    Write(&initsect, sizeof(initsect));

    Write(nBodyGunSprite, sizeof(nBodyGunSprite));
    Write(&movefifoend, sizeof(movefifoend));
    Write(&movefifopos, sizeof(movefifopos));
    Write(&nCurBodyGunNum, sizeof(nCurBodyGunNum));

    Write(&nAmbientChannel, sizeof(nAmbientChannel));
    Write(&nStopSound,   sizeof(nStopSound));
    Write(&nStoneSound,  sizeof(nStoneSound));
    Write(&nSwitchSound, sizeof(nSwitchSound));
    Write(&nElevSound, sizeof(nElevSound));
    Write(&nCreepyTimer, sizeof(nCreepyTimer));
    Write(&nCreaturesLeft, sizeof(nCreaturesLeft));

    Write(&nClockVal, sizeof(nClockVal));
    Write(&nRedTicks, sizeof(nRedTicks));
    Write(&nAlarmTicks,  sizeof(nAlarmTicks));
    Write(&nButtonColor, sizeof(nButtonColor));
    Write(&nEnergyChan,  sizeof(nEnergyChan));
    Write(&lCountDown, sizeof(lCountDown));
    Write(&nEnergyTowers, sizeof(nEnergyTowers));
    Write(&moveframes, sizeof(moveframes));
    Write(&flash, sizeof(flash));
    //Write(&localclock, sizeof(localclock));
    Write(&totalmoves, sizeof(totalmoves));
    Write(&tclocks,  sizeof(tclocks));
    Write(&tclocks2, sizeof(tclocks2));
    Write(&ototalclock, sizeof(ototalclock));
    Write(&totalclock,  sizeof(totalclock));

    Write(&nSnakeCam,  sizeof(nSnakeCam));
    Write(&nBestLevel, sizeof(nBestLevel));
    Write(&levelnew,   sizeof(levelnew));
    Write(&levelnum,   sizeof(levelnum));

#ifdef YAX_ENABLE
    Write(&numyaxbunches, sizeof(numyaxbunches));
#endif
    psky_t skyInfo = *tileSetupSky(0);
    Write(&skyInfo, sizeof(skyInfo));
}

static MyLoadSave* myLoadSave;

/*
AiFunc aiFunctions[kFuncMax] = {
    FuncElev,
    FuncWallFace,
    FuncSlide,

    FuncCreatureChunk,
    FuncObject,
    FuncTrap,
    FuncEnergyBlock,
    FuncSpark,
};
*/

void LoadSaveSetup()
{
    void ObjectLoadSaveConstruct();
    void SwitchLoadSaveConstruct();
    void AnubisLoadSaveConstruct();
    void PlayerLoadSaveConstruct();
    void SpiderLoadSaveConstruct();
    void WaspLoadSaveConstruct();
    void RunListLoadSaveConstruct();
    void RatLoadSaveConstruct();
    void BubbleLoadSaveConstruct();
    void MummyLoadSaveConstruct();
    void LionLoadSaveConstruct();
    void FishLoadSaveConstruct();
    void LavaDudeLoadSaveConstruct();
    void GunLoadSaveConstruct();
    void StatusLoadSaveConstruct();
    void ViewLoadSaveConstruct();
    void AnimsLoadSaveConstruct();
    void BulletLoadSaveConstruct();
    void GrenadeLoadSaveConstruct();
    void RandomLoadSaveConstruct();
    void MoveLoadSaveConstruct();
    void ItemsLoadSaveConstruct();
    void RaLoadSaveConstruct();
    void RexLoadSaveConstruct();
    void RoachLoadSaveConstruct();
    void ScorpLoadSaveConstruct();
    void SetLoadSaveConstruct();
    void QueenLoadSaveConstruct();
    void SnakeLoadSaveConstruct();

    void LightingLoadSaveConstruct();
    void KexBreakLoadSaveConstruct();
    void KexToggleLoadSaveConstruct();
    void KexInventorySnapshotLoadSaveConstruct();

    myLoadSave = new MyLoadSave();

    ObjectLoadSaveConstruct();
    SwitchLoadSaveConstruct();
    MoveLoadSaveConstruct();
    LightingLoadSaveConstruct();

    RandomLoadSaveConstruct();
    AnimsLoadSaveConstruct();
    StatusLoadSaveConstruct();
    ViewLoadSaveConstruct();
    ItemsLoadSaveConstruct();

    PlayerLoadSaveConstruct();
    GunLoadSaveConstruct();
    BulletLoadSaveConstruct();
    GrenadeLoadSaveConstruct();

    AnubisLoadSaveConstruct();
    SpiderLoadSaveConstruct();
    WaspLoadSaveConstruct();
    RunListLoadSaveConstruct();
    KexBreakLoadSaveConstruct();
    RatLoadSaveConstruct();
    MummyLoadSaveConstruct();
    LionLoadSaveConstruct();
    FishLoadSaveConstruct();
    LavaDudeLoadSaveConstruct();
    RexLoadSaveConstruct();
    RoachLoadSaveConstruct();
    ScorpLoadSaveConstruct();
    SetLoadSaveConstruct();
    QueenLoadSaveConstruct();
    RaLoadSaveConstruct();
    SnakeLoadSaveConstruct();
    BubbleLoadSaveConstruct();
    KexToggleLoadSaveConstruct();
    KexInventorySnapshotLoadSaveConstruct();
}
