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
#include "renderlayer.h"
#include "_control.h"
#include "build.h"
#include "osdcontrols.h"
#include "nnbnet.h"
#include "cache1d.h"
#include "keyboard.h"
#include "control.h"
#include "exhumed.h"
#include "typedefs.h"
#include "scriplib.h"
#include "nnbwebrenderer.h"
#include "view.h"

#include "config.h"
#include "nnbspectator.h"

#include <string.h>
//#include <io.h>
#include <stdio.h>
#include <time.h>

const char gamefunctions[kMaxGameFunctions][kMaxGameFuncLen] =
{
    "Move_Forward",
    "Move_Backward",
    "Turn_Left",
    "Turn_Right",
    "Strafe",
    "Strafe_Left",
    "Strafe_Right",
    "Run",
    "Jump",
    "Crouch",
    "Fire",
    "Open",
    "Look_Up",
    "Look_Down",
    "Look_Straight",
    "Aim_Up",
    "Aim_Down",
    "SendMessage",
    "Weapon_1",
    "Weapon_2",
    "Weapon_3",
    "Weapon_4",
    "Weapon_5",
    "Weapon_6",
    "Weapon_7",
    "Weapon_8",
    "Weapon_Wheel",
    "Pause",
    "Map",
    "Zoom_In",
    "Zoom_Out",
    "Gamma_Correction",
    "Escape",
    "Shrink_Screen",
    "Enlarge_Screen",
    "Inventory",
    "Inventory_Left",
    "Inventory_Right",
    "Show_Console",
    "Mouse_Aiming",
    "Toggle_Crosshair",
    "Next_Weapon",
    "Previous_Weapon",
    "AutoRun",
    "Map_Follow_Mode",
	"Third_Person_View",
	"Show_Scoreboard",
};

const char keydefaults[kMaxGameFunctions * 2][kMaxGameFuncLen] =
{
    "W", "Kpad8",
    "S", "Kpad2",
    "Left", "Kpad4",
    "Right", "KPad6",
    "LAlt", "RAlt",
    "A", "",
    "D", "",
    "LShift", "RShift",
    "Space", "",
    "C", "",             // Crouch (Ctrl+W closes a browser tab; glue/nnbwebkeys.h)
    "", "",              // Fire: the mouse
    "E", "",
    "PgUp", "",
    "PgDn", "",
    "Home", "",
    "Insert", "",
    "Delete", "",
    "T", "",
    "1", "",
    "2", "",
    "3", "",
    "4", "",
    "5", "",
    "6", "",
    "7", "",
    "8", "",
    "", "",
    "Pause", "",
    "Tab", "",
    "=", "",
    "-", "",
    "F11", "",
    "Escape", "",
    "Kpad-", "",
    "Kpad+", "",
    "Enter", "",
    "[", "",
    "]", "",
    "`", "",
    "U", "",
    "I", "",
    "'", "",
    ";", "",
    "CapLck", "",
    "F", "",
	"F7", "",
	"Backslash", "",
};

const char oldkeydefaults[kMaxGameFunctions * 2][kMaxGameFuncLen] =
{
    "Up", "Kpad8",
    "Down", "Kpad2",
    "Left", "Kpad4",
    "Right", "KPad6",
    "LAlt", "RAlt",
    ",", "",
    ".", "",
    "LShift", "RShift",
    "A", "",
    "Z", "",
    "LCtrl", "RCtrl",
    "Space", "",
    "PgUp", "",
    "PgDn", "",
    "Home", "",
    "Insert", "",
    "Delete", "",
    "T", "",
    "1", "",
    "2", "",
    "3", "",
    "4", "",
    "5", "",
    "6", "",
    "7", "",
    "8", "",
    "", "",
    "Pause", "",
    "Tab", "",
    "=", "",
    "-", "",
    "F11", "",
    "Escape", "",
    "Kpad-", "",
    "Kpad+", "",
    "Enter", "",
    "[", "",
    "]", "",
    "`", "",
    "U", "",
    "I", "",
    "'", "",
    ";", "",
    "CapLck", "",
    "F", "",
	"F7", "",
	"Backslash", "",
};

// Nightdive's default.cfg is intentionally a different layout from the DOS
// game.  These are native gamefunc bindings, so a fresh -kex session gets the
// same controls without requiring the KEX console parser or its config cvars.
// Existing config entries are still loaded over these defaults.
const char kexkeydefaults[kMaxGameFunctions * 2][kMaxGameFuncLen] =
{
    "W", "",             // Move forward
    "S", "",             // Move backward
    "", "",              // Turn left
    "", "",              // Turn right
    "", "",              // Strafe modifier
    "A", "",             // Strafe left
    "D", "",             // Strafe right
    "", "",              // Run
    "Space", "",         // Jump
    "C", "",             // Crouch
    "", "",              // Fire (mouse left)
    "E", "",             // Interact
    "", "", "", "", "", "", "", "", "", "", "", "", // look/chat actions
    "1", "", "2", "", "3", "", "4", "", "5", "", "6", "", "7", "", "8", "",
    "Q", "",              // Weapon wheel
    "Pause", "",        // Pause
    "Tab", "",          // Automap
    "LAlt", "",         // Zoom map in
    "Z", "",            // Zoom map out (not Ctrl: Ctrl+W closes a browser tab)
    "F11", "",          // Gamma
    "Escape", "",       // Escape
    "", "", "", "",  // Screen size
    "LShift", "",       // Inventory screen
    "", "", "", "",  // Inventory navigation
    "`", "",            // Console
    "U", "", "I", "", // Mouse aiming / crosshair
    "", "", "", "",  // Weapon cycle (mouse wheel)
    "CapLck", "", "F", "", "F7", "",
    "Backslash", "",    // Player list
};

static const char *mousedefaults[MAXMOUSEBUTTONS] =
{
    "Fire",
    "Strafe",
    "Move_Forward",
    "",
    "Next_Weapon",
    "Previous_Weapon",
};

static const char *mouseclickeddefaults[MAXMOUSEBUTTONS] =
{
};

