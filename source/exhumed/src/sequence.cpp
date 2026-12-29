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

#include "typedefs.h"
#include "sequence.h"
#include "nnbskin.h"
#include "engine.h"
#include "exhumed.h"
#include "sound.h"
#include "player.h"
#include "trigdat.h"
#include "move.h"
#include "view.h"
#include "init.h"
#include "light.h"
#include "baselayer.h"
#ifndef __WATCOMC__
#include <cstring>
#include <cstdio> // for printf
#else
#include <string.h>
#include <stdio.h>
#endif

// TEMP
#include <assert.h>

#define kMaxSequences	4096
#define kMaxSEQFiles 98
#define kMaxSEQFrames	18000
#define kMaxSEQChunks	21000

short sequences = 0;
short frames = 0;
short chunks = 0;
short nPilotLightFrame;
short nPilotLightCount;

short nPilotLightBase;
short laststatustile;

short nShadowWidth = 1;
short nFlameHeight = 1;

short SeqBase[kMaxSequences];
short SeqSize[kMaxSequences];
short SeqFlag[kMaxSequences];

short FrameSound[kMaxSEQFrames];
short FrameSize[kMaxSEQFrames];
short FrameBase[kMaxSEQFrames];
short FrameFlag[kMaxSEQFrames];

short ChunkYpos[kMaxSEQChunks];
short ChunkXpos[kMaxSEQChunks];
short ChunkPict[kMaxSEQChunks];
short ChunkFlag[kMaxSEQChunks];


const char *SeqNames[kMaxSEQFiles] =
{
  "rothands",
  "sword",
  "pistol",
  "m_60",
  "flamer", // 4
  "grenade",
  "cobra",
  "bonesaw",
  "scramble",
  "glove",
  "mummy", // 10
  "skull",
  "poof",
  "kapow",
  "fireball",
  "bubble",
  "spider", // 16
  "anubis",
  "anuball",
  "fish",
  "snakehed", // 20?
  "snakbody",
  "wasp",
  "cobrapow",
  "scorp",
  "joe", // 25
  "status",
  "dead",
  "deadex",
  "anupoof",
  "skulpoof", // 30
  "bullet",
  "shadow",
  "grenroll",
  "grenboom",
  "splash",
  "grenpow",
  "skulstrt",
  "firepoof",
  "bloodhit",
  "lion", // 40
  "items",
  "lavag", // 42
  "lsplash",
  "lavashot",
  "smokebal",
  "firepot",
  "rex",
  "set", // 48
  "queen",
  "roach", // 50
  "hawk",
  "setghost",
  "setgblow",
  "bizztail",
  "bizzpoof",
  "queenegg",
  "roacshot",
  "backgrnd",
  "screens", // 59
  "arrow",
  "fonts",
  "drips",
  "firetrap",
  "magic2",
  "creepy",
  "slider", // 66
  "ravolt",
  "eyehit",
  "font2", // 69
  "seebubbl",
  "blood",
  "drum",
  "poof2",
  "deadbrn",
  "grenbubb",
  "rochfire",
  "rat",
  "boulder",      // NNBuild: written by the Kex converter; absent from the classic data
  "manacle",      // NNBuild: likewise
  "scorpion",     // NNBuild: likewise
  "seedling",     // NNBuild: Queen's hatched scarab; likewise
  "amunbomb",     // NNBuild: the remaster's world Amun bomb; likewise
  "kexmuzzle",      // NNBuild: exact fireball-spawner shooting puff; likewise
  "keximpact",      // NNBuild: exact fireball/boulder impact puff; likewise
  "kexcobrared",    // NNBuild: exact red-cobra impact puff; likewise
  "kexcobragreen",  // NNBuild: exact green-cobra impact puff; likewise
  "kexcobractl",    // NNBuild: exact four-puff callback cadence; likewise
  "kexanuimpact",   // NNBuild: exact Anubis-fireball death animation; likewise
  "kexexplode",     // NNBuild: exact Fx_Explosion01 land effect; likewise
  "kexwaterexp",    // NNBuild: exact Fx_Explosion01_Water effect; likewise
  "kexvasepuff",    // NNBuild: exact ordinary-breakable puff; likewise
  "kexammospawn",   // NNBuild: exact Fx_AmmoSpawn delayed orb; likewise
  "kexhealthspawn", // NNBuild: exact Fx_HealthSpawn delayed orb; likewise
  "kexgibdeath",    // NNBuild: exact Fx_Gibs01 delayed drop actor; likewise
  "kexbirdfeather", // NNBuild: exact Obj_Bird_Feathers loop/fall actor; likewise
  "kexwatersplash", // NNBuild: exact Fx_WaterSplash surface-crossing actor; likewise
  "kexflame"        // NNBuild: exact Proj_Flame flight/sizzle actors; likewise
};

