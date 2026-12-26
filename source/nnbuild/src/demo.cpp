//-------------------------------------------------------------------------
// Demos of Duke Nukem 3D, Ion Fury, NAM and WW2GI: what the recorder, the
// player and the panel every game shares (glue/nnbdemo.h) need of this one.
//-------------------------------------------------------------------------

#include "duke3d.h"
#include "nnbdemo.h"

extern int G_LateJoinSimTick(void);
extern int g_restorePalette;
extern int g_nnbZeroPing;                       // mmulti.cpp
extern int user_quote_time[MAXUSERQUOTES];      // game.cpp
extern const char *G_DemoGameId(void);          // gameselect.cpp
extern void G_DemoHead(std::string &text);

static nnb_demorec_t g_demoRec;

// Who plays, and what a state does not hold: the list of the players, what
// each chose for itself, and the pause. (What a newcomer is told by messages:
// Net_SendPlayerInfoTo, oldnet.cpp.)
static void Demo_Roster(nnb_bytes &out)
{
    uint8_t bytes[2048];
    nnb_writer_t w = NNB_Writer(bytes, sizeof(bytes));
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, networkmode >= 0);
    NNB_Put8(&w, ud.multimode);
    NNB_Put8(&w, ud.pause_on);
    NNB_Put8(&w, g_netServerDedicated);
    NNB_Put8(&w, connecthead);
    uint16_t there = 0, listed = 0;
    for (int p = 0; p < MAXPLAYERS; p++)
        there |= (g_player[p].connected && g_player[p].ps ? 1u : 0u) << p;
    int p;
    TRAVERSE_CONNECT(p)
        listed |= 1u << p;
    NNB_Put16(&w, there);
    NNB_Put16(&w, listed);
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!(there & (1u << p)))
            continue;
        auto const &who = g_player[p];
        NNB_Put8(&w, who.isBot);
        NNB_Put8(&w, who.pcolor);
        NNB_Put8(&w, who.pteam);
        NNB_Put8(&w, who.pskin);
        for (int i = 0; i < 10; i++)
            NNB_Put8(&w, who.wchoice[i]);
        NNB_PutBytes(&w, who.user_name, sizeof(who.user_name));
    }
    out.assign(bytes, bytes + w.len);
}

