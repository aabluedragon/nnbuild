/*
 * control.c
 * MACT library controller handling
 *
 * Derived from MACT386.LIB disassembly by Jonathon Fowler
 *
 */

#include "control.h"

#include "_control.h"
#include "baselayer.h"
#include "build.h"
#include "common.h"
#include "compat.h"
#include "joystick.h"
#include "keyboard.h"
#include "mouse.h"
#include "osd.h"
#include "osdbind.h"
#include "osdcontrols.h"
#include <string>
#include "pragmas.h"

#ifdef __ANDROID__
#include "android.h"
#endif

// TODO: add mact cvars and make this user configurable
#define USERINPUTDELAY 500
#define USERINPUTFASTDELAY 60

bool CONTROL_Started         = false;
bool CONTROL_MouseEnabled    = false;
bool CONTROL_MousePresent    = false;
bool CONTROL_JoyPresent      = false;
bool CONTROL_JoystickEnabled = false;

uint64_t CONTROL_ButtonState     = 0;
uint64_t CONTROL_ButtonHeldState = 0;

LastSeenInput CONTROL_LastSeenInput;

float CONTROL_MouseAxesSensitivity[2] = { DEFAULTMOUSESENSITIVITY, DEFAULTMOUSESENSITIVITY };
float CONTROL_MouseSensitivity     = DEFAULTMOUSESENSITIVITY;
float CONTROL_MouseSensitivityUnit = DEFAULTMOUSEUNIT;

int32_t CONTROL_MouseSmoothing = false;
int32_t CONTROL_JoyLookSmoothing = false;
int32_t CONTROL_GamepadSticksSwapped = false;
float CONTROL_JoySensitivityUnit   = DEFAULTJOYUNIT;

static int32_t CONTROL_NumMouseButtons  = 0;
static int32_t CONTROL_NumJoyButtons    = 0;
static int32_t CONTROL_NumJoyAxes       = 0;

static ControlFunctionFlags_t CONTROL_Flags[CONTROL_NUM_FLAGS];

static ControlKeyMap_t CONTROL_KeyMapping[CONTROL_NUM_FLAGS];

static ControllerAxis_t joyAxes[MAXJOYAXES];

static ControlButtonState_t mouseButtons[MAXMOUSEBUTTONS];
static ControlButtonState_t joyButtons[MAXJOYBUTTONS];

static UserInputState_t userInput;

static int32_t (*ExtGetTime)(void);
static int32_t ticrate;
static uint8_t CONTROL_DoubleClickSpeed;

int32_t CONTROL_ButtonFlags[CONTROL_NUM_FLAGS];
ConsoleKeyBind_t CONTROL_KeyBinds[MAXBOUNDKEYS + MAXMOUSEBUTTONS];
bool CONTROL_BindsEnabled = 0;

#define CONTROL_CheckRange(which) ((unsigned)which >= (unsigned)CONTROL_NUM_FLAGS)
#define BIND(x, s, r, k) do { Xfree(x.cmdstr); x.cmdstr = s; x.repeat = r; x.key = k; } while (0)

void CONTROL_ClearAllBinds(void)
{
    for (int i=0; i<MAXBOUNDKEYS; i++)
        CONTROL_FreeKeyBind(i);
    for (int i=0; i<MAXMOUSEBUTTONS; i++)
        CONTROL_FreeMouseBind(i);
}

void CONTROL_BindKey(int i, char const * const cmd, int repeat, char const * const keyname)
{
    BIND(CONTROL_KeyBinds[i], Xstrdup(cmd), repeat, keyname);
}

void CONTROL_BindMouse(int i, char const * const cmd, int repeat, char const * const keyname)
{
    BIND(CONTROL_KeyBinds[MAXBOUNDKEYS + i], Xstrdup(cmd), repeat, keyname);
}

void CONTROL_FreeKeyBind(int i)
{
    BIND(CONTROL_KeyBinds[i], NULL, 0, NULL);
}

void CONTROL_FreeMouseBind(int i)
{
    BIND(CONTROL_KeyBinds[MAXBOUNDKEYS + i], NULL, 0, NULL);
}

static ControlBindMenu s_bindMenu;
static char const *const s_mouseNames[] = {
    "mouse1", "mouse2", "mouse3", "mouse4", "mwheelup",
    "mwheeldn", "mouse5", "mouse6", "mouse7", "mouse8"
};
static_assert(ARRAY_SIZE(s_mouseNames) == MAXMOUSEBUTTONS, "Missing mouse button name");

static int controlFindInput(char const *name, char const **canonical)
{
    for (auto const &key : sctokeylut)
        if (!Bstrcasecmp(name, key.key))
        {
            *canonical = key.key;
            return key.sc;
        }

    int button = 0;
    while (button < MAXMOUSEBUTTONS && Bstrcasecmp(name, s_mouseNames[button]))
        ++button;
    if (button == MAXMOUSEBUTTONS && s_bindMenu.mouseAlias)
        button = s_bindMenu.mouseAlias(name);
    if ((unsigned)button >= MAXMOUSEBUTTONS)
        return -1;

    *canonical = s_mouseNames[button];
    return MAXBOUNDKEYS + button;
}

static int profileScan(std::string const &key)
{
    if (key.empty() || !Bstrcasecmp(key.c_str(), "none")) return 0xff;
    auto const sc = KB_StringToScanCode(key.c_str());
    return sc > 0 && sc < 0xff ? (int)sc : -1;
}

static bool profileNumber(std::string const &value, int low, int high, int &result)
{
    if (value.empty() || value.size() > 9) return false;
    char *end;
    long const n = strtol(value.c_str(), &end, 10);
    if (*end || n < low || n > high) return false;
    result = int(n);
    return true;
}

