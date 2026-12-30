#include "duke3d.h"
#include "cmdline.h"
#include "netcontent.h"
#include "serverlevel.h"
#include "nnbround.h"

#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>

#ifdef _WIN32
# include <process.h>
#else
# include <fcntl.h>
# include <signal.h>
# include <sys/wait.h>
# include <unistd.h>
#endif

namespace {

constexpr size_t maxCycleEntries = 64;

struct ServerLevel
{
    std::string pack, level;
};

struct ServerLaunch
{
    ServerLevel target;
    std::vector<ServerLevel> cycle;
    std::vector<std::string> commands;
    int cycleIndex = -1, rotation = 0;
    int coop = 0, skill = 2, fragLimit = 0, dmflags = DEFAULT_DMFLAGS;
};

ServerLaunch launch;
std::string launchFile;
bool probingLaunch;

std::vector<ServerLevel> cycle;
int cycleIndex = -1;
int startCycleIndex = -1;
bool cycleLoaded, rotateRequested;
ServerLevel nextLevel;
int nextCycleIndex = -1;
bool nextFromEndOfLevel;

std::string pendingStateFile;

#ifdef _WIN32
intptr_t contentProbe = -1;
#else
pid_t contentProbe = -1;
#endif
uint32_t contentProbeStarted;

bool validLevelName(std::string const &name)
{
    return !name.empty() && name.size() < BMAX_PATH &&
           name.find_first_of("\r\n") == std::string::npos &&
           name.find('\0') == std::string::npos;
}

bool validCycleEntry(ServerLevel const &entry)
{
    return validLevelName(entry.level) &&
           (entry.pack.empty() || (validLevelName(entry.pack) &&
              (!Bstrcasecmp(entry.pack.c_str(), "base") || Net_ValidPackName(entry.pack.c_str()))));
}

bool hostCanSwitch(void)
{
    return myconnectindex == connecthead && numplayers > 1 && g_networkBroadcastMode == NETMODE_MASTERSLAVE;
}

// Numbers shown by "mapcycle list" are one-based.
int cycleNumber(const char *text)
{
    unsigned n = 0;
    for (; *text; ++text)
    {
        if (*text < '0' || *text > '9') return -1;
        n = n * 10 + (*text - '0');
        if (n > maxCycleEntries) return -1;
    }
    return static_cast<int>(n) - 1;
}

bool parseEpisodeLevel(std::string const &name, int &volume, int &level)
{
    unsigned v, l;
    char extra;
    std::string code(name);
    for (char &c : code)
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
    if (code.size() > 4 && code.compare(code.size() - 4, 4, ".MAP") == 0)
        code.resize(code.size() - 4);

    if (code.size() > 8 || sscanf(code.c_str(), "E%uL%u%c", &v, &l, &extra) != 2 ||
        v < 1 || v > MAXVOLUMES || l < 1 || l > MAXLEVELS)
        return false;

    volume = static_cast<int>(v) - 1;
    level = static_cast<int>(l) - 1;
    return true;
}

// A CON can name levels that aren't in the installed game data. Use the
// same lookup when listing levels and when switching to one.
bool hasGameLevel(int volume, int level)
{
    auto const &map = g_mapInfo[volume * MAXLEVELS + level];
    if (volume >= g_numVolumes || !map.filename || !map.name)
        return false;
    auto const file = kopen4loadfrommod(map.filename, 0);
    if (file == buildvfs_kfd_invalid)
        return false;
    kclose(file);
    return true;
}

bool selectLevel(std::string const &name, int &volume, int &level, std::string &userMap)
{
    if (parseEpisodeLevel(name, volume, level))
    {
        if (hasGameLevel(volume, level))
            return true;
        LOG_F(ERROR, "%s is unavailable in the selected game data", name.c_str());
        return false;
    }

    std::string path = name;
    auto const extension = path.find_last_of('.');
    auto const separator = path.find_last_of("/\\");
    if (extension == std::string::npos || (separator != std::string::npos && extension < separator))
        path += ".map";
    // A level of the game named with --game.levels: every player has that
    // game's data, so it is named, not sent (G_CrossplayLevel).
    if (G_CrossplayLevel(path.c_str()))
    {
        char name[BMAX_PATH];
        Bsnprintf(name, sizeof(name), "/%s", path.c_str());
        Bcorrectfilename(name, 0);
        userMap = name;
        volume = 0;
        level = 7;
        return true;
    }
    if (Net_StageUserMap(path.c_str(), userMap))   // (shareware too: premap.cpp, userMapAllowed)
    {
        volume = 0;
        level = 7;
        return true;
    }

    LOG_F(ERROR, "Could not open user map '%s'", path.c_str());
    return false;
}

void readCycle(void)
{
    if (cycleLoaded)
        return;
    cycleLoaded = true;

    std::string path;
    if (!Net_ResolveContentPath("maplist.txt", path))
        return;
    std::ifstream file(path);
    std::string line;
    int lineNumber = 0;
    while (cycle.size() < maxCycleEntries && std::getline(file, line))
    {
        ++lineNumber;
        if (lineNumber == 1 && line.compare(0, 3, "\xef\xbb\xbf") == 0)
            line.erase(0, 3);  // UTF-8 BOM from Windows text editors
        std::istringstream input(line);
        input >> std::ws;
        int const first = input.peek();
        if (first == EOF || first == '#' || first == ';')
            continue;
        ServerLevel entry;
        std::string firstWord;
        // Preserve path separators inside quoted Windows paths.
        bool parsed = static_cast<bool>(input >> std::quoted(firstWord, '"', '\0'));
        input >> std::ws;
        if (input.eof() || input.peek() == '#')
            entry.level = std::move(firstWord);
        else
        {
            if (Bstrcasecmp(firstWord.c_str(), "current"))
                entry.pack = std::move(firstWord);
            parsed = parsed && static_cast<bool>(input >> std::quoted(entry.level, '"', '\0'));
            input >> std::ws;
        }
        if (!parsed || (!input.eof() && input.peek() != '#') || !validCycleEntry(entry))
        {
            LOG_F(WARNING, "Ignoring invalid maplist.txt entry on line %d", lineNumber);
            continue;
        }
        cycle.emplace_back(std::move(entry));
    }
    LOG_F(INFO, "Loaded %u map cycle entries from maplist.txt", static_cast<unsigned>(cycle.size()));
}

bool readLaunchFile(ServerLaunch &state)
{
    std::ifstream file(launchFile, std::ios::binary);
    std::string magic;
    size_t count, commandCount;
    if (!(file >> magic) || magic != "NNB-SERVER-2" ||
        !(file >> std::quoted(state.target.pack) >> std::quoted(state.target.level) >>
          state.cycleIndex >> state.rotation >> state.coop >> state.skill >>
          state.fragLimit >> state.dmflags >> count >> commandCount) ||
        count > maxCycleEntries || !validLevelName(state.target.level) ||
        (!state.target.pack.empty() && !Net_ValidPackName(state.target.pack.c_str())) ||
        state.rotation < 0 || state.rotation > 2 || state.coop < 0 || state.coop >= MAXGAMETYPES ||
        state.skill < 0 || state.skill > 4 || state.cycleIndex < -1 || state.cycleIndex >= static_cast<int>(count))
        return false;

    for (size_t i = 0; i < count; ++i)
    {
        ServerLevel entry;
        if (!(file >> std::quoted(entry.pack) >> std::quoted(entry.level)) || !validCycleEntry(entry))
            return false;
        state.cycle.emplace_back(std::move(entry));
    }
    for (size_t i = 0; i < commandCount; ++i)
    {
        std::string command;
        if (!(file >> std::quoted(command)))
            return false;
        state.commands.emplace_back(std::move(command));
    }
    return true;
}

bool writeLaunchFile(std::string const &path, ServerLevel const &target, int index)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    auto const commands = G_PendingStartupCommands();
    file << "NNB-SERVER-2\n" << std::quoted(target.pack) << ' ' << std::quoted(target.level) << '\n'
         << index << ' ' << g_mapRotationMode << ' ' << ud.m_coop << ' ' << ud.m_player_skill << ' '
         << ud.fraglimit << ' ' << ud.m_dmflags << ' ' << cycle.size() << ' ' << commands.size() << '\n';
    for (auto const &entry : cycle)
        file << std::quoted(entry.pack) << ' ' << std::quoted(entry.level) << '\n';
    for (auto const &command : commands)
        file << std::quoted(command) << '\n';
    file.close();
    return static_cast<bool>(file);
}