static const char* mouseanalogdefaults[MAXMOUSEAXES] =
{
    "analog_strafing",
    "analog_moving",
};


static const char* mousedigitaldefaults[MAXMOUSEDIGITAL] =
{
};

ud_setup_t gSetup;

#define kSetupFilename  APPBASENAME ".cfg"
char setupfilename[BMAX_PATH] = kSetupFilename;

int lMouseSens = 32;
unsigned int dword_1B82E0 = 0;

int32_t FXVolume;
int32_t MusicVolume;
int32_t SoundToggle;
int32_t MusicToggle;
int32_t MixRate;
int32_t MidiPort;
int32_t NumVoices;
int32_t NumChannels;
int32_t NumBits;
int32_t ReverseStereo;
int32_t MusicDevice;
int32_t FXDevice;
int32_t ControllerType;

int32_t gShowCrosshair;
int32_t gPSAutoAim = 1, gPSRenderScale = 1;

int32_t scripthandle;
int32_t setupread;
// TODO: implement precaching toggle
int32_t useprecache;
int32_t MouseDeadZone, MouseBias;

// JBF 20031211: Store the input settings because
// (currently) mact can't regurgitate them
int32_t MouseFunctions[MAXMOUSEBUTTONS][2];
int32_t MouseDigitalFunctions[MAXMOUSEAXES][2];
int32_t JoystickFunctions[MAXJOYBUTTONSANDHATS][2];
int32_t JoystickDigitalFunctions[MAXJOYAXES][2];
int32_t JoystickAnalogueAxes[MAXJOYAXES];
int32_t JoystickAnalogueScale[MAXJOYAXES];
int32_t JoystickAnalogueInvert[MAXJOYAXES];
int32_t JoystickAnalogueDead[MAXJOYAXES];
int32_t JoystickAnalogueSaturate[MAXJOYAXES];
uint8_t KeyboardKeys[kMaxGameFunctions][2];

int32_t MAXCACHE1DSIZE = (96*1024*1024);


void SetupGameButtons()
{
    CONTROL_DefineFlag(gamefunc_Move_Forward,           kFalse);
    CONTROL_DefineFlag(gamefunc_Show_Scoreboard,        kFalse);
    CONTROL_DefineFlag(gamefunc_Move_Backward,          kFalse);
    CONTROL_DefineFlag(gamefunc_Turn_Left,              kFalse);
    CONTROL_DefineFlag(gamefunc_Turn_Right,             kFalse);
    CONTROL_DefineFlag(gamefunc_Strafe,                 kFalse);
    CONTROL_DefineFlag(gamefunc_Strafe_Left,            kFalse);
    CONTROL_DefineFlag(gamefunc_Strafe_Right,           kFalse);
    CONTROL_DefineFlag(gamefunc_Jump,                   kFalse);
    CONTROL_DefineFlag(gamefunc_Crouch,                 kFalse);
    CONTROL_DefineFlag(gamefunc_Fire,                   kFalse);
    CONTROL_DefineFlag(gamefunc_Open,                   kFalse);
    CONTROL_DefineFlag(gamefunc_Aim_Up,                 kFalse);
    CONTROL_DefineFlag(gamefunc_Aim_Down,               kFalse);
    CONTROL_DefineFlag(gamefunc_Look_Up,                kFalse);
    CONTROL_DefineFlag(gamefunc_Look_Down,              kFalse);
    CONTROL_DefineFlag(gamefunc_Look_Straight,          kFalse);
    CONTROL_DefineFlag(gamefunc_Run,                    kFalse);
    CONTROL_DefineFlag(gamefunc_SendMessage,            kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_1,               kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_2,               kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_3,               kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_4,               kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_5,               kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_6,               kFalse);
    CONTROL_DefineFlag(gamefunc_Weapon_7,               kFalse);
    CONTROL_DefineFlag(gamefunc_Pause,                  kFalse);
    CONTROL_DefineFlag(gamefunc_Map,                    kFalse);
    CONTROL_DefineFlag(gamefunc_Gamma_Correction,       kFalse);
    CONTROL_DefineFlag(gamefunc_Escape,                 kFalse);
    CONTROL_DefineFlag(gamefunc_Shrink_Screen,          kFalse);
    CONTROL_DefineFlag(gamefunc_Enlarge_Screen,         kFalse);
    CONTROL_DefineFlag(gamefunc_Zoom_In,                kFalse);
    CONTROL_DefineFlag(gamefunc_Zoom_Out,               kFalse);
    CONTROL_DefineFlag(gamefunc_Inventory_Left,         kFalse);
    CONTROL_DefineFlag(gamefunc_Inventory_Right,        kFalse);
//  CONTROL_DefineFlag(gamefunc_Mouseview,              kFalse);
    CONTROL_DefineFlag(gamefunc_Inventory,              kFalse);
    CONTROL_DefineFlag(gamefunc_Mouse_Aiming,           kFalse);
    CONTROL_DefineFlag(gamefunc_Toggle_Crosshair,       kFalse);
    CONTROL_DefineFlag(gamefunc_Next_Weapon,            kFalse);
    CONTROL_DefineFlag(gamefunc_Previous_Weapon,        kFalse);
    CONTROL_DefineFlag(gamefunc_AutoRun,                kFalse);
    CONTROL_DefineFlag(gamefunc_Map_Follow_Mode,        kFalse);
    CONTROL_DefineFlag(gamefunc_Third_Person_View,      kFalse);
}

hashtable_t h_gamefuncs    = { kMaxGameFunctions<<1, NULL };

int32_t CONFIG_FunctionNameToNum(const char *func)
{
    if (!func)
        return -1;

    return hash_findcase(&h_gamefuncs, func);
}


static char const * CONFIG_FunctionNumToName(int32_t func)
{
    if ((unsigned)func >= (unsigned)kMaxGameFunctions)
        return "";
    return gamefunctions[func];
}


