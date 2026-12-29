#pragma once
//
// NNBuild unified multiplayer command-line flags.
//
// Every game (Duke/SW/Blood/RR) accepts the SAME networking flags with the SAME
// behavior; this header is the single definition of what each one does. Each game's
// own arg parser (they use different frameworks) just detects a token and forwards
// it here via NNB_NetArg(); the action lives in one place.
//
//   --advertise/-ad <master>  host a listen server and register it with a masterserver
//   --lobbylist/-ll <master>  print the servers a masterserver is advertising
//   --joinlobby/-jl <master>  query a masterserver and join the first advertised server
//   --netfile/-nf <path>      (host) offer this file to joiners (mod grp / user map)
//   --nplayers/-np <N>        players to wait for before a dedicated server auto-starts (default 2)
//   --wait/-w                 dedicated server: DON'T auto-start; hold in the lobby for players
//   --startnow/-sn            force auto-start even on a windowed -server (dedicated already does)
//   --headless/-hl or --dedicated/-dd   run a windowless dedicated server (auto-starts by default)
//   --noweb/--no-web         (host) take no players from web browsers (NETCODE.md §7d)
//   --clientport <port>      (player) the UDP port this computer joins from (as /p<port>)
//   --async/-as              (host) async netplay, the default: the match never waits for a player (glue/nnbasync.h)
//   --lockstep/-lck          (host) lockstep netplay: every tick waits for every player's input (glue/nnblockstep.h)
//   --staterate <n>          (host) how many times a second the state of the match goes to every player
//                            (glue/nnbstream.h; default 10, 0: only to a player whose game differs, as in 1.0.39)
//   --statekb <n>            (host) at most n KB a second of it to each player (default 48): fewer states when they are large
//   --nolagcomp              (host) no lag compensation: a shot is tried against where the others are, not where
//                            the shooter saw them (glue/nnbrewind.h)
//   --zeroping/-zp <fields>  show this player's own doing at once, before the host has played it
//                            (glue/nnbzpfields.h): hitscan (the default; also on, true, yes), projectiles,
//                            environment, joined with "," or "+"; all; off (also false, no, none). Any
//                            letter case; --zeroping alone is hitscan. A host's projectiles and environment
//                            decide for everybody in its match.
//
// A game passes NULL for any hook/var it does not support; that flag is still
// accepted (and consumed) but does nothing, so command lines stay portable.
//
#include "compat.h"
#include "baselayer.h"   // initprintf
#include "nnbzpfields.h"

void mmulti_allowwebplayers(int allow);   // mmulti.h (not included: the games declare its globals their own way)
void mmulti_setclientport(int port);      // mmulti.h: --clientport
extern int g_nnbStateRate;                // mmulti.cpp: --staterate (0: not given; < 0: none)
extern int g_nnbStateKb;                  // mmulti.cpp: --statekb (0: not given)
extern int g_nnbNoLagComp;                // mmulti.cpp: --nolagcomp
extern int g_nnbZeroPing;                 // mmulti.cpp: --zeroping (1 unless turned off)

// Also included by Duke and PowerSlave in their game-specific help.
#define NNB_BOTARGS_HELP \
"  --bots <N>                    add N computer players locally or on the host\n" \
"  --match dm|tdm|coop           deathmatch, team deathmatch or cooperative\n" \
"  --timelimit <minutes>         host: end DM/TDM by time (e.g. 10 or 90s, 0 off)\n" \
"  --fraglimit <N>               host: end DM/TDM at N net frags (0 off)\n"