short SeqOffsets[kMaxSEQFiles];
static uint8_t s_seqLoaded[kMaxSEQFiles];   // NNBuild: an optional SEQ that was actually there

int seq_IsLoaded(int nSeq)
{
    return nSeq >= 0 && nSeq < kMaxSEQFiles && s_seqLoaded[nSeq];
}


// Sequence files the classic data does not carry: nothing to load is not an
// error for these, and nothing references their sub-sequences unless the
// file is there (the Kex converter writes them into its data directory).
static bool seq_IsOptional(const char *seqName)
{
    return !Bstrcasecmp(seqName, "boulder") || !Bstrcasecmp(seqName, "manacle")
        || !Bstrcasecmp(seqName, "scorpion") || !Bstrcasecmp(seqName, "seedling")
        || !Bstrcasecmp(seqName, "amunbomb") || !Bstrcasecmp(seqName, "kexmuzzle")
        || !Bstrcasecmp(seqName, "keximpact") || !Bstrcasecmp(seqName, "kexcobrared")
        || !Bstrcasecmp(seqName, "kexcobragreen") || !Bstrcasecmp(seqName, "kexcobractl")
        || !Bstrcasecmp(seqName, "kexanuimpact") || !Bstrcasecmp(seqName, "kexexplode")
        || !Bstrcasecmp(seqName, "kexwaterexp") || !Bstrcasecmp(seqName, "kexvasepuff")
        || !Bstrcasecmp(seqName, "kexammospawn") || !Bstrcasecmp(seqName, "kexhealthspawn")
        || !Bstrcasecmp(seqName, "kexgibdeath") || !Bstrcasecmp(seqName, "kexbirdfeather")
        || !Bstrcasecmp(seqName, "kexwatersplash") || !Bstrcasecmp(seqName, "kexflame");
}

