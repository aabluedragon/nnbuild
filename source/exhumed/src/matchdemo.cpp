//-------------------------------------------------------------------------
// Demos of Powerslave / Exhumed: what the recorder, the player and the panel
// every game shares (glue/nnbdemo.h) need of this one.
//-------------------------------------------------------------------------

#include "compat.h"
#include "build.h"
#include "baselayer.h"
#include "keyboard.h"
#include "control.h"
#include "osd.h"
#include "engine.h"
#include "exhumed.h"
#include "config.h"
#include "player.h"
#include "input.h"
#include "view.h"
#include "status.h"
#include "light.h"
#include "sound.h"
#include "cd.h"
#include "ra.h"
#include "gun.h"
#include "init.h"
#include "menu.h"
#include "save.h"
#include "sequence.h"
#include "names.h"
#include "nnbnet.h"
#include "matchdemo.h"
#include "mmulti.h"
#include "fx_man.h"
#include "nnbpacket.h"
#include "nnbdemo.h"

extern int g_nnbZeroPing;                       // mmulti.cpp
extern const char *G_DemoGameId(void);          // gameselect.cpp
extern void G_DemoHead(std::string &text);

extern short bPlayback, bPause;                // exhumed.cpp

static nnb_demorec_t s_demoRec;
static int s_demoLevel;                         // the level in memory (levelnum is the next one as soon as that is known)
static bool s_demoQuiet;
static int32_t s_demoSound;

bool ExDemo_Quiet(void) { return s_demoQuiet; }

enum { DEMO_INPUT_BYTES = 22, DEMO_TICKS_A_SECOND = 30 };