bool startProbe(ServerLevel const &target, int index)
{
    auto const exe = Net_ProcessExecutable();
    if (!exe)
        return false;

    std::string base;
    if (!Net_ResolveContentPath(G_GrpFile(), base))
        return false;

    buildvfs_mkdir("netcache", S_IRWXU);
    char fileName[64];
    Bsnprintf(fileName, sizeof(fileName), "netcache/server-%d-%u.state", mmulti_getport(), timerGetTicks());
    if (!writeLaunchFile(fileName, target, index) || !Net_ResolveContentPath(fileName, pendingStateFile))
    {
        remove(fileName);
        return false;
    }

    // Use the same base archive, content descriptor and search paths. A failed
    // CON compile or invalid map exits only this headless validation process.
    const std::string searchDir = std::string("-j") + Net_LaunchDirectory();
    const char *args[] = { exe, "-usecwd", "-dedicated", "-nosetup", "-noinstancechecking",
                           "-noautoload", "-gamegrp", base.c_str(), searchDir.c_str(),
                           "--content-probe", pendingStateFile.c_str(), nullptr };
#ifdef _WIN32
    contentProbe = Net_StartContentProcess(args);
#else
    contentProbe = fork();
    if (contentProbe == 0)
    {
        execl(exe, args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7],
              args[8], args[9], args[10], static_cast<char const *>(nullptr));
        _exit(EXIT_FAILURE);
    }
