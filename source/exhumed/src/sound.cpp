//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 Nuke.YKT, sirlemonhead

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

#include "compat.h"
#include "baselayer.h"
#include "renderlayer.h" // for win_gethwnd()
#include "build.h"
#include "cache1d.h"
#include "fx_man.h"
#include "keyboard.h"
#include "control.h"
#include "engine.h"
#include "exhumed.h"
#include "config.h"
#include "sound.h"
#include "kextactile.h"
#include "init.h"
#include "object.h"
#include "player.h"
#include "kexbreak.h"
#include "random.h"
#include "snake.h"
#include "runlist.h"
#include "trigdat.h"
#include "sequence.h"
#include "cd.h"
#include "nnbnet.h"
#include "nnbskinvoice.h"
#include "nnbzeroping.h"   // NNBuild: the match run ahead (zero ping, glue/nnbahead.h)
#include "nnbsimloops.h"   // NNBuild: SoundSettleLoops

#define kMaxFXVolume   255

#if 0
extern "C" {
#include "usrhooks.h"
#include "music.h"
#include "multivoc.h"
#include "fx_man.h"
#include "midi.h"
#include "mpu401.h"
}
#endif

short nSoundsPlaying = 0;
short nAmbientChannel = -1;

short nStopSound;
short nStoneSound;
short nSwitchSound;

short nLocalEyeSect;
short nElevSound;
short nCreepyTimer;

const char *SoundFiles[kMaxSoundFiles] =
{
  "spl_big",
  "spl_smal",
  "bubble_l",
  "grn_drop",
  "p_click",
  "grn_roll",
  "cosprite",
  "m_chant0",
  "anu_icu",
  "item_reg",
  "item_spe", // 10
  "item_key",
  "torch_on", // 12
  "jon_bnst",
  "jon_gasp",
  "jon_land",
  "jon_gags",
  "jon_fall",
  "jon_drwn",
  "jon_air1",
  "jon_glp1", // 20
  "jon_bbwl",
  "jon_pois",
  "amb_ston",
  "cat_icu",
  "bubble_h",
  "set_land",
  "jon_hlnd",
  "jon_laf2",
  "spi_jump",
  "jon_scub", // 30
  "item_use",
  "tr_arrow",
  "swi_foot",
  "swi_ston",
  "swi_wtr1",
  "tr_fire",
  "m_skull5",
  "spi_atak",
  "anu_hit",
  "fishdies", // 40
  "scrp_icu",
  "jon_wade",
  "amb_watr",
  "tele_1",
  "wasp_stg",
  "res",
  "drum4",
  "rex_icu",
  "m_hits_u",
  "q_tail", // 50
  "vatr_mov",
  "jon_hit3",
  "jon_t_2", // 53
  "jon_t_1",
  "jon_t_5",
  "jon_t_6",
  "jon_t_8",
  "jon_t_4",
  "rasprit1",
  "jon_fdie", // 60
  "wijaf1",
  "ship_1",
  "saw_on",
  "ra_on",
  "amb_ston", // 65
  "vatr_stp", // 66
  "mana1",
  "mana2",
  "ammo",
  "pot_pc1", // 70?
  "pot_pc2",
  "weapon",
  "alarm",
  "tick1",
  "scrp_zap", // 75
  "jon_t_3",
  "jon_laf1",
  "blasted",
  "jon_air2" // 79
};

short StaticSound[kMaxSoundFiles];

// TODO - temp location. Needs to exist within config file
//
// Sound variables
//
//int FXDevice;
//int MusicDevice;
//int FXVolume;
//int MusicVolume;
//int SoundToggle;
//int MusicToggle;
//int VoiceToggle;
//int AmbienceToggle;
//fx_blaster_config BlasterConfig;
//int NumVoices;
//int NumChannels;
//int NumBits;
//int MixRate;
//int32 MidiPort;
//int ReverseStereo;

int nNextFreq;
int nTotalSoundBytes;
int nSoundCount;
short nSwirlyFrames;

short nDistTable[256];

struct ActiveSound
{
    short nSprite;
    short nSound;
    short f_4; // volume
    short nAngle;
    short f_8; // volume
    short f_a;
    short f_c;
    int hFX; // ASS FX_() handle
    int baseRate; // Two players can use different recordings of the same sound.
    int f_12; // pitch
    int f_16; // pitch
    int nClock;
    int x;
    int y;
    int z;
    short nSector;
    short nChannel;
};

ActiveSound sActiveSound[kMaxActiveSounds];

#if 0
int AIL_allocate_sample_handle(int);
int AIL_allocate_sequence_handle(int);
void AIL_startup(void);
void AIL_set_preference(int, int);
int AIL_install_DIG_INI(void);
int AIL_install_MDI_INI(void);
void AIL_shutdown(void);
void AIL_end_sequence(int);
void AIL_set_sequence_volume(int, int, int);
void AIL_init_sequence(int, char*, int);
void AIL_start_sequence(int);
void AIL_set_sequence_loop_count(int, int);
void AIL_set_sequence_volume(int, int, int);
void AIL_set_sample_playback_rate(int, int);
void AIL_end_sample(int);
int AIL_sample_status(int);
void AIL_set_sample_volume(int, int);
void AIL_set_sample_pan(int, int);
void AIL_init_sample(int);
void AIL_set_sample_file(int, char*, int);
void AIL_start_sample(int);
void AIL_set_sample_loop_count(int, int);
int AIL_sample_playback_rate(int);
char AIL_error[256];
#endif
char pMusicBuf[45000];
char szSoundName[kMaxSounds][kMaxSoundNameLen];
char *SoundBuf[kMaxSounds];
int SoundLen[kMaxSounds];
char SoundLock[kMaxSounds];
// Whether the loaded data loops. A VOC answers with its own block 6 marker; a
// remaster WAV cannot, so kexsound.txt's flag is remembered here at load.
static char SoundLoops[kMaxSounds];

// Byte 26 being 6 was the old loop test everywhere in this file -- the VOC's
// first data block being type 6, "repeat start" -- and it only means that on
// a VOC, which starts with "Creative". A remaster WAV starts with "RIFF" and
// byte 26 of one is mid-sample-rate.
static inline int SoundIsLoop(int nSound)
{
    if (SoundLoops[nSound])
        return 1;
    return SoundBuf[nSound] && memcmp(SoundBuf[nSound], "Creative", 8) == 0
        && SoundBuf[nSound][26] == 6;
}

static int BaseSampleRate(ActiveSound &a)
{
    if (a.baseRate <= 0 && a.hFX > 0) FX_GetFrequency(a.hFX, &a.baseRate);
    return max(a.baseRate, 0);
}

