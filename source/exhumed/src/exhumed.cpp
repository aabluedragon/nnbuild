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

#include "compat.h"
#include "baselayer.h"
#include "renderlayer.h"
#include "screenshot.h"
#include "typedefs.h"
#include "common.h"
#include "keyboard.h"
#include "control.h"
#include "engine.h"
#include "exhumed.h"
#include "osdcmds.h"
#include "ramses.h"
#include "anims.h"
#include "map.h"
#include "sequence.h"
#include "movie.h"
#include "names.h"
#include "menu.h"
#include "kexmenu.h"
#include "player.h"
#include "network.h"
#include "nnbjs.h"
#include "nnbnet.h"    // NNBuild: Powerslave multiplayer
#include "netargs.h"  // NNBuild: unified multiplayer command-line flags
#include "input.h"
#include "sound.h"
#include "cd.h"
#include "view.h"
#include "status.h"
#include "config.h"
#include "init.h"
#include "ra.h"
#include "version.h"
#include "timer.h"
#include "runlist.h"
#include "anubis.h"
#include "spider.h"
#include "mummy.h"
#include "fish.h"
#include "lion.h"
#include "move.h"
#include "lavadude.h"
#include "rex.h"
#include "set.h"
#include "queen.h"
#include "roach.h"
#include "wasp.h"
#include "scorp.h"
#include "rat.h"
#include "serial.h"
#include "network.h"
#include "random.h"
#include "items.h"
#include "trigdat.h"
#include "record.h"
#include "matchdemo.h"
#include "light.h"
#include "lighting.h"
#include "grpscan.h"
#include "save.h"
#include <string.h>
#include <cstdio> // for printf
#include <cstdlib>
#include <stdarg.h>
#include <ctype.h>
#include <time.h>
#include <assert.h>
#include "kexbreak.h"
#include "kexinv.h"

#ifdef _WIN32
# include "winbits.h"
#endif /* _WIN32 */

#ifdef __cplusplus
extern "C" {
#endif
    extern const char* s_buildRev;
    extern const char* s_buildTimestamp;
#ifdef __cplusplus
}
#endif

const char* AppProperName = APPNAME;
const char* AppTechnicalName = APPBASENAME;
const char* defaultpk3filename = APPBASENAME ".pk3";

void FinishLevel();
void PrintHelp();

int htimer = 0;

/* these are XORed in the original game executable then XORed back to normal when the game first starts. Here they are normally */
const char *gString[] =
{
    "CINEMAS",
    "THE ANCIENT EGYPTIAN CITY",
    "OF KARNAK HAS BEEN SEIZED",
    "BY UNKNOWN POWERS, AND GREAT",
    "TURMOIL IS SPREADING INTO",
    "NEIGHBORING LANDS, POSING",
    "A GRAVE THREAT TO PLANET",
    "EARTH. MILITANT FORCES FROM",
    "ALL PARTS OF THE GLOBE HAVE",
    "ENTERED THE KARNAK VALLEY,",
    "BUT NONE HAVE RETURNED. THE",
    "ONLY KNOWN INFORMATION",
    "REGARDING THIS CRISIS CAME",
    "FROM A DYING KARNAK VILLAGER",
    "WHO MANAGED TO WANDER OUT OF",
    "THE VALLEY TO SAFETY.",
    "'THEY'VE STOLEN THE GREAT",
    "KING'S MUMMY...', MURMURED",
    "THE DYING VILLAGER, BUT THE",
    "VILLAGER DIED BEFORE HE",
    "COULD SAY MORE. WITH NO",
    "OTHER OPTIONS, WORLD",
    "LEADERS HAVE CHOSEN TO DROP",
    "YOU INTO THE VALLEY VIA",
    "HELICOPTER IN AN ATTEMPT",
    "TO FIND AND DESTROY THE",
    "THREATENING FORCES AND",
    "RESOLVE THE MYSTERY THAT",
    "HAS ENGULFED THIS ONCE",
    "PEACEFUL LAND. FLYING AT",
    "HIGH ALTITUDE TO AVOID",
    "BEING SHOT DOWN LIKE OTHERS",
    "BEFORE YOU, YOUR COPTER",
    "MYSTERIOUSLY EXPLODES IN THE",
    "AIR AS YOU BARELY ESCAPE,",
    "WITH NO POSSIBLE CONTACT",
    "WITH THE OUTSIDE WORLD.",
    "SCARED AS HELL, YOU DESCEND",
    "INTO THE HEART OF KARNAK...",
    "HOME TO THE CELEBRATED",
    "BURIAL CRYPT OF THE GREAT",
    "KING RAMSES.",
    "END",
    "AN EVIL FORCE KNOWN AS THE",
    "KILMAAT HAS BESIEGED THE",
    "SANCTITY OF MY PALACE AND",
    "IS PULLING AT THE VERY",
    "TENDRILS OF MY EXISTENCE.",
    "THESE FORCES INTEND TO",
    "ENSLAVE ME BY REANIMATING",
    "MY PRESERVED CORPSE. I HAVE",
    "PROTECTED MY CORPSE WITH A",
    "GENETIC KEY.  IF YOU ARE",
    "UNSUCCESSFUL I CANNOT",
    "PROTECT CIVILIZATION, AND",
    "CHAOS WILL PREVAIL. I AM",
    "BEING TORN BETWEEN WORLDS",
    "AND THIS INSIDIOUS",
    "EXPERIMENT MUST BE STOPPED.",
    "END",
    "I HAVE HIDDEN A MYSTICAL",
    "GAUNTLET AT EL KAB THAT WILL",
    "CHANNEL MY ENERGY THROUGH",
    "YOUR HANDS. FIND THE",
    "GAUNTLET AND CROSS THE ASWAN",
    "HIGH DAM TO DEFEAT THE EVIL",
    "BEAST SET.",
    "END",
    "SET WAS A FORMIDABLE FOE.",
    "NO MORTAL HAS EVEN CONQUERED",
    "THEIR OWN FEAR, MUCH LESS",
    "ENTERED MORTAL BATTLE AND",
    "TAKEN HIS LIFE.",
    "END",
    "YOU'VE MADE IT HALFWAY TOWARD",
    "FULLFILLING YOUR DESTINY.",
    "THE KILMAAT ARE GROWING",
    "RESTLESS WITH YOUR PROGRESS.",
    "SEEK OUT A TEMPLE IN THIS",
    "CITADEL WHERE I WILL PROVIDE",
    "MORE INFORMATION",
    "END",
    "THE KILMAAT RACE HAS",
    "CONTINUED THEIR MONSTEROUS",
    "ANIMAL-HUMAN EXPERIMENTS IN",
    "AN EFFORT TO SOLVE THE KEY OF",
    "ANIMATING MY CORPSE. THE",
    "VICTORY DEFEATING SET DIDN'T",
    "SLOW YOU DOWN AS MUCH AS",
    "THEY HAD PLANNED. THEY ARE",
    "ACTIVELY ROBBING A SLAVE",
    "GIRL OF HER LIFE TO CREATE",
    "ANOTHER MONSTEROUS",
    "ABOMINATION, COMBINING HUMAN",
    "AND INSECT INTENT ON SLAYING",
    "YOU.  PREPARE YOURSELF FOR",
    "BATTLE AS SHE WILL BE WAITING",
    "FOR YOU AT THE LUXOR TEMPLE. ",
    "END",
    "YOU'VE DONE WELL TO DEFEAT",
    "SELKIS. YOU HAVE DISTRACTED",
    "THE KILMAAT WITH YOUR",
    "PRESENCE AND THEY HAVE",
    "TEMPORARILY ABANDONED",
    "ANIMATION OF MY CORPSE.",
    "THE ALIEN QUEEN KILMAATIKHAN",
    "HAS A PERSONAL VENDETTA",
    "AGAINST YOU. ARROGANCE IS",
    "HER WEAKNESS, AND IF YOU CAN",
    "DEFEAT KILMAATIKHAN, THE",
    "BATTLE WILL BE WON.",
    "END",
    "THE KILMAAT HAVE BEEN",
    "DESTROYED. UNFORTUNATELY,",
    "YOUR RECKLESSNESS HAS",
    "DESTROYED THE EARTH AND ALL",
    "OF ITS INHABITANTS.  ALL THAT",
    "REMAINS IS A SMOLDERING HUNK",
    "OF ROCK.",
    "END",
    "THE KILMAAT HAVE BEEN",
    "DEFEATED AND YOU SINGLE",
    "HANDEDLY SAVED THE EARTH",
    "FROM DESTRUCTION.",
    " ",
    " ",
    " ",
    "YOUR BRAVERY AND HEROISM",
    "ARE LEGENDARY.",
    "END",
    "ITEMS",
    "LIFE BLOOD",
    "LIFE",
    "VENOM",
    "YOU'RE LOSING YOUR GRIP",
    "FULL LIFE",
    "INVINCIBILITY",
    "INVISIBILITY",
    "TORCH",
    "SOBEK MASK",
    "INCREASED WEAPON POWER!",
    "THE MAP!",
    "AN EXTRA LIFE!",
    ".357 MAGNUM!",
    "GRENADE",
    "M-60",
    "FLAME THROWER!",
    "COBRA STAFF!",
    "THE EYE OF RAH GAUNTLET!",
    "SPEED LOADER",
    "AMMO",
    "FUEL",
    "COBRA!",
    "RAW ENERGY",
    "POWER KEY",
    "TIME KEY",
    "WAR KEY",
    "EARTH KEY",
    "MAGIC",
    "LOCATION PRESERVED",
    "COPYRIGHT",
    "LOBOTOMY SOFTWARE, INC.",
    "3D ENGINE BY 3D REALMS",
    "",
    "LASTLEVEL",
    "INCOMING MESSAGE",
    "",
    "OUR LATEST SCANS SHOW",
    "THAT THE ALIEN CRAFT IS",
    "POWERING UP, APPARENTLY",
    "IN AN EFFORT TO LEAVE.",
    "THE BAD NEWS IS THAT THEY",
    "SEEM TO HAVE LEFT A DEVICE",
    "BEHIND, AND ALL EVIDENCE",
    "SAYS ITS GOING TO BLOW A",
    "BIG HOLE IN OUR FINE PLANET.",
    "A SQUAD IS TRYING TO DISMANTLE",
    "IT RIGHT NOW, BUT NO LUCK SO",
    "FAR, AND TIME IS RUNNING OUT.",
    "",
    "GET ABOARD THAT CRAFT NOW",
    "BEFORE IT LEAVES, THEN FIND",
    "AND SHOOT ALL THE ENERGY",
    "TOWERS TO GAIN ACCESS TO THE",
    "CONTROL ROOM. THERE YOU NEED TO",
    "TAKE OUT THE CONTROL PANELS AND",
    "THE CENTRAL POWER SOURCE.  THIS",
    "IS THE BIG ONE BUDDY, BEST OF",
    "LUCK... FOR ALL OF US.",
    "",
    "",
    "CREDITS",
    "EXHUMED",
    "",
    "EXECUTIVE PRODUCERS",
    " ",
    "BRIAN MCNEELY",
    "PAUL LANGE",
    "",
    "GAME CONCEPT",
    " ",
    "PAUL LANGE",
    "",
    "GAME DESIGN",
    " ",
    "BRIAN MCNEELY",
    "",
    "ADDITIONAL DESIGN",
    " ",
    "PAUL KNUTZEN",
    "PAUL LANGE",
    "JOHN VAN DEUSEN",
    "KURT PFEIFER",
    "DOMINICK MEISSNER",
    "DANE EMERSON",
    "",
    "GAME PROGRAMMING",
    " ",
    "KURT PFEIFER",
    "JOHN YUILL",
    "",
    "ADDITIONAL PROGRAMMING",
    " ",
    "PAUL HAUGERUD",
    "",
    "ADDITIONAL TECHNICAL SUPPORT",
    " ",
    "JOHN YUILL",
    "PAUL HAUGERUD",
    "JEFF BLAZIER",
    "",
    "LEVEL DESIGN",
    " ",
    "PAUL KNUTZEN",
    "",
    "ADDITIONAL LEVELS",
    " ",
    "BRIAN MCNEELY",
    "",
    "MONSTERS AND WEAPONS ",
    " ",
    "JOHN VAN DEUSEN",
    "",
    "ARTISTS",
    " ",
    "BRIAN MCNEELY",
    "PAUL KNUTZEN",
    "JOHN VAN DEUSEN",
    "TROY JACOBSON",
    "KEVIN CHUNG",
    "ERIC KLOKSTAD",
    "RICHARD NICHOLS",
    "JOE KRESOJA",
    "JASON WIGGIN",
    "",
    "MUSIC AND SOUND EFFECTS",
    " ",
    "SCOTT BRANSTON",
    "",
    "PRODUCT TESTING",
    " ",
    "DOMINICK MEISSNER",
    "TOM KRISTENSEN",
    "JASON WIGGIN",
    "MARK COATES",
    "",
    "INSTRUCTION MANUAL",
    " ",
    "TOM KRISTENSEN",
    "",
    "SPECIAL THANKS",
    " ",
    "JACQUI LYONS",
    "MARJACQ MICRO, LTD.",
    "MIKE BROWN",
    "IAN MATHIAS",
    "CHERYL LUSCHEI",
    "3D REALMS",
    "KENNETH SILVERMAN",
    "GREG MALONE",
    "MILES DESIGN",
    "REDMOND AM/PM MINI MART",
    "7-11 DOUBLE GULP",
    "",
    "THANKS FOR PLAYING",
    "",
    "THE END",
    "",
    "GUESS YOURE STUCK HERE",
    "UNTIL THE SONG ENDS",
    "",
    "MAYBE THIS IS A GOOD",
    "TIME TO THINK ABOUT ALL",
    "THE THINGS YOU CAN DO",
    "AFTER THE MUSIC IS OVER.",
    "",
    "OR YOU COULD JUST STARE",
    "AT THIS SCREEN",
    "",
    "AND WATCH THESE MESSAGES",
    "GO BY...",
    "",
    "...AND WONDER JUST HOW LONG",
    "WE WILL DRAG THIS OUT...",
    "",
    "AND BELIEVE ME, WE CAN DRAG",
    "IT OUT FOR QUITE A WHILE.",
    "",
    "SHOULD BE OVER SOON...",
    "",
    "ANY MOMENT NOW...",
    "",
    " ",
    "",
    "SEE YA",
    "",
    "END",
    "PASSWORDS",
    "HOLLY",
    "KIMBERLY",
    "LOBOCOP",
    "LOBODEITY",
    "LOBOLITE",
    "LOBOPICK",
    "LOBOSLIP",
    "LOBOSNAKE",
    "LOBOSPHERE",
    "LOBOSWAG",
    "LOBOXY",
    "",
    "PASSINFO",
    "",
    "HI SWEETIE, I LOVE YOU",
    "",
    "",
    "FLASHES TOGGLED",
    "",
    "",
    "",
    "FULL MAP",
    "",
    "",
    "",
    "EOF",
    "",
};

int32_t g_commandSetup = 0;
int32_t g_noSetup = 0;
int32_t g_noAutoLoad = 0;

//////////