#define NNB_NETARGS_HELP \
"\nMultiplayer (NNBuild):\n" \
"  --advertise / -ad <master>    host a server and register it with a masterserver\n" \
"  --lobbylist / -ll <master>    list the servers a masterserver is advertising\n" \
"  --joinlobby / -jl <master>    join the first server a masterserver is advertising\n" \
"  --netfile / -nf <path>        (host) offer a mod/map file to joiners\n" \
"  --headless / -hl              run a windowless dedicated server (auto-starts by default)\n" \
"  --dedicated / -dd             run a windowless dedicated server (auto-starts by default)\n" \
"  --nplayers / -np <N>          players to wait for before a dedicated server auto-starts (default 2)\n" \
"  --startnow / -sn              auto-start with present players\n" \
"  --wait / -w                   dedicated: hold in the lobby instead of auto-starting\n" \
"  --noweb                       (host) take no players from web browsers\n" \
"  --clientport <port>           (player) the UDP port this computer joins from\n" \
"  --async / -as                 (host) async netplay, the default: the match never waits for a slow player\n" \
"  --lockstep / -lck             (host) lockstep netplay: every tick waits for every player's input\n" \
"  --staterate <n>               (host) send the state of the match n times a second (default 10; 0: only when a game differs)\n" \
"  --statekb <n>                 (host) at most n KB a second of it to each player (default 48)\n" \
"  --nolagcomp                   (host) no lag compensation (shots are tried against where the others are now)\n" \
"  --zeroping / -zp <fields>     show what you do at once, before the host has played it: hitscan (the default),\n" \
"                                projectiles, environment (doors, switches, items, enemies), all, or off\n" \
"\nDemos and the program (NNBuild):\n" \
"  --record [file]               record the matches played, one .dmo file per map\n" \
"  --playback / -pb <file|url>   watch a demo or a live stream (so does naming it alone)\n" \
"  --stream-demo <url|folder>    stream the matches live while they are played\n" \
"  --stream-delay <seconds>      ... that much later\n" \
"  --update                      replace the program with the newest release\n" \
"  --version                     say which release this is\n" \
"  (options also accept --flag=value; old -long-name spellings remain compatible)\n"

// Command-line options are parsed before the game detects shareware.
// Keep the address from argv until the correct edition can be selected.
struct nnb_lobby_args
{
    const char *list, *join;
    template <typename Join>
    void run(int (*query)(const char *), Join connect)
    {
        if (list) query(list);
        if (join) connect(join);
        list = join = nullptr;
    }
};

struct nnb_netarg_ctx
{
    int *networkMode;                 // set to serverMode for host flags, clientMode for -joinlobby
    int  serverMode, clientMode;
    int *noSetup;                     // set to 1 to skip first-run setup (NULL if n/a)
    int *noLogo;                      // set to 1 to skip the logo (NULL if n/a)
    int *startNow;                    // set to 1 for -startnow (NULL if the game has no auto-start)
    int *startNowPlayers;             // set for -nplayers (NULL if unsupported)
    int *wait;                        // set to 1 for -wait (NULL if the game has no auto-start)
    int  maxPlayers;                  // upper clamp for -nplayers (e.g. MAXPLAYERS)
    void (*setAdvertise)(const char *);
    int  (*queryLobby)(const char *);
    int  (*joinLobby)(const char *);
    void (*addNetFile)(const char *);
    int *async;                       // set to 1 for --async, 0 for --lockstep (NULL if the game has no choice)
};

// The word of an on/off option: 1 for true, yes, on; 0 for false, no, off (any
// letter case); -1 for anything else.
static inline int NNB_OnOff(const char *word)
{
    if (!word) return -1;
    if (!Bstrcasecmp(word, "true") || !Bstrcasecmp(word, "yes") || !Bstrcasecmp(word, "on")) return 1;
    if (!Bstrcasecmp(word, "false") || !Bstrcasecmp(word, "no") || !Bstrcasecmp(word, "off")) return 0;
    return -1;
}