int32_t CONFIG_AnalogNameToNum(const char *func)
{
    if (!func)
        return -1;
    else if (!Bstrcasecmp(func, "analog_turning"))
        return analog_turning;
    else if (!Bstrcasecmp(func, "analog_strafing"))
        return analog_strafing;
    else if (!Bstrcasecmp(func, "analog_moving"))
        return analog_moving;
    else if (!Bstrcasecmp(func, "analog_lookingupanddown"))
        return analog_lookingupanddown;
    else
        return -1;
}


static char const * CONFIG_AnalogNumToName(int32_t func)
{
    switch (func)
    {
    case analog_turning:
        return "analog_turning";
    case analog_strafing:
        return "analog_strafing";
    case analog_moving:
        return "analog_moving";
    case analog_lookingupanddown:
        return "analog_lookingupanddown";
    }

    return "";
}


static void CONFIG_SetJoystickButtonFunction(int i, int j, int function)
{
    JoystickFunctions[i][j] = function;
    CONTROL_MapButton(function, i, j, controldevice_joystick);
}
static void CONFIG_SetJoystickAnalogAxisScale(int i, int scale)
{
    JoystickAnalogueScale[i] = scale;
    CONTROL_SetAnalogAxisScale(i, scale, controldevice_joystick);
}
static void CONFIG_SetJoystickAnalogAxisInvert(int i, int invert)
{
    JoystickAnalogueInvert[i] = invert;
    CONTROL_SetAnalogAxisInvert(i, invert);
}
static void CONFIG_SetJoystickAnalogAxisDeadSaturate(int i, int dead, int saturate)
{
    JoystickAnalogueDead[i] = dead;
    JoystickAnalogueSaturate[i] = saturate;
    JOYSTICK_SetDeadZone(i, dead, saturate);
}
static void CONFIG_SetJoystickDigitalAxisFunction(int i, int j, int function)
{
    JoystickDigitalFunctions[i][j] = function;
    CONTROL_MapDigitalAxis(i, function, j);
}
static void CONFIG_SetJoystickAnalogAxisFunction(int i, int function)
{
    JoystickAnalogueAxes[i] = function;
    CONTROL_MapAnalogAxis(i, function);
}

// The KEX release ships a gamecontrollerdb plus an SDL-standard default.cfg.
// Exhumed formerly initialized every controller slot to -1, which left a fresh
// install unable to move, fire, navigate the KEX menu, or reach its authored
// vibration.  Use the same semantic controller layout as the other modern
// Build games; CONFIG_SetupJoystick() subsequently overwrites every entry
// present in an existing user cfg.
static void CONFIG_SetGameControllerDefaults(void)
{
    for (int i = 0; i < MAXJOYBUTTONSANDHATS; i++)
    {
        CONFIG_SetJoystickButtonFunction(i, 0, -1);
        CONFIG_SetJoystickButtonFunction(i, 1, -1);
    }
    for (int i = 0; i < MAXJOYAXES; i++)
    {
        CONFIG_SetJoystickAnalogAxisScale(i, DEFAULTJOYSTICKANALOGUESCALE);
        CONFIG_SetJoystickAnalogAxisInvert(i, 0);
        CONFIG_SetJoystickAnalogAxisDeadSaturate(i, DEFAULTJOYSTICKANALOGUEDEAD,
                                                  DEFAULTJOYSTICKANALOGUESATURATE);
        CONFIG_SetJoystickDigitalAxisFunction(i, 0, -1);
        CONFIG_SetJoystickDigitalAxisFunction(i, 1, -1);
        CONFIG_SetJoystickAnalogAxisFunction(i, -1);
    }

    int const wheelFunction = g_kexMode ? gamefunc_Weapon_Wheel : gamefunc_Inventory;
    struct { int button, function; } const buttons[] =
    {
        { CONTROLLER_BUTTON_A,              gamefunc_Open },
        { CONTROLLER_BUTTON_B,              gamefunc_Escape },
        { CONTROLLER_BUTTON_X,              wheelFunction },
        { CONTROLLER_BUTTON_Y,              gamefunc_Map },
        { CONTROLLER_BUTTON_BACK,           gamefunc_Inventory },
        { CONTROLLER_BUTTON_START,          gamefunc_Pause },
        { CONTROLLER_BUTTON_LEFTSTICK,      gamefunc_Run },
        { CONTROLLER_BUTTON_RIGHTSTICK,     gamefunc_Crouch },
        { CONTROLLER_BUTTON_LEFTSHOULDER,   gamefunc_Previous_Weapon },
        { CONTROLLER_BUTTON_RIGHTSHOULDER,  gamefunc_Next_Weapon },
        { CONTROLLER_BUTTON_DPAD_UP,        gamefunc_Zoom_In },
        { CONTROLLER_BUTTON_DPAD_DOWN,      gamefunc_Zoom_Out },
        { CONTROLLER_BUTTON_DPAD_LEFT,      gamefunc_Turn_Left },
        { CONTROLLER_BUTTON_DPAD_RIGHT,     gamefunc_Turn_Right },
    };
    static struct { int axis, function; } const analog[] =
    {
        { CONTROLLER_AXIS_LEFTX,  analog_strafing },
        { CONTROLLER_AXIS_LEFTY,  analog_moving },
        { CONTROLLER_AXIS_RIGHTX, analog_turning },
        { CONTROLLER_AXIS_RIGHTY, analog_lookingupanddown },
    };
    static struct { int axis, direction; int function; } const digital[] =
    {
        { CONTROLLER_AXIS_TRIGGERLEFT,  1, gamefunc_Jump },
        { CONTROLLER_AXIS_TRIGGERRIGHT, 1, gamefunc_Fire },
    };

    for (auto const &button : buttons)
        CONFIG_SetJoystickButtonFunction(button.button, 0, button.function);
    for (auto const &axis : analog)
        CONFIG_SetJoystickAnalogAxisFunction(axis.axis, axis.function);
    for (auto const &axis : digital)
        CONFIG_SetJoystickDigitalAxisFunction(axis.axis, axis.direction, axis.function);
}


