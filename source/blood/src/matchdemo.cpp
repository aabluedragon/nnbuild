//-------------------------------------------------------------------------
// Demos of Blood: what the recorder, the player and the panel every game
// shares (glue/nnbdemo.h) need of this one. (The .DEM files of 1997: demo.cpp.)
//-------------------------------------------------------------------------

#include "build.h"
#include "baselayer.h"
#include "common_game.h"
#include "blood.h"
#include "config.h"
#include "controls.h"
#include "demo.h"
#include "endgame.h"
#include "gamemenu.h"
#include "globals.h"
#include "levels.h"
#include "menu.h"
#include "messages.h"
#include "music.h"
#include "network.h"
#include "player.h"
#include "screen.h"
#include "asound.h"
#include "sfx.h"
#include "sound.h"
#include "view.h"
#include "matchdemo.h"
#include "fire.h"
#include "nnbpacket.h"
#include "nnbdemo.h"

extern int g_nnbZeroPing;                       // mmulti.cpp
extern const char *G_DemoGameId(void);          // gameselect.cpp
extern void G_DemoHead(std::string &text);
extern PROFILE gProfileNet[kMaxPlayers];

static nnb_demorec_t s_demoRec;
static bool s_demoTick;         // the tick being run is recorded
static bool s_demoQuiet;
static int s_demoSmooth = 65536;

bool BL_DemoQuiet(void) { return s_demoQuiet; }
int BL_DemoSmooth(void) { return s_demoSmooth; }

// Settings and cheats of this computer the game's logic reads. In a match they
// are the same for all or count for nothing; alone they are this player's own.
static const struct { void *pData; int nSize; } gDemoOwn[] = {
    { &gVanilla, sizeof(gVanilla) },
    { &gDetail, sizeof(gDetail) },
    { &gAutoAimRange, sizeof(gAutoAimRange) },
    { &gAutoDivingSuit, sizeof(gAutoDivingSuit) },
    { &gAutoMedkit, sizeof(gAutoMedkit) },
    { &gCalebTalk, sizeof(gCalebTalk) },
    { &gGhostScream, sizeof(gGhostScream) },
    { &gGibNoClip, sizeof(gGibNoClip) },
    { &gPackSlotSwitch, sizeof(gPackSlotSwitch) },
    { &gProjectileOldSprite, sizeof(gProjectileOldSprite) },
    { &gRandomizerScaleMode, sizeof(gRandomizerScaleMode) },
    { &gRestoreLastSave, sizeof(gRestoreLastSave) },
    { &gShotgunAltFireReload, sizeof(gShotgunAltFireReload) },
    { &gShowDamageTicks, sizeof(gShowDamageTicks) },
    { &gSmokeTrail3D, sizeof(gSmokeTrail3D) },
    { &gNoClip, sizeof(gNoClip) },
    { &gNoTarget, sizeof(gNoTarget) },
    { &gFlyMode, sizeof(gFlyMode) },
    { &gInfiniteAmmo, sizeof(gInfiniteAmmo) },
    { &gLifeleechRnd, sizeof(gLifeleechRnd) },
    { &gAlphaPitchfork, sizeof(gAlphaPitchfork) },
    { &gSonicMode, sizeof(gSonicMode) },
    { &gNukeMode, sizeof(gNukeMode) },
    { &gMatrixMode, sizeof(gMatrixMode) },
};

// A player's settings as the match has them, at fixed sizes.
static void demoPutProfile(nnb_writer_t *w, PROFILE const &p)
{
    NNB_Put32(w, (uint32_t)p.nAutoAim);
    NNB_Put32(w, (uint32_t)p.nWeaponSwitch);
    NNB_Put32(w, (uint32_t)p.bWeaponFastSwitch);
    NNB_Put32(w, (uint32_t)p.skill);
    NNB_Put8(w, (uint8_t)p.nTeamPreference);
    NNB_Put8(w, (uint8_t)p.nColorPreference);
    NNB_Put16(w, (uint16_t)p.nModel);
    NNB_Put32(w, (uint32_t)p.nWeaponHBobbing);
    NNB_PutText(w, p.name, MAXPLAYERNAME);
}

static void demoGetProfile(nnb_reader_t *r, PROFILE *p)
{
    p->nAutoAim = (int)NNB_Get32(r);
    p->nWeaponSwitch = (int)NNB_Get32(r);
    p->bWeaponFastSwitch = (int)NNB_Get32(r);
    p->skill = (int)NNB_Get32(r);
    p->nTeamPreference = (char)NNB_Get8(r);
    p->nColorPreference = (char)NNB_Get8(r);
    p->nModel = (short)NNB_Get16(r);
    p->nWeaponHBobbing = (int)NNB_Get32(r);
    NNB_GetText(r, p->name, MAXPLAYERNAME);
}

