// Host-owned player slots. A bot has an ordinary input in the match and in
// recordings. It has no transport peer and never runs on a joining machine.
#include "compat.h"
#include "../../glue/nnbbots.h"
#include "../../glue/nnbround.h"
#include <vector>

namespace nnbots
{
int count;
bool local;
Mode mode;

// Ownership lasts for one network session, including level changes. An
// in-game disconnect can be followed by a connection to a different host.
void leave()
{
    nnbround::reset();
    count = 0;
    local = false;
    mode = Deathmatch;
}

const char *name(int slot)
{
    static const char *const names[] = {
        "Rook", "Vera", "Blitz", "Scout", "Kite", "Dash", "Nix", "Otto",
        "Luna", "Finn", "Jinx", "Hawk", "Sol", "Mako", "Pip", "Rex"
    };
    return names[(slot - 1) & 15];
}

int team(int slot, int hostTeam, bool dedicated)
{
    // Alternate opponents and allies, beginning with an opponent on a
    // listen server. Keep the two sides even without counting an observer.
    if (dedicated) return (slot - 1) & 1;
    return (slot & 1) ? (hostTeam == 0 ? 1 : 0) : hostTeam;
}

void limit(int slots)
{
    int available = slots > 1 ? slots - 1 : 0;
    if (count > available)
    {
        printf("Bots: requested %d, current match limit %d.\n", count, available);
        count = available;
    }
}

static bool number(const char *arg, int &value)
{
    if (!arg || !*arg) return false;
    value = 0;
    for (; *arg; ++arg)
    {
        if (*arg < '0' || *arg > '9') return false;
        value = value * 10 + (*arg - '0');
        if (value > NNB_MAX_SLOTS) return false;
    }
    return true;
}

static bool option(const char *arg, const char *key)
{
    return *arg == '-' && !Bstrcasecmp(arg + (arg[1] == '-' ? 2 : 1), key);
}

static const char *inlineValue(const char *arg, const char *key)
{
    if (arg[0] != '-') return nullptr;
    arg += (arg[1] == '-' ? 2 : 1);
    auto const length = Bstrlen(key);
    return !Bstrncasecmp(arg, key, length) && arg[length] == '=' ? arg+length+1 : nullptr;
}

bool prepare(Game game, int &argc, char const *const *&argv)
{
    // All runtimes, including the individual web builds, enter here before
    // their own parser. Preserve each game's switches and the final -net block.
    static std::vector<char const *> args;
    static char slots[24], autoNet[80];
    args.clear();
    leave();
    nnbround::options = {};
    bool explicitMode = false, dedicated = false;
    bool requestHost = false, otherAction = false, startPolicy = false;
    int net = -1;
    bool server = false, client = false, nativeMode = false, monsters = false, respawn = false;
    bool modified = false;
    bool const duke = game == Duke || game == Redneck;
    const char *swSettings = nullptr;
    for (int i = 0; i < argc; ++i)
    {
        const char *arg = argv[i];
        if (i == 0) { args.push_back(arg); continue; }
        bool limit = false;
        for (auto key : { "timelimit", "time-limit", "fraglimit", "frag-limit" })
        {
            char const *value = inlineValue(arg, key);
            if (!value && !option(arg, key)) continue;
            if (!value) value = ++i < argc ? argv[i] : nullptr;
            bool const time = *key == 't';
            if (!nnbround::setLimit(time, value))
            {
                if (time) fprintf(stderr, "Expected --timelimit 0..1440 minutes (10 or 10m) or 0s..86400s.\n");
                else fprintf(stderr, "Expected --fraglimit 0..%d.\n", nnbround::maxFrags);
                return false;
            }
            limit = modified = true;
            break;
        }
        if (limit) continue;
        bool const shortCount = duke && (*arg == '-' || *arg == '/') && (arg[1] == 'q' || arg[1] == 'Q') &&
            (!arg[2] || (arg[2] >= '0' && arg[2] <= '9'));
        bool const legacy = duke && (shortCount || option(arg, "players") || inlineValue(arg, "players"));
        if (option(arg, "bots") || inlineValue(arg, "bots") || legacy)
        {
            const char *value = shortCount && arg[2] ? arg + 2 : inlineValue(arg, legacy ? "players" : "bots");
            if (!value) value = ++i < argc ? argv[i] : nullptr;
            if (!number(value, count) || (legacy && count == 0) || (!legacy && count >= NNB_MAX_SLOTS))
            {
                fprintf(stderr, "Expected --bots 0..%d (the number of computer players).\n", NNB_MAX_SLOTS-1);
                return false;
            }
            if (legacy) --count;  // -q/--players counted the person as well
            modified = true;
            continue;
        }
        if (duke && (option(arg, "a") || option(arg, "ai") || !Bstrcasecmp(arg, "/a")))
        {
            modified = true; // accept saved command lines with the retired switch
            continue;
        }
        if (option(arg, "match") || inlineValue(arg, "match"))
        {
            const char *value = inlineValue(arg, "match");
            if (!value) value = ++i < argc ? argv[i] : "";
            if (!Bstrcasecmp(value, "coop")) mode = Cooperative;
            else if (!Bstrcasecmp(value, "tdm")) mode = TeamDeathmatch;
            else if (!Bstrcasecmp(value, "dm")) mode = Deathmatch;
            else { fprintf(stderr, "Expected --match dm, tdm or coop.\n"); return false; }
            explicitMode = modified = true;
            continue;
        }
        if (option(arg, "net")) net = (int)args.size();
        if (option(arg, "server")) server = true;
        if (option(arg, "headless") || option(arg, "hl") || option(arg, "dedicated") ||
            option(arg, "dd") || option(arg, "console")) dedicated = true;
        if (option(arg, "dedicated") || option(arg, "dd")) requestHost = true;
        if (option(arg, "lobbylist") || option(arg, "ll") || option(arg, "masterserver") ||
            option(arg, "content-probe") || option(arg, "mcp-stdio") || option(arg, "editor") ||
            option(arg, "editor-mcp") || option(arg, "host")) otherAction = true;
        if (option(arg, "startnow") || option(arg, "sn") || option(arg, "nowait") ||
            option(arg, "latejoin") || option(arg, "lj") || option(arg, "wait") || option(arg, "w"))
            startPolicy = true;
        if (option(arg, "client") || option(arg, "connect") || option(arg, "joinlobby") ||
            option(arg, "jl") || option(arg, "spectator") || option(arg, "playback") || option(arg, "pb"))
            client = true;
        if (option(arg, "monsters") || inlineValue(arg, "monsters") || option(arg, "m") ||
            option(arg, "enemies") || option(arg, "mp_dudes") || option(arg, "skill") ||
            inlineValue(arg, "skill") || (!Bstrncasecmp(arg, "-s", 2) && arg[2] >= '0' && arg[2] <= '9'))
            monsters = true;
        if (option(arg, "respawn") || inlineValue(arg, "respawn") || option(arg, "tx") ||
            (!Bstrncasecmp(arg, "-t", 2) && arg[2] >= '1' && arg[2] <= '3')) respawn = true;
        if (option(arg, "autonet") && game == Wang && i+1 < argc)
        {
            nativeMode = true;
            swSettings = argv[i+1];
        }
        bool const shortMode = duke && (*arg == '-' || *arg == '/') && (arg[1] == 'c' || arg[1] == 'C') &&
            arg[2] >= '1' && arg[2] <= '9';
        const char *v = shortMode ? arg+2 : inlineValue(arg, "coop");
        if (!explicitMode && (v || (game == Caleb && option(arg, "mp_mode")) || (duke && option(arg, "coop"))))
        {
            nativeMode = true;
            if (!v) v = i+1 < argc ? argv[i+1] : "";
            if (game == Caleb) mode = *v == '0' ? Cooperative : *v == '2' ? TeamDeathmatch : Deathmatch;
            else mode = *v == '2' ? Cooperative : *v == (game == Duke ? '3' : '4') ? TeamDeathmatch : Deathmatch;
        }
        args.push_back(arg);
    }

    // Without a network spec most games otherwise reach the single-player
    // title screen with no window and no stdin pump. Redneck already hosts
    // on --dedicated. Keep --headless tools and offline bot matches offline.
    bool const defaultHost = requestHost && !otherAction && !client && !server && net < 0 &&
                             !count && game != Redneck;
    if (!modified && !defaultHost) return true;
    if (count && client)
    {
        fprintf(stderr, "--bots belongs on the host or in a local match.\n");
        return false;
    }
    // The coordinator has a separate place in these three runtimes.
    int const capacity = duke ? 16 : 8;
    int const maximum = capacity - 1 + (dedicated && game != Duke && game != Wang);
    if (count > maximum)
    {
        fprintf(stderr, "This match supports at most %d bots.\n", maximum);
        return false;
    }
    local = count > 0 && net < 0 && !server;
    // The local game uses the same server simulation, without a listening
    // socket. Other hosts retain their normal lobby, wait and slot settings.
    std::vector<char const *> extra;
    if (local) extra = { "-nosetup", "-nologo", "--startnow" };
    if (defaultHost && !startPolicy)
        extra.push_back(game == Exhumed ? "--latejoin" : "--startnow");
    if (explicitMode || (count && !nativeMode))
    {
        if (duke)
            extra.push_back(mode == Cooperative ? "-c2" : mode == TeamDeathmatch ? (game == Duke ? "-c3" : "-c4") : "-c1");
        if (game == Wang)
        {
            int p[10] = {0, 0, mode == Cooperative ? 2 : 0, 1, 0, 0, 0, 0, 0, 1};
            if (swSettings)
                sscanf(swSettings, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                       &p[0], &p[1], &p[2], &p[3], &p[4], &p[5], &p[6], &p[7], &p[8], &p[9]);
            p[0] = mode == Cooperative ? 2 : 0;
            p[4] = mode == TeamDeathmatch;
            Bsnprintf(autoNet, sizeof(autoNet), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                      p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9]);
            extra.push_back("-autonet");
            extra.push_back(autoNet);
        }
        if (game == Caleb)
        {
            extra.push_back("-mp_mode");
            extra.push_back(mode == Cooperative ? "0" : mode == TeamDeathmatch ? "2" : "1");
            if (mode == TeamDeathmatch) extra.push_back("-mp_noflag");
        }
    }
    if (count && !monsters && mode != Cooperative && duke) extra.push_back("-m");
    if (count && !monsters && mode == Cooperative && game == Redneck) extra.push_back("-s2");
    if (count && !respawn && mode != Cooperative)
    {
        if (duke) extra.push_back("-t23");
        if (game == Exhumed && local)
        {
            extra.push_back("--respawn");
            extra.push_back("23");
        }
    }
    if (count && !monsters && game == Caleb)
    {
        extra.push_back("-mp_dudes");
        extra.push_back(mode == Cooperative ? "1" : "0");
    }
    if (local || defaultHost)
    {
        // Four playable slots plus the coordinator fits even shareware SW.
        int const places = defaultHost ? 5 : count+1;
        if (game == Caleb || game == Redneck)
        {
            extra.push_back("-server");
            if (game == Caleb)
            {
                Bsnprintf(slots, sizeof(slots), "%d", places);
                extra.push_back(slots);
                if (local) extra.push_back("-quick");
            }
        }
        else
        {
            Bsnprintf(slots, sizeof(slots), "/n0:%d", places);
            extra.push_back("-net");
            extra.push_back(slots);
        }
    }
    args.insert(net < 0 ? args.end() : args.begin()+net, extra.begin(), extra.end());
    argc = (int)args.size();
    args.push_back(nullptr);
    argv = args.data();
    return true;
}
}