int CONTROL_ApplyProfile(nnb_profile_t const &settings, ControlProfile const &p)
{
    using Entry = nnb_profile_entry_t;
    struct KeyPair { uint8_t primary, secondary; };
    std::vector<KeyPair> keys(p.count);
    std::vector<bool> bound(p.count, false);
    std::vector<int> assigned(p.count, 0);
    bool replaced[256] = {};
    for (int i = 0; i < p.count; ++i) keys[i] = {p.keys[i][0], p.keys[i][1]};

    int applied = 0, mapped = 0;
    auto button = [&](bool mouse, int i, int side, int action)
    {
        if (i < 0 || i >= (mouse ? MAXMOUSEBUTTONS : MAXJOYBUTTONSANDHATS)) return false;
        p.storeButton(mouse, i, side, action);
        if (mouse) CONTROL_FreeMouseBind(i);
        CONTROL_MapButton(action, i, side, mouse ? controldevice_mouse : controldevice_joystick);
        return true;
    };
    // A settings file may contain several name changes. Only send the last.
    char const *name = nullptr;
    for (auto const &e : settings)
    {
        int const i = e.index;
        int n;
        if (e.type == Entry::Name) { name = e.value.c_str(); continue; }
        if (e.type == Entry::Preference)
        {
            applied += p.preference(e.action.c_str(), e.value.c_str());
            continue;
        }
        if (e.type == Entry::Keys || e.type == Entry::AlternateKey ||
            e.type == Entry::Bind || e.type == Entry::Unbound)
        {
            int const action = p.action(e.action.c_str());
            if ((unsigned)action >= (unsigned)p.count) continue;
            auto &key = keys[action];
            if (e.type == Entry::AlternateKey)
            {
                if (!profileNumber(e.value, 0, 255, n) || (n && n != 255 && !*KB_ScanCodeToString(n))) continue;
                key.secondary = n ? n : 255;
            }
            else if (e.type == Entry::Keys)
            {
                int const k = profileScan(e.value), k2 = profileScan(e.second);
                if (k < 0 || k2 < 0) continue;
                key = { (uint8_t)k, (uint8_t)k2 };
            }
            else if (e.type == Entry::Unbound) key = { 255, 255 };
            else
            {
                char const *canonical = nullptr;
                int const scan = controlFindInput(e.value.c_str(), &canonical);
                if (scan >= MAXBOUNDKEYS)
                {
                    applied += button(true, scan - MAXBOUNDKEYS, 0, action);
                    continue;
                }
                if (scan <= 0 || scan >= 255) continue;
                // Reassign only keys explicitly present. Never honor an
                // unbindall, exec, alias or a free-form command from a file.
                if (!replaced[scan])
                {
                    for (auto &old : keys)
                    {
                        if (old.secondary == scan) old.secondary = 255;
                        if (old.primary == scan) old = {old.secondary, 255};
                    }
                    replaced[scan] = true;
                }
                if (!bound[action]) key = {(uint8_t)scan, 255};
                else if (key.primary != scan) key.secondary = scan;
                bound[action] = true;
            }
            assigned[action] |= e.type == Entry::AlternateKey ? 2 : 3;
            ++mapped;
            continue;
        }
        if (e.type == Entry::JoyButton || e.type == Entry::MouseButton || e.type == Entry::JoyDigital)
        {
            bool const clear = e.value.empty() || !Bstrcasecmp(e.value.c_str(), "none");
            int const action = clear ? -1 : p.action(e.value.c_str());
            if (!clear && (unsigned)action >= (unsigned)p.count) continue;
            if (e.type != Entry::JoyDigital)
                applied += button(e.type == Entry::MouseButton, i, e.side, action);
            else if ((unsigned)i < MAXJOYAXES)
            {
                p.digital[i][e.side] = action;
                CONTROL_MapDigitalAxis(i, action, e.side);
                ++applied;
            }
            continue;
        }
        if (e.type == Entry::MouseScale && p.mouseScale && (unsigned)i < ARRAY_SIZE(CONTROL_MouseAxesSensitivity) &&
            profileNumber(e.value, 0, 256000, n))
        {
            p.mouseScale[i] = n;
            CONTROL_SetAnalogAxisSensitivity(i, n / 2560.f, controldevice_mouse);
            ++applied;
            continue;
        }
        if ((unsigned)i >= MAXJOYAXES) continue;
        if (e.type == Entry::JoyAxis)
        {
            n = p.analog(e.value.c_str());
            if (n < 0 && !e.value.empty() && Bstrcasecmp(e.value.c_str(), "none")) continue;
            p.axes[i] = n;
            CONTROL_MapAnalogAxis(i, n);
        }
        else if (e.type == Entry::JoyScale && profileNumber(e.value, -1048576, 1048576, n))
        {
            p.scale[i] = n;
            CONTROL_SetAnalogAxisScale(i, n, controldevice_joystick);
        }
        else if (e.type == Entry::JoyInvert && profileNumber(e.value, 0, 1, n))
        {
            p.invert[i] = n;
            CONTROL_SetAnalogAxisInvert(i, n);
        }
        else if ((e.type == Entry::JoyDead || e.type == Entry::JoySaturate) &&
                 profileNumber(e.value, 0, p.setZone ? 65536 : 10000, n))
        {
            (e.type == Entry::JoyDead ? p.dead : p.saturate)[i] = n;
            if (p.setZone) p.setZone(i);
            else JOYSTICK_SetDeadZone(i, p.dead[i], p.saturate[i]);
        }
        else continue;
        ++applied;
    }

    // A compact profile can replace a key which already had a local
    // action. Keep shared keys only for mappings the profile specifies.
    bool explicitKey[256] = {};
    std::vector<KeyPair> prior(p.count);
    for (int i = 0; i < p.count; ++i)
    {
        prior[i] = {p.keys[i][0], p.keys[i][1]};
        if (assigned[i] & 1) explicitKey[keys[i].primary] = true;
        if (assigned[i] & 2) explicitKey[keys[i].secondary] = true;
    }
    explicitKey[0] = explicitKey[255] = false;
    for (int i = 0; i < p.count; ++i)
    {
        auto &key = keys[i];
        if (!(assigned[i] & 2) && explicitKey[key.secondary]) key.secondary = 255;
        if (!(assigned[i] & 1) && explicitKey[key.primary]) key = {key.secondary, 255};
    }

    // Reject pathological many-to-one key maps before regenerating command
    // strings for the games whose legacy keyboards have fixed buffers.
    int uses[256] = {};
    bool valid = true;
    for (auto const &key : keys)
    {
        if (key.primary && key.primary != 255 && ++uses[key.primary] > 4) valid = false;
        if (key.secondary && key.secondary != 255 && ++uses[key.secondary] > 4) valid = false;
    }
    if (valid)
    {
        applied += mapped;
        // The game rebuilds each bind from *all* actions sharing its key.
        // Publish the validated table before any of those callbacks run.
        for (int i = 0; i < p.count; ++i)
        {
            p.keys[i][0] = keys[i].primary;
            p.keys[i][1] = keys[i].secondary;
        }
        for (int i = 0; i < p.count; ++i)
        {
            auto const old = prior[i];
            if (keys[i].primary == old.primary && keys[i].secondary == old.secondary && !bound[i]) continue;
            if (p.mapKey) p.mapKey(i, keys[i].primary, old.primary, keys[i].secondary, old.secondary);
            else if (i == p.console) OSD_CaptureKey(keys[i].primary);
            else CONTROL_MapKey(i, keys[i].primary, keys[i].secondary);
        }
    }
    else OSD_Printf("Skipped keyboard bindings with over four actions on a single key.\n");
    if (name) applied += p.preference("name", name);
    return applied;
}

