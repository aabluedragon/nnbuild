//-------------------------------------------------------------------------
// Demos of Redneck Rampage and Rides Again: what the recorder, the player and
// the panel every game shares (glue/nnbdemo.h) need of this one.
//-------------------------------------------------------------------------

#include "duke3d.h"
#include "menus.h"
#include "savegame.h"
#include "screens.h"
#include "demo.h"
#include "matchdemo.h"
#include "nnbpacket.h"
#include "nnbdemo.h"

extern int g_nnbZeroPing;                       // mmulti.cpp
extern const char *G_DemoGameId(void);          // gameselect.cpp
extern void G_DemoHead(std::string &text);
extern int32_t user_quote_time[MAXUSERQUOTES];  // game.cpp
extern int32_t g_levelTextTime;

static nnb_demorec_t s_demoRec;
static bool s_demoQuiet;
static int s_demoSmooth = 65536;

bool RR_DemoQuiet(void) { return s_demoQuiet; }
int RR_DemoSmooth(void) { return ud.pause_on ? 65536 : s_demoSmooth; }

// Settings and cheats of this computer the game's logic reads and a state does
// not hold. Alone they are this player's own.
static const struct { void *data; int size; } s_demoOwn[] = {
    { &ud.noclip, sizeof(ud.noclip) },
    { &ud.cashman, sizeof(ud.cashman) },
    { &ud.lockout, sizeof(ud.lockout) },
    { &ud.camera_time, sizeof(ud.camera_time) },
    { &g_noEnemies, sizeof(g_noEnemies) },
    { &g_thunderOn, sizeof(g_thunderOn) },
    { &g_netHostSpectates, sizeof(g_netHostSpectates) },
    { &g_netAsyncMode, sizeof(g_netAsyncMode) },
};

// Who plays, and what a state does not hold.
static void Demo_Roster(nnb_bytes &out)
{
    uint8_t bytes[1024];
    nnb_writer_t w = NNB_Writer(bytes, sizeof(bytes));
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, ud.multimode);
    NNB_Put8(&w, g_netServer != NULL || (g_netClient != NULL && numplayers > 1));
    uint32_t listed = 0;
    for (int TRAVERSE_CONNECT(p))
        listed |= 1u << p;
    // Keep existing demos readable. A high bit flags an extended mask
    // when the dedicated server's last player is present.
    bool const wide = (listed >> MAXPLAYERS) != 0;
    NNB_Put8(&w, connecthead | (wide ? 0x80 : 0));
    if (wide)
        NNB_Put32(&w, listed);
    else
        NNB_Put16(&w, (uint16_t)listed);
    for (int TRAVERSE_CONNECT(p))
    {
        auto const &who = g_player[p];
        NNB_Put8(&w, who.pcolor);
        NNB_Put8(&w, who.pteam);
        NNB_PutBytes(&w, who.wchoice, MAX_WEAPONS);
        NNB_PutBytes(&w, who.user_name, sizeof(who.user_name));
    }
    for (auto const &own : s_demoOwn)
        NNB_PutBytes(&w, own.data, own.size);
    out.assign(bytes, bytes + w.len);
}

enum { DEMO_INPUT_BYTES = 18 };

struct RrDemoRecord
{
    const char *id() { return G_DemoGameId(); }
    void head(std::string &text)
    {
        G_DemoHead(text);
        text += "pov=" + std::to_string(myconnectindex) + "\n";
    }
    bool mayRerun() { return numplayers > 1 && myconnectindex != connecthead; }
    int32_t tick() { return movefifoplc; }
    uint32_t check() { return Net_DemoCheck(); }
    void inputs(nnb_bytes &out)
    {
        uint8_t bytes[NNB_MAX_SLOTS * DEMO_INPUT_BYTES] = {};
        int last = 0;
        for (int TRAVERSE_CONNECT(p))
        {
            input_t const &in = *g_player[p].inputBits;
            nnb_writer_t w = NNB_Writer(bytes + p * DEMO_INPUT_BYTES, DEMO_INPUT_BYTES);
            NNB_Put32(&w, in.bits);
            NNB_Put16(&w, (uint16_t)in.fvel);
            NNB_Put16(&w, (uint16_t)in.svel);
            NNB_Put32(&w, (uint32_t)in.q16avel);
            NNB_Put32(&w, (uint32_t)in.q16horz);
            NNB_Put8(&w, (uint8_t)in.extbits);
            NNB_Put8(&w, in.rewind);
            last = max(last, p + 1);
        }
        out.assign(bytes, bytes + last * DEMO_INPUT_BYTES);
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
    bool anybody() { return P_FirstPlayingPlayer() >= 0; }
    const char *gamegroup() { return g_grpNamePtr ? g_grpNamePtr : ""; }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

void RR_DemoTickBegin(void)
{
    if (RR_DemoWatching() || DEER || ud.recstat == 2 || (!g_nnbDemoRecord[0] && !NNB_SpectatorHosting() && !NNB_DemoRecording(&s_demoRec)))
        return;
    RrDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec) || (g_player[myconnectindex].ps->gm & MODE_GAME))
        NNB_DemoRecTick(&s_demoRec, g, REALGAMETICSPERSEC);
}

