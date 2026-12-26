//-------------------------------------------------------------------------
// Demos of Shadow Warrior: what the recorder, the player and the panel every
// game shares (glue/nnbdemo.h) need of this one.
//-------------------------------------------------------------------------
// (The demos of 1997 held the players' inputs alone and played with the game
// they were made with; they are not read.)

#include "build.h"
#include "baselayer.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "common_game.h"
#include "tags.h"
#include "player.h"
#include "menus.h"
#include "network.h"
#include "latejoin.h"
#include "text.h"
#include "pal.h"
#include "demo.h"
#include "nnbdemo.h"

extern SWBOOL NetBroadcastMode, QuitFlag, ExitLevel, FinishedLevel, PredictionOn, UsingMenus, InMenuLevel, NewGame, InGame;
extern SWBOOL PanelUpdateMode, InputMode, HelpInputMode, BorderAdjust, ReloadPrompt;
extern char UserMapName[80], LevelName[];
extern short PlayingLevel;      // (Level is the next one already once that is chosen)
extern short user_quote_time[];
extern int g_nnbZeroPing;                       // mmulti.cpp
extern const char *G_DemoGameId(void);          // gameselect.cpp
extern void G_DemoHead(std::string &text);
extern uint32_t SW_SyncCheckNow(void);          // sync.cpp
extern int SW_CrossplayPlayerSkinGet(int pnum); // game.cpp
extern void SW_CrossplayPlayerSkinPut(int pnum, int value);
extern void StopFX(void), StopSound(void), Terminate3DSounds(void), StartAmbientSound(void), TerminateLevel(void);
extern void DoPlayerDivePalette(PLAYERp pp), DoPlayerNightVisionPalette(PLAYERp pp);
extern void ResetPalette(PLAYERp pp);

static nnb_demorec_t s_demoRec;
static bool s_demoTick;         // the tick being run is recorded
static bool s_demoQuiet;
static int s_demoSmooth = 65536;

int SW_DemoQuiet(void) { return s_demoQuiet; }
int SW_DemoSmooth(void) { return s_demoSmooth; }

// Who plays, and what a state does not hold.
static void Demo_Roster(nnb_bytes &out)
{
    uint8_t bytes[1024];
    nnb_writer_t w = NNB_Writer(bytes, sizeof(bytes));
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, CommEnabled != 0);
    NNB_Put8(&w, NetBroadcastMode != 0);
    NNB_Put8(&w, SW_NetLateJoinEnabled() != 0);
    NNB_Put8(&w, connecthead);
    uint8_t listed = 0;
    short p;
    TRAVERSE_CONNECT(p)
        listed |= 1u << p;
    NNB_Put8(&w, listed);
    TRAVERSE_CONNECT(p)
    {
        NNB_Put16(&w, (uint16_t)SW_CrossplayPlayerSkinGet(p));
        NNB_PutText(&w, Player[p].PlayerName, MAXPLAYERNAMELENGTH);
    }
    out.assign(bytes, bytes + w.len);
}

#define DEMO_INPUT_BYTES 24