static void controlRecordAction(int action, int sc)
{
    if ((unsigned)action >= (unsigned)s_bindMenu.count)
        return;
    auto &keys = s_bindMenu.keys[action];
    if (keys[0] != sc)
    {
        keys[1] = keys[0];
        keys[0] = sc;
    }
    if (action == s_bindMenu.console)
        OSD_CaptureKey(sc);
}

static void controlUpdateMenu(char *command, int sc)
{
    if (!s_bindMenu.keys)
        return;
    if (s_bindMenu.actionAlias)
        controlRecordAction(s_bindMenu.actionAlias(command), sc);

    // One key can trigger several actions. Parse a copy after binding so
    // splitting the commands never changes what actually runs on a press.
    static char const prefix[] = "gamefunc_";
    while (command)
    {
        char *next = Bstrchr(command, ';');
        if (next)
            *next++ = 0;
        while (*command == ' ' || *command == '\t')
            ++command;
        if (!Bstrncasecmp(command, prefix, ARRAY_SIZE(prefix)-1))
            controlRecordAction(s_bindMenu.action(command + ARRAY_SIZE(prefix)-1), sc);
        command = next;
    }
}

static void controlPrintBind(ConsoleKeyBind_t const &bind)
{
    OSD_Printf("%-9s %s\"%s\"\n", bind.key, bind.repeat ? "" : "norepeat ", bind.cmdstr);
}

static int controlBind(osdcmdptr_t args)
{
    if (!args->numparms)
    {
        OSD_Printf("Current key bindings:\n");
        bool found = false;
        for (auto const &bind : CONTROL_KeyBinds)
            if (bind.key && bind.cmdstr)
            {
                controlPrintBind(bind);
                found = true;
            }
        if (!found)
            OSD_Printf("No binds found.\n");
        return OSDCMD_OK;
    }
    if (args->numparms == 1 && !Bstrcasecmp(args->parms[0], "showkeys"))
    {
        for (auto const &key : sctokeylut)
            OSD_Printf("%s\n", key.key);
        for (auto name : s_mouseNames)
            OSD_Printf("%s\n", name);
        return OSDCMD_OK;
    }

    char const *name;
    int const index = controlFindInput(args->parms[0], &name);
    if (index < 0)
        return s_bindMenu.extraBind ? s_bindMenu.extraBind(args) : OSDCMD_SHOWHELP;

    if (args->numparms == 1)
    {
        if (CONTROL_KeyIsBound(index))
            controlPrintBind(CONTROL_KeyBinds[index]);
        else
            OSD_Printf("%s is unbound\n", name);
        return OSDCMD_OK;
    }

    char command[2048];
    int repeat;
    if (!OSD_BindCommand(args, command, repeat))
        return OSDCMD_SHOWHELP;

    if (index < MAXBOUNDKEYS)
    {
        CONTROL_BindKey(index, command, repeat, name);
        controlUpdateMenu(command, index);
    }
    else
        CONTROL_BindMouse(index - MAXBOUNDKEYS, command, repeat, name);

    if (!OSD_ParsingScript())
        controlPrintBind(CONTROL_KeyBinds[index]);
    return OSDCMD_OK;
}

static int controlUnbind(osdcmdptr_t args)
{
    if (args->numparms != 1)
        return OSDCMD_SHOWHELP;
    char const *name;
    int const index = controlFindInput(args->parms[0], &name);
    if (index < 0)
        return OSDCMD_SHOWHELP;
    if (index < MAXBOUNDKEYS)
        CONTROL_FreeKeyBind(index);
    else
        CONTROL_FreeMouseBind(index - MAXBOUNDKEYS);
    OSD_Printf("unbound %s%s\n", index < MAXBOUNDKEYS ? "key " : "", name);
    return OSDCMD_OK;
}

static int controlUnbindAll(osdcmdptr_t)
{
    CONTROL_ClearAllBinds();
    for (int i = 0; i < s_bindMenu.count; ++i)
        s_bindMenu.keys[i][0] = s_bindMenu.keys[i][1] = 0xff;
    if (!OSD_ParsingScript())
        OSD_Printf("unbound all controls\n");
    return OSDCMD_OK;
}

void CONTROL_RegisterBindCommands(ControlBindMenu menu)
{
    s_bindMenu = menu;
    OSD_RegisterFunction("bind", "bind <key> [norepeat] <command> [arguments...]: assign a command. "
                         "Type \"bind showkeys\" for key names or \"bind\" for current bindings.", controlBind);
    OSD_RegisterFunction("unbind", "unbind <key>: remove a key or button binding", controlUnbind);
    OSD_RegisterFunction("unbindall", "unbindall: remove all console bindings", controlUnbindAll);
}

void CONTROL_WriteBinds(buildvfs_FILE fp)
{
    std::string escaped;
    for (auto const &bind : CONTROL_KeyBinds)
    {
        if (!bind.key || !bind.cmdstr)
            continue;
        buildvfs_fputstr(fp, "bind \"");
        buildvfs_fputstrptr(fp, bind.key);
        if (bind.repeat)
            buildvfs_fputstr(fp, "\" \"");
        else
            buildvfs_fputstr(fp, "\" norepeat \"");
        // osd_strtoken consumes backslash escapes inside quoted strings.
        // Preserve quoted arguments and paths across a settings reload.
        escaped.clear();
        for (char const *p = bind.cmdstr; *p; ++p)
        {
            if (*p == '"' || *p == '\\' || *p == '\n' || *p == '\r')
                escaped.push_back('\\');
            escaped.push_back(*p == '\n' ? 'n' : *p == '\r' ? 'r' : *p);
        }
        buildvfs_fputstrptr(fp, escaped.c_str());
        buildvfs_fputstr(fp, "\"\n");
    }
}