// The bind script is written by scancode. Preserve the user's slot order
// without putting back any commands they changed in a console or a script.
void CONFIG_RestoreKeyOrder()
{
    if (scripthandle < 0)
        return;
    for (int i = 0; i < kMaxGameFunctions; ++i)
    {
        auto &key = KeyboardKeys[i];
        int32_t alternate = 0;
        if (!gamefunctions[i][0] || !key[0] || key[0] == sc_Bad ||
            SCRIPT_GetNumber(scripthandle, "Alternate Keys", gamefunctions[i], &alternate) ||
            alternate != key[0])
            continue;
        key[0] = key[1] == sc_Bad ? 0 : key[1];
        key[1] = alternate;
    }
}

void CONFIG_SetDefaultKeys(const char (*keyptr)[kMaxGameFuncLen], bool lazy/*=false*/)
{
    static char const s_gamefunc_[] = "gamefunc_";
    int constexpr strlen_gamefunc_  = ARRAY_SIZE(s_gamefunc_) - 1;

    if (!lazy)
    {
        Bmemset(KeyboardKeys, 0xff, sizeof(KeyboardKeys));
        for (int key = 0; key < MAXBOUNDKEYS; ++key)
            CONTROL_FreeKeyBind(key);
    }

    for (int i=0; i < ARRAY_SSIZE(gamefunctions); ++i)
    {
        if (gamefunctions[i][0] == '\0')
            continue;

        auto &key = KeyboardKeys[i];

        int const default0 = KB_StringToScanCode(keyptr[i<<1]);
        int const default1 = KB_StringToScanCode(keyptr[(i<<1)+1]);

        // skip the function if the default key is already used
        // or the function is assigned to another key
        if (lazy && (key[0] != 0xff || (CONTROL_KeyIsBound(default0) && Bstrlen(CONTROL_KeyBinds[default0].cmdstr) > strlen_gamefunc_
                        && CONFIG_FunctionNameToNum(CONTROL_KeyBinds[default0].cmdstr + strlen_gamefunc_) >= 0)))
        {
#if 0 // defined(DEBUGGINGAIDS)
            if (key[0] != 0xff)
                LOG_F(INFO, "Skipping %s bound to %s", keyptr[i<<1], CONTROL_KeyBinds[default0].cmdstr);
#endif
            continue;
        }

        key[0] = default0;
        key[1] = default1;

        if (key[0])
            CONTROL_FreeKeyBind(key[0]);

        if (key[1])
            CONTROL_FreeKeyBind(key[1]);

        if (i == gamefunc_Show_Console)
            OSD_CaptureKey(key[0]);
        else
            CONFIG_MapKey(i, key[0], 0, key[1], 0);
    }
}

// Restore the authored key, mouse and controller bindings for the current
// mode. Used for a fresh configuration and by the remaster menu's reset.
void CONFIG_ResetKexInputDefaults(void)
{
    CONFIG_SetDefaultKeys(g_kexMode ? kexkeydefaults : keydefaults);
    for (int i = 0; i < MAXMOUSEBUTTONS; ++i)
        CONTROL_FreeMouseBind(i);

    memset(MouseFunctions, -1, sizeof(MouseFunctions));
    memset(MouseDigitalFunctions, -1, sizeof(MouseDigitalFunctions));
    memset(JoystickFunctions, -1, sizeof(JoystickFunctions));
    memset(JoystickDigitalFunctions, -1, sizeof(JoystickDigitalFunctions));

    CONTROL_MouseSensitivity = DEFAULTMOUSESENSITIVITY;

    for (int i=0; i<MAXMOUSEBUTTONS; i++)
    {
        MouseFunctions[i][0] = CONFIG_FunctionNameToNum(mousedefaults[i]);
        CONTROL_MapButton(MouseFunctions[i][0], i, 0, controldevice_mouse);
        if (i>=4) continue;
        MouseFunctions[i][1] = CONFIG_FunctionNameToNum(mouseclickeddefaults[i]);
        CONTROL_MapButton(MouseFunctions[i][1], i, 1, controldevice_mouse);
    }

    for (int i=0; i<MAXMOUSEAXES; i++)
    {
        MouseDigitalFunctions[i][0] = CONFIG_FunctionNameToNum(mousedigitaldefaults[i*2]);
        MouseDigitalFunctions[i][1] = CONFIG_FunctionNameToNum(mousedigitaldefaults[i*2+1]);
        CONTROL_MapDigitalAxis(i, MouseDigitalFunctions[i][0], 0);
        CONTROL_MapDigitalAxis(i, MouseDigitalFunctions[i][1], 1);
    }

    if (g_kexMode)
        CONTROL_BindKey(sc_F5, "screenshot", 1, KB_ScanCodeToString(sc_F5));

    CONFIG_SetGameControllerDefaults();
}

void CONFIG_SetDefaults()
{
    scripthandle = -1;
# if defined RENDERTYPESDL && SDL_MAJOR_VERSION > 1
    uint32_t inited = SDL_WasInit(SDL_INIT_VIDEO);
    if (inited == 0)
        SDL_Init(SDL_INIT_VIDEO);
    else if (!(inited & SDL_INIT_VIDEO))
        SDL_InitSubSystem(SDL_INIT_VIDEO);

    SDL_DisplayMode dm;
    if (SDL_GetDesktopDisplayMode(0, &dm) == 0)
    {
        gSetup.xdim = dm.w;
        gSetup.ydim = dm.h;
    }
    else
# endif
    {
        gSetup.xdim = 1024;
        gSetup.ydim = 768;
    }

    gSetup.bpp = NNB_DEFAULT_SCREEN_BPP;

    // currently settings.cfg is only read after the startup window launches the game,
    // and rereading binds might be fickle so just enable this
    gSetup.usejoystick = 1;

    gSetup.forcesetup = 1;
    gSetup.noautoload = 1;
    gSetup.fullscreen = 1;
#ifdef __EMSCRIPTEN__
    // The page scales the picture and opens fullscreen after user input.
    gSetup.fullscreen = 0;
    gSetup.xdim = 640;
    gSetup.ydim = 480;
#endif
    gSetup.usemouse = 1;

	SoundToggle = 1;
    MixRate = 44100;
    FXVolume = 125;
    MusicToggle = 1;
    MusicVolume = 125;
    NumChannels = 2;
    NumBits = 16;
    NumVoices = 32;

    mouseaiming = 0;
    aimmode = 1;
    mouseflip = 1;
    runkey_mode = 0;
    auto_run = 1;

    gFov = 90;
    gShowCrosshair = 1;

    screensize = 0;
    nGamma = 2;

    CONFIG_ResetKexInputDefaults();

#if 0
    FXVolume       = 128;
    MusicVolume    = 128;
    ReverseStereo  = 0;
    ControllerType = controltype_keyboardandmouse;
    lMouseSens     = 8;
#endif
}