int seq_ReadSequence(const char *seqName)
{
    int i;
    char buffer[BMAX_PATH];
    buffer[0] = '\0';

    strcat(buffer, seqName);
    strcat(buffer, ".seq");

    int hFile = kopen4loadfrommod(buffer, 0);
    if (hFile == -1)
    {
        if (seq_IsOptional(seqName))
            return 0;
        LOG_F(ERROR, "Unable to open '%s'!", buffer);
        kclose(hFile);
        return 0;
    }

    short tag;
    kread(hFile, &tag, sizeof(tag));
#if B_BIG_ENDIAN == 1
    tag = B_LITTLE16(tag);
#endif
    if (tag < 'HI' || tag > 'HI' && tag != 'SD')
    {
        LOG_F(ERROR, "Unsupported sequence version!");
        kclose(hFile);
        return 0;
    }

    short centerx, centery; // TODO - are global vars?
    short nSeqs;
    kread(hFile, &centerx, sizeof(centerx));
    kread(hFile, &centery, sizeof(centery));
    kread(hFile, &nSeqs, sizeof(nSeqs));
#if B_BIG_ENDIAN == 1
    centerx = B_LITTLE16(centerx);
    centery = B_LITTLE16(centery);
    nSeqs = B_LITTLE16(nSeqs);
#endif

    if (nSeqs <= 0 || sequences + nSeqs >= kMaxSequences)
    {
        if (nSeqs < 0)
        {
            LOG_F(ERROR, "Invalid sequence count!");
            kclose(hFile);
            return 0;
        }
        else {
            bail2dos("Not enough sequences available!  Increase array!\n");
        }
    }

    kread(hFile, &SeqBase[sequences], nSeqs * sizeof(SeqBase[0]));
    kread(hFile, &SeqSize[sequences], nSeqs * sizeof(SeqSize[0]));
    kread(hFile, &SeqFlag[sequences], nSeqs * sizeof(SeqFlag[0]));

    for (i = 0; i < nSeqs; i++)
    {
#if B_BIG_ENDIAN == 1
        SeqBase[sequences + i] = B_LITTLE16(SeqBase[sequences + i]);
        SeqSize[sequences + i] = B_LITTLE16(SeqSize[sequences + i]);
        SeqFlag[sequences + i] = B_LITTLE16(SeqFlag[sequences + i]);
#endif
        SeqBase[sequences + i] += frames;
    }

    short vdi = frames;

    int16_t nFrames;
    kread(hFile, &nFrames, sizeof(nFrames));
#if B_BIG_ENDIAN == 1
    nFrames = B_LITTLE16(nFrames);
#endif

    if (nFrames <= 0 || frames + nFrames >= kMaxSEQFrames)
    {
        if (nFrames < 0 )
        {
            LOG_F(ERROR, "Invalid frame count!");
            kclose(hFile);
            return 0;
        }
        else {
            bail2dos("Not enough frames available!  Increase FRAMEMAX!\n");
        }
    }

    kread(hFile, &FrameBase[frames], nFrames * sizeof(FrameBase[0]));
    kread(hFile, &FrameSize[frames], nFrames * sizeof(FrameSize[0]));
    kread(hFile, &FrameFlag[frames], nFrames * sizeof(FrameFlag[0]));
    memset(&FrameSound[frames], -1,  nFrames * sizeof(FrameSound[0]));

    for (i = 0; i < nFrames; i++)
    {
#if B_BIG_ENDIAN == 1
        FrameBase[frames + i] = B_LITTLE16(FrameBase[frames + i]);
        FrameSize[frames + i] = B_LITTLE16(FrameSize[frames + i]);
        FrameFlag[frames + i] = B_LITTLE16(FrameFlag[frames + i]);
#endif
        FrameBase[frames + i] += chunks;
    }

    int16_t nChunks;
    kread(hFile, &nChunks, sizeof(nChunks));
#if B_BIG_ENDIAN == 1
    nChunks = B_LITTLE16(nChunks);
#endif

    if (nChunks < 0 || chunks + nChunks >= kMaxSEQChunks)
    {
        if (nChunks < 0 )
        {
            LOG_F(ERROR, "Invalid chunk count!");
            kclose(hFile);
            return 0;
        }
        else {
            bail2dos("Not enough chunks available!  Increase CHUNKMAX!\n");
        }
    }

    kread(hFile, &ChunkXpos[chunks], nChunks * sizeof(ChunkXpos[0]));
    kread(hFile, &ChunkYpos[chunks], nChunks * sizeof(ChunkYpos[0]));
    kread(hFile, &ChunkPict[chunks], nChunks * sizeof(ChunkPict[0]));
    kread(hFile, &ChunkFlag[chunks], nChunks * sizeof(ChunkFlag[0]));

    for (i = 0; i < nChunks; i++)
    {
#if B_BIG_ENDIAN == 1
        ChunkXpos[chunks + i] = B_LITTLE16(ChunkXpos[chunks + i]);
        ChunkYpos[chunks + i] = B_LITTLE16(ChunkYpos[chunks + i]);
        ChunkPict[chunks + i] = B_LITTLE16(ChunkPict[chunks + i]);
        ChunkFlag[chunks + i] = B_LITTLE16(ChunkFlag[chunks + i]);
#endif
        ChunkXpos[chunks + i] -= centerx;
        ChunkYpos[chunks + i] -= centery;

        short nTile = ChunkPict[chunks + i];
        if (waloff[nTile] == 0)
        {
            tileLoad(nTile);
        }
    }

    sequences += nSeqs;
    FrameBase[frames + nFrames] = chunks + nChunks;
    frames += nFrames;
    SeqBase[sequences] = frames;
    chunks += nChunks;

    if (tag == 'SD')
    {
        short var_20;
        kread(hFile, &var_20, sizeof(var_20));
#if B_BIG_ENDIAN == 1
        var_20 = B_LITTLE16(var_20);
#endif

        // NNBuild: a name is eight characters in the file, with nothing to end
        // it when it has all eight ("RASPRIT2"; shorter ones are filled up with
        // zeros). They were read ten bytes apart into the buffer the file's
        // name was made in, and the two bytes after each were whatever the stack
        // held. That did no harm while a sound's name was cut at eight
        // characters; since the remaster's longer names (kMaxSoundNameLen) such
        // a name ran on into those bytes, and on a computer where they were not
        // zero the game ended at start with "Unable to open sound 'RASPRIT2...'"
        // and some odd characters. Each name has its own ending now.
        enum { kMaxSeqSoundNames = 512 };   // (a frame names its sound in nine bits)
        static char seqSoundName[kMaxSeqSoundNames][9];
        int const nSoundNames = var_20 < 0 ? 0 : var_20 > kMaxSeqSoundNames ? kMaxSeqSoundNames : var_20;
        memset(seqSoundName, 0, sizeof(seqSoundName));

        for (i = 0; i < var_20; i++)
        {
            char name[8] = {};
            kread(hFile, name, 8);
            if (i < nSoundNames)
                memcpy(seqSoundName[i], name, 8);
        }

        short var_24;
        kread(hFile, &var_24, sizeof(var_24));
#if B_BIG_ENDIAN == 1
        var_24 = B_LITTLE16(var_24);
#endif

        for (i = 0; i < var_24; i++)
        {
            short var_28, var_2C;
            kread(hFile, &var_28, sizeof(var_28));
            kread(hFile, &var_2C, sizeof(var_2C));
#if B_BIG_ENDIAN == 1
            var_28 = B_LITTLE16(var_28);
            var_2C = B_LITTLE16(var_2C);
#endif

            // (A frame that names a sound the file does not list plays none.)
            int const nName = var_2C & 0x1FF;
            int hSound = nName < nSoundNames ? LoadSound(seqSoundName[nName]) : -1;

            FrameSound[vdi + var_28] = hSound | (var_2C & 0xFE00);
        }
    }

    kclose(hFile);
    return nSeqs;
}

