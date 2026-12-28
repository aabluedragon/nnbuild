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

#include "compat.h"

#include "duke3d.h"
#include "nnbdukevoice.h"
#include "game.h"
#include "renderlayer.h" // for win_gethwnd()
#include "al_midi.h"
#include "nnbzeroping.h"   // NNBuild: the match run ahead (zero ping, glue/nnbahead.h)
#include <atomic>
#include <vector>

#define DQSIZE 128

int32_t g_numEnvSoundsPlaying, g_highestSoundIdx = 0;

static int32_t MusicIsWaveform = 0;
static char *MusicPtr = NULL;
static int32_t MusicVoice = -1;
static bool MusicPaused = false;
static bool SoundPaused = false;

std::atomic<uint32_t> dnum;
uint32_t dq[DQSIZE];

void S_SoundStartup(void)
{
    if (g_forceHeadless)
        return;

#ifdef MIXERTYPEWIN
    void *initdata = (void *) win_gethwnd(); // used for DirectSound
#else
    void *initdata = NULL;
#endif

    initprintf("Initializing sound... ");

    if (FX_Init(ud.config.NumVoices, ud.config.NumChannels, ud.config.MixRate, initdata) != FX_Ok)
    {
        initprintf("failed! %s\n", FX_ErrorString(FX_Error));
        return;
    }

    initprintf("%d voices, %d channels, %d-bit %d Hz\n", ud.config.NumVoices, ud.config.NumChannels,
        ud.config.NumBits, ud.config.MixRate);

    for (int i = 0; i <= g_highestSoundIdx; ++i)
    {
        for (auto & voice : g_sounds[i].voices)
        {
            g_sounds[i].num = 0;
            voice.id        = 0;
            voice.owner     = -1;
            voice.dist      = UINT16_MAX;
            voice.clock     = 0;
        }

        g_soundlocks[i] = 199;
    }

    if (REALITY)
        RT_InitSound();

    S_PrecacheSounds();

    FX_SetVolume(ud.config.FXVolume);
    S_MusicVolume(ud.config.MusicVolume);

    FX_SetCallBack(S_Callback);
}

void S_SoundShutdown(void)
{
    if (MusicVoice >= 0)
        S_MusicShutdown();

    if (FX_Shutdown() != FX_Ok)
    {
        Bsprintf(tempbuf, "S_SoundShutdown(): error: %s", FX_ErrorString(FX_Error));
        G_GameExit(tempbuf);
    }
}

void S_MusicStartup(void)
{
    if (g_forceHeadless)
        return;

    initprintf("Initializing MIDI driver... ");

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
        initprintf("S_MusicStartup(): failed initializing: %s\n", MUSIC_ErrorString(status));
        return;
    }

    MUSIC_SetVolume(ud.config.MusicVolume);

    auto const fil = kopen4load("d3dtimbr.tmb", 0);

    if (fil != buildvfs_kfd_invalid)
    {
        int l = kfilelength(fil);
        auto tmb = (uint8_t *)Xmalloc(l);
        kread(fil, tmb, l);
        AL_RegisterTimbreBank(tmb);
        Xfree(tmb);
        kclose(fil);
    }
}

void S_MusicShutdown(void)
{
    S_StopMusic();

    if (MUSIC_Shutdown() != MUSIC_Ok)
        initprintf("%s\n", MUSIC_ErrorString(MUSIC_ErrorCode));
}

void S_PauseMusic(bool paused)
{
    if (MusicPaused == paused || (MusicIsWaveform && MusicVoice < 0))
        return;

    MusicPaused = paused;

    if (REALITY && g_musicIndex == MUS_INTRO)
    {
        RT_PauseSong(paused);
        return;
    }

    if (MusicIsWaveform)
    {
        FX_PauseVoice(MusicVoice, paused);
        return;
    }

    if (paused)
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
        for (auto & voice : g_sounds[i].voices)
            if (voice.id > 0)
                FX_PauseVoice(voice.id, paused);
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
    if (ud.recstat != 2 && g_player[myconnectindex].ps->gm&MODE_GAME)
    {
        if (RR && !G_HaveUserMap())
            S_PlayRRMusic(g_cdTrack);
        else
            S_PlayLevelMusicOrNothing(g_musicIndex);
    }
    else
    {
        S_PlaySpecialMusicOrNothing(MUS_INTRO);
    }
}

void S_ApplyMusicToggle(void)
{
    if (ud.config.MusicToggle)
        S_RestartMusic();
    S_PauseMusic(!ud.config.MusicToggle || ud.pause_on);
}

void S_MenuSound(void)
{
    static int SoundNum;
    int const menusnds[] = {
        LASERTRIP_EXPLODE, DUKE_GRUNT,       DUKE_LAND_HURT,   CHAINGUN_FIRE, SQUISHED,      KICK_HIT,
        PISTOL_RICOCHET,   PISTOL_BODYHIT,   PISTOL_FIRE,      SHOTGUN_FIRE,  BOS1_WALK,     RPG_EXPLODE,
        PIPEBOMB_BOUNCE,   PIPEBOMB_EXPLODE, NITEVISION_ONOFF, RPG_SHOOT,     SELECT_WEAPON,
    };
    int s = RR ? 390 : (REALITY ? 0xaa : menusnds[SoundNum++ % ARRAY_SIZE(menusnds)]);
    if (s != -1)
        S_PlaySound(s);
}