// Who plays, and what a state does not hold.
static void demoRoster(nnb_bytes &out)
{
    uint8_t bytes[2048];
    nnb_writer_t w = NNB_Writer(bytes, sizeof(bytes));
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, gPacketMode);
    NNB_Put8(&w, gPacketStartGame.bAsync != 0);
    uint16_t nListed = 0;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        nListed |= 1u << p;
    // Keep existing demos readable. A high bit flags an extended mask
    // when the dedicated server's last player is present.
    bool const wide = (nListed >> kMaxHumanPlayers) != 0;
    NNB_Put8(&w, connecthead | (wide ? 0x80 : 0));
    if (wide)
        NNB_Put16(&w, nListed);
    else
        NNB_Put8(&w, (uint8_t)nListed);
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        demoPutProfile(&w, gProfile[p]);
        demoPutProfile(&w, gProfileNet[p]);
    }
    for (auto const &own : gDemoOwn)
        NNB_PutBytes(&w, own.pData, own.nSize);
    out.assign(bytes, bytes + w.len);
}

enum { kDemoInputBytes = 18 };

struct BlDemoRecord
{
    const char *id() { return G_DemoGameId(); }
    void head(std::string &text)
    {
        G_DemoHead(text);
        text += "pov=" + std::to_string(myconnectindex) + "\n";
    }
    bool mayRerun() { return gNetMode == NETWORK_CLIENT && numplayers > 1 && myconnectindex != connecthead; }
    int32_t tick() { return gNetFifoTail; }
    uint32_t check() { return netDemoCheck(); }
    void inputs(nnb_bytes &out)
    {
        uint8_t bytes[kMaxPlayers * kDemoInputBytes] = {};
        int nLast = 0;
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            GINPUT const &in = gFifoInput[gNetFifoTail&255][p];
            nnb_writer_t w = NNB_Writer(bytes + p * kDemoInputBytes, kDemoInputBytes);
            NNB_Put8(&w, in.syncFlags.byte);
            NNB_Put16(&w, (uint16_t)in.forward);
            NNB_Put32(&w, (uint32_t)in.q16turn);
            NNB_Put16(&w, (uint16_t)in.strafe);
            NNB_Put8(&w, in.buttonFlags.byte);
            NNB_Put16(&w, in.keyFlags.word);
            NNB_Put8(&w, in.useFlags.byte);
            NNB_Put8(&w, in.newWeapon);
            NNB_Put32(&w, (uint32_t)in.q16mlook);
            nLast = max(nLast, p + 1);
        }
        out.assign(bytes, bytes + nLast * kDemoInputBytes);
    }
    void roster(nnb_bytes &out) { demoRoster(out); }
    void level(std::string &file, std::string &title)
    {
        file = NNB_DemoBaseName(gGameOptions.zLevelName);
        if (!NNB_DemoEndsWith(file.c_str(), ".map"))
            file += ".map";
        char const *const pzTitle = levelGetTitle();
        title = pzTitle && pzTitle[0] ? pzTitle : file;
    }
    uint8_t *state(int32_t *size) { return netDemoState(size); }
    bool anybody()
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            if (gPlayer[p].pSprite && !playerIsSpectator(p))
                return true;
        return false;
    }
    const char *gamegroup() { return "BLOOD.RFF"; }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

void BL_DemoTickBegin(void)
{
    s_demoTick = false;
    if (BL_DemoWatching() || gDemo.bPlaying || (!g_nnbDemoRecord[0] && !NNB_SpectatorHosting() && !NNB_DemoRecording(&s_demoRec)))
        return;
    if (gGameOptions.nGameType == kGameTypeSinglePlayer)
    {
        // A game of one player stands still while it is paused, in the menu
        // and in the console: nothing to watch.
        bool const bPause = gPlayer[myconnectindex].input.keyFlags.pause || gFifoInput[gNetFifoTail&255][myconnectindex].keyFlags.pause;
        if (gPaused != bPause || gEndGameMgr.at0 || gGameMenuMgr.m_bActive || (osd->flags & OSD_DRAW) == OSD_DRAW)
        {
            if (!g_nnbDemoRecord[0])
                BL_DemoStop();
            NNB_DemoRecCut(&s_demoRec);
            return;
        }
        if (numplayers == 1)
            playerTakeSettings(&gProfile[myconnectindex]);  // (as the tick itself does: the demo has them from its start)
    }
    BlDemoRecord g;
    NNB_DemoRecTick(&s_demoRec, g, kTicsPerSec);
    s_demoTick = NNB_SpectatorHosting() || NNB_DemoRecording(&s_demoRec);
    if (s_demoTick)
        NNB_DemoRecInputs(&s_demoRec, g);
}

