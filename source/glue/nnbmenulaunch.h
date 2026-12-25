#pragma once

// Relaunch a game that initializes its multiplayer transport during startup.
// Preserve paths relative to its original working directory across the exec.
#include "netshared.h"
#include <vector>
#include <string>
#if defined(_WIN32)
# include <process.h>
# include <windows.h>
#elif defined(__APPLE__)
# include <mach-o/dyld.h>
# include <unistd.h>
#else
# include <unistd.h>
#endif

#ifndef __EMSCRIPTEN__
static char const * const *s_menuLaunchArgs;
static int s_menuLaunchArgc;
static char s_menuLaunchDir[BMAX_PATH];

static void NNB_CaptureNetworkLaunch(int argc, char const * const *argv)
{
    if (s_menuLaunchArgs)
        return;
    s_menuLaunchArgs = argv;
    s_menuLaunchArgc = argc;
    buildvfs_getcwd(s_menuLaunchDir, sizeof(s_menuLaunchDir));
}

static bool NNB_LaunchNetworkGame(const char *game, const char *server, int port, int slots, const char *master, const char *playerName, void (*saveSettings)(),
                                  char const *returnReason = nullptr)
{
    if (!s_menuLaunchArgs || !s_menuLaunchDir[0])
        return false;

    char exe[BMAX_PATH] = {};
#ifdef _WIN32
    DWORD const length = GetModuleFileNameA(nullptr, exe, sizeof(exe));
    if (!length || length >= sizeof(exe))
        return false;
#elif defined __APPLE__
    uint32_t size = sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) != 0)
        return false;
#elif defined __linux__
    ssize_t const length = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (length <= 0 || (size_t)length == sizeof(exe) - 1)
        return false;
#else
    char *dir = Bgetappdir();
    if (!dir)
        return false;
    Bsnprintf(exe, sizeof(exe), "%s/%s", dir, NNB_XferBaseName(s_menuLaunchArgs[0]));
    Xfree(dir);
#endif

    // Replay the data and mod options from the launch directory. Network
    // arguments from a previous connection must not override this choice.
    std::vector<char const *> args{ exe, "--game", game };
    for (int i = 1; i < s_menuLaunchArgc; ++i)
    {
        const char *arg = s_menuLaunchArgs[i];
        if (arg[0] != '-'
#ifdef _WIN32
            && arg[0] != '/'
#endif
        )
        {
            // A data path or argument value can itself be "net" or "menu".
            args.push_back(arg);
            continue;
        }
        const char *option = arg + 1 + (arg[0] == '-' && arg[1] == '-');
        size_t const length = strcspn(option, "=");
        auto is = [option, length](const char *name) {
            return Bstrlen(name) == length && !Bstrncasecmp(option, name, length);
        };
        if (is("net"))
            break;
        // Do not play the same startup commands, user map or auto-host
        // settings again on the way back from a closed network game.
        if (returnReason && (is("cmd") || is("cmd-file") || is("autonet") || is("map")))
        {
            if (!option[length] && i + 1 < s_menuLaunchArgc)
                ++i;
            continue;
        }
        const bool advertise = is("advertise") || is("ad");
        if (is("game") || is("name") || is("pname") || is("masteraddr") || is("punchto") ||
            is("joinlobby") || is("jl") || advertise)
        {
            const bool keep = advertise && !server && !returnReason;
            if (keep)
                args.push_back(arg);
            if (!option[length] && i + 1 < s_menuLaunchArgc)
            {
                ++i;
                if (keep)
                    args.push_back(s_menuLaunchArgs[i]);
            }
            continue;
        }
        if (!is("menu") && !is("setup") && !is("startnow") && !is("sn")
            && !is("latejoin") && !is("lj") && !is("wait") && !is("w"))
            args.push_back(arg);
    }

    args.insert(args.end(), { "-nosetup", "-nologo", "-masteraddr", master });
    if (playerName && *playerName)
        args.insert(args.end(), { "-name", playerName });
    char portArg[16], slotArg[16];
    if (!returnReason)
    {
        if (server)
            args.insert(args.end(), { "-punchto", server });
        else
            args.insert(args.end(), { "--startnow", "--latejoin" });

        Bsnprintf(portArg, sizeof(portArg), "/p%d", server ? NNB_JOIN_PORT : port);
        Bsnprintf(slotArg, sizeof(slotArg), "/n0:%d", slots);
        args.insert(args.end(), { "-net", portArg, server ? "/n0" : slotArg });
        if (server)
            args.push_back(server);
    }
    args.push_back(nullptr);

    char currentDir[BMAX_PATH];
    if (!buildvfs_getcwd(currentDir, sizeof(currentDir)))
        return false;
    saveSettings();
    if (buildvfs_chdir(s_menuLaunchDir))
        return false;

    if (returnReason)
        LOG_F(INFO, "%s Returning to the menu.", returnReason);
    else
        LOG_F(INFO, server ? "Joining %s from the multiplayer menu" : "Hosting a match on port %s",
              server ? server : portArg + 2);
#ifdef _WIN32
    // The Windows CRT passes a single command line to the replacement
    // process. Quote its arguments so data paths with spaces survive.
    std::vector<std::string> quoted;
    quoted.reserve(args.size() - 1);
    for (size_t i = 0; args[i]; ++i)
    {
        std::string text = "\"";
        size_t slashes = 0;
        for (const char *p = args[i]; *p; ++p)
        {
            if (*p == '\\')
            {
                ++slashes;
                continue;
            }
            text.append(*p == '"' ? 2 * slashes + 1 : slashes, '\\');
            text += *p;
            slashes = 0;
        }
        text.append(2 * slashes, '\\');
        text += '"';
        quoted.push_back(std::move(text));
    }
    for (size_t i = 0; i < quoted.size(); ++i)
        args[i] = quoted[i].c_str();
    _execv(exe, args.data());
#else
    execv(exe, const_cast<char *const *>(args.data()));
#endif
    buildvfs_chdir(currentDir);
    LOG_F(ERROR, "Could not restart %s for multiplayer", game);
    return false;
}
#endif