int seq_GetFirstSeqPicnum(int nSeq)
{
    int i = SeqOffsets[nSeq];
    i = SeqBase[i];
    i = FrameBase[i];
    i = ChunkPict[i];

    return i;
}

void seq_LoadSequences()
{
    int i;

    for (i = 0; i < kMaxSEQFiles; i++)
    {
        SeqOffsets[i] = sequences;
        s_seqLoaded[i] = 0;

        int const nRead = seq_ReadSequence(SeqNames[i]);
        s_seqLoaded[i] = nRead > 0;
        if (nRead == 0 && !seq_IsOptional(SeqNames[i])) {
            LOG_F(ERROR, "Error loading '%s'", SeqNames[i]);
        }
    }

    nShadowPic = seq_GetFirstSeqPicnum(kSeqShadow);
    nShadowWidth = tilesiz[nShadowPic].x;

    nFlameHeight = tilesiz[seq_GetFirstSeqPicnum(kSeqFirePoof)].y;

    nBackgroundPic = seq_GetFirstSeqPicnum(kSeqBackgrnd);

    nPilotLightBase  = SeqBase[SeqOffsets[kSeqFlamer] + 3];
    nPilotLightCount = SeqSize[SeqOffsets[kSeqFlamer] + 3];
    nPilotLightFrame = 0;

    nFontFirstChar = seq_GetFirstSeqPicnum(kSeqFont2);

    short nSize = SeqSize[SeqOffsets[kSeqFont2]];

    for (i = 0; i < nSize; i++)
    {
        picanm[nFontFirstChar + i].xofs = 0;
        picanm[nFontFirstChar + i].yofs = 0;
    }
}

void seq_DrawStatusSequence(short nSequence, uint16_t edx, short ebx)
{
    edx += SeqBase[nSequence];

    short nFrameBase = FrameBase[edx];
    int16_t nFrameSize = FrameSize[edx];

    int const nPal = RemapPLU(kPalNormal);

    while (1)
    {
        nFrameSize--;
        if (nFrameSize < 0)
            break;

        uint8_t nStat = 1; // (thex, they) is middle

        laststatusx = ChunkXpos[nFrameBase] + 160;
        laststatusy = ChunkYpos[nFrameBase] + 100 + ebx;

        short chunkFlag = ChunkFlag[nFrameBase];

        if (chunkFlag & 1) {
            nStat = 0x9; // (thex, they) is middle, and x-flipped
        }

        if (chunkFlag & 2) {
            nStat |= 0x10; // y-flipped
        }

        laststatustile = ChunkPict[nFrameBase];

        if (bHiRes) {
            nStat |= 0x2; // scale and clip to viewing window
        }

        overwritesprite(laststatusx, laststatusy, laststatustile, 0, nStat, nPal);
        nFrameBase++;
    }
}

short seq_GetFrameFlag(short val, short nFrame)
{
    return FrameFlag[SeqBase[val] + nFrame];
}