static void controlUpdateMouseState(ControlInfo *const info, bool consume, int ratio)
{
    vec2_t input;
    if (consume)
        mouseReadPos(&input.x, &input.y);
    else
        mousePeekPos(&input.x, &input.y);

    vec2f_t const raw = { input.x * CONTROL_MouseSensitivityUnit * CONTROL_MouseSensitivity * CONTROL_MouseAxesSensitivity[0],
                          input.y * CONTROL_MouseSensitivityUnit * CONTROL_MouseSensitivity * CONTROL_MouseAxesSensitivity[1] };
    vec2f_t finput = raw;

    static vec2f_t lastMouse;
    if (CONTROL_MouseSmoothing)
    {
        // A poll consumes half the new delta and the other half of the
        // previous poll. A preview already has the new delta up to this
        // frame. Show only the elapsed fraction of the previous half or
        // it all lands on the first frame of every tick.
        float const fraction = ratio * (1.f / 65536.f);
        finput.x = (raw.x + lastMouse.x * fraction) * .5f;
        finput.y = (raw.y + lastMouse.y * fraction) * .5f;
    }
    if (consume)
        lastMouse = raw;

    info->mousex = Blrintf(clamp(finput.x, -MAXSCALEDCONTROLVALUE, MAXSCALEDCONTROLVALUE));
    info->mousey = Blrintf(clamp(finput.y, -MAXSCALEDCONTROLVALUE, MAXSCALEDCONTROLVALUE));
}

// A renderer can see the next delta without taking it from the next
// gameplay input, changing smoothing history or polling any buttons.
void CONTROL_PeekMouse(ControlInfo *info, int ratio)
{
    if (CONTROL_MouseEnabled)
        controlUpdateMouseState(info, false, ratio);
    else
        info->mousex = info->mousey = 0;
}

static int32_t controlGetTime(void)
{
    static int32_t t = 0;
    t += 5;
    return t;
}

static void controlSetFlag(int which, int active)
{
    if (CONTROL_CheckRange(which)) return;

    ControlFunctionFlags_t &flags = CONTROL_Flags[which];

    if (flags.toggle == INSTANT_ONOFF)
        flags.active = active;
    else if (active)
        flags.buttonheld = FALSE;
    else if (flags.buttonheld == FALSE)
    {
        flags.buttonheld = TRUE;
        flags.active = (flags.active ? FALSE : TRUE);
    }
}

static int32_t controlKeyboardFunctionPressed(int32_t which)
{
    if (CONTROL_CheckRange(which) || !CONTROL_Flags[which].used)
        return FALSE;

    int r = 0;
    auto &mapped = CONTROL_KeyMapping[which];

    if (mapped.keyPrimary != KEYUNDEFINED && !CONTROL_KeyBinds[mapped.keyPrimary].cmdstr)
        r = !!KB_KeyDown[mapped.keyPrimary];

    if (mapped.keySecondary != KEYUNDEFINED && !CONTROL_KeyBinds[mapped.keySecondary].cmdstr)
        r |= !!KB_KeyDown[mapped.keySecondary];

    return r;
}

#if 0
void CONTROL_ClearKeyboardFunction(int32_t which)
{
    if (CONTROL_CheckRange(which) || !CONTROL_Flags[which].used)
        return;

    auto &mapped = CONTROL_KeyMapping[which];

    if (mapped.key1 != KEYUNDEFINED)
        KB_KeyDown[mapped.key1] = 0;

    if (mapped.key2 != KEYUNDEFINED)
        KB_KeyDown[mapped.key2] = 0;
}
#endif

void CONTROL_DefineFlag(int which, int toggle)
{
    if (CONTROL_CheckRange(which)) return;

    ControlFunctionFlags_t &flags = CONTROL_Flags[which];

    flags.active     = FALSE;
    flags.buttonheld = FALSE;
    flags.cleared    = 0;
    flags.toggle     = toggle;
    flags.used       = TRUE;
}

void CONTROL_MapKey(int32_t which, kb_scancode key1, kb_scancode key2)
{
    if (CONTROL_CheckRange(which)) return;

    CONTROL_KeyMapping[which].keyPrimary = key1 ? key1 : KEYUNDEFINED;
    CONTROL_KeyMapping[which].keySecondary = key2 ? key2 : KEYUNDEFINED;
}

#if 0
void CONTROL_PrintKeyMap(void)
{
    int32_t i;

    for (i=0; i<CONTROL_NUM_FLAGS; i++)
    {
        initprintf("function %2d key1=%3x key2=%3x\n",
                   i, CONTROL_KeyMapping[i].key1, CONTROL_KeyMapping[i].key2);
    }
}

void CONTROL_PrintControlFlag(int32_t which)
{
    initprintf("function %2d active=%d used=%d toggle=%d buttonheld=%d cleared=%d\n",
               which, CONTROL_Flags[which].active, CONTROL_Flags[which].used,
               CONTROL_Flags[which].toggle, CONTROL_Flags[which].buttonheld,
               CONTROL_Flags[which].cleared);
}

void CONTROL_PrintAxes(void)
{
    int32_t i;

    initprintf("numjoyaxes=%d\n", CONTROL_NumJoyAxes);
    for (i=0; i<CONTROL_NumJoyAxes; i++)
    {
        initprintf("axis=%d analog=%d digital1=%d digital2=%d\n",
                   i, CONTROL_JoyAxesMap[i].analogmap,
                   CONTROL_JoyAxesMap[i].minmap, CONTROL_JoyAxesMap[i].maxmap);
    }
}
#endif

void CONTROL_MapButton(int whichfunction, int whichbutton, int doubleclicked, controldevice device)
{
    ControlButtonMap_t *set;

    if (CONTROL_CheckRange(whichfunction)) whichfunction = BUTTONUNDEFINED;

    switch (device)
    {
    case controldevice_mouse:
        if ((unsigned)whichbutton >= (unsigned)MAXMOUSEBUTTONS)
            return;
        set = &mouseButtons[whichbutton].mapping;
        break;

    case controldevice_joystick:
        if ((unsigned)whichbutton >= (unsigned)MAXJOYBUTTONS)
            return;
        set = &joyButtons[whichbutton].mapping;
        break;

    default:
        return;
    }

    if (doubleclicked)
        set->doubleclicked = whichfunction;
    else
        set->singleclicked = whichfunction;
}