enum gametokens
{
    T_INCLUDE = 0,
    T_INTERFACE = 0,
    T_LOADGRP = 1,
    T_MODE = 1,
    T_CACHESIZE = 2,
    T_ALLOW = 2,
    T_NOAUTOLOAD,
    T_INCLUDEDEFAULT,
    T_MUSIC,
    T_SOUND,
    T_FILE,
    T_CUTSCENE,
    T_ANIMSOUNDS,
    T_NOFLOORPALRANGE,
    T_ID,
    T_MINPITCH,
    T_MAXPITCH,
    T_PRIORITY,
    T_TYPE,
    T_DISTANCE,
    T_VOLUME,
    T_DELAY,
    T_RENAMEFILE,
    T_GLOBALGAMEFLAGS,
    T_ASPECT,
    T_FORCEFILTER,
    T_FORCENOFILTER,
    T_TEXTUREFILTER,
    T_NEWGAMECHOICES,
    T_CHOICE,
    T_NAME,
    T_LOCKED,
    T_HIDDEN,
    T_USERCONTENT,
};

int exhumed_globalflags;

static int parsedefinitions_game(scriptfile *, int);

static void parsedefinitions_game_include(const char * fileName, scriptfile * /*pScript*/, const char * /*cmdtokptr*/, int const firstPass)
{
    scriptfile *included = scriptfile_fromfile(fileName);

    if (included)
    {
        parsedefinitions_game(included, firstPass);
        scriptfile_close(included);
    }
}

static int parsedefinitions_game(scriptfile *pScript, int firstPass)
{
    int   token;
    char *pToken;

    static const tokenlist tokens[] =
    {
        { "include",         T_INCLUDE          },
        { "#include",        T_INCLUDE          },
        { "includedefault",  T_INCLUDEDEFAULT   },
        { "#includedefault", T_INCLUDEDEFAULT   },
        { "loadgrp",         T_LOADGRP          },
        { "cachesize",       T_CACHESIZE        },
        { "noautoload",      T_NOAUTOLOAD       },
        { "renamefile",      T_RENAMEFILE       },
        { "globalgameflags", T_GLOBALGAMEFLAGS  },
    };

    do
    {
        token  = getatoken(pScript, tokens, ARRAY_SIZE(tokens));
        pToken = pScript->ltextptr;

        switch (token)
        {
        case T_LOADGRP:
        {
            char *fileName;

            pathsearchmode = 1;
            if (!scriptfile_getstring(pScript,&fileName) && firstPass)
            {
                if (initgroupfile(fileName) == -1)
                    LOG_F(WARNING, "Could not find file \"%s\".", fileName);
                else
                {
                    LOG_F(INFO, "Using file \"%s\" as game data.", fileName);
                    if (!g_noAutoLoad && !gSetup.noautoload)
                        G_DoAutoload(fileName);
                }
            }

            pathsearchmode = 0;
        }
        break;
        case T_CACHESIZE:
        {
            int32_t cacheSize;

            if (scriptfile_getnumber(pScript, &cacheSize) || !firstPass)
                break;

            if (cacheSize > 0)
                MAXCACHE1DSIZE = cacheSize << 10;
        }
        break;
        case T_INCLUDE:
        {
            char *fileName;

            if (!scriptfile_getstring(pScript, &fileName))
                parsedefinitions_game_include(fileName, pScript, pToken, firstPass);

            break;
        }
        case T_INCLUDEDEFAULT:
        {
            parsedefinitions_game_include(G_DefaultDefFile(), pScript, pToken, firstPass);
            break;
        }
        case T_NOAUTOLOAD:
            if (firstPass)
                g_noAutoLoad = 1;
            break;
        case T_GLOBALGAMEFLAGS: scriptfile_getnumber(pScript, &exhumed_globalflags); break;
        case T_EOF: return 0;
        default: break;
        }
    }
    while (1);

    return 0;
}

int loaddefinitions_game(const char *fileName, int32_t firstPass)
{
    scriptfile *pScript = scriptfile_fromfile(fileName);

    if (pScript)
        parsedefinitions_game(pScript, firstPass);

    for (char const * m : g_defModules)
        parsedefinitions_game_include(m, NULL, "null", firstPass);

    if (pScript)
        scriptfile_close(pScript);

    scriptfile_clearsymbols();

    return 0;
}

////////

void CopyTileToBitmap(short nSrcTile, short nDestTile, int xPos, int yPos);
void DoTitle();

// In a browser the game holds the mouse only while a level is played, as the
// other games do. The menus and the title screens leave it to the page, whose
// buttons (full screen, touch controls) could not be clicked otherwise: the
// first key pressed would take the pointer away.
static void ExWeb_HoldMouse(bool hold)
{
#ifdef __EMSCRIPTEN__
    mouseLockToWindow(hold);
#else
    UNREFERENCED_PARAMETER(hold);
#endif
}

// void TestSaveLoad();
void LoadStatus();
int FindGString(const char *str);
void MySetView(int x1, int y1, int x2, int y2);
void mysetbrightness(char al);

char sHollyStr[40];

short nFontFirstChar;
short nBackgroundPic;
short nShadowPic;

short nCreaturesLeft = 0;
short bNoSound = kFalse;

short nFreeze;

short nSnakeCam = -1;

short nBestLevel;
short levelnew = 1;

int nNetPlayerCount = 0;

short nClockVal;
short fps;
short nRedTicks;
short lastlevel;
volatile short bInMove;
short nAlarmTicks;
short nButtonColor;
short nEnergyChan;


short bSerialPlay = kFalse;
short bModemPlay = kFalse;
int lCountDown = 0;
short nEnergyTowers = 0;


short nCfgNetPlayers = 0;
buildvfs_kfd hVCRRead = buildvfs_kfd_invalid;

short forcelevel = -1;

int lLocalButtons = 0;
int lLocalCodes = 0;

short bHiRes = kFalse;
short bCoordinates = kFalse;

int nNetTime = -1;

short nCodeMin = 0;
short nCodeMax = 0;
short nCodeIndex = 0;

short levelnum = -1;

int moveframes;
int flash;
int localclock;
int totalmoves;

short nCurBodyNum = 0;
short nBodyTotal = 0;

short textpages;
short lastfps;

short nMapMode = 0;
short bNoCreatures = kFalse;

short nTotalPlayers = 1;
// TODO: Rename this (or make it static) so it doesn't conflict with library function
//short socket = 0;

short nFirstPassword = 0;
short nFirstPassInfo = 0;
short nPasswordCount = 0;

// short word_964B0 = 0;
// short word_9AC30 = 0;
// short word_96E3C = 0;
// short word_96E3E = -1;
// short word_96E40 = 0;
// short word_CB326;

int32_t nGamma = 0;
int32_t screensize = 0;
int32_t bFullScreen = 0;
short bSnakeCam = kFalse;
short bPlayback = kFalse;
short bPause = kFalse;
short bInDemo = kFalse;
short bSlipMode = kFalse;
short bDoFlashes = kTrue;
short bHolly = kFalse;

int doTitle = kTrue;

short nItemTextIndex;

short scan_char = 0;

// int nStartLevel;
// int nTimeLimit;

int bVanilla = 0;

char debugBuffer[256];
char gUserMapFilename[BMAX_PATH];

// NNBuild: set by -kex, i.e. "this session is playing the Nightdive
// remaster's content". It gates the remaster-styled menu, which must not appear
// when the original Build PowerSlave is what's being played.
int g_kexMode = 0;
bool bUserMap = false;

short wConsoleNode; // TODO - move me into network file

int mouseaiming, aimmode, mouseflip;
int runkey_mode, auto_run;

ClockTicks tclocks, tclocks2;

void DebugOut(const char *fmt, ...)
{
#ifdef _DEBUG
    va_list args;
    va_start(args, fmt);

    debugBuffer[0] = '\0';

    vsprintf(debugBuffer, fmt, args);

    LOG_F(INFO, "%s", debugBuffer);
    fflush(stdout);

    va_end(args);
#endif
}

void ShutDown(void)
{
    CONFIG_WriteSetup(0);
    ShutdownCD();
    if (bSerialPlay)
    {
        if (bModemPlay) {
            HangUp();
        }
        UnInitSerial();
    }

    KB_Shutdown();
    RemoveEngine();
    UnInitNet();
    UnInitFX();

    exit(EXIT_SUCCESS);
}

void bail2dos(const char *fmt, ...)
{
    char buf[256];

#ifdef __WATCOMC__
    setvmode(3);
#endif

    LOG_F(INFO, "bailed to dos");

    va_list args;
    va_start(args, fmt);

    vsprintf(buf, fmt, args);

    va_end(args);

    if (*buf != 0)
    {
        LOG_F(INFO, "%s", buf);

        if (!(buf[0] == ' ' && buf[1] == 0))
        {
            char titlebuf[256];
            Bsprintf(titlebuf,APPNAME " %s",s_buildRev);
            wm_msgbox(titlebuf, "%s", buf);
        }
    }

    exit(0);
}

void Exhumed_faketimerhandler()
{
    if ((totalclock < ototalclock + 1) || bInMove)
        return;
    ototalclock = ototalclock + 1;

    if (!((int)ototalclock&3) && moveframes < 4)
        moveframes++;

    PlayerInterruptKeys();
    if (ExNet_AsyncPlayer())
        ExNet_RecordVelocity((int32_t)ototalclock, lPlayerXVel, lPlayerYVel);
}

// A 90 ms frame can owe eleven polls. In software mode the drawing code
// used to do ten of them *after* drawing the camera. Polymost might not
// call the timer at all. Finish the elapsed polls before taking the view,
// regardless of the renderer. Bound work after a long application stall.
static void PollNetworkControls()
{
    int const due = (int)totalclock - (int)ototalclock;
    if (due > kTimerTicks / 4)
    {
        int const polls = ExNet_ResumeControls((int32_t)totalclock);
        ototalclock = (int)totalclock - polls;
    }
    // CONTROL_GetInput also pumps events. If it was interrupted the
    // clock can already have advanced when that poll returns.
    for (int i = 0; i < kTimerTicks / 4 && totalclock > ototalclock; ++i)
        Exhumed_faketimerhandler();
}

void timerhandler()
{
    scan_char++;
    if (scan_char == kTimerTicks)
    {
        scan_char = 0;
        lastfps = fps;
        fps = 0;
    }

    if (!bInMove) {
        OSD_DispatchQueued();
    }
}

static bool networkMenuActive;
bool NetworkMenuLevelChanging() { return networkMenuActive && levelnew >= 0; }
static void ServiceNetworkMenu();

void HandleAsync()
{
    handleevents();
    if (networkMenuActive)
        ServiceNetworkMenu();
}

int MyGetStringWidth(const char *str)
{
    int nLen = strlen(str);

    int nWidth = 0;

    for (int i = 0; i < nLen; i++)
    {
        int nPic = seq_GetSeqPicnum(kSeqFont2, 0, str[i] - 32);
        nWidth += tilesiz[nPic].x + 1;
    }

    return nWidth;
}

void UpdateScreenSize()
{
    int xsize = xdim - scale(screensize*16, xdim, 320);
    int ysize = scale(ydim, xsize, xdim);
    int y1 = ((ydim >> 1) - (ysize >> 1));

    MySetView(
        (xdim >> 1) - (xsize >> 1),
        y1,
        (xdim >> 1) - (xsize >> 1) + xsize - 1,
        (y1 + ysize - 1));

    RefreshStatus();
}

void ResetPassword()
{
    nCodeMin = nFirstPassword;
    nCodeIndex = 0;

    nCodeMax = (nFirstPassword + nPasswordCount) - 1;
}

void DoPassword(int nPassword)
{
    if (nNetPlayerCount) {
        return;
    }

    ExDemo_Cut();
    const char *str = gString[nFirstPassInfo + nPassword];

    if (str[0] != '\0') {
        StatusMessage(750, str);
    }

    switch (nPassword)
    {
        case 0:
        {
            if (!nNetPlayerCount) {
                bHolly = kTrue;
            }
            break;
        }

        case 1: // KIMBERLY
        {
            break;
        }

        case 2: // LOBOCOP
        {
            lLocalCodes |= kButtonCheatGuns;
            break;
        }

        case 3: // LOBODEITY
        {
            lLocalCodes |= kButtonCheatGodMode;
            break;
        }

        case 4: // LOBOLITE
        {
            if (bDoFlashes == kFalse)
            {
                bDoFlashes = kTrue;
            }
            else {
                bDoFlashes = kFalse;
            }
            break;
        }

        case 5: // LOBOPICK
        {
            lLocalCodes |= kButtonCheatKeys;
            break;
        }

        case 6: // LOBOSLIP
        {
            if (!nNetPlayerCount)
            {
                if (bSlipMode == kFalse)
                {
                    bSlipMode = kTrue;
                    StatusMessage(300, "Slip mode ON");
                }
                else {
                    bSlipMode = kFalse;
                    StatusMessage(300, "Slip mode OFF");
                }
            }
            break;
        }

        case 7: // LOBOSNAKE
        {
            if (!nNetPlayerCount)
            {
                if (bSnakeCam == kFalse)
                {
                    bSnakeCam = kTrue;
                    StatusMessage(750, "SNAKE CAM ENABLED");
                }
                else
                {
                    bSnakeCam = kFalse;
                    StatusMessage(750, "SNAKE CAM DISABLED");
                }
            }
            break;
        }

        case 8: // LOBOSPHERE
        {
            GrabMap();
            bShowTowers = kTrue;
            break;
        }

        case 9: // LOBOSWAG
        {
            lLocalCodes |= kButtonCheatItems;
            break;
        }

        case 10: // LOBOXY
        {
            if (bCoordinates == kFalse) {
                bCoordinates = kTrue;
            }
            else {
                bCoordinates = kFalse;
            }
            break;
        }

        default:
            return;
    }
}

// The remaster does no distance shading at all: everything it paints is baked
// into the vertex colours, which the converter already turns into per-surface
// shades. Exhumed's own 2048 is four times Build's default, so in Kex mode the
// engine applies that falloff a second time on top of the baked lighting and
// drives anything far away to pure black -- measured at rgb(0,0,0) down the
// entrance corridor in TOMB where the remaster still shows (39,16,4).
int Kex_BaseVisibility(void)
{
    // Tried and measured: with the light field loaded, dropping the falloff
    // to 16 changes not one pixel of a lit room (p05..p95 identical), because
    // the vertex colours carry the shading and the fog term never reaches
    // these surfaces. So the calibrated 512 stays.
    return g_kexMode ? 512 : 2048;
}

// The player's step: clipmove() refuses a wall whose far floor is more than
// this far above the feet. The original levels were built for 5120 z units
// (320 world units). The remaster's player steps 66 Kex units (Obj_Player,
// stepHeight 66), and its levels use 64-unit steps everywhere -- 636 portal
// steps between 53 and 70 units, TOMB's temple sill among them at 67 -- all
// of which needed a jump here. 70 units, at 16 z units per world unit and
// 6 world units per Kex unit.
int Kex_PlayerStep(void)
{
    return g_kexMode ? 70 * 16 * 6 : 5120;
}

void mysetbrightness(char nBrightness)
{
    g_visibility = Kex_BaseVisibility() - (nBrightness << 9);
}