void seq_DrawPilotLightSeq(int xOffset, int yOffset)
{
    short nSect = nPlayerViewSect[nLocalPlayer];

    if (!(SectFlag[nSect] & kSectUnderwater))
    {
        short nFrame = nPilotLightBase + nPilotLightFrame;
        short nFrameBase = FrameBase[nFrame];
        short nFrameSize = FrameSize[nFrame];

        while (1)
        {
            nFrameSize--;
            if (nFrameSize < 0)
                return;

            short nTile = ChunkPict[nFrameBase];
            int x = ChunkXpos[nFrameBase] + (160 + xOffset);
            int y = ChunkYpos[nFrameBase] + (100 + yOffset);

            rotatesprite(x << 16, y << 16, 0x10000, (-2 * fix16_to_int(nPlayerDAng)) & kAngleMask, nTile, -127, 1, 2, windowxy1.x, windowxy1.y, windowxy2.x, windowxy2.y);
            nFrameBase++;
        }
    }
}

/*
    6 parameters

    arg0 - shade?

*/

int seq_DrawGunSequence(int nSeqOffset, short dx, int xOffs, int yOffs, int nShade, int nPal)
{
    short nFrame = SeqBase[nSeqOffset] + dx;
    short nFrameBase = FrameBase[nFrame];
    short nFrameSize = FrameSize[nFrame];
    short frameFlag = FrameFlag[nFrame];

    while (1)
    {
        nFrameSize--;
        if (nFrameSize < 0)
            break;

        uint8_t nStat = 3;
        int x = ChunkXpos[nFrameBase] + 160;
        int y = ChunkYpos[nFrameBase] + 100;

        if (ChunkFlag[nFrameBase] & 1) {
            nStat = 11;
        }

        if (ChunkFlag[nFrameBase] & 2) {
            nStat |= 0x10;
        }

        short nTile = ChunkPict[nFrameBase];

        if (frameFlag & 4) {
            nShade = -100;
        }

        if (nPlayerInvisible[nLocalPlayer]) {
            nStat |= 0x4;
        }

        overwritesprite(x + xOffs, y + yOffs, nTile, nShade, nStat, nPal);
        nFrameBase++;
    }

    return frameFlag;
}

void seq_DressSprite(tspriteptr_t tsp, int nSeq, int nFrame)
{
    int const nAt = SeqBase[nSeq] + nFrame;
    if (FrameSize[nAt] <= 0)
    {
        tsp->xrepeat = tsp->yrepeat = 0;
        return;
    }
    int const nChunk = FrameBase[nAt];
    tsp->cstat |= 0x80;
    if (ChunkFlag[nChunk] & 1)
    {
        tsp->xoffset = ChunkXpos[nChunk];
        tsp->cstat |= 4;
    }
    else
        tsp->xoffset = -ChunkXpos[nChunk];
    tsp->yoffset = -ChunkYpos[nChunk];
    tsp->picnum = ChunkPict[nChunk];
    if (FrameFlag[nAt] & 4)
        tsp->shade = max(tsp->shade - 100, -128);
}

int seq_GetFrameSound(int val, int edx)
{
    return FrameSound[SeqBase[val] + edx];
}

void seq_MoveSequence(short nSprite, short nSeq, short bx)
{
    assert(nSeq >= 0); // TEMP

    int nSound = FrameSound[SeqBase[nSeq] + bx];
    if (nSound == -1) {
        return;
    }

    if (nSprite > -1) {
        D3PlayFX(nSound, nSprite);
    }
    else {
        PlayLocalSound(nSound, 0);
    }
}

int seq_GetSeqPicnum2(short nSeq, short nFrame)
{
    short nBase = FrameBase[SeqBase[nSeq] + nFrame];
    return ChunkPict[nBase];
}

int seq_GetSeqPicnum(short nSeq, short edx, short ebx)
{
    edx += SeqOffsets[nSeq];
    ebx += SeqBase[edx];
    short c = FrameBase[ebx];

    return ChunkPict[c];
}

// FONT2 ends at ']' in the DOS data. Reading beyond it for a player
// name (e.g. '_') would use frames from the next animation instead.
int seq_GetFontTile(int c)
{
    c = Btoupper((unsigned char)c);
    if (c == '_')
        c = '-';
    if (c < 32 || c - 32 >= SeqSize[SeqOffsets[kSeqFont2]])
        c = '?';
    return seq_GetSeqPicnum(kSeqFont2, 0, c - 32);
}