void CONTROL_MapAnalogAxis(int whichaxis, int whichanalog)
{
    ControllerAxisMap_t &set = joyAxes[whichaxis].mapping;

    if ((unsigned)whichanalog >= (unsigned)analog_maxtype && whichanalog != -1)
        return;

    set.analogmap = whichanalog;
}

void JOYSTICK_SetDeadZone(int32_t axis, uint16_t dead, uint16_t satur)
{
    joyAxes[axis].deadzone = dead;
    joyAxes[axis].saturation = satur;
}

void CONTROL_SetAnalogAxisScale(int32_t whichaxis, int32_t axisscale, controldevice device)
{
    float *set;

    switch (device)
    {
    case controldevice_mouse:
        if ((unsigned) whichaxis >= ARRAY_SIZE(CONTROL_MouseAxesSensitivity))
            return;

        set = &CONTROL_MouseAxesSensitivity[whichaxis];
        break;

    case controldevice_joystick:
        if ((unsigned) whichaxis >= (unsigned) MAXJOYAXES)
            return;

        set = &joyAxes[whichaxis].sensitivity;
        break;

    default:
        return;
    }

    *set = (float)axisscale / 24576.f;
}

void CONTROL_SetAnalogAxisSensitivity(int32_t whichaxis, float axissens, controldevice device)
{
    float *set;

    switch (device)
    {
    case controldevice_mouse:
        if ((unsigned) whichaxis >= ARRAY_SIZE(CONTROL_MouseAxesSensitivity))
            return;

        set = &CONTROL_MouseAxesSensitivity[whichaxis];
        break;

    case controldevice_joystick:
        if ((unsigned) whichaxis >= (unsigned) MAXJOYAXES)
            return;

        set = &joyAxes[whichaxis].sensitivity;
        break;

    default:
        return;
    }

    *set = axissens;
}

void CONTROL_SetAnalogAxisInvert(int32_t whichaxis, int32_t invert)
{
    bool *set = &joyAxes[whichaxis].invert;
    *set = invert;
}

void CONTROL_MapDigitalAxis(int32_t whichaxis, int32_t whichfunction, int32_t direction)
{
    ControllerAxisMap_t &set = joyAxes[whichaxis].mapping;

    if (CONTROL_CheckRange(whichfunction)) whichfunction = AXISUNDEFINED;

    switch (direction)  	// JBF: this is all very much a guess. The ASM puzzles me.
    {
    case axis_up:
    case axis_left:
        set.minmap = whichfunction;
        break;
    case axis_down:
    case axis_right:
        set.maxmap = whichfunction;
        break;
    default:
        break;
    }
}

void CONTROL_ClearAssignments(void)
{
    memset(joyAxes, 0, sizeof(joyAxes));
    memset(joyButtons, 0, sizeof(joyButtons));

    for (auto &i : joyButtons)
    {
        i.mapping.doubleclicked = BUTTONUNDEFINED;
        i.mapping.singleclicked = BUTTONUNDEFINED;
    }

    memset(mouseButtons, 0, sizeof(mouseButtons));

    for (auto &i : mouseButtons)
    {
        i.mapping.doubleclicked = BUTTONUNDEFINED;
        i.mapping.singleclicked = BUTTONUNDEFINED;
    }

    memset(CONTROL_KeyMapping, KEYUNDEFINED, sizeof(CONTROL_KeyMapping));

    for (auto & i : CONTROL_MouseAxesSensitivity)
        i = DEFAULTMOUSESENSITIVITY;

    for (auto & i : joyAxes)
        i.sensitivity = DEFAULTAXISSENSITIVITY;
}

static int controlHandleClickStates(int32_t bits, int32_t tm, int32_t NumButtons, ControlButtonState_t *const b)
{
    int32_t i=NumButtons-1;
    int retval = 0;

    for (; i>=0; i--)
    {
        int const bs = (bits >> i) & 1;

        b[i].state  = bs;
        b[i].clickedState = FALSE;

        if (bs)
        {
            retval = 1;

            if (b[i].clicked == FALSE)
            {
                b[i].clicked = TRUE;

                if (b[i].clickedCount == 0 || tm > b[i].clickedTime)
                {
                    b[i].clickedTime  = tm + CONTROL_DoubleClickSpeed;
                    b[i].clickedCount = 1;
                }
                else if (tm < b[i].clickedTime)
                {
                    b[i].clickedState = TRUE;
                    b[i].clickedTime  = 0;
                    b[i].clickedCount = 2;
                }
            }
            else if (b[i].clickedCount == 2)
            {
                b[i].clickedState = TRUE;
            }

            continue;
        }

        if (b[i].clickedCount == 2)
            b[i].clickedCount = 0;

        b[i].clicked = FALSE;
    }

    return retval;
}

static void controlUpdateButtonStates(void)
{
    int32_t const t = ExtGetTime();

    if (CONTROL_MouseEnabled)
        controlHandleClickStates(mouseReadControlButtons(), t, CONTROL_NumMouseButtons, mouseButtons);
    else
        g_mousePressedBits = 0;

    if (CONTROL_JoystickEnabled)
    {
        if (controlHandleClickStates(JOYSTICK_GetButtons(), t, CONTROL_NumJoyButtons, joyButtons))
            CONTROL_LastSeenInput = LastSeenInput::Joystick;
    }
}

static int controllerDigitizeAxis(int axis)
{
    ControllerAxisState_t &set     = joyAxes[axis].axis;
    ControllerAxisState_t &lastset = joyAxes[axis].last;

    set.digitalCleared = lastset.digitalCleared;

    if (set.analog > 0)
    {
        if (set.analog > DIGITALAXISANALOGTHRESHOLD || (set.analog > MINDIGITALAXISANALOGTHRESHOLD && lastset.digital == 1))
            set.digital = 1;
        else
            set.digitalCleared = 0;

        return 1;
    }
    else if (set.analog < 0)
    {
        if (set.analog < -DIGITALAXISANALOGTHRESHOLD || (set.analog < -MINDIGITALAXISANALOGTHRESHOLD && lastset.digital == -1))
            set.digital = -1;
        else
            set.digitalCleared = 0;

        return 1;
    }
    else
        set.digitalCleared = 0;

    return 0;
}

static inline int32_t joydist(int x, int y) { return ksqrt(x * x + y * y); }