static int S_PlayMusic(const char *fn, int loop)
{
    if (g_forceHeadless || !ud.config.MusicToggle)
        return 0;

    if (fn == NULL)
        return 1;

    int32_t fp = S_OpenAudio(fn, 0, 1);
    if (EDUKE32_PREDICT_FALSE(fp < 0))
    {
        OSD_Printf(OSD_ERROR "S_PlayMusic(): error: can't open \"%s\" for playback!\n",fn);
        return 2;
    }

    int32_t MusicLen = kfilelength(fp);

    if (EDUKE32_PREDICT_FALSE(MusicLen < 4))
    {
        OSD_Printf(OSD_ERROR "S_PlayMusic(): error: empty music file \"%s\"\n", fn);
        kclose(fp);
        return 3;
    }

    char * MyMusicPtr = (char *)Xaligned_alloc(16, MusicLen);
    int MyMusicSize = kread(fp, MyMusicPtr, MusicLen);

    if (EDUKE32_PREDICT_FALSE(MyMusicSize != MusicLen))
    {
        OSD_Printf(OSD_ERROR "S_PlayMusic(): error: read %d bytes from \"%s\", expected %d\n",
                   MyMusicSize, fn, MusicLen);
        kclose(fp);
        ALIGNED_FREE_AND_NULL(MyMusicPtr);
        return 4;
    }

    kclose(fp);

    if (!Bmemcmp(MyMusicPtr, "MThd", 4))
    {
        if (REALITY && g_musicIndex == MUS_INTRO)
            RT_StopSong();

        int32_t retval = MUSIC_PlaySong(MyMusicPtr, MyMusicSize, loop);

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
        MusicPtr    = MyMusicPtr;
        g_musicSize = MyMusicSize;
    }
    else
    {
        if (REALITY && g_musicIndex == MUS_INTRO)
            RT_StopSong();

        int MyMusicVoice = FX_Play(MyMusicPtr, MusicLen, loop ? 0 : -1, 0, 0, ud.config.MusicVolume, ud.config.MusicVolume, ud.config.MusicVolume,
                                   FX_MUSIC_PRIORITY, fix16_one, MUSIC_ID);

        if (MyMusicVoice <= FX_Ok)
        {
            ALIGNED_FREE_AND_NULL(MyMusicPtr);
            return 5;
        }

        if (MusicIsWaveform && MusicVoice >= 0)
            FX_StopSound(MusicVoice);

        MUSIC_StopSong();

        MusicVoice      = MyMusicVoice;
        MusicIsWaveform = 1;
        ALIGNED_FREE_AND_NULL(MusicPtr);
        MusicPtr    = MyMusicPtr;
        g_musicSize = MyMusicSize;
    }

    return 0;
}

static void S_SetMusicIndex(unsigned int m)
{
    g_musicIndex = m;
    ud.music_episode = m / MAXLEVELS;
    ud.music_level   = m % MAXLEVELS;
}