static NNB_SkinCue PlayerCue(char const *name)
{
    using Cue = NNB_SkinCue;
    if (!Bstrncasecmp(name, "jon_", 4))
    {
        name += 4;
        if (!Bstrncasecmp(name, "hit", 3) || !Bstrcasecmp(name, "pois") || !Bstrcasecmp(name, "gags")) return Cue::Pain;
        if (!Bstrncasecmp(name, "die", 3) || !Bstrcasecmp(name, "drwn") || !Bstrcasecmp(name, "fdie")) return Cue::Death;
        if (!Bstrcasecmp(name, "fall")) return Cue::Fall;
        if (!Bstrcasecmp(name, "jump")) return Cue::Jump;
        if (!Bstrcasecmp(name, "land") || !Bstrcasecmp(name, "hlnd")) return Cue::Land;
        if (!Bstrcasecmp(name, "gasp") || !Bstrncasecmp(name, "air", 3) || !Bstrcasecmp(name, "glp1")) return Cue::Gasp;
        // jon_laf2 belongs to the logo and game-over screens.
        if (!Bstrncasecmp(name, "t_", 2) || !Bstrcasecmp(name, "laf1")) return Cue::OneLiner;
    }
    if (!Bstrncasecmp(name, "k_whit", 6) || !Bstrcasecmp(name, "k_electrocute")) return Cue::Pain;
    if (!Bstrncasecmp(name, "k_jdie", 6)) return Cue::Death;
    return Cue::Other;
}

static nnb_skinvoice_t PlayerVoice(int sound, int source, bool local)
{
    if (SoundIsLoop(sound) || (!local && source < 0)) return {};
    auto const cue = PlayerCue(szSoundName[sound]);
    if (cue == NNB_SkinCue::Other) return {};
    // Player sequences and kill lines can come from the second body
    // rendered on the other side of a stacked sector.
    for (int p = 0; p < nTotalPlayers; ++p)
        if (local ? p == nLocalPlayer : (PlayerList[p].nSprite == source || nDoppleSprite[p] == source))
            return NNB_PlayerVoice(p, nLocalPlayer, !ExNet_Enabled() || ExNet_IsServer(), cue);
    return {};
}

extern char message_text[80];
extern short message_timer;

int S, dig, mdi, handle;
int nActiveSounds;

short nLocalSectFlags;
short nLocalChan;

uint8_t nPanTable[] = {
    0, 2, 4, 6, 8, 10, 12, 14,
    16, 18, 20, 22, 24, 26, 28, 30,
    32, 34, 36, 38, 40, 42, 44, 46,
    48, 50, 52, 54, 56, 58, 60, 62,
    64, 66, 68, 70, 72, 74, 76, 78,
    80, 82, 84, 86, 88, 90, 92, 94,
    96, 98, 100, 102, 104, 106, 108, 110,
    112, 114, 116, 118, 120, 122, 124, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128
};

void CalcASSPan(int nPan, int nVolume, int *pLeft, int *pRight)
{
    if (nPan < 0)
        nPan = 0;
    else if (nPan > 127)
        nPan = 127;

    if (nVolume < 0)
        nVolume = 0;
    else if (nVolume > 127)
        nVolume = 127;

    *pLeft = mulscale6(nPanTable[nPan], nVolume);
    *pRight = mulscale6(nPanTable[127-nPan], nVolume);
}

void ASSCallback(intptr_t num)
{
    if ((int32_t)num == MUSIC_ID) {
        return;
    }

    // TODO: add mutex?
    if ((int32_t)num == -1)
        handle = -1;
    else if ((int32_t)num >= 0 && (int32_t)num < kMaxActiveSounds)
        sActiveSound[num].hFX = -1;
}

void CreateDistTable(void)
{
    int eax = 260;

    for (int i = 0; i < 256; i++)
    {
        if (eax > 65280)
        {
            nDistTable[i] = 255;
        }
        else
        {
            nDistTable[i] = eax >> 8;

            eax = (eax * eax) >> 8;
        }
    }
}

void InitSoundInfo(void)
{
    int i;
    memset(sActiveSound, 255, sizeof(sActiveSound));

    for (i = 0; i < kMaxActiveSounds; i++)
    {
        sActiveSound[i].nChannel = 0;
        sActiveSound[i].hFX = -1;
    }
    nActiveSounds = i;

    handle = -1;
}

void InitFX(void)
{
#ifdef MIXERTYPEWIN
    void* initdata = (void*)win_gethwnd(); // used for DirectSound
#else
    void* initdata = NULL;
#endif

    dig = 0;

    if (bNoSound)
        return;

    if (FX_Init(NumVoices, NumChannels, MixRate, initdata) != FX_Ok)
    {
        DebugOut("Error initializing sound card!\n");
        LOG_F(ERROR, "Error initializing sound card!");
        DebugOut("ERROR: %s\n", FX_ErrorString(FX_Error));
        return;
    }

    dig = 1;

    FX_SetCallBack(ASSCallback);

    CreateDistTable();
    InitSoundInfo();

    nTotalSoundBytes = 0;
    nSoundCount = 0;
    nCreepyTimer = kCreepyCount;

    SetMasterFXVolume(FXVolume);

#if 0
    int status = FX_Init(FXDevice, NumVoices, NumChannels, NumBits, MixRate);
    if (status == FX_Ok)
    {
        FX_SetVolume(FXVolume);

        if (ReverseStereo == 1) {
            FX_SetReverseStereo(!FX_GetReverseStereo());
        }
    }

    if (status != FX_Ok) {
//		Error("Sound startup error: %s", FX_ErrorString(FX_Error));
    }

    status = FX_SetCallBack(testcallback);

    if (status != FX_Ok) {
//		Error("Sound startup error: %s", FX_ErrorString(FX_Error));
    }
#endif
}

void UnInitFX()
{
    FX_Shutdown();
}

#if 0
void InitMusic()
{
    if (bNoSound)
    {
        mdi = 0;
        return;
    }

    mdi = AIL_install_MDI_INI();
    if (!mdi)
    {
        LOG_F(ERROR, "AIL_install midi failed");
        return;
    }
    S = AIL_allocate_sequence_handle(mdi);
    if (!S)
    {
        LOG_F(ERROR, "midi handle failed");
        return;
    }
}

void UnInitMusic()
{
    if (mdi)
        AIL_end_sequence(S);
}

void FadeSong()
{
    AIL_set_sequence_volume(S, 0, 1000);
}

