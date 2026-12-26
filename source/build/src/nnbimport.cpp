#include "compat.h"
#include "nnbimport.h"
#include "nnbskin.h"
#include "baselayer.h"
#include "log.h"
#include "timer.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fstream>
#include <sstream>
#ifdef __EMSCRIPTEN__
# include <emscripten.h>
#elif defined(SDL_TARGET) && SDL_TARGET >= 2
# include "sdl_inc.h"
# if defined _WIN32
#  include "windows_inc.h"
#  include <commdlg.h>
# endif
#endif

namespace {

using Entry = nnb_profile_entry_t;
nnb_apply_profile_t handler;
bool ready, polling;
char result[2][48];
uint32_t shown[2];

std::string trim(std::string const &str)
{
    size_t const beg = str.find_first_not_of(" \t\r");
    return beg == std::string::npos ? "" : str.substr(beg, str.find_last_not_of(" \t\r") - beg + 1);
}

std::string lower(std::string text)
{
    for (char &c : text)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}

// The original games quote key pairs. Console-generated settings quote the
// gamefunc name as well. There is intentionally no escape or macro language.
bool tokens(std::string text, std::vector<std::string> &out)
{
    while (!(text = trim(text)).empty())
    {
        if (out.size() == 4) return false;
        if (text.front() == '"')
        {
            auto end = text.find('"', 1);
            if (end == std::string::npos || end > 256) return false;
            out.emplace_back(text.substr(1, end - 1));
            text.erase(0, end + 1);
        }
        else
        {
            auto end = text.find_first_of(" \t\r");
            auto token = text.substr(0, end);
            if (token.size() > 256 || token.find('"') != std::string::npos) return false;
            out.push_back(token);
            text.erase(0, end);
        }
    }
    return true;
}

bool decimal(std::string const &s, int &num)
{
    if (s.empty() || s.size() > 3 || s.find_first_not_of("0123456789") != std::string::npos) return false;
    num = atoi(s.c_str());
    return true;
}

void profileLine(std::string const &section, std::string const &line, nnb_profile_t &out)
{
    auto const eq = line.find('=');
    bool const ini = !section.empty() && eq != std::string::npos;
    std::vector<std::string> args;
    if (!tokens(ini ? line.substr(eq+1) : line, args) || args.empty()) return;
    auto key = lower(ini ? trim(line.substr(0, eq)) : args.front());
    if (!ini) args.erase(args.begin());
    if (key.empty() || key.size() > 64 || args.empty()) return;
    if (ini && section == "keydefinitions" && args.size() <= 2)
    {
        out.push_back({Entry::Keys, key, args[0], args.size() == 2 ? args[1] : ""});
        return;
    }
    if (!ini && key == "bind" && (args.size() == 2 || (args.size() == 3 && lower(args[1]) == "norepeat")))
    {
        // Only a sequence of literal game functions is a binding. Reject the
        // entire line if it contains an alias, console command or argument.
        std::istringstream actions(lower(args.back()));
        std::string token;
        nnb_profile_t bindings;
        while (std::getline(actions, token, ';'))
        {
            token = trim(token);
            if (token.compare(0, 9, "gamefunc_") || token.size() <= 9 || token.size() > 64 ||
                token.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789") != std::string::npos ||
                bindings.size() >= 4) return;
            bindings.push_back({Entry::Bind, token.substr(9), args[0], {}});
        }
        out.insert(out.end(), bindings.begin(), bindings.end());
        return;
    }
    if (args.size() != 1) return;
    auto const &value = args[0];
    if (ini && section == "alternate keys")
    {
        out.push_back({Entry::AlternateKey, key, value, {}});
        return;
    }
    if (!ini && key == "unbound")
    {
        out.push_back({Entry::Unbound, value, {}, {}});
        return;
    }
    if (ini && section != "comm setup" && section != "controls" && section != "player" &&
        section != "options" && section != "game options" && section != "misc") return;

    if (key == "playername" || key == "name")
    {
        std::string name = trim(value);
        if (name.empty() || name.size() > 31 || name.find_first_of(";\"\\%") != std::string::npos) return;
        for (unsigned char c : name) if (c < 32 || c > 126) return;
        out.push_back({Entry::Name, "name", name, {}});
        return;
    }

    struct Control { char const *prefix; Entry::Type type; int side; };
    static Control const controls[] = {
        { "mousebuttonclicked", Entry::MouseButton, 1 }, { "mousebutton", Entry::MouseButton, 0 },
        { "mouseanalogscale", Entry::MouseScale, 0 },
        { "joystickbuttonclicked", Entry::JoyButton, 1 }, { "joystickbutton", Entry::JoyButton, 0 },
        { "joystickanalogaxes", Entry::JoyAxis, 0 }, { "joystickdigitalaxes", Entry::JoyDigital, -1 },
        { "joystickanalogscale", Entry::JoyScale, 0 }, { "joystickanaloginvert", Entry::JoyInvert, 0 },
        { "joystickanalogdead", Entry::JoyDead, 0 }, { "joystickanalogsaturate", Entry::JoySaturate, 0 },
    };
    if (key.compare(0, 10, "controller") == 0) key.replace(0, 10, "joystick");
    for (auto const &control : controls)
    {
        size_t const len = Bstrlen(control.prefix);
        if (key.compare(0, len, control.prefix)) continue;
        auto index = key.substr(len);
        int i, side = control.side;
        if (side < 0)
        {
            auto sep = index.find('_');
            if (sep == std::string::npos || !decimal(index.substr(sep + 1), side) || side > 1) return;
            index.resize(sep);
        }
        if (decimal(index, i)) out.push_back({control.type, {}, value, {}, i, side});
        return;
    }

    if (key == "autorun") key = "cl_autorun";
    if (key == "autoaim") key = "cl_autoaim";
    if (key == "mouseaimingflipped" || key == "mouseinvert") key = "in_mouseflip";
    if (key == "in_mouseflip" || key == "cl_autoaim" || key == "cl_autorun" || key == "crosshair" ||
        key == "cl_swapjoysticks" || key == "cl_mousesmooth" || key == "cl_joysmoothing" ||
        key == "in_mousexsens" || key == "in_mouseysens" || key == "sensitivity" || key == "mousesensitivity")
    {
        if (value.empty() || value.size() > 12 || value.find_first_not_of("0123456789.") != std::string::npos) return;
        char *end;
        double number = std::strtod(value.c_str(), &end);
        if (*end || !std::isfinite(number)) return;
        if (key == "mousesensitivity")
        {
            key = "sensitivity";
            if (number > 100) number /= 8192.; // classic fixed-point multiplier
        }
        bool const sens = key == "sensitivity" || key == "in_mousexsens" || key == "in_mouseysens";
        if (sens ? number > 100 : (number > (key == "cl_autoaim" ? 2 : 1) || number != (int)number)) return;
        out.push_back({Entry::Preference, key, sens ? std::to_string(number) : std::to_string(int(number)), {}});
    }
}

char const *importProfile(char const *path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    auto const bytes = input.tellg();
    if (bytes <= 0 || bytes > 256*1024) return "Choose a nonempty CFG up to 256 KB.";
    std::string data((size_t)bytes, 0);
    input.seekg(0);
    if (!input.read(&data[0], bytes) || data.find('\0') != std::string::npos)
        return "Choose a text CFG.";
    if (data.compare(0, 3, "\xef\xbb\xbf") == 0) data.erase(0, 3);
    std::istringstream lines(data);
    nnb_profile_t settings;
    std::string line, section;
    while (std::getline(lines, line))
    {
        if (line.size() > 1024) continue;
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#' || line.compare(0, 2, "//") == 0) continue;
        if (line[0] == '[' && line.back() == ']')
            section = lower(trim(line.substr(1, line.size() - 2)));
        else
            profileLine(section, line, settings);
        if (settings.size() > 2048) return "Too many entries in CFG.";
    }
    int const count = handler ? handler(settings) : 0;
    if (!count) return "No supported player settings in CFG.";
    LOG_F(INFO, "Imported %d player settings.", count);
    return nullptr;
}

void report(bool skin, char const *message, bool error)
{
    Bstrncpyz(result[skin], message, sizeof(result[skin]));
    shown[skin] = timerGetTicks();
    if (error) LOG_F(WARNING, "File import: %s", message);
    else LOG_F(INFO, "File import: %s", message);
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module['nnbImportResult']?.(UTF8ToString($0), !!$1); }, message, (int)error);
#endif
}