void RR_DemoTickInputs(void)
{
    RrDemoRecord g;
    if (NNB_SpectatorHosting() || NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecInputs(&s_demoRec, g);
}

void RR_DemoTickEnd(void)
{
    RrDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecTickEnd(&s_demoRec, g);
}

void RR_DemoCut(void) { NNB_DemoRecCut(&s_demoRec); }
void RR_DemoNewCount(void) { NNB_DemoRecNewCount(&s_demoRec); }

void RR_DemoStop(void)
{
    RrDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecStop(&s_demoRec, g);
}

void RR_DemoToggle(void)
{
    Bstrcpy(g_nnbDemoRecord, g_nnbDemoRecord[0] ? "" : "auto");
    Bsnprintf(apStrings[QUOTE_RESERVED4], MAXQUOTELEN, "DEMO RECORDING %s", g_nnbDemoRecord[0] ? "ON" : "OFF");
    P_DoQuote(QUOTE_RESERVED4, g_player[myconnectindex].ps);
}

// ---------------------------------------------------------------------------
// Watching.
// ---------------------------------------------------------------------------
struct RrDemoWatch
{
    int pov = -1;
    int me = 0;                        // whose computer recorded it: the game's logic ran with this one as its own
    int rosterPlayers = 1;
    bool rosterHost = false;
    bool loaded = false;               // there is a level
    // This computer's own, put back at the end.
    int zeroPing = 0;
    nnb_bytes own;
    char myName[sizeof(g_player[0].user_name)];
    uint8_t myColor, myTeam, myChoice[MAX_WEAPONS];
    int myLevel, myVolume, mySkill;
    char myMusicToggle;

    const char *begin(nnb_demoread_t &in)
    {
        RrDemoRecord rec;
        if (NNB_DemoHeadGet(in.head, "game") != rec.id())
            return "it is of another game";
        RR_DemoStop();
        pov = me = clamp(atoi(NNB_DemoHeadGet(in.head, "pov").c_str()), 0, NNB_MAX_SLOTS - 1);
        zeroPing = g_nnbZeroPing;
        g_nnbZeroPing = 0;
        own.clear();
        for (auto const &o : s_demoOwn)
            own.insert(own.end(), (uint8_t *)o.data, (uint8_t *)o.data + o.size);
        Bmemcpy(myName, g_player[0].user_name, sizeof(myName));
        myColor = g_player[0].pcolor;
        myTeam = g_player[0].pteam;
        Bmemcpy(myChoice, g_player[0].wchoice, MAX_WEAPONS);
        myLevel = ud.m_level_number;
        myVolume = ud.m_volume_number;
        mySkill = ud.m_player_skill;
        myMusicToggle = ud.config.MusicToggle;
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
            G_MaybeAllocPlayer(p);
        hush();
        forget();
        Menu_Close(myconnectindex);
        ud.recstat = 0;
        ud.show_help = 0;
        ud.overhead_on = 0;
        ud.scrollmode = 0;
        ready2send = 0;
        CONTROL_BindsEnabled = 0;
        return nullptr;
    }

    static void forget(void)           // the words on the screen
    {
        for (int i = 0; i < MAXUSERQUOTES; i++)
            user_quote_time[i] = 0;
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
            if (g_player[p].ps)
                g_player[p].ps->fta = 0;
    }

    bool roster(const uint8_t *data, int32_t size)
    {
        nnb_reader_t r = NNB_Reader(data, size);
        rosterPlayers = NNB_Get8(&r);
        int const mode = NNB_Get8(&r);
        rosterHost = NNB_Get8(&r) != 0;
        int const flags = NNB_Get8(&r);
        int const head = flags & 0x7f;
        uint32_t const listed = flags & 0x80 ? NNB_Get32(&r) : NNB_Get16(&r);
        if (!NNB_DemoRosterValid(rosterPlayers, head, listed, NNB_MAX_SLOTS) || mode < 1 || mode > NNB_MAX_SLOTS)
            return false;
        connecthead = head;
        ud.multimode = mode;
        int last = -1;
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
        {
            connectpoint2[p] = -1;
            g_player[p].playerquitflag = (listed >> p) & 1;
            if (!(listed & (1u << p)))
                continue;
            if (last >= 0)
                connectpoint2[last] = p;
            last = p;
            auto &who = g_player[p];
            who.pcolor = NNB_Get8(&r);
            who.pteam = NNB_Get8(&r);
            NNB_GetBytes(&r, who.wchoice, MAX_WEAPONS);
            NNB_GetBytes(&r, who.user_name, sizeof(who.user_name));
            who.user_name[sizeof(who.user_name) - 1] = 0;
        }
        for (auto const &o : s_demoOwn)
            NNB_GetBytes(&r, o.data, o.size);
        if (!r.ok || NNB_ReadLeft(&r))
            return false;
        g_mostConcurrentPlayers = last + 1;
        view();
        return true;
    }

    static bool playing(int p)
    {
        return (unsigned)p < NNB_MAX_SLOTS && g_player[p].playerquitflag && g_player[p].ps && !P_Spectates(p);
    }

    // Between two ticks the player watched is this computer's: it hears and
    // reads what that player did.
    void view(void)
    {
        int p = pov;
        if (!playing(p))
            for (p = 0; p < NNB_MAX_SLOTS && !playing(p); p++) { }
        if (p >= NNB_MAX_SLOTS)
            p = connecthead;
        myconnectindex = screenpeek = p;
    }

    void palette(void)
    {
        P_UpdateScreenPal(g_player[screenpeek].ps);
        g_restorePalette = -1;
        pub = pus = NUMPAGES;
    }

    static void playOn(void)
    {
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
            if (g_player[p].ps)
                g_player[p].ps->gm = MODE_GAME;
    }

    uint8_t *state(int32_t *size) { return Net_DemoState(size); }

    const char *load(const uint8_t *state, int32_t size, bool newLevel)
    {
        const char *const why = Net_DemoLoad(state, size, newLevel);
        ready2send = 0;
        if (why)
            return why;
        loaded = true;
        playOn();
        view();
        palette();
        if (newLevel && movefifoplc > REALGAMETICSPERSEC)
            g_levelTextTime = 0;       // (the level's name is said where it begins)
        return nullptr;
    }

    void run(const uint8_t *inputs, int32_t size)
    {
        nnb_bytes all(inputs, inputs + size);
        all.resize(NNB_MAX_SLOTS * DEMO_INPUT_BYTES, 0);
        nnb_reader_t r = NNB_Reader(all.data(), (int)all.size());
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
        {
            input_t in = {};
            in.bits = NNB_Get32(&r);
            in.fvel = (int16_t)NNB_Get16(&r);
            in.svel = (int16_t)NNB_Get16(&r);
            in.q16avel = (fix16_t)NNB_Get32(&r);
            in.q16horz = (fix16_t)NNB_Get32(&r);
            in.extbits = (int8_t)NNB_Get8(&r);
            in.rewind = NNB_Get8(&r);
            inputfifo[movefifoplc & (MOVEFIFOSIZ - 1)][p] = in;
            g_player[p].movefifoend = movefifoplc + 1;
        }
        // The game's logic finds the match as it was played, on the computer
        // that recorded it. The drawing finds no network.
        numplayers = rosterPlayers;
        Net_DemoHost(rosterHost);
        int const viewer = screenpeek;
        myconnectindex = me;
        ready2send = 1;
        G_DoMoveThings();
        ready2send = 0;
        myconnectindex = screenpeek = viewer;
        Net_DemoHost(false);
        numplayers = 1;
        // (What follows a level's end, a restart or this player's leaving is in the demo.)
        playOn();
        if (!playing(screenpeek))
        {
            view();
            palette();
        }
        // The panel's clock is the demo's own.
        totalclock = ototalclock = lockclock;
    }

    uint32_t check() { return Net_DemoCheck(); }

    void quiet(bool on)
    {
        s_demoQuiet = on;
        if (!on)
            forget();
    }

    void hush()
    {
        FX_StopAllSounds();
        S_ClearSoundLocks();
        FX_SetReverb(0);
        FX_SetReverbDelay(0);
        // The sounds of the level's places start again.
        for (int i = loaded ? headspritestat[STAT_FX] : -1; i >= 0; i = nextspritestat[i])
            if (sprite[i].picnum == MUSICANDSFX)
                T1(i) = 0;
    }

    void draw(int32_t smooth)
    {
        s_demoSmooth = smooth;
        totalclock = lockclock + (int)(((int64_t)TICSPERFRAME * smooth) >> 16);
        ototalclock = lockclock;
        int32_t const seed = randomseed;
        pub = pus = NUMPAGES;
        if (playing(screenpeek) && (unsigned)g_player[screenpeek].ps->i < MAXSPRITES)
        {
            G_DrawRooms(screenpeek, smooth);
            if (videoGetRenderMode() >= REND_POLYMOST)
                G_DrawBackground();
            G_DisplayRest(smooth);
        }
        else
            videoClearViewableArea(0);      // (nobody is there)
        randomseed = seed;
        S_Update();
        MUSIC_Update();
    }

    int players(nnb_demoplayer_t *out, int most)
    {
        int n = 0;
        for (int p = 0; p < NNB_MAX_SLOTS && n < most; p++)
            if (playing(p))
            {
                out[n].id = p;
                out[n].name = g_player[p].user_name[0] ? OSD_StripColors(tempbuf, g_player[p].user_name) : ("PLAYER " + std::to_string(p + 1));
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
        palette();
        G_UpdateScreenArea();
    }

    void end()
    {
        s_demoQuiet = false;
        s_demoSmooth = 65536;
        hush();
        g_nnbZeroPing = zeroPing;
        uint8_t const *at = own.data();
        for (auto const &o : s_demoOwn)
        {
            Bmemcpy(o.data, at, o.size);
            at += o.size;
        }
        Net_DemoHost(false);
        numplayers = ud.multimode = g_mostConcurrentPlayers = 1;
        ud.pause_on = 0;
        ud.god = 0;
        ud.eog = 0;
        myconnectindex = connecthead = screenpeek = 0;
        for (int p = 0; p < NNB_MAX_SLOTS; p++)
        {
            connectpoint2[p] = -1;
            g_player[p].playerquitflag = p == 0;
        }
        Bmemcpy(g_player[0].user_name, myName, sizeof(myName));
        g_player[0].pcolor = myColor;
        g_player[0].pteam = myTeam;
        Bmemcpy(g_player[0].wchoice, myChoice, MAX_WEAPONS);
        ud.m_level_number = myLevel;
        ud.m_volume_number = myVolume;
        ud.m_player_skill = mySkill;
        ud.config.MusicToggle = myMusicToggle;
        ud.overhead_on = 0;
        boardfilename[0] = 0;
        artClearMapArt();
        forget();
        G_ClearFIFO();
        ready2send = 0;
        ud.recstat = 0;
        g_player[0].ps->gm = 0;
        P_SetGamePalette(g_player[0].ps, BASEPAL, 1);
        Menu_Open(0);
        Menu_Change(MENU_MAIN);
        CONTROL_BindsEnabled = 1;
        S_PlaySpecialMusicOrNothing(MUS_INTRO);
    }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

bool RR_PlayDemoFile(void)
{
    if (!g_nnbDemoPlay[0])
        return false;
    std::string const path = g_nnbDemoPlay;
    g_nnbDemoPlay[0] = 0;
    RrDemoWatch g;
    if (const char *const why = NNB_DemoPlay(path.c_str(), g, false))
        LOG_F(ERROR, "The demo %s could not be played: %s.", path.c_str(), why);
    return true;
}