char g_exMenuName[11];

int CONFIG_ReadSetup()
{
    NNB_SetProfileHandler([](nnb_profile_t const &settings) {
        return CONTROL_ApplyProfile(settings, {
            KeyboardKeys, ARRAY_SIZE(KeyboardKeys), gamefunc_Show_Console,
            CONFIG_FunctionNameToNum, CONFIG_AnalogNameToNum, CONFIG_MapKey,
            [](bool mouse, int i, int side, int value) {
                (mouse ? MouseFunctions[i][side] : JoystickFunctions[i][side]) = value;
            },
            JoystickDigitalFunctions, JoystickAnalogueAxes, JoystickAnalogueScale,
            JoystickAnalogueInvert, JoystickAnalogueDead, JoystickAnalogueSaturate,
            nullptr, [](char const *key, char const *value) {
                if (Bstrcmp(key, "name")) return NNB_ApplyPlayerSetting(key, value);
                ExNet_MenuName(value);
                return true;
            }
        });
    });
    //char tempbuf[1024];

    CONTROL_ClearAssignments();
    CONFIG_SetDefaults();

    setupread = 1;
    pathsearchmode = 1;

    if (scripthandle < 0)
    {
        if (buildvfs_exists(setupfilename))  // JBF 20031211
            scripthandle = SCRIPT_Load(setupfilename);
        else if (buildvfs_exists(kSetupFilename))
        {
            int const i = wm_ynbox("Import Configuration Settings",
                "The configuration file \"%s\" was not found. "
                "Import configuration data from \"%s\"?",
                setupfilename, kSetupFilename);
            if (i)
                scripthandle = SCRIPT_Load(kSetupFilename);
        }
    }

    pathsearchmode = 0;

    if (scripthandle < 0)
        return -1;

    SCRIPT_GetNumber(scripthandle, "Setup", "ForceSetup", &gSetup.forcesetup);
    SCRIPT_GetNumber(scripthandle, "Setup", "NoAutoLoad", &gSetup.noautoload);
    char *name = nullptr;
    if (!SCRIPT_GetStringPtr(scripthandle, "Comm Setup", "PlayerName", &name) && name)
    {
        Bstrncpyz(g_exMenuName, name, sizeof(g_exMenuName));
        Xfree(name);
    }

    int32_t cachesize;
    SCRIPT_GetNumber(scripthandle, "Setup", "CacheSize", &cachesize);

    if (cachesize > MAXCACHE1DSIZE)
        MAXCACHE1DSIZE = cachesize;


    if (g_noSetup == 0 && g_modDir[0] == '/')
    {
        SCRIPT_GetString(scripthandle, "Setup","ModDir",&g_modDir[0]);

        if (!buildvfs_isdir(g_modDir))
        {
            LOG_F(ERROR, "Invalid mod dir in cfg!");
            Bsprintf(g_modDir,"/");
        }
    }

    SCRIPT_GetNumber(scripthandle, "Screen Setup", "MaxRefreshFreq", (int32_t *)&maxrefreshfreq);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "ScreenBPP", &gSetup.bpp);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "ScreenHeight", &gSetup.ydim);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "ScreenMode", &gSetup.fullscreen);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "ScreenWidth", &gSetup.xdim);

    vec2_t windowPos;
    if (!SCRIPT_GetNumber(scripthandle, "Screen Setup", "WindowPosX", &windowPos.x)
        && !SCRIPT_GetNumber(scripthandle, "Screen Setup", "WindowPosY", &windowPos.y))
    {
        g_windowPos = windowPos;
        g_windowPosValid = true;
    }

    SCRIPT_GetNumber(scripthandle, "Screen Setup", "FullScreen", &bFullScreen);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "ScreenSize", &screensize);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "Gamma", &nGamma);
    SCRIPT_GetNumber(scripthandle, "Screen Setup", "PixelScale", &gPSRenderScale);
    gPSRenderScale = clamp(gPSRenderScale, 1, 4);

    if (screensize < 0 || screensize > 15) {
        screensize = 0;
    }

    if (gSetup.bpp < 8) gSetup.bpp = 32;
#ifdef __EMSCRIPTEN__
    gSetup.bpp = NNB_WebRendererBpp(scripthandle, gSetup.bpp);
    // See CONFIG_SetDefaults: the page does not start full screen, whatever
    // the last visit ended with.
    gSetup.fullscreen = 0;
#endif

    setupread = 1;
    return 0;
}

// wrapper for CONTROL_MapKey(), generates key bindings to reflect changes to keyboard setup
void CONFIG_MapKey(int which, kb_scancode key1, kb_scancode oldkey1, kb_scancode key2, kb_scancode oldkey2)
{
    char tempbuf[kMaxGameFunctions * (kMaxGameFuncLen + sizeof("gamefunc_; "))];
    int const keys[] = { key1, key2, oldkey1, oldkey2 };
    char buf[2*kMaxGameFuncLen];

    if (which == gamefunc_Show_Console)
        OSD_CaptureKey(key1);

    for (int k = 0; (unsigned)k < ARRAY_SIZE(keys); k++)
    {
        if (keys[k] == 0xff || !keys[k])
            continue;

        int match = 0;

        for (; match < ARRAY_SSIZE(sctokeylut); ++match)
        {
            if (keys[k] == sctokeylut[match].sc)
                break;
        }

        tempbuf[0] = 0;

        for (int i=kMaxGameFunctions-1; i>=0; i--)
        {
            if (KeyboardKeys[i][0] == keys[k] || KeyboardKeys[i][1] == keys[k])
            {
                Bsprintf(buf, "gamefunc_%s; ", CONFIG_FunctionNumToName(i));
                Bstrcat(tempbuf,buf);
            }
        }

        int const len = Bstrlen(tempbuf);

        if (len >= 2)
        {
            tempbuf[len-2] = 0;  // cut off the trailing "; "
            CONTROL_BindKey(keys[k], tempbuf, 1, match < ARRAY_SSIZE(sctokeylut) && sctokeylut[match].key ? sctokeylut[match].key : "<?>");
        }
        else
        {
            CONTROL_FreeKeyBind(keys[k]);
        }
    }
}


