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

#include "build.h"
#include "compat.h"
#include "baselayer.h"
#include "cd.h"
#include "fx_man.h"
#include "music.h"
#include "nnbmapmusic.h"
#include "sound.h"
#include "exhumed.h"
#include "config.h"
#include <stdio.h>
#include <stdlib.h>

static char *pTrack = NULL;
static int trackhandle = -1;
static bool s_trackIsMusic = false;
static bool s_midiReady = false;
static bool s_midiPlaying = false;
int nLastVolumeSet = 0;

/* TODO

Currently playing music must keep playing on return to map screen or exit from training level

*/

void setCDaudiovolume(int val)
{
    if (s_midiPlaying)
        MUSIC_SetVolume(val);
    if (trackhandle > 0) {
        FX_SetPan(trackhandle, val, val, val);
    }
}

// Loose maps use their own name. A network map pack replaces numbered
// LEVn.MAP entries, so it can ship the matching LEVn.MID alongside each one.
bool playMapMusic(char const *map, int level)
{
    char name[32], track[BMAX_PATH];
    Bsnprintf(name, sizeof(name), "LEV%d.MAP", level);
    if (!NNB_FindMapMusic(track, map && *map ? map : name) || !playMusicFile(track, true))
        return false;
    LOG_F(INFO, "Map music: %s", track);
    return true;
}

bool playMusicFile(const char *name, bool bLoop, bool honorMusicToggle)
{
    if (!name || !name[0])
        return false;
    if (bNoSound || (honorMusicToggle && !MusicToggle))
        return false;

    StopCD();

    int32_t hFile = S_OpenAudio(name, 0, 1);
    if (hFile < 0)
    {
        OSD_Printf("Error opening music file %s\n", name);
        return false;
    }

    int32_t const nFileLen = kfilelength(hFile);
    if (nFileLen < 4) { kclose(hFile); return false; }
    pTrack = (char *)Xaligned_alloc(16, nFileLen);
    if (pTrack == NULL) { kclose(hFile); return false; }

    int const nRead = kread(hFile, pTrack, nFileLen);
    kclose(hFile);
    if (nRead != nFileLen)
    {
        Xaligned_free(pTrack); pTrack = NULL;
        return false;
    }

    if (honorMusicToggle && !Bmemcmp(pTrack, "MThd", 4))
    {
        // The DOS demo has no CD tracks. Use the same MIDI driver as Duke
        // for supplied map soundtracks, keeping the data alive until StopCD.
        if (!s_midiReady)
            s_midiReady = MUSIC_Init(ASS_AutoDetect) == MUSIC_Ok;
        if (s_midiReady)
        {
            MUSIC_SetVolume(MusicVolume);
            s_midiPlaying = MUSIC_PlaySong(pTrack, nRead, bLoop, name) == MUSIC_Ok;
        }
        if (!s_midiPlaying)
        {
            Xaligned_free(pTrack);
            pTrack = nullptr;
            return false;
        }
        s_trackIsMusic = true;
        return true;
    }

    trackhandle = FX_Play(pTrack, nRead, bLoop ? 0 : -1, 0, 0, MusicVolume, MusicVolume,
                          MusicVolume, FX_MUSIC_PRIORITY, fix16_one, MUSIC_ID);
    if (trackhandle <= FX_Ok)
    {
        Xaligned_free(pTrack); pTrack = NULL;
        return false;
    }
    s_trackIsMusic = honorMusicToggle;
    return true;
}

bool playCDtrack(int nTrack, bool bLoop)
{
    if (bNoSound || !MusicToggle)
        return false;

    static const char *tracknameformats[] = { "Track%02d", "exhumed%02d", "track%02d" };

    if (nTrack < 2) {
        return false;
    }

    StopCD();

    char filename[BMAX_PATH];
    int32_t hFile = -1;

    for (auto fmt : tracknameformats)
    {
        Bsnprintf(filename, sizeof(filename), fmt, nTrack);
        hFile = S_OpenAudio(filename, 0, 1);
        if (hFile >= 0)
            break;
    }

    if (hFile < 0) {
        OSD_Printf("Error opening music track %02d\n", nTrack);
        return false;
    }

    int32_t nFileLen = kfilelength(hFile);

    pTrack = (char*)Xaligned_alloc(16, nFileLen);
    if (pTrack == NULL)
    {
        OSD_Printf("Error allocating music track data memory for %s\n", filename);
        kclose(hFile);
        return false;
    }

    int nRead = kread(hFile, pTrack, nFileLen);
    if (nRead != nFileLen)
    {
        OSD_Printf("Error reading music track data for %s\n", filename);
        Xaligned_free(pTrack);
        pTrack = NULL;
        kclose(hFile);
        return false;
    }

    kclose(hFile);

    trackhandle = FX_Play(pTrack, nRead, bLoop ? 0 : -1, 0, 0, MusicVolume, MusicVolume, MusicVolume, FX_MUSIC_PRIORITY, fix16_one, MUSIC_ID);
    if (trackhandle <= FX_Ok)
    {
        OSD_Printf("Error playing music track %s\n", filename);
        if (pTrack)
        {
            Xaligned_free(pTrack);
            pTrack = NULL;
        }
        return false;
    }

    s_trackIsMusic = true;
    return true;
}

void StartfadeCDaudio()
{
    if (CDplaying()) {
        nLastVolumeSet = MusicVolume;
    }
}

int StepFadeCDaudio()
{
    if (!CDplaying()) {
        return 0;
    }

    if (nLastVolumeSet <= 0) {
        return 0;
    }

    nLastVolumeSet -= 8;

    if (nLastVolumeSet <= 0) {
        nLastVolumeSet = 0;
    }

    setCDaudiovolume(nLastVolumeSet);

    if (nLastVolumeSet == 0) {
        StopCD();
    }

    return 1;
}

bool CDplaying()
{
    if (s_midiPlaying)
        return true;
    if (trackhandle <= 0) {
        return false;
    }
    else {
        return FX_SoundActive(trackhandle);
    }
}

void StopCD()
{
    if (s_midiPlaying)
    {
        MUSIC_StopSong();
        s_midiPlaying = false;
    }
    if (trackhandle > 0) {
        FX_StopSound(trackhandle);
        trackhandle = -1;
    }

    if (pTrack)
    {
        Xaligned_free(pTrack);
        pTrack = NULL;
    }
    s_trackIsMusic = false;
}

void StopCDMusic()
{
    if (s_trackIsMusic)
        StopCD();
}

void ShutdownCD()
{
    StopCD();
    if (s_midiReady)
    {
        MUSIC_Shutdown();
        s_midiReady = false;
    }
}

int fadecdaudio()
{
    StartfadeCDaudio();

    while (1)
    {
        if (!StepFadeCDaudio())
        {
            return 1;
        }
        else
        {
            WaitTicks(1);
        }
    }

    return 1;
}