// Replicate original DOS EXE behaviour when pointer is null
static const char *safeStrtok(char *s, const char *d)
{
    const char *r = strtok(s, d);
    return r ? r : "";
}

void CheckKeys()
{
    if (BUTTON(gamefunc_Next_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Next_Weapon);
        SelectNextWeapon();
    }
    else if (BUTTON(gamefunc_Previous_Weapon))
    {
        CONTROL_ClearButton(gamefunc_Previous_Weapon);
        SelectPreviousWeapon();
    }

    if (BUTTON(gamefunc_Enlarge_Screen))
    {
        if (nMapMode == 0)
        {
            if (screensize == 0)
            {
                if (!bFullScreen)
                {
                    bFullScreen = kTrue;
                    UnMaskStatus();
                }
            }
            else
            {
                screensize--;
                if (screensize < 0) {
                    screensize = 0;
                }

                UpdateScreenSize();
            }
            CONTROL_ClearButton(gamefunc_Enlarge_Screen);
        }
    }

    // F11?
    if (BUTTON(gamefunc_Gamma_Correction))
    {
        nGamma++;

        if (nGamma > 4)
            nGamma = 0;

        mysetbrightness((uint8_t)nGamma);
        CONTROL_ClearButton(gamefunc_Gamma_Correction);
        StatusMessage(150, "Gamma level %d", nGamma);
    }

    if (BUTTON(gamefunc_Shrink_Screen))
    {
        if (nMapMode == 0)
        {
            if (bFullScreen)
            {
                bFullScreen = kFalse;
            }
            else
            {
                if ((screensize + 1) < 15)
                    screensize++;
            }

            UpdateScreenSize();
            CONTROL_ClearButton(gamefunc_Shrink_Screen);
        }
    }

    // print version string
    if (KB_KeyDown[sc_V] && KB_KeyDown[sc_LeftAlt])
    {
        KB_KeyDown[sc_V] = 0;
        StatusMessage(300, versionstr);
        return;
    }

    // go to 3rd person view
    if ((KB_KeyDown[sc_C] && KB_KeyDown[sc_LeftAlt]) || BUTTON(gamefunc_Third_Person_View))
    {
        if (!nFreeze)
        {
            if (bCamera) {
                bCamera = kFalse;
            }
            else
            {
                bCamera = kTrue;
                nCameraDist = 0;
                nCameraClock = (int32_t)totalclock;
            }

            if (bCamera)
                GrabPalette();
        }
        KB_KeyDown[sc_C] = 0;
        CONTROL_ClearButton(gamefunc_Third_Person_View);
        return;
    }

    if (KB_KeyDown[sc_Pause])
    {
        KB_KeyDown[sc_Pause] = 0;
        if (!ExNet_Enabled() && !nNetPlayerCount)
        {
            if (bPause)
            {
                ototalclock = totalclock = tclocks;
                bPause = kFalse;
            }
            else
            {
                bPause = kTrue;
                // NoClip();
                // int nLen = MyGetStringWidth("PAUSED");
                // myprintext((320 - nLen) / 2, 100, "PAUSED", 0);
                // Clip();
                // videoNextPage();
            }
        }
        return;
    }

    // Handle cheat codes
    // (NNBuild: not while a chat line is typed: ExNet_ChatUpdate, which runs
    // after this, would find the typed letters taken.)
    if (!bInDemo && !ExNet_ChatActive() && KB_KeyWaiting())
    {
        char ch = KB_GetCh();

        if (bHolly)
        {
            if (ch)
            {
                size_t nStringLen = strlen(sHollyStr);

                if (ch == asc_Enter)
                {
                    const char *pToken = safeStrtok(sHollyStr, " ");

                    if (!strcmp(pToken, "GOTO"))
                    {
                        // move player to X, Y coordinates
                        int nSprite = PlayerList[0].nSprite;

                        pToken = safeStrtok(NULL, ",");
                        sprite[nSprite].x = atoi(pToken);
                        pToken = safeStrtok(NULL, ",");
                        sprite[nSprite].y = atoi(pToken);

                        setsprite(nSprite, &sprite[nSprite].xyz);
                        sprite[nSprite].z = sector[sprite[nSprite].sectnum].floorz;
                    }
                    else if (!strcmp(pToken, "LEVEL"))
                    {
                        pToken = safeStrtok(NULL, " ");
                        levelnew = atoi(pToken);
                    }
                    else if (!strcmp(pToken, "DOORS"))
                    {
                        for (int i = 0; i < kMaxChannels; i++)
                        {
                            // CHECKME - does this toggle?
                            if (sRunChannels[i].c == 0) {
                                runlist_ChangeChannel(i, 1);
                            }
                            else {
                                runlist_ChangeChannel(i, 0);
                            }
                        }
                    }
                    else if (!strcmp(pToken, "EXIT"))
                    {
                        FinishLevel();
                    }
                    else if (!strcmp(pToken, "CREATURE"))
                    {
                        // i = nNetPlayerCount;
                        if (!nNetPlayerCount)
                        {
                            pToken = safeStrtok(NULL, " ");
                            switch (atoi(pToken))
                            {
                                // TODO - enums?
                                case 0:
                                    BuildAnubis(-1, initx, inity, sector[initsect].floorz, initsect, inita, kFalse);
                                    break;
                                case 1:
                                    BuildSpider(-1, initx, inity, sector[initsect].floorz, initsect, inita);
                                    break;
                                case 2:
                                    BuildMummy(-1, initx, inity, sector[initsect].floorz, initsect, inita);
                                    break;
                                case 3:
                                    BuildFish(-1, initx, inity, initz + eyelevel[nLocalPlayer], initsect, inita);
                                    break;
                                case 4:
                                    BuildLion(-1, initx, inity, sector[initsect].floorz, initsect, inita);
                                    break;
                                case 5:
                                    BuildLava(-1, initx, inity, sector[initsect].floorz, initsect, inita, nNetPlayerCount);
                                    break;
                                case 6:
                                    BuildRex(-1, initx, inity, sector[initsect].floorz, initsect, inita, nNetPlayerCount);
                                    break;
                                case 7:
                                    BuildSet(-1, initx, inity, sector[initsect].floorz, initsect, inita, nNetPlayerCount);
                                    break;
                                case 8:
                                    BuildQueen(-1, initx, inity, sector[initsect].floorz, initsect, inita, nNetPlayerCount);
                                    break;
                                case 9:
                                    BuildRoach(0, -1, initx, inity, sector[initsect].floorz, initsect, inita);
                                    break;
                                case 10:
                                    BuildRoach(1, -1, initx, inity, sector[initsect].floorz, initsect, inita);
                                    break;
                                case 11:
                                    BuildWasp(-1, initx, inity, sector[initsect].floorz - 25600, initsect, inita);
                                    break;
                                case 12:
                                    BuildScorp(-1, initx, inity, sector[initsect].floorz, initsect, inita, nNetPlayerCount);
                                    break;
                                case 13:
                                    BuildRat(-1, initx, inity, sector[initsect].floorz, initsect, inita);
                                    break;
                                default:
                                    break;
                            }
                        }
                    }
                    else
                    {
                        if (nStringLen == 0)
                        {
                            bHolly = kFalse;
                            StatusMessage(1, " ");
                        }
                        else
                        {
                            for (int i = 0; i < nPasswordCount; ++i)
                            {
                                if (!strcmp(sHollyStr, gString[i + nFirstPassword]))
                                {
                                    DoPassword(i);
                                    break;
                                }
                            }
                        }
                    }
                    sHollyStr[0] = '\0';
                }
                else if (ch == asc_BackSpace)
                {
                    if (nStringLen != 0) {
                        sHollyStr[nStringLen - 1] = '\0';
                    }
                }
                else if (nStringLen < (sizeof(sHollyStr) - 1)) // do we have room to add a char and null terminator?
                {
                    sHollyStr[nStringLen] = toupper(ch);
                    sHollyStr[nStringLen + 1] = '\0';
                }
            }
            else
            {
                KB_GetCh();
            }
        }

        if (isalpha(ch))
        {
            ch = toupper(ch);

            int ecx = nCodeMin;

            int ebx = nCodeMin;
            int edx = nCodeMin - 1;

            while (ebx <= nCodeMax)
            {
                if (ch == gString[ecx][nCodeIndex])
                {
                    nCodeMin = ebx;
                    nCodeIndex++;

                    if (gString[ecx][nCodeIndex] == 0)
                    {
                        ebx -= nFirstPassword;

                        DoPassword(ebx);
                        ResetPassword();
                    }

                    break;
                }
                else if (gString[ecx][nCodeIndex] < ch)
                {
                    nCodeMin = ebx + 1;
                }
                else if (gString[ecx][nCodeIndex] > ch)
                {
                    nCodeMax = edx;
                }

                ecx++;
                edx++;
                ebx++;
            }

            if (nCodeMin > nCodeMax) {
                ResetPassword();
            }
        }
    }
}

void DoCredits()
{
    NoClip();

    playCDtrack(19, false);

    int nSecretSkipKeyCount = 0;

    if (videoGetRenderMode() == REND_CLASSIC)
        FadeOut(0);

    int nCreditsIndex = FindGString("CREDITS");

    while (strcmp(gString[nCreditsIndex], "END") != 0)
    {
        EraseScreen(overscanindex);

        int nStart = nCreditsIndex;

        // skip blanks
        while (strlen(gString[nCreditsIndex]) != 0) {
            nCreditsIndex++;
        }

        int y = 100 - ((10 * (nCreditsIndex - nStart - 1)) / 2);

        for (int i = nStart; i < nCreditsIndex; i++)
        {
            int nWidth = MyGetStringWidth(gString[i]);
            myprintext((320 - nWidth) / 2, y, gString[i], 0);
            y += 10;
        }

        videoNextPage();

        nCreditsIndex++;

        if (videoGetRenderMode() == REND_CLASSIC)
            FadeIn();

        int nDuration = (int)totalclock + 600;

        while ((int)totalclock <= nDuration)
        {
            HandleAsync();

            if (KB_KeyDown[sc_F12])
            {
                nSecretSkipKeyCount++;

                KB_KeyDown[sc_F12] = 0;

                if (nSecretSkipKeyCount > 5) {
                    return;
                }
            }
        }

        if (videoGetRenderMode() == REND_CLASSIC)
            FadeOut(0);
    }

    while (CDplaying())
    {
        HandleAsync();

        if (KB_KeyWaiting()) {
            KB_GetCh();
        }
    }

    Clip();
}

void FinishLevel()
{
    // NNBuild: the match run ahead (zero ping, glue/nnbahead.h) ends no level:
    // the match does. What this sets is not in the state the run is taken
    // back to: the level ended here alone (and every sound stopped), while
    // the others played on.
    if (g_nnbAhead)
        return;

    if (levelnum > nBestLevel) {
        nBestLevel = levelnum - 1;
    }

    levelnew = levelnum + 1;

    StopAllSounds();

    bCamera = kFalse;
    nMapMode = 0;

    if (levelnum != kMap20)
    {
        EraseScreen(4);
        SetLocalChan(1);
        PlayLocalSound(StaticSound[59], 0);
        videoNextPage();
        WaitTicks(12);
        WaitVBL();
        RefreshBackground();
        RefreshStatus();
        DrawView(65536);
        videoNextPage();
    }

    FadeOut(1);
    EraseScreen(overscanindex);

    // Finishing TOMBEND -- boarding the chopper -- ends the remaster's
    // campaign, so its ending cinematic plays on the way out: the good one
    // with the transmitter assembled, the bad one without.
    if (g_kexMode)
    {
        char nameUp[BMAX_PATH];
        Bstrncpyz(nameUp, gUserMapFilename, sizeof(nameUp));
        Bstrupr(nameUp);
        if (Bstrstr(nameUp, "TOMBEND"))
        {
            static char const * const movieLang[] = { "en", "fr", "de", "es" };
            char endPath[40];
            // Assemble the transmitter and the distress call gets out.
            Bsprintf(endPath, "movies/%s-%s.ogv",
                     KexInv_TransCount(0) >= KEX_TRANS_PIECES ? "goodend" : "badend",
                     movieLang[KexLanguage_VoiceIndex()]);
            // Keep unattended KEX test runs out of both the title and ending
            // movie decoders. Normal gameplay always presents this ending.
            if (!Bgetenv("NNB_KEX_SKIPMOVIES"))
                Kex_PlayTheora(endPath);
            // Kex maps all run as user maps, so the generic levelnew++ below
            // would reload TOMBEND after the ending movie. mapDestination -2
            // on Obj_Choppa is terminal: leave the campaign after playback.
            levelnew = 100;
            return;
        }
    }

    if (levelnum == 0)
    {
        nPlayerLives[0] = 0;
        levelnew = 100;
    }
    else
    {
        DoAfterCinemaScene(levelnum);
        if (levelnum == kMap20)
        {
            DoCredits();
            nPlayerLives[0] = 0;
        }
    }
}

EDUKE32_STATIC_ASSERT(sizeof(demo_header) == 75);
EDUKE32_STATIC_ASSERT(sizeof(demo_input) == 36);


uint8_t ReadPlaybackInputs()
{
    demo_input input;
    if (kread(hVCRRead, &input, sizeof(input)))
    {
        moveframes = B_LITTLE32(input.moveframes);
        sPlayerInput[nLocalPlayer].xVel = B_LITTLE32(input.xVel);
        sPlayerInput[nLocalPlayer].yVel = B_LITTLE32(input.yVel);
        sPlayerInput[nLocalPlayer].nAngle = fix16_from_int(B_LITTLE16(input.nAngle) << 2);
        sPlayerInput[nLocalPlayer].buttons = B_LITTLE16(input.buttons);
        sPlayerInput[nLocalPlayer].nTarget = B_LITTLE16(input.nTarget);
        sPlayerInput[nLocalPlayer].horizon = fix16_from_int(input.horizon);
        sPlayerInput[nLocalPlayer].nItem = input.nItem;
        sPlayerInput[nLocalPlayer].h = B_LITTLE32(input.h);
        sPlayerInput[nLocalPlayer].i = input.i;

        besttarget = sPlayerInput[nLocalPlayer].nTarget;
        Ra[nLocalPlayer].nTarget = besttarget;
        return kTrue;
    }
    else
    {
        kclose(hVCRRead);
        hVCRRead = buildvfs_kfd_invalid;
        bPlayback = kFalse;
        return kFalse;
    }
}

void SetHiRes()
{
    //nScreenWidth  = 640;
    //nScreenHeight = 400;
    bHiRes = kTrue;
}

void DoClockBeep()
{
    for (int i = headspritestat[407]; i != -1; i = nextspritestat[i]) {
        PlayFX2(StaticSound[kSoundTick1], i);
    }
}

void DoRedAlert(int nVal)
{
    if (nVal)
    {
        nAlarmTicks = 69;
        nRedTicks = 30;
    }

    for (int i = headspritestat[405]; i != -1; i = nextspritestat[i])
    {
        if (nVal)
        {
            PlayFXAtXYZ(StaticSound[kSoundAlarm], sprite[i].x, sprite[i].y, sprite[i].z, sprite[i].sectnum);
            AddFlash(sprite[i].sectnum, sprite[i].x, sprite[i].y, sprite[i].z, 192);
        }
    }
}

