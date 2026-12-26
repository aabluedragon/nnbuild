// PowerSlave settings. Both menus use the same video, audio and input
// operations. The classic controls need no remaster art or game data.
#include "build.h"
#include "baselayer.h"
#include "nnbvideomode.h"
#include "nnbimport.h"
#include "sdl_inc.h"
#include "keyboard.h"
#include "control.h"
#include "joystick.h"
#include "exhumed.h"
#include "engine.h"
#include "menu.h"
#include "nnbnet.h"
#include "config.h"
#include "sound.h"
#include "names.h"
#include "input.h"
#include "light.h"
#include "sequence.h"
#include "view.h"
#include "cd.h"
#include "status.h"
#include "kexmenu.h"
#include "settings.h"
#include "osdcmds.h"
#include "timer.h"
#include <functional>
#include <string>
#include <vector>

PSVideoConfig PS_CurrentVideo()
{
    return { xres, yres, bpp, fullscreen, r_borderless, vsync, r_maxfps, max(1, upscalefactor) };
}

// r_borderless=2 is Build's useful default: make a window borderless only
// when its requested resolution is exactly the desktop resolution.  It is
// not the same as the user's explicit "Borderless" menu choice.  Reflect the
// renderer's test here so the video page cannot say BORDERLESS for an
// ordinary sized window.
static bool PS_AutoBorderlessMatchesDesktop(PSVideoConfig const &config)
{
#if defined(RENDERTYPESDL) && SDL_MAJOR_VERSION >= 2
    int const displays = SDL_GetNumVideoDisplays();
    int const display = r_displayindex >= 0 && r_displayindex < displays ? r_displayindex : 0;
    SDL_DisplayMode desktop;
    return displays > 0 && SDL_GetDesktopDisplayMode(display, &desktop) == 0
        && desktop.w == config.width && desktop.h == config.height;
#else
    UNREFERENCED_PARAMETER(config);
    return false;
#endif
}

int PS_WindowMode(PSVideoConfig const &config)
{
    if (config.fullscreen)
        return 1;
    return config.borderless == 1
        || (config.borderless == 2 && PS_AutoBorderlessMatchesDesktop(config)) ? 2 : 0;
}

void PS_SetWindowMode(PSVideoConfig &config, int mode)
{
    config.fullscreen = mode == 1;
    config.borderless = mode == 2;
}

int PS_NextFps(int fps, int direction)
{
    // calcFrameDelay uses -2 for uncapped, -1 for refresh rate and 0 for 1000.
    static int const values[] = { -2, -1, 30, 60, 120, 144, 165, 240, 1000 };
    if (fps == 0)
        fps = 1000;
    int index = 0;
    for (int i = 0; i < (int)ARRAY_SIZE(values); i++)
        if (values[i] == fps || (fps > values[i] && (i + 1 == (int)ARRAY_SIZE(values)
                                                      || fps < values[i + 1])))
        {
            index = i;
            break;
        }
    return values[(index + direction + (int)ARRAY_SIZE(values)) % (int)ARRAY_SIZE(values)];
}

int PS_ApplyVideo(PSVideoConfig const &config)
{
    int const savedBorderless = r_borderless;
    r_borderless = config.borderless;
    videoResetMode();
    auto const result = NNB_ApplyVideoMode({config.width, config.height, config.bpp, config.fullscreen}, config.upscale,
                                           [=] { r_borderless = savedBorderless; });
    if (result == NNB_VIDEO_FAILED)
    {
        LOG_F(ERROR, "PowerSlave: failed restoring old video mode.");
        return 0;
    }
    NNB_StoreVideoMode(gSetup);
    if (result == NNB_VIDEO_APPLIED)
    {
        gPSRenderScale = clamp(config.upscale, 1, 4);
        vsync = videoSetVsync(config.vsync);
        r_maxfps = config.maxfps;
        g_frameDelay = calcFrameDelay(r_maxfps);
    }
    else
        LOG_F(ERROR, "PowerSlave: unable to apply video mode %dx%d %s",
              config.width, config.height, config.fullscreen ? "fullscreen" : "windowed");
    onvideomodechange(bpp > 8);
    UpdateScreenSize();
    return result == NNB_VIDEO_APPLIED;
}

float PS_MouseSensitivity(int axis)
{
    return clamp(CONTROL_MouseAxesSensitivity[axis], .1f, 100.f);
}

void PS_SetMouseSensitivity(int axis, float value)
{
    CONTROL_SetAnalogAxisSensitivity(axis, clamp(value, .1f, 100.f),
                                     controldevice_mouse);
}

float PS_ControllerScale(int axis)
{
    return clamp(JoystickAnalogueScale[axis] / 65536.f, .1f, 3.f);
}

void PS_SetControllerScale(int axis, float value)
{
    int const scale = (int)(clamp(value, .1f, 3.f) * 65536.f + .5f);
    JoystickAnalogueScale[axis] = scale;
    CONTROL_SetAnalogAxisScale(axis, scale, controldevice_joystick);
}