struct DukeDemoRecord
{
    const char *id() { return G_DemoGameId(); }
    void head(std::string &text)
    {
        G_DemoHead(text);
        text += "pov=" + std::to_string(myconnectindex) + "\n";
        text += std::string("mode=") + (Gametypes[ud.coop].name[0] ? Gametypes[ud.coop].name : "") + "\n";
    }
    bool mayRerun() { return numplayers > 1 && myconnectindex != connecthead; }
    int32_t tick() { return movefifoplc; }
    uint32_t check() { return Net_SyncCheckNow(); }
    void inputs(nnb_bytes &out)
    {
        uint8_t bytes[MAXPLAYERS * (sizeof(input_t) + 4)];
        nnb_writer_t w = NNB_Writer(bytes, sizeof(bytes));
        for (int p = 0; p < MAXPLAYERS; p++)
        {
            input_t const in = g_player[p].connected && g_player[p].ps ? *g_player[p].inputBits : input_t{};
            NNB_Put32(&w, in.bits);
            NNB_Put32(&w, in.extbits);
            NNB_Put16(&w, (uint16_t)in.fvel);
            NNB_Put16(&w, (uint16_t)in.svel);
            NNB_Put32(&w, (uint32_t)in.q16avel);
            NNB_Put32(&w, (uint32_t)in.q16horz);
        }
        // (Slots nobody is in at the end are left out.)
        int len = w.len;
        while (len > 0 && !bytes[len - 1])
            len--;
        out.assign(bytes, bytes + len);
    }
    void roster(nnb_bytes &out) { Demo_Roster(out); }
    void level(std::string &file, std::string &title)
    {
        int const at = ud.volume_number * MAXLEVELS + ud.level_number;
        if (boardfilename[0])
            file = title = NNB_DemoBaseName(boardfilename);
        else if ((unsigned)at < ARRAY_SIZE(g_mapInfo))
        {
            file = g_mapInfo[at].filename ? g_mapInfo[at].filename : "";
            title = g_mapInfo[at].name ? g_mapInfo[at].name : file;
        }
    }
    uint8_t *state(int32_t *size) { return Net_DemoState(size); }
    bool anybody()
    {
        for (int p = 0; p < MAXPLAYERS; p++)
            if (g_player[p].connected && !(g_netServerDedicated && p == connecthead))
                return true;
        return false;
    }
    const char *gamegroup() { return g_grpNamePtr ? g_grpNamePtr : ""; }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

static bool Demo_Recordable(void)
{
    return (ud.gm & MODE_GAME) && (!g_netLateJoiner || g_netLateJoiner == 2);   // (2: it joined a running match)
}

void G_DemoTickBegin(void)
{
    if (!g_nnbDemoRecord[0] && !NNB_SpectatorHosting() && !NNB_DemoRecording(&g_demoRec))
        return;
    DukeDemoRecord g;
    if (NNB_DemoRecording(&g_demoRec) || Demo_Recordable())
        NNB_DemoRecTick(&g_demoRec, g, REALGAMETICSPERSEC);
}

void G_DemoTickInputs(void)
{
    DukeDemoRecord g;
    if (NNB_SpectatorHosting() || NNB_DemoRecording(&g_demoRec))
        NNB_DemoRecInputs(&g_demoRec, g);
}

void G_DemoTickEnd(void)
{
    DukeDemoRecord g;
    if (NNB_DemoRecording(&g_demoRec))
        NNB_DemoRecTickEnd(&g_demoRec, g);
}

// Something other than the players' inputs changes the world (a command of
// the host's, a loaded game): the next tick gets the state of it.
void G_DemoCut(void) { NNB_DemoRecCut(&g_demoRec); }

// The count of ticks starts again.
void G_DemoNewCount(void) { NNB_DemoRecNewCount(&g_demoRec); }

void G_CloseDemoWrite(void)
{
    DukeDemoRecord g;
    if (NNB_DemoRecording(&g_demoRec))
        NNB_DemoRecStop(&g_demoRec, g);
}

// ---------------------------------------------------------------------------
// Watching.
// ---------------------------------------------------------------------------
struct DukeDemoWatch
{
    int rosterPlayers = 1, rosterMode = -1, rosterDedicated = 0;
    int pov = -1;
    int sound = 0;
    int32_t zeroPing = 0;
    int msgDisp = 0;
    playerdata_t mine;                 // this computer's player, as it was
    char myLevel = 0, myVolume = 0;

    static void hold(playerdata_t &to, playerdata_t const &from)
    {
        to.pcolor = from.pcolor;
        to.pteam = from.pteam;
        to.pskin = from.pskin;
        memcpy(to.wchoice, from.wchoice, sizeof(to.wchoice));
        memcpy(to.user_name, from.user_name, sizeof(to.user_name));
    }

    const char *begin(nnb_demoread_t &in)
    {
        std::string const id = NNB_DemoHeadGet(in.head, "game");
        DukeDemoRecord rec;
        if (id != rec.id())
            return "it is of another game";
        G_CloseDemoWrite();
        pov = atoi(NNB_DemoHeadGet(in.head, "pov").c_str());
        sound = ud.config.SoundToggle;
        zeroPing = g_nnbZeroPing;
        g_nnbZeroPing = 0;
        myLevel = ud.m_level_number;
        myVolume = ud.m_volume_number;
        hold(mine, g_player[myconnectindex]);
        for (int p = 0; p < MAXPLAYERS; p++)
            G_MaybeAllocPlayer(p);
        S_StopAllSounds();
        S_ResetAmbience();
        for (int i = 0; i < MAXUSERQUOTES; i++)
            user_quote_time[i] = 0;
        ud.show_help = 0;
        ud.recstat = 0;
        ud.gm = MODE_GAME;
        ready2send = 0;
        CONTROL_BindsEnabled = 0;
        return nullptr;
    }