#endif
    if (contentProbe == -1)
    {
        remove(pendingStateFile.c_str());
        pendingStateFile.clear();
        return false;
    }
    contentProbeStarted = timerGetTicks();
    return true;
}

int pollProbe(void)
{
    bool const expired = timerGetTicks() - contentProbeStarted > 60000;
#ifdef _WIN32
    HANDLE const process = reinterpret_cast<HANDLE>(contentProbe);
    DWORD status;
    if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT)
    {
        if (expired)
            TerminateProcess(process, EXIT_FAILURE);
        return 0;
    }
    bool const ok = GetExitCodeProcess(process, &status) && status == EXIT_SUCCESS;
    CloseHandle(process);
#else
    int status;
    auto const result = waitpid(contentProbe, &status, WNOHANG);
    if (result == 0)
    {
        if (expired)
            kill(contentProbe, SIGKILL);
        return 0;
    }
    if (result == -1 && errno == EINTR)
        return 0;
    bool const ok = result == contentProbe && WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS;
#endif
    contentProbe = -1;
    return ok ? 1 : -1;
}

void levelChangeFailed(void)
{
    if (nextFromEndOfLevel)
    {
        LOG_F(WARNING, "Map cycle could not advance; restarting the current level");
        G_NewGame(NEWGAME_RESETALL);
    }
    nextFromEndOfLevel = false;
    nextCycleIndex = -1;
}

} // namespace

int Net_LevelsCommand(const osdfuncparm_t *parm)
{
    if (parm->numparms)
        return OSDCMD_SHOWHELP;

    OSD_Printf("Installed levels (use map E1L2 to select a level):\n");
    for (int v = 0; v < g_numVolumes && v < MAXVOLUMES; ++v)
        for (int l = 0; l < MAXLEVELS; ++l)
            if (hasGameLevel(v, l))
                OSD_Printf("  E%dL%d  %s\n", v + 1, l + 1, g_mapInfo[v * MAXLEVELS + l].name);
    return OSDCMD_OK;
}

bool Net_QueueServerLevel(const char *pack, const char *level)
{
    if (!hostCanSwitch())
    {
        OSD_Printf("Only the master/slave host can change the server level.\n");
        return false;
    }
    if (Net_ServerLevelChangePending())
    {
        OSD_Printf("A server level change is already pending.\n");
        return false;
    }

    ServerLevel entry = {pack && Bstrcasecmp(pack, "current") ? pack : "", level};
    if (!validCycleEntry(entry))
    {
        OSD_Printf("Specify a GRP, ZIP, PK3, PK4 or SSI pack, base, or current, and a level or map path.\n");
        return false;
    }
    nextLevel = std::move(entry);
    return true;
}

