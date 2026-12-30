//-------------------------------------------------------------------------
/*
Copyright (C) 2016 EDuke32 developers and contributors

This file is part of EDuke32.

EDuke32 is free software; you can redistribute it and/or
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

#include "sounds.h"
#include "al_midi.h"
#include "compat.h"
#include "duke3d.h"
#include "nnbdukevoice.h"
#include "nnbfire.h"
#include "nnbahead.h"   // NNBuild: the match run ahead (zero ping)
#include "gameexec.h"
#include "multivoc.h"
#include "renderlayer.h"  // for win_gethwnd()
#include "vfs.h"

#include <algorithm>
#include <atomic>
#include <vector>

// ---- NNBuild: sounds as the game logic sees them, in a network game -------
//
// "Is this sound playing on this actor?" is a question about this computer's
// sound card. In a network game its answer differs between computers (a
// server without sound, sounds out of earshot, voices stolen), and Ion Fury's
// scripts ask it in the game logic all the time (ifactorsound, soundonce,
// stopsound): each computer then plays the game differently. So in a network
// game the game logic gets its answer from this record instead: a sound the
// game logic started plays, as far as the game logic knows, for the length of
// its file (looping ones until stopped), on every computer alike. It counts in
// lockclock, the game's own clock, and travels in a late joiner's snapshot.
// Sound output itself is unchanged.

namespace
{
struct SimSound
{
    int16_t sprite;   // -1: not tied to an actor
    int16_t sound;
    int32_t endClock; // INT32_MAX: until stopped
};
std::vector<SimSound> g_simSounds;
std::vector<int32_t> g_simSoundLength;   // per sound, in clocks; -1 not known yet
}

static bool S_SimSoundsOn(void)
{
    return NNB_SharedRules();
}

// Whether the code now running is the game logic (see VM_InGameLogic), and not
// the prediction of one's own moves.
static bool S_SimSoundContext(void)
{
    extern bool VM_InGameLogic(void);
    extern int g_nnbLocalDepth;   // reading packets: a chat line's sound is this computer's
    return S_SimSoundsOn() && !oldnet_predicting && !g_nnbLocalDepth && VM_InGameLogic();
}

// The length of a sound's file in clocks (120 a second), read from the file:
// the same on every computer with the same game data. Ogg Vorbis: the last
// page's granule position over the sample rate; WAV: data over byte rate;
// anything else: its size at 11025 bytes a second.
static int32_t S_SimSoundLength(int const num)
{
    if ((unsigned)num >= g_simSoundLength.size())
        g_simSoundLength.resize(num + 1, -1);
    if (g_simSoundLength[num] >= 0)
        return g_simSoundLength[num];

    int32_t clocks = 120;
    if (g_sounds[num] != &nullsound && g_sounds[num]->filename)
    {
        buildvfs_kfd fp = S_OpenAudio(g_sounds[num]->filename, g_loadFromGroupOnly, 0);
        if (fp != buildvfs_kfd_invalid)
        {
            int32_t const size = kfilelength(fp);
            uint8_t head[64] = {};
            kread(fp, head, sizeof(head));
            if (!memcmp(head, "OggS", 4))
            {
                uint32_t rate = 0;
                for (int i = 0; i + 16 <= (int)sizeof(head); i++)
                    if (head[i] == 1 && !memcmp(&head[i + 1], "vorbis", 6))
                    {
                        rate = head[i + 12] | (head[i + 13] << 8) | (head[i + 14] << 16) | ((uint32_t)head[i + 15] << 24);
                        break;
                    }
                int32_t const tailSize = min(size, 65536);
                std::vector<uint8_t> tail(tailSize);
                klseek(fp, size - tailSize, SEEK_SET);
                kread(fp, tail.data(), tailSize);
                uint64_t granule = 0;
                for (int i = tailSize - 14; i >= 0; i--)
                    if (!memcmp(&tail[i], "OggS", 4))
                    {
                        for (int b = 7; b >= 0; b--) granule = (granule << 8) | tail[i + 6 + b];
                        break;
                    }
                if (rate > 0 && granule > 0 && granule < (uint64_t)rate * 3600)
                    clocks = (int32_t)(granule * 120 / rate);
            }
            else if (!memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4))
            {
                uint32_t const byteRate = head[28] | (head[29] << 8) | (head[30] << 16) | ((uint32_t)head[31] << 24);
                if (byteRate > 0)
                    clocks = (int32_t)((int64_t)max(size - 44, 0) * 120 / byteRate);
            }
            else if (!memcmp(head, "Creative Voice File", 19))
            {
                // VOC (every sound of Duke Nukem 3D): the samples of its data
                // blocks at each block's own rate. Counted at 11025 bytes a
                // second, as before, an 8000 Hz sound ended early: a looping
                // "soundonce" (the troopers' jetpack) was started again before
                // the last one had finished, and stuttered.
                std::vector<uint8_t> voc(size);
                klseek(fp, 0, SEEK_SET);
                kread(fp, voc.data(), size);
                int32_t pos = size >= 22 ? (voc[20] | (voc[21] << 8)) : size;
                uint32_t rate = 11025;
                double seconds = 0;
                while (pos + 4 <= size && voc[pos] != 0)
                {
                    int const type = voc[pos];
                    int32_t const len = voc[pos + 1] | (voc[pos + 2] << 8) | (voc[pos + 3] << 16);
                    uint8_t const *b = &voc[pos + 4];
                    if (pos + 4 + len > size)
                        break;
                    if (type == 1 && len >= 2)             // sound data: time constant, codec, samples
                    {
                        rate = 1000000 / (256 - b[0]);
                        seconds += double(len - 2) / rate;
                    }
                    else if (type == 2)                    // more samples at the last rate
                        seconds += double(len) / rate;
                    else if (type == 3 && len >= 3)        // silence: length - 1, time constant
                        seconds += double((b[0] | (b[1] << 8)) + 1) / (1000000 / (256 - b[2]));
                    else if (type == 9 && len >= 12)       // sound data: rate, bits, channels, codec, samples
                    {
                        uint32_t const r = b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24);
                        int const bytes = max(1, b[4] / 8) * max(1, (int)b[5]);
                        if (r > 0)
                        {
                            rate = r;
                            seconds += double((len - 12) / bytes) / r;
                        }
                    }
                    pos += 4 + len;
                }
                clocks = seconds > 0 ? (int32_t)(seconds * 120) : (int32_t)((int64_t)size * 120 / 11025);
            }
            else
                clocks = (int32_t)((int64_t)size * 120 / 11025);
            kclose(fp);
        }
    }
    g_simSoundLength[num] = max<int32_t>(clocks, 1);
    return g_simSoundLength[num];
}

static void S_SimSoundPrune(void)
{
    size_t out = 0;
    for (auto const &e : g_simSounds)
        if (e.endClock > (int32_t)lockclock)
            g_simSounds[out++] = e;
    g_simSounds.resize(out);
}

static int s_simRecordOff;   // S_PlayViewerSound: recorded already
static void S_StopEnvSoundVoices(int soundNum, int spriteNum);

static void S_SimSoundStarted(int const num, int const spriteNum)
{
    if (s_simRecordOff)
        return;
    if (!S_SimSoundContext() || (unsigned)num > (unsigned)g_highestSoundIdx || g_sounds[num] == &nullsound)
        return;
    S_SimSoundPrune();
    if (g_simSounds.size() >= 4096)
        g_simSounds.erase(g_simSounds.begin());
    bool const loop = (g_sounds[num]->flags & SF_LOOP) != 0;
    int32_t const end = loop ? INT32_MAX : (int32_t)lockclock + S_SimSoundLength(num);
    g_simSounds.push_back({ (int16_t)((unsigned)spriteNum < MAXSPRITES ? spriteNum : -1), (int16_t)num, end });
}

void S_SimSoundReset(void)
{
    g_simSounds.clear();
}

void S_SimSoundWrite(FILE *fil)
{
    S_SimSoundPrune();
    int32_t const n = (int32_t)g_simSounds.size();
    dfwrite(&n, sizeof(n), 1, fil);
    if (n)
        dfwrite(g_simSounds.data(), sizeof(SimSound), n, fil);
}

// debug (NETDUKE_SYNCDUMP=3): a fingerprint of the record
uint32_t S_SimSoundHash(int *count)
{
    S_SimSoundPrune();
    uint32_t h = 2166136261u;
    for (auto const &e : g_simSounds)
        h = (h ^ (uint32_t)(e.sprite * 65537 + e.sound * 7 + e.endClock)) * 16777619u;
    *count = (int)g_simSounds.size();
    return h;
}

void S_SimSoundList(FILE *f)
{
    for (auto const &e : g_simSounds)
        fprintf(f, "%d:%d:%d,", e.sprite, e.sound, e.endClock == INT32_MAX ? -1 : e.endClock);
}

int S_SimSoundRead(int fil)
{
    int32_t n = 0;
    if (kdfread(&n, sizeof(n), 1, fil) != 1 || n < 0 || n > 4096)
        return 1;
    g_simSounds.resize(n);
    if (n && kdfread(g_simSounds.data(), sizeof(SimSound), n, fil) != n)
        return 1;
    return 0;
}


int32_t g_highestSoundIdx;
static bool g_dukeTalk;

static char* MusicPtr;

int32_t MusicIsWaveform;
int32_t MusicVoice = -1;

static bool MusicPaused;
static bool SoundPaused;

static uint32_t localQueueIndex;
static uint32_t freeSlotQueue[MAXVOICES];
#ifndef NDEBUG
static std::atomic<int> freeSlotPendingCnt;
#endif
static std::atomic<uint32_t> freeSlotReadIndex, freeSlotWriteIndex;

sound_t** g_sounds;
sound_t nullsound;
voiceinfo_t nullvoice = { -1, FX_Ok, UINT16_MAX, 0, -1, -1, 0, { 0, 0, 0 }, 0 };

static int S_CrossplayGameFromSoundPrefix(char const *name, char const **entryName)
{
    static char constexpr prefix[] = "nnb-crossplay://";

    if (!name || Bstrncmp(name, prefix, sizeof(prefix) - 1))
        return ART_CROSSPLAY_GAME_UNKNOWN;

    char const *game = name + sizeof(prefix) - 1;
    char const *slash = Bstrchr(game, '/');

    if (!slash || slash == game || !slash[1])
        return ART_CROSSPLAY_GAME_UNKNOWN;

    int32_t gameId = ART_CROSSPLAY_GAME_UNKNOWN;
    if (!Bstrncasecmp(game, "duke", slash - game))
        gameId = ART_CROSSPLAY_GAME_DUKE;
    else if (!Bstrncasecmp(game, "worldtour", slash - game))
        gameId = ART_CROSSPLAY_GAME_WORLDTOUR;
    else if (!Bstrncasecmp(game, "sw", slash - game) || !Bstrncasecmp(game, "shadowwarrior", slash - game))
        gameId = ART_CROSSPLAY_GAME_SW;
    else if (!Bstrncasecmp(game, "ionfury", slash - game) || !Bstrncasecmp(game, "fury", slash - game))
        gameId = ART_CROSSPLAY_GAME_IONFURY;

    if (gameId < 0)
        return ART_CROSSPLAY_GAME_UNKNOWN;

    if (entryName)
        *entryName = slash + 1;
    return gameId;
}

static void S_LogPlaybackFailure(char const * const prefix, char const * const filename)
{
    char const * const error = FX_ErrorString(FX_Error);

    // FX_VoiceAvailable() is checked immediately before playback, but OGG
    // voices initialize asynchronously and another sound can claim the last
    // slot before FX_Play*() allocates. Ion Fury can legitimately burst several
    // optional one-shot sounds at once, so do not spam hard ERROR lines for
    // that recoverable race.
    if (FX_ErrorCode == FX_MultiVocError && MV_ErrorCode == MV_NoVoices)
    {
        DVLOG_F(LOG_DEBUG, "%s %s: %s", prefix, filename, error);
        return;
    }

    LOG_F(ERROR, "%s %s: %s", prefix, filename, error);
}

void S_AllocIndexes(int sndidx)
{
    Bassert(sndidx < MAXSOUNDS);

    if (sndidx > g_highestSoundIdx || !g_highestSoundIdx)
    {
        int const lastSize = g_highestSoundIdx;
        g_highestSoundIdx = sndidx;

        g_sounds = (sound_t**)Xrealloc(g_sounds, (g_highestSoundIdx + 1) * sizeof(intptr_t));

        if (!lastSize)
            g_sounds[0] = &nullsound;

        for (int i = lastSize + 1; i <= g_highestSoundIdx; i++)
            g_sounds[i] = &nullsound;
    }
}

static inline void S_FillVoiceInfo(voiceinfo_t* snd, int const owner, int const voice, int const dist)
{
    snd->owner = owner;
    snd->handle = voice;
    snd->dist = dist;
    snd->detached = 0;
    snd->jetpackPlayer = -1;
    snd->ambientTag = 0;
    snd->started = timerGetTicks();
    //snd->last_sect = -1;
    //snd->last_pos = { 0, 0, 0 };
}

// Settings are parsed before the launcher has picked a game or decided
// whether this process will be a dedicated server. Only a client that
// reached S_InitAudio can open a device from a menu or console command.
static bool audioReady;
static bool musicReady;

void S_InitAudio(void)
{
    audioReady = true;
    if (ud.config.MusicToggle)
    {
        LOG_F(INFO, "Initializing music...");
        S_MusicStartup();
    }

    // Both waveform tracks and the built-in MIDI synth use the FX mixer.
    // Muting gunfire must leave that mixer running for the soundtrack.
    if (ud.config.SoundToggle || ud.config.MusicToggle)
    {
        LOG_F(INFO, "Initializing sound...");
        S_SoundStartup();
        FX_StopAllSounds();
    }
}

void S_ApplySoundToggle(void)
{
    if (!audioReady)
        return;
    if (ud.config.SoundToggle)
    {
        if (!FX_WarmedUp())
            S_SoundStartup();
    }
    else if (FX_WarmedUp())
        S_StopAllSounds();  // the mixer preserves its music voice
}

void S_ApplyMusicToggle(void)
{
    if (!audioReady)
        return;
    if (!ud.config.MusicToggle)
    {
        S_PauseMusic(1);
        return;
    }
    if (!musicReady)
        S_MusicStartup();
    if (!FX_WarmedUp())
        S_SoundStartup();
    S_RestartMusic();
    S_PauseMusic(0);
}

void S_SoundStartup(void)
{
#ifdef _WIN32
    void* initdata = (void*)win_gethwnd(); // used for DirectSound
#else
    void* initdata = NULL;
#endif

    int status = FX_Init(ud.config.NumVoices, ud.config.NumChannels, ud.config.MixRate, initdata);

    if (status != FX_Ok)
    {
        LOG_F(ERROR, "Failed initializing sound subsystem: %s", FX_ErrorString(status));
        return;
    }

    freeSlotReadIndex = freeSlotWriteIndex = localQueueIndex = 0;
#ifndef NDEBUG
    freeSlotPendingCnt = 0;
#endif
    nullsound.voices = &nullvoice;

    if (!g_sounds)
    {
        Bassert(g_highestSoundIdx == 0);
        g_sounds = (sound_t**)Xmalloc(sizeof(intptr_t));
        g_sounds[0] = &nullsound;
    }

    for (int i = 0; i <= g_highestSoundIdx; ++i)
    {
        if (g_sounds[i] == &nullsound)
            continue;

        g_sounds[i]->playing = 0;
        g_sounds[i]->voices = &nullvoice;
    }

    FX_SetVolume(ud.config.FXVolume);
    //S_MusicVolume(ud.config.MusicVolume);

#ifdef ASS_REVERSESTEREO
    FX_SetReverseStereo(ud.config.ReverseStereo);
#endif
    FX_SetCallBack(S_Callback);
}

void S_SoundShutdown(void)
{
    if (MusicVoice >= 0)
        S_MusicShutdown();

    int status = FX_Shutdown();
    if (status != FX_Ok)
    {
        Bsprintf(tempbuf, "Failed tearing down sound subsystem: %s", FX_ErrorString(status));
        LOG_F(ERROR, "%s", tempbuf);
        G_GameExit(tempbuf);
    }
}

void S_MusicStartup(void)
{
    int status;
    if ((status = MUSIC_Init(ud.config.MusicDevice)) == MUSIC_Ok)
    {
        if (ud.config.MusicDevice == ASS_AutoDetect)
            ud.config.MusicDevice = MIDI_GetDevice();
    }
    else if ((status = MUSIC_Init(ASS_AutoDetect)) == MUSIC_Ok)
    {
        ud.config.MusicDevice = MIDI_GetDevice();
    }
    else
    {
        LOG_F(ERROR, "Failed initializing music subsystem: %s", MUSIC_ErrorString(status));
        return;
    }

    musicReady = true;
    MUSIC_SetVolume(ud.config.MusicVolume);

    auto const fil = kopen4load("d3dtimbr.tmb", 0);

    if (fil != buildvfs_kfd_invalid)
    {
        int l = kfilelength(fil);
        auto tmb = (uint8_t*)Xmalloc(l);
        kread(fil, tmb, l);
        AL_RegisterTimbreBank(tmb);
        Xfree(tmb);
        kclose(fil);
    }
}

void S_MusicShutdown(void)
{
    if (!musicReady && MusicVoice < 0)
        return;
    S_StopMusic();
    if (!musicReady)
        return;

    musicReady = false;
    int status = MUSIC_Shutdown();
    if (status != MUSIC_Ok)
        LOG_F(ERROR, "Failed tearing down music subsystem: %s", MUSIC_ErrorString(status));
}

void S_PauseMusic(int32_t onf)
{
    if (MusicPaused == onf || (MusicIsWaveform && MusicVoice < 0))
        return;

    MusicPaused = onf;

    if (MusicIsWaveform)
    {
        FX_PauseVoice(MusicVoice, onf);
        return;
    }

    if (onf)
        MUSIC_Pause();
    else
        MUSIC_Continue();
}

void S_PauseSounds(bool paused)
{
    if (SoundPaused == paused)
        return;

    SoundPaused = paused;

    for (int i = 0; i <= g_highestSoundIdx; ++i)
    {
        if (g_sounds[i]->voices == &nullvoice)
            continue;

        for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
        {
            auto& voice = g_sounds[i]->voices[j];
            if (bitmap_test(&g_sounds[i]->playing, j) && voice.handle > FX_Ok)
                FX_PauseVoice(voice.handle, paused);
        }
    }
}

void S_MusicVolume(int32_t volume)
{
    if (MusicIsWaveform && MusicVoice >= 0)
        FX_SetPan(MusicVoice, volume, volume, volume);

    MUSIC_SetVolume(volume);
}

void S_RestartMusic(void)
{
    if (ud.recstat != 2 && ud.gm & MODE_GAME)
    {
        S_PlayLevelMusicOrNothing(g_musicIndex);
    }
    else if (G_GetLogoFlags() & LOGO_PLAYMUSIC)
    {
        S_PlaySpecialMusicOrNothing(MUS_INTRO);
    }
}

void S_MenuSound(void)
{
    static int32_t SoundNum=0;
    int const menusnds[] =
    {
        LASERTRIP_EXPLODE,
        DUKE_GRUNT,
        DUKE_LAND_HURT,
        CHAINGUN_FIRE,
        SQUISHED,
        KICK_HIT,
        PISTOL_RICOCHET,
        PISTOL_BODYHIT,
        PISTOL_FIRE,
        SHOTGUN_FIRE,
        BOS1_WALK,
        RPG_EXPLODE,
        PIPEBOMB_BOUNCE,
        PIPEBOMB_EXPLODE,
        NITEVISION_ONOFF,
        RPG_SHOOT,
        SELECT_WEAPON
    };

    int const soundNum = FURY ? -1 : menusnds[SoundNum++ % ARRAY_SIZE(menusnds)];
    int const eventSound = X_OnEventWithReturn(EVENT_OPENMENUSOUND, g_player[screenpeek].ps->i, screenpeek, soundNum);

    if (eventSound != -1)
        S_PlaySound(eventSound);
}

static int S_PlayMusic(const char* fn)
{
    if (!ud.config.MusicToggle)
        return 0;

    if (fn == NULL)
        return 1;

    buildvfs_kfd fp = S_OpenAudio(fn, 0, 1);
    if (EDUKE32_PREDICT_FALSE(fp == buildvfs_kfd_invalid))
    {
        LOG_F(ERROR, "Unable to play %s: file not found.",fn);
        return 2;
    }

    int32_t MusicLen = kfilelength(fp);

    if (EDUKE32_PREDICT_FALSE(MusicLen < 4))
    {
        LOG_F(ERROR, "Unable to play %s: no data.",fn);
        kclose(fp);
        return 3;
    }

    char* MyMusicPtr = (char*)Xaligned_alloc(16, MusicLen);
    int MyMusicSize = kread(fp, MyMusicPtr, MusicLen);

    if (EDUKE32_PREDICT_FALSE(MyMusicSize != MusicLen))
    {
        LOG_F(ERROR, "Unable to play %s: read %d of %d bytes expected.", fn, MyMusicSize, MusicLen);
        kclose(fp);
        ALIGNED_FREE_AND_NULL(MyMusicPtr);
        return 4;
    }

    kclose(fp);

    if (!Bmemcmp(MyMusicPtr, "MThd", 4))
    {
        int32_t retval = MUSIC_PlaySong(MyMusicPtr, MyMusicSize, MUSIC_LoopSong, fn);

        if (retval != MUSIC_Ok)
        {
            ALIGNED_FREE_AND_NULL(MyMusicPtr);
            return 5;
        }

        if (MusicIsWaveform && MusicVoice >= 0)
        {
            FX_StopSound(MusicVoice);
            MusicVoice = -1;
        }

        MusicIsWaveform = 0;
        ALIGNED_FREE_AND_NULL(MusicPtr);
        MusicPtr = MyMusicPtr;
        g_musicSize = MyMusicSize;
    }
    else
    {
        int MyMusicVoice = FX_Play(MyMusicPtr, MusicLen, 0, 0, 0, ud.config.MusicVolume, ud.config.MusicVolume, ud.config.MusicVolume,
            FX_MUSIC_PRIORITY, fix16_one, MUSIC_ID);

        if (MyMusicVoice <= FX_Ok)
        {
            ALIGNED_FREE_AND_NULL(MyMusicPtr);
            return 5;
        }

        if (MusicIsWaveform && MusicVoice >= 0)
            FX_StopSound(MusicVoice);

        MUSIC_StopSong();

        MusicVoice = MyMusicVoice;
        MusicIsWaveform = 1;
        ALIGNED_FREE_AND_NULL(MusicPtr);
        MusicPtr = MyMusicPtr;
        g_musicSize = MyMusicSize;
    }

    LOG_F(INFO, "Music: playing %s", fn);   // NNBuild: which music a level got, for the tests and for reports
    return 0;
}

static void S_SetMusicIndex(unsigned int m)
{
    g_musicIndex = m;
    ud.music_episode = m / MAXLEVELS;
    ud.music_level = m % MAXLEVELS;
}

bool S_TryPlayLevelMusic(unsigned int m)
{
#if 0
    ud.returnvar[0] = m / MAXLEVELS;
    ud.returnvar[1] = m % MAXLEVELS;

    int retval = VM_OnEvent(EVENT_PLAYLEVELMUSICSLOT, g_player[myconnectindex].ps->i, myconnectindex);

    if (retval < 0)
        return false;
#endif

    char const* musicfn = g_mapInfo[m].musicfn;

    if (musicfn != NULL)
    {
        if (!S_PlayMusic(musicfn))
        {
            S_SetMusicIndex(m);
            return false;
        }
    }

    return true;
}

void S_PlayLevelMusicOrNothing(unsigned int m)
{
    if (S_TryPlayLevelMusic(m))
    {
        S_StopMusic();
        S_SetMusicIndex(m);
    }
}

int S_TryPlaySpecialMusic(unsigned int m)
{
    char const* musicfn = g_mapInfo[m].musicfn;
    if (musicfn != NULL)
    {
        if (!S_PlayMusic(musicfn))
        {
            S_SetMusicIndex(m);
            return 0;
        }
    }

    return 1;
}

void S_PlaySpecialMusicOrNothing(unsigned int m)
{
    if (S_TryPlaySpecialMusic(m))
    {
        S_StopMusic();
        S_SetMusicIndex(m);
    }
}

void S_ContinueLevelMusic(void)
{
#if 0
    VM_OnEvent(EVENT_CONTINUELEVELMUSICSLOT, g_player[myconnectindex].ps->i, myconnectindex);
#endif
}

void S_StopMusic(void)
{
    MusicPaused = 0;

    if (MusicIsWaveform && MusicVoice >= 0)
    {
        FX_StopSound(MusicVoice);
        MusicVoice = -1;
        MusicIsWaveform = 0;
    }

    MUSIC_StopSong();

    ALIGNED_FREE_AND_NULL(MusicPtr);
    g_musicSize = 0;
}

void S_Cleanup(void)
{
    while (localQueueIndex != freeSlotReadIndex.load(std::memory_order_acquire))
    {
        uint32_t num = freeSlotQueue[++localQueueIndex & (MAXVOICES - 1)];

        // I don't think this can actually happen
        while (num == 0xdeadbeef)
        {
            num = freeSlotQueue[(localQueueIndex - 1) & (MAXVOICES - 1)];
            LOG_F(ERROR, "Unexpected magic beef!");
        }

        freeSlotQueue[localQueueIndex & (MAXVOICES - 1)] = 0xdeadbeef;
#ifndef NDEBUG
        int cnt = freeSlotPendingCnt.fetch_sub(1, std::memory_order_relaxed);
        Bassert(cnt >= 0);
#endif
        // negative index is RTS playback
        if ((int32_t)num < 0)
        {
            int const rtsindex = klabs((int32_t)num);

            Bassert((unsigned)rtsindex < sizeof(rts_lumplockbyte));
            if (rts_lumplockbyte[rtsindex] >= CACHE1D_LOCKED)
                --rts_lumplockbyte[rtsindex];
            continue;
        }

        // num + (MAXSOUNDS*MAXSOUNDINSTANCES) is a sound played globally
        // for which there was no open slot to keep track of the voice
        if (num >= (MAXSOUNDS * MAXSOUNDINSTANCES))
        {
            if (g_sounds[num - (MAXSOUNDS * MAXSOUNDINSTANCES)]->flags & SF_TALK)
                g_dukeTalk = false;

            continue;
        }

        int const voiceindex = num & (MAXSOUNDINSTANCES - 1);

        num = (num - voiceindex) / MAXSOUNDINSTANCES;

        auto& snd = g_sounds[num];
        auto& voice = snd->voices[voiceindex];  

        DVLOG_IF_F(LOG_DEBUG, !bitmap_test(&snd->playing, voiceindex), "Sound %d index %d is not playing", num, voiceindex);
        bitmap_clear(&snd->playing, voiceindex);

        if (snd->flags & SF_TALK && g_dukeTalk)
            g_dukeTalk = false;

        S_FillVoiceInfo(&voice, -1, 0, UINT16_MAX);
    }
}

// returns number of bytes read
int32_t S_LoadSound(uint32_t num)
{
    if ((unsigned)num > (unsigned)g_highestSoundIdx || EDUKE32_PREDICT_FALSE(g_sounds[num] == &nullsound))
        return 0;

    auto& snd = g_sounds[num];

    buildvfs_kfd fp = S_OpenAudio(snd->filename, g_loadFromGroupOnly, 0);
    char *crossplayData = NULL;
    int32_t crossplaySize = 0;

    if (EDUKE32_PREDICT_FALSE(fp == buildvfs_kfd_invalid))
    {
        char const *crossplayEntry = NULL;
        int32_t const crossplayGame = S_CrossplayGameFromSoundPrefix(snd->filename, &crossplayEntry);

        if (crossplayGame < 0 || !artCrossplayReadForeignGameDataEntry(crossplayGame, crossplayEntry, &crossplayData, &crossplaySize, NULL, 0))
        {
            DVLOG_F(LOG_DEBUG, "Unable to load sound #%d: file %s not found.", num, snd->filename);
            return 0;
        }
    }

    int32_t l = crossplayData ? crossplaySize : kfilelength(fp);
    g_sounds[num]->lock = CACHE1D_PERMANENT;
    snd->len = l;
    g_cache.allocateBlock((intptr_t*)&snd->ptr, l, (char*)&g_sounds[num]->lock);

    if (crossplayData)
    {
        Bmemcpy(snd->ptr, crossplayData, l);
        Xfree(crossplayData);
    }
    else
    {
        l = kread(fp, snd->ptr, l);
        kclose(fp);
    }

    return l;
}

void S_PrecacheSounds(void)
{
    // NNBuild: nothing plays on a computer without sound (a headless server):
    // Ion Fury's 1404 sounds took most of a server's memory. The game logic's
    // own record of sounds (S_SimSoundLength) reads the files itself.
    if (!g_sounds || g_noSound)
        return;

    int precachestart = timerGetTicks();

    LOG_F(INFO, "Precaching sounds...");

    int loadedSounds = 0;
    int missingSounds = 0;

    for (int i = 0, j = 0; i <= g_highestSoundIdx; ++i)
    {
        if (g_sounds[i] != &nullsound && g_sounds[i]->ptr == nullptr)
        {
            int32_t const loadedBytes = S_LoadSound(i);

            if (loadedBytes > 0)
                loadedSounds++;
            else
                missingSounds++;

            j += g_sounds[i]->len;
            if (j >= 4 * 1024 * 1024)
                gameHandleEvents(), j = 0;
        }
    }

    LOG_F(INFO, "Sound precache finished in %dms (%d loaded, %d missing)", timerGetTicks() - precachestart, loadedSounds, missingSounds);
}

static int32_t S_DefineAudioIfSupported(char** fn, const char* name)
{
    char * const normalizedName = Xstrdup(name);

    for (char *ch = normalizedName; *ch; ++ch)
        if (*ch == '\\')
            *ch = '/';

#if !defined HAVE_FLAC || !defined HAVE_VORBIS
    const char* extension = Bstrrchr(normalizedName, '.');
# if !defined HAVE_FLAC
    if (extension && !Bstrcasecmp(extension, ".flac"))
    {
        Xfree(normalizedName);
        return -2;
    }
# endif
# if !defined HAVE_VORBIS
    if (extension && !Bstrcasecmp(extension, ".ogg"))
    {
        Xfree(normalizedName);
        return -2;
    }
# endif
#endif
    realloc_copy(fn, normalizedName);
    Xfree(normalizedName);
    return 0;
}

int32_t S_DefineSound(int sndidx, const char* name, int minpitch, int maxpitch, int priority, int type, int distance, float volume)
{
    if (EDUKE32_PREDICT_FALSE((unsigned)sndidx >= MAXSOUNDS))
        return -1;

    S_AllocIndexes(sndidx);

    if (g_sounds[sndidx] == &nullsound)
        g_sounds[sndidx] = (sound_t*)Xcalloc(1, sizeof(sound_t));

    auto& snd = g_sounds[sndidx];

    if (snd->filename == NULL)
    {
        int const len = Bstrlen(name);
        snd->filename = (char*)Xcalloc(len + 1, sizeof(uint8_t));
        Bstrcpy(snd->filename, name);
    }

    if (S_DefineAudioIfSupported(&snd->filename, name))
        return -1;

    snd->minpitch = clamp(minpitch, INT16_MIN, INT16_MAX);
    snd->maxpitch = clamp(maxpitch, INT16_MIN, INT16_MAX);
    snd->priority = priority & 0xFF;
    snd->flags = type & ~SF_ONEINST_INTERNAL;
    snd->distOffset = clamp(distance, INT16_MIN, INT16_MAX);
    snd->volume = volume * fix16_one;
    snd->voices = &nullvoice;

#if 0 // [JM] Now only used in A_CallSound.
    if (snd->flags & SF_LOOP)
        snd->flags |= SF_ONEINST_INTERNAL;
#endif

    return 0;
}

// Returns:
//   0: all OK
//  -1: ID declaration was invalid:
int32_t S_DefineMusic(const char* ID, const char* name)
{
    int32_t sel = MUS_FIRST_SPECIAL;

    Bassert(ID != NULL);

    if (!Bstrcmp(ID, "intro"))
    {
        // nothing
    }
    else if (!Bstrcmp(ID, "briefing"))
    {
        sel++;
    }
    else if (!Bstrcmp(ID, "loading"))
    {
        sel += 2;
    }
    else if (!Bstrcmp(ID, "usermap"))
    {
        sel += 3;
    }
    else
    {
        sel = G_GetMusicIdx(ID);
        if (sel < 0)
            return -1;
    }

    return S_DefineAudioIfSupported(&g_mapInfo[sel].musicfn, name);
}

static inline int S_GetPitch(int num)
{
    // Pitch variation is local presentation; it must not draw from the
    // synchronized game RNG streams. Sound playback differs per machine
    // (ambience range is measured from the local viewer, voice availability
    // varies), so consuming wrand() here desyncs multiplayer.
    static int32_t pitchSeed = 1;
    auto const& snd = g_sounds[num];
    int const   range = klabs(snd->maxpitch - snd->minpitch);

    return (range == 0) ? snd->minpitch : min(snd->minpitch, snd->maxpitch) + seed_krand(&pitchSeed) % range;
}

static void S_AllocVoiceInfo(sound_t* snd)
{
    if (snd->voices == &nullvoice)
    {
        snd->voices = (voiceinfo_t*)Xcalloc(MAXSOUNDINSTANCES, sizeof(voiceinfo_t));
        for (int i = 0; i < MAXSOUNDINSTANCES; ++i)
            snd->voices[i] = nullvoice;
    }
}

static int S_GetSlot(int soundNum, bool replace = true)
{
    auto& snd = g_sounds[soundNum];

    if (snd->voices == &nullvoice)
        S_AllocVoiceInfo(snd);

    int slot = 0, dist = 0, position = 0;
    int bestslot = MAXSOUNDINSTANCES;

    if (snd->playing == 0)
        goto done;

    do
    {
        if (!bitmap_test(&snd->playing, slot))
            goto done;
    } while (++slot < MAXSOUNDINSTANCES);

    S_Cleanup();

    slot = 0;

    if (snd->playing != 0xff)
    {
        do
        {
            if (!bitmap_test(&snd->playing, slot))
                goto done;
        } while (++slot < MAXSOUNDINSTANCES);
        slot = 0;
    }

    if (!replace)
        return MAXSOUNDINSTANCES;

    do
    {
        auto& voice = snd->voices[slot];
        int   fxpos = 0;

        if (FX_SoundValidAndActive(voice.handle))
        {
            if (voice.dist == dist)
                FX_GetPosition(voice.handle, &fxpos);

            if (voice.dist > dist || (voice.dist == dist && fxpos > position))
            {
                dist = voice.dist;
                position = fxpos;
                bestslot = slot;
            }
        }
    } while (++slot < MAXSOUNDINSTANCES);

    if (bestslot == MAXSOUNDINSTANCES)
        return MAXSOUNDINSTANCES;

    slot = bestslot;
    FX_StopSound(snd->voices[slot].handle, false);

done:
    bitmap_set(&snd->playing, slot);
    return slot;
}

static FORCE_INLINE int S_GetAngle(int ang, const vec3_t& cam, const vec3_t& pos)
{
    return (2048 + ang - getangle(cam.x - pos.x, cam.y - pos.y)) & 2047;
}

static int S_CalcDistAndAng(int spriteNum, int soundNum, int camSect, int camAng,
    const vec3_t& camPos, const vec3_t& soundPos, int soundSect, int* distPtr, int* angPtr)
{
    int sndang = 0, sndist = 0, explosion = 0;

    int valid_sprite = ((unsigned)spriteNum < MAXSPRITES);
    int picnum = valid_sprite ? sprite[spriteNum].picnum : -1;
    int from_self = valid_sprite ? (picnum == APLAYER && sprite[spriteNum].yvel == screenpeek) : 0;

    if(!from_self)
    {
        sndang = S_GetAngle(camAng, camPos, soundPos);
        sndist = FindDistance3D(camPos.x - soundPos.x, camPos.y - soundPos.y, (camPos.z - soundPos.z));

        if (valid_sprite && (g_sounds[soundNum]->flags & (SF_GLOBAL | SF_DTAG)) != SF_GLOBAL && S_IsAmbientSFX(spriteNum) && (sector[soundSect].lotag & 0xff) < 9)  // ST_9_SLIDING_ST_DOOR
            sndist = divscale14(sndist, sprite[spriteNum].hitag + 1);
    }

    sndist += g_sounds[soundNum]->distOffset;
    if (sndist < 0)
        sndist = 0;

    if (!FURY && ((unsigned)camSect >= (unsigned)numsectors || (unsigned)soundSect >= (unsigned)numsectors
        || (sndist
            && (!valid_sprite || PN(spriteNum) != MUSICANDSFX)
            && (!sectorsareconnected(camSect, soundSect)
                || !cansee(camPos.x, camPos.y, camPos.z - (24 << 8), camSect, soundPos.x, soundPos.y, soundPos.z - (24 << 8), soundSect)))))
        sndist += sndist >> 5;

    if ((g_sounds[soundNum]->flags & (SF_GLOBAL | SF_DTAG)) == (SF_GLOBAL | SF_DTAG))
    {
boost:
        int const sdist = g_sounds[soundNum]->distOffset > 0 ? g_sounds[soundNum]->distOffset : 6144;

        explosion = true;

        if (sndist > sdist)
            sndist = sdist;
    }
#ifndef EDUKE32_STANDALONE
    else if (!FURY)
    {
        switch (soundGetMapping(soundNum))
        {
            case PIPEBOMB_EXPLODE__:
            case LASERTRIP_EXPLODE__:
            case RPG_EXPLODE__:
                goto boost;
        }
    }
#endif

    if ((g_sounds[soundNum]->flags & (SF_GLOBAL | SF_DTAG)) == SF_GLOBAL || sndist < ((255 - LOUDESTVOLUME) << 6))
        sndist = ((255 - LOUDESTVOLUME) << 6);

    *distPtr = sndist;
    *angPtr = sndang;

    return explosion;
}

int32_t S_PlaySoundXYZ(int32_t num,int32_t i,int32_t x,int32_t y,int32_t z)
{
    vec3_t pos;
    pos.x = x;
    pos.y = y;
    pos.z = z;

    return S_PlaySound3D(num, i, pos);
}

enum class SoundPlayMode { Normal, Preview, AmbientLoop, AmbientOneShot };

static int S_PlaySoundImpl(int num, int source, int requestedSound, SoundPlayMode mode);

static bool S_MultiplayerDukeDeath(int sound, int source)
{
    if (sound != NNB_DUKE_DEAD || numplayers < 2 || FURY || NAM_WW2GI || NAPALM ||
        (unsigned)source >= MAXSPRITES || sprite[source].picnum != APLAYER || !S_SoundIsValid(sound))
        return false;
    int const slot = sprite[source].yvel;
    auto const &s = *g_sounds[sound];
    return (unsigned)slot < MAXPLAYERS && g_player[slot].ps && g_player[slot].ps->i == source &&
           NNB_DukeVoiceCue(sound, s.flags, s.filename, false) == NNB_SkinCue::Death;
}

static int S_PlaySound3DImpl(int num, int spriteNum, const vec3_t& pos, SoundPlayMode mode)
{
    bool const preview = mode == SoundPlayMode::Preview;
    bool const ambience = mode == SoundPlayMode::AmbientLoop;

    // The game logic's record first: a player's own computer skips the sound
    // below (its prediction played it already) and once skipped the record as
    // well, so "is this sound playing?" answered differently there than on the
    // other computers, and the game went differently (a lost sync).
    if (mode == SoundPlayMode::Normal)
        S_SimSoundStarted(num, spriteNum);

    // The match run ahead (glue/nnbahead.h): the sound is played after the run
    // if it is of this player's doing; in the match, such a sound played
    // already is not played again.
    if (g_nnbAhead)
    {
        // A speculative hit cannot confirm that another player died.
        if (mode == SoundPlayMode::Normal && !S_MultiplayerDukeDeath(num, spriteNum))
            NNB_AheadHeard(num, spriteNum, pos.x, pos.y, pos.z, (unsigned)spriteNum < MAXSPRITES ? sprite[spriteNum].sectnum : -1);
        return -1;
    }
    {
        extern int g_nnbSimDepth;
        if (mode == SoundPlayMode::Normal && g_nnbSimDepth && !oldnet_predicting && NNB_AheadPlayedBefore(num, spriteNum, movefifoplc - 1))
            return -1;
    }

    // This player's own sound in its prediction: the match run ahead hears the
    // same shot in its run and gives it too (glue/nnbahead.h). The zero ping
    // ledger is the one record of both: what the run gave in this tick is not
    // played again here, and what is played (or was, by the preview of the
    // first shot) is noted there for the run.
    bool const zpOwn = mode == SoundPlayMode::Normal && oldnet_predicting == PREDICTSTATE_PROCESS
                       && g_player[myconnectindex].ps && spriteNum == g_player[myconnectindex].ps->i;
    int32_t const zpKey = NNB_ZP_SOUND | (num & 0xffffff);
    if (zpOwn && NNB_ZpShownAt(g_dukePredict.cursor, zpKey,
                               NNB_FireSoundOrigin(NNB_FireFeedback().at(g_dukePredict.cursor), num, g_dukePredict.cursor)))
    {
        if (Net_CanPresentEffect(NetEffect::Sound, spriteNum, num))
            Net_EffectPresented(NetEffect::Sound, spriteNum, num);
        return -1;
    }

    bool const play = preview || ambience || Net_InPredictableState(spriteNum);
    int sndNum = !preview && play ? X_OnEventWithReturn(EVENT_SOUND, spriteNum, screenpeek, num) : num;
    if (mode == SoundPlayMode::Normal && oldnet_predicting != PREDICTSTATE_CORRECT && !Net_ResyncQuiet())
    {
        auto const local = g_player[myconnectindex].ps;
        int const tick = oldnet_predicting ? g_dukePredict.cursor : movefifoplc - 1;
        auto &feedback = NNB_FireFeedback().at(tick);
        if (local && spriteNum == local->i && feedback.sound >= 0)
        {
            int const weapon = local->curr_weapon;
            // Ion Fury's scripts can choose a fresh variant of a gun's
            // sound just before it fires.
            int const sample = FURY && (unsigned)weapon < MAX_WEAPONS
                               && num == PWEAPON(myconnectindex, weapon, FireSound) ? feedback.sound : num;
            // Let the game run its sound event at the normal point and play
            // any replacement sample chosen by the script.
            if (NNB_FireConfirmSound(feedback, weapon, sample, tick, timerGetTicks(), oldnet_predicting) && sndNum == num)
            {
                if (Net_CanPresentEffect(NetEffect::Sound, spriteNum, num))
                {
                    Net_EffectPresented(NetEffect::Sound, spriteNum, num);
                    if (zpOwn)
                        NNB_ZpNote(g_dukePredict.cursor, zpKey, feedback.shot);
                }
                return -1;
            }
        }
    }

    // A firing tick can first appear in a correction, which never starts
    // voices. The ordinary predictable-state guard assumes the predictor
    // already played it. For the local weapon, allow the actual match to
    // supply a missed sample after the preview checks above. The per-tick
    // presentation check below still excludes an already played sound.
    auto const owner = !play && numplayers > 1 && !oldnet_predicting && oldnet_predictcontext == myconnectindex
        ? g_player[myconnectindex].ps : nullptr;
    bool const missedFire = owner && spriteNum == owner->i && (unsigned)owner->curr_weapon < MAX_WEAPONS &&
                            num > 0 && num == PWEAPON(myconnectindex, owner->curr_weapon, FireSound);
    if ((!play && !missedFire) || (sndNum == -1 && num != -1) || !ud.config.SoundToggle || (unsigned)spriteNum >= MAXSPRITES)
        return -1;

    if (EDUKE32_PREDICT_FALSE(!S_SoundIsValid(sndNum)))
    {
        // Fury's swing-door script passes a zero hitag for an optional
        // closing sound. Keep EVENT_SOUND remapping and defined slot 0.
        if (FURY && sndNum == 0 && num == 0 && !S_SoundIsDefined(0))
            return -1;
        LOG_F(WARNING, "Invalid sound #%d", sndNum);
        return -1;
    }

    // Duke's multiplayer CON also picks DUKE_DEAD at random for a wound
    // below half health. Substitute pain only for playback, before custom
    // skin voices are chosen. CON and the sound ledger still see the request.
    if (!ambience && S_MultiplayerDukeDeath(sndNum, spriteNum))
    {
        if (preview || (oldnet_predicting && sprite[spriteNum].extra <= 0)) return -1;
        if (sprite[spriteNum].extra > 0)
        {
            sndNum = S_SoundIsValid(DUKE_LONGTERM_PAIN) ? DUKE_LONGTERM_PAIN : DUKE_GRUNT;
            if (!S_SoundIsValid(sndNum)) return -1;
        }
    }

    // Keep the original sound ID for script queries and prediction. A
    // custom recording takes precedence over a previously selected enemy.
    auto const &original = *g_sounds[sndNum];
    auto const custom = ambience || (original.flags & (SF_DTAG | SF_GLOBAL)) == SF_DTAG ? nnb_skinvoice_t{} :
        NNB_DukeVoice(sndNum, original.flags, original.filename, FURY, spriteNum);
    if (custom.muted) return -1;
    if (!custom.data && (original.flags & SF_TALK) && sprite[spriteNum].picnum == APLAYER
        && (unsigned)sprite[spriteNum].yvel < MAXPLAYERS)
    {
        int32_t const skin = P_ValidateSkin(g_player[sprite[spriteNum].yvel].pskin);
        if (skin)
        {
            int32_t const skinSndNum = P_SkinRemapVoice(skin, sndNum, sprite[spriteNum].extra <= 0);
            if (S_SoundIsValid(skinSndNum))
                sndNum = skinSndNum;
        }
    }

    auto& snd = g_sounds[sndNum];
    auto const pPlayer = g_player[myconnectindex].ps;

    if (((snd->flags & SF_ADULT) && ud.lockout)
        || (ud.gm & MODE_MENU)
        || (pPlayer->timebeforeexit > 0 && pPlayer->timebeforeexit <= GAMETICSPERSEC * 3))
        return -1;

    // Duke-Tag sound
    if (!ambience && (snd->flags & (SF_DTAG | SF_GLOBAL)) == SF_DTAG)
        return S_PlaySoundImpl(sndNum, spriteNum, num, mode);

    // Voice skins and EVENT_SOUND can choose another sample when a tick
    // runs again. The requested sound still identifies the same effect.
    if (mode == SoundPlayMode::Normal && !Net_CanPresentEffect(NetEffect::Sound, spriteNum, num))
        return -1;

    // Duke talk
    if (snd->flags & SF_TALK)
    {
        if ((ud.multimode > 1) && sprite[spriteNum].picnum == APLAYER && sprite[spriteNum].yvel != screenpeek) // other player sound
        {
            if ((ud.config.VoiceToggle & 4) != 4)
                return -1;
        }
        else if ((ud.config.VoiceToggle & 1) != 1)
            return -1;

        // don't play if any Duke talk sounds are already playing
        for (int j = 0; j <= g_highestSoundIdx; ++j)
        {
            if ((g_sounds[j]->flags & SF_TALK) && g_sounds[j]->playing)
            {
                for (int voice = 0; voice < MAXSOUNDINSTANCES; voice++)
                {
                    // [JM] Only cancel if it's coming from the current player or a non-player object.
                    if ((g_sounds[j]->voices[voice].owner == spriteNum) || sprite[spriteNum].picnum != APLAYER)
                        return -1;
                }
            }
        }
    }

    int32_t    sndist, sndang;
    int const  explosionp = S_CalcDistAndAng(spriteNum, sndNum, CAMERA(sect), fix16_to_int(CAMERA(q16ang)), CAMERA(pos), pos, sprite[spriteNum].sectnum, &sndist, &sndang);
    int        pitch = S_GetPitch(sndNum);
    auto const pOther = g_player[screenpeek].ps;

    if (pOther->sound_pitch)
        pitch += pOther->sound_pitch;

    if (explosionp)
    {
        if (pOther->cursectnum > -1 && sector[pOther->cursectnum].lotag == ST_2_UNDERWATER)
            pitch -= 1024;
    }
    else
    {
#if 0
        if (sndist > 32767 && PN(spriteNum) != MUSICANDSFX && (snd->mode & (SF_LOOP | SF_MSFX)) == 0)
            return -1;
#endif

        if (pOther->cursectnum > -1 && sector[pOther->cursectnum].lotag == ST_2_UNDERWATER
            && (snd->flags & SF_TALK) == 0)
            pitch = -768;
    }

    if (!ambience && snd->playing && PN(spriteNum) != MUSICANDSFX)
        S_StopEnvSoundVoices(sndNum, spriteNum);

    bool const loop = ambience || (snd->flags & SF_LOOP);

    if (loop && (snd->flags & SF_ONEINST_INTERNAL) && snd->playing)
        return -1;

    // Reserve a slot only after checking mixer capacity. Ambient loops keep
    // their voice when another emitter reaches the same priority or sample.
    if (!FX_VoiceAvailable(snd->priority - ambience))
        return -1;

    int const sndSlot = S_GetSlot(sndNum, !ambience);

    if (sndSlot == MAXSOUNDINSTANCES)
    {
error:
#ifdef CACHING_DOESNT_SUCK
        g_soundlocks[sndNum]--;
#endif
        return -1;
    }

    S_FillVoiceInfo(&snd->voices[sndSlot], spriteNum, -1, sndist >> 6);

    if (snd->flags & SF_TALK)
        g_dukeTalk = true;

    {
        // Testing aid: NNB_SOUNDLOG=1 names every sound that starts (with no
        // sound device too), who started it and in which tick: the
        // prediction, the match, or what the match run ahead heard (given
        // after it, glue/nnbahead.h). A sound heard twice shows as two lines.
        static bool const soundLog = getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG"));
        if (soundLog)
            fprintf(stderr, "sound started: %d (asked %d) sprite %d by %s tick %d at %u ms\n", sndNum, num, spriteNum,
                    preview ? "early" : oldnet_predicting ? "prediction" : "match",
                    oldnet_predicting ? (int)g_dukePredict.cursor : (int)movefifoplc - 1, (unsigned)timerGetTicks());
    }

    auto const clip = custom.orDefault(snd->ptr, snd->len);
    int const voice = FX_Play3D(clip.data, clip.size, loop ? FX_LOOP : FX_ONESHOT, pitch, sndang >> 4, sndist >> 6,
        snd->priority, snd->volume, (sndNum * MAXSOUNDINSTANCES) + sndSlot);

    if (voice <= FX_Ok)
    {
        S_LogPlaybackFailure("Unable to play", snd->filename);
        bitmap_clear(&snd->playing, sndSlot);
        goto error;
    }

    snd->voices[sndSlot].handle = voice;
    // Count successful mixer starts, including the early weapon sample,
    // independently of the prediction log and its later confirmations.
    static bool const logVoices = getenv("NNB_FIRELOG") && atoi(getenv("NNB_FIRELOG")) > 0;
    if (logVoices && numplayers > 1 && g_player[myconnectindex].ps && spriteNum == g_player[myconnectindex].ps->i)
        fprintf(stderr, "Local voice started: sound %d mode %d at %u ms\n", sndNum, (int)mode, (unsigned)timerGetTicks());
    if (ambience)
        snd->voices[sndSlot].ambientTag = num;
    else if (numplayers > 1 && !FURY && (num == DUKE_JETPACK_ON || num == DUKE_JETPACK_IDLE)
             && sprite[spriteNum].picnum == APLAYER)
    {
        int const slot = sprite[spriteNum].yvel;
        if ((unsigned)slot < MAXPLAYERS && g_player[slot].ps && g_player[slot].ps->i == spriteNum)
            snd->voices[sndSlot].jetpackPlayer = slot;
    }
    if (mode == SoundPlayMode::Normal)
        Net_EffectPresented(NetEffect::Sound, spriteNum, num);
    if (zpOwn)
        NNB_ZpNote(g_dukePredict.cursor, zpKey);

    return voice;
}

int S_PlaySound3D(int num, int spriteNum, const vec3_t& pos)
{
    return S_PlaySound3DImpl(num, spriteNum, pos, SoundPlayMode::Normal);
}

int S_PreviewWeaponSound(int num, int spriteNum)
{
    if ((unsigned)spriteNum >= MAXSPRITES || !S_SoundIsValid(num))
        return -1;
    auto const flags = g_sounds[num]->flags;
    if ((flags & (SF_LOOP | SF_TALK)) || (flags & (SF_DTAG | SF_GLOBAL)) == SF_DTAG)
        return -1;
    return S_PlaySound3DImpl(num, spriteNum, sprite[spriteNum].xyz, SoundPlayMode::Preview);
}

// NNBuild crossplay: when a foreign runtime hosts Duke's actors, that
// runtime owns the audio device -- Duke must not call FX_Init()/FX_SetCallBack()
// underneath it.  Duke still decides which sound plays and when, which is the
// part that is actor behavior; the host just plays it.  See
// source/nnbuild/src/crossplay_dukeai.cpp.
static int (*g_nnbDukeAISoundHook)(int soundNum, int spriteNum);

// While the host owns playback, Duke's own g_sounds[] bookkeeping is never
// filled in, so A_CheckSoundPlaying() would answer "nothing is playing" forever.
// CON leans on that answer: `soundonce` is exactly "play unless already playing",
// and without it a looping-by-repetition sound like the broken hydrant's gurgle
// is started again on every single tic.  Let the host answer instead.
static int (*g_nnbDukeAISoundCheckHook)(int soundNum, int spriteNum);

extern "C" void NNB_DukeAI_SetSoundCheckHook(int (*hook)(int soundNum, int spriteNum))
{
    g_nnbDukeAISoundCheckHook = hook;
}

extern "C" void NNB_DukeAI_SetSoundHook(int (*hook)(int soundNum, int spriteNum))
{
    g_nnbDukeAISoundHook = hook;
}

static int S_PlaySoundImpl(int num, int source, int requestedSound, SoundPlayMode mode)
{
    if (g_nnbDukeAISoundHook != NULL)
        return g_nnbDukeAISoundHook(num, -1);

    if (mode == SoundPlayMode::Normal)
    {
        S_SimSoundStarted(num, -1);   // before the prediction's check, as in S_PlaySound3D
        if (g_nnbAhead)   // (as in S_PlaySound3DImpl)
        {
            NNB_AheadHeard(num, -1, 0, 0, 0, -1);
            return -1;
        }
        extern int g_nnbSimDepth;
        if (g_nnbSimDepth && !oldnet_predicting && NNB_AheadPlayedBefore(num, -1, movefifoplc - 1))
            return -1;
        if (!Net_InPredictableState(source))
            return -1;
    }

    // A screen sound belongs to the viewer. Keep the simulation record
    // above, but a dedicated host has no sprite to pass to EVENT_SOUND.
    // In particular, Fury can request a screen sound during map setup.
    if (g_netServerDedicated && screenpeek == connecthead)
        return -1;

    int sndnum = mode == SoundPlayMode::Preview ? num : X_OnEventWithReturn(EVENT_SOUND, g_player[screenpeek].ps->i, screenpeek, num);

    if ((sndnum == -1 && num != -1) || !ud.config.SoundToggle) // check that the user returned -1, but only if -1 wasn't playing already (in which case, warn)
        return -1;

    if (EDUKE32_PREDICT_FALSE(!S_SoundIsValid(sndnum)))
    {
        LOG_F(WARNING, "Invalid sound #%d", sndnum);
        return -1;
    }

    auto& snd = g_sounds[(num = sndnum)];

    if ((!(ud.config.VoiceToggle & 1) && (snd->flags & SF_TALK)) || ((snd->flags & SF_ADULT) && ud.lockout))
        return -1;

    if (mode == SoundPlayMode::Normal && !Net_CanPresentEffect(NetEffect::Sound, source, requestedSound))
        return -1;

    int const pitch = S_GetPitch(num);

    bool const ambience = mode == SoundPlayMode::AmbientOneShot;
    auto const custom = ambience || (ud.gm & MODE_MENU) ? nnb_skinvoice_t{} :
        NNB_DukeVoice(num, snd->flags, snd->filename, FURY, source);
    if (custom.muted) return -1;
    if (!FX_VoiceAvailable(snd->priority - ambience))
        return -1;

    sndnum = S_GetSlot(num, !ambience);

    if (sndnum == MAXSOUNDINSTANCES)
    {
error:
#ifdef CACHING_DOESNT_SUCK
        g_soundlocks[num]--;
#endif
        return -1;
    }

    if (snd->flags & SF_TALK)
        g_dukeTalk = true;

    auto const clip = custom.orDefault(snd->ptr, snd->len);
    int const voice = !ambience && (snd->flags & SF_LOOP) ? FX_Play(snd->ptr, snd->len, 0, -1, pitch, LOUDESTVOLUME, LOUDESTVOLUME,
        LOUDESTVOLUME, snd->len, snd->volume, (num * MAXSOUNDINSTANCES) + sndnum)
        : FX_Play3D(clip.data, clip.size, FX_ONESHOT, pitch, 0, 255 - LOUDESTVOLUME, snd->priority, snd->volume,
            (num * MAXSOUNDINSTANCES) + sndnum);

    if (voice <= FX_Ok)
    {
        S_LogPlaybackFailure("Error attempting to play", snd->filename);
        bitmap_clear(&snd->playing, sndnum);
        goto error;
    }

    S_FillVoiceInfo(&snd->voices[sndnum], -1, voice, 0);
    snd->voices[sndnum].ambientTag = ambience ? -1 : 0;
    static bool const soundLog = getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG"));
    if (soundLog)
        fprintf(stderr, "screen sound started: %d (asked %d) %s tick %d at %u ms\n", num, requestedSound,
                snd->filename, (int)movefifoplc - 1, (unsigned)timerGetTicks());
    if (mode == SoundPlayMode::Normal)
        Net_EffectPresented(NetEffect::Sound, source, requestedSound);

    return voice;
}

int S_PlaySound(int num)
{
    return S_PlaySoundImpl(num, -1, num, SoundPlayMode::Normal);
}

// A sound of this player's doing that the match run ahead made (zero ping,
// net_ahead.cpp): from sprite <spriteNum> while the match has it, else from
// where it was made (a sprite the match has not made yet), or from nowhere
// (<sect> -1). Only this computer's: the game logic's record does not take it.
int S_PlayAheadSound(int num, int spriteNum, vec3_t const &pos, int sect)
{
    if (!S_SoundIsValid(num) || !ud.config.SoundToggle || (ud.gm & MODE_MENU))
        return -1;
    auto &snd = g_sounds[num];
    // A loop is the match's (it goes on with the match's sprite). Talk is
    // played by the game's own rules (one voice at a time, the voice
    // settings), from a sprite the match has: a dancer's "Shake it, baby".
    bool const live = (unsigned)spriteNum < MAXSPRITES && sprite[spriteNum].statnum != MAXSTATUS;
    if ((snd->flags & SF_LOOP) || ((snd->flags & SF_TALK) && !live) || ((snd->flags & SF_ADULT) && ud.lockout))
        return -1;
    if (live)
        return S_PlaySound3DImpl(num, spriteNum, pos, SoundPlayMode::Preview);
    if ((unsigned)sect >= (unsigned)numsectors)
        return S_PlaySoundImpl(num, -1, num, SoundPlayMode::Preview);
    int32_t sndist, sndang;
    S_CalcDistAndAng(-1, num, CAMERA(sect), fix16_to_int(CAMERA(q16ang)), CAMERA(pos), pos, sect, &sndist, &sndang);
    if (!FX_VoiceAvailable(snd->priority))
        return -1;
    int const slot = S_GetSlot(num, true);
    if (slot == MAXSOUNDINSTANCES)
        return -1;
    S_FillVoiceInfo(&snd->voices[slot], -1, -1, sndist >> 6);
    int const voice = FX_Play3D(snd->ptr, snd->len, FX_ONESHOT, S_GetPitch(num), sndang >> 4, sndist >> 6, snd->priority, snd->volume,
                                (num * MAXSOUNDINSTANCES) + slot);
    if (voice <= FX_Ok)
    {
        bitmap_clear(&snd->playing, slot);
        return -1;
    }
    snd->voices[slot].handle = voice;
    return voice;
}

// A sound of the game logic that not every computer plays: only the one whose
// view is the player it is for (snum == screenpeek), or each computer at its
// own viewer's place (an earthquake). The game logic's record of sounds
// (A_CheckSoundPlaying) takes it on every computer alike, at recordSprite (-1:
// no actor); the sound itself plays only where audible, at playSprite. Played
// and recorded on that one computer alone, it made the scripts' "is this sound
// playing?" answer differently there, and the game go differently.
int S_PlayViewerSound(bool const audible, int const soundNum, int const recordSprite, int const playSprite)
{
    S_SimSoundStarted(soundNum, recordSprite);
    if (!audible)
        return -1;
    ++s_simRecordOff;
    int const voice = A_PlaySound(soundNum, playSprite);
    --s_simRecordOff;
    return voice;
}

// Plays a sound without the game logic's record taking it (S_PlayViewerSound
// recorded it already, as another sound perhaps: one picked by rand()).
int S_PlayUnrecordedSound(int const soundNum, int const spriteNum)
{
    ++s_simRecordOff;
    int const voice = A_PlaySound(soundNum, spriteNum);
    --s_simRecordOff;
    return voice;
}

int A_PlaySound(int soundNum, int spriteNum)
{
    if (g_nnbDukeAISoundHook != NULL)
        return g_nnbDukeAISoundHook(soundNum, spriteNum);

    return (unsigned)spriteNum >= MAXSPRITES ? S_PlaySound(soundNum) :
        S_PlaySound3D(soundNum, spriteNum, sprite[spriteNum].xyz);
}

// The script's soundonce: a sound the actor starts only when it is not
// playing it. In a match the game logic asks its record (the same on every
// computer), which ends a sound by the match's clock; but what is heard goes
// by this computer's. The match runs ticks faster than they are heard when it
// catches up, or jumps to the host's state, and the record's sound ended while
// this computer still played it: another began on top of it, and again (Duke
// Nukem 3D's broken toilets, the water gurgling twice and more at once). The
// record has it started all the same; only a second one is not heard. (One
// that is about to end is not counted: the record ends it a few milliseconds
// before this computer's mixer says so, and the actor would then be silent
// for a whole round.)
int A_PlaySoundOnce(int soundNum, int spriteNum)
{
    if (S_SimSoundContext() && (unsigned)spriteNum < MAXSPRITES && (unsigned)soundNum <= (unsigned)g_highestSoundIdx
        && g_nnbDukeAISoundHook == NULL)
    {
        auto &snd = g_sounds[soundNum];
        uint32_t const lengthMs = (uint32_t)S_SimSoundLength(soundNum) * 1000 / 120;
        uint32_t const now = timerGetTicks();
        for (int j = 0; snd->playing && j < MAXSOUNDINSTANCES; ++j)
            if (bitmap_test(&snd->playing, j) && snd->voices[j].owner == spriteNum && !snd->voices[j].detached
                && now - snd->voices[j].started + 250 < lengthMs)
            {
                S_SimSoundStarted(soundNum, spriteNum);
                return -1;
            }
    }
    return A_PlaySound(soundNum, spriteNum);
}

void S_StopEnvSound(int soundNum, int spriteNum)
{
    if (S_SimSoundContext())   // before the prediction's check, as in S_PlaySound3D
    {
        size_t out = 0;
        for (auto const &e : g_simSounds)
            if (!(e.sound == soundNum && (spriteNum == -1 || e.sprite == spriteNum)))
                g_simSounds[out++] = e;
        g_simSounds.resize(out);
    }

    if (!Net_InPredictableState(spriteNum))
        return;

    S_StopEnvSoundVoices(soundNum, spriteNum);
}

static void S_StopEnvSoundVoices(int soundNum, int spriteNum);

// NNBuild, state sync (oldnet.cpp): a player takes the host's state in place
// and what it hears goes on: its sounds are not stopped as a loaded game's
// are. Only a sound whose sprite is not the same one after the load (the
// player's game had gone its own way: there the slot is free, or another
// sprite's) is stopped, or it would follow that other sprite about, and a
// looping one would never end.
struct ResyncVoice { int16_t sound, owner, picnum; };
static std::vector<ResyncVoice> s_resyncVoices;

void S_ResyncNoteVoices(void)
{
    s_resyncVoices.clear();
    for (int snd = 0; snd <= g_highestSoundIdx; snd++)
    {
        if (g_sounds[snd] == &nullsound || !g_sounds[snd]->playing)
            continue;
        for (int j = 0; j < MAXSOUNDINSTANCES; j++)
        {
            if (!bitmap_test(&g_sounds[snd]->playing, j))
                continue;
            auto const &voice = g_sounds[snd]->voices[j];
            int const owner = voice.owner;
            if ((unsigned)owner < MAXSPRITES && !voice.detached && !voice.ambientTag)
                s_resyncVoices.push_back({ (int16_t)snd, (int16_t)owner, sprite[owner].picnum });
        }
    }
}

void S_ResyncStopStrayVoices(void)
{
    for (auto const &v : s_resyncVoices)
        if (sprite[v.owner].statnum == MAXSTATUS || sprite[v.owner].picnum != v.picnum)
            S_StopEnvSoundVoices(v.sound, v.owner);
    s_resyncVoices.clear();
}

// NNBuild, state sync and the state stream: the game's state is the present's
// again after the host's was taken (NNB_ResyncSettled, glue/nnbresync.h). A
// looping sound is the game logic's to start and to stop, and its record says
// which play: a player whose computer jumped over the tick that stopped one
// heard it for the rest of the match (E1L2's turning shelf, its grind), and
// one that jumped over a start heard nothing. The record has no ambience (it
// goes by this computer's viewer), and the loops of this computer's own
// player are its prediction's. A loop the record keeps at a player is started
// by nobody here: the game logic records some at the player and plays them
// only for that player's own viewer.
void S_ResyncSettleLoops(void)
{
    if (!S_SimSoundsOn())
        return;
    int const own = g_player[myconnectindex].ps ? g_player[myconnectindex].ps->i : -1;
    auto const recorded = [](int const num, int const spriteNum) {
        for (auto const &e : g_simSounds)
            if (e.sound == num && e.sprite == spriteNum && e.endClock == INT32_MAX)
                return true;
        return false;
    };
    auto const playingOn = [](int const num, int const spriteNum) {
        if (g_sounds[num] == &nullsound || !g_sounds[num]->playing)
            return false;
        for (int j = 0; j < MAXSOUNDINSTANCES; j++)
            if (bitmap_test(&g_sounds[num]->playing, j) && g_sounds[num]->voices[j].owner == spriteNum)
                return true;
        return false;
    };

    for (int num = 0; num <= g_highestSoundIdx; num++)
    {
        if (g_sounds[num] == &nullsound || !g_sounds[num]->playing || !(g_sounds[num]->flags & SF_LOOP))
            continue;
        for (int j = 0; j < MAXSOUNDINSTANCES; j++)
        {
            if (!bitmap_test(&g_sounds[num]->playing, j))
                continue;
            auto const &voice = g_sounds[num]->voices[j];
            int const owner = voice.owner;
            if ((unsigned)owner >= MAXSPRITES || owner == own || voice.detached || voice.ambientTag || recorded(num, owner))
                continue;
            S_StopEnvSoundVoices(num, owner);
            static bool const loopLog = getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG"));
            if (loopLog)
                fprintf(stderr, "sound loop stopped after a state: %d sprite %d tick %d\n", num, owner, (int)movefifoplc);
        }
    }

    if (!ud.config.SoundToggle)
        return;
    auto const loops = g_simSounds;   // (playing one adds nothing to it, but it is walked in a copy all the same)
    for (auto const &e : loops)
    {
        int const spriteNum = e.sprite, num = e.sound;
        if (e.endClock != INT32_MAX || (unsigned)spriteNum >= MAXSPRITES || spriteNum == own || sprite[spriteNum].statnum == MAXSTATUS
            || sprite[spriteNum].picnum == APLAYER || !S_SoundIsValid(num) || g_sounds[num] == &nullsound
            || !(g_sounds[num]->flags & SF_LOOP) || playingOn(num, spriteNum))
            continue;
        bool isPlayer = false;
        for (int p = 0; p < MAXPLAYERS; p++)
            if (g_player[p].ps && g_player[p].ps->i == spriteNum)
                isPlayer = true;
        if (isPlayer)
            continue;
        S_PlayUnrecordedSound(num, spriteNum);
        static bool const loopLog = getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG"));
        if (loopLog)
            fprintf(stderr, "sound loop started after a state: %d sprite %d tick %d\n", num, spriteNum, (int)movefifoplc);
    }
}

// The sound's voices on this computer stop; the game logic's record is not
// touched (S_PlaySound3D restarting a sound that still plays here: whether it
// does is this computer's own, and stopping the record with it took out the
// entry just made, on some computers only).
static void S_StopEnvSoundVoices(int soundNum, int spriteNum)
{
    // Match the modern/Fury behavior: stopping an invalid, undefined, or
    // currently non-playing sound is a harmless no-op. Ion Fury scripts use
    // this defensively for optional state values, and warning here produces
    // false-positive log spam such as "Invalid sound #2000".
    if (EDUKE32_PREDICT_FALSE(!S_SoundIsValid(soundNum) || g_sounds[soundNum] == &nullsound || g_sounds[soundNum]->playing == 0))
        return;

    int j;

    do
    {
        if (g_sounds[soundNum]->playing == 0)
            return;

        for (j = 0; j < MAXSOUNDINSTANCES; ++j)
        {
            if (bitmap_test(&g_sounds[soundNum]->playing, j) == 0)
                continue;

            auto& voice = g_sounds[soundNum]->voices[j];

            if (!voice.ambientTag && ((spriteNum == -1 && voice.handle > FX_Ok) || (spriteNum != -1 && voice.owner == spriteNum)))
            {
                Bassert(spriteNum == -1 || voice.handle > FX_Ok);
                if (EDUKE32_PREDICT_FALSE(spriteNum >= 0 && voice.handle <= FX_Ok))
                    LOG_F(ERROR, "Invalid voice for sound #%d index #%d! (%d)", soundNum, j, voice.handle);
                else if (FX_SoundValidAndActive(voice.handle))
                    FX_StopSound(voice.handle);
                else S_Cleanup();
                break;
            }
        }
    } while (j < MAXSOUNDINSTANCES);
}

void S_StopAllSounds(void)
{
    FX_StopAllSounds();
    S_Cleanup();

    for (int i = 0; i <= g_highestSoundIdx; ++i)
    {
        if (g_sounds[i] == &nullsound)
            continue;

        g_sounds[i]->playing = 0;

        if (g_sounds[i]->voices != &nullvoice)
            for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
                g_sounds[i]->voices[j] = nullvoice;
    }
}

void S_ChangeSoundPitch(int soundNum, int spriteNum, int pitchoffset)
{
    if (!Net_InPredictableState(spriteNum))
        return;

    if ((g_sounds[soundNum] == &nullsound) | (g_sounds[soundNum]->playing == 0))
        return;

    for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
    {
        if (bitmap_test(&g_sounds[soundNum]->playing, j) == 0)
            continue;

        auto& voice = g_sounds[soundNum]->voices[j];

        if ((spriteNum == -1 && voice.handle > FX_Ok) || (spriteNum != -1 && voice.owner == spriteNum))
        {
            Bassert(spriteNum == -1 || voice.handle > FX_Ok);
            if (EDUKE32_PREDICT_FALSE(spriteNum >= 0 && voice.handle <= FX_Ok))
                LOG_F(ERROR, "Invalid voice for sound #%d index #%d! (%d)", soundNum, j, voice.handle);
            else
                FX_SetPitch(voice.handle, pitchoffset);
        }
    }
}

void S_ChangeAllSoundPitches(int pitchOffset)
{
    for (int i = 0; i <= g_highestSoundIdx; ++i)
    {
        auto& snd = g_sounds[i];

        for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
        {
            if (!bitmap_test(&snd->playing, j))
                continue;

            auto& voice = snd->voices[j];

            FX_SetPitch(voice.handle, pitchOffset);
        }
    }
}

// Map ambience is updated after the frame. The mixer retains its voices and
// cooldowns while the network replaces or replays world ticks.
static struct
{
    uint32_t loopFrame;
    uint32_t lastPlayMs, cooldownMs;
    int16_t randomTag;
} g_ambientEmitters[MAXSPRITES];
static uint32_t g_ambientFrame;
static int g_ambientReverb;

void S_ResetAmbience(void)
{
    Bmemset(g_ambientEmitters, 0, sizeof(g_ambientEmitters));
    g_ambientReverb = 0;
    FX_SetReverb(0);
}

static bool S_TraceAmbience(void)
{
    static bool const trace = getenv("NNB_EFFECTLOG") != nullptr;
    return trace;
}

static bool S_AmbientSector(int sectorNum)
{
    return (unsigned)sectorNum < (unsigned)numsectors &&
           (unsigned)sector[sectorNum].lotag < ST_9_SLIDING_ST_DOOR &&
           sector[sectorNum].floorz != sector[sectorNum].ceilingz;
}

static bool S_KeepAmbientLoop(int spriteNum, int lotag, spritetype const *listener)
{
    if ((unsigned)spriteNum >= MAXSPRITES)
        return false;

    auto const &emitter = sprite[spriteNum];
    int const range = (uint16_t)emitter.hitag;
    // Let a voice cross a small distance beyond the start radius before
    // stopping it. Corrections near the boundary can straddle it repeatedly.
    return emitter.statnum == STAT_FX && emitter.picnum == MUSICANDSFX &&
           emitter.lotag == lotag && S_AmbientSector(emitter.sectnum) &&
           dist(listener, &emitter) < range + min(128, range >> 4);
}

static void S_UpdateAmbientEmitters(spritetype const *listener, bool randomPlaying)
{
    int reverb = 0, closest = INT32_MAX;
    if (listener)
    {
        extern int g_nnbLocalDepth;
        ++g_nnbLocalDepth;
        auto const local = finally([] { --g_nnbLocalDepth; });
        uint32_t const now = timerGetTicks();

        for (int SPRITES_OF(STAT_FX, i))
        {
            auto const &emitter = sprite[i];
            if (emitter.picnum != MUSICANDSFX)
                continue;

            int const sound = emitter.lotag;
            int const range = (uint16_t)emitter.hitag;
            if (sound >= 1000 && sound < 2000 && !S_SoundIsDefined(sound))
            {
                int const distance = ldist(listener, &emitter);
                if (distance < range && distance < closest)
                {
                    closest = distance;
                    reverb = sound - 1000;
                }
                continue;
            }
            if (sound <= 0 || sound >= 999 || !S_SoundIsValid(sound) || !S_AmbientSector(emitter.sectnum))
                continue;

            auto &state = g_ambientEmitters[i];
            int const flags = g_sounds[sound]->flags;
            if ((flags & SF_MSFX) && state.loopFrame != g_ambientFrame && dist(listener, &emitter) < range)
            {
                int const voice = S_PlaySound3DImpl(sound, i, emitter.xyz, SoundPlayMode::AmbientLoop);
                if (voice > FX_Ok && S_TraceAmbience())
                    LOG_F(INFO, "Ambient loop started: sprite %d, sound %d", i, sound);
            }

            if (randomPlaying || emitter.sectnum != listener->sectnum || (flags & (SF_GLOBAL | SF_DTAG)) != SF_GLOBAL ||
                (state.randomTag == sound && now - state.lastPlayMs < state.cooldownMs))
                continue;

            int const sample = sound + (unsigned)g_globalRandom % (max<int>(0, emitter.hitag) + 1);
            int const delay = GAMETICSPERSEC * 40 + g_globalRandom % (GAMETICSPERSEC * 40);
            state.randomTag = sound;
            state.lastPlayMs = now;
            state.cooldownMs = (delay + 1) * 1000 / REALGAMETICSPERSEC;
            randomPlaying = S_PlaySoundImpl(sample, -1, sample, SoundPlayMode::AmbientOneShot) > FX_Ok;
            if (randomPlaying && S_TraceAmbience())
                LOG_F(INFO, "Random ambience: %u ms, sprite %d, sound %d, cooldown %d ticks", now, i, sample, delay);
        }
    }

    if (g_ambientReverb != reverb)
    {
        g_ambientReverb = reverb;
        FX_SetReverb(reverb);
        if (!reverb)
            FX_SetReverbDelay(0);
        if (S_TraceAmbience())
            LOG_F(INFO, "Ambient reverb: %d", reverb);
    }
}

// A correction can skip the turn-off or death tick. A respawn can even
// reuse the player sprite, so a change of sprite identity isn't enough.
// The local player's switch is heard on the predicted input timeline.
static bool S_KeepJetpackVoice(voiceinfo_t const &voice)
{
    int const i = voice.owner, slot = voice.jetpackPlayer;
    if (voice.detached || (unsigned)i >= MAXSPRITES || (unsigned)slot >= MAXPLAYERS)
        return false;
    auto const &s = sprite[i];
    auto const p = g_player[slot].ps;
    if (!p || p->i != i || s.statnum != STAT_PLAYER || s.picnum != APLAYER || s.yvel != slot ||
        s.extra <= 0 || p->dead_flag)
        return false;
    return slot == myconnectindex && numplayers > 1 && predictedPlayer.i == i
        ? predictedPlayer.jetpack_on != 0 : p->jetpack_on != 0;
}

void S_Update(void)
{
    if ((ud.gm & (MODE_GAME | MODE_DEMO)) == 0)
        return;

    bool const updateAmbience = !ud.pause_on && g_netLateJoiner != 3 && !Net_ResyncQuiet();
    auto const viewer = g_player[screenpeek].ps;
    auto const listener = ud.config.SoundToggle && ud.config.AmbienceToggle && viewer && (unsigned)viewer->i < MAXSPRITES
                          ? &sprite[viewer->i] : nullptr;
    bool randomPlaying = false;
    ++g_ambientFrame;

    const vec3_t* c;
    int32_t ca, cs;

    if (ud.camerasprite == -1)
    {
        if (ud.overhead_on != 2)
        {
            c = &CAMERA(pos);
            cs = CAMERA(sect);
            ca = fix16_to_int(CAMERA(q16ang));
        }
        else
        {
            auto pPlayer = g_player[screenpeek].ps;
            c = &pPlayer->pos;
            cs = pPlayer->cursectnum;
            ca = fix16_to_int(pPlayer->q16ang);
        }
    }
    else
    {
        c = &sprite[ud.camerasprite].xyz;
        cs = sprite[ud.camerasprite].sectnum;
        ca = sprite[ud.camerasprite].ang;
    }

    int       sndnum = 0;
    
    S_Cleanup();

    do
    {
        if ((g_sounds[sndnum] == &nullsound) | (g_sounds[sndnum]->playing == 0))
            continue;

        int spriteNum, sndist, sndang;

        for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
        {
            auto& voice = g_sounds[sndnum]->voices[j];
            if (bitmap_test(&g_sounds[sndnum]->playing, j) == 0)
                continue;

            if (voice.jetpackPlayer >= 0 && !S_KeepJetpackVoice(voice))
            {
                FX_StopSound(voice.handle);
                static bool const trace = getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG"));
                if (trace)
                    fprintf(stderr, "Jetpack voice stopped: sound %d sprite %d tick %d\n", sndnum, voice.owner, (int)movefifoplc);
                continue;
            }

            if (voice.ambientTag && updateAmbience)
            {
                bool const loop = voice.ambientTag > 0;
                if (!listener || (loop && !S_KeepAmbientLoop(voice.owner, voice.ambientTag, listener)))
                {
                    FX_StopSound(voice.handle);
                    if (loop && S_TraceAmbience())
                        LOG_F(INFO, "Ambient loop stopped: sprite %d, sound %d", voice.owner, voice.ambientTag);
                    continue;
                }
                if (loop)
                    g_ambientEmitters[voice.owner].loopFrame = g_ambientFrame;
                else
                    randomPlaying = true;
            }

            // this is incremented here as a way to track how long the sound has been playing for ownerless sounds
            if ((unsigned)(spriteNum = voice.owner) >= MAXSPRITES)
            {
                if (voice.dist < UINT16_MAX)
                    voice.dist++;
                continue;
            }

            if(voice.detached)
                S_CalcDistAndAng(-1, sndnum, cs, ca, *c, voice.last_pos, voice.last_sect, &sndist, &sndang);
            else
                S_CalcDistAndAng(spriteNum, sndnum, cs, ca, *c, sprite[spriteNum].xyz, sprite[spriteNum].sectnum, &sndist, &sndang);

            FX_Pan3D(voice.handle, sndang >> 4, (voice.dist = (sndist >> 6)));
        }
    } while (++sndnum <= g_highestSoundIdx);

    if (updateAmbience)
        S_UpdateAmbientEmitters(listener, randomPlaying);
}

// when playing back a new sound needs an existing sound to be stopped first
// S_Callback() can be called from either the audio thread when a sound ends, or the main thread
// this is essentially a multiple producer single consumer queue
void S_Callback(intptr_t num)
{
    if ((int32_t)num == MUSIC_ID)
        return;

#ifndef NDEBUG
    if ((unsigned)num < (MAXSOUNDS * MAXSOUNDINSTANCES))
    {
        int const voiceindex = num & (MAXSOUNDINSTANCES - 1);
        int const anum = (num - voiceindex) / MAXSOUNDINSTANCES;

        if (!bitmap_test(&g_sounds[anum]->playing, voiceindex))
        {
            LOG_F(WARNING, "Got callback for sound #%d index #%d that wasn't playing!", anum, voiceindex);
            return;
        }
    }

    int cnt = freeSlotPendingCnt.fetch_add(1, std::memory_order_relaxed);
    Bassert(cnt < MAXVOICES);
#endif

    freeSlotQueue[(freeSlotWriteIndex.fetch_add(1, std::memory_order_relaxed) + 1) & (MAXVOICES - 1)] = (uint32_t)num;
    freeSlotReadIndex.fetch_add(1, std::memory_order_release);
}

int A_CheckSoundPlaying(int spriteNum, int soundNum)
{
    if (EDUKE32_PREDICT_FALSE((unsigned)soundNum > (unsigned)g_highestSoundIdx)) return 0;

    if (S_SimSoundContext())
    {
        S_SimSoundPrune();
        for (auto const &e : g_simSounds)
            if (e.sound == soundNum && (spriteNum == -1 || e.sprite == spriteNum))
                return 1;
        return 0;
    }

    if (g_nnbDukeAISoundCheckHook != NULL)
        return g_nnbDukeAISoundCheckHook(soundNum, spriteNum);

    auto& snd = g_sounds[soundNum];

    if (snd->playing && spriteNum >= 0)
    {
        for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
            if (bitmap_test(&snd->playing, j) && snd->voices[j].owner == spriteNum)
                return 1;
    }

    return (spriteNum == -1) ? (snd->playing != 0) : 0;
}

// Check if actor <i> is playing any sound.
int A_CheckAnySoundPlaying(int spriteNum)
{
    if (S_SimSoundContext())
    {
        S_SimSoundPrune();
        for (auto const &e : g_simSounds)
            if (e.sprite == spriteNum)
                return 1;
        return 0;
    }

    int const msp = g_highestSoundIdx;

    for (int i = 0; i <= msp; ++i)
    {
        auto& snd = g_sounds[i];

        if ((snd == &nullsound) | (snd->playing == 0))
            continue;

        for (int j = 0; j < MAXSOUNDINSTANCES; ++j)
            if (bitmap_test(&snd->playing, j) && snd->voices[j].owner == spriteNum)
                return 1;
    }

    return 0;
}

int S_CheckSoundPlaying(int soundNum)
{
    if (EDUKE32_PREDICT_FALSE((unsigned)soundNum > (unsigned)g_highestSoundIdx)) return false;
    if (S_SimSoundContext())
    {
        S_SimSoundPrune();
        for (auto const &e : g_simSounds)
            if (e.sound == soundNum)
                return true;
        return false;
    }
    return (g_sounds[soundNum]->playing != 0);
}

void S_DetachSoundsFromSprite(int spriteNum)
{
    if (oldnet_predicting)
        return;

    for (auto &e : g_simSounds)   // the sound plays on, but no longer on this actor
        if (e.sprite == spriteNum)
            e.sprite = -1;

    if (g_nnbAhead)   // (the match run ahead, glue/nnbahead.h: what plays is the match's, and its sprite is there again after the run)
        return;

    for (int i = 0; i <= g_highestSoundIdx; ++i)
    {
        if (!g_sounds[i]->playing)
            continue;

        for (int voice = 0; voice < MAXSOUNDINSTANCES; voice++)
        {
            if (g_sounds[i]->voices[voice].detached || g_sounds[i]->voices[voice].ambientTag)
                continue;

            if (g_sounds[i]->voices[voice].owner == spriteNum)
            {
                g_sounds[i]->voices[voice].detached = 1;
                g_sounds[i]->voices[voice].last_sect = sprite[spriteNum].sectnum;
                g_sounds[i]->voices[voice].last_pos = sprite[spriteNum].xyz;
            }
        }
    }
}