bool S_TryPlayLevelMusic(unsigned int m)
{
    if (RR && !G_HaveUserMap())
        return 1;
    char const * musicfn = g_mapInfo[m].musicfn;

    if (musicfn != NULL)
    {
        if (!S_PlayMusic(musicfn, 1))
        {
            if (RR && !g_forceHeadless && ud.config.MusicToggle)
                LOG_F(INFO, "Map music: %s", musicfn);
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
    if (REALITY && m == MUS_INTRO)
    {
        if (g_musicIndex != MUS_INTRO)
            S_StopMusic();
        if (ud.config.MusicToggle)
            RT_PlaySong();
        S_SetMusicIndex(m);
        return 0;
    }
    if (RR)
        return 1;
    char const * musicfn = g_mapInfo[m].musicfn;
    if (musicfn != NULL)
    {
        if (!S_PlayMusic(musicfn, 1))
        {
            S_SetMusicIndex(m);
            return 0;
        }
    }

    return 1;
}

void S_PlayRRMusic(int newTrack)
{
    char fileName[16];
    if (!RR || g_forceHeadless)
        return;
    S_StopMusic();
    g_cdTrack = newTrack != -1 ? newTrack : g_cdTrack+1;
    if (newTrack != 10 && (g_cdTrack > 9 || g_cdTrack < 2))
        g_cdTrack = 2;

    Bsprintf(fileName, "track%.2d.ogg", g_cdTrack);
    S_PlayMusic(fileName, 0);
}

void S_PlaySpecialMusicOrNothing(unsigned int m)
{
    if (S_TryPlaySpecialMusic(m))
    {
        S_StopMusic();
        S_SetMusicIndex(m);
    }
}

int32_t S_GetMusicPosition(void)
{
    int32_t position = 0;

    if (MusicIsWaveform)
        FX_GetPosition(MusicVoice, &position);

    return position;
}

void S_SetMusicPosition(int32_t position)
{
    if (MusicIsWaveform)
        FX_SetPosition(MusicVoice, position);
}

void S_StopMusic(void)
{
    MusicPaused = 0;

    if (REALITY && g_musicIndex == MUS_INTRO)
    {
        RT_StopSong();
        return;
    }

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
    static uint32_t ldnum;
    uint32_t const odnum = dnum;

    while (ldnum < odnum)
    {
        uint32_t num = dq[ldnum++ & (DQSIZE - 1)];

        // negative index is RTS playback
        if ((int32_t)num < 0)
        {
            if (rts_lumplockbyte[-(int32_t)num] >= 200)
                rts_lumplockbyte[-(int32_t)num]--;
            continue;
        }

        // num + (MAXSOUNDS*MAXSOUNDINSTANCES) is a sound played globally
        // for which there was no open slot to keep track of the voice
        if (num >= (MAXSOUNDS*MAXSOUNDINSTANCES))
        {
            --g_soundlocks[num-(MAXSOUNDS*MAXSOUNDINSTANCES)];
            continue;
        }

        RT_FreeSoundSlotId(num);

        int const vidx = num & (MAXSOUNDINSTANCES - 1);

        num = (num - vidx) / MAXSOUNDINSTANCES;

        auto &snd   = g_sounds[num];
        auto &voice = g_sounds[num].voices[vidx];

        int const spriteNum = voice.owner;

        if (EDUKE32_PREDICT_FALSE(snd.num > MAXSOUNDINSTANCES))
            OSD_Printf(OSD_ERROR "S_Cleanup(): num exceeds MAXSOUNDINSTANCES! g_sounds[%d].num %d wtf?\n", num, snd.num);

        if (snd.num > 0)
            --snd.num;

        // MUSICANDSFX uses t_data[0] to control restarting the sound
        // CLEAR_SOUND_T0
        if (spriteNum != -1 && S_IsAmbientSFX(spriteNum) && sector[SECT(spriteNum)].lotag < 3)  // ST_2_UNDERWATER
            actor[spriteNum].t_data[0] = 0;

        voice.owner = -1;
        voice.id    = 0;
        voice.dist  = UINT16_MAX;
        voice.clock = 0;

        --g_soundlocks[num];
    }
}

// returns number of bytes read
int32_t S_LoadSound(int num)
{
    if ((unsigned)num > (unsigned)g_highestSoundIdx)
        return 0;

    if (g_sounds[num].filename == NULL)
    {
        if (REALITY)
            return RT_LoadSound(num);
        return 0;
    }

    auto &snd = g_sounds[num];

    int32_t fp = S_OpenAudio(snd.filename, g_loadFromGroupOnly, 0);

    if (EDUKE32_PREDICT_FALSE(fp == -1))
    {
        OSD_Printf(OSDTEXT_RED "Sound %s(#%d) not found!\n", snd.filename, num);
        return 0;
    }

    int32_t l = kfilelength(fp);
    g_soundlocks[num] = 200;
    snd.siz = l;
    g_cache.allocateBlock((intptr_t *)&snd.ptr, l, (char *)&g_soundlocks[num]);
    l = kread(fp, snd.ptr, l);
    kclose(fp);

    return l;
}

void S_PrecacheSounds(void)
{
    // G_CacheMapData also calls this on each rotation, even without a
    // mixer. Headless servers don't need to load the sample bank.
    if (g_forceHeadless)
        return;

    for (int32_t i = 0, j = 0; i <= g_highestSoundIdx; ++i)
        if (g_sounds[i].ptr == 0)
        {
            j++;
            if ((j&7) == 0)
                G_HandleAsync();

            S_LoadSound(i);
        }
}

static inline int S_GetPitch(int num)
{
    auto const &snd   = g_sounds[num];
    int const   range = klabs(snd.pe - snd.ps);

    return (range == 0) ? snd.ps : min(snd.ps, snd.pe) + wrand() % range;
}

static int S_TakeSlot(int soundNum)
{
    S_Cleanup();

    uint16_t dist  = 0;
    uint16_t clock = 0;

    int bestslot = 0;
    int slot     = 0;

    auto &snd = g_sounds[soundNum];

    while (slot < MAXSOUNDINSTANCES && snd.voices[slot].id > 0)
    {
        auto &voice = snd.voices[slot];

        if (voice.dist > dist || (voice.dist == dist && voice.clock > clock))
        {
            clock = voice.clock;
            dist  = voice.dist;

            bestslot = slot;
        }

        slot++;
    }

    if (slot != MAXSOUNDINSTANCES)
        return slot;

    if (FX_SoundActive(snd.voices[bestslot].id))
        FX_StopSound(snd.voices[bestslot].id);

    dq[dnum++ & (DQSIZE-1)] = (soundNum * MAXSOUNDINSTANCES) + bestslot;
    S_Cleanup();

    return bestslot;
}

static int S_GetSlot(int soundNum)
{
    int slot = 0;

    while (slot < MAXSOUNDINSTANCES && g_sounds[soundNum].voices[slot].id > 0)
        slot++;

    return slot == MAXSOUNDINSTANCES ? S_TakeSlot(soundNum) : slot;
}

static inline int S_GetAngle(int ang, const vec3_t *cam, const vec3_t *pos)
{
    return (2048 + ang - getangle(cam->x - pos->x, cam->y - pos->y)) & 2047;
}

static bool S_CalcDistAndAng(int32_t spriteNum, int32_t soundNum, int32_t sectNum, int32_t angle,
                                const vec3_t *cam, const vec3_t *pos,
                                int32_t *distPtr, int32_t *angPtr)
{
    int32_t sndang = 0, sndist = 0;
    bool explosion = false;

    if (PN(spriteNum) == APLAYER && P_Get(spriteNum) == screenpeek)
        goto sound_further_processing;

    sndang = S_GetAngle(angle, cam, pos);
    sndist = FindDistance3D(cam->x-pos->x, cam->y-pos->y, (cam->z-pos->z));

#ifdef SPLITSCREEN_MOD_HACKS
    if (g_fakeMultiMode==2)
    {
        // HACK for splitscreen mod: take the min of sound distances
        // to 1st and 2nd player.

        if (PN(spriteNum) == APLAYER && P_Get(spriteNum) == 1)
        {
            sndist = sndang = 0;
            goto sound_further_processing;
        }

        {
            const vec3_t *cam2 = &g_player[1].ps->pos;
            int32_t sndist2 = FindDistance3D(cam2->x-pos->x, cam2->y-pos->y, (cam2->z-pos->z));

            if (sndist2 < sndist)
            {
                cam = cam2;
                sectNum = g_player[1].ps->cursectnum;
                angle = g_player[1].ps->ang;

                sndist = sndist2;
                sndang = S_GetAngle(angle, cam, pos);
            }
        }
    }
#endif

    if ((g_sounds[soundNum].m & SF_GLOBAL) == 0 && S_IsAmbientSFX(spriteNum) && (sector[SECT(spriteNum)].lotag&0xff) < 9)  // ST_9_SLIDING_ST_DOOR
        sndist = divscale14(sndist, SHT(spriteNum)+1);

sound_further_processing:
    sndist += g_sounds[soundNum].vo;
    if (sndist < 0)
        sndist = 0;

    if ((unsigned)sectNum >= (unsigned)numsectors || (unsigned)SECT(spriteNum) >= (unsigned)numsectors
        || (sndist && PN(spriteNum) != MUSICANDSFX
        && !cansee(cam->x, cam->y, cam->z - (24 << 8), sectNum, SX(spriteNum), SY(spriteNum), SZ(spriteNum) - (24 << 8), SECT(spriteNum))))
        sndist += sndist>>(RR?2:5);

    switch (DYNAMICSOUNDMAP(soundNum))
    {
        case PIPEBOMB_EXPLODE__STATIC:
        case LASERTRIP_EXPLODE__STATIC:
        case RPG_EXPLODE__STATIC:
            explosion = true;
            if (sndist > 6144)
                sndist = 6144;
            break;
    }

    if ((g_sounds[soundNum].m & SF_GLOBAL) || sndist < ((255-LOUDESTVOLUME) << 6))
        sndist = ((255-LOUDESTVOLUME) << 6);

    *distPtr = sndist;
    *angPtr  = sndang;

    return explosion;
}

int S_PlaySound3D(int num, int spriteNum, const vec3_t *pos)
{
    int32_t j;

    if (g_forceHeadless || !ud.config.SoundToggle)
        return -1;

    // NNBuild, the match run ahead (glue/nnbahead.h, net_ahead.cpp): a sound
    // of its ticks is played after the run if it is of this player's doing.
    if (g_nnbAhead)
    {
        NNB_AheadHeard(num, spriteNum, pos->x, pos->y, pos->z, (unsigned)spriteNum < MAXSPRITES ? sprite[spriteNum].sectnum : -1);
        return -1;
    }

    // NNBuild: a tick that is run again after the host's state was taken
    // (state sync) was heard the first time it was run.
    if (Net_ResyncQuiet())
        return -1;

    // This player's own weapon is heard at once (--zeroping, player.cpp).
    if (P_WeaponSoundHeard(num))
        return -1;

    // ... and what it did to the world, by the match run ahead.
    if (g_nnbSimDepth && NNB_AheadPlayedBefore(num, spriteNum, movefifoplc - 1))
        return -1;

    if (EDUKE32_PREDICT_FALSE(!S_SoundIsValid(num)))
    {
        OSD_Printf("WARNING: invalid sound #%d\n", num);
        return -1;
    }

    int const sndNum = num;
    sound_t &snd = g_sounds[sndNum];
    const DukePlayer_t *const pPlayer = g_player[myconnectindex].ps;

    if (((snd.m & SF_ADULT) && ud.lockout) || (unsigned)spriteNum >= MAXSPRITES || (pPlayer->gm & MODE_MENU) || !FX_VoiceAvailable(snd.pr)
        || (pPlayer->timebeforeexit > 0 && pPlayer->timebeforeexit <= GAMETICSPERSEC * 3))
        return -1;

    if (snd.m & SF_DTAG)  // Duke-Tag sound
    {
        S_PlaySound(sndNum);
        return 0;
    }

    // Duke talk
    if (snd.m & SF_TALK)
    {
        if ((g_netServer || ud.multimode > 1) && PN(spriteNum) == APLAYER && P_Get(spriteNum) != screenpeek) // other player sound
        {
            if ((ud.config.VoiceToggle & 4) != 4)
                return -1;
        }
        else if ((ud.config.VoiceToggle & 1) != 1)
            return -1;

        // don't play if any Duke talk sounds are already playing
        for (j = 0; j <= g_highestSoundIdx; ++j)
            if ((g_sounds[j].m & SF_TALK) && g_sounds[j].num > 0)
                return -1;
    }

    auto const clip = (REALITY ? nnb_skinvoice_t{} :
        NNB_DukeVoice(num, snd.m, snd.filename, false, spriteNum, NNB_MAX_SLOTS)).orDefault(snd.ptr, snd.siz);
    if (clip.muted) return -1;
    int32_t    sndist, sndang;
    int const  explosionp = S_CalcDistAndAng(spriteNum, sndNum, CAMERA(sect), fix16_to_int(CAMERA(q16ang)), &CAMERA(pos), pos, &sndist, &sndang);
    int        pitch      = S_GetPitch(sndNum);
    auto const pOther     = g_player[screenpeek].ps;

#ifdef SPLITSCREEN_MOD_HACKS
    if (g_fakeMultiMode==2)
    {
        // splitscreen HACK
        if (g_player[1].ps->i == spriteNum)
            pOther = g_player[1].ps;
}
#endif

    if (pOther->sound_pitch)
        pitch += pOther->sound_pitch;

    if (explosionp)
    {
        if (pOther->cursectnum > -1 && sector[pOther->cursectnum].lotag == ST_2_UNDERWATER)
            pitch -= 1024;
    }
    else
    {
        if (!REALITY && sndist > 32767 && PN(spriteNum) != MUSICANDSFX && (snd.m & (SF_LOOP|SF_MSFX)) == 0)
            return -1;

        if (pOther->cursectnum > -1 && sector[pOther->cursectnum].lotag == ST_2_UNDERWATER
            && (snd.m & SF_TALK) == 0)
            pitch = -768;
    }

    if (snd.num > 0 && PN(spriteNum) != MUSICANDSFX)
        S_StopEnvSound(sndNum, spriteNum);

    if (++g_soundlocks[sndNum] < 200)
        g_soundlocks[sndNum] = 200;

    int const sndSlot = S_GetSlot(sndNum);

    if (sndSlot >= MAXSOUNDINSTANCES)
    {
        g_soundlocks[sndNum]--;
        return -1;
    }

    int const repeatp = (snd.m & SF_LOOP);

    if (repeatp && (snd.m & SF_ONEINST_INTERNAL) && snd.num > 0)
    {
        g_soundlocks[sndNum]--;
        return -1;
    }

    int voice = FX_Ok;
    if (REALITY && (snd.m & SF_REALITY_INTERNAL))
    {
        auto rtsnd = RT_FindSoundSlot(sndNum, (sndNum * MAXSOUNDINSTANCES) + sndSlot);
        if (rtsnd)
        {
            voice = FX_StartDemandFeedPlayback3D(RT_SoundDecodeEnv, 16, 1, rt_soundrate[sndNum] + pitch, 0, sndang >> 4, sndist >> 6,
                                                 snd.pr, snd.volume, (sndNum * MAXSOUNDINSTANCES) + sndSlot, rtsnd);
            if (voice <= FX_Ok)
                RT_FreeSoundSlot(rtsnd);
        }
    }
    else
    {
        voice = FX_Play3D(clip.data, clip.size, repeatp ? FX_LOOP : FX_ONESHOT, pitch, sndang >> 4, sndist >> 6,
                          snd.pr, snd.volume, (sndNum * MAXSOUNDINSTANCES) + sndSlot);
    }

    if (voice <= FX_Ok)
    {
        g_soundlocks[sndNum]--;
        return -1;
    }

    snd.num++;
    snd.voices[sndSlot].owner = spriteNum;
    snd.voices[sndSlot].id    = voice;
    snd.voices[sndSlot].dist  = sndist >> 6;
    snd.voices[sndSlot].clock = 0;

    return voice;
}

int S_PlaySound(int num)
{
    int sndnum;

    if (g_forceHeadless || !ud.config.SoundToggle)
        return -1;

    if (g_nnbAhead)   // NNBuild: as in S_PlaySound3D
    {
        NNB_AheadHeard(num, -1, 0, 0, 0, -1);
        return -1;
    }
    if (Net_ResyncQuiet() || P_WeaponSoundHeard(num) || (g_nnbSimDepth && NNB_AheadPlayedBefore(num, -1, movefifoplc - 1)))
        return -1;

    if (EDUKE32_PREDICT_FALSE(!S_SoundIsValid(num)))
    {
        OSD_Printf("WARNING: invalid sound #%d\n",num);
        return -1;
    }

    sound_t &snd = g_sounds[num];
    if ((!(ud.config.VoiceToggle & 1) && (snd.m & SF_TALK)) || ((snd.m & SF_ADULT) && ud.lockout) || !FX_VoiceAvailable(snd.pr))
        return -1;

    auto const clip = (REALITY || !g_player[myconnectindex].ps || (g_player[myconnectindex].ps->gm & MODE_MENU) ?
        nnb_skinvoice_t{} : NNB_DukeVoice(num, snd.m, snd.filename, false, -1, NNB_MAX_SLOTS)).orDefault(snd.ptr, snd.siz);
    if (clip.muted) return -1;
    int const pitch = S_GetPitch(num);

    if (++g_soundlocks[num] < 200)
        g_soundlocks[num] = 200;

    sndnum = S_GetSlot(num);

    if (sndnum >= MAXSOUNDINSTANCES)
    {
        g_soundlocks[num]--;
        return -1;
    }

    int voice = FX_Ok;
    
    if (REALITY && (snd.m & SF_REALITY_INTERNAL))
    {
        auto rtsnd = RT_FindSoundSlot(num, (num * MAXSOUNDINSTANCES) + sndnum);
        if (rtsnd)
        {
            voice = (snd.m & SF_LOOP) ? FX_StartDemandFeedPlayback(RT_SoundDecodeEnv, 16, 1, rt_soundrate[num] + pitch, 0, LOUDESTVOLUME, LOUDESTVOLUME,
                                                                   LOUDESTVOLUME, snd.pr, snd.volume, (num * MAXSOUNDINSTANCES) + sndnum, rtsnd)
                                      : FX_StartDemandFeedPlayback3D(RT_SoundDecodeEnv, 16, 1, rt_soundrate[num] + pitch, 0, 0, 255 - LOUDESTVOLUME, snd.pr, snd.volume,
                                                                     (num * MAXSOUNDINSTANCES) + sndnum, rtsnd);
            if (voice <= FX_Ok)
                RT_FreeSoundSlot(rtsnd);
        }
    }
    else
    {
        voice = (snd.m & SF_LOOP) ? FX_Play(snd.ptr, snd.siz, 0, -1, pitch, LOUDESTVOLUME, LOUDESTVOLUME,
                                            LOUDESTVOLUME, snd.pr, snd.volume, (num * MAXSOUNDINSTANCES) + sndnum)
                                  : FX_Play3D(clip.data, clip.size, FX_ONESHOT, pitch, 0, 255 - LOUDESTVOLUME, snd.pr, snd.volume,
                                              (num * MAXSOUNDINSTANCES) + sndnum);
    }

    if (voice <= FX_Ok)
    {
        g_soundlocks[num]--;
        return -1;
    }

    snd.num++;
    snd.voices[sndnum].owner = -1;
    snd.voices[sndnum].id    = voice;
    snd.voices[sndnum].dist  = 255 - LOUDESTVOLUME;
    snd.voices[sndnum].clock = 0;

    return voice;
}

// NNBuild: a sound of this player's doing that the match run ahead made (zero
// ping, net_ahead.cpp): from sprite <spriteNum> while the match has it, else
// from where it was made (a sprite the match has not made yet), or from
// nowhere (<sect> -1). Only this computer's.
int S_PlayAheadSound(int num, int spriteNum, vec3_t const &pos, int sect)
{
    if (!ud.config.SoundToggle || !S_SoundIsValid(num))
        return -1;

    sound_t &snd = g_sounds[num];

    if ((snd.m & (SF_LOOP | SF_TALK | SF_REALITY_INTERNAL)) || ((snd.m & SF_ADULT) && ud.lockout)
        || (g_player[myconnectindex].ps->gm & MODE_MENU) || !FX_VoiceAvailable(snd.pr))
        return -1;

    bool const live = (unsigned)spriteNum < MAXSPRITES && sprite[spriteNum].statnum != MAXSTATUS;
    int32_t sndist = (255 - LOUDESTVOLUME) << 6, sndang = 0;

    if (live)
        S_CalcDistAndAng(spriteNum, num, CAMERA(sect), fix16_to_int(CAMERA(q16ang)), &CAMERA(pos), &pos, &sndist, &sndang);
    else if ((unsigned)sect < (unsigned)numsectors)
    {
        sndang = S_GetAngle(fix16_to_int(CAMERA(q16ang)), &CAMERA(pos), &pos);
        sndist = FindDistance3D(CAMERA(pos.x) - pos.x, CAMERA(pos.y) - pos.y, CAMERA(pos.z) - pos.z) + snd.vo;
        if (sndist < ((255 - LOUDESTVOLUME) << 6) || (snd.m & SF_GLOBAL))
            sndist = (255 - LOUDESTVOLUME) << 6;
    }

    if (sndist > 32767 && !(snd.m & SF_MSFX))
        return -1;

    auto const clip = (live && !REALITY ? NNB_DukeVoice(num, snd.m, snd.filename, false, spriteNum, NNB_MAX_SLOTS)
                                        : nnb_skinvoice_t{}).orDefault(snd.ptr, snd.siz);
    if (clip.muted) return -1;
    int pitch = S_GetPitch(num) + g_player[screenpeek].ps->sound_pitch;

    if (++g_soundlocks[num] < 200)
        g_soundlocks[num] = 200;

    int const sndSlot = S_GetSlot(num);

    if (sndSlot >= MAXSOUNDINSTANCES)
    {
        g_soundlocks[num]--;
        return -1;
    }

    int const voice = FX_Play3D(clip.data, clip.size, FX_ONESHOT, pitch, sndang >> 4, sndist >> 6, snd.pr, snd.volume,
                                (num * MAXSOUNDINSTANCES) + sndSlot);

    if (voice <= FX_Ok)
    {
        g_soundlocks[num]--;
        return -1;
    }

    snd.num++;
    snd.voices[sndSlot].owner = live ? spriteNum : -1;
    snd.voices[sndSlot].id    = voice;
    snd.voices[sndSlot].dist  = sndist >> 6;
    snd.voices[sndSlot].clock = 0;

    return voice;
}

int A_PlaySound(int soundNum, int spriteNum)
{
    if (EDUKE32_PREDICT_FALSE((unsigned)soundNum > (unsigned)g_highestSoundIdx)) return -1;

    return (unsigned)spriteNum >= MAXSPRITES ? S_PlaySound(soundNum) :
        S_PlaySound3D(soundNum, spriteNum, (vec3_t *)&sprite[spriteNum]);
}

void S_StopEnvSound(int32_t num, int32_t i)
{
    // NNBuild: (the match run ahead, net_ahead.cpp, stops nothing that plays)
    if (EDUKE32_PREDICT_FALSE((unsigned)num > (unsigned)g_highestSoundIdx) || g_sounds[num].num <= 0 || g_nnbAhead)
        return;

    int32_t j;

    do
    {
        for (j=0; j<MAXSOUNDINSTANCES; ++j)
        {
            if ((i == -1 && g_sounds[num].voices[j].id > FX_Ok) || (i != -1 && g_sounds[num].voices[j].owner == i))
            {
#ifdef DEBUGGINGAIDS
                if (EDUKE32_PREDICT_FALSE(i >= 0 && g_sounds[num].voices[j].id <= FX_Ok))
                    initprintf(OSD_ERROR "S_StopEnvSound(): bad voice %d for sound ID %d index %d!\n", g_sounds[num].voices[j].id, num, j);
                else
#endif
                if (g_sounds[num].voices[j].id > FX_Ok)
                {
                    FX_StopSound(g_sounds[num].voices[j].id);
                    S_Cleanup();
                    break;
                }
            }
        }
    }
    while (j < MAXSOUNDINSTANCES);
}

// NNBuild, state sync (net.cpp): a player takes the host's state in place and
// what it hears goes on: its sounds are not stopped as a loaded game's are.
// S_ResyncNoteVoices before the load, S_ResyncStopStrayVoices after it.
//  - A sound whose sprite is not the same one after the load (the player's
//    game had gone its own way: there the slot is free, or another sprite's)
//    is stopped, or it would follow that other sprite about, and a looping
//    one would never end. Two things make "the same one" more than a look at
//    the slot, now that a state is taken many times a second (the state
//    stream):
//     - A sound goes on after its sprite is gone (an explosion, a shot that
//       hit, a scream). Its slot was free before the load and is free after
//       it: nothing changed, and the sound plays to its end. Only a slot
//       that was free and holds a sprite now, or the other way round, or
//       holds another kind of sprite, is not the same.
//     - When the state is of a tick gone by, the ticks since are run again,
//       and a sprite made in one of them is missing until then. So the look
//       is taken when they have been run (S_ResyncSettleVoices), not right
//       after the load.
//  - The sprites that make the level's sounds (MUSICANDSFX) hold what is of
//    the computer the sounds play on, and the state holds the host's: with
//    which sound setting they last ran (T2), and for the echo of a place and
//    the sounds of a place, which go by where this computer's player is
//    (actors.cpp), whether it is on (T1) and the time to the next sound from
//    afar (T5). What this computer had of these is put back: with the
//    host's a sound of a place started a second time on top of itself, or
//    never again. A sound the game itself starts (a door, A_CallSound) keeps
//    the host's T1 and T6: they go with the door.
struct ResyncVoice { int16_t sound, owner, picnum; bool live; };
struct ResyncAmbience { int16_t sprite; int32_t on, setting, wait; };
static std::vector<ResyncVoice> s_resyncVoices;
static std::vector<ResyncAmbience> s_resyncAmbience;
static bool s_resyncVoicesWait;  // the voices noted wait for the ticks since the state to be run again

// Which of a MUSICANDSFX sprite's values are this computer's own: 1 for T1, 2 for T5.
static int S_ResyncOwnAmbience(int const i)
{
    int const lotag = sprite[i].lotag;

    if (lotag >= 1000 && lotag < 2000)
        return 1;  // the echo of a place

    if (lotag < 0 || lotag >= 999 || lotag > g_highestSoundIdx || (unsigned)sprite[i].sectnum >= (unsigned)numsectors
        || (unsigned)sector[sprite[i].sectnum].lotag >= 9)
        return 0;

    return ((g_sounds[lotag].m & SF_MSFX) ? 1 : 0) | ((g_sounds[lotag].m & SF_GLOBAL) ? 2 : 0);
}

void S_ResyncNoteVoices(void)
{
    s_resyncAmbience.clear();

    // (Voices that still wait for the ticks of an earlier state stay as they
    // were noted then: that was the game before any state was taken, and no
    // sound has started since.)
    if (!s_resyncVoicesWait)
    {
        s_resyncVoices.clear();

        for (int snd = 0; snd <= g_highestSoundIdx; snd++)
        {
            if (g_sounds[snd].num <= 0)
                continue;

            for (auto const &voice : g_sounds[snd].voices)
                if (voice.id > FX_Ok && (unsigned)voice.owner < MAXSPRITES)
                    s_resyncVoices.push_back({ (int16_t)snd, voice.owner, sprite[voice.owner].picnum,
                                               sprite[voice.owner].statnum != MAXSTATUS });
        }
    }

    for (int i = headspritestat[STAT_FX]; i >= 0; i = nextspritestat[i])
        if (sprite[i].picnum == MUSICANDSFX)
            s_resyncAmbience.push_back({ (int16_t)i, T1(i), T2(i), T5(i) });
}

// <later>: the state is of a tick gone by and the ticks since are run again
// now: the voices are looked at when that is done (S_ResyncSettleVoices).
void S_ResyncStopStrayVoices(bool later)
{
    // (a sprite that was no such sprite before has nothing on here)
    for (int i = headspritestat[STAT_FX]; i >= 0; i = nextspritestat[i])
        if (sprite[i].picnum == MUSICANDSFX)
        {
            T2(i) = ud.config.SoundToggle;
            if (S_ResyncOwnAmbience(i) & 1)
                T1(i) = 0;
        }

    for (auto const &a : s_resyncAmbience)
        if (sprite[a.sprite].statnum == STAT_FX && sprite[a.sprite].picnum == MUSICANDSFX)
        {
            int const own = S_ResyncOwnAmbience(a.sprite);

            T2(a.sprite) = a.setting;
            if (own & 1)
                T1(a.sprite) = a.on;
            if (own & 2)
                T5(a.sprite) = a.wait;
        }

    s_resyncAmbience.clear();

    // (Also when the ticks of an earlier state are still being run again.)
    if (later || (s_resyncVoicesWait && Net_ResyncQuiet()))
        s_resyncVoicesWait = true;
    else
        S_ResyncSettleVoices(true);
}

// The voices noted before a state was taken: one whose sprite is not the same
// one now is stopped (<stop>; without it they are only forgotten: a new
// level, the end of the match).
void S_ResyncSettleVoices(bool stop)
{
    if (stop)
        for (auto const &v : s_resyncVoices)
        {
            bool const live = sprite[v.owner].statnum != MAXSTATUS;

            if (live != v.live || (live && sprite[v.owner].picnum != v.picnum))
                S_StopEnvSound(v.sound, v.owner);
        }

    s_resyncVoices.clear();
    s_resyncVoicesWait = false;
}

// NNBuild, state sync and the state stream: the game's state is the present's
// again after the host's was taken (NNB_ResyncSettled, glue/nnbresync.h). A
// door's looping sound is started and stopped by the game logic, and the
// door's sound sprite says whether it plays (T1) and from which sprite (T6):
// a player whose computer jumped over the tick that stopped one heard it for
// the rest of the match, and one that jumped over a start heard nothing.
// (Not an ambient sound sprite's: that goes by this computer's viewer.)
void S_ResyncSettleLoops(void)
{
    for (int i = headspritestat[STAT_FX]; i >= 0; i = nextspritestat[i])
    {
        if (sprite[i].picnum != MUSICANDSFX)
            continue;
        int const num = sprite[i].lotag, sect = sprite[i].sectnum;
        if ((unsigned)num > (unsigned)g_highestSoundIdx || !g_sounds[num].filename || !(g_sounds[num].m & SF_LOOP)
            || (unsigned)sect >= (unsigned)numsectors
            || ((unsigned)sector[sect].lotag < 9 && sector[sect].floorz != sector[sect].ceilingz))
            continue;
        int const owner = T6(i);
        if ((unsigned)owner >= MAXSPRITES)
            continue;
        bool playing = false;
        for (auto const &voice : g_sounds[num].voices)
            if (voice.id > FX_Ok && voice.owner == owner)
                playing = true;
        bool const on = T1(i) == 1 && sprite[owner].statnum != MAXSTATUS;
        if (playing == on)
            continue;
        if (playing)
            S_StopEnvSound(num, owner);
        else if (ud.config.SoundToggle)
            A_PlaySound(num, owner);
        static bool const loopLog = getenv("NNB_SOUNDLOG") && atoi(getenv("NNB_SOUNDLOG"));
        if (loopLog)
            fprintf(stderr, "sound loop %s after a state: %d sprite %d tick %d\n", playing ? "stopped" : "started", num, owner,
                    (int)g_moveThingsCount);
    }
}

// Do not remove this or make it inline.
void S_StopAllSounds(void)
{
    FX_StopAllSounds();
}

void S_ChangeSoundPitch(int soundNum, int spriteNum, int pitchoffset)
{
    if ((unsigned)soundNum > (unsigned)g_highestSoundIdx || g_sounds[soundNum].num <= 0 || g_nnbAhead)   // NNBuild: (as S_StopEnvSound)
        return;

    for (auto &voice : g_sounds[soundNum].voices)
    {
        if ((spriteNum == -1 && voice.id > FX_Ok) || (spriteNum != -1 && voice.owner == spriteNum))
        {
            if (EDUKE32_PREDICT_FALSE(spriteNum >= 0 && voice.id <= FX_Ok))
                initprintf(OSD_ERROR "S_ChangeSoundPitch(): bad voice %d for sound ID %d!\n", voice.id, soundNum);
            else if (voice.id > FX_Ok && FX_SoundActive(voice.id))
            {
                if (g_sounds[spriteNum].m & SF_REALITY_INTERNAL)
                    FX_SetFrequency(voice.id, rt_soundrate[soundNum] + pitchoffset);
                else
                    FX_SetPitch(voice.id, pitchoffset);
            }
            break;
        }
    }
}

void S_Update(void)
{
    S_Cleanup();

    if ((g_player[myconnectindex].ps->gm & (MODE_GAME|MODE_DEMO)) == 0)
        return;

    if (RR && !G_HaveUserMap() && MusicIsWaveform && MusicVoice >= 0 && !FX_SoundActive(MusicVoice))
        S_PlayRRMusic();

    g_numEnvSoundsPlaying = 0;

    const vec3_t *c;
    int32_t ca,cs;

    if (ud.camerasprite == -1)
    {
        c = &CAMERA(pos);
        cs = CAMERA(sect);
        ca = fix16_to_int(CAMERA(q16ang));
    }
    else
    {
        c = (vec3_t *)&sprite[ud.camerasprite];
        cs = sprite[ud.camerasprite].sectnum;
        ca = sprite[ud.camerasprite].ang;
    }

    int       sndnum  = 0;
    int const highest = g_highestSoundIdx;

    do
    {
        if (g_sounds[sndnum].num == 0)
            continue;

        for (auto &voice : g_sounds[sndnum].voices)
        {
            int const spriteNum = voice.owner;

            if ((unsigned)spriteNum >= MAXSPRITES || voice.id <= FX_Ok || !FX_SoundActive(voice.id))
                continue;

            int32_t sndist, sndang;

            S_CalcDistAndAng(spriteNum, sndnum, cs, ca, c, (const vec3_t *)&sprite[spriteNum], &sndist, &sndang);

            if (S_IsAmbientSFX(spriteNum))
                g_numEnvSoundsPlaying++;

            // AMBIENT_SOUND
            FX_Pan3D(voice.id, sndang >> 4, sndist >> 6);
            voice.dist = sndist >> 6;
            voice.clock++;
        }
    } while (++sndnum <= highest);
}

void S_Callback(intptr_t num)
{
    if ((int32_t)num == MUSIC_ID)
        return;

    dq[dnum & (DQSIZE - 1)] = (uint32_t)num;
    dnum++;
}

void S_ClearSoundLocks(void)
{
#ifdef CACHING_DOESNT_SUCK
    int32_t i;
    int32_t const msp = g_highestSoundIdx;

    for (native_t i = 0; i < 11; ++i)
        if (rts_lumplockbyte[i] >= 200)
            rts_lumplockbyte[i] = 199;

    int32_t const msp = g_highestSoundIdx;

    for (native_t i = 0; i <= msp; ++i)
        if (g_soundlocks[i] >= 200)
            g_soundlocks[i] = 199;
#endif
}

bool A_CheckSoundPlaying(int spriteNum, int soundNum)
{
    if (EDUKE32_PREDICT_FALSE((unsigned)soundNum > (unsigned)g_highestSoundIdx)) return 0;

    if (g_sounds[soundNum].num > 0 && spriteNum >= 0)
    {
        for (auto &voice : g_sounds[soundNum].voices)
            if (voice.owner == spriteNum)
                return 1;
    }

    return (spriteNum == -1) ? (g_sounds[soundNum].num != 0) : 0;
}

// Check if actor <i> is playing any sound.
bool A_CheckAnySoundPlaying(int spriteNum)
{
    // A server without a mixer has no voices. Their zero-initialized
    // owner fields must never identify sprite zero as a speaker.
    if (g_forceHeadless)
        return false;

    int const msp = g_highestSoundIdx;

    for (int j = 0; j <= msp; ++j)
    {
        for (auto &voice : g_sounds[j].voices)
            if (voice.owner == spriteNum)
                return 1;
    }

    return 0;
}

bool S_CheckSoundPlaying(int spriteNum, int soundNum)
{
    if (EDUKE32_PREDICT_FALSE((unsigned)soundNum > (unsigned)g_highestSoundIdx)) return 0;
    return (spriteNum == -1) ? (g_soundlocks[soundNum] > 200) : (g_sounds[soundNum].num != 0);
}