bool Net_ServerLevelChangePending(void)
{
    return !nextLevel.level.empty() || contentProbe != -1;
}

void Net_RunServerLevelChange(void)
{
    if (Net_MapChangeWaitingForJoin())
        return;

    if (contentProbe != -1)
    {
        auto const result = pollProbe();
        if (!result)
            return;

        std::string const state = std::move(pendingStateFile);
        if (result > 0)
            Net_RestartForContent(state.c_str());

        LOG_F(ERROR, "Could not activate the requested pack and level");
        remove(state.c_str());
        levelChangeFailed();
        return;
    }

    if (nextLevel.level.empty())
        return;

    auto const target = std::move(nextLevel);
    nextLevel = {};
    std::string pack;
    if (!target.pack.empty() && Bstrcasecmp(target.pack.c_str(), "base") &&
        !Net_ResolvePack(target.pack.c_str(), pack))
    {
        LOG_F(ERROR, "Could not open server pack '%s'", target.pack.c_str());
        levelChangeFailed();
        return;
    }

    bool const currentPack = target.pack.empty() ||
        (pack.empty() && g_netModFileCount == 0) ||
        (g_netModFileCount == 1 && !Bstrcmp(g_netModFiles[0], pack.c_str()));

    if (!currentPack)
    {
        readCycle();
        int const index = nextCycleIndex >= 0 ? nextCycleIndex : cycleIndex;
        if (!startProbe({pack, target.level}, index))
        {
            LOG_F(ERROR, "Could not start pack validation");
            levelChangeFailed();
        }
        return;
    }

    int volume, level;
    std::string userMap;
    if (!selectLevel(target.level, volume, level, userMap) || !Net_SendMap(userMap.c_str(), -1))
    {
        levelChangeFailed();
        return;
    }

    cycleIndex = nextCycleIndex;
    nextCycleIndex = -1;
    nextFromEndOfLevel = false;
    ud.m_volume_number = volume;
    ud.m_level_number = level;
    Bstrncpyz(boardfilename, userMap.c_str(), sizeof(boardfilename));
    Net_SendUserMapName();
    LOG_F(INFO, "Changing server level to %s", target.level.c_str());
    G_NewGame(NEWGAME_RESETALL);
}

void Net_RequestMapRotation(void)
{
    rotateRequested = true;
}

static void checkRoundLimits()
{
    nnbround::Limits const limits{ nnbround::options.seconds, ud.fraglimit };
    if ((!limits.enabled() && !nnbround::result.count) || !hostCanSwitch() ||
        !(ud.gm & MODE_GAME) || (ud.gm & (MODE_EOL | MODE_RESTART)) || ud.recstat == 2 ||
        GTFLAGS(GAMETYPE_COOP | GAMETYPE_LIMITEDLIVES))
        return;

    nnbround::Standings board(GTFLAGS(GAMETYPE_TDM));
    int i;
    TRAVERSE_CONNECT(i)
    {
        auto const &player = g_player[i];
        if ((g_netServerDedicated && i == connecthead) || !player.connected || !player.ps) continue;
        if (!board.teams)
            board.player(player.user_name, player.ps->frag - player.ps->fraggedself);
        else if ((unsigned)player.ps->team < MAXPLAYERS)
        {
            auto const &team = teams[player.ps->team];
            board.team(player.ps->team, team.frags - team.suicides, true, team.name);
        }
    }
    // A joining player can spend minutes downloading a pack. Finish the
    // round on time and defer only the map switch until admission completes.
    if (!nnbround::update(timerGetTicks(), limits, board, !Net_MapChangeWaitingForJoin())) return;

    // Use the normal host change, including custom content staging and the
    // NEW_GAME broadcast. Without a cycle, advance within the current episode.
    readCycle();
    if (g_mapRotationMode && !cycle.empty())
    {
        Net_RequestMapRotation();
        return;
    }
    nextFromEndOfLevel = true;
    if (!boardfilename[0])
    {
        int const volume = ud.volume_number;
        for (int step = 1; step <= MAXLEVELS; ++step)
        {
            int const level = (ud.level_number + step) % MAXLEVELS;
            auto const &map = g_mapInfo[volume * MAXLEVELS + level];
            if (!map.name || !map.filename) continue;
            auto const file = kopen4loadfrommod(map.filename, 0);
            if (file == buildvfs_kfd_invalid) continue;
            kclose(file);
            char code[24];
            Bsnprintf(code, sizeof(code), "E%dL%d", volume + 1, level + 1);
            if (Net_QueueServerLevel(nullptr, code)) return;
        }
    }
    // A single user map with no rotation is played again.
    nextFromEndOfLevel = false;
    G_NewGame(NEWGAME_RESETALL);
}