int seq_PlotArrowSequence(short nSprite, short nSeq, int nVal)
{
    tspriteptr_t pTSprite = &tsprite[nSprite];
    int nAngle = GetMyAngle(nCamerax - pTSprite->x, nCameray - pTSprite->y);

    int nSeqOffset = ((((pTSprite->ang + 512) - nAngle) + 128) & kAngleMask) >> 8;

    short nFrame = SeqBase[nSeqOffset + nSeq] + nVal;

    short nFrameBase = FrameBase[nFrame];
    short nFrameSize = FrameSize[nFrame];

    uint8_t nShade = pTSprite->shade;
    short nStat = pTSprite->cstat;

    nStat |= 0x80;

    if (nSeqOffset & 3) {
        nStat |= 0x18;
    }
    else {
        nStat &= 0x0E7;
    }

    if (FrameFlag[nFrame] & 4) {
        nShade -= 100;
    }

    pTSprite->cstat = nStat;
    pTSprite->shade = nShade;
    pTSprite->statnum = nFrameSize;

    if (ChunkFlag[nFrameBase] & 1)
    {
        pTSprite->xoffset = ChunkXpos[nFrameBase];
        pTSprite->cstat |= 4;
    }
    else
    {
        pTSprite->xoffset = -ChunkXpos[nFrameBase];
    }

    pTSprite->yoffset = -ChunkYpos[nFrameBase];
    pTSprite->picnum = ChunkPict[nFrameBase];

    return ChunkPict[nFrameBase];
}

// Read complete actions from this SEQ only. Absent files share an offset
// with the next file and the demo contains SEQs with missing ART.
int seq_ActorFrames(int file, int action, int *height)
{
    if (!seq_IsLoaded(file) || action < 0) return 0;
    int const end = file + 1 < kMaxSEQFiles ? SeqOffsets[file + 1] : sequences;
    int const seq = SeqOffsets[file] + action;
    if (seq >= end || SeqBase[seq] < 0 || SeqBase[seq] + SeqSize[seq] > frames) return 0;
    int count = 0;
    for (int i = 0; i < SeqSize[seq]; ++i)
    {
        int const frame = SeqBase[seq] + i;
        int const first = FrameBase[frame], n = FrameSize[frame];
        if (!n) continue; // a death effect can end with empty frames
        if (count != i || first < 0 || n < 0 || first + n > chunks) return 0;
        int top = INT_MAX, bottom = INT_MIN;
        for (int j = first; j < first + n; ++j)
        {
            int const tile = ChunkPict[j];
            if ((unsigned)tile >= MAXTILES || !tilesiz[tile].x || !tilesiz[tile].y) return 0;
            int const y = ChunkYpos[j] + NNB_SkinBottom(tile, true);
            top = min(top, y - tilesiz[tile].y);
            bottom = max(bottom, y);
        }
        if (height && !count) *height = bottom - top;
        ++count;
    }
    return count;
}

// Change the whole composition once. Keep the SEQ's own per-piece offsets,
// flips, muzzle flashes and layering, even on multi-part death frames.
int seq_PlotPlayer(int index, int sequence, int frame, int xr, int yr, int foot)
{
    int const f = SeqBase[sequence] + frame;
    int const start = FrameBase[f], n = FrameSize[f];
    if (n <= 0 || spritesortcnt + n > maxspritesonscreen) return -1;
    int bottom = INT_MIN;
    for (int i = start; i < start + n; ++i)
    {
        int const tile = ChunkPict[i];
        if ((unsigned)tile >= MAXTILES || !tilesiz[tile].y || !tilesiz[tile].x) return -1;
        bottom = max(bottom, ChunkYpos[i] + NNB_SkinBottom(tile, true));
    }
    auto &t = tsprite[index];
    t.cstat &= ~(CSTAT_SPRITE_XFLIP | CSTAT_SPRITE_YFLIP);
    t.xrepeat = clamp(xr, 1, 255);
    t.yrepeat = clamp(yr, 1, 255);
    t.z = foot - bottom * 4 * t.yrepeat;
    t.clipdist |= TSPR_FLAGS_NO_AUTOANIM;
    int const first = spritesortcnt;
    seq_PlotSequence(index, sequence, frame, 1); // already selected the correct view
    return first;
}