void process(char const *path, char const *filename)
{
    auto const dot = Bstrrchr(filename, '.');
    bool const config = dot && (!Bstrcasecmp(dot, ".cfg") || !Bstrcasecmp(dot, ".ini"));
    if (!config && (!dot || (Bstrcasecmp(dot, ".zip") && Bstrcasecmp(dot, ".art") && Bstrcasecmp(dot, ".bmp"))))
        return report(true, "Choose a skin ZIP, ART, BMP or CFG.", true);
    struct Bstat info;
    if (Bstat(path, &info) || (info.st_mode & S_IFMT) != BS_IFREG)
        return report(!config, "Choose a regular file.", true);
    auto const error = config ? importProfile(path) : NNB_ImportSkin(path, filename);
    if (error) return report(!config, error, true);
#ifdef __EMSCRIPTEN__
    if (g_saveSettings) g_saveSettings();
#endif
    if (config) return report(false, "Loaded settings", false);
    std::string const message = std::string("Selected ") + NNB_SkinAt(NNB_SkinIndex()).name;
    report(true, message.c_str(), false);
}
} // namespace


#ifdef __EMSCRIPTEN__
// File dialogs resolve outside a game frame, possibly during a suspended
// Asyncify/JSPI call. The JS bridge only marks a staged file as ready.
static bool staged;
extern "C" EMSCRIPTEN_KEEPALIVE void nnb_web_stage_import() { staged = true; }
#elif defined(SDL_TARGET) && SDL_TARGET >= 2
namespace {
struct Picker
{
    SDL_Thread *thread = nullptr;
    SDL_atomic_t done{};
    bool skin = false;
    char path[4096] = {};
};
Picker picker;

// A modal file picker must not stall network ticks. This worker never touches
// the game, bindings or filesystem cache. The main thread picks up the path.
int SDLCALL chooseFile(void *arg)
{
    auto &file = *static_cast<Picker *>(arg);
    int status = 0;
#if defined(_WIN32)
    auto lib = LoadLibraryW(L"comdlg32.dll");
    auto open = lib ? (decltype(&GetOpenFileNameW))GetProcAddress(lib, "GetOpenFileNameW") : nullptr;
    wchar_t path[4096] = {};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = path;
    dialog.nMaxFile = sizeof(path) / sizeof(*path);
    dialog.lpstrTitle = file.skin ? L"Import player skin" : L"Load player settings";
    dialog.lpstrFilter = file.skin ? L"Player skins\0*.zip;*.bmp;*.art\0" : L"Settings\0*.cfg;*.ini\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (!open) status = -1;
    else if (open(&dialog) && !WideCharToMultiByte(CP_UTF8, 0, path, -1, file.path, sizeof(file.path), nullptr, nullptr))
        status = -1;
    if (lib) FreeLibrary(lib);
#elif defined(__APPLE__) || defined(__linux__) || defined(__FreeBSD__)
# ifdef __APPLE__
    char const *cmd = file.skin ?
        "osascript -e 'POSIX path of (choose file with prompt \"Import player skin (ZIP, ART, BMP)\")'" :
        "osascript -e 'POSIX path of (choose file with prompt \"Load player settings (CFG, INI)\")'";
# else
    // Static commands only. Filenames are data on stdout, never shell input.
    char const *cmd = file.skin ?
        "if command -v zenity >/dev/null; then zenity --file-selection --title='Import player skin' "
        "--file-filter='Player skins | *.zip *.ZIP *.bmp *.BMP *.art *.ART' --file-filter='All files | *'; "
        "elif command -v kdialog >/dev/null; then kdialog --getopenfilename . '*.zip *.art *.bmp'; else exit 127; fi" :
        "if command -v zenity >/dev/null; then zenity --file-selection --title='Load player settings' "
        "--file-filter='Settings | *.cfg *.CFG *.ini *.INI' --file-filter='All files | *'; "
        "elif command -v kdialog >/dev/null; then kdialog --getopenfilename . '*.cfg *.ini'; else exit 127; fi";
# endif
    FILE *pipe = popen(cmd, "r");
    if (pipe)
    {
        if (fgets(file.path, sizeof(file.path), pipe))
        {
            auto const n = strcspn(file.path, "\r\n");
            if (n + 1 == sizeof(file.path) || fgetc(pipe) != EOF) status = -1;
            file.path[n] = 0;
        }
        int const rc = pclose(pipe);
        if (rc != 0 && rc != 256) status = -1;
        if (rc != 0) file.path[0] = 0;
    }
    else status = -1;
#else
    status = -1;
#endif
    SDL_AtomicSet(&file.done, 1);
    return status;
}
} // namespace
#endif