int LoadSong(const char *song)
{
    FILE *f;
    if (!mdi)
        return 0;

    AIL_end_sequence(S);
    f = fopen(song, "rb");
    if (!f)
    {
        sprintf(message_text, "Unable to midi open file '%s'!\n", song);
        message_timer = 1000;
        return 0;
    }

    if (fread(pMusicBuf, sizeof(pMusicBuf), 1, f) == sizeof(pMusicBuf))
    {
        sprintf(message_text, "Programmer error: not enough memory allocated for song file.\n");
        message_timer = 1000;
        fclose(f);
        return 0;
    }
    fclose(f);

    AIL_init_sequence(S, pMusicBuf, 0);
    AIL_start_sequence(S);
    AIL_set_sequence_loop_count(S, 0);
    AIL_set_sequence_volume(S, gMusicVolume>>1, 0);
}
#else
void InitMusic()
{
}

void UnInitMusic()
{
}

void FadeSong()
{
}

int LoadSong(const char *song)
{
    UNREFERENCED_PARAMETER(song);
    return 0;
}
#endif

int LoadSound(const char *sound)
{
    if (!dig)
        //return 0;
        return -1;

    int i;

    for (i = 0; i < nSoundCount; i++)
    {
        if (!Bstrncasecmp(szSoundName[i], sound, kMaxSoundNameLen))
            return i;
    }

    if (i >= kMaxSounds)
        bail2dos("Too many sounds being loaded... increase array size\n");

    strncpy(szSoundName[i], sound, kMaxSoundNameLen);

    char buffer[BMAX_PATH];
    buffer[0] = 0;

    strncat(buffer, szSoundName[i], kMaxSoundNameLen);

    // (Spaces at the end of a name are not part of it. This began at the
    // string's ending zero and so never cut anything.)
    for (size_t nLen = strlen(buffer); nLen > 0 && buffer[nLen - 1] == ' '; nLen--)
        buffer[nLen - 1] = '\0';

    static const char *soundfileformats[] = { ".ogg", ".wav", ".voc" };
    char sndfilename[BMAX_PATH];
    buildvfs_kfd hSnd = buildvfs_kfd_invalid;

    // The remaster's own recording of this sound, when it has one -- the .kpf
    // is on the search path in -kex mode, so the path opens directly.
    int nKexLoop = 0;
    char const *pzKexPath = KexSound_Alias(buffer, &nKexLoop);
    if (pzKexPath)
    {
        hSnd = kopen4loadfrommod(pzKexPath, 0);
        SoundLoops[i] = (char)((hSnd != buildvfs_kfd_invalid) ? nKexLoop : 0);
    }

    for (auto fmt : soundfileformats)
    {
        if (hSnd != buildvfs_kfd_invalid)
            break;
        strcpy(sndfilename, buffer);
        strcat(sndfilename, fmt);

        hSnd = kopen4loadfrommod(sndfilename, 0);
    }

    if (hSnd != buildvfs_kfd_invalid)
    {
        int nSize = kfilelength(hSnd);
        SoundLock[i] = 255; // TODO: implement cache lock properly
        SoundLen[i] = nSize;
        g_cache.allocateBlock((intptr_t*)&SoundBuf[i], nSize, &SoundLock[i]);

        if (!SoundBuf[i])
            bail2dos("Error allocating buf '%s' to %lld  (size=%ld)!\n", buffer, (intptr_t)&SoundBuf[i], nSize);

        if (kread(hSnd, SoundBuf[i], nSize) != nSize)
            bail2dos("Error reading '%s'!\n", buffer);
    }
    else
    {
        // Testing aid: NNB_SOUNDLOG=1 names every sound that was asked for and
        // not found (the demo asks for sounds it does not have, and plays on;
        // tests/exhumed/sounds.sh checks that none of them is in its data).
        static int const soundLog = getenv("NNB_SOUNDLOG") ? atoi(getenv("NNB_SOUNDLOG")) : 0;
        if (soundLog)
            LOG_F(INFO, "Sound: '%s' was not found", buffer);
        if (!ISDEMOVER) {
            bail2dos("Unable to open sound '%s'!\n", buffer); // demo tries to load sound files it doesn't have
        }

        SoundBuf[i] = NULL;
        SoundLen[i] = 0;
        return -1;
    }

    kclose(hSnd);
    nSoundCount++;
    return i;
}

#if 0
void FreeSounds(void)
{
    int i;
    for (i = 0; i < nSoundCount; i++)
        free(SoundBuf[i]);
}
#endif