struct ExDemoRecord
{
    const char *id() { return G_DemoGameId(); }
    void head(std::string &text)
    {
        G_DemoHead(text);
        text += "pov=" + std::to_string(nLocalPlayer) + "\n";
    }
    bool mayRerun() { return ExNet_Enabled() && !ExNet_IsServer(); }
    int32_t tick() { return ExNet_DemoTickNumber(); }
    uint32_t check() { return ExNet_DemoCheck(); }
    void inputs(nnb_bytes &out)
    {
        uint8_t bytes[kMaxPlayers * DEMO_INPUT_BYTES] = {};
        for (int p = 0; p < nTotalPlayers; p++)
        {
            PlayerInput const &in = sPlayerInput[p];
            nnb_writer_t w = NNB_Writer(bytes + p * DEMO_INPUT_BYTES, DEMO_INPUT_BYTES);
            NNB_Put32(&w, (uint32_t)in.xVel);
            NNB_Put32(&w, (uint32_t)in.yVel);
            NNB_Put32(&w, (uint32_t)in.nAngle);
            NNB_Put32(&w, (uint32_t)in.horizon);
            NNB_Put16(&w, in.buttons);
            NNB_Put16(&w, (uint16_t)in.nTarget);
            NNB_Put8(&w, (uint8_t)in.nItem);
            NNB_Put8(&w, (uint8_t)in.i);
        }
        out.assign(bytes, bytes + nTotalPlayers * DEMO_INPUT_BYTES);
    }
    void roster(nnb_bytes &out)
    {
        uint8_t bytes[512];
        out.assign(bytes, bytes + ExNet_DemoRosterWrite(bytes, sizeof(bytes)));
    }
    void level(std::string &file, std::string &title)
    {
        if (bUserMap)
            file = title = NNB_DemoBaseName(gUserMapFilename);
        else
        {
            file = "lev" + std::to_string(s_demoLevel) + ".map";
            title = "LEVEL " + std::to_string(s_demoLevel);
        }
    }
    uint8_t *state(int32_t *size) { return ExNet_DemoState(size); }
    bool anybody()
    {
        if (!ExNet_Enabled())
            return nTotalPlayers > 0;
        for (int p = 0; p < nTotalPlayers; p++)
        {
            int const status = ExNet_ScorePlayerState(p);
            if (status == EXNET_SCORE_PLAYING || status == EXNET_SCORE_HOST)
                return true;
        }
        return false;
    }
    const char *gamegroup() { return G_GrpFile(); }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

void ExDemo_TickBegin(void)
{
    if (ExDemo_Watching() || bPlayback || (!g_nnbDemoRecord[0] && !NNB_SpectatorHosting() && !NNB_DemoRecording(&s_demoRec)))
        return;
    ExDemoRecord g;
    NNB_DemoRecTick(&s_demoRec, g, DEMO_TICKS_A_SECOND);
    if (NNB_SpectatorHosting() || NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecInputs(&s_demoRec, g);
}

void ExDemo_TickEnd(void)
{
    ExDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecTickEnd(&s_demoRec, g);
}

void ExDemo_LevelLoaded(void) { s_demoLevel = levelnum; }
void ExDemo_Cut(void) { NNB_DemoRecCut(&s_demoRec); }
void ExDemo_NewCount(void) { NNB_DemoRecNewCount(&s_demoRec); }

void ExDemo_Stop(void)
{
    ExDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecStop(&s_demoRec, g);
}

// ---------------------------------------------------------------------------
// Watching.
// ---------------------------------------------------------------------------
extern void GameMoveForDemo(void);              // exhumed.cpp
extern void GameDrawForDemo(int smoothRatio);

struct ExDemoWatch
{
    int pov = -1;
    bool loaded = false;               // there is a level
    int zeroPing = 0;
    short lives[kMaxPlayers];
    char names[kMaxPlayers][sizeof(playerNames[0])];
    int32_t music = -1;                // the track playing, or -1

    const char *begin(nnb_demoread_t &in)
    {
        ExDemoRecord rec;
        if (NNB_DemoHeadGet(in.head, "game") != rec.id())
            return "it is of another game";
        ExDemo_Stop();
        pov = clamp(atoi(NNB_DemoHeadGet(in.head, "pov").c_str()), 0, kMaxPlayers - 1);
        zeroPing = g_nnbZeroPing;
        g_nnbZeroPing = 0;
        Bmemcpy(lives, nPlayerLives, sizeof(lives));
        Bmemcpy(names, playerNames, sizeof(names));
        s_demoSound = SoundToggle;
        bInDemo = bPlayback = kFalse;
        bCamera = kFalse;
        bPause = kFalse;
        nFreeze = 0;
        nMapMode = 0;
        levelnew = -1;
        KB_FlushKeyboardQueue();
        KB_ClearKeysDown();
        CONTROL_BindsEnabled = 0;
        hush();
        return nullptr;
    }

    bool roster(const uint8_t *data, int32_t size)
    {
        if (!ExNet_DemoRosterRead(data, size))
            return false;
        look();
        return true;
    }

    static bool playing(int p)
    {
        return (unsigned)p < (unsigned)nTotalPlayers && !ExNet_DemoSpectates(p) && (unsigned)PlayerList[p].nSprite < (unsigned)kMaxSprites
               && sprite[PlayerList[p].nSprite].statnum < MAXSTATUS;
    }

    // The player watched is this computer's: it hears and sees what that
    // player did.
    void look(void)
    {
        int p = pov;
        if (loaded && !playing(p))
            for (p = 0; p < nTotalPlayers && !playing(p); p++) { }
        nLocalPlayer = (unsigned)p < (unsigned)nTotalPlayers ? p : 0;
        if (!loaded)
            return;
        int const nSprite = PlayerList[nLocalPlayer].nSprite;
        nLocalSpr = nSprite;
        if ((unsigned)nSprite < (unsigned)kMaxSprites)
        {
            initx = sprite[nSprite].x;
            inity = sprite[nSprite].y;
            initz = sprite[nSprite].z;
            initsect = sprite[nSprite].sectnum;
            inita = sprite[nSprite].ang;
        }
        nLocalEyeSect = nPlayerViewSect[nLocalPlayer];
    }

    void status(void)
    {
        nSnakeCam = -1;
        RestoreGreenPal();
        GrabPalette();
        InitStatus();
        RefreshStatus();
    }

    uint8_t *state(int32_t *size) { return ExNet_DemoState(size); }

    const char *load(const uint8_t *state, int32_t size, const char *newLevel)
    {
        if (newLevel && artCrossplayForeignDataCount() > 0)
            LoadLevelArt(newLevel);
        if (const char *const why = ExNet_DemoLoad(state, size, newLevel != nullptr))
            return why;
        loaded = true;
        levelnew = -1;
        bPause = kFalse;
        look();
        if (newLevel)
        {
            InitEnergyTile();          // (level 20's)
            UpdateScreenSize();
            status();
            int const track = levelnum ? (levelnum - 1) % 8 + 11 : 11;
            if (track != music && MusicToggle)
                playCDtrack(track, true);
            music = track;
        }
        return nullptr;
    }

    void run(const uint8_t *inputs, int32_t size)
    {
        nnb_bytes all(inputs, inputs + size);
        all.resize(kMaxPlayers * DEMO_INPUT_BYTES, 0);
        nnb_reader_t r = NNB_Reader(all.data(), (int)all.size());
        for (int p = 0; p < kMaxPlayers; p++)
        {
            PlayerInput &in = sPlayerInput[p];
            Bmemset(&in, 0, sizeof(in));
            in.xVel = (int)NNB_Get32(&r);
            in.yVel = (int)NNB_Get32(&r);
            in.nAngle = (fix16_t)NNB_Get32(&r);
            in.horizon = (fix16_t)NNB_Get32(&r);
            in.buttons = NNB_Get16(&r);
            in.nTarget = (int16_t)NNB_Get16(&r);
            in.nItem = (int8_t)NNB_Get8(&r);
            in.i = (char)NNB_Get8(&r);
        }
        ExNet_DemoEnter();
        // (Alone, the game's loop sets what is aimed at right before the tick.)
        if (!ExNet_Enabled())
            Ra[0].nTarget = sPlayerInput[0].nTarget;
        tclocks += 4;
        GameMoveForDemo();
        ExNet_DemoLeave();
        // (What follows a level's end is in the demo.)
        levelnew = -1;
        if (!playing(nLocalPlayer) || nLocalPlayer != pov)
        {
            int const was = nLocalPlayer;
            look();
            if (nLocalPlayer != was)
                status();
        }
    }

    uint32_t check() { return ExNet_DemoCheck(); }

    void quiet(bool on)
    {
        s_demoQuiet = on;
        if (on)
        {
            s_demoSound = SoundToggle;
            SoundToggle = 0;
        }
        else
        {
            SoundToggle = s_demoSound;
            ClearStatusMessage();
        }
    }

    void hush()
    {
        StopAllSounds();
        StopLocalSound();
    }

    void draw(int32_t smooth)
    {
        totalclock = tclocks + (smooth >> 14);
        UpdateSounds();
        if (playing(nLocalPlayer))
            GameDrawForDemo(smooth);
        else
            videoClearScreen(0);
    }

    int players(nnb_demoplayer_t *out, int most)
    {
        int n = 0;
        for (int p = 0; loaded && p < nTotalPlayers && n < most; p++)
            if (playing(p))
            {
                out[n].id = p;
                out[n].name = playerNames[p][0] ? std::string(playerNames[p], strnlen(playerNames[p], sizeof(playerNames[p]))) : "PLAYER " + std::to_string(p + 1);
                out[n].r = out[n].g = out[n].b = 230;
                n++;
            }
        return n;
    }
    int watched() { return nLocalPlayer; }
    void watch(int id)
    {
        pov = id;
        look();
        status();
    }

    void end()
    {
        if (s_demoQuiet)
            quiet(false);
        s_demoQuiet = false;
        hush();
        StopCDMusic();
        g_nnbZeroPing = zeroPing;
        ExNet_DemoRosterRead(nullptr, 0);
        Bmemcpy(nPlayerLives, lives, sizeof(lives));
        Bmemcpy(playerNames, names, sizeof(names));
        nLocalPlayer = 0;
        PlayerCount = 0;
        nSnakeCam = -1;
        RestoreGreenPal();
        GrabPalette();
        levelnew = 1;
        bUserMap = false;
        gUserMapFilename[0] = 0;
        artClearMapArt();
        ClearStatusMessage();
        tclocks = tclocks2 = ototalclock = totalclock;
    }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

bool ExDemo_PlayFile(void)
{
    if (!g_nnbDemoPlay[0])
        return false;
    std::string const path = g_nnbDemoPlay;
    g_nnbDemoPlay[0] = 0;
    ExDemoWatch g;
    if (const char *const why = NNB_DemoPlay(path.c_str(), g))
        LOG_F(ERROR, "The demo %s could not be played: %s.", path.c_str(), why);
    return true;
}