void CONFIG_SetupMouse(void)
{
    if (scripthandle < 0)
        return;

    char str[80];
    char temp[80];

    for (int i=0; i<MAXMOUSEBUTTONS; i++)
    {
        Bsprintf(str,"MouseButton%d",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle,"Controls", str,temp))
            MouseFunctions[i][0] = CONFIG_FunctionNameToNum(temp);

        Bsprintf(str,"MouseButtonClicked%d",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle,"Controls", str,temp))
            MouseFunctions[i][1] = CONFIG_FunctionNameToNum(temp);
    }

    // Classic PowerSlave used to write two empty wheel entries on every
    // clean exit. Upgrade only that pair, once. Keep custom bindings and
    // allow players to clear both directions deliberately afterwards.
    int32_t wheelSaved = 0;
    SCRIPT_GetNumber(scripthandle, "Controls", "WheelBindingsSet", &wheelSaved);
    if (!g_kexMode && !wheelSaved && MouseFunctions[4][0] < 0 && MouseFunctions[5][0] < 0)
    {
        for (int i = 4; i <= 5; ++i)
            MouseFunctions[i][0] = CONFIG_FunctionNameToNum(mousedefaults[i]);
    }

    // map over the axes
    for (int i=0; i<MAXMOUSEAXES; i++)
    {
        Bsprintf(str,"MouseDigitalAxes%d_0",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle, "Controls", str,temp))
            MouseDigitalFunctions[i][0] = CONFIG_FunctionNameToNum(temp);

        Bsprintf(str,"MouseDigitalAxes%d_1",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle, "Controls", str,temp))
            MouseDigitalFunctions[i][1] = CONFIG_FunctionNameToNum(temp);
    }

    for (int i=0; i<MAXMOUSEBUTTONS; i++)
    {
        CONTROL_MapButton(MouseFunctions[i][0], i, 0, controldevice_mouse);
        CONTROL_MapButton(MouseFunctions[i][1], i, 1,  controldevice_mouse);
    }
    for (int i=0; i<MAXMOUSEAXES; i++)
    {
        CONTROL_MapDigitalAxis(i, MouseDigitalFunctions[i][0], 0);
        CONTROL_MapDigitalAxis(i, MouseDigitalFunctions[i][1], 1);
    }
}


void CONFIG_SetupJoystick(void)
{
    int32_t i;
    char str[80];
    char temp[80];
    int32_t scale;

    if (scripthandle < 0) return;

    for (i=0; i<MAXJOYBUTTONSANDHATS; i++)
    {
        Bsprintf(str,"ControllerButton%d",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle,"Controls", str,temp))
            JoystickFunctions[i][0] = CONFIG_FunctionNameToNum(temp);

        Bsprintf(str,"ControllerButtonClicked%d",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle,"Controls", str,temp))
            JoystickFunctions[i][1] = CONFIG_FunctionNameToNum(temp);
    }

    // map over the axes
    for (i=0; i<MAXJOYAXES; i++)
    {
        Bsprintf(str,"ControllerAnalogAxes%d",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle, "Controls", str,temp))
            JoystickAnalogueAxes[i] = CONFIG_AnalogNameToNum(temp);

        Bsprintf(str,"ControllerDigitalAxes%d_0",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle, "Controls", str,temp))
            JoystickDigitalFunctions[i][0] = CONFIG_FunctionNameToNum(temp);

        Bsprintf(str,"ControllerDigitalAxes%d_1",i);
        temp[0] = 0;
        if (!SCRIPT_GetString(scripthandle, "Controls", str,temp))
            JoystickDigitalFunctions[i][1] = CONFIG_FunctionNameToNum(temp);

        Bsprintf(str,"ControllerAnalogScale%d",i);
        scale = JoystickAnalogueScale[i];
        SCRIPT_GetNumber(scripthandle, "Controls", str,&scale);
        JoystickAnalogueScale[i] = scale;

        Bsprintf(str,"ControllerAnalogInvert%d",i);
        scale = JoystickAnalogueInvert[i];
        SCRIPT_GetNumber(scripthandle, "Controls", str,&scale);
        JoystickAnalogueInvert[i] = scale;

        Bsprintf(str,"ControllerAnalogDead%d",i);
        scale = JoystickAnalogueDead[i];
        SCRIPT_GetNumber(scripthandle, "Controls", str,&scale);
        JoystickAnalogueDead[i] = scale;

        Bsprintf(str,"ControllerAnalogSaturate%d",i);
        scale = JoystickAnalogueSaturate[i];
        SCRIPT_GetNumber(scripthandle, "Controls", str,&scale);
        JoystickAnalogueSaturate[i] = scale;
    }

    for (i=0; i<MAXJOYBUTTONSANDHATS; i++)
    {
        CONTROL_MapButton(JoystickFunctions[i][0], i, 0, controldevice_joystick);
        CONTROL_MapButton(JoystickFunctions[i][1], i, 1,  controldevice_joystick);
    }
    for (i=0; i<MAXJOYAXES; i++)
    {
        CONTROL_MapAnalogAxis(i, JoystickAnalogueAxes[i]);
        CONTROL_MapDigitalAxis(i, JoystickDigitalFunctions[i][0], 0);
        CONTROL_MapDigitalAxis(i, JoystickDigitalFunctions[i][1], 1);
        CONTROL_SetAnalogAxisScale(i, JoystickAnalogueScale[i], controldevice_joystick);
        CONTROL_SetAnalogAxisInvert(i, JoystickAnalogueInvert[i]);
        JOYSTICK_SetDeadZone(i, JoystickAnalogueDead[i], JoystickAnalogueSaturate[i]);
    }
}