// <arg> is an argv token that may carry its leading dashes and a "=value" suffix
// (canonical forms: --long-name, --long-name=value, -short-name; old -long-name
// spellings remain accepted). <next> is the
// following argv token (or NULL). Returns argv tokens consumed:
//   0 = <arg> is not an NNBuild net flag (the caller handles it),
//   1 = handled with no separate value (value-less flag, or an inline --flag=value),
//   2 = handled and the separate <next> token was its value.
static inline int NNB_NetArg(const nnb_netarg_ctx *cx, const char *arg, const char *next,
                             nnb_lobby_args *afterGroups = nullptr)
{
    while (*arg == '-') arg++;                         // accept -flag and --flag alike

    char flag[24];                                     // the name, split off any "=value"
    const char *inlineVal = strchr(arg, '=');
    if (inlineVal)
    {
        int n = (int)(inlineVal - arg);
        if (n > (int)sizeof(flag) - 1) n = sizeof(flag) - 1;
        Bmemcpy(flag, arg, n); flag[n] = 0;
        inlineVal++;                                   // point past '='
    }
    else Bstrncpyz(flag, arg, sizeof(flag));

    // A value comes from --flag=value (inline) or the next token; the consumed count
    // reflects which so the caller advances argv correctly.
    const char *const val = inlineVal ? inlineVal : next;
    int const valConsumed = inlineVal ? 1 : 2;

    if (!Bstrcasecmp(flag, "advertise") || !Bstrcasecmp(flag, "ad"))
    {
        if (!val) return 1;
        if (cx->networkMode) *cx->networkMode = cx->serverMode;
        if (cx->noSetup) *cx->noSetup = 1;
        if (cx->noLogo)  *cx->noLogo  = 1;
        if (cx->setAdvertise) cx->setAdvertise(val);
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "lobbylist") || !Bstrcasecmp(flag, "ll"))
    {
        if (!val) return 1;
        if (afterGroups) afterGroups->list = val;
        else if (cx->queryLobby) cx->queryLobby(val);
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "joinlobby") || !Bstrcasecmp(flag, "jl"))
    {
        if (!val) return 1;
        if (cx->noSetup) *cx->noSetup = 1;
        if (cx->noLogo)  *cx->noLogo  = 1;
        if (afterGroups) afterGroups->join = val;
        else if (cx->joinLobby) cx->joinLobby(val);
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "netfile") || !Bstrcasecmp(flag, "nf"))
    {
        if (!val) return 1;
        if (cx->addNetFile) cx->addNetFile(val);
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "nplayers") || !Bstrcasecmp(flag, "np"))
    {
        if (!val) return 1;
        if (cx->startNowPlayers)
        {
            int v = atoi(val);
            int const hi = cx->maxPlayers > 2 ? cx->maxPlayers : 2;
            *cx->startNowPlayers = v < 2 ? 2 : (v > hi ? hi : v);
        }
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "clientport"))
    {
        // The games on mmulti read it when they join (initmultiplayersparms);
        // Redneck Rampage when it makes its connection (Net_Connect).
        if (!val) return 1;
        mmulti_setclientport(atoi(val));
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "async") || !Bstrcasecmp(flag, "as"))
    {
        if (cx->async) *cx->async = 1;
        return 1;
    }
    if (!Bstrcasecmp(flag, "lockstep") || !Bstrcasecmp(flag, "lck"))
    {
        if (cx->async) *cx->async = 0;
        return 1;
    }
    if (!Bstrcasecmp(flag, "staterate"))
    {
        if (!val) return 1;
        int const v = atoi(val);
        g_nnbStateRate = v <= 0 ? -1 : v;
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "nolagcomp") || !Bstrcasecmp(flag, "no-lagcomp"))
    {
        g_nnbNoLagComp = 1;
        return 1;
    }
    if (!Bstrcasecmp(flag, "zeroping") || !Bstrcasecmp(flag, "zp"))
    {
        // --zeroping alone is "on" (hitscan), as it was when it had to be
        // asked for, so the next token is its value only when it names fields.
        int const v = NNB_ZpFieldsParse(val);
        if (inlineVal && v < 0)
            LOG_F(WARNING, "--zeroping=%s: not on, off, all, or hitscan, projectiles, environment joined with \",\"; it stays %s.",
                  inlineVal, NNB_ZpFieldsName(g_nnbZeroPing));
        else
        {
            g_nnbZeroPing = v < 0 ? NNB_ZPF_HITSCAN : v;
            LOG_F(INFO, "Zero ping: %s.", NNB_ZpFieldsName(g_nnbZeroPing));
        }
        return v >= 0 ? valConsumed : 1;
    }
    if (!Bstrcasecmp(flag, "statekb"))
    {
        if (!val) return 1;
        int const v = atoi(val);
        g_nnbStateKb = v < 0 ? 0 : v;
        return valConsumed;
    }
    if (!Bstrcasecmp(flag, "noweb") || !Bstrcasecmp(flag, "no-web"))
    {
        mmulti_allowwebplayers(0);   // the enet games ask the same (enet_webnet_attach)
        return 1;
    }
    if (!Bstrcasecmp(flag, "startnow") || !Bstrcasecmp(flag, "sn"))
    {
        if (cx->startNow) *cx->startNow = 1;
        return 1;
    }
    if (!Bstrcasecmp(flag, "wait") || !Bstrcasecmp(flag, "w"))   // hold a dedicated server in the lobby instead of auto-starting
    {
        if (cx->wait) *cx->wait = 1;
        return 1;
    }
    if (!Bstrcasecmp(flag, "headless") || !Bstrcasecmp(flag, "hl") ||
        !Bstrcasecmp(flag, "dedicated") || !Bstrcasecmp(flag, "dd") || !Bstrcasecmp(flag, "console"))
    {
        // the engine's early argv scan already set g_forceHeadless; here we just make
        // it a dedicated server and skip the interactive setup/logo.
        if (cx->networkMode) *cx->networkMode = cx->serverMode;
        if (cx->noSetup) *cx->noSetup = 1;
        if (cx->noLogo)  *cx->noLogo  = 1;
        return 1;
    }
    return 0;
}