void BL_DemoTickEnd(void)
{
    BlDemoRecord g;
    if (s_demoTick)
        NNB_DemoRecTickEnd(&s_demoRec, g);
    s_demoTick = false;
}

void BL_DemoCut(void) { NNB_DemoRecCut(&s_demoRec); }
void BL_DemoNewCount(void) { NNB_DemoRecNewCount(&s_demoRec); }

void BL_DemoStop(void)
{
    BlDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecStop(&s_demoRec, g);
}

// ---------------------------------------------------------------------------
// Watching.
// ---------------------------------------------------------------------------
struct BlDemoWatch
{
    int nPov = -1;
    // This computer's own, put back at the end.
    int nZeroPing = 0;
    bool bPrediction = true;
    PACKETMODE nPacketMode;
    PKT_STARTGAME startGame;
    PROFILE myProfile, myProfileNet;
    std::vector<EPISODEINFO> episodes;
    int nEpisodes = 0;
    nnb_bytes own;

    const char *begin(nnb_demoread_t &in)
    {
        BlDemoRecord rec;
        if (NNB_DemoHeadGet(in.head, "game") != rec.id())
            return "it is of another game";
        BL_DemoStop();
        if (gDemo.bPlaying || gDemo.bRecording)
            gDemo.Close();
        nPov = atoi(NNB_DemoHeadGet(in.head, "pov").c_str());
        nZeroPing = g_nnbZeroPing;
        bPrediction = gPrediction;
        nPacketMode = gPacketMode;
        startGame = gPacketStartGame;
        myProfile = gProfile[0];
        myProfileNet = gProfileNet[0];
        own.clear();
        episodes.assign(gEpisodeInfo, gEpisodeInfo + kMaxEpisodes);    // (a demo's user map is added to them)
        nEpisodes = gEpisodeCount;
        for (auto const &o : gDemoOwn)
            own.insert(own.end(), (uint8_t *)o.pData, (uint8_t *)o.pData + o.nSize);
        g_nnbZeroPing = 0;
        gPrediction = false;
        ready2send = 0;
        gGameMenuMgr.Deactivate();
        gInputMode = INPUT_MODE_0;
        gEndGameMgr.at0 = 0;
        gPaused = 0;
        gViewMode = 3;
        gViewPos = VIEWPOS_0;
        viewResizeView(gViewSize);
        forget();
        return nullptr;
    }

    static void forget(void)            // the words on the screen
    {
        gGameMessageMgr.Clear();
        viewSetErrorMessage("");
    }

    bool roster(const uint8_t *data, int32_t size)
    {
        nnb_reader_t r = NNB_Reader(data, size);
        int const count = NNB_Get8(&r);
        gPacketMode = (PACKETMODE)NNB_Get8(&r);
        gPacketStartGame.bAsync = NNB_Get8(&r);
        int const flags = NNB_Get8(&r);
        int const head = flags & 0x7f;
        uint16_t const nListed = flags & 0x80 ? NNB_Get16(&r) : NNB_Get8(&r);
        if (!NNB_DemoRosterValid(count, head, nListed, kMaxPlayers))
            return false;
        connecthead = head;
        numplayers = count;
        int nLast = -1;
        for (int p = 0; p < kMaxPlayers; p++)
        {
            connectpoint2[p] = -1;
            if (!(nListed & (1u << p)))
                continue;
            if (nLast >= 0)
                connectpoint2[nLast] = p;
            nLast = p;
            demoGetProfile(&r, &gProfile[p]);
            demoGetProfile(&r, &gProfileNet[p]);
        }
        for (auto const &o : gDemoOwn)
            NNB_GetBytes(&r, o.pData, o.nSize);
        if (!r.ok || NNB_ReadLeft(&r))
            return false;
        view();
        return true;
    }

    static bool playing(int nPlayer)
    {
        return netPlayerInGame(nPlayer) && gPlayer[nPlayer].pSprite && !playerIsSpectator(nPlayer);
    }

    // The player watched is this computer's, as far as the game is concerned.
    void view(void)
    {
        int p = nPov;
        if ((unsigned)p >= kMaxPlayers || !playing(p))
            for (p = 0; p < kMaxPlayers && !playing(p); p++) { }
        if (p >= kMaxPlayers)
            p = connecthead;
        myconnectindex = gViewIndex = p;
        gMe = gView = &gPlayer[p];
    }

    // The picture starts from here, not with a glide from somewhere else.
    void still(void)
    {
        viewClearInterpolations();
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            if (gPlayer[p].pSprite)
                viewBackupView(p);
        gScreenTilt = gScreenTiltO = 0;
        if (gMe->pSprite)
            sfxResetListener();
    }