void Net_CheckMapRotation(void)
{
    if (!rotateRequested && !Net_ServerLevelChangePending())
        checkRoundLimits();
    if (!rotateRequested || Net_ServerLevelChangePending() || Net_MapChangeWaitingForJoin())
        return;

    rotateRequested = false;
    nextFromEndOfLevel = true;
    if (Net_RotateNextMap() < 0)
        levelChangeFailed();
}

// The rotation entry of the level being played, for a server that did not
// get to it through the rotation (it started on a level of the list): the
// next map is then the one after it, not the first entry again. A map file
// is matched by its file name (the game plays it from its netcache folder).
static int currentCycleEntry(void)
{
    char const *const board = boardfilename;
    char const *const slash = Bstrrchr(board, '/');
    char const *const boardName = slash ? slash + 1 : board;
    for (size_t i = 0; i < cycle.size(); i++)
    {
        ServerLevel const &entry = cycle[i];
        if (!entry.pack.empty() && (g_netModFileCount || Bstrcasecmp(entry.pack.c_str(), "base")))
            continue;
        int volume, level;
        if (parseEpisodeLevel(entry.level, volume, level))
        {
            if (!board[0] && volume == ud.volume_number && level == ud.level_number)
                return static_cast<int>(i);
            continue;
        }
        size_t const cut = entry.level.find_last_of("/\\");
        std::string name = cut == std::string::npos ? entry.level : entry.level.substr(cut + 1);
        if (name.find('.') == std::string::npos)
            name += ".map";
        if (board[0] && !Bstrcasecmp(name.c_str(), boardName))
            return static_cast<int>(i);
    }
    return -1;
}

static int queueCycleEntry(int index)
{
    auto const &target = cycle[index];
    if (!Net_QueueServerLevel(target.pack.c_str(), target.level.c_str()))
        return -1;
    nextCycleIndex = index;
    return index;
}

int32_t Net_RotateNextMap(void)
{
    readCycle();
    if (cycle.empty())
        return -1;
    if (cycleIndex < 0)
        cycleIndex = currentCycleEntry();
    int const index = g_mapRotationMode == 2
        ? wrand() % cycle.size()
        : (cycleIndex + 1) % cycle.size();

    return queueCycleEntry(index);
}

void Net_ListMapRotation(void)
{
    readCycle();
    int const current = cycleIndex < 0 && (ud.gm & MODE_GAME) ? currentCycleEntry() : cycleIndex;
    OSD_Printf("Map cycle (%u, %s)\n", static_cast<unsigned>(cycle.size()),
               g_mapRotationMode == 2 ? "random" : g_mapRotationMode == 1 ? "sequential" : "off");
    for (size_t i = 0; i < cycle.size(); ++i)
    {
        auto const &entry = cycle[i];
        OSD_Printf("  %u. %s | %s%s\n", static_cast<unsigned>(i + 1),
                   entry.pack.empty() ? "current" : entry.pack.c_str(),
                   entry.level.c_str(), static_cast<int>(i) == current ? " (current)" : "");
    }
}