int PS_ControllerDeadzone(int axis)
{
    return clamp(JoystickAnalogueDead[axis], 0, 9500);
}

void PS_SetControllerDeadzone(int axis, int value)
{
    int const deadzone = clamp(value, 0, 9500);
    JoystickAnalogueDead[axis] = deadzone;
    JoystickAnalogueSaturate[axis] = max(JoystickAnalogueSaturate[axis], deadzone);
    JOYSTICK_SetDeadZone(axis, deadzone, JoystickAnalogueSaturate[axis]);
}

int PS_VolumePercent(int volume)
{
    return clamp((clamp(volume, 0, 255) * 100 + 127) / 255, 0, 100);
}

int PS_AdjustVolume(int volume, int direction)
{
    int const percent = PS_VolumePercent(volume);
    return ((clamp(percent + direction * 5, 0, 100) * 255) + 50) / 100;
}

namespace {

using Text = std::string;
using Change = std::function<void(int)>;
using Action = std::function<void()>;

enum class Page
{
    Home, Game, Keyboard, Bindings, Mouse, MouseButtons, Controller, ControllerButtons,
    Axes, AssignButton, Video, Display, Audio
};

struct Row
{
    Text name, value;
    Change change;
    bool link;
};

struct Position
{
    Page page = Page::Home;
    int row = 0, top = 0;
};

enum { firstRow = 74, spacing = 12, visible = 9, margin = 30 };

Text number(int value) { return std::to_string(value); }
// Classic FONT2 has no percent or slash glyph.
Text percent(int n) { return number(n) + " pct"; }
Text decimal(float value)
{
    char text[24];
    Bsnprintf(text, sizeof(text), "%.2f", value);
    return text;
}

Text caps(Text text)
{
    for (char &c : text)
        c = c == '_' ? ' ' : c >= 'a' && c <= 'z' ? c-'a'+'A' : c < ' ' || c > '_' ? '?' : c;
    return text;
}

Text functionName(int function)
{
    if ((unsigned)function >= kMaxGameFunctions)
        return "None";
    if (function == gamefunc_Show_Scoreboard)
        return "Scoreboard";
    if (function == gamefunc_Third_Person_View)
        return "Third person";
    return gamefunctions[function];
}

Text keyName(int scan)
{
    char const *name = scan && scan != sc_Bad ? KB_ScanCodeToString(scan) : nullptr;
    return name && *name ? name : "-";
}

int cycle(int index, int dir, int count)
{
    return (index + (dir < 0 ? count-1 : 1)) % count;
}

// Plasma frames pump events several times. A complete press and release
// between draws must still select a row, and a held press must select once.
int pendingClick;
decltype(g_mouseCallback) previousMouseCallback;
void settingsMouse(int32_t button, int32_t down)
{
    if (previousMouseCallback)
        previousMouseCallback(button, down);
    if (down && (button == 2 || button == 5 || button == 6))
        pendingClick = button;
}

// Build a page only on entry or when a value changes. The render loop
// keeps servicing the live match, even in key capture and confirmation.
class Settings
{
    bool const remastered = KexMenu_Available();
    std::vector<Position> parents;
    Position pos;
    std::vector<Row> rows;
    Text title, notice, prompt;
    Action confirm;
    uint32_t noticeStart = 0;
    PSVideoConfig video = PS_CurrentVideo();
    int column = 0, capture = -1, axis = 0;
    int deviceButton = 0, deviceClick = 0;
    bool controller = false;
    bool done = false, dirty = false;
    int held = 0;
    uint32_t repeat = 0;