void NNB_SetProfileHandler(nnb_apply_profile_t apply) { handler = apply; }
void NNB_ImportsReady() { ready = true; }

char const *NNB_DropHint(bool skin)
{
    return skin ? "Drop skin ZIP, ART or BMP here" : "Drop CFG or INI for settings";
}

char const *NNB_ImportLabel(bool skin)
{
    if (result[skin][0] && timerGetTicks() - shown[skin] < 3600)
        return Bstrlen(result[skin]) > 21 ? "See console" : result[skin];
    return skin ? "Import skin" : "Load config";
}

void NNB_PickImport(bool skin)
{
    if (!ready) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module['nnbPickImport']?.(!!$0); }, (int)skin);
#elif defined(SDL_TARGET) && SDL_TARGET >= 2
    if (picker.thread) return;
    picker.skin = skin;
    picker.path[0] = 0;
    SDL_AtomicSet(&picker.done, 0);
    picker.thread = SDL_CreateThread(chooseFile, "Select player file", &picker);
    if (!picker.thread) report(skin, "Drag a file instead", true);
#else
    report(skin, "Drag a file instead", true);
#endif
}

void NNB_DropFile(char const *path)
{
    if (ready && path && *path) process(path, path);
}

void NNB_PollImports()
{
    if (!ready || polling) return;
    polling = true;
#ifdef __EMSCRIPTEN__
    if (staged)
    {
        staged = false;
        std::string name;
        std::ifstream input("/nnb-import-name");
        if (std::getline(input, name) && !name.empty() && name.size() <= 255)
            process("/nnb-import", name.c_str());
        else
            report(true, "Invalid filename.", true);
    }
#elif defined(SDL_TARGET) && SDL_TARGET >= 2
    if (picker.thread && SDL_AtomicGet(&picker.done))
    {
        int status = 0;
        SDL_WaitThread(picker.thread, &status);
        picker.thread = nullptr;
        if (status != 0) report(picker.skin, "Drag a file instead", true);
        else if (picker.path[0]) NNB_DropFile(picker.path);
    }
#endif
    polling = false;
}

bool NNB_StartInSettings()
{
#ifdef __EMSCRIPTEN__
    static bool consumed;
    if (!consumed && EM_ASM_INT({ return Module['nnbStartSettings'] ? 1 : 0; }))
    {
        consumed = true;
        return true;
    }
#endif
    return false;
}