int Net_MapCycleCommand(const osdfuncparm_t *parm)
{
    if (parm->numparms == 0 ||
        (parm->numparms == 1 && !Bstrcasecmp(parm->parms[0], "list")))
    {
        Net_ListMapRotation();
        return OSDCMD_OK;
    }
    if (!hostCanSwitch())
    {
        OSD_Printf("Only the server host can edit the map cycle.\n");
        return OSDCMD_OK;
    }
    if (Net_ServerLevelChangePending())
    {
        OSD_Printf("Wait for the pending level change before editing the map cycle.\n");
        return OSDCMD_OK;
    }
    if (parm->numparms == 2 && !Bstrcasecmp(parm->parms[0], "start"))
    {
        readCycle();
        int const index = cycleNumber(parm->parms[1]);
        if (index < 0 || index >= static_cast<int>(cycle.size()))
            OSD_Printf("No such map cycle entry. Use mapcycle list to see the entry numbers.\n");
        else if (queueCycleEntry(index) >= 0 && !g_mapRotationMode)
        {
            g_mapRotationMode = 1;
            Net_BroadcastRotationMode();
        }
        return OSDCMD_OK;
    }
    if (parm->numparms == 1 && !Bstrcasecmp(parm->parms[0], "clear"))
    {
        cycleLoaded = true;
        cycle.clear();
        cycleIndex = -1;
        return OSDCMD_OK;
    }
    if (parm->numparms == 1 && !Bstrcasecmp(parm->parms[0], "reload"))
    {
        cycleLoaded = false;
        cycle.clear();
        cycleIndex = -1;
        Net_ListMapRotation();
        return OSDCMD_OK;
    }
    if ((parm->numparms == 2 || parm->numparms == 3) && !Bstrcasecmp(parm->parms[0], "add"))
    {
        readCycle();
        char const *pack = parm->numparms == 3 ? parm->parms[1] : "current";
        ServerLevel entry = {Bstrcasecmp(pack, "current") ? pack : "", parm->parms[parm->numparms - 1]};
        if (!validCycleEntry(entry))
            return OSDCMD_SHOWHELP;
        if (cycle.size() == maxCycleEntries)
            OSD_Printf("The map cycle already has %u entries.\n", static_cast<unsigned>(maxCycleEntries));
        else
        {
            cycle.emplace_back(std::move(entry));
            OSD_Printf("Added map cycle entry %u.\n", static_cast<unsigned>(cycle.size()));
        }
        return OSDCMD_OK;
    }
    return OSDCMD_SHOWHELP;
}

bool Net_SetMapCycleStart(const char *number)
{
    startCycleIndex = cycleNumber(number);
    return startCycleIndex >= 0;
}

void Net_SetServerLaunchFile(const char *path, bool probe)
{
    launchFile = path;
    probingLaunch = probe;
}

bool Net_IsContentLaunch(void) { return !launchFile.empty(); }
bool Net_IsContentProbe(void) { return probingLaunch; }

// The spectator launched from the terminal needs the same pack, even if a
// rotation has replaced the original command line or reloaded the list.
static bool packOverridden;
const char *Net_ServerPackOverride(void)
{
    return packOverridden ? launch.target.pack.c_str() : nullptr;
}

// Select the pack before loading scripts, ART or sending startup files.
// Explicit "base" clears any command-line packs. "current" keeps them.
static void selectLaunchPack(std::string const &pack)
{
    packOverridden = true;
    G_ReplaceCommandGroups(pack.empty() ? std::vector<std::string>{} : std::vector<std::string>{pack});
    clearScriptNamePtr();
    g_scriptNamePtr = nullptr;
    clearDefNamePtr();
    g_defNamePtr = nullptr;
    g_noAutoLoad = 1;
}