    void build();
    void bindings();
    void buttonList();
    void controllerAxes();
    void videoPage();
    void displayPage();
    void audioPage();
    void draw();
    void drawText(Text const &value, int x, int y, int width, int align, bool selected);
    void event();
    void back();
    void captureKey();
    void assignKey(int action, int scan);
    void mapButton(int function);
    void choose(int direction);
    void videoMode(nnb_vidfield_t field, int dir);
    void message(Text text)
    {
        notice = text;
        noticeStart = timerGetTicks();
    }
    void ask(Text question, Action action)
    {
        prompt = question;
        confirm = action;
    }
    void open(Page page, int start = 0)
    {
        parents.push_back(pos);
        pos = {page, start, 0};
        if (page == Page::Video)
        {
            videoGetModes();
            video = PS_CurrentVideo();
        }
    }
    void item(Text label, Text value, Change change)
    {
        rows.push_back({caps(label), caps(value), change, false});
    }
    void button(Text label, Action action)
    {
        rows.push_back({caps(label), "", [action](int) { action(); }, true});
    }
    void link(Text name, Page page) { button(name, [=] { open(page); }); }
    template<typename T>
    void toggle(Text name, T &value, Action apply = {}, char const *on = "On", char const *off = "Off")
    {
        item(name, value ? on : off, [this, &value, apply](int)
        {
            value = !value;
            if (apply)
                apply();
            dirty = true;
        });
    }
    void range(Text label, int &value, int step, int lo, int hi, Action apply = {})
    {
        item(label, number(value), [=, &value](int d)
        {
            value = clamp(value + d * step, lo, hi);
            if (apply)
                apply();
            dirty = true;
        });
    }
public:
    void run();
};

void Settings::build()
{
    rows.clear();
    switch (pos.page)
    {
    case Page::Home:
        title = "Settings";
        link("Game and HUD", Page::Game);
        link("Keyboard", Page::Keyboard);
        link("Mouse", Page::Mouse);
        link("Controller", Page::Controller);
        link("Video mode", Page::Video);
        link("Display", Page::Display);
        link("Sound", Page::Audio);
        button("Player setup", [this] {
            menu_Multiplayer();
            dirty = true;
            pendingClick = 0;
            KB_ClearLastScanCode();
        });
        button("Load config", [] { NNB_PickImport(false); });
        break;
    case Page::Game:
        title = "Game and HUD";
        toggle("Crosshair", gShowCrosshair);
        if (!g_kexMode)
            toggle("Auto aim", gPSAutoAim);
        toggle("Always run", auto_run);
        toggle("Run key", runkey_mode, {}, "Hold", "Invert");
        range("Field of view", gFov, 5, 60, 140, [] { if (g_kexMode) KexRender_SetFov(gFov); });
        item("Screen size", bFullScreen ? "Full" : percent(100 - screensize*5), [this](int d)
        {
            int const size = clamp((bFullScreen ? -1 : screensize) - d, -1, 14);
            bFullScreen = size < 0;
            screensize = max(size, 0);
            if (bFullScreen)
                UnMaskStatus();
            UpdateScreenSize();
            videoSetViewableArea(0, 0, xdim - 1, ydim - 1);
            dirty = true;
        });
        item("Show FPS", r_showfps ? number(r_showfps) : "Off", [this](int d)
        {
            r_showfps = cycle(r_showfps, d, 4);
            dirty = true;
        });
        toggle("Precache", useprecache);
        break;
    case Page::Keyboard:
        title = "Keyboard";
        link("Key bindings", Page::Bindings);
        button("Modern defaults", [this] {
            ask("Reset keyboard bindings?", [this] {
                CONFIG_SetDefaultKeys(g_kexMode ? kexkeydefaults : keydefaults);
                dirty = true;
                message("Modern bindings restored");
            });
        });
        button("Classic defaults", [this] {
            ask("Reset keyboard bindings?", [this] {
                CONFIG_SetDefaultKeys(oldkeydefaults);
                dirty = true;
                message("Classic bindings restored");
            });
        });
        break;
    case Page::Bindings:
        bindings();
        break;
    case Page::Mouse:
        title = "Mouse";
        toggle("Mouse input", gSetup.usemouse, [] { CONTROL_MouseEnabled = gSetup.usemouse && CONTROL_MousePresent; });
        link("Assign buttons", Page::MouseButtons);
        toggle("Mouse look", aimmode);
        toggle("Aim button", mouseaiming, {}, "Hold", "Toggle");
        toggle("Invert look", mouseflip);
        item("Sensitivity", decimal(CONTROL_MouseSensitivity), [this](int d) {
            CONTROL_MouseSensitivity = clamp(CONTROL_MouseSensitivity + d, .1f, 100.f);
            dirty = true;
        });
        for (int i = 0; i < 2; ++i)
            item(i ? "Vertical scale" : "Horizontal scale", decimal(PS_MouseSensitivity(i)), [=](int d) {
                PS_SetMouseSensitivity(i, PS_MouseSensitivity(i) + d*.5f);
                dirty = true;
            });
        toggle("Smoothing", CONTROL_MouseSmoothing);
        range("Dead zone", MouseDeadZone, 1, 0, 512);
        range("Axis bias", MouseBias, 1, 0, 32);
        break;
    case Page::Controller:
        title = "Controller";
        toggle("Controller input", gSetup.usejoystick, [] {
            if (gSetup.usejoystick)
                CONTROL_ScanForControllers();
            CONTROL_JoystickEnabled = gSetup.usejoystick && CONTROL_JoyPresent;
        });
        link("Assign buttons", Page::ControllerButtons);
        link("Configure axes", Page::Axes);
        toggle("Look smoothing", CONTROL_JoyLookSmoothing);
        if (!CONTROL_JoyPresent)
            title = "Controller offline";
        break;
    case Page::MouseButtons:
    case Page::ControllerButtons:
    case Page::AssignButton:
        buttonList();
        break;
    case Page::Axes:
        controllerAxes();
        break;
    case Page::Video:
        videoPage();
        break;
    case Page::Display:
        displayPage();
        break;
    case Page::Audio:
        audioPage();
        break;
    }
    pos.row = clamp(pos.row, 0, (int)rows.size() - 1);
}

void Settings::back()
{
    if (parents.empty())
        done = true;
    else
    {
        pos = parents.back();
        parents.pop_back();
    }
}

void Settings::bindings()
{
    title = column ? "Alternate keys" : "Primary keys";
    for (int f = 0; f < kMaxGameFunctions; ++f)
    {
        if (!gamefunctions[f][0])
            continue;
        item(functionName(f), keyName(KeyboardKeys[f][column]), [=](int d) {
            if (d == -2)
            {
                if (f == gamefunc_Show_Console)
                    message("Keep a console key");
                else
                    assignKey(f, sc_Bad);
            }
            else if (d)
                column ^= 1;
            else if (column && f == gamefunc_Show_Console)
                message("Use the primary slot");
            else
            {
                capture = f;
                KB_FlushKeyboardQueue();
                KB_ClearKeysDown();
                KB_ClearLastScanCode();
                OSD_CaptureKey(sc_None);
            }
        });
    }
}

void Settings::assignKey(int action, int scan)
{
    auto &keys = KeyboardKeys[action];
    int const old0 = keys[0], old1 = keys[1];
    if (scan != sc_Bad)
    {
        // Remove the previous owner only after explicit confirmation.
        for (int f = 0; f < kMaxGameFunctions; ++f)
            for (int slot = 0; slot < 2; ++slot)
                if (KeyboardKeys[f][slot] == scan)
                    KeyboardKeys[f][slot] = sc_Bad;
    }
    keys[column] = scan;
    CONFIG_MapKey(action, keys[0], old0, keys[1], old1);
    dirty = true;
}

void Settings::captureKey()
{
    int const scan = KB_GetLastScanCode();
    if (scan == sc_None && !quitevent && !NetworkMenuLevelChanging())
        return;
    int const f = capture;
    capture = -1;
    OSD_CaptureKey(KeyboardKeys[gamefunc_Show_Console][0]);
    KB_FlushKeyboardQueue();
    KB_ClearKeysDown();
    KB_ClearLastScanCode();
    if (scan == sc_Escape || scan == sc_None || quitevent || NetworkMenuLevelChanging())
        return;
    if (scan == sc_Bad || scan >= MAXBOUNDKEYS || keyName(scan) == "-")
    {
        message("Unsupported key");
        return;
    }
    if (scan == KeyboardKeys[f][column])
        return;
    if (scan == KeyboardKeys[gamefunc_Show_Console][0])
    {
        message("Move console key first");
        return;
    }
    if (CONTROL_KeyIsBound(scan) && scan != KeyboardKeys[f][1-column])
    {
        Text owner = "binding";
        for (int i = 0; i < kMaxGameFunctions; ++i)
            if (KeyboardKeys[i][0] == scan || KeyboardKeys[i][1] == scan)
            {
                owner = functionName(i);
                break;
            }
        ask("Replace " + owner + "?", [=] { assignKey(f, scan); });
    }
    else
        assignKey(f, scan);
}

void Settings::mapButton(int function)
{
    if (controller)
        JoystickFunctions[deviceButton][deviceClick] = function;
    else
    {
        if (!deviceClick)
            CONTROL_FreeMouseBind(deviceButton);
        MouseFunctions[deviceButton][deviceClick] = function;
    }
    CONTROL_MapButton(function, deviceButton, deviceClick,
                      controller ? controldevice_joystick : controldevice_mouse);
    dirty = true;
}

void Settings::buttonList()
{
    if (pos.page == Page::AssignButton)
    {
        title = "Choose action";
        for (int i = -1; i < kMaxGameFunctions; ++i)
        {
            if (i == gamefunc_Show_Console || (i >= 0 && !gamefunctions[i][0]))
                continue;
            button(functionName(i), [=] { mapButton(i); back(); });
        }
        return;
    }
    static char const *const mouseNames[] = {
        "Mouse 1", "Mouse 2", "Mouse 3", "Mouse 4", "Wheel up", "Wheel down",
        "Mouse 5", "Mouse 6", "Mouse 7", "Mouse 8"
    };
    static char const *const padNames[] = {
        "A", "B", "X", "Y", "Back", "Guide", "Start", "Left stick", "Right stick",
        "Left bumper", "Right bumper", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
        "Extra", "Paddle 1", "Paddle 2", "Paddle 3", "Paddle 4"
    };
    controller = pos.page == Page::ControllerButtons;
    title = controller ? "Pad buttons" : "Mouse buttons";
    item("Press type", deviceClick ? "Double" : "Single", [this](int) { deviceClick ^= 1; });
    for (int i = 0; i < (controller ? MAXJOYBUTTONS : MAXMOUSEBUTTONS); ++i)
    {
        if (!controller && deviceClick && (i == 4 || i == 5))
            continue;
        int const func = controller ? JoystickFunctions[i][deviceClick] : MouseFunctions[i][deviceClick];
        Text label = !controller ? mouseNames[i] : i < (int)ARRAY_SIZE(padNames) ? Text(padNames[i]) : "Button " + number(i+1);
        item(label, functionName(func), [=](int d) {
            deviceButton = i;
            if (d == -2)
                mapButton(-1);
            else if (!d)
            {
                int index = 0;
                for (int f = 0; f <= func && f < kMaxGameFunctions; ++f)
                    if (f != gamefunc_Show_Console && gamefunctions[f][0])
                        ++index;
                open(Page::AssignButton, index);
            }
            else
            {
                int f = func;
                do
                    f = cycle(f + 1, d, kMaxGameFunctions + 1) - 1;
                while (f == gamefunc_Show_Console || (f >= 0 && !gamefunctions[f][0]));
                mapButton(f);
            }
        });
    }
}

void Settings::controllerAxes()
{
    static char const *const axes[] = { "Left X", "Left Y", "Right X", "Right Y", "Left trigger", "Right trigger" };
    static char const *const roles[] = {"None", "Move", "Strafe", "Turn", "Look"};
    static int const maps[] = {-1, analog_moving, analog_strafing, analog_turning, analog_lookingupanddown};
    title = "Controller axes";
    item("Axis", axis < (int)ARRAY_SIZE(axes) ? Text(axes[axis]) : "Axis " + number(axis+1),
        [this](int d) { axis = cycle(axis, d, MAXJOYAXES); });
    int role = 0;
    for (int i = 0; i < (int)ARRAY_SIZE(maps); ++i)
        if (JoystickAnalogueAxes[axis] == maps[i])
            role = i;
    item("Action", roles[role], [=](int d) {
        JoystickAnalogueAxes[axis] = maps[cycle(role, d, ARRAY_SIZE(maps))];
        CONTROL_MapAnalogAxis(axis, JoystickAnalogueAxes[axis]);
        dirty = true;
    });
    toggle("Invert", JoystickAnalogueInvert[axis], [this] {
        CONTROL_SetAnalogAxisInvert(axis, JoystickAnalogueInvert[axis]);
    });
    item("Sensitivity", decimal(PS_ControllerScale(axis)), [this](int d) {
        PS_SetControllerScale(axis, PS_ControllerScale(axis) + .1f*d);
        dirty = true;
    });
    item("Dead zone", percent(PS_ControllerDeadzone(axis)/100), [this](int d) {
        PS_SetControllerDeadzone(axis, PS_ControllerDeadzone(axis)+100*d);
        dirty = true;
    });
    item("Saturation", percent(JoystickAnalogueSaturate[axis]/100), [this](int d) {
        auto &v = JoystickAnalogueSaturate[axis];
        v = clamp(v + d*100, PS_ControllerDeadzone(axis) + 100, 10000);
        JOYSTICK_SetDeadZone(axis, PS_ControllerDeadzone(axis), v);
        dirty = true;
    });
    for (int i = 0; i < 2; ++i)
        item(i ? "Positive" : "Negative", functionName(JoystickDigitalFunctions[axis][i]), [=](int d) {
            auto &action = JoystickDigitalFunctions[axis][i];
            do
                action = cycle(action+1, d, kMaxGameFunctions+1)-1;
            while (action == gamefunc_Show_Console || (action >= 0 && !gamefunctions[action][0]));
            CONTROL_MapDigitalAxis(axis, action, i);
            dirty = true;
        });
}

void Settings::videoMode(nnb_vidfield_t field, int dir)
{
    auto const old = nnb_videomode_t{video.width, video.height, video.bpp, video.fullscreen};
    auto const next = NNB_CycleVideoMode(old, field, dir < 0, validmode, validmodecnt);
    if (next == old)
        message("No other mode available");
    video.width = next.width;
    video.height = next.height;
    video.bpp = next.depth;
    video.fullscreen = next.fs;
}

void Settings::videoPage()
{
    title = "Video mode";
    item("Renderer", video.bpp > 8 ? "GPU" : "Software", [this](int d) { videoMode(NNB_RENDERER, d); });
    item("Resolution", number(video.width) + "x" + number(video.height), [this](int d) { videoMode(NNB_RESOLUTION, d); });
#ifndef __EMSCRIPTEN__
    static char const *const windows[] = { "Windowed", "Fullscreen", "Borderless" };
    item("Window mode", windows[PS_WindowMode(video)], [this](int d) {
        int const mode = cycle(PS_WindowMode(video), d, 3);
        if ((mode == 1) != !!video.fullscreen)
            videoMode(NNB_FULLSCREEN, d);
        if ((mode == 1) == !!video.fullscreen)
            PS_SetWindowMode(video, mode);
    });
    item("Vsync", video.vsync ? "On" : "Off", [this](int) { video.vsync = !video.vsync; });
#endif
    item("Frame limit", video.maxfps == -2 ? "Unlimited" : video.maxfps == -1 ? "Refresh rate" :
         number(video.maxfps ? video.maxfps : 1000),
         [this](int d) { video.maxfps = PS_NextFps(video.maxfps, d); });
    if (video.bpp <= 8)
        item("Pixel scale", number(video.upscale)+"x", [this](int d) { video.upscale = cycle(video.upscale-1, d, 4)+1; });
    button("Apply changes", [this] {
        if (PS_ApplyVideo(video))
        {
            dirty = true;
            message("Video mode applied");
        }
        else
            message("Could not apply mode");
        video = PS_CurrentVideo();
        videoGetModes();
        videoSetViewableArea(0, 0, xdim - 1, ydim - 1);
    });
}

void Settings::displayPage()
{
    title = "Display";
    auto color = [this](char const *label, float &value, float lo, float hi) {
        item(label, decimal(value), [=, &value](int d) {
            value = clamp(value + .05f*d, lo, hi);
            videoSetGamma();
            dirty = true;
        });
    };
    color("Brightness", g_videoGamma, MIN_GAMMA, MAX_GAMMA);
    color("Contrast", g_videoContrast, MIN_CONTRAST, MAX_CONTRAST);
    color("Saturation", g_videoSaturation, MIN_SATURATION, MAX_SATURATION);
    button("Reset colors", [this] {
        g_videoGamma = DEFAULT_GAMMA;
        g_videoContrast = DEFAULT_CONTRAST;
        g_videoSaturation = DEFAULT_SATURATION;
        videoSetGamma();
        dirty = true;
    });
    toggle("Aspect ratio", r_usenewaspect, {}, "Auto", "Classic");
#ifdef USE_OPENGL
    if (bpp > 8)
    {
        static char const *const filters[] = { "Nearest", "Linear", "Near mip", "Linear mip", "Blend mip", "Trilinear" };
        int const mode = clamp(gltexfiltermode, 0, (int)ARRAY_SIZE(filters)-1);
        item("Filtering", filters[mode], [=](int d) {
            OSD_Dispatch(("r_texfilter " + number(cycle(mode, d, ARRAY_SIZE(filters)))).c_str(), true);
            dirty = true;
        });
        item("Anisotropy", glanisotropy > 1 ? number(glanisotropy)+"x" : "Off", [this](int d) {
            int const current = clamp(glanisotropy, 1, 16);
            int const next = d > 0 ? (current == 16 ? 1 : current*2) : (current == 1 ? 16 : current/2);
            OSD_Dispatch(("r_anisotropy " + number(next)).c_str(), true);
            dirty = true;
        });
    }
#endif
}

void Settings::audioPage()
{
    title = "Sound";
    toggle("Sound effects", SoundToggle, [] {
        if (!SoundToggle)
        {
            StopAllSounds();
            StopLocalSound();
        }
    });
    item("Effects volume", percent(PS_VolumePercent(FXVolume)), [this](int d) {
        SetMasterFXVolume(FXVolume = PS_AdjustVolume(FXVolume, d));
        dirty = true;
    });
    toggle("Music", MusicToggle, [] { if (!MusicToggle) StopCDMusic(); });
    item("Music volume", percent(PS_VolumePercent(MusicVolume)), [this](int d) {
        setCDaudiovolume(MusicVolume = PS_AdjustVolume(MusicVolume, d));
        dirty = true;
    });
    item("Voices", number(NumVoices), [this](int d) {
        NumVoices = clamp(NumVoices + d*8, 8, 128);
        message("Applies at next launch");
        dirty = true;
    });
    item("Sample rate", number(MixRate), [this](int d) {
        int const rates[] = { 22050, 32000, 44100, 48000 };
        int index = 0;
        for (int i = 0; i < (int)ARRAY_SIZE(rates); ++i)
            if (MixRate >= rates[i])
                index = i;
        MixRate = rates[cycle(index, d, ARRAY_SIZE(rates))];
        message("Applies at next launch");
        dirty = true;
    });
    if (!remastered)
        button("Volume sliders", [this] {
            menu_AdjustVolume();
            dirty = true;
            pendingClick = 0;
            KB_ClearLastScanCode();
        });
}

void Settings::drawText(Text const &value, int x, int y, int width, int align, bool selected)
{
    if (value.empty())
        return;
    auto const text = caps(value);
    int height = 8;
    int size = remastered ? KexMenu_TextWidth(text.c_str(), height) : MyGetStringWidth(text.c_str());
    int zoom = 65536;
    // Keep the full label, especially for similar control names and the
    // last digits of the row count. Leave shorter text pixel aligned.
    if (remastered)
        while (size > width && height > 4)
            size = KexMenu_TextWidth(text.c_str(), --height);
    if (!remastered && size > width)
    {
        zoom = (width << 16) / size;
        size = width;
        height = mulscale16(8, zoom);
    }
    int const left = align == 0 ? x-size/2 : align > 0 ? x-size : x;
    int const shade = selected ? -12 : 7;
    y += (8-height)/2;
    if (remastered)
        KexMenu_Text(left, y, text.c_str(), height, shade, 0, 0);
    else if (zoom == 65536)
        myprintext(left, y, text.c_str(), shade);
    else
    {
        int cursor = left<<16;
        for (char c : text)
        {
            int const tile = seq_GetSeqPicnum(kSeqFont2, 0, c - 32);
            rotatesprite(cursor, y<<16, zoom, 0, tile, shade, kPalNormal,
                         RS_AUTO | RS_TOPLEFT, 0, 0, xdim-1, ydim-1);
            cursor += (tilesiz[tile].x+1)*zoom;
        }
    }
}

void Settings::draw()
{
    if (remastered)
        KexMenu_Backdrop();
    else
    {
        menu_DoPlasma(false);
        overwritesprite(55, 48, kMenuBlankTitleTile, 0, 2, kPalNormal);
    }
    int const count = rows.size();
    if (!confirm && capture < 0 && count > visible)
        drawText(title + "   " + number(pos.row+1) + " of " + number(count), 160, 56, 194, 0, true);
    else
        drawText(title, 160, 56, 194, 0, true);
    if (confirm || capture >= 0)
    {
        drawText(confirm ? prompt : functionName(capture), 160, 94, 290, 0, true);
        drawText(confirm ? "Enter to confirm" : "Press a new key", 160, 118, 275, 0, true);
        drawText("Esc to cancel", 160, 150, 260, 0, false);
        return;
    }

    pos.top = clamp(pos.top, max(0, pos.row - visible + 1), min(pos.row, max(count-visible, 0)));
    for (int i = pos.top; i < count && i < pos.top + visible; ++i)
    {
        int const y = firstRow + spacing*(i-pos.top);
        bool const selected = i == pos.row;
        auto const &row = rows[i];
        if (row.link)
            drawText(row.name, 160, y, 320-2*margin, 0, selected);
        else
        {
            int const valueWidth = min(141, (remastered ? KexMenu_TextWidth(row.value.c_str(), 8)
                                                        : MyGetStringWidth(row.value.c_str())) + 2);
            drawText(row.name, margin, y, 320-2*margin-valueWidth-8, -1, selected);
            drawText(row.value, 320-margin, y, valueWidth, 1, selected);
        }
        if (!selected)
            continue;
        if (remastered)
        {
            drawText(">", 13, y, 14, -1, true);
            drawText("<", 307, y, 14, 1, true);
        }
        else
        {
            // The original menu cursor is taller than these compact rows.
            for (int side : {0, 1})
                rotatesprite((side ? 303 : 17)<<16, (y+3)<<16, 28000, side ? 1024 : 0,
                    kMenuCursorTile, 0, kPalNormal, RS_AUTO | (side ? RS_YFLIP : 0), 0, 0, xdim-1, ydim-1);
        }
    }
    if (!notice.empty() && timerGetTicks()-noticeStart < 2300)
        drawText(notice, 160, 185, 308, 0, true);
    else
    {
        drawText("Back", 15, 185, 53, -1, true);
        char const *hint = rows[pos.row].link ? "Enter to select" : "Arrows to change";
        if (pos.page == Page::Home)
            hint = NNB_DropHint(false);
        else if (pos.page == Page::Bindings)
            hint = "Tab slot  Enter bind  Del clear";
        else if (pos.page == Page::Video && !rows[pos.row].link)
            hint = "Select apply to save";
        drawText(hint, 305, 185, 228, 1, false);
    }
}

void Settings::choose(int direction)
{
    if (capture >= 0)
        return;
    if (confirm)
    {
        if (direction == 0)
        {
            auto action = confirm;
            confirm = {};
            action();
        }
        return;
    }
    auto const &row = rows[pos.row];
    if (direction != 0 && row.link)
        return;
    if (direction == -2 && pos.page != Page::Bindings &&
        !((pos.page == Page::MouseButtons || pos.page == Page::ControllerButtons) && pos.row > 0))
        return;
    row.change(direction || pos.page == Page::Bindings || pos.page == Page::MouseButtons ||
               pos.page == Page::ControllerButtons ? direction : 1);
}

void Settings::event()
{
    vec2_t point;
    bool const pointer = mouseReadAbs(&point, &g_mouseAbs);
    vec2_t origin;
    int click = pendingClick;
    if (mouseMenuClick(&origin, &point))
    {
        auto region = [&](vec2_t p) {
            int const x = p.x >> 16, y = p.y >> 16;
            if (x < 0 || x >= 320) return -1;
            if (capture >= 0) return 0;
            if (confirm) return y >= 106 && y < 138 ? 1 : -1;
            if (y >= 178 && x < 82) return 1;
            if (y < firstRow-3 || y >= firstRow+spacing*visible-3) return -1;
            int const i = pos.top + (y-firstRow+3)/spacing;
            return i < (int)rows.size() ? 2 + i : -1;
        };
        if (region(origin) >= 0 && region(origin) == region(point))
            click = 1;
    }
    pendingClick = 0;
    int key = sc_None;
    if (pointer && click == 1)
    {
        int const x = point.x >> 16, y = point.y >> 16;
        if (capture >= 0)
        {
            KB_SetLastScanCode(sc_Escape);
        }
        else if (confirm)
            key = y >= 106 && y < 138 ? sc_Return : sc_Escape;
        else if (y >= 178 && x < 82)
            key = sc_Escape;
        else if (x >= 0 && x < 320 && y >= firstRow-3 && y < firstRow+spacing*visible-3)
        {
            int const i = pos.top + (y-firstRow+3)/spacing;
            if (i < (int)rows.size())
            {
                pos.row = i;
                if (rows[i].link || (x >= margin && x < 200))
                    key = sc_Return;
                else
                    key = x < 249 ? sc_LeftArrow : sc_RightArrow;
            }
        }
        g_mouseBits &= ~1;
    }
    else if (pointer && click == 2)
    {
        key = sc_Escape;
        if (capture >= 0)
            KB_SetLastScanCode(sc_Escape);
        g_mouseBits &= ~2;
    }
    else if (pointer && (click == 5 || click == 6))
        key = click == 5 ? sc_UpArrow : sc_DownArrow;
    if (capture >= 0)
    {
        captureKey();
        if (capture < 0)
            build();
        return;
    }

    // Read the press even when its release arrived in this frame, e.g.
    // during a renderer change or a slow browser frame.
    int const last = KB_GetLastScanCode();
    KB_ClearLastScanCode();
    if (!key)
        for (int scan : {sc_Escape, sc_BackSpace, sc_UpArrow, sc_DownArrow, sc_LeftArrow, sc_RightArrow,
                         sc_Return, sc_kpad_Enter, sc_Space, sc_Delete, sc_Tab, sc_PgUp, sc_PgDn, sc_Home, sc_End})
            if (KB_KeyDown[scan] || scan == last)
            {
                key = scan;
                break;
            }
    if (CONTROL_JoystickEnabled)
    {
        ControlInfo input{};
        CONTROL_GetInput(&input);
        if (!key && CONTROL_LastSeenInput == LastSeenInput::Joystick)
        {
            if (BUTTON(gamefunc_Escape) || BUTTON(gamefunc_Pause)) key = sc_Escape;
            else if (BUTTON(gamefunc_Move_Forward) || BUTTON(gamefunc_Look_Up)) key = sc_UpArrow;
            else if (BUTTON(gamefunc_Move_Backward) || BUTTON(gamefunc_Look_Down)) key = sc_DownArrow;
            else if (BUTTON(gamefunc_Strafe_Left) || BUTTON(gamefunc_Turn_Left)) key = sc_LeftArrow;
            else if (BUTTON(gamefunc_Strafe_Right) || BUTTON(gamefunc_Turn_Right)) key = sc_RightArrow;
            else if (BUTTON(gamefunc_Open) || BUTTON(gamefunc_Fire) || BUTTON(gamefunc_Jump)) key = sc_Return;
        }
    }
    if (!key)
    {
        held = 0;
        return;
    }
    bool const arrow = key == sc_UpArrow || key == sc_DownArrow || key == sc_LeftArrow || key == sc_RightArrow;
    uint32_t const now = timerGetTicks();
    if (held == key && !click && (!arrow || (int32_t)(now - repeat) < 0))
        return;
    repeat = now + (key == held ? 100 : 350);
    held = key;
    notice.clear();
    int const count = rows.size();

    if (key == sc_Escape || key == sc_BackSpace)
    {
        if (confirm)
            confirm = {};
        else
            back();
    }
    else if (key == sc_Return || key == sc_Space || key == sc_kpad_Enter)
        choose(0);
    else if (!confirm)
    {
        if (key == sc_UpArrow || key == sc_DownArrow)
            pos.row = cycle(pos.row, key == sc_UpArrow ? -1 : 1, count);
        else if (key == sc_Home || key == sc_End)
            pos.row = key == sc_Home ? 0 : count-1;
        else if (key == sc_PgUp || key == sc_PgDn)
            pos.row = clamp(pos.row + (key == sc_PgUp ? -visible : visible), 0, count-1);
        else if (key == sc_Delete)
            choose(-2);
        else if (key == sc_LeftArrow || key == sc_RightArrow || (key == sc_Tab && pos.page == Page::Bindings))
            choose(key == sc_LeftArrow ? -1 : 1);
    }
    if (capture < 0 && !done)
    {
        PlayLocalSound(StaticSound[arrow ? kSoundSwitchWtr1 : kSoundSwitchFoot], 0);
        build();
    }
}

void Settings::run()
{
    KB_ClearKeysDown();
    KB_ClearLastScanCode();
    KB_FlushKeyboardQueue();
    bool const grabbed = g_mouseGrabbed;
    mouseGrabInput(false);
    previousMouseCallback = g_mouseCallback;
    pendingClick = 0;
    mouseSetCallback(settingsMouse);
    build();
    while (!done && !quitevent)
    {
        HandleAsync();
        if (NetworkMenuLevelChanging() || quitevent)
            break;
        event();
        if (done || NetworkMenuLevelChanging())
            break;
        draw();
        videoNextPage();
        Exhumed_CaptureFrame();
    }
    if (capture >= 0)
        OSD_CaptureKey(KeyboardKeys[gamefunc_Show_Console][0]);
    if (dirty)
        CONFIG_WriteSetup(2);
    mouseSetCallback(previousMouseCallback);
    mouseGrabInput(grabbed);
    KB_ClearKeysDown();
    KB_ClearLastScanCode();
    KB_FlushKeyboardQueue();
    CONTROL_ClearAllButtons();
}

} // namespace

void PS_SettingsMenu()
{
    Settings{}.run();
}