// The physical axis that feeds logical axis `index`. On a game controller the
// two sticks can be exchanged as a pair.
static int controlSourceAxis(int index)
{
    if (!CONTROL_GamepadSticksSwapped || !joystick.isGameController)
        return index;

    switch (index)
    {
        case CONTROLLER_AXIS_LEFTX:  return CONTROLLER_AXIS_RIGHTX;
        case CONTROLLER_AXIS_LEFTY:  return CONTROLLER_AXIS_RIGHTY;
        case CONTROLLER_AXIS_RIGHTX: return CONTROLLER_AXIS_LEFTX;
        case CONTROLLER_AXIS_RIGHTY: return CONTROLLER_AXIS_LEFTY;
        default:                     return index;
    }
}

static void controlUpdateAxisState(int index, ControlInfo *const info)
{
    int const  source = controlSourceAxis(index);
    int const  in  = joystick.pAxis[source];
    auto &     a   = joyAxes[index];
    auto const out = &a.axis;

    a.last = a.axis;
    *out = {};

    // How far the stick is pushed, 0..10000: for the two sticks the distance
    // of the stick from its middle, for any other axis the axis alone.
    bool const stick = index <= CONTROLLER_AXIS_LEFTY || (joystick.isGameController && (index <= CONTROLLER_AXIS_RIGHTY));
    int const reach = stick ? min(10000, joydist(joystick.pAxis[source & ~1], joystick.pAxis[source | 1]) * 10000 / 32767)
                            : min(10000, klabs(in * 10000 / 32767));

    // Nothing inside the dead zone, full at the saturation, and straight in
    // between (it used to multiply the push by itself and jump to full at the
    // saturation; and an axis pushed a little off its line never got there).
    // A stick keeps its direction: each axis is its share of the push.
    if (reach <= a.deadzone || !in)
        out->analog = 0;
    else
    {
        int const span = max(1, (int)a.saturation - (int)a.deadzone);
        float amount = min(1.f, float(reach - a.deadzone) / span);
        // Turning and looking keep a finer middle for aiming (about what
        // they had before), moving and strafing are straight.
        if (a.mapping.analogmap == analog_turning || a.mapping.analogmap == analog_lookingupanddown)
            amount *= amount;
        float const share = stick ? float(in) * 10000.f / (32767.f * max(1, reach)) : (float)ksgn(in);
        out->analog = Blrintf(clamp(32767.f * amount * share, -32767.f, 32767.f));
    }

    if (controllerDigitizeAxis(index))
        CONTROL_LastSeenInput = LastSeenInput::Joystick;

    int const invert = !!a.invert;
    int const clamped = Blrintf(clamp<float>(a.axis.analog * CONTROL_JoySensitivityUnit * a.sensitivity, -MAXSCALEDCONTROLVALUE, MAXSCALEDCONTROLVALUE));
    a.axis.analog  = (clamped ^ -invert) + invert;

    if (CONTROL_JoyLookSmoothing && (a.mapping.analogmap == analog_turning || a.mapping.analogmap == analog_lookingupanddown))
    {
        // Low-pass the look axes: move half of the way to the new reading.
        static int32_t smoothed[MAXJOYAXES];
        if ((unsigned)index < ARRAY_SIZE(smoothed))
        {
            smoothed[index] = (smoothed[index] + a.axis.analog) / 2;
            a.axis.analog = smoothed[index];
        }
    }

    switch (a.mapping.analogmap)
    {
        case analog_turning:          info->dyaw   += a.axis.analog; break;
        case analog_strafing:         info->dx     += a.axis.analog; break;
        case analog_lookingupanddown: info->dpitch += a.axis.analog; break;
        case analog_elevation:        info->dy     += a.axis.analog; break;
        case analog_rolling:          info->droll  += a.axis.analog; break;
        case analog_moving:           info->dz     += a.axis.analog; break;
        default: break;
    }
}

void CONTROL_PumpEvents(void)
{
#ifdef __EMSCRIPTEN__
    // Both menus and the local view poll while drawing. Yielding here
    // could present an incomplete frame or delay the next one.
    handleevents(false);
#else
    handleevents();
#endif
}

static void controlPollDevices(ControlInfo *const info)
{
    memset(info, 0, sizeof(ControlInfo));
    CONTROL_PumpEvents();
#ifdef __EMSCRIPTEN__
    // In the browser a controller is always used when there is one: the page's
    // touch controls are one (their stick is a gamepad's left stick,
    // platform/web/index.html), and a game's saved settings may have the
    // controller off.
    CONTROL_JoystickEnabled = CONTROL_JoyPresent;
#endif

#ifdef __ANDROID__
    CONTROL_Android_PollDevices(info);
#endif

    if (CONTROL_MouseEnabled)
        controlUpdateMouseState(info, true, 65536);

    if (CONTROL_JoystickEnabled)
    {
        for (int i=joystick.numAxes-1; i>=0; i--)
            controlUpdateAxisState(i, info);
    }

    controlUpdateButtonStates();
}

static void controlUpdateFlagsFromAxes(int32_t *const p1)
{
    if (CONTROL_NumJoyAxes)
    {
        int axis = CONTROL_NumJoyAxes - 1;
        int retval = 0;

        do
        {
            auto &a = joyAxes[axis];
            if (!a.axis.digital)
                continue;

            int const j = (a.axis.digital < 0) ? a.mapping.minmap : a.mapping.maxmap;

            if (j != AXISUNDEFINED)
            {
                p1[j] = 1;
                retval = 1;
            }
        }
        while (axis--);

        if (retval)
            CONTROL_LastSeenInput = LastSeenInput::Joystick;
    }
}