    bool roster(const uint8_t *data, int32_t size)
    {
        nnb_reader_t r = NNB_Reader(data, size);
        rosterPlayers = NNB_Get8(&r);
        rosterMode = NNB_Get8(&r) ? MMULTI_MODE_MS : -1;
        int const mode = NNB_Get8(&r);
        ud.pause_on = NNB_Get8(&r);
        rosterDedicated = NNB_Get8(&r);
        int const head = NNB_Get8(&r);
        uint16_t const there = NNB_Get16(&r), listed = NNB_Get16(&r);
        if (!NNB_DemoRosterValid(rosterPlayers, head, listed, MAXPLAYERS) || mode < 1 || mode > MAXPLAYERS)
            return false;
        connecthead = head;
        ud.multimode = mode;
        int last = -1;
        for (int p = 0; p < MAXPLAYERS; p++)
        {
            connectpoint2[p] = -1;
            if (listed & (1u << p))
            {
                if (last >= 0)
                    connectpoint2[last] = p;
                last = p;
            }
            auto &who = g_player[p];
            who.connected = (there >> p) & 1;
            who.isBot = 0;
            if (!who.connected)
                continue;
            who.isBot = NNB_Get8(&r);
            who.pcolor = NNB_Get8(&r);
            who.pteam = NNB_Get8(&r);
            who.pskin = NNB_Get8(&r);
            for (int i = 0; i < 10; i++)
                who.wchoice[i] = NNB_Get8(&r);
            for (size_t i = 0; i < sizeof(who.user_name); i++)
                who.user_name[i] = (char)NNB_Get8(&r);
            who.user_name[sizeof(who.user_name) - 1] = 0;
        }
        g_netServerDedicated = rosterDedicated;
        if (!r.ok || NNB_ReadLeft(&r))
            return false;
        view();
        return true;
    }

    // The player watched is this computer's, as far as the game is concerned:
    // it hears and reads what that player did.
    void view(void)
    {
        auto const playing = [](int p) { return (unsigned)p < MAXPLAYERS && g_player[p].connected && !(g_netServerDedicated && p == connecthead); };
        int p = pov;
        if (!playing(p))
            for (p = 0; p < MAXPLAYERS && !playing(p); p++) { }
        if (p >= MAXPLAYERS)
            p = connecthead;
        myconnectindex = screenpeek = p;
    }

    uint8_t *state(int32_t *size) { return Net_DemoState(size); }

    const char *load(const uint8_t *state, int32_t size, bool newLevel)
    {
        int const music = ud.config.MusicToggle;
        const char *const why = Net_DemoLoad(state, size, newLevel);
        Net_ForgetFuryDraw();
        ud.config.MusicToggle = music;
        ud.gm = MODE_GAME;
        view();
        if (!why)
            P_UpdateScreenPal(g_player[screenpeek].ps);
        if (newLevel && movefifoplc > REALGAMETICSPERSEC)
            g_levelTextTime = 0;       // (the level's name is said where it begins)
        g_restorePalette = 1;
        pub = pus = NUMPAGES;
        return why;
    }

    void run(const uint8_t *inputs, int32_t size)
    {
        nnb_bytes all(inputs, inputs + size);
        all.resize(MAXPLAYERS * 20, 0);
        nnb_reader_t r = NNB_Reader(all.data(), (int)all.size());
        for (int p = 0; p < MAXPLAYERS; p++)
        {
            input_t in;
            in.bits = NNB_Get32(&r);
            in.extbits = NNB_Get32(&r);
            in.fvel = (int16_t)NNB_Get16(&r);
            in.svel = (int16_t)NNB_Get16(&r);
            in.q16avel = (fix16_t)NNB_Get32(&r);
            in.q16horz = (fix16_t)NNB_Get32(&r);
            inputfifo[movefifoplc & (MOVEFIFOSIZ - 1)][p] = in;
            g_player[p].movefifoend = movefifoplc + 1;
        }
        // The game logic finds the match as it was played: scripts ask how many
        // play. The drawing finds no network.
        numplayers = rosterPlayers;
        networkmode = rosterMode;
        ready2send = 1;
        ud.gm = MODE_GAME;
        G_LateJoinSimTick();
        ready2send = 0;
        numplayers = 1;
        networkmode = -1;
        ud.gm = MODE_GAME;
        if (!g_player[screenpeek].connected)
            view();
    }