/*
void LockEnergyTiles()
{
    // old	loadtilelockmode = 1;
    tileLoad(kTile3603);
    tileLoad(kEnergy1);
    tileLoad(kEnergy2);
    // old  loadtilelockmode = 0;
}
*/

void DrawClock()
{
    int ebp = 49;

    if (!waloff[kTile3603]) tileLoad(kTile3603);

    memset((void*)waloff[kTile3603], -1, 4096);

    if (lCountDown / 30 != nClockVal)
    {
        nClockVal = lCountDown / 30;
        DoClockBeep();
    }

    int nVal = nClockVal;

    while (nVal)
    {
        int v2 = nVal & 0xF;
        int yPos = 32 - tilesiz[v2 + kClockSymbol1].y / 2;

        CopyTileToBitmap(v2 + kClockSymbol1, kTile3603, ebp - tilesiz[v2 + kClockSymbol1].x / 2, yPos);

        ebp -= 15;

        nVal /= 16;
    }

    DoEnergyTile();
}

extern "C" void M32RunScript(const char* s);
void M32RunScript(const char* s) { UNREFERENCED_PARAMETER(s); }
void app_crashhandler(void)
{
    ShutDown();
}

void G_Polymer_UnInit(void) { }

static inline int32_t calc_smoothratio(ClockTicks totalclk, ClockTicks ototalclk)
{
    // if (!((ud.show_help == 0 && (!g_netServer && ud.multimode < 2) && ((g_player[myconnectindex].ps->gm & MODE_MENU) == 0)) ||
    //       (g_netServer || ud.multimode > 1) ||
    //       ud.recstat == 2) ||
    //     ud.pause_on)
    // {
    //     return 65536;
    // }
    if (bPlayback || nFreeze != 0 || bCamera || bPause)
        return 65536;

    return calc_smoothratio(totalclk, ototalclk, REALGAMETICSPERSEC);
}

#define COLOR_RED redcol
#define COLOR_WHITE whitecol

#define LOW_FPS ((videoGetRenderMode() == REND_CLASSIC) ? 35 : 50)
#define SLOW_FRAME_TIME 20

#if defined GEKKO
# define FPS_YOFFSET 16
#else
# define FPS_YOFFSET 0
#endif

#define FPS_COLOR(x) ((x) ? COLOR_RED : COLOR_WHITE)

static void G_PrintFPS(void)
{
    static char tempbuf[256];
    static int32_t frameCount;
    static double cumulativeFrameDelay;
    static double lastFrameTime;
    static float lastFPS; // , minFPS = std::numeric_limits<float>::max(), maxFPS;
    //static double minGameUpdate = std::numeric_limits<double>::max(), maxGameUpdate;

    double frameTime = timerGetFractionalTicks();
    double frameDelay = frameTime - lastFrameTime;
    cumulativeFrameDelay += frameDelay;

    if (frameDelay >= 0)
    {
        int32_t x = (xdim <= 640);

        if (r_showfps)
        {
            int32_t chars = Bsprintf(tempbuf, "%.1f ms, %5.1f fps", frameDelay, lastFPS);

            printext256(windowxy2.x-(chars<<(3-x))+1, windowxy1.y+2+FPS_YOFFSET, blackcol, -1, tempbuf, x);
            printext256(windowxy2.x-(chars<<(3-x)), windowxy1.y+1+FPS_YOFFSET,
                FPS_COLOR(lastFPS < LOW_FPS), -1, tempbuf, x);
        }

        if (cumulativeFrameDelay >= 1000.0)
        {
            lastFPS = 1000.f * frameCount / cumulativeFrameDelay;
            // g_frameRate = Blrintf(lastFPS);
            frameCount = 0;
            cumulativeFrameDelay = 0.0;
        }
        frameCount++;
    }
    lastFrameTime = frameTime;
}

static void GameMove(void);

// A demo being watched (matchdemo.cpp): one tick, and one picture without the
// page turned.
void GameMoveForDemo(void) { GameMove(); }

int g_exSimDepth;   // NNBuild: >0 while a tick of the match runs (GameMove; not the match run ahead's)

// NNBuild: one of the game's ticks as the match run ahead has it (nnbnet.cpp,
// glue/nnbahead.h): the world's part of GameMove. What is this computer's own
// (the palette, the view's bob, the remaster's poses that the picture blends
// from, the creepy sounds' timer) is left as it is; moveframes counts this
// computer's ticks. (Not on the last level: ExNet_AheadNotNow.)
void GameMoveAhead(void)
{
    MoveThings();
    totalmoves++;
}

void GameDrawForDemo(int smoothRatio)
{
    SetView1();

    if (levelnum == kMap20)
    {
        DoEnergyTile();
        DrawClock();
    }

    DrawView(smoothRatio);
}

static void GatherLocalInput()
{
    GetLocalInput();

    // While a chat line is being typed the letters must not also be
    // walking the player around.
    if (ExNet_ChatActive())
    {
        lPlayerXVel = lPlayerYVel = 0;
        nPlayerDAng = 0;
        lLocalButtons = lLocalCodes = 0;
    }

    sPlayerInput[nLocalPlayer].xVel = lPlayerXVel;
    sPlayerInput[nLocalPlayer].yVel = lPlayerYVel;
    sPlayerInput[nLocalPlayer].buttons = lLocalButtons | lLocalCodes;
    sPlayerInput[nLocalPlayer].nAngle = ExNet_TakeTurn();
    sPlayerInput[nLocalPlayer].nTarget = besttarget;
    sPlayerInput[nLocalPlayer].horizon = nVertPan[nLocalPlayer];

    Ra[nLocalPlayer].nTarget = besttarget;

    lLocalCodes = 0;
}

static void GameDisplay(void)
{
    // End Section B

    SetView1();

    if (levelnum == kMap20)
    {
        //LockEnergyTiles();
        DoEnergyTile();
        DrawClock();
    }

    ExNet_AheadFrame();   // NNBuild: what this player did, as the match will have it (zero ping, net_ahead.cpp; first: a run takes time)

    if (ExNet_AsyncPlayer() && levelnew < 0 && !bInMove)
    {
        // Take pending mouse events even between 120 Hz control polls.
        // The event pump also updates totalclock for PollNetworkControls.
        CONTROL_PumpEvents();
        PollNetworkControls();
        // An input may have fallen due during simulation or prediction.
        // Publish it before drawing, without running another world tick.
        if (ExNet_WantsInput())
        {
            GatherLocalInput();
            ExNet_PublishAsyncInputs();
        }
    }

    auto smoothRatio = calc_smoothratio(totalclock, tclocks);
    DrawView(smoothRatio);

    if (bPause)
    {
        int nLen = MyGetStringWidth("PAUSED");
        myprintext((320 - nLen) / 2, 100, "PAUSED", 0);
    }

    G_PrintFPS();

    // NNBuild: the player list, while Show_Scoreboard is held (network game only)
    if (BUTTON(gamefunc_Show_Scoreboard) && !ExNet_ChatActive())
        DrawScoreboard();

    ExNet_ChatDraw();

    videoNextPage();
    ExNet_AheadAfterPicture();   // NNBuild: a run in two parts: the second (net_ahead.cpp)

    Exhumed_CaptureFrame();
}