static void controlUpdateFlagsFromButtons(int32_t *const p1)
{
    if (CONTROL_NumMouseButtons)
    {
        int i = CONTROL_NumMouseButtons-1, j;

        do
        {
            if (!CONTROL_KeyBinds[MAXBOUNDKEYS + i].cmdstr)
            {
                j = mouseButtons[i].mapping.doubleclicked;
                if (j != KEYUNDEFINED)
                    p1[j] |= mouseButtons[i].clickedState;

                j = mouseButtons[i].mapping.singleclicked;
                if (j != KEYUNDEFINED)
                    p1[j] |= mouseButtons[i].state;
            }

            if (!CONTROL_BindsEnabled)
                continue;

            if (CONTROL_KeyBinds[MAXBOUNDKEYS + i].cmdstr && mouseButtons[i].state)
            {
                if (CONTROL_KeyBinds[MAXBOUNDKEYS + i].repeat || (CONTROL_KeyBinds[MAXBOUNDKEYS + i].laststate == 0))
                    OSD_Dispatch(CONTROL_KeyBinds[MAXBOUNDKEYS + i].cmdstr, true);
            }
            CONTROL_KeyBinds[MAXBOUNDKEYS + i].laststate = mouseButtons[i].state;
        }
        while (i--);
    }

    if (CONTROL_NumJoyButtons)
    {
        int i=CONTROL_NumJoyButtons-1, j;
        int retval = 0;

        do
        {
            j = joyButtons[i].mapping.doubleclicked;
            if (j != KEYUNDEFINED)
            {
                auto const state = joyButtons[i].clickedState;
                p1[j] |= state;
                retval |= state;
            }

            j = joyButtons[i].mapping.singleclicked;
            if (j != KEYUNDEFINED)
            {
                auto const state = joyButtons[i].state;
                p1[j] |= state;
                retval |= state;
            }
        }
        while (i--);

        if (retval)
            CONTROL_LastSeenInput = LastSeenInput::Joystick;
    }
}

void CONTROL_ClearButton(int whichbutton)
{
    if (CONTROL_CheckRange(whichbutton)) return;

#ifdef __ANDROID__
    CONTROL_Android_ClearButton(whichbutton);
#endif

    BUTTONCLEAR(whichbutton);
    CONTROL_Flags[whichbutton].cleared = TRUE;
}

void CONTROL_ClearAllButtons(void)
{
    CONTROL_ButtonHeldState = 0;
    CONTROL_ButtonState = 0;

    for (auto & c : CONTROL_Flags)
        c.cleared = TRUE;
}

void CONTROL_ProcessBinds(void)
{
    if (!CONTROL_BindsEnabled)
        return;

    int i = MAXBOUNDKEYS-1;

    do
    {
        if (CONTROL_KeyBinds[i].cmdstr)
        {
            auto const keyPressed = KB_KeyPressed(i);

            if (keyPressed && (CONTROL_KeyBinds[i].repeat || (CONTROL_KeyBinds[i].laststate == 0)))
            {
                CONTROL_LastSeenInput = LastSeenInput::Keyboard;
                OSD_Dispatch(CONTROL_KeyBinds[i].cmdstr, true);
            }

            CONTROL_KeyBinds[i].laststate = keyPressed;
        }
    }
    while (i--);
}

static void controlUpdateGameFunctions(void)
{
    controlUpdateFlagsFromButtons(CONTROL_ButtonFlags);
    controlUpdateFlagsFromAxes(CONTROL_ButtonFlags);

    CONTROL_ButtonHeldState = CONTROL_ButtonState;
    CONTROL_ButtonState = 0;

    int i = CONTROL_NUM_FLAGS-1;

    do
    {
        controlSetFlag(i, controlKeyboardFunctionPressed(i) | CONTROL_ButtonFlags[i]);

        if (CONTROL_Flags[i].cleared == FALSE) BUTTONSET(i, CONTROL_Flags[i].active);
        else if (CONTROL_Flags[i].active == FALSE) CONTROL_Flags[i].cleared = 0;
    }
    while (i--);

    memset(CONTROL_ButtonFlags, 0, sizeof(CONTROL_ButtonFlags));
}

void CONTROL_GetInput(ControlInfo *info)
{
#ifdef __ANDROID__
    CONTROL_Android_PollDevices(info);
#endif
    controlPollDevices(info);
    controlUpdateGameFunctions();
    inputchecked = 1;
}

static void CONTROL_ResetJoystickValues()
{
    CONTROL_NumJoyAxes      = min(MAXJOYAXES, joystick.numAxes);
    CONTROL_NumJoyButtons   = min(MAXJOYBUTTONS, joystick.numButtons + 4 * (joystick.numHats > 0));
    CONTROL_JoystickEnabled = CONTROL_JoyPresent = !!((inputdevices & DEV_JOYSTICK) >> 2);
}

void CONTROL_ScanForControllers()
{
    joyScanDevices();
    CONTROL_ResetJoystickValues();
}

bool CONTROL_Startup(controltype which, int32_t(*TimeFunction)(void), int32_t ticspersecond)
{
    UNREFERENCED_PARAMETER(which);

    if (CONTROL_Started) return false;

    static osdcvardata_t cvars_mact [] =
    {
        { "in_mousexsens", "horizontal mouse sensitivity multiplier", (void *)&CONTROL_MouseAxesSensitivity[0], CVAR_FLOAT, 0, 100 },
        { "in_mouseysens", "vertical mouse sensitivity multiplier",   (void *)&CONTROL_MouseAxesSensitivity[1], CVAR_FLOAT, 0, 100 },
        { "in_mouseunit",  "base mouse input unit",                   (void *)&CONTROL_MouseSensitivityUnit,    CVAR_FLOAT, 0, 1 },
        { "in_joyunit",    "base controller input unit",              (void *)&CONTROL_JoySensitivityUnit,      CVAR_FLOAT, 0, 1 },
        { "sensitivity",   "master mouse sensitivity multiplier",     (void *)&CONTROL_MouseSensitivity,        CVAR_FLOAT, 0, 100 },
        { "cl_mousesmooth",   "smooth mouse movement between frames",      (void *)&CONTROL_MouseSmoothing,          CVAR_BOOL, 0, 1 },
        { "cl_joysmoothing",  "smooth controller look movement",           (void *)&CONTROL_JoyLookSmoothing,        CVAR_BOOL, 0, 1 },
        { "cl_swapjoysticks", "exchange the left and right controller sticks", (void *)&CONTROL_GamepadSticksSwapped, CVAR_BOOL, 0, 1 },
    };

    for (auto& cv : cvars_mact)
        OSD_RegisterCvar(&cv, osdcmd_cvar_set);

    ExtGetTime = TimeFunction ? TimeFunction : controlGetTime;

    // what the fuck???
    ticrate = ticspersecond;
    CONTROL_DoubleClickSpeed = (ticspersecond * 57) / 100;

    if (CONTROL_DoubleClickSpeed <= 0)
        CONTROL_DoubleClickSpeed = 1;

    if (initinput(CONTROL_ScanForControllers))
        return true;

    KB_Startup();

    CONTROL_NumMouseButtons = MAXMOUSEBUTTONS;
    CONTROL_MousePresent    = MOUSE_Startup();

    if (!(CONTROL_MouseEnabled = CONTROL_MousePresent))
        DVLOG_F(LOG_INPUT, "No mice found.");

    CONTROL_ResetJoystickValues();

#ifdef GEKKO
    if (!CONTROL_JoyPresent)
        DVLOG_F(LOG_INPUT, "No controllers found.");
#endif

    CONTROL_ButtonState     = 0;
    CONTROL_ButtonHeldState = 0;

    for (auto & CONTROL_Flag : CONTROL_Flags)
        CONTROL_Flag.used = FALSE;

    CONTROL_Started = TRUE;

    return false;
}