struct SwDemoRecord
{
    const char *id() { return G_DemoGameId(); }
    void head(std::string &text)
    {
        G_DemoHead(text);
        text += "pov=" + std::to_string(myconnectindex) + "\n";
    }
    bool mayRerun() { return CommEnabled && numplayers > 1 && myconnectindex != connecthead; }
    int32_t tick() { return (int32_t)movefifoplc; }
    uint32_t check() { return SW_SyncCheckNow(); }
    void inputs(nnb_bytes &out)
    {
        uint8_t bytes[MAX_SW_PLAYERS_REG * DEMO_INPUT_BYTES];
        memset(bytes, 0, sizeof(bytes));
        int last = 0;
        short p;
        TRAVERSE_CONNECT(p)
        {
            SW_PACKET const &in = Player[p].input;
            nnb_writer_t w = NNB_Writer(bytes + p * DEMO_INPUT_BYTES, DEMO_INPUT_BYTES);
            NNB_Put16(&w, (uint16_t)in.vel);
            NNB_Put16(&w, (uint16_t)in.svel);
            NNB_Put32(&w, (uint32_t)in.q16angvel);
            NNB_Put32(&w, (uint32_t)in.q16aimvel);
            NNB_Put32(&w, (uint32_t)in.q16ang);
            NNB_Put32(&w, (uint32_t)in.q16horiz);
            NNB_Put32(&w, (uint32_t)in.bits);
            last = max(last, p + 1);
        }
        out.assign(bytes, bytes + last * DEMO_INPUT_BYTES);
    }
    void roster(nnb_bytes &out) { Demo_Roster(out); }
    void level(std::string &file, std::string &title)
    {
        if (UserMapName[0])
            file = title = NNB_DemoBaseName(UserMapName);
        else
        {
            file = LevelName;
            title = PlayingLevel > 0 && LevelInfo[PlayingLevel].Description ? LevelInfo[PlayingLevel].Description : LevelName;
        }
    }
    uint8_t *state(int32_t *size) { return SW_DemoState(size); }
    bool anybody()
    {
        short p;
        TRAVERSE_CONNECT(p)
            if (!PlayerSpectates(Player + p))
                return true;
        return false;
    }
    const char *gamegroup() { return G_GrpFile(); }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

void SW_DemoTickBegin(void)
{
    s_demoTick = false;
    if (!g_nnbDemoRecord[0] && !NNB_SpectatorHosting() && !NNB_DemoRecording(&s_demoRec))
        return;
    // A game of one player stands still while it is paused: nothing to watch.
    if (GamePaused && !ReloadPrompt && !CommEnabled)
    {
        if (!g_nnbDemoRecord[0])
            SW_DemoStop();
        NNB_DemoRecCut(&s_demoRec);
        return;
    }
    SwDemoRecord g;
    NNB_DemoRecTick(&s_demoRec, g, 120 / synctics);
    s_demoTick = NNB_SpectatorHosting() || NNB_DemoRecording(&s_demoRec);
}

void SW_DemoTickInputs(void)
{
    SwDemoRecord g;
    if (s_demoTick)
        NNB_DemoRecInputs(&s_demoRec, g);
}

void SW_DemoTickEnd(void)
{
    SwDemoRecord g;
    if (s_demoTick)
        NNB_DemoRecTickEnd(&s_demoRec, g);
    s_demoTick = false;
}

void SW_DemoCut(void) { NNB_DemoRecCut(&s_demoRec); }
void SW_DemoNewCount(void) { NNB_DemoRecNewCount(&s_demoRec); }

void SW_DemoStop(void)
{
    SwDemoRecord g;
    if (NNB_DemoRecording(&s_demoRec))
        NNB_DemoRecStop(&s_demoRec, g);
}

// ---------------------------------------------------------------------------
// Watching.
// ---------------------------------------------------------------------------
struct SwDemoWatch
{
    int pov = -1;
    int lateJoin = 0, zeroPing = 0;
    SWBOOL predictionOn = FALSE, broadcast = FALSE;
    gNET rules;
    char myName[MAXPLAYERNAMELENGTH] = "";

    const char *begin(nnb_demoread_t &in)
    {
        SwDemoRecord rec;
        if (NNB_DemoHeadGet(in.head, "game") != rec.id())
            return "it is of another game";
        SW_DemoStop();
        pov = atoi(NNB_DemoHeadGet(in.head, "pov").c_str());
        lateJoin = SW_NetLateJoinEnabled();
        predictionOn = PredictionOn;
        broadcast = NetBroadcastMode;
        zeroPing = g_nnbZeroPing;
        rules = gNet;
        Bstrncpyz(myName, Player[0].PlayerName, sizeof(myName));
        PredictionOn = FALSE;
        g_nnbZeroPing = 0;
        ready2send = 0;
        UsingMenus = InMenuLevel = HelpInputMode = InputMode = FALSE;
        PanelUpdateMode = TRUE;
        GamePaused = FALSE;
        ReloadPrompt = FALSE;
        QuitFlag = ExitLevel = FALSE;
        BorderAdjust = TRUE;
        forget();
        return nullptr;
    }

    static void forget(void)            // the words on the screen
    {
        for (int i = 0; i < MAXUSERQUOTES; i++)
            user_quote_time[i] = 0;
    }

    bool roster(const uint8_t *data, int32_t size)
    {
        nnb_reader_t r = NNB_Reader(data, size);
        int const count = NNB_Get8(&r);
        CommEnabled = NNB_Get8(&r);
        NetBroadcastMode = NNB_Get8(&r);
        SW_NetSetLateJoin(NNB_Get8(&r));
        int const head = NNB_Get8(&r);
        uint8_t const listed = NNB_Get8(&r);
        if (!NNB_DemoRosterValid(count, head, listed, MAX_SW_PLAYERS_REG))
            return false;
        connecthead = head;
        numplayers = count;
        int last = -1;
        CommPlayers = 0;
        for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
        {
            connectpoint2[p] = -1;
            if (!(listed & (1u << p)))
                continue;
            if (last >= 0)
                connectpoint2[last] = p;
            last = p;
            CommPlayers++;
            SW_CrossplayPlayerSkinPut(p, (int16_t)NNB_Get16(&r));
            NNB_GetText(&r, Player[p].PlayerName, MAXPLAYERNAMELENGTH);
        }
        if (!r.ok || NNB_ReadLeft(&r))
            return false;
        view();
        return true;
    }

    static bool playing(int pnum)
    {
        short p;
        TRAVERSE_CONNECT(p)
            if (p == pnum)
                return !PlayerSpectates(Player + p);
        return false;
    }