void SetupInput()
{
    if (CONTROL_Startup(controltype_keyboardandmouse, &BGetTime, kTimerTicks))
    {
        LOG_F(ERROR, "There was an error initializing the CONTROL system.");
        engineUnInit();
        Bexit(5);
    }
    SetupGameButtons();
    CONFIG_SetupMouse();
    CONFIG_SetupJoystick();

    CONTROL_JoystickEnabled = (gSetup.usejoystick && CONTROL_JoyPresent);
    CONTROL_MouseEnabled    = (gSetup.usemouse && CONTROL_MousePresent);

    // JBF 20040215: evil and nasty place to do this, but joysticks are evil and nasty too
    for (int i=0; i<joystick.numAxes; i++)
        JOYSTICK_SetDeadZone(i,JoystickAnalogueDead[i],JoystickAnalogueSaturate[i]);
}

// The cvars file sits beside the config it belongs to: APPBASENAME_cvars.cfg
// for the default, <name>_cvars.cfg for a "-cfg <name>.cfg" run -- so a test
// launch with its own config does not rewrite the player's binds and cvars.
const char *CONFIG_CvarsFilename(void)
{
    static char filename[BMAX_PATH];
    if (!Bstrcmp(setupfilename, kSetupFilename))
        Bstrncpyz(filename, APPBASENAME "_cvars.cfg", sizeof(filename));
    else
    {
        char base[BMAX_PATH];
        Bstrncpyz(base, setupfilename, sizeof(base));
        char *dot = Bstrrchr(base, '.');
        if (dot && !Bstrchr(dot, '/')) *dot = 0;
        Bsnprintf(filename, sizeof(filename), "%s_cvars.cfg", base);
    }
    return filename;
}

void CONFIG_WriteSettings(void) // save binds and aliases to <cfgname>_settings.cfg
{
    char filename[BMAX_PATH];
	/*
    if (!Bstrcmp(setupfilename, kSetupFilename))
        Bsprintf(filename, "settings.cfg");
    else
        Bsprintf(filename, "%s_settings.cfg", strtok(setupfilename, "."));
	*/

    Bstrncpyz(filename, CONFIG_CvarsFilename(), sizeof(filename));

    buildvfs_FILE fp = buildvfs_fopen_write(filename);

    if (fp)
    {
        buildvfs_fputstr(fp, "// this file is automatically generated by ");
        buildvfs_fputstrptr(fp, AppProperName);
        buildvfs_fputstr(fp,"\nunbindall\n");
        CONTROL_WriteBinds(fp);

        for (int i=0; i<kMaxGameFunctions; ++i)
        {
            char const * name = CONFIG_FunctionNumToName(i);
            auto const &key = KeyboardKeys[i];
            if (name && name[0] && (key[0] == sc_Bad || !key[0]) && (key[1] == sc_Bad || !key[1]))
            {
                buildvfs_fputstr(fp, "unbound ");
                buildvfs_fputstrptr(fp, name);
                buildvfs_fputstr(fp, "\n");
            }
        }

        OSD_WriteAliases(fp);

        //if (g_crosshairSum != -1 && g_crosshairSum != DefaultCrosshairColors.r+(DefaultCrosshairColors.g<<8)+(DefaultCrosshairColors.b<<16))
        //{
        //    buildvfs_fputstr(fp, "crosshaircolor ");
        //    char buf[64];
        //    snprintf(buf, sizeof(buf), "%d %d %d\n", CrosshairColors.r, CrosshairColors.g, CrosshairColors.b);
        //    buildvfs_fputstrptr(fp, buf);
        //}

        OSD_WriteCvars(fp);

        buildvfs_fclose(fp);

        OSD_Printf("Wrote %s\n", filename);

        return;
    }

    OSD_Printf("Error writing %s: %s\n", filename, strerror(errno));
}

void CONFIG_WriteSetup(uint32_t flags)
{
    if (g_nnbServerClient != NNB_LocalClient::Inactive)
        return;
    char buf[256];
    if (!setupread) return;

    if (scripthandle < 0)
        scripthandle = SCRIPT_Init(setupfilename);

    SCRIPT_PutNumber(scripthandle, "Setup", "CacheSize", MAXCACHE1DSIZE, FALSE, FALSE);
    //SCRIPT_PutNumber(scripthandle, "Setup", "ConfigVersion", BYTEVERSION_EDUKE32, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Setup", "ForceSetup", gSetup.forcesetup, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Setup", "NoAutoLoad", gSetup.noautoload, FALSE, FALSE);

//#ifdef POLYMER
//    SCRIPT_PutNumber(ud.config.scripthandle, "Screen Setup", "Polymer", glrendmode == REND_POLYMER, FALSE, FALSE);
//#endif

#ifdef __EMSCRIPTEN__
    NNB_WriteWebRendererVersion(scripthandle);
#endif
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "ScreenBPP", gSetup.bpp, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "ScreenHeight", gSetup.ydim, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "ScreenMode", gSetup.fullscreen, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "ScreenWidth", gSetup.xdim, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "PixelScale", gPSRenderScale, FALSE, FALSE);

    //if (g_grpNamePtr && !g_addonNum)
    //    SCRIPT_PutString(ud.config.scripthandle, "Setup", "SelectedGRP", g_grpNamePtr);

#ifdef STARTUP_SETUP_WINDOW
    if (g_noSetup == 0)
        SCRIPT_PutString(scripthandle, "Setup", "ModDir", &g_modDir[0]);