// NNBuild: which music track a converted Kex level asks for. kexmusic.txt is
// written by source/exhumed/tools/kexmap.py straight out of the remaster's
// defs/mapInfo.txt, so the pairing is the remaster's own.
char const *Kex_MusicForMap(char const *mapname)
{
    static char s_table[8192];
    static int  s_loaded = 0;
    static char s_result[BMAX_PATH];

    if (!mapname || !mapname[0])
        return NULL;

    if (!s_loaded)
    {
        s_loaded = 1;
        int const fil = kopen4loadfrommod("kexmusic.txt", 0);
        if (fil != -1)
        {
            int const len = min(kfilelength(fil), (int)sizeof(s_table) - 1);
            kread(fil, s_table, len);
            s_table[len] = 0;
            kclose(fil);
        }
    }
    if (!s_table[0])
        return NULL;

    char const *p = s_table;
    while (*p)
    {
        char const *eol = Bstrchr(p, '\n');
        int const linelen = eol ? (int)(eol - p) : (int)Bstrlen(p);
        char line[BMAX_PATH * 2];
        Bstrncpyz(line, p, min(linelen + 1, (int)sizeof(line)));

        char *sp = Bstrchr(line, ' ');
        if (sp)
        {
            *sp = 0;
            if (!Bstrcasecmp(line, mapname))
            {
                Bstrncpyz(s_result, sp + 1, sizeof(s_result));
                for (char *q = s_result; *q; q++)
                    if (*q == '\r' || *q == '\n') { *q = 0; break; }
                return s_result[0] ? s_result : NULL;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return NULL;
}

// The remaster's own wording for a pickup, keyed by the Build lotag the
// converter assigns. Written by source/exhumed/tools/kexmenu.py out of the
// remaster's localization table.
char const *Kex_PickupCaption(int lotag)
{
    static char s_table[4096];
    static int  s_language = -1;
    static char s_result[128];

    int const language = KexLanguage_Index();
    if (s_language != language)
    {
        s_language = language;
        s_table[0] = 0;
        char filename[32];
        if (language == 0)
            Bstrcpy(filename, "kexpickup.txt");
        else
            Bsnprintf(filename, sizeof(filename), "kexpickup_%s.txt", KexLanguage_Code());
        int fil = kopen4loadfrommod(filename, 0);
        // Converted directories made by older builds only carry English.
        if (fil == -1 && language != 0)
            fil = kopen4loadfrommod("kexpickup.txt", 0);
        if (fil != -1)
        {
            int const len = min(kfilelength(fil), (int)sizeof(s_table) - 1);
            kread(fil, s_table, len);
            s_table[len] = 0;
            kclose(fil);
        }
    }
    if (!s_table[0])
        return NULL;

    char const *p = s_table;
    while (*p)
    {
        char const *eol = Bstrchr(p, '\n');
        int const linelen = eol ? (int)(eol - p) : (int)Bstrlen(p);
        char line[192];
        Bstrncpyz(line, p, min(linelen + 1, (int)sizeof(line)));

        char *sp = Bstrchr(line, ' ');
        if (sp)
        {
            *sp = 0;
            if (Batoi(line) == lotag)
            {
                Bstrncpyz(s_result, sp + 1, sizeof(s_result));
                for (char *q = s_result; *q; q++)
                    if (*q == '\r' || *q == '\n') { *q = 0; break; }
                return s_result[0] ? s_result : NULL;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return NULL;
}

// Debug aid shared with the other merged games: NNB_CP_CAPTURE=<frames> saves one
// screenshot that many drawn frames in, so a Powerslave run -- in a level or
// sitting on the menu -- can be checked visually without a human at the keyboard.
void Exhumed_CaptureFrame(void)
{
    static int32_t autoCaptureFrames = -1;

    if (autoCaptureFrames < 0)
    {
        char const *const env = Bgetenv("NNB_CP_CAPTURE");
        autoCaptureFrames = env != NULL ? Batoi(env) : 0;
    }

    if (autoCaptureFrames > 0 && --autoCaptureFrames == 0)
        videoCaptureScreen("cpshot0000.png", 0);
}

// How far the weapon's sway goes on in a tick the player moves (bobangle).
// The remaster exposes g_viewBobSpeed as a 0.5..10.0 multiplier; outside KEX
// mode the original phase step byte-for-byte.
int PlayerBobStep(void)
{
    return g_kexMode ? max(1, (int)(56.f * clamp(kex_view_bob_speed, .5f, 10.f) + .5f)) : 56;
}


static void GameMove(void)
{
    struct depth_t { depth_t() { ++g_exSimDepth; } ~depth_t() { --g_exSimDepth; } } const depth;
    FixPalette();

    // Actors are drawn between the old and newly simulated 30 Hz poses (as
    // KEX does; NNBuild: classic sessions too, view.cpp). Slot lifecycle
    // callbacks keep a newly spawned sprite from borrowing a removed sprite's
    // pose.
    insertsprite_callback = KexView_SpriteInserted;
    deletesprite_callback = KexView_SpriteDeleted;
    KexView_SnapshotSprites();

    if (levelnum == kMap20)
    {
        if (lCountDown <= 0)
        {
            for (int i = 0; i < nTotalPlayers; i++) {
                nPlayerLives[i] = 0;
            }

            if (!ExDemo_Watching())
                DoFailedFinalScene();
            levelnew = 100;

            return;
        }
        // Pink section
        lCountDown--;
        DrawClock();

        if (nRedTicks)
        {
            nRedTicks--;

            if (nRedTicks <= 0) {
                DoRedAlert(0);
            }
        }

        nAlarmTicks--;
        nButtonColor--;

        if (nAlarmTicks <= 0) {
            DoRedAlert(1);
        }
    }

    // YELLOW SECTION
    MoveThings();


    obobangle = bobangle;

    if (totalvel[nLocalPlayer] == 0)
    {
        bobangle = 0;
    }
    else
    {
        bobangle += PlayerBobStep();
        bobangle &= kAngleMask;
    }

    UpdateCreepySounds();

    // loc_120E9:
    totalmoves++;
    moveframes--;
}

static void RunReadyTicks()
{
    tclocks += moveframes * 4;
    while (moveframes > 0 && levelnew < 0)
    {
        moveframes = ExNet_StreamTick(moveframes);
        if (!moveframes)
            break;

        ExNet_LoadTickInputs();
        ExDemo_TickBegin();
        GameMove();
        ExNet_EndTick();
        ExDemo_TickEnd();
    }
}

// Both classic and remaster menus pump HandleAsync, including their submenus.
// Publish idle input and consume authoritative ticks while the UI owns the keys.
static void ServiceNetworkMenu()
{
    networkMenuActive = false;
    if (ExNet_Enabled() && levelnew < 0)
    {
        if (ExNet_WantsInput())
        {
            auto &input = sPlayerInput[nLocalPlayer];
            input = {};
            input.nItem = input.nTarget = -1;
            input.buttons = kButtonMenu;
            input.horizon = nVertPan[nLocalPlayer];
        }

        ototalclock = totalclock;
        moveframes = clamp(((int)totalclock - (int)tclocks2) / 4, 0, 8);
        if (moveframes)
            tclocks2 = totalclock;
        ExNet_Update();
        moveframes = ExNet_MoveFrames(moveframes);
        RunReadyTicks();
    }
    networkMenuActive = true;
}

#if defined(_WIN32) && defined(DEBUGGINGAIDS)
// See FILENAME_CASE_CHECK in cache1d.c
static int32_t check_filename_casing(void)
{
    return 1;
}
#endif

void PatchDemoStrings()
{
    if (!ISDEMOVER)
        return;

    if (EXHUMED) {
        gString[60] = "PICK UP A COPY OF EXHUMED";
        nBeforeScene[4] = 3;
    }
    else {
        gString[60] = "PICK UP A COPY OF POWERSLAVE";
    }

    gString[61] = "TODAY TO CONTINUE THE ADVENTURE!";
    gString[62] = "MORE LEVELS, NASTIER CREATURES";
    gString[63] = "AND THE EVIL DOINGS OF THE";
    gString[64] = "KILMAAT AWAIT YOU IN THE FULL";
    gString[65] = "VERSION OF THE GAME.";
    gString[66] = "TWENTY LEVELS, PLUS 12 NETWORK";
    gString[67] = "PLAY LEVELS CAN BE YOURS!";
    gString[68] = "END";
}

void ExitGame()
{
    ExDemo_Stop();

    FadeSong();
    if (CDplaying()) {
        fadecdaudio();
    }

    StopAllSounds();
    StopLocalSound();

    if (bSerialPlay)
    {
        if (nNetPlayerCount != 0) {
            bSendBye = kTrue;
            UpdateSerialInputs();
        }
    }
    else
    {
        // NNBuild multiplayer: announce the leave on the reliable channel and
        // let it drain, so the peers drop this player at an agreed tick instead
        // of stalling forever waiting for input that will never come.
        if (ExNet_Enabled())
        {
            ExNet_SendQuit();
            ExNet_Shutdown();
        }
        else if (nNetPlayerCount != 0)
        {
            SendGoodbye();
        }
    }

    ShutDown();
}

static int32_t nonsharedtimer;

int Exhumed_app_main(int argc, char const* const* argv)
{
    ExNet_CaptureLaunch(argc, argv);
    char buffer[BMAX_PATH];
    int noMusic = 0;
#ifdef _WIN32
#ifndef DEBUGGINGAIDS
    if (!G_CheckCmdSwitch(argc, argv, "-noinstancechecking") && !windowsCheckAlreadyRunning())
    {
#ifdef EDUKE32_STANDALONE
        if (!wm_ynbox(APPNAME, "It looks like " APPNAME " is already running.\n\n"
#else
        if (!wm_ynbox(APPNAME, "It looks like the game is already running.\n\n"
#endif
                      "Are you sure you want to start another copy?"))
            return 3;
    }
#endif

#ifndef USE_PHYSFS
#ifdef DEBUGGINGAIDS
    extern int32_t (*check_filename_casing_fn)(void);
    check_filename_casing_fn = check_filename_casing;
#endif
#endif
#endif

    G_ExtPreInit(argc, argv);

#ifdef __APPLE__
    if (!g_useCwd)
    {
        char cwd[BMAX_PATH];
        char *homedir = Bgethomedir();
        if (homedir)
            Bsnprintf(cwd, sizeof(cwd), "%s/Library/Logs/" APPBASENAME ".log", homedir);
        else
            Bstrcpy(cwd, APPBASENAME ".log");
        OSD_SetLogFile(cwd);
        Xfree(homedir);
    }
    else
#endif
    OSD_SetLogFile(APPBASENAME ".log");

    OSD_SetFunctions(NULL,
                     NULL,
                     NULL,
                     NULL,
                     NULL,
                     GAME_clearbackground,
                     BGetTime,
                     GAME_onshowosd);

    wm_setapptitle(APPNAME);

    LOG_F(INFO, APPNAME " %s", s_buildRev);
    PrintBuildInfo();

    int i;

    int stopTitle = kFalse;
    levelnew = 1;

    wConsoleNode = 0;

    int nMenu = 0; // TEMP
    int lateJoinRestored = 0;

    char const *startupCommands[16];    // NNBuild: -cmd
    int numStartupCommands = 0;

    // NNBuild: argv index of the first mmulti token after -net (0 = no -net).
    // Everything from there on belongs to the transport, not to us.
    int firstnet = 0;

    // NNBuild: the shared multiplayer flags every game accepts identically
    // (--advertise/--lobbylist/--joinlobby/--netfile/--headless/--dedicated/
    // --nplayers/--startnow/--wait/--latejoin). Exhumed takes its server role from the
    // mmulti args, so networkMode stays NULL; the auto-start knobs are collected
    // here and handed to the netcode once parsing is done.
    int netDedicated = 0, netStartNow = 0, netWait = 0, netLateJoin = 0, netStartNowPlayers = 2, netAsync = 1;
    nnb_netarg_ctx const exNetArg = {
        &netDedicated, 1, 0,
        &g_noSetup, NULL,
        &netStartNow, &netStartNowPlayers, &netWait, kMaxPlayers,
        ExNet_SetAdvertise, ExNet_QueryLobby, NULL, ExNet_AddNetFile,
        &netAsync
    };

    // Check for any command line arguments
    for (i = 1; i < argc; i++)
    {
        const char *pChar = argv[i];

        if ((*pChar == '-')
#ifdef _WIN32
            || (*pChar == '/')
#endif
            )
        {
            pChar++;
            //strlwr(pChar);

            // NNBuild: accept the canonical "--flag" spelling for every
            // NNBuild multiplayer flag, not just the one-dash form. pChar has
            // had exactly one dash removed, so a "--joinlobby" still reads as
            // "-joinlobby" here and used to fall through to the shared NNB_NetArg
            // handler -- which accepted and swallowed it without doing anything,
            // because Exhumed passes NULL for that hook. Compare the net flags
            // against the fully-undashed token instead.
            const char *pOpt = (*pChar == '-') ? pChar + 1 : pChar;

            if (!Bstrcasecmp(pChar, "?") || !Bstrcasecmp(pChar, "help") || !Bstrcasecmp(pChar, "-help")) {
                PrintHelp();
            }
            // ---- NNBuild multiplayer -------------------------------------
            else if (!Bstrcasecmp(pOpt, "net"))
            {
                firstnet = i + 1;
                break;              // the rest of argv is mmulti's
            }
            else if (!Bstrcasecmp(pOpt, "name") && i + 1 < argc)
            {
                ExNet_SetPlayerName(argv[++i]);
            }
            // --respawn <n>, as in the other games (2: items, 3: inventory;
            // anything but 0 here): a network game's picked up items come
            // back on every level, not only on the multiplayer levels.
            else if (!Bstrcasecmp(pOpt, "respawn") && i + 1 < argc)
            {
                ExNet_SetRespawn(Batoi(argv[++i]) != 0 || strpbrk(argv[i], "23x") != nullptr);
            }
            else if (!Bstrcasecmp(pOpt, "color") && i + 1 < argc)
            {
                ExNet_SetPlayerColor(Batoi(argv[++i]));
            }
            else if (!Bstrcasecmp(pOpt, "punchto") && i + 1 < argc)
            {
                ExNet_SetPunchTarget(argv[++i]);
            }
            else if (!Bstrcasecmp(pOpt, "masteraddr") && i + 1 < argc)
            {
                ExNet_SetMasterAddr(argv[++i]);
            }
            else if (!Bstrcasecmp(pOpt, "joinlobby") || !Bstrcasecmp(pOpt, "jl"))
            {
                if (i + 1 < argc) ExNet_SetAutoJoin(argv[++i]);
                g_noSetup = 1;
            }
            else if (!Bstrcasecmp(pOpt, "latejoin") || !Bstrcasecmp(pOpt, "lj"))
            {
                netLateJoin = 1;
            }
            else if (int const nc = NNB_NetArg(&exNetArg, pOpt, (i + 1 < argc) ? argv[i + 1] : NULL))
            {
                i += nc - 1;        // the for-loop does the other ++
            }
            // ------------------------------------------------------------------
            else if (!Bstrcasecmp(pOpt, "cmd") && i + 1 < argc)
            {
                // NNBuild: -cmd <console command>, run once the settings are
                // read (the web page's ?cmd= uses it)
                ++i;
                if (numStartupCommands < ARRAY_SSIZE(startupCommands))
                    startupCommands[numStartupCommands++] = argv[i];
            }
            else if (Bstrcasecmp(pOpt, "nocreatures") == 0) {
                bNoCreatures = kTrue;
            }
            else if (Bstrcasecmp(pOpt, "nosound") == 0) {
                bNoSound = kTrue;
            }
            else if (Bstrcasecmp(pOpt, "nomusic") == 0) {
                noMusic = 1;
            }
            else if (Bstrcasecmp(pOpt, "record") == 0)
                Bstrcpy(g_nnbDemoRecord, "auto");   // (matchdemo.cpp; NNBuild's launcher has taken it already)
            else if (Bstrcasecmp(pChar, "playback") == 0)
            {
                // (A recording of the original game.)
                hVCRRead = kopen4loadfrommod("DATA.VCR", 0);
                if (hVCRRead >= 0) {
                    bPlayback = kTrue;
                    doTitle = kFalse;
                }
                else {
                    LOG_F(ERROR, "Can't open demo file DATA.VCR for playback");
                }
            }
            else if (Bstrncasecmp(pOpt, "map", 3) == 0 && (pOpt[3] || i + 1 < argc))
            {
                // NNBuild: this used to compare the whole token against "map"
                // and then read the filename from pChar+4 -- i.e. from one past
                // the terminating NUL of a token that had to be exactly "-map".
                // No spelling of the flag could ever name a file. Accept both
                // "-map<file>" and "-map <file>".
                Bstrncpyz(gUserMapFilename, pOpt[3] ? pOpt + 3 : argv[++i], sizeof(gUserMapFilename));

                bUserMap = true;
                doTitle = kFalse;
            }
            else if (Bstrcasecmp(pOpt, "cfg") == 0 && i + 1 < argc)
            {
                // NNBuild: "-cfg" was only ever in the (commented-out) help
                // text; the game read and wrote APPBASENAME.cfg whatever was
                // passed, so a test launch meant to use its own file rewrote
                // the player's config on a clean exit. Parsed before
                // CONFIG_ReadSetup(), the name reaches every read and write.
                Bstrncpyz(setupfilename, argv[++i], BMAX_PATH);
            }
            else if (Bstrncasecmp(pChar, "null", 4) == 0)
            {
                pChar += 4;

                bSerialPlay = kTrue;
                nNetPlayerCount = 1;
                nTotalPlayers = 2;

                doTitle = kFalse;

                char ch = *pChar;

                // bjd - unused/unfished code in original .exe?
                switch (ch - 1)
                {
                    default:
                        break;

                    case 0:
                    case 1:
                    case 2:
                    case 3:
                        break;
                }

                if (forcelevel < 0)
                {
                    forcelevel = levelnew;
                }
            }
            else if (Bstrcasecmp(pChar, "modem") == 0)
            {
                bModemPlay = kTrue;
                bSerialPlay = kTrue;
                nNetPlayerCount = 1;
                nTotalPlayers = 2;

                doTitle = kFalse;

                if (forcelevel < 0) {
                    forcelevel = levelnew;
                }
            }
            else if (Bstrcasecmp(pChar, "network") == 0)
            {
                nNetPlayerCount = -1;
                forcelevel = levelnew;
                bModemPlay = kFalse;
                bSerialPlay = kFalse;

                doTitle = kFalse;
            }
            else if (Bstrcasecmp(pChar, "setup") == 0) {
                g_commandSetup = 1;
            }
            else if (Bstrcasecmp(pChar, "nosetup") == 0) {
                g_noSetup = 1;
                g_commandSetup = 0;
            }
            else if (Bstrcasecmp(pChar, "quick") == 0) {
                doTitle = kFalse;
            }
            else if (Bstrcasecmp(pChar, "noautoload") == 0)
            {
                LOG_F(INFO, "Autoload disabled");
                g_noAutoLoad = 1;
            }
            else if (Bstrcasecmp(pChar, "cachesize") == 0)
            {
                if (argc > i + 1)
                {
                    uint32_t j = Batol(argv[i + 1]);
                    MAXCACHE1DSIZE = j << 10;
                    LOG_F(INFO, "Cache size: %dkB", j);
                    i++;
                }
            }
            else if (Bstrcasecmp(pChar, "gamegrp") == 0)
            {
                if (argc > i + 1)
                {
                    clearGrpNamePtr();
                    g_grpNamePtr = dup_filename(argv[i + 1]);
                    i++;
                }
            }
            else if (Bstrcasecmp(pChar, "g") == 0)
            {
                if (argc > i + 1)
                {
                    G_AddGroup(argv[i + 1]);
                    i++;
                }
            }
            else if (Bstrcasecmp(pOpt, "nologo") == 0 || Bstrcasecmp(pOpt, "nlogo") == 0)
            {
                // NNBuild: skip the logo/title sequence and go straight to
                // the menu, the same flag the other merged games accept.
                doTitle = kFalse;
                stopTitle = kTrue;
            }
            else if (Bstrcasecmp(pOpt, "kex") == 0 && i + 1 < argc)
            {
                g_kexMode = 1;
                // NNBuild: -kex <dir> points at a Nightdive PowerSlave
                // Exhumed install and mounts its PowerslaveEX.kpf, which is a
                // plain zip the Build engine reads natively. That is where the
                // levels converted by source/exhumed/tools/kexmap.py get their
                // textures from -- straight out of the remaster's archive, with
                // nothing copied and no palette reduction.
                char const *kexdir = argv[++i];
                char kpf[BMAX_PATH];
                Bsnprintf(kpf, sizeof(kpf), "%s/PowerslaveEX.kpf", kexdir);
                LOG_F(INFO, "Kex data: %s", kpf);
                G_AddGroup(kpf);
                // The soundtrack sits beside the .kpf rather than inside it.
                G_AddPath(kexdir);
            }
            else if (Bstrcasecmp(pChar, "h") == 0)
            {
                if (argc > i + 1)
                {
                    G_AddDef(argv[i + 1]);
                    i++;
                }
            }
            else if (Bstrcasecmp(pChar, "j") == 0)
            {
                if (argc > i + 1)
                {
                    G_AddPath(argv[i + 1]);
                    i++;
                }
            }
            else if (Bstrcasecmp(pChar, "mh") == 0)
            {
                if (argc > i + 1)
                {
                    G_AddDefModule(argv[i + 1]);
                    i++;
                }
            }
            else
            {
                char c = tolower(*pChar);

                switch (c)
                {
                    case 'h':
                        SetHiRes();
                        break;
#if 0
                    case 's':
                        socket = atoi(pChar + 1);
                        break;
#endif
                    case 't':
                        nNetTime = atoi(pChar + 1);
                        if (nNetTime < 0) {
                            nNetTime = 0;
                        }
                        else {
                            nNetTime = nNetTime * 1800;
                        }
                        break;
                    default:
                    {
                        if (isdigit(c))
                        {
                            levelnew = atoi(pChar);
                            forcelevel = levelnew;

                            doTitle = kFalse;

                            LOG_F(INFO, "Jumping to level %d...", levelnew);
                        }
                        break;
                    }
                }
            }
        }
    }

    if (nNetPlayerCount && forcelevel == -1) {
        forcelevel = 1;
    }

    // NNBuild: hand the parsed multiplayer knobs to the netcode. A dedicated
    // server auto-starts with whoever is present (that is what makes it
    // dedicated) unless --wait was given to hold it in the lobby.
    ExNet_SetStartNowPlayers(netStartNowPlayers);
    ExNet_SetStartNow(netStartNow || (netDedicated && !netWait));
    ExNet_SetWait(netWait);
    ExNet_SetLateJoin(netLateJoin);
    ExNet_SetAsync(netAsync);   // --async (the default) / --lockstep: the host's choice

    // This needs to happen afterwards, as G_CheckCommandLine() is where we set
    // up the command-line-provided search paths (duh).
    G_ExtInit();

    if (!g_useCwd)
        G_AddSearchPaths();

#if defined(RENDERTYPEWIN) && defined(USE_OPENGL)
    if (forcegl) LOG_F(INFO, "GL driver blacklist disabled.");
#endif

    // used with binds for fast function lookup
    hash_init(&h_gamefuncs);
    for (bssize_t i=kMaxGameFunctions-1; i>=0; i--)
    {
        if (gamefunctions[i][0] == '\0')
            continue;

        hash_add(&h_gamefuncs,gamefunctions[i],i,0);
    }

#ifdef STARTUP_SETUP_WINDOW
    int const readSetup =
#endif
    CONFIG_ReadSetup();

    if (enginePreInit())
    {
        wm_msgbox("Build Engine Initialization Error",
                  "There was a problem initializing the Build engine: %s", engineerrstr);
        LOG_F(ERROR, "app_main: There was a problem initializing the Build engine: %s", engineerrstr);
        Bexit(2);
    }

    if (Bstrcmp(setupfilename, kSetupFilename))
        LOG_F(INFO, "Using config file \"%s\".",setupfilename);

    G_ScanGroups();

#ifdef STARTUP_SETUP_WINDOW
    // NNBuild: -nosetup must also skip the first-run (readSetup<0) startup window,
    // else a fresh config hangs on a setup dialog we don't ship for this game.
    // Matches the SW, Blood and RR fixes.
    if ((readSetup < 0 && !g_noSetup) || (!g_noSetup && gSetup.forcesetup) || g_commandSetup)
    {
        if (quitevent || !startwin_run())
        {
            engineUnInit();
            Bexit(0);
        }
    }
#endif

    initgroupfile(defaultpk3filename);
    G_LoadGroups(!g_noAutoLoad && !gSetup.noautoload);

    PatchDemoStrings();

    // Decrypt strings code would normally be here
#if 0

    for (int i = 0; ; i++)
    {
        int j = i - 1;

        while (j >= 0)
        {
            if (gString_Enc[i] == gString_Enc[j]) {
                break;
            }

            j--;
        }

        if (j < 0)
        {
            int k = 0;

            while (1)
            {
                uint8_t v27 = gString_Enc[i + k];
                if (v27)
                {
                    gString_Enc[i + k] = v27 ^ 0xFF;

                    k++;
                }
                else {
                    break;
                }


            }

//			strupr(gString[j]);

            int blah = 123;
//			if (!strcmp(*(char **)((char *)gString + v29), "EOF", v27, v30))
//				break;
        }
    }
#endif

    // loc_115F5:
    nItemTextIndex = FindGString("ITEMS");
    nFirstPassword = FindGString("PASSWORDS");
    nFirstPassInfo = FindGString("PASSINFO");

    // count the number of passwords available
    for (nPasswordCount = 0; strlen(gString[nFirstPassword+nPasswordCount]) != 0; nPasswordCount++)
    {
    }

    ResetPassword();

    // GetCurPal(NULL);

    CONFIG_WriteSetup(1);
    CONFIG_ReadSetup();

    LOG_F(INFO, "Initializing OSD...");

    Bsprintf(buffer, APPNAME " %s", s_buildRev);
    OSD_SetVersion(buffer, 10,0);
    OSD_SetParameters(0, 0, 0, 0, 0, 0, OSD_ERROR, OSDTEXT_RED, OSDTEXT_DARKRED, gamefunctions[gamefunc_Show_Console][0] == '\0' ? OSD_PROTECTED : 0);
    registerosdcommands();

    SetupInput();

	/*
    char *const setupFileName = Xstrdup(setupfilename);
    char *const p = strtok(setupFileName, ".");

    if (!p || !Bstrcmp(setupfilename, kSetupFilename))
        Bsprintf(buffer, "settings.cfg");
    else
        Bsprintf(buffer, "%s_settings.cfg", p);

    Xfree(setupFileName);
	*/

    OSD_Exec(CONFIG_CvarsFilename());
    OSD_Exec(APPBASENAME "_autoexec.cfg");

    CONFIG_SetDefaultKeys(g_kexMode ? kexkeydefaults : keydefaults, true);

    system_getcvars();

    // Game selection can change the process working directory, so -usecwd is
    // not enough to contain an unattended capture.  Keep this test-only
    // override after cvars load: it neither changes a player's saved setting
    // nor affects ordinary screenshots.
    char const *const screenshotDir = Bgetenv("NNB_SCREENSHOT_DIR");
    if (screenshotDir && screenshotDir[0])
        Bstrncpyz(screenshot_dir, screenshotDir, sizeof(screenshot_dir));

    for (i = 0; i < numStartupCommands; i++)
        OSD_Dispatch(startupCommands[i]);

#ifdef __EMSCRIPTEN__
    // The settings are written when the game is quit, and a web page is not
    // quit: its tab is closed. The page has them written as it is hidden
    // (platform/web/index.html); menu_Menu does after a change of the volume.
    g_saveSettings = [] { CONFIG_WriteSetup(2); };
#endif

    // Like the sibling games, command-line muting wins over every setup/cvar
    // source.  It must happen after OSD_Exec(), otherwise mus_enabled from a
    // profile turns the track loader back on.
    if (noMusic)
        MusicToggle = 0;

    if (nNetPlayerCount == -1)
    {
        nNetPlayerCount = nCfgNetPlayers - 1;
        nTotalPlayers += nNetPlayerCount;
    }

    // loc_116A5:

#if 0
    if (nNetPlayerCount)
    {
        InitInput();
        forcelevel = nStartLevel;
        nNetTime = 1800 * nTimeLimit;

        if (nNetTime == 0) {
            nNetTime = -1;
        }

        int nWaitTicks = 0;

        if (!bSerialPlay)
        {
            if (InitNet(socket, nTotalPlayers))
            {
                DebugOut("Found network players!\n");
                nWaitTicks = 30;
            }
            else
            {
                AbortNetworkPlay();
                DebugOut("Network play aborted\n");
                LOG_F(INFO, "Network play aborted");
                nWaitTicks = 60;
            }

            WaitTicks(nWaitTicks);
        }
    }
#endif

    // NNBuild multiplayer: bring the mmulti transport up here, after the
    // group files are mounted (so a joiner can receive and mount a mod GRP) but
    // before InstallEngine() reads the ART, and before the title sequence -- a
    // networked launch skips straight to the level.
    ExNet_Connect(argc, argv, firstnet);

    if (ExNet_Enabled())
    {
        ExNet_SendGameFiles(-1);        // host streams --netfile GRPs + the usermap
        ExNet_ReceiveGameFiles();       // joiner blocks here until they have landed

        doTitle = kFalse;
        stopTitle = kTrue;
        if (forcelevel < 0)
            forcelevel = 1;
    }

    // temp - moving InstallEngine(); before FadeOut as we use nextpage() in FadeOut
    InstallEngine();
    ExNet_ScriptInit();     // NNBuild: --js, the script runtime with this game's services (nnbnet.cpp)

    const char *deffile = G_DefFile();
    uint32_t stime = timerGetTicks();
    if (!loaddefinitionsfile(deffile))
    {
        uint32_t etime = timerGetTicks();
        LOG_F(INFO, "Definitions file \"%s\" loaded in %d ms.", deffile, etime-stime);
    }
    loaddefinitions_game(deffile, FALSE);


    if (enginePostInit())
        ShutDown();

    g_frameDelay = calcFrameDelay(r_maxfps);

    // loc_11745:
//    FadeOut(0);
//	InstallEngine();
    KB_Startup();
    InitView();
    InitFX();
    LoadFX();
    setCDaudiovolume(MusicVolume);
    seq_LoadSequences();
    InitStatus();
    InitTimer();

    for (i = 0; i < kMaxPlayers; i++) {
        nPlayerLives[i] = kDefaultLives;
    }

    nBestLevel = 0;

    LoadSaveSetup();
    UpdateScreenSize();

    EraseScreen(overscanindex);
    ResetEngine();
    EraseScreen(overscanindex);

    ResetView();
    GrabPalette();

    if (bSerialPlay && !InitSerial()) {
        bail2dos("Unable to connect");
    }

    ExWeb_HoldMouse(false);

    if (doTitle && !g_nnbDemoPlay[0])       // (a demo begins at once)
    {
        while (!stopTitle)
        {
            DoTitle();
            stopTitle = kTrue;
        }
    }
    // loc_11811:
    if (forcelevel > -1 && !g_nnbDemoPlay[0])
    {
        levelnew = forcelevel;
        goto STARTGAME1;
    }
    // no forcelevel specified...
    if (bPlayback || bUserMap)
    {
        goto STARTGAME1;
    }
MENU:
    ExDemo_Stop();
    if (g_nnbDemoPlay[0] && !ExNet_Enabled())
    {
        ExDemo_PlayFile();
        goto MENU;
    }
    SavePosition = -1;
    ExWeb_HoldMouse(false);
    nMenu = menu_Menu(0);

    // NNBuild: in Kex mode a new game means the remaster's campaign, not
    // the original game's LEV1. The level comes from the overworld the menu
    // just showed; the converter also writes the campaign's opening map out of
    // the remaster's own mapInfo.txt, as the fallback.
    if (nMenu == 1 && g_kexMode && !bUserMap)
    {
        char const *pick = KexMenu_ChosenMap();
        char name[BMAX_PATH] = "";

        if (pick)
            Bstrncpyz(name, pick, sizeof(name));
        else
        {
            int const fil = kopen4loadfrommod("kexstart.txt", 0);
            if (fil != -1)
            {
                int const len = min(kfilelength(fil), (int)sizeof(name) - 1);
                kread(fil, name, len);
                kclose(fil);
                for (char *p = name; *p; p++)
                    if (*p == '\r' || *p == '\n') { *p = 0; break; }
            }
        }

        if (name[0])
        {
            Bstrncpyz(gUserMapFilename, name, sizeof(gUserMapFilename));
            bUserMap = true;
            LOG_F(INFO, "Kex campaign: starting at %s", gUserMapFilename);
        }
    }

    switch (nMenu)
    {
    case -1:
        goto MENU;
    case 0:
        goto EXITGAME;
    case 3:
        forcelevel = 0;
        goto STARTGAME2;
    case 9:
        hVCRRead = kopen4loadfrommod("DEMO.VCR", 0);
        if (hVCRRead < 0) {
            goto MENU;
        }

        InitRandom();
        bInDemo = kTrue;
        bPlayback = kTrue;

        KB_FlushKeyboardQueue();
        KB_ClearKeysDown();
        break;
    }
STARTGAME1:
    levelnew = 1;
    levelnum = 1;
    if (!nNetPlayerCount) {
        FadeOut(0);
    }
STARTGAME2:
    bool cdSuccess;
    bCamera = kFalse;
    ClearCinemaSeen();

    // A mid-level client has already mounted the host's assets at this point.
    // Loading the EXSN image replaces the current world and supplies the
    // original players; do not build a blank level or re-run their spawn code.
    if (ExNet_IsLateJoiner())
    {
        if (!ExNet_LoadLateJoinSnapshot())
        {
#ifdef __EMSCRIPTEN__
            ExNet_WebBackToMenu("Cannot join the running match.");
#endif
            goto EXITGAME;
        }
        lateJoinRestored = 1;
        goto LATEJOIN_READY;
    }

    PlayerCount = 0;
    lastlevel = -1;

    for (i = 0; i < nTotalPlayers; i++)
    {
        int nPlayer = GrabPlayer();
        if (nPlayer < 0) {
            bail2dos("Can't create local player\n");
        }

        InitPlayerInventory(nPlayer);

        if (i == wConsoleNode) {
            PlayerList[nPlayer].someNetVal = -3;
        }
        else {
            PlayerList[nPlayer].someNetVal = -4;
        }
    }

    nNetMoves = 0;

    if (bPlayback)
    {
        menu_GameLoad2(hVCRRead, true);
        levelnew = GameStats.nMap;
        levelnum = GameStats.nMap;
        forcelevel = GameStats.nMap;
    }

    if (forcelevel > -1)
    {
        // YELLOW SECTION
        levelnew = forcelevel;
        UpdateInputs();
        forcelevel = -1;

        goto LOOP3;
    }

    // PINK SECTION
    UpdateInputs();
    nNetMoves = 1;

    if (nMenu == 2)
    {
        levelnew = 1;
        levelnum = 1;
        levelnew = menu_GameLoad(SavePosition);
        lastlevel = -1;
    }

    nBestLevel = levelnew - 1;
LOOP1:

    if (nPlayerLives[nLocalPlayer] <= 0) {
        goto MENU;
    }
    if (levelnew > 99) {
        goto EXITGAME;
    }
    if (!bInDemo && levelnew > nBestLevel && levelnew != 0 && levelnew <= kMap20 && SavePosition > -1) {
        menu_GameSave(SavePosition);
    }
LOOP2:
    // NNBuild: showmap() is the classic port's own level-map screen. In Kex
    // mode the overworld has already been shown and a level chosen, so putting
    // this up as well means picking a level twice -- and its return value is a
    // level NUMBER, which would override the map the overworld just chose.
    if (!g_kexMode && !nNetPlayerCount && !bPlayback && levelnew > 0 && levelnew <= kMap20) {
        levelnew = showmap(levelnum, levelnew, nBestLevel);
    }

    if (levelnew > nBestLevel) {
        nBestLevel = levelnew;
    }
LOOP3:
    while (levelnew != -1)
    {
        // BLUE
        if (CDplaying()) {
            fadecdaudio();
        }

        if (levelnew == kMap20)
        {
            lCountDown = 81000;
            nAlarmTicks = 30;
            nRedTicks = 0;
            nClockVal = 0;
            nEnergyTowers = 0;
        }

        if (!LoadLevel(levelnew)) {
            // TODO "Can't load level %d...\n", nMap;
            goto EXITGAME;
        }
        levelnew = -1;
    }
    /* don't restore mid level savepoint if re-entering just completed level
    if (nNetPlayerCount == 0 && lastlevel == levelnum)
    {
        RestoreSavePoint(nLocalPlayer, &initx, &inity, &initz, &initsect, &inita);
    }
    */
    lastlevel = levelnum;
    KexCheckpoint_WorldLoaded();

    for (i = 0; i < nTotalPlayers; i++)
    {
        if (!KexCheckpoint_PrepareSpawn(i))
        {
            SetSavePoint(i, initx, inity, initz, initsect, inita);
            KexTravel_PrepareSpawn(i, inita);
        }
        RestartPlayer(i);
        InitPlayerKeys(i);
        KexCampaign_FinishSpawn(i);
        KexCheckpoint_CaptureEntry(i);
        KexCheckpoint_FinishSpawn(i);
    }

LATEJOIN_READY:
    ExDemo_LevelLoaded();
    UpdateScreenSize();
    fps = 0;
    lastfps = 0;
    InitStatus();
    ResetView();
    if (!lateJoinRestored)
    {
        ResetEngine();
        totalmoves = 0;
    }
    GrabPalette();
    if (!lateJoinRestored)
        ResetMoveFifo();
    moveframes = 0;
    bInMove = kFalse;
    tclocks = totalclock;
    nPlayerDAng = 0;
    lPlayerXVel = 0;
    lPlayerYVel = 0;
    movefifopos = movefifoend;

    RefreshStatus();

    if (bSerialPlay) {
        ClearSerialInbuf();
    }

    mysetbrightness((uint8_t)nGamma);
    tclocks2 = totalclock;
    CONTROL_BindsEnabled = 1;
    ExWeb_HoldMouse(!bPlayback);

    // Normal level loads meet at the startup barrier. A late-join world was
    // already frozen, promoted and rebased by ExNet_LoadLateJoinSnapshot(), so
    // waiting here would deadlock against peers already resuming the level.
    if (!lateJoinRestored)
        ExNet_LevelStart();
    tclocks = tclocks2 = totalclock;

    // Drop the previous map's loop when changing directly to another level.
    // Kex keeps its own transition logic and Ramses speech is a separate stream.
    if (!g_kexMode)
        StopCDMusic();
    cdSuccess = true;
    lateJoinRestored = 0;
    // Game Loop
    while (1)
    {
        if (levelnew >= 0)
        {
            CONTROL_BindsEnabled = 0;
            goto LOOP1;
        }

        HandleAsync();
        OSD_DispatchQueued();
        if (g_nnbDemoPlay[0] && !ExNet_Enabled())
        {
            CONTROL_BindsEnabled = 0;
            goto MENU;              // NNBuild: a demo is asked for in the running game
        }
        NNBJS_RunFrame(!bPause);    // NNBuild: scripts' timers, events, player commands
        NNBJS_DispatchCommands();   // and the console commands they asked for

        // mus_enabled is live in the remaster's Audio Settings.  Future
        // tracks already honour it; stop an existing soundtrack too, without
        // cutting the Ramses dialogue stream that shares this mixer.
        if (!MusicToggle)
            StopCDMusic();

        // Section B
        // Music is cosmetic and each peer chooses the same level track. The
        // old multiplayer guard left every networked user map silent.
        if (cdSuccess && !CDplaying() && !nFreeze
            && !bNoSound && MusicToggle)
        {
            // NNBuild: in Kex mode every level names its own track in the
            // remaster's mapInfo.txt; the converter writes those out beside the
            // maps. Falling back to the CD track numbering would play whatever
            // the original game's level N used, which is a different level.
            char const *const kexTrack = g_kexMode ? Kex_MusicForMap(gUserMapFilename) : NULL;

            if (kexTrack)
            {
                // Attempt the level's track exactly once. This block runs every
                // frame until it reports success, and a failed attempt used to
                // leave cdSuccess false -- so with music disabled, or any other
                // reason FX_Play refuses, it re-read a 14 MB ogg and allocated a
                // fresh buffer on every single frame. That thrash was what put a
                // band of RGB noise along the top of the screen; the original
                // playCDtrack() never showed it only because the track files it
                // asks for do not exist, so it fails at the open and costs
                // nothing.
                // With sound off the FX system is never brought up, and handing
                // it a 14 MB buffer is what corrupts the frame.  -nomusic and
                // mus_enabled follow the same single-attempt path without
                // loading the track at all.
                static char lastTried[BMAX_PATH];
                if (Bstrcmp(lastTried, kexTrack))
                {
                    Bstrncpyz(lastTried, kexTrack, sizeof(lastTried));
                    if (!bNoSound && MusicToggle)
                        playMusicFile(kexTrack, true);
                }
                cdSuccess = true;
            }
            else
            {
                int nTrack = levelnum;
                if (nTrack != 0) {
                    nTrack--;
                }

                cdSuccess = (!g_kexMode && playMapMusic(bUserMap ? gUserMapFilename : nullptr, levelnum))
                            || playCDtrack((nTrack % 8) + 11, true);
            }
        }

        // NNB_KEX_MUSIC_STOP_TEST=1: wait for the real level track, then
        // exercise the same live mus_enabled transition as Audio Settings.
        // TOMB starts its soundtrack before the Ramses dialogue, so a passing
        // test also proves the dialogue-safe StopCDMusic() classification.
        static int musicStopTest = -1, musicStopStart = -1;
        if (musicStopTest == -1)
            musicStopTest = g_kexMode && Bgetenv("NNB_KEX_MUSIC_STOP_TEST") ? 0 : -2;
        if (musicStopTest == 0)
        {
            if (musicStopStart < 0)
                musicStopStart = (int)totalclock;
            if (MusicToggle && CDplaying())
            {
                MusicToggle = 0;
                StopCDMusic();
                OSD_Printf("Kex music-toggle test: %s\n",
                           CDplaying() ? "FAIL (track still active)" : "PASS (track stopped)");
                musicStopTest = -2;
            }
            else if ((int)totalclock - musicStopStart > 10 * 120)
            {
                OSD_Printf("Kex music-toggle test: FAIL (track did not start)\n");
                musicStopTest = -2;
            }
        }

// TODO		CONTROL_GetButtonInput();
        CheckKeys();
        UpdateSounds();

        if (bPlayback || ExNet_Enabled())
        {
            if (ExNet_Enabled())
            {
                // PlayerInterruptKeys only runs outside a move. Its input
                // is used below and moveframes is recomputed from the clock.
                ExNet_ChatUpdate();
                PollNetworkControls();
            }

            bInMove = kTrue;

            moveframes = ((int)totalclock - (int)tclocks2) / 4;

            // A networked machine that fell behind (a stalled peer, a slow
            // frame) has to be able to catch up faster than one tick per
            // rendered frame, or it never closes the gap.
            if (moveframes > (ExNet_Enabled() ? 8 : 4))
                moveframes = ExNet_Enabled() ? 8 : 4;

            if (moveframes != 0)
                tclocks2 = totalclock;

            if (bPlayback)
            {
                // YELLOW
                if ((bInDemo && KB_KeyWaiting() || !ReadPlaybackInputs()) && (bDemoPlayerFinishedLevel || KB_GetCh()))
                {
                    bDemoPlayerFinishedLevel = false;
                    KB_FlushKeyboardQueue();
                    KB_ClearKeysDown();

                    bPlayback = kFalse;
                    bInDemo = kFalse;

                    if (hVCRRead) {
                        kclose(hVCRRead);
                    }

                    CONTROL_BindsEnabled = 0;
                    goto MENU;
                }
            }
            // Gathering consumes nPlayerDAng / lLocalCodes, so it must happen at
            // the rate the input is actually consumed downstream -- a tick
            // boundary -- not on every pass of a loop that spins orders of
            // magnitude faster. See ExNet_WantsInput().
            else if (ExNet_Enabled() ? ExNet_WantsInput() : moveframes != 0)
            {
                GatherLocalInput();
            }

            if (ExNet_Enabled())
            {
                // Publish this machine's input for the ticks ahead and read what
                // the peers published, then run only the ticks every live player
                // has covered. Falling short of moveframes is the normal
                // lockstep stall, not an error.
                ExNet_Update();
                moveframes = ExNet_MoveFrames(moveframes);
            }
            else if (nNetPlayerCount)
            {
                if (moveframes)
                {
                    UpdateInputs();
                    moveframes = nNetMoveFrames;
                }
            }
            else
            {
                // loc_11FBC:
                while (bPause)
                {
                    ClearAllKeys();
                    if (WaitAnyKey(-1) != sc_Pause)
                    {
                        bPause = kFalse;
                    }
                }
            }

            RunReadyTicks();

            bInMove = kFalse;

            // NNBuild, zero ping: the match run ahead with a new input of this
            // player's (net_ahead.cpp), now: in the time before the next
            // picture, if there is any. Run as the picture was due, it put
            // that picture off by as long as it took. (GameDraw asks again:
            // nothing is run twice.)
            if (ExNet_Enabled())
                ExNet_AheadFrame();

            // END YELLOW SECTION

            // loc_12149:
            if (bInDemo || bPlayback)
            {
                while (tclocks > totalclock) { HandleAsync(); }
                tclocks = totalclock;
            }

            // Dedicated servers have no view to present. Waiting briefly
            // between packet polls leaves CPU time for the next 30 Hz tick
            // and for other matches sharing a server CPU quota.
            if (g_forceHeadless && ExNet_Enabled())
                idle(2);
            else if (engineFPSLimit())
            {
                GameDisplay();
            }
        }
        else
        {
            static bool frameJustDrawn = false;
            bInMove = kTrue;
            if (!bPause && totalclock >= tclocks + 4)
            {
                do
                {
                    if (!frameJustDrawn)
                        break;

                    frameJustDrawn = false;

                    GetLocalInput();

                    sPlayerInput[nLocalPlayer].xVel = lPlayerXVel;
                    sPlayerInput[nLocalPlayer].yVel = lPlayerYVel;
                    sPlayerInput[nLocalPlayer].buttons = lLocalButtons | lLocalCodes;
                    sPlayerInput[nLocalPlayer].nAngle = nPlayerDAng;
                    sPlayerInput[nLocalPlayer].nTarget = besttarget;
                    sPlayerInput[nLocalPlayer].horizon = nVertPan[nLocalPlayer];

                    Ra[nLocalPlayer].nTarget = besttarget;

                    lLocalCodes = 0;
                    nPlayerDAng = 0;

                    do
                    {
                        // timerUpdate();
                        tclocks += 4;
                        ExDemo_TickBegin();
                        GameMove();
                        ExDemo_TickEnd();
                        // timerUpdate();
                    } while (levelnew < 0 && totalclock >= tclocks + 4);
                } while (0);
            }
            bInMove = kFalse;

            faketimerhandler();

            if (engineFPSLimit())
            {
                GameDisplay();
                frameJustDrawn = true;
            }
        }
        if (!bInDemo)
        {
            if (BUTTON(gamefunc_Escape))
            {
                CONTROL_ClearButton(gamefunc_Escape);
// MENU2:
                CONTROL_BindsEnabled = 0;
                bInMove = kTrue;
                ExWeb_HoldMouse(false);
                networkMenuActive = ExNet_Enabled();
                nMenu = menu_Menu(1);
                networkMenuActive = false;
                if (ExNet_Enabled() && nMenu != 0)
                    nMenu = -1;

                switch (nMenu)
                {
                    case 0:
                        goto EXITGAME;

                    case 1:
                        goto STARTGAME1;

                    // Kex pause actions reload through the same pending-map
                    // path used after death.  Reload preserves a scarab;
                    // restart clears it but keeps the source entry snapshot.
                    case 5:
                        if (KexCheckpoint_Reload(nLocalPlayer, 0))
                            goto LOOP1;
                        break;

                    case 6:
                        if (KexCheckpoint_Reload(nLocalPlayer, 1))
                            goto LOOP1;
                        break;

                    // NNBuild: the Kex pause menu's "exit to title screen".
                    // The classic menu has no such entry, so this code is only
                    // ever reached in Kex mode.
                    case 4:
                        bUserMap = false;
                        gUserMapFilename[0] = 0;
                        forcelevel = -1;
                        FadeOut(0);
                        goto MENU;

                    case 2:
                        levelnum = levelnew = menu_GameLoad(SavePosition);
                        lastlevel = -1;
                        nBestLevel = levelnew - 1;
                        goto LOOP2;

                    case 3: // When selecting 'Training' from ingame menu when already playing a level
                        if (levelnum == 0 || !Query(2, 4, "Quit current game?", "Y/N", 'Y', 13, 'N', 27))
                        {
                            levelnew = 0;
                            levelnum = 0;

                            goto STARTGAME2;
                        }
                }

                if (!ExNet_Enabled())
                    totalclock = ototalclock = tclocks;
                else
                {
                    PlayerClearMotion();
                    lLocalButtons = lLocalCodes = 0;
                }
                bInMove = kFalse;
                CONTROL_BindsEnabled = 1;
                ExWeb_HoldMouse(true);
                RefreshStatus();
            }
            else if (KB_UnBoundKeyPressed(sc_F12))
            {
                KB_ClearKeyDown(sc_F12);
                videoCaptureScreen("captxxxx.png", 0);
            }
            else if (BUTTON(gamefunc_Map)) // e.g. TAB (to show 2D map)
            {
                CONTROL_ClearButton(gamefunc_Map);

                if (!nFreeze) {
                    nMapMode = (nMapMode+1)%3;
                }
            }
            else if (BUTTON(gamefunc_Map_Follow_Mode))
            {
                CONTROL_ClearButton(gamefunc_Map_Follow_Mode);
                bFollowMode = !bFollowMode;
            }
            else if (BUTTON(gamefunc_Toggle_Crosshair))
            {
                CONTROL_ClearButton(gamefunc_Toggle_Crosshair);
                if (g_kexMode)
                    kex_crosshair_size = kex_crosshair_size > 0.f ? 0.f : 1.f;
                else
                    gShowCrosshair = !gShowCrosshair;
            }

            if (nMapMode != 0)
            {
                int const timerOffset = ((int) totalclock - nonsharedtimer);
                nonsharedtimer += timerOffset;

                if (BUTTON(gamefunc_Zoom_In) || KB_KeyPressed(sc_kpad_Plus))
                    lMapZoom += mulscale6(timerOffset, max<int>(lMapZoom, 256));

                if (BUTTON(gamefunc_Zoom_Out) || KB_KeyPressed(sc_kpad_Minus))
                    lMapZoom -= mulscale6(timerOffset, max<int>(lMapZoom, 256));

                lMapZoom = clamp(lMapZoom, 48, 2048);
            }

            if (PlayerList[nLocalPlayer].nHealth > 0)
            {
                if (BUTTON(gamefunc_Inventory_Left))
                {
                    SetPrevItem(nLocalPlayer);
                    CONTROL_ClearButton(gamefunc_Inventory_Left);
                }
                if (BUTTON(gamefunc_Inventory_Right))
                {
                    SetNextItem(nLocalPlayer);
                    CONTROL_ClearButton(gamefunc_Inventory_Right);
                }
                int const kexWeaponWheel = g_kexMode && BUTTON(gamefunc_Weapon_Wheel);
                if (BUTTON(gamefunc_Inventory) || kexWeaponWheel || KexInv_TestWantsScreen())
                {
                    CONTROL_ClearButton(gamefunc_Inventory);
                    if (kexWeaponWheel)
                        CONTROL_ClearButton(gamefunc_Weapon_Wheel);
                    if (g_kexMode && KexMenu_Available())
                    {
                        // The remaster's inventory opens the full status
                        // interface; its weapon wheel focuses the arsenal and
                        // applies the selected owned weapon. The converted
                        // maps have no usable classic inventory.
                        CONTROL_BindsEnabled = 0;
                        bInMove = kTrue;
                        networkMenuActive = ExNet_Enabled();
                        KexMenu_Status(kexWeaponWheel);
                        networkMenuActive = false;
                        if (!ExNet_Enabled())
                            totalclock = ototalclock = tclocks;
                        bInMove = kFalse;
                        CONTROL_BindsEnabled = 1;
                        RefreshStatus();
                    }
                    else
                        UseCurItem(nLocalPlayer);
                }
            }
            else {
                SetAirFrame();
            }
        }
        if (record_mode == 3 && movefifopos == movefifoend) {
            levelnew = 0;
        }
        fps++;
    }
EXITGAME:

    ExitGame();
    return 0;
}

void mychangespritesect(int nSprite, int nSector)
{
    DoKenTest();
    changespritesect(nSprite, nSector);
    DoKenTest();
}

void mydeletesprite(int nSprite)
{
    if (nSprite < 0 || nSprite > kMaxSprites) {
        bail2dos("bad sprite value %d handed to mydeletesprite", nSprite);
    }

    KexCheckpoint_SpriteDeleted(nSprite);
    UnlinkIgnitedAnim(nSprite);
    deletesprite(nSprite);

    if (nSprite == besttarget) {
        besttarget = -1;
    }
}

void KeyFn1()
{
    menu_DoPlasma();
    overwritesprite(160, 100, kSkullHead, 0, 3, kPalNormal);
    overwritesprite(161, 130, kSkullJaw, 0, 3, kPalNormal);
    videoNextPage();
}

void DoGameOverScene()
{
    FadeOut(0);
    ClearAllKeys();

    if (LoadCinemaPalette(16) < 0) {
        return;
    }

    SetOverscan(ANIMPAL);
    NoClip();
    overwritesprite(0, 0, kTile3591, 0, 2, kPalNormal);
    Clip();
    videoNextPage();
    CinemaFadeIn();
    PlayGameOverSound();
    WaitAnyKey(3);
    FadeOut(0);
    SetOverscan(BASEPAL);
}

#ifdef USE_OPENGL
void FadeOutScreen(int nTile)
{
    int f = 0;

    while (f <= 255)
    {
        HandleAsync();

        overwritesprite(0, 0, nTile, 0, 2, kPalNormal);

        fullscreen_tint_gl(0, 0, 0, f);
        f += 4;

        WaitTicks(2);

        videoNextPage();
    }

    EraseScreen(overscanindex);
}

void FadeInScreen(int nTile)
{
    int f = 255;

    while (f >= 0)
    {
        HandleAsync();

        overwritesprite(0, 0, nTile, 0, 2, kPalNormal);

        fullscreen_tint_gl(0, 0, 0, f);
        f -= 4;

        WaitTicks(2);

        videoNextPage();
    }
}
#endif

void DoTitle()
{
    // NNBuild: in Kex mode the opening is the book cinematic and then a
    // PRESS START hold -- no publisher logos, no skull animation. The movie is
    // still played from here rather than from kexmenu.cpp: its loop only
    // advances when the audio backend feeds it a sample, so it has to run after
    // the same setup the classic sequence does, or it spins forever.
    int const kexTitle = KexMenu_Available();

    short skullDurations[] = { 6, 25, 43, 50, 68, 78, 101, 111, 134, 158, 173, 230, 6000 };

    videoSetViewableArea(0, 0, xdim - 1, ydim - 1);

    // The remaster's own opening: the NightDive, Kex and Throwback logo
    // movies, then the intro cinematic in the chosen language. All Theora,
    // played when the build has the decoder; if the first cannot play there
    // is no point trying the rest, and the classic sequence below -- ending
    // in the same story told by book.mov -- stands in.
    if (kexTitle)
    {
        static char const * const movieLang[] = { "en", "fr", "de", "es" };
        char intro[40];
        Bsprintf(intro, "movies/intro-%s.ogv",
                 movieLang[KexLanguage_VoiceIndex()]);
        // NNB_KEX_SKIPMOVIES: bypass all KEX movies (including endings) for
        // unattended checks and go straight to the title hold here.
        if (Bgetenv("NNB_KEX_SKIPMOVIES") || Kex_PlayTheora("movies/NightDive.ogv"))
        {
            if (!Bgetenv("NNB_KEX_SKIPMOVIES"))
            {
                Kex_PlayTheora("movies/Kex.ogv");
                Kex_PlayTheora("movies/throwback.ogv");
                Kex_PlayTheora(intro);
            }
            SetOverscan(BASEPAL);
            GrabPalette();
            KexMenu_TitleHold();
            return;
        }
    }

//  if (videoGetRenderMode() == REND_CLASSIC)
//     BlackOut();

#ifdef USE_OPENGL
    // for OpenGL, fade from black to the publisher logo
    if (videoGetRenderMode() > REND_CLASSIC)
        FadeInScreen(EXHUMED ? kTileBMGLogo : kTilePIELogo);
#endif

    overwritesprite(0, 0, EXHUMED ? kTileBMGLogo : kTilePIELogo, 0, 2, kPalNormal);
    videoNextPage();

    if (videoGetRenderMode() == REND_CLASSIC)
        FadeIn();

    ClearAllKeys();

    WaitAnyKey(kexTitle ? 0 : 2);

    if (videoGetRenderMode() == REND_CLASSIC)
        FadeOut(0);
#ifdef USE_OPENGL
    else
        FadeOutScreen(EXHUMED ? kTileBMGLogo : kTilePIELogo);
#endif

    SetOverscan(BASEPAL);

    int nScreenTile = seq_GetSeqPicnum(kSeqScreens, 0, 0);

#ifdef USE_OPENGL
    if (videoGetRenderMode() > REND_CLASSIC)
        FadeInScreen(nScreenTile);
#endif

    overwritesprite(0, 0, nScreenTile, 0, 2, kPalNormal);
    videoNextPage();

    if (videoGetRenderMode() == REND_CLASSIC)
        FadeIn();

    PlayLogoSound();

    WaitAnyKey(kexTitle ? 0 : 2);

    if (videoGetRenderMode() == REND_CLASSIC)
        FadeOut(0);
#ifdef USE_OPENGL
    else
        FadeOutScreen(nScreenTile);
#endif

    ClearAllKeys();

    PlayMovie("book.mov");

    if (videoGetRenderMode() == REND_CLASSIC)
        FadeOut(0);

    SetOverscan(BASEPAL);
    GrabPalette();

    if (kexTitle)
    {
        KexMenu_TitleHold();
        return;
    }

    SetLocalChan(1);
    PlayLocalSound(StaticSound[59], 0);

    SetLocalChan(0);

    EraseScreen(4);

    playCDtrack(19, true);

    videoNextPage();
    FadeIn();
    WaitVBL();

    int String_Copyright = FindGString("COPYRIGHT");

    const char *a = gString[String_Copyright];
    const char *b = gString[String_Copyright + 1];

    menu_DoPlasma();

    int nTile = kSkullHead;

    overwritesprite(160, 100, kSkullHead, 0, 3, kPalNormal);
    overwritesprite(161, 130, kSkullJaw, 0, 3, kPalNormal);
    videoNextPage();

    WaitNoKey(2, KeyFn1);

    if (time(0) & 0xF) {
        PlayGameOverSound();
    }
    else {
        PlayLocalSound(StaticSound[61], 0);
    }

    int nStartTime = (int)totalclock;
    int nCount = 0;
    int var_18 = (int)totalclock + skullDurations[0];
    int var_4 = 0;

    int esi = 130;

    while (LocalSoundPlaying() && !KB_KeyWaiting())
    {
        HandleAsync();

        menu_DoPlasma();
        overwritesprite(160, 100, nTile, 0, 3, kPalNormal);

        int nStringWidth = MyGetStringWidth(a);

        int y = 200 - 24;
        myprintext((320 / 2 - nStringWidth / 2), y, a, 0);

        nStringWidth = MyGetStringWidth(b);

        y = 200 - 16;
        myprintext((320 / 2 - nStringWidth / 2), y, b, 0);

        if ((int)totalclock > var_18)
        {
            nCount++;

            assert(nCount <= 12);
            var_18 = nStartTime + skullDurations[nCount];
            var_4 = var_4 == 0;
        }

        short nTile = kSkullJaw;

        if (var_4)
        {
            if (esi >= 135) {
                nTile = kTile3583;
            }
            else {
                esi += 5;
            }
        }
        else if (esi <= 130)
        {
            esi = 130;
        }
        else
        {
            esi -= 2;
        }

        y = 0;

        if (nTile == kTile3583)
        {
            y = 131;
        }
        else
        {
            y = esi;

            if (y > 135) {
                y = 135;
            }
        }

        overwritesprite(161, y, nTile, 0, 3, kPalNormal);
        videoNextPage();
    }

    WaitNoKey(1, KeyFn1);

    videoSetViewableArea(nViewLeft, nViewTop, nViewRight, nViewBottom);
}

void CopyTileToBitmap(short nSrcTile,  short nDestTile, int xPos, int yPos)
{
    int nOffs = tilesiz[nDestTile].y * xPos;

    uint8_t *pDest = (uint8_t*)waloff[nDestTile] + nOffs + yPos;
    uint8_t *pDestB = pDest;

    if (!waloff[nSrcTile]) tileLoad(nSrcTile);

    int destYSize = tilesiz[nDestTile].y;
    int srcYSize = tilesiz[nSrcTile].y;

    uint8_t *pSrc = (uint8_t*)waloff[nSrcTile];

    for (int x = 0; x < tilesiz[nSrcTile].x; x++)
    {
        pDest += destYSize;

        for (int y = 0; y < srcYSize; y++)
        {
            uint8_t val = *pSrc;
            if (val != 0xFF) {
                *pDestB = val;
            }

            pDestB++;
            pSrc++;
        }

        // reset pDestB
        pDestB = pDest;
    }

    tileInvalidate(nDestTile, -1, -1);
}

int CopyCharToBitmap(char nChar, int nTile, int xPos, int yPos)
{
    if (nChar == ' ') {
        return 4;
    }

    nChar = toupper(nChar);
    int nFontTile = seq_GetSeqPicnum(kSeqFont2, 0, nChar - 32) + 102;
    CopyTileToBitmap(nFontTile, nTile, xPos, yPos);

    return tilesiz[nFontTile].x + 1;
}

// Note: strings passed should be uppercase
int myprintext(int x, int y, const char *str, int shade)
{
    if (y < -15 || y >= 200)
        return x;

    const char *c = str;

    while (*c != '\0')
    {
        int nTile = seq_GetSeqPicnum(kSeqFont2, 0, (*c) - 32);
        overwritesprite(x, y, nTile, shade, 2, kPalNormal);

        int tileWidth = tilesiz[nTile].x;

        x += tileWidth + 1;
        c++;
    }

    return x;
}

void EraseScreen(int nClearColour)
{
    if (nClearColour == -1) {
        nClearColour = overscanindex;
    }

    videoClearScreen(nClearColour);
#if 0
    for (int i = 0; i < numpages; i++)
    {
        videoClearScreen(nClearColour);
        videoNextPage();
    }
#endif
}

int Query(short nLines, short nKeys, ...)
{
    short i;

    char strings[20][80];
    char keys[20];

    va_list args;

    short bPrevClip = bClip;
    NoClip();

    short nWidth = 0;

    va_start(args, nKeys);

    for (i = 0; i < nLines; i++)
    {
        char *str = va_arg(args, char*);
        strcpy(strings[i], str);
        Bstrupr(strings[i]);

        int strWidth = MyGetStringWidth(strings[i]);

        if (strWidth > nWidth) {
            nWidth = strWidth;
        }
    }

    for (i = 0; i < nKeys; i++) {
        keys[i] = (char)va_arg(args, int);
    }

    va_end(args);

    int nHeight = (nLines + 1) * 10;
    int y1 = (200 - nHeight) / 2;
    int yB = y1;

    // add some padding to left and right sides of text in the box
    nWidth += 30;

    int x1 = (320 - nWidth) / 2;
    int x2 = x1 + nWidth;

    // if (bHiRes)
    // {
    //     x1 *= 2;
    //     y1 *= 2;
    //     nHeight *= 2;
    //     x2 *= 2;
    // }

    y1 = scale(y1, ydim, 200);
    nHeight = scale(nHeight, ydim, 200);
    x1 = scale(x1-160, ydim*4/3, 320)+xdim/2;
    x2 = scale(x2-160, ydim*4/3, 320)+xdim/2;

    // draw background box that the text sits in
    for (i = 0; i < nHeight; i++) {
        renderDrawLine(x1 << 12, (y1 + i) << 12, x2 << 12, (y1 + i) << 12, overscanindex);
    }

    y1 = yB + 5;

    // draw each line of text
    for (i = 0; i < nLines; i++) {
        myprintext((320 - MyGetStringWidth(strings[i])) / 2, (y1 + i*10) , strings[i], 0);
    }

    videoNextPage();

    if (bPrevClip) {
        Clip();
    }

    i = 0;

    if (nKeys)
    {
        KB_FlushKeyboardQueue();

        while (1)
        {
            HandleAsync();

            char key = toupper(KB_GetCh());

            for (i = 0; i < nKeys; i++)
            {
                if (keys[i] == 0 || key == keys[i])
                {
                    RefreshStatus();
                    ClearAllKeys();
                    return i;
                }
            }
        }
    }

    RefreshStatus();
    ClearAllKeys();

    return i;
}

void PrintHelp()
{
    char tempbuf[128];
    static char const s[] = "Usage: " APPBASENAME " [files] [options]\n"
        //"Example: " APPBASENAME " -usecwd -cfg myconfig.cfg -map nukeland.map\n\n"
        "Example: " APPBASENAME " -g ruins.grp -quick -nomonsters -2\n\n"
        "Files can be of type [grp|zip|def]\n"
        "\n"
        //"-art [file.art]\tSpecify an art base file name\n"
        "-cachesize #\tSet cache size in kB\n"
        //"-cfg [file.cfg]\tUse an alternate configuration file\n"
        //"-client [host]\tConnect to a multiplayer game\n"
        //"-game_dir [dir]\tSpecify game data directory\n"
        "-g [file.grp]\tLoad additional game data\n"
        "-h [file.def]\tLoad an alternate definitions file\n"
        "-j [dir]\t\tAdd a directory to " APPNAME "'s search list\n"
        "-map [file.map]\tLoad an external map file\n"
        "-mh [file.def]\tInclude an additional definitions module\n"
        "-noautoload\tDisable loading from autoload directory\n"
        //"-nodemo\t\tNo Demos\n"
        "-nocreatures\tNo enemy creatures\n"
        "-nosound\tNo sound\n"
        "-nomusic\tNo music (sound effects remain enabled)\n"
        "--record [file]\tRecord the matches played as demos (.dmo)\n"
        "--playback <file|address>\tWatch a demo or a live stream (so does naming it alone)\n"
        "--stream-demo <address|folder>\tStream the matches live while they are played\n"
        "--stream-delay <seconds>\tSend the stream that much later\n"
        "--update\t\tReplace the program with the newest release\n"
        "--version\tSay which release this is\n"
        "--zeroping <on|off>\tYour own shots show at once in network games (default on)\n"
        "-quick\t\tSkip intro splash screens and movie\n"
        "-#\t\tImmediately jump to level number specified\n"

#ifdef STARTUP_SETUP_WINDOW
        "-setup/nosetup\tEnable or disable startup window\n"
#endif
        "-usecwd\t\tRead data and configuration from current directory\n"
        ;
#ifdef WM_MSGBOX_WINDOW
    Bsnprintf(tempbuf, sizeof(tempbuf), APPNAME " %s", s_buildRev);
    wm_msgbox(tempbuf, s);
#else
    LOG_F(INFO, "%s", s);
#endif
}