    uint8_t *state(int32_t *size) { return netDemoState(size); }

    const char *load(const uint8_t *state, int32_t size, const char *newLevel)
    {
        if (newLevel && artCrossplayForeignDataCount() > 0)
            G_LoadLevelArt(newLevel);
        const char *const why = netDemoLoad(state, size, newLevel != nullptr);
        if (why)
            return why;
        view();
        still();
        return nullptr;
    }

    void run(const uint8_t *inputs, int32_t size)
    {
        nnb_bytes all(inputs, inputs + size);
        all.resize(kMaxPlayers * kDemoInputBytes, 0);
        nnb_reader_t r = NNB_Reader(all.data(), (int)all.size());
        for (int p = 0; p < kMaxPlayers; p++)
        {
            GINPUT in = {};
            in.syncFlags.byte = NNB_Get8(&r);
            in.forward = (int16_t)NNB_Get16(&r);
            in.q16turn = (fix16_t)NNB_Get32(&r);
            in.strafe = (int16_t)NNB_Get16(&r);
            in.buttonFlags.byte = NNB_Get8(&r);
            in.keyFlags.word = NNB_Get16(&r);
            in.useFlags.byte = NNB_Get8(&r);
            in.newWeapon = NNB_Get8(&r);
            in.q16mlook = (fix16_t)NNB_Get32(&r);
            gFifoInput[gNetFifoTail&255][p] = in;
            gNetFifoHead[p] = gNetFifoTail + 1;
        }
        ProcessFrame();
        // (What follows a level's end, a restart or this player's leaving is in the demo.)
        gStartNewGame = 0;
        gQuitGame = gRestartGame = false;
        gDoQuickSave = 0;
        if (!playing(gViewIndex))
            view();
    }

    uint32_t check() { return netDemoCheck(); }

    void quiet(bool on)
    {
        s_demoQuiet = on;
        if (on)
            return;
        forget();
        ambInit();
        if (gMe->pSprite)
            sfxResetListener();
    }

    void hush()
    {
        sndKillAllSounds();
        sfxKillAllSounds();
        ambKillAll();
    }

    void draw(int32_t smooth)
    {
        s_demoSmooth = smooth;
        totalclock = gFrameClock;
        uint32_t const nSeed = wrandomseed;
        MUSIC_Update();
        if (gView->pSprite)
            viewDrawScreen();
        else
            videoClearScreen(0);        // (nobody is there)
        if (TestBitString(gotpic, 2342))
        {
            FireProcess();
            ClearBitString(gotpic, 2342);
        }
        wrandomseed = nSeed;
    }

    int players(nnb_demoplayer_t *out, int nMax)
    {
        int n = 0;
        for (int p = 0; p < kMaxPlayers && n < nMax; p++)
            if (playing(p))
            {
                out[n].id = p;
                out[n].name = gProfile[p].name[0] ? gProfile[p].name : "PLAYER " + std::to_string(p + 1);
                NNB_DemoPalColour(&out[n], playerColorPalDefault(gPlayer[p].teamIdPal));
                n++;
            }
        return n;
    }
    int watched() { return gViewIndex; }
    void watch(int id)
    {
        nPov = id;
        view();
        still();
    }

    void end()
    {
        s_demoQuiet = false;
        EndLevel();
        uint8_t const *pOwn = own.data();
        for (auto const &o : gDemoOwn)
        {
            memcpy(o.pData, pOwn, o.nSize);
            pOwn += o.nSize;
        }
        std::copy(episodes.begin(), episodes.end(), gEpisodeInfo);
        gEpisodeCount = nEpisodes;
        g_nnbZeroPing = nZeroPing;
        gPrediction = bPrediction;
        gPacketMode = nPacketMode;
        gPacketStartGame = startGame;
        netResetToSinglePlayer();
        gProfile[0] = myProfile;
        gProfileNet[0] = myProfileNet;
        gViewIndex = 0;
        gMe = gView = &gPlayer[0];
        gGameStarted = 0;
        gPaused = 0;
        gStartNewGame = 0;
        netResetState();
        levelSetupOptions(0, 0);
        VanillaModeUpdate();
        forget();
        sndStopSong();
        UpdateDacs(0, true);
    }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

bool BL_PlayDemoFile(void)
{
    if (!g_nnbDemoPlay[0])
        return false;
    std::string const path = g_nnbDemoPlay;
    g_nnbDemoPlay[0] = 0;
    BlDemoWatch g;
    if (const char *const why = NNB_DemoPlay(path.c_str(), g, false))
        LOG_F(ERROR, "The demo %s could not be played: %s.", path.c_str(), why);
    return true;
}