    uint32_t check()
    {
        return Net_SyncCheckNow();
    }

    void quiet(bool on)
    {
        ud.config.SoundToggle = on ? 0 : sound;
        if (!on)
            for (int i = 0; i < MAXUSERQUOTES; i++)
                user_quote_time[i] = 0;
    }

    void hush()
    {
        S_StopAllSounds();
        S_ResetAmbience();
    }

    void draw(int32_t smooth)
    {
        totalclock = lockclock + (int)(((int64_t)TICSPERFRAME * smooth) >> 16);
        ototalclock = lockclock;
        if (ud.statusbarmode == 1 && (ud.statusbarscale == 100 || !videoGetRenderMode()))
        {
            ud.statusbarmode = 0;
            G_UpdateScreenArea();
        }
        int32_t const seed = randomseed;
        randomseed_t const random = g_random;
        short const globalRandom = g_globalRandom;
        pub = pus = NUMPAGES;
        Net_BeginWatchDraw(screenpeek);     // (what it writes does not reach the game)
        G_DrawRooms(screenpeek, smooth);
        if (videoGetRenderMode() >= REND_POLYMOST)
            G_DrawBackground();
        G_DisplayRest(smooth);
        Net_EndWatchDraw();
        randomseed = seed;
        g_random = random;
        g_globalRandom = globalRandom;
        S_Update();
    }

    int players(nnb_demoplayer_t *out, int max)
    {
        int n = 0;
        for (int p = 0; p < MAXPLAYERS && n < max; p++)
            if (g_player[p].connected && g_player[p].ps && !(g_netServerDedicated && p == connecthead))
            {
                out[n].id = p;
                out[n].name = g_player[p].user_name[0] ? g_player[p].user_name : "PLAYER " + std::to_string(p + 1);
                NNB_DemoPalColour(&out[n], g_player[p].ps->palookup);
                n++;
            }
        return n;
    }
    int watched() { return screenpeek; }
    void watch(int id)
    {
        pov = id;
        view();
        P_UpdateScreenPal(g_player[screenpeek].ps);
        g_restorePalette = 1;
        G_UpdateScreenArea();
    }

    void end()
    {
        S_StopAllSounds();
        S_ResetAmbience();
        ud.config.SoundToggle = sound;
        g_nnbZeroPing = zeroPing;
        numplayers = 1;
        networkmode = -1;
        ud.multimode = 1;
        ud.pause_on = 0;
        g_netServerDedicated = 0;
        myconnectindex = connecthead = screenpeek = 0;
        for (int p = 0; p < MAXPLAYERS; p++)
        {
            connectpoint2[p] = -1;
            g_player[p].connected = p == 0;
            g_player[p].isBot = 0;
        }
        hold(g_player[0], mine);
        ud.m_level_number = myLevel;
        ud.m_volume_number = myVolume;
        boardfilename[0] = 0;
        for (int i = 0; i < MAXUSERQUOTES; i++)
            user_quote_time[i] = 0;
        Net_ClearFIFO();
        ready2send = 0;
        ud.recstat = 0;
        ud.gm = MODE_MENU;
        ChangeToMenu(0);
        CONTROL_BindsEnabled = 1;
        S_PlayLevelMusicOrNothing(MUS_INTRO);
    }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

// Plays the demo asked for (g_nnbDemoPlay), in the title screen's place.
// Returns whether one was asked for.
bool G_PlayDemoFile(void)
{
    if (!g_nnbDemoPlay[0])
        return false;
    std::string const path = g_nnbDemoPlay;
    g_nnbDemoPlay[0] = 0;
    DukeDemoWatch g;
    if (const char *const why = NNB_DemoPlay(path.c_str(), g))
    {
        LOG_F(ERROR, "The demo %s could not be played: %s.", path.c_str(), why);
        Bsnprintf(g_joinErrorMsg, sizeof(g_joinErrorMsg), "Demo: %s.", why);
    }
    return true;
}