void CONTROL_Shutdown(void)
{
    if (!CONTROL_Started)
        return;

    CONTROL_ClearAllBinds();

    MOUSE_Shutdown();
    uninitinput();

    CONTROL_Started = FALSE;
}

// temporary hack until input is unified

#define SCALEAXIS(x) (joyAxes[CONTROLLER_AXIS_ ## x].axis.analog * 10000 / 32767)
#define SATU(x) (joyAxes[CONTROLLER_AXIS_ ## x].saturation)

UserInput *CONTROL_GetUserInput(UserInput *info)
{
    if (info == nullptr)
        info = &userInput.local;

    direction newdir = dir_None;

    if ((joyAxes[CONTROLLER_AXIS_LEFTY].axis.digital == -1 && SCALEAXIS(LEFTY) <= -SATU(LEFTY))
        || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_DPAD_UP)))
        newdir = dir_Up;
    else if ((joyAxes[CONTROLLER_AXIS_LEFTY].axis.digital == 1 && SCALEAXIS(LEFTY) >= SATU(LEFTY))
                || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_DPAD_DOWN)))
        newdir = dir_Down;
    else if ((joyAxes[CONTROLLER_AXIS_LEFTX].axis.digital == -1 && SCALEAXIS(LEFTX) <= -SATU(LEFTX))
                || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_DPAD_LEFT)))
        newdir = dir_Left;
    else if ((joyAxes[CONTROLLER_AXIS_LEFTX].axis.digital == 1 && SCALEAXIS(LEFTX) >= SATU(LEFTX))
                || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_DPAD_RIGHT)))
        newdir = dir_Right;

    // allow the user to press the dpad as fast as they like without being rate limited
    if (newdir == dir_None)
    {
        userInput.clock = -1;
        userInput.repeat = dir_None;
    }

    info->dir = (ExtGetTime() >= userInput.clock) ? newdir : dir_None;

    if (KB_KeyDown[sc_kpad_8] || KB_KeyDown[sc_UpArrow])
        info->dir = dir_Up;
    else if (KB_KeyDown[sc_kpad_2] || KB_KeyDown[sc_DownArrow])
        info->dir = dir_Down;
    else if (KB_KeyDown[sc_kpad_4] || KB_KeyDown[sc_LeftArrow])
        info->dir = dir_Left;
    else if (KB_KeyDown[sc_kpad_6] || KB_KeyDown[sc_RightArrow])
        info->dir = dir_Right;

    info->b_advance = KB_KeyPressed(sc_Enter) || KB_KeyPressed(sc_kpad_Enter) || (MOUSE_GetButtons() & M_LEFTBUTTON)
                    || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_A));
    info->b_return   = KB_KeyPressed(sc_Escape) || (MOUSE_GetButtons() & M_RIGHTBUTTON) || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_B));
    info->b_escape = KB_KeyPressed(sc_Escape) || (JOYSTICK_GetControllerButtons() & (1 << CONTROLLER_BUTTON_START));

#if defined(GEKKO)
    if (JOYSTICK_GetButtons()&(WII_A))
        info->b_advance = true;

    if (JOYSTICK_GetButtons()&(WII_B|WII_HOME))
        info->b_return = true;

    if (JOYSTICK_GetButtons() & WII_HOME)
        info->b_escape = true;
#endif

    if (userInput.buttonCleared[1])
    {
        if (!info->b_advance)
            userInput.buttonCleared[1] = false;
        else
            info->b_advance = false;
    }

    if (userInput.buttonCleared[2])
    {
        if (!info->b_return)
            userInput.buttonCleared[2] = false;
        else
            info->b_return = false;
    }

    if (userInput.buttonCleared[3])
    {
        if (!info->b_escape)
            userInput.buttonCleared[3] = false;
        else
            info->b_escape = false;
    }

    return info;
}

#undef SCALEAXIS
#undef SATU

void CONTROL_ClearUserInput(UserInput * info)
{
    if (info == nullptr)
        info = &userInput.local;

    // for keyboard keys we want the OS repeat rate, so just clear them
    KB_ClearKeyDown(sc_UpArrow);
    KB_ClearKeyDown(sc_kpad_8);
    KB_ClearKeyDown(sc_DownArrow);
    KB_ClearKeyDown(sc_kpad_2);
    KB_ClearKeyDown(sc_LeftArrow);
    KB_ClearKeyDown(sc_kpad_4);
    KB_ClearKeyDown(sc_RightArrow);
    KB_ClearKeyDown(sc_kpad_6);

    // the OS doesn't handle repeat for joystick inputs so we have to do it ourselves
    if (info->dir != dir_None)
    {
        auto const clk = ExtGetTime();

        if (userInput.repeat == info->dir)
            userInput.clock = clk + ((ticrate * USERINPUTFASTDELAY) / 1000);
        else
        {
            userInput.repeat = info->dir;
            userInput.clock = clk + ((ticrate * USERINPUTDELAY) / 1000);
        }

        userInput.buttonCleared[0] = true;
    }

    if (info->b_advance)
    {
        KB_ClearKeyDown(sc_kpad_Enter);
        KB_ClearKeyDown(sc_Enter);
        MOUSE_ClearButton(M_LEFTBUTTON);
        userInput.buttonCleared[1] = true;
    }

    if (info->b_return)
    {
        KB_ClearKeyDown(sc_Escape);
        MOUSE_ClearButton(M_RIGHTBUTTON);
        userInput.buttonCleared[2] = true;
    }

    if (info->b_escape)
    {
        KB_ClearKeyDown(sc_Escape);
        userInput.buttonCleared[3] = true;
    }
    inputchecked = 1;
}