// PowerSlave projects a round patch sized from the first picture of a
// sequence. Network players already have a coloured floor marker.
static bool seq_SetShadow(tspritetype &t, int pic)
{
    if (!(t.cstat & 0x101) || (unsigned)t.owner >= MAXSPRITES)
        return false;
    auto const &actor = sprite[t.owner];
    if (actor.statnum == 100 && nNetPlayerCount)
        return false;
    int const floorZ = sector[t.sectnum].floorz;
    if (floorZ <= eyelevel[nLocalPlayer] + initz)
        return false;

    int width = tilesiz[pic].x;
    // Skin frames can have a very different pixel density from Joe.
    if (actor.statnum == 100 && (t.clipdist & TSPR_FLAGS_NO_AUTOANIM) && actor.xrepeat)
        width = scale(width, t.xrepeat, actor.xrepeat);
    int const size = ((width << 5) / nShadowWidth) - ((floorZ - t.z) >> 10);
    t.picnum = nShadowPic;
    t.cstat = CSTAT_SPRITE_TRANSLUCENT | CSTAT_SPRITE_ALIGNMENT_FLOOR;
    t.z = videoGetRenderMode() >= REND_POLYMOST ? floorZ : floorZ + 1;
    t.xrepeat = t.yrepeat = clamp(size, 1, 255);
    t.statnum = -3;
    t.pal = 0;
    return true;
}

void seq_PlotSkinShadow(tspriteptr_t body)
{
    // A one-piece replacement keeps the original sprite for the body.
    // Only the shadow needs a new slot.
    if (nNetPlayerCount || spritesortcnt >= maxspritesonscreen)
        return;
    auto &shadow = tsprite[spritesortcnt];
    shadow = *body;
    if (seq_SetShadow(shadow, body->picnum))
        ++spritesortcnt;
}

int seq_PlotSequence(short nSprite, short edx, short nFrame, short ecx)
{
    tspriteptr_t pTSprite = &tsprite[nSprite];
    int nAngle = GetMyAngle(nCamerax - pTSprite->x, nCameray - pTSprite->y);

    int val;

    if (ecx & 1)
    {
        val = 0;
    }
    else
    {
        val = (((pTSprite->ang - nAngle) + 128) & kAngleMask) >> 8;
    }

    int eax = SeqBase[edx] + nFrame;
    int edi = SeqBase[edx + val] + nFrame;

    short nBase = FrameBase[edi];
    short nSize = FrameSize[edi];

    int8_t shade = pTSprite->shade;

    if (FrameFlag[eax] & 4)
    {
        shade -= 100;
    }

    short nPict = ChunkPict[nBase];

    if (ecx & 0x100)
    {
        edx = -3;
    }
    else
    {
        edx = 100;
    }

    int esi = nSize + 1;
    esi += edx;

    int var_14 = edx + 1;

    while (1)
    {
        esi--;
        nSize--;

        if (esi < var_14) {
            break;
        }

        tspriteptr_t tsp = &tsprite[spritesortcnt++];
        tsp->x       = pTSprite->x;
        tsp->y       = pTSprite->y;
        tsp->z       = pTSprite->z;
        tsp->shade   = shade;
        tsp->pal     = pTSprite->pal;
        tsp->xrepeat = pTSprite->xrepeat;
        tsp->yrepeat = pTSprite->yrepeat;
        tsp->ang     = pTSprite->ang;
        tsp->owner   = pTSprite->owner;
        tsp->sectnum = pTSprite->sectnum;
        tsp->cstat   = pTSprite->cstat |= 0x80;
        tsp->statnum = esi;
        tsp->clipdist = pTSprite->clipdist & TSPR_FLAGS_NO_AUTOANIM;

        if (ChunkFlag[nBase] & 1)
        {
            tsp->xoffset = ChunkXpos[nBase];
            tsp->cstat |= 4; // x-flipped
        }
        else
        {
            tsp->xoffset = -ChunkXpos[nBase];
        }

        // Some Lava Man chunks exceed the sprite's signed 8-bit
        // yoffset. Preserve the full SEQ offset in the rendered Z.
        if (tsp->clipdist & TSPR_FLAGS_NO_AUTOANIM)
        {
            tsp->yoffset = 0;
            tsp->z += ChunkYpos[nBase] * 4 * tsp->yrepeat;
        }
        else
            tsp->yoffset = -ChunkYpos[nBase];
        tsp->picnum = ChunkPict[nBase];

        nBase++;
    }

    if (!seq_SetShadow(*pTSprite, nPict))
        pTSprite->owner = -1;

    return nPict;
}