void LoadFX(void)
{
    if (!dig)
        return;

    int i;
    for (i = 0; i < kMaxSoundFiles; i++)
    {
        StaticSound[i] = LoadSound(SoundFiles[i]);

        if (StaticSound[i] < 0)
            bail2dos("error loading static sound #%d ('%.8s')\n", i, SoundFiles[i]);
    }
    if (getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG")))   // (testing aid, see LoadSound)
        LOG_F(INFO, "Sound: the game's own %d sounds are loaded", (int)kMaxSoundFiles);
}

void GetSpriteSoundPitch(short nSector, int *pVolume, int *pPitch)
{
    if (nSector < 0)
        return;

    if ((SectFlag[nSector] ^ nLocalSectFlags) & kSectUnderwater)
    {
        *pVolume >>= 1;
        *pPitch -= 1200;
    }
}

void BendAmbientSound(void)
{
    if (nAmbientChannel < 0 || g_nnbAhead)   // NNBuild: (the match run ahead changes nothing that plays)
        return;

    ActiveSound *pASound = &sActiveSound[nAmbientChannel];
    //AIL_set_sample_playback_rate(pASound->f_e, nDronePitch+11000);

    if (pASound->hFX > 0)
        FX_SetFrequency(pASound->hFX, nDronePitch+11000);
}

void CheckAmbience(short nSector)
{
    if (g_nnbAhead)   // NNBuild: (as BendAmbientSound)
        return;

    if (SectSound[nSector] != -1)
    {
        short nSector2 = SectSoundSect[nSector];
        walltype *pWall = &wall[sector[nSector2].wallptr];

        if (nAmbientChannel < 0)
        {
            PlayFXAtXYZ(SectSound[nSector]|0x4000, pWall->x, pWall->y, sector[nSector2].floorz, nSector);
            return;
        }

        ActiveSound *pASound = &sActiveSound[nAmbientChannel];

        if (nSector == nSector2)
        {
            spritetype const *pSprite = &sprite[PlayerList[nLocalPlayer].nSprite];
            pASound->x = pSprite->x;
            pASound->y = pSprite->y;
            pASound->z = pSprite->z;
        }
        else
        {
            pASound->x = pWall->x;
            pASound->y = pWall->y;
            pASound->z = sector[nSector2].floorz;
        }
    }
    else if (nAmbientChannel != -1)
    {
        if (sActiveSound[nAmbientChannel].hFX > 0)
            FX_StopSound(sActiveSound[nAmbientChannel].hFX);

        sActiveSound[nAmbientChannel].hFX = -1;
        nAmbientChannel = -1;
    }
}

int GetDistFromDXDY(int dx, int dy)
{
    int nSqr = dx*dx+dy*dy;
    return (nSqr>>3)-(nSqr>>5);
}

#if 0
void MuteSounds(void)
{
    if (!dig)
        return;

    int i;
    ActiveSound *pASound = sActiveSound;
    pASound++;
    for (i = 1; i < kMaxActiveSounds; i++, pASound++)
    {
        if (pASound->f_e > -1 && FX_SoundActive(pASound->f_e))
            FX_SetPan(pASound->f_e, 0, 0, 0);
    }
}

void SetChanPan(int nSound, int nPan)
{
    AIL_set_sample_pan(sActiveSound[nSound].f_e, nPan);
}
#endif

void SoundBigEntrance(void)
{
    StopAllSounds();
    ActiveSound *pASound = sActiveSound;

    for (int i = 0; i < 4; i++, pASound++)
    {
#if 0
        AIL_init_sample(pASound->f_e);
        short nPitch = i*512-1200;
        pASound->f_16 = nPitch;
        AIL_set_sample_playback_rate(pASound->f_e, 11000+nPitch);
        AIL_set_sample_file(pASound->f_e, SoundBuf[12], -1);
        AIL_set_sample_volume(pASound->f_e, 200);
        AIL_set_sample_pan(pASound->f_e, 63-(i&1)*127);
        AIL_start_sample(pASound->f_e);
#endif
        short nPitch = i*512-1200;
        pASound->f_16 = nPitch;
        int nLeft, nRight;
        CalcASSPan(63-(i&1)*127, 200, &nLeft, &nRight);

        if (pASound->hFX > 0)
            FX_StopSound(pASound->hFX);

        pASound->baseRate = 0;
        pASound->hFX = FX_Play(SoundBuf[kSoundTorchOn], SoundLen[kSoundTorchOn], -1, 0, 0, max(nLeft, nRight), nLeft, nRight, 0, fix16_one, i);

        if (pASound->hFX > 0)
            FX_SetFrequency(pASound->hFX, 11000+nPitch);
    }
}

void StartSwirly(int nActiveSound)
{
    ActiveSound *pASound = &sActiveSound[nActiveSound];
    pASound->nAngle &= kAngleMask;

    //AIL_init_sample(pASound->f_e);
    short nPitch = nNextFreq - RandomSize(9);
    pASound->f_16 = nPitch;

    nNextFreq = 25000 - RandomSize(10) * 6;
    if (nNextFreq > 32000)
        nNextFreq = 32000;

    //AIL_set_sample_file(pASound->f_e, SoundBuf[StaticSound[kSoundMana1]], -1);

    int nVolume = nSwirlyFrames+1;
    if (nVolume >= 220)
        nVolume = 220;

    pASound->f_4 = nVolume;

    int nPan = pASound->nAngle & 127;
    int nLeft, nRight;

    CalcASSPan(nPan, nVolume, &nLeft, &nRight);

    if (pASound->hFX > 0)
        FX_StopSound(pASound->hFX);

    pASound->baseRate = 0;
    pASound->hFX = FX_Play(SoundBuf[StaticSound[kSoundMana1]], SoundLen[StaticSound[kSoundMana1]], -1, 0, 0, max(nLeft, nRight), nLeft, nRight, 0, fix16_one, nActiveSound);

//    if (pASound->hFX > 0)
//y        FX_SetFrequency(pASound->hFX, nPitch);

#if 0
    AIL_set_sample_volume(pASound->f_e, nVolume);
    AIL_set_sample_playback_rate(pASound->f_e, nPitch);
    AIL_set_sample_loop_count(pASound->f_e, 1);
    AIL_set_sample_pan(pASound->f_e, pASound->f_6);
    AIL_start_sample(pASound->f_e);
#endif
}

void StartSwirlies()
{
    StopAllSounds();

    nNextFreq = 19000;
    nSwirlyFrames = 0;

    for (int i = 1; i <= 4; i++)
        StartSwirly(i);
}

void UpdateSwirlies()
{
    nSwirlyFrames++;
    ActiveSound* pASound = sActiveSound;
    pASound++;

    for (int i = 1; i <= 4; i++, pASound++)
    {
        if (pASound->hFX <= 0 || !FX_SoundActive(pASound->hFX))
            StartSwirly(i);

        if (pASound->hFX > 0)
        {
            int nLeft, nRight;
            int nPan = 64+(Sin((int)totalclock<<(4+i))>>8);
            CalcASSPan(nPan, pASound->f_4, &nLeft, &nRight);
            FX_SetPan(pASound->hFX, max(nLeft, nRight), nLeft, nRight);
            FX_SetFrequency(pASound->hFX, pASound->f_16);
        }
        //AIL_set_sample_pan(pASound->f_e, 64+(Sin((int)totalclock<<(4+i))>>8));
    }
}

void UpdateSounds()
{
    if (!dig || nFreeze)
        return;

    nLocalSectFlags = SectFlag[nPlayerViewSect[nLocalPlayer]];
//    spritetype *pSprite = &sprite[PlayerList[nLocalPlayer].nSprite];
    int x, y;
    short ang;

    if (nSnakeCam >= 0)
    {
        Snake *pSnake = &SnakeList[nSnakeCam];
        spritetype *pSnakeSprite = &sprite[pSnake->nSprites[0]];
        x = pSnakeSprite->x;
        y = pSnakeSprite->y;
        ang = pSnakeSprite->ang;
    }
    else
    {
        x = initx;
        y = inity;
        ang = inita;
    }

    ActiveSound* pASound = sActiveSound;
    pASound++;

    for (int i = 1; i < kMaxActiveSounds; i++, pASound++)
    {
        if (FX_SoundValidAndActive(pASound->hFX))
        {
            short nSoundSprite = pASound->nSprite;
            int dx, dy;
            if (nSoundSprite < 0)
            {
                dx = x-pASound->x;
                dy = y-pASound->y;
            }
            else
            {
                dx = x-sprite[nSoundSprite].x;
                dy = y-sprite[nSoundSprite].y;
            }

            dx >>= 8;
            dy >>= 8;

            short nSoundAng;
            if ((dx|dy) == 0)
                nSoundAng = 0;
            else
                nSoundAng = AngleDelta(GetMyAngle(dx, dy), ang, 1024);

            int nDist = GetDistFromDXDY(dx, dy);
            if (nDist >= 255)
            {
                FX_StopSound(pASound->hFX);
                if (pASound->f_a&0x4000)
                    nAmbientChannel = -1;
                return;
            }

            int nVolume = kMaxFXVolume - nDist;
            if (nVolume < 0)
                nVolume = 0;
            if (nVolume > kMaxFXVolume)
                nVolume = kMaxFXVolume;

            int nPitch = pASound->f_16;
            short nSoundSect;
            if (nSoundSprite >= 0)
            {
                if (nSoundSprite == nLocalSpr)
                    nSoundSect = nPlayerViewSect[nLocalPlayer];
                else
                    nSoundSect = sprite[nSoundSprite].sectnum;
            }
            else
                nSoundSect = pASound->nSector;

            GetSpriteSoundPitch(nSoundSect, &nVolume, &nPitch);

            if (pASound->f_12 != nPitch)
                pASound->f_12 = nPitch;

            if (nVolume != pASound->f_4 || nSoundAng != pASound->nAngle)
            {
                int nLeft, nRight;
                int nPan = 63+(Sin(nSoundAng+1023)>>8);
                CalcASSPan(nPan, nVolume, &nLeft, &nRight);
                FX_SetPan(pASound->hFX, nVolume, nLeft, nRight);

                if (nPitch < 0)
                {
                    int const nFreq = BaseSampleRate(*pASound);

                    // handle replacement sounds with different, higher rates.
                    // Divide last: the remaster's PSX-rate wavs (10997 Hz)
                    // made nFreq/11025 collapse to zero.
                    int nFinalPitch = 7000 * nFreq / 11025;
                    FX_SetFrequency(pASound->hFX, nFinalPitch);
                }

                pASound->f_4 = nVolume;
                pASound->nAngle = nSoundAng;
            }
        }
    }
}

void UpdateCreepySounds()
{
    if (levelnum == 20 || nFreeze || PlayerList[nLocalPlayer].nSprite < 0)
        return;

    spritetype *pSprite = &sprite[PlayerList[nLocalPlayer].nSprite];
    nCreepyTimer--;

    if (nCreepyTimer <= 0)
    {
        if (nCreaturesLeft > 0 && !(SectFlag[nPlayerViewSect[nLocalPlayer]] & 0x2000))
        {
            int vsi = seq_GetFrameSound(SeqOffsets[kSeqCreepy], totalmoves % SeqSize[SeqOffsets[kSeqCreepy]]);

            if (vsi >= 0 && (vsi&0x1ff) < kMaxSounds)
            {
                int vdx = (totalmoves+32)&31;

                if (totalmoves & 1)
                    vdx = -vdx;

                int vax = (totalmoves+32)&63;

                if (totalmoves & 2)
                    vax = -vax;

                PlayFXAtXYZ(vsi, pSprite->x+vdx, pSprite->y+vax, pSprite->z, pSprite->sectnum);
            }
        }
        nCreepyTimer = kCreepyCount;
    }
}

int LocalSoundPlaying(void)
{
    if (!dig)
        return 0;

    return sActiveSound[nLocalChan].hFX > 0 && FX_SoundActive(sActiveSound[nLocalChan].hFX);
}

int GetLocalSound(void)
{
    if (LocalSoundPlaying() == -1)
        return -1;

    return sActiveSound[nLocalChan].nSound & 0x1ff;
}

void UpdateLocalSound(void)
{
    if (!dig)
        return;

    if (sActiveSound[nLocalChan].hFX > 0)
        FX_SetPan(sActiveSound[nLocalChan].hFX, kMaxFXVolume, kMaxFXVolume, kMaxFXVolume);
}

void StopLocalSound(void)
{
    if (!dig || g_nnbAhead)   // NNBuild: (as BendAmbientSound)
        return;

    if (nLocalChan == nAmbientChannel)
        nAmbientChannel = -1;

    if (LocalSoundPlaying())
        FX_StopSound(sActiveSound[nLocalChan].hFX);
}

void SetLocalChan(int nChannel)
{
    nLocalChan = nChannel;
}

void PlaySound(int nSound)
{
    if (!dig || g_nnbAhead)   // NNBuild: (as BendAmbientSound)
        return;

    if (nSound < 0 || nSound >= kMaxSounds || !SoundBuf[nSound])
    {
        LOG_F(ERROR, "PlaySound: Invalid sound nSound == %i", nSound);
        return;
    }

    int bLoop = SoundIsLoop(nSound);

    if (handle >= 0)
        FX_StopSound(handle);

    handle = FX_Play(SoundBuf[nSound], SoundLen[nSound], bLoop ? 0 : -1, 0, 0, kMaxFXVolume, kMaxFXVolume, kMaxFXVolume, 0, fix16_one, -1);

#if 0
    AIL_init_sample(handle);
    AIL_set_sample_file(handle, SoundBuf[nSound], -1);
    AIL_set_sample_volume(handle, kMaxFXVolume >>1);

    if (SoundIsLoop(nSound))
        AIL_set_sample_loop_count(handle, 0);

    AIL_start_sample(handle);
#endif
}

void SetMasterFXVolume(int nVolume)
{
    if (nVolume > 255)
        nVolume = 255;
    if (nVolume < 0)
        nVolume = 0;

    FX_SetVolume(nVolume);
}

// NNBuild: what the match run ahead (glue/nnbahead.h) calls a sound: the
// sound with its flags, and those of its sprite; or a local one, on its
// channel (ExSound_PlayAhead plays them).
static int SoundAheadKey(unsigned short nSound, short nSprite)
{
    return (int)nSound | (nSprite >= 0 ? (nSprite & 0x6000) << 4 : 0);
}

static int SoundAheadLocalKey(int nSound)
{
    return 0x100000 | ((nLocalChan & 0xf) << 16) | (nSound & 0xffff);
}

void PlayLocalSound(int nSound, int nRate)
{
    if (!SoundToggle)
        return;

    if (!dig)
        return;

    if (nSound < 0 || nSound >= kMaxSounds || !SoundBuf[nSound])
    {
        LOG_F(ERROR, "PlayLocalSound: Invalid sound nSound == %i, nRate == %i", nSound, nRate);
        return;
    }

    // NNBuild, the match run ahead (glue/nnbahead.h): the sound is given after
    // the run if it is of this player's doing (on its channel, at its own
    // rate); the match's later is then not played again.
    int const aheadKey = SoundAheadLocalKey(nSound);
    if (g_nnbAhead)
    {
        NNB_AheadHeard(aheadKey, -1, 0, 0, 0, -1);
        SetLocalChan(0);
        return;
    }
    if (g_exSimDepth && NNB_AheadPlayedBefore(aheadKey, -1, ExNet_PresentationTick()))
    {
        SetLocalChan(0);
        return;
    }

    auto const clip = PlayerVoice(nSound, -1, true).orDefault(SoundBuf[nSound], SoundLen[nSound]);
    if (clip.muted)
    {
        SetLocalChan(0);
        return;
    }
    if (nLocalChan == nAmbientChannel)
        nAmbientChannel = -1;

    int bLoop = SoundIsLoop(nSound);

    ActiveSound* pASound = &sActiveSound[nLocalChan];

    if (pASound->hFX > 0)
        FX_StopSound(pASound->hFX);

    pASound->baseRate = clip.rate;
    pASound->hFX = FX_Play(clip.data, clip.size, bLoop ? 0 : -1, 0, 0, kMaxFXVolume, kMaxFXVolume, kMaxFXVolume, 0, fix16_one, nLocalChan);

    if (nRate)
    {
        int const nFreq = BaseSampleRate(*pASound);

        // handle replacement sounds with different, higher rates.
        int nFinalRate = nRate * nFreq / 11025;   // divide last; see above
        FX_SetFrequency(pASound->hFX, nFreq + nFinalRate);
    }
#if 0
    AIL_init_sample(pASound->f_e);
    AIL_set_sample_file(pASound->f_e, SoundBuf[nSound], -1);
    AIL_set_sample_volume(pASound->f_e, kMaxFXVolume >>1);

    if (nRate)
        AIL_set_sample_playback_rate(pASound->f_e, AIL_sample_playback_rate(pASound->f_e)+nRate);

    if (SoundIsLoop(nSound))
        AIL_set_sample_loop_count(pASound->f_e, 0);

    AIL_start_sample(pASound->f_e);
#endif
    pASound->nSound = nSound;
    SetLocalChan(0);
}

void PlayTitleSound(void)
{
    PlayLocalSound(StaticSound[kSoundItemSpecial], 0);
}

void PlayLogoSound(void)
{
    PlayLocalSound(StaticSound[kSoundJonLaugh2], 7000);
}

void PlayGameOverSound(void)
{
    PlayLocalSound(StaticSound[kSoundJonLaugh2], 0);
}

int soundx, soundy, soundz;
short soundsect;

// A loop needs a live source until it stops. A projectile that only exists
// in the prediction cannot use a real sprite index yet. Keep the local
// player's snake heads by snake slot, including an empty set after impact.
struct CobraSounds
{
    struct { vec3_t pos; int16_t sect; } head[kMaxSnakes];
    uint64_t active;

    void capture()
    {
        active = 0;
        for (int i = headspritestat[202]; i >= 0; i = nextspritestat[i])
        {
            auto const &s = sprite[i];
            if ((unsigned)s.owner >= kMaxRuns || RunData[s.owner].nRef != kRunSnake)
                continue;
            int const n = RunData[s.owner].nVal >> 8;
            if ((unsigned)n >= kMaxSnakes || SnakeList[n].nSprites[0] != i || nSnakePlayer[n] != nLocalPlayer)
                continue;
            head[n] = { { s.x, s.y, s.z }, s.sectnum };
            active |= uint64_t(1) << n;
        }
    }
};
static_assert(kMaxSnakes <= 64, "cobra sound mask");
static CobraSounds s_aheadCobras;
static int32_t s_cobraTick = -1;
static uint64_t s_cobraActive;

void SoundPredictSnakes(int32_t tick)
{
    // Sample only. The comparison and replay ticks never touch the mixer.
    s_aheadCobras.capture();
    s_cobraTick = tick;
}

void SoundUpdateSnakes()
{
    bool const client = dig && SoundToggle && ExNet_AsyncPlayer();
    if (!client && !s_cobraActive)
        return;

    // Use the last completed run that supplies this picture. Fall back to
    // the match when projectile prediction is off, reset or overtaken.
    CobraSounds match;
    bool const predicted = client && (NNB_ZpShown() & NNB_ZPF_PROJECTILES)
        && g_nnbAheadState && g_nnbAheadState->runFrom >= 0
        && g_nnbAheadState->runTo == s_cobraTick && s_cobraTick >= ExNet_PresentationTick();
    if (client && !predicted)
        match.capture();
    auto const &sources = predicted ? s_aheadCobras : match;
    uint64_t const active = client ? sources.active : 0;
    if (!active && !s_cobraActive)
        return;
    // As in single-player, a voice that has faded out of earshot or was
    // replaced on a busy mixer does not restart halfway through its flight.
    uint64_t starting = active & ~s_cobraActive;
    s_cobraActive = active;
    static bool const log = Bgetenv("NNB_SOUNDLOG") && Batoi(Bgetenv("NNB_SOUNDLOG")) > 1;
    int const sound = StaticSound[kSoundCobraSprite];
    // -1 is an ordinary sound at a point. Reserve -2 and below for the
    // moving sources so a delayed sprite deletion cannot stop a later shot.
    for (auto &a : sActiveSound)
    {
        int const n = -2 - a.nSprite;
        if ((unsigned)n >= kMaxSnakes || a.nSound != sound || !FX_SoundValidAndActive(a.hFX))
            continue;
        uint64_t const bit = uint64_t(1) << n;
        if (!(active & bit))
        {
            if (log)
                LOG_F(INFO, "Cobra sound: stop %d", n);
            FX_StopSound(a.hFX);
            continue;
        }
        auto const &h = sources.head[n];
        a.x = h.pos.x;
        a.y = h.pos.y;
        a.z = h.pos.z;
        a.nSector = h.sect;
    }
    for (int n = 0; starting; ++n, starting >>= 1)
        if (starting & 1)
        {
            auto const &h = sources.head[n];
            soundx = h.pos.x;
            soundy = h.pos.y;
            soundz = h.pos.z;
            soundsect = h.sect;
            if (PlayFX2(sound, -2 - n) >= 0 && log)
                LOG_F(INFO, "Cobra sound: start %d (%s)", n, predicted ? "predicted" : "match");
        }
}

short PlayFX2(unsigned short nSound, short nSprite, int source)
{
    if (!SoundToggle)
        return -1;

    // NNBuild, the match run ahead (glue/nnbahead.h, net_ahead.cpp): a sound
    // of its ticks is given after the run if it is of this player's doing;
    // the match's own of a tick that had it is then not played again.
    {
        int const i = nSprite >= 0 ? (nSprite & 0xfff) : -1;
        if (g_nnbAhead)
        {
            // The one-shot queue falls back to a fixed point when the
            // predicted sprite is absent. Nothing could ever stop a loop.
            if ((nSound & 0x1ff) < kMaxSounds && SoundIsLoop(nSound & 0x1ff))
                return -1;
            if (i >= 0)
                NNB_AheadHeard(SoundAheadKey(nSound, nSprite), i, sprite[i].x, sprite[i].y, sprite[i].z, sprite[i].sectnum);
            else
                NNB_AheadHeard(SoundAheadKey(nSound, nSprite), -1, soundx, soundy, soundz, soundsect);
            return -1;
        }
        if (g_exSimDepth && NNB_AheadPlayedBefore(SoundAheadKey(nSound, nSprite), i, ExNet_PresentationTick()))
            return -1;
    }

    if (!dig)
        return -1;

    if ((nSound&0x1ff) >= kMaxSounds || !SoundBuf[(nSound&0x1ff)])
    {
        LOG_F(ERROR, "PlayFX2: Invalid sound nSound == %i, nSprite == %i", nSound, nSprite);
        return -1;
    }

    nLocalSectFlags = SectFlag[nPlayerViewSect[nLocalPlayer]];
    short v1c = 0;
    short vcx = 0;

    if (nSprite >= 0)
    {
        v1c = nSprite & 0x2000;
        vcx = nSprite & 0x4000;
        nSprite &= 0xfff;
        soundx = sprite[nSprite].x;
        soundy = sprite[nSprite].y;
        soundz = sprite[nSprite].z;
        soundsect = sprite[nSprite].sectnum;
    }

    int dx = (initx - soundx) >> 8;
    int dy = (inity - soundy) >> 8;

    short nSoundAng = 0;

    if (dx || dy) {
        nSoundAng = AngleDelta(GetMyAngle(dx, dy), inita, 1024);
    }

    int nDist = GetDistFromDXDY(dx, dy);
    if (nDist >= 255)
    {
        if (nSprite > -1)
            StopSpriteSound(nSprite);

        return -1;
    }

    int nVolume;

    if (!v1c)
    {
        nVolume = kMaxFXVolume - nDist;
        if (nVolume <= 0)
        {
            if (nSprite > -1)
                StopSpriteSound(nSprite);
            return -1;
        }
        if (nVolume > kMaxFXVolume)
            nVolume = kMaxFXVolume;
    }
    else
        nVolume = kMaxFXVolume;

    short vc = nSound & (~0x1ff);
    short v4 = nSound & 0x2000;
    short v8 = nSound & 0x1000;
    short v14 = nSound & 0x4000;
    short v10 = (nSound & 0xe00)>>9;
    int v2c = 0x7fffffff;
    ActiveSound* v38 = NULL;
    ActiveSound* v28 = NULL;
    ActiveSound* vdi = NULL;
    nSound &= 0x1ff;
    auto const clip = PlayerVoice(nSound, nSprite >= 0 ? nSprite : source, false).orDefault(SoundBuf[nSound], SoundLen[nSound]);
    if (clip.muted) return -1;

    short v20;

    if (v8 || v14)
        v20 = 1000;
    else if (nSprite != -1 && vcx)
        v20 = 2000;
    else
        v20 = 0;

    ActiveSound* pASound = sActiveSound;
    pASound++;

    for (int i = 1; i < kMaxActiveSounds; i++, pASound++)
    {
        if (pASound->hFX <= 0 || !FX_SoundActive(pASound->hFX))
            vdi = pASound;
        else if (v20 >= pASound->f_c)
        {
            if (v2c > pASound->nClock && pASound->f_c <= v20)
            {
                v28 = pASound;
                v2c = pASound->nClock;
            }
            if (!v8)
            {
                if (nSound == pASound->nSound)
                {
                    if (v4 == 0 && nSprite == pASound->nSprite)
                        return -1;

                    if (v20 >= pASound->f_c)
                        v38 = pASound;
                }
                else if (nSprite == pASound->nSprite)
                {
                    if (v4 || nSound != pASound->nSound)
                    {
                        vdi = pASound;
                        break;
                    }
                }
            }
        }
    }

    if (!vdi)
    {
        if (v38)
            vdi = v38;
        else if (v28)
            vdi = v28;
    }

    if (!vdi)
        return -1;
    if (FX_SoundValidAndActive(vdi->hFX))
    {
        FX_StopSound(vdi->hFX);
        if (vdi->nChannel == nAmbientChannel)
            nAmbientChannel = -1;
    }

    int nPitch;
    if (v10)
        nPitch = -(totalmoves&((1<<v10)-1))*16;
    else
        nPitch = 0;

    if (vdi)
    {
        vdi->f_16 = nPitch;
        vdi->f_8 = nVolume;

        if (nSprite < 0)
        {
            vdi->x = soundx;
            vdi->y = soundy;
            vdi->nSector = soundsect;
        }

        GetSpriteSoundPitch(soundsect, &nVolume, &nPitch);

        vdi->f_12 = nPitch;
        vdi->f_4 = nVolume;
        vdi->nAngle = nSoundAng;
        vdi->nSprite = nSprite;
        vdi->nSound = nSound;
        vdi->nClock = (int)totalclock;
        vdi->f_c = v20;
        vdi->f_a = vc;
        short nPan = 63+(Sin(nSoundAng+1023)>>8);
        int nLeft, nRight;

        int bLoop = SoundIsLoop(nSound);

        CalcASSPan(nPan, nVolume>>1, &nLeft, &nRight);

        vdi->baseRate = clip.rate;
        vdi->hFX = FX_Play(clip.data, clip.size, bLoop ? 0 : -1, 0, 0, max(nLeft, nRight), nLeft, nRight, 0, fix16_one, vdi-sActiveSound);

        if (nPitch)
        {
            int const nFreq = BaseSampleRate(*vdi);

            // handle replacement sounds with different, higher rates.
            int nFinalPitch = nPitch * nFreq / 11025;
            FX_SetFrequency(vdi->hFX, nFreq + nFinalPitch);
        }
#if 0
        AIL_init_sample(vdi->f_e);
        AIL_set_sample_file(vdi->f_e, SoundBuf[nSound], -1);
        AIL_set_sample_pan(vdi->f_e, nPan);
        AIL_set_sample_volume(vdi->f_e, nVolume>>1);

        if (SoundIsLoop(nSound))
            AIL_set_sample_loop_count(vdi->f_e, 0);

        if (nPitch)
            AIL_set_sample_playback_rate(vdi->f_e, AIL_sample_playback_rate(vdi->f_e)+nPitch);

        AIL_start_sample(vdi->f_e);
#endif
        if (v14)
            nAmbientChannel = v14;

        // Nuke: added nSprite >= 0 check
        if (nSprite != nLocalSpr && nSprite >= 0 && (sprite[nSprite].cstat & 257))
            nCreepyTimer = kCreepyCount;

        return v14;
    }
    return -1;
}

short PlayFXAtXYZ(unsigned short nSound, int x, int y, int z, int nSector, int source)
{
    soundx = x;
    soundy = y;
    soundz = z;
    soundsect = nSector & 0x3fff;
    short nSnd = PlayFX2(nSound, -1, source);

    if (nSnd > -1 && (nSector & 0x4000))
        sActiveSound[nSnd].f_c = 2000;

    return nSnd;
}

short D3PlayFX(unsigned short nSound, short nSprite)
{
    int const index = nSound & 0x1ff;
    if ((unsigned)index < (unsigned)nSoundCount && !g_nnbAhead)
        KexTactile_OnSound(szSoundName[index], nSprite);
    return PlayFX2(nSound, nSprite);
}

// NNBuild: the state is the present's again (glue/nnbresync.h,
// NNB_ResyncSettled): the lifts and sliding doors that grind are those that
// move in it (object.cpp, ObjectLoopsOfState; glue/nnbsimloops.h). Their loops
// are told apart by their sprites, sound 0: which sound a lift plays is the
// game's (StartElevSound).
struct ExLoopsGame
{
    template <typename F> void eachPlaying(F f)
    {
        for (int i = 1; i < kMaxActiveSounds; i++)
        {
            ActiveSound const &a = sActiveSound[i];
            if (FX_SoundValidAndActive(a.hFX) && a.nSprite >= 0 && a.nSound >= 0 && a.nSound < kMaxSounds && SoundIsLoop(a.nSound)
                && ObjectLoopSprite(a.nSprite))
                f(a.nSprite, 0, 0);
        }
    }
    void stop(int owner, int, int)
    {
        StopSpriteSound((short)owner);
        if (NNB_SimLoopsLog())
            fprintf(stderr, "sound loop stopped after a state: sprite %d\n", owner);
    }
    void start(nnb_simloop_t const &e)
    {
        int const owner = e.owner;
        ObjectLoopStart(owner);
        if (NNB_SimLoopsLog())
            fprintf(stderr, "sound loop started after a state: sprite %d\n", owner);
    }
    bool there(int owner) { return (unsigned)owner < kMaxSprites && sprite[owner].statnum < MAXSTATUS; }
};

void SoundSettleLoops(void)
{
    if (!SoundToggle || !dig || g_nnbAhead)
        return;
    nnb_simloops_t loops;
    ObjectLoopsOfState(&loops);
    ExLoopsGame game;
    NNB_SimLoopsSettle(&loops, game);
}

void StopSpriteSound(short nSprite)
{
    if (g_nnbAhead)   // NNBuild: (the match run ahead stops nothing that plays: its sprite is there again after the run)
        return;
    KexTactile_StopSprite(nSprite & 0x0fff);
    if (!dig)
        return;

    for (int i = 0; i < kMaxActiveSounds; i++)
    {
        if (FX_SoundValidAndActive(sActiveSound[i].hFX) && nSprite == sActiveSound[i].nSprite)
        {
            FX_StopSound(sActiveSound[i].hFX);
            return;
        }
    }
}

// NNBuild, state sync (nnbnet.cpp): a player takes the host's state in place
// and what it hears goes on: its sounds are not stopped as a loaded game's
// are. Only a sound whose sprite is not the same one after the load (the
// player's game had gone its own way: there the sprite is free now, or a
// thing of another kind) is stopped, or it would follow that other thing
// about, and a looping one would never end. What kind of thing a sprite is,
// its list says (statnum); its picture changes with every frame it is drawn
// in.
static short s_resyncSoundStat[kMaxActiveSounds];

void SoundResyncNote(void)
{
    for (int i = 0; i < kMaxActiveSounds; i++)
    {
        int const nSprite = sActiveSound[i].nSprite;
        s_resyncSoundStat[i] = (dig && (unsigned)nSprite < (unsigned)kMaxSprites && FX_SoundValidAndActive(sActiveSound[i].hFX))
                               ? sprite[nSprite].statnum : -1;
    }
}

void SoundResyncStopStray(void)
{
    for (int i = 0; i < kMaxActiveSounds; i++)
    {
        int const nSprite = sActiveSound[i].nSprite;
        if (s_resyncSoundStat[i] < 0 || (unsigned)nSprite >= (unsigned)kMaxSprites)
            continue;
        if (sprite[nSprite].statnum != s_resyncSoundStat[i] && FX_SoundValidAndActive(sActiveSound[i].hFX))
            FX_StopSound(sActiveSound[i].hFX);
        s_resyncSoundStat[i] = -1;
    }
}

// NNBuild: a sound of this player's doing that the match run ahead made
// (net_ahead.cpp; its key, SoundAheadKey or SoundAheadLocalKey): from sprite
// <i> while the match has it, else from where it was made.
bool ExSound_PlayAhead(int num, int i, int32_t x, int32_t y, int32_t z, int sect)
{
    if (num & 0x100000)
    {
        if (!SoundToggle)
            return false;
        SetLocalChan((num >> 16) & 0xf);
        PlayLocalSound(num & 0xffff, 0);
        return true;
    }
    unsigned short const nSound = (unsigned short)(num & 0xffff);
    if ((unsigned)i < (unsigned)kMaxSprites && sprite[i].statnum < MAXSTATUS)
        return D3PlayFX(nSound, (short)(i | ((num >> 4) & 0x6000))) >= 0;
    if ((unsigned)sect < (unsigned)numsectors)
        return PlayFXAtXYZ(nSound, x, y, z, sect) >= 0;
    return false;
}

void StopAllSounds(void)
{
    if (g_nnbAhead)   // NNBuild: (as StopSpriteSound)
        return;
    s_cobraActive = 0;
    s_cobraTick = -1;
    KexTactile_StopAll();
    if (!dig)
        return;

    for (int i = 0; i < kMaxActiveSounds; i++)
    {
        if (sActiveSound[i].hFX > 0)
            FX_StopSound(sActiveSound[i].hFX);
        // AIL_end_sample(sActiveSound[i].hFX);
    }

    nSoundsPlaying = 0;
    nAmbientChannel = -1;
}