bool Net_RestoreServerLaunch(void)
{
    if (!Net_IsContentLaunch())
    {
        if (startCycleIndex < 0)
            return true;
        if (CommandMap)
        {
            LOG_F(ERROR, "Choose either --mapcycle-start or -map for the starting level.");
            return false;
        }
        readCycle();
        if (startCycleIndex >= static_cast<int>(cycle.size()))
        {
            LOG_F(ERROR, "No entry %d in maplist.txt (%d entries loaded)", startCycleIndex + 1, (int)cycle.size());
            return false;
        }
        auto const &entry = cycle[startCycleIndex];
        if (!entry.pack.empty())
        {
            std::string pack;
            if (Bstrcasecmp(entry.pack.c_str(), "base") && !Net_ResolvePack(entry.pack.c_str(), pack))
            {
                LOG_F(ERROR, "Could not open server pack '%s'", entry.pack.c_str());
                return false;
            }
            launch.target.pack = pack;
            selectLaunchPack(launch.target.pack);
        }
        cycleIndex = startCycleIndex;
        g_mapRotationMode = 1;
        return true;
    }

    if (!readLaunchFile(launch))
    {
        LOG_F(ERROR, "Could not read server content state from '%s'", launchFile.c_str());
        return false;
    }
    selectLaunchPack(launch.target.pack);
    CommandMap = nullptr;
    if (!probingLaunch)
    {
        g_netLateJoin = g_netStartNow = 1;
        cycle = std::move(launch.cycle);
        cycleIndex = launch.cycleIndex;
        cycleLoaded = true;
        G_RestoreStartupCommands(std::move(launch.commands));
        Net_RestoreServerSettings();
    }
    return true;
}

bool Net_ApplyServerLaunchLevel(void)
{
    if (Net_IsContentLaunch())
    {
        int volume, level;
        std::string map;
        int const expectedPacks = !launch.target.pack.empty();
        if (g_netModFileCount != expectedPacks || !selectLevel(launch.target.level, volume, level, map))
            return false;
        ud.m_volume_number = ud.volume_number = volume;
        ud.m_level_number = ud.level_number = level;
        Bstrncpyz(boardfilename, map.c_str(), sizeof(boardfilename));
        ud.warp_on = 1;
        if (!probingLaunch)
            remove(launchFile.c_str());
        return true;
    }

    if (startCycleIndex >= 0 && !hostCanSwitch())
    {
        LOG_F(ERROR, "--mapcycle-start requires a multiplayer host");
        return false;
    }
    auto const target = startCycleIndex >= 0 ? cycle[startCycleIndex].level.c_str() : CommandMap;
    if ((numplayers > 1 || (g_netStartNow && networkmode >= 0)) && myconnectindex == connecthead && target)
    {
        int volume, level;
        std::string map;
        if (!selectLevel(target, volume, level, map))
            return false;
        if (startCycleIndex >= 0)
            LOG_F(INFO, "Starting on map cycle entry %d: %s", startCycleIndex + 1, target);
        Bstrncpyz(boardfilename, map.c_str(), sizeof(boardfilename));
        ud.m_volume_number = ud.volume_number = volume;
        ud.m_level_number = ud.level_number = level;
        ud.warp_on = 1;
    }
    if (myconnectindex == connecthead)
    {
        // A dedicated host has no title menu. Start at E1L1 unless an
        // episode, level, map, cycle entry or saved game chose the start.
        if (g_netServerConsole && networkmode >= 0 && !ud.warp_on && !target && !boardfilename[0])
        {
            ud.m_volume_number = ud.volume_number = 0;
            ud.m_level_number = ud.level_number = 0;
            ud.warp_on = 1;
        }
        else if (g_netStartNow)
            ud.warp_on = 1;
    }
    return true;
}

bool Net_CheckLaunchMap(void)
{
    char const *path = boardfilename[0]
        ? boardfilename
        : g_mapInfo[ud.volume_number * MAXLEVELS + ud.level_number].filename;
    vec3_t position;
    int16_t angle, sector;
    // Use the same search mode as G_EnterLevel. Only built-in shareware
    // levels are restricted to the base GRP. A staged user map is loose.
    char const flags = 8 | (boardfilename[0] ? 0 : VOLUMEONE);
    if (path && engineLoadBoard(path, flags, &position, &angle, &sector) >= 0)
        return true;
    LOG_F(ERROR, "Could not validate server map '%s'", path ? path : "");
    return false;
}

void Net_RestoreServerSettings(void)
{
    if (startCycleIndex >= 0)
        g_mapRotationMode = 1;
    if (!Net_IsContentLaunch() || probingLaunch)
        return;

    g_mapRotationMode = launch.rotation;
    ud.m_coop = launch.coop;
    ud.m_player_skill = ud.player_skill = launch.skill;
    ud.fraglimit = launch.fragLimit;
    ud.m_dmflags = launch.dmflags;
}