#endif
    // exit early after only updating the values that can be changed from the startup window
    if (flags & 1)
    {
        SCRIPT_Save(scripthandle, setupfilename);
        SCRIPT_Free(scripthandle);
        return;
    }

    SCRIPT_PutNumber(scripthandle, "Screen Setup", "MaxRefreshFreq", maxrefreshfreq, FALSE, FALSE);

    if (g_windowPosValid)
    {
        SCRIPT_PutNumber(scripthandle, "Screen Setup", "WindowPosX", g_windowPos.x, FALSE, FALSE);
        SCRIPT_PutNumber(scripthandle, "Screen Setup", "WindowPosY", g_windowPos.y, FALSE, FALSE);
    }

    SCRIPT_PutNumber(scripthandle, "Screen Setup", "FullScreen", bFullScreen, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "ScreenSize", screensize, FALSE, FALSE);
    SCRIPT_PutNumber(scripthandle, "Screen Setup", "Gamma", nGamma, FALSE, 2);

//#ifdef _WIN32
//    SCRIPT_PutNumber(ud.config.scripthandle, "Updates", "CheckForUpdates", ud.config.CheckForUpdates, FALSE, FALSE);
//    SCRIPT_PutNumber(ud.config.scripthandle, "Updates", "LastUpdateCheck", ud.config.LastUpdateCheck, FALSE, FALSE);
//#endif

    for (int i = 0; i < kMaxGameFunctions; ++i)
        if (gamefunctions[i][0])
            SCRIPT_PutNumber(scripthandle, "Alternate Keys", gamefunctions[i], KeyboardKeys[i][1], FALSE, FALSE);

    // An unplugged or disabled device can still be configured in Settings.
    {
        SCRIPT_PutNumber(scripthandle, "Controls", "WheelBindingsSet", 1, FALSE, FALSE);
        for (int i=0; i<MAXMOUSEBUTTONS; i++)
        {
            if (CONFIG_FunctionNumToName(MouseFunctions[i][0]))
            {
                Bsprintf(buf, "MouseButton%d", i);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(MouseFunctions[i][0]));
            }

            if (i == 4 || i == 5) continue;  // wheel directions

            if (CONFIG_FunctionNumToName(MouseFunctions[i][1]))
            {
                Bsprintf(buf, "MouseButtonClicked%d", i);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(MouseFunctions[i][1]));
            }
        }

        for (int i=0; i<MAXMOUSEAXES; i++)
        {
            if (CONFIG_FunctionNumToName(MouseDigitalFunctions[i][0]))
            {
                Bsprintf(buf, "MouseDigitalAxes%d_0", i);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(MouseDigitalFunctions[i][0]));
            }

            if (CONFIG_FunctionNumToName(MouseDigitalFunctions[i][1]))
            {
                Bsprintf(buf, "MouseDigitalAxes%d_1", i);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(MouseDigitalFunctions[i][1]));
            }
        }
    }

    {
        for (int dummy=0; dummy<MAXJOYBUTTONSANDHATS; dummy++)
        {
            if (CONFIG_FunctionNumToName(JoystickFunctions[dummy][0]))
            {
                Bsprintf(buf, "ControllerButton%d", dummy);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(JoystickFunctions[dummy][0]));
            }

            if (CONFIG_FunctionNumToName(JoystickFunctions[dummy][1]))
            {
                Bsprintf(buf, "ControllerButtonClicked%d", dummy);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(JoystickFunctions[dummy][1]));
            }
        }
        for (int dummy=0; dummy<MAXJOYAXES; dummy++)
        {
            if (CONFIG_AnalogNumToName(JoystickAnalogueAxes[dummy]))
            {
                Bsprintf(buf, "ControllerAnalogAxes%d", dummy);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_AnalogNumToName(JoystickAnalogueAxes[dummy]));
            }

            if (CONFIG_FunctionNumToName(JoystickDigitalFunctions[dummy][0]))
            {
                Bsprintf(buf, "ControllerDigitalAxes%d_0", dummy);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(JoystickDigitalFunctions[dummy][0]));
            }

            if (CONFIG_FunctionNumToName(JoystickDigitalFunctions[dummy][1]))
            {
                Bsprintf(buf, "ControllerDigitalAxes%d_1", dummy);
                SCRIPT_PutString(scripthandle, "Controls", buf, CONFIG_FunctionNumToName(JoystickDigitalFunctions[dummy][1]));
            }

            Bsprintf(buf, "ControllerAnalogScale%d", dummy);
            SCRIPT_PutNumber(scripthandle, "Controls", buf, JoystickAnalogueScale[dummy], FALSE, FALSE);

            Bsprintf(buf, "ControllerAnalogInvert%d", dummy);
            SCRIPT_PutNumber(scripthandle, "Controls", buf, JoystickAnalogueInvert[dummy], FALSE, FALSE);

            Bsprintf(buf, "ControllerAnalogDead%d", dummy);
            SCRIPT_PutNumber(scripthandle, "Controls", buf, JoystickAnalogueDead[dummy], FALSE, FALSE);

            Bsprintf(buf, "ControllerAnalogSaturate%d", dummy);
            SCRIPT_PutNumber(scripthandle, "Controls", buf, JoystickAnalogueSaturate[dummy], FALSE, FALSE);
        }
    }

    if (g_exMenuName[0])
        SCRIPT_PutString(scripthandle, "Comm Setup", "PlayerName", g_exMenuName);

    //SCRIPT_PutString(ud.config.scripthandle, "Comm Setup","RTSName",&ud.rtsname[0]);

 //   char commmacro[] = "CommbatMacro# ";

    //for (int dummy = 0; dummy < MAXRIDECULE; dummy++)
    //{
    //    commmacro[13] = dummy+'0';
    //    SCRIPT_PutString(ud.config.scripthandle, "Comm Setup",commmacro,&ud.ridecule[dummy][0]);
    //}

    SCRIPT_Save(scripthandle, setupfilename);

    if ((flags & 2) == 0)
        SCRIPT_Free(scripthandle);

    OSD_Printf("Wrote %s\n",setupfilename);
    CONFIG_WriteSettings();
    Bfflush(NULL);
}