    // The player watched is this computer's, as far as the game is concerned.
    void view(void)
    {
        int p = pov;
        if (!playing(p))
            for (p = 0; p < MAX_SW_PLAYERS_REG && !playing(p); p++) { }
        if (p >= MAX_SW_PLAYERS_REG)
            p = connecthead;
        myconnectindex = screenpeek = p;
    }

    void palette(void)
    {
        PLAYERp const pp = Player + screenpeek;
        pp->FadeAmt = 0;
        ResetPalette(pp);
        DoPlayerDivePalette(pp);
        DoPlayerNightVisionPalette(pp);
        SetRedrawScreen(pp);
    }

    uint8_t *state(int32_t *size) { return SW_DemoState(size); }

    const char *load(const uint8_t *state, int32_t size, bool newLevel)
    {
        const char *const why = SW_DemoLoad(state, size, newLevel);
        if (why)
            return why;
        view();
        palette();
        return nullptr;
    }

    void run(const uint8_t *inputs, int32_t size)
    {
        nnb_bytes all(inputs, inputs + size);
        all.resize(MAX_SW_PLAYERS_REG * DEMO_INPUT_BYTES, 0);
        nnb_reader_t r = NNB_Reader(all.data(), (int)all.size());
        for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
        {
            SW_PACKET in;
            in.vel = (int16_t)NNB_Get16(&r);
            in.svel = (int16_t)NNB_Get16(&r);
            in.q16angvel = (fix16_t)NNB_Get32(&r);
            in.q16aimvel = (fix16_t)NNB_Get32(&r);
            in.q16ang = (fix16_t)NNB_Get32(&r);
            in.q16horiz = (fix16_t)NNB_Get32(&r);
            in.bits = (int32_t)NNB_Get32(&r);
            Player[p].inputfifo[movefifoplc & (MOVEFIFOSIZ - 1)] = in;
            Player[p].movefifoend = movefifoplc + 1;
        }
        domovethings();
        // (What follows a level's end, or this player's leaving, is in the demo.)
        ExitLevel = FinishedLevel = QuitFlag = FALSE;
        if (!playing(screenpeek))
        {
            view();
            palette();
        }
    }

    uint32_t check() { return SW_SyncCheckNow(); }

    void quiet(bool on)
    {
        s_demoQuiet = on;
        if (!on)
        {
            forget();
            if (gs.Ambient)
                StartAmbientSound();
        }
    }

    void hush()
    {
        StopFX();
        Terminate3DSounds();
    }

    void draw(int32_t smooth)
    {
        s_demoSmooth = smooth;
        totalclock = ototalclock = totalsynctics;
        int32_t const seed = randomseed;
        if (Player[screenpeek].PlayerSprite >= 0 && Player[screenpeek].SpriteP)
            drawscreen(Player + screenpeek);
        else
            videoClearViewableArea(0);      // (nobody is there)
        randomseed = seed;
    }

    int players(nnb_demoplayer_t *out, int max)
    {
        int n = 0;
        for (int p = 0; p < MAX_SW_PLAYERS_REG && n < max; p++)
            if (playing(p))
            {
                out[n].id = p;
                out[n].name = Player[p].PlayerName[0] ? Player[p].PlayerName : "PLAYER " + std::to_string(p + 1);
                NNB_DemoPalColour(&out[n], PALETTE_PLAYER0 + Player[p].TeamColor);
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
    }

    void end()
    {
        s_demoQuiet = false;
        hush();
        SW_DemoEndLevel();
        PredictionOn = predictionOn;
        NetBroadcastMode = broadcast;
        g_nnbZeroPing = zeroPing;
        SW_NetSetLateJoin(lateJoin);
        gNet = rules;
        CommEnabled = FALSE;
        numplayers = 1;
        CommPlayers = 1;
        myconnectindex = connecthead = screenpeek = 0;
        for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
            connectpoint2[p] = -1;
        Bstrncpyz(Player[0].PlayerName, myName, sizeof(Player[0].PlayerName));
        UserMapName[0] = 0;
        Level = 1;
        GamePaused = FALSE;
        ExitLevel = FinishedLevel = FALSE;
        NewGame = TRUE;
        forget();
        ResetPalette(Player);
    }
    void say(const char *text) { LOG_F(INFO, "%s", text); }
};

bool SW_PlayDemoFile(void)
{
    if (!g_nnbDemoPlay[0])
        return false;
    std::string const path = g_nnbDemoPlay;
    g_nnbDemoPlay[0] = 0;
    SwDemoWatch g;
    if (const char *const why = NNB_DemoPlay(path.c_str(), g))
        LOG_F(ERROR, "The demo %s could not be played: %s.", path.c_str(), why);
    return true;
}
