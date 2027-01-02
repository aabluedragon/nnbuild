#ifndef masterserver_h_
#define masterserver_h_

#include "compat.h"
#include "../../glue/nnbdefaults.h"   // NNB_DEFAULT_MASTERSERVER, the public lobby

#ifdef __cplusplus
extern "C" {
#endif

#define MASTERSERVER_DEFAULT_PORT 23519

// ---------------------------------------------------------------------------
// Standalone public masterserver: a lobby directory + dual-stack (IPv4/IPv6)
// STUN / NAT hole-punch rendezvous. Game servers advertise themselves to it,
// clients query it for the list and use it to reach servers behind NAT.
// Started with `-masterserver [port]`; blocks until killed.
// ---------------------------------------------------------------------------
void Masterserver_Run(int32_t port);

// ----- Which game this is -----------------------------------------------------
// One lobby serves every game the program can run. Each match is reported with
// a short name for its game ("duke", "sw", "blood", ...), and a game is only
// given the matches of its own game. Call this once the game is known. Until
// then reports carry no game, and lists are not narrowed down.
void        Masterserver_SetGame(const char *game);
const char *Masterserver_GetGame(void);

// ----- Game-server side: advertise this server to a masterserver -------------
// addr is "host[:port]" - IPv4, [IPv6], or a hostname; missing port defaults to
// MASTERSERVER_DEFAULT_PORT. Configure once, then pulse periodically from the
// host loop; the masterserver keys the entry off the packet's source address.
void Masterserver_SetAdvertise(const char *addr);
int32_t Masterserver_IsAdvertising(void);

// What the lobby says about this match. NukemNet's lobby tries whether the game
// port can be reached from the internet; other lobbies say nothing.
enum msliststate_t
{
    MSLIST_UNKNOWN = 0,
    MSLIST_CHECKING,
    MSLIST_LISTED,        // it answers: the match is among NukemNet's game rooms too
    MSLIST_UNREACHABLE,
    MSLIST_REFUSED,
};
int32_t Masterserver_ListState(void);

void Masterserver_AdvertisePulse(const char *name, int32_t gameport, int32_t players, int32_t maxplayers, const char *map);
void Masterserver_AdvertiseStop(void);   // send a one-shot "going away"

// ----- What a match says about itself -----------------------------------------
// Besides its name, map and player counts, a match is listed with "info": short
// facts as key and value, which the lobby keeps as they are and hands to
// whoever asks for the list. A game sets what it knows, at any time; the next
// report carries it. An empty value removes a key. Keys in use:
//
//   port      the program hosting it ("nnbuild"; another port names itself)
//   portver   that program's version
//   edition   the game data in use ("Duke Nukem 3D Shareware 1.3D", ...)
//   maptype   "level" for one of the game's own levels, "user" for a map file
//   mods      the mods in use, separated by ';' (no key: none)
//   mode      the kind of match ("Dukematch", "Cooperative", "Team Dukematch", ...)
//   monsters  "1" with monsters, "0" without
//   skill     the monsters' difficulty as the game numbers it (1 is the easiest)
//   skillname the same in the game's words ("Come Get Some")
//   password  "1" when players need a password (no key: they do not)
//   web       "1" when players in a web browser can join, "0" when they cannot
//   bits      "32" or "64": a running match can only be joined by a program of
//             the same kind
//
// A lobby or a program that does not know a key passes it on or leaves it.
// Keys are at most 15 characters, values 159; all of it together about 480.
void Masterserver_SetInfo(const char *key, const char *value);

// ----- Client side: query a masterserver for the lobby list ------------------
struct msserver_t
{
    char addr[128];     // IPv4 "a.b.c.d:port" - the mandatory address (may be "")
    char addr6[128];    // IPv6 "[ipv6]:port" - optional, "" if the server has none
    char name[32];
    char map[48];
    int32_t players, maxplayers;
    char game[24];      // the game it runs ("" when the host or the lobby is too old to say)
    char info[480];     // what the match says about itself: "key=value" lines (Masterserver_SetInfo)
};

// One value out of a listed match's info, "" when the match does not say.
// Returns out.
const char *Masterserver_Info(const struct msserver_t *server, const char *key, char *out, int32_t outsize);

// A listed match in words, for a list on a screen or in a console. Each line
// is "" when the match says nothing of the kind:
//   0  the game and the program:  "Duke Nukem 3D Shareware 1.3D - nnbuild 1.0.3"
//   1  the match:                 "Dukematch - monsters: Come Get Some"
//   2  the map:                   "E1L2 Red Light District"  or  "MYMAP.MAP (user map)"
//   3  the mods:                  "Mods: a.grp; b.zip"
// Returns out.
const char *Masterserver_DescribeMatch(const struct msserver_t *server, int32_t line, char *out, int32_t outsize);

// Blocking query with a timeout (ms). Fills up to maxout entries; returns the
// count, or -1 on error. Only matches of this program's game are returned (see
// Masterserver_SetGame); QueryListAll returns the matches of every game.
int32_t Masterserver_QueryList(const char *masterAddr, struct msserver_t *out, int32_t maxout, int32_t timeoutMs);
int32_t Masterserver_QueryListAll(const char *masterAddr, struct msserver_t *out, int32_t maxout, int32_t timeoutMs);

// The same query without blocking the caller: looking up the lobby's name and
// waiting for its answer happen on a worker thread, so a menu keeps drawing.
// Begin starts a query and drops any earlier one that is still running.
// Poll returns 0 while the answer is pending. Once it returns 1, *count is the
// number of servers copied to out, or -1 when the lobby could not be reached.
void    Masterserver_QueryListBegin(const char *masterAddr);
int32_t Masterserver_QueryListPoll(struct msserver_t *out, int32_t maxout, int32_t *count);

// The ping of each listed match: the best time, in ms, its host took to answer
// "are you there?" on its game port (UDP; in the web build, over the page's
// WebTransport or WebRTC connection to that port). The questions are sent when
// QueryListPoll first hands a list over, or by PingBegin. Ping returns -1 while
// the answer is awaited and -2 when there was none.
void    Masterserver_PingBegin(const struct msserver_t *list, int32_t count);
int32_t Masterserver_Ping(const struct msserver_t *server);

// ----- Client side: reach a listed server ------------------------------------
// A listed server may have an IPv4 address, an IPv6 address, or both. Before the
// game commits to one, it asks the server over each of them "are you there?"
// (mmulti answers without using a player slot) and asks the lobby to open a path
// through the server's router. Nothing here blocks: call JoinPoll once a frame.
//
// IPv6 is preferred when preferIPv6 is set: an answer over IPv6 wins at once, and
// after an answer over IPv4 the IPv6 attempt gets MSJOIN_V6_GRACE_MS more to
// answer. Without the preference, the first answer wins.
#define MSJOIN_V6_GRACE_MS 2500
#define MSJOIN_TIMEOUT_MS  25000

enum
{
    MSJOIN_IDLE = 0,
    MSJOIN_TRYING,      // no decision yet
    MSJOIN_CONNECTED,   // msjoin_t::chosen holds the address to join
    MSJOIN_FAILED,      // no answer in MSJOIN_TIMEOUT_MS
    MSJOIN_FULL,        // the server answered, and has no free player slot
};

struct msjoin_t
{
    int32_t state;              // MSJOIN_*
    int32_t have4, have6;       // an address of this kind is being tried
    int32_t ok4, ok6;           // the server answered over it
    int32_t ms4, ms6;           // how long that answer took, in ms
    int32_t elapsedMs;          // since JoinBegin
    int32_t graceLeftMs;        // > 0 while IPv4 answered and IPv6 may still win
    int32_t lobbyRequests;      // times the lobby was asked to open a path
    char    addr4[128], addr6[128];
    char    chosen[128];
};

// localPort is the port the game will use for the match, so that a path opened
// during this attempt stays open for it. server->addr / addr6 must be numeric
// ("a.b.c.d:port", "[v6]:port"). Returns 0 when neither address can be tried.
int32_t Masterserver_JoinBegin(const struct msserver_t *server, const char *masterAddr,
                               int32_t localPort, int32_t preferIPv6);
int32_t Masterserver_JoinPoll(struct msjoin_t *status);   // returns status->state
void    Masterserver_JoinCancel(void);

// ----- NAT hole-punch assist (STUN, IPv4 + IPv6) -----------------------------
// Client: build a punch request to send from the GAME socket (so the master
// learns our real game endpoint). The master is contacted over the same family
// as targetAddr, so v4 targets punch over v4 and v6 targets over v6. Fills
// outMasterEp with the masterserver endpoint string to send to ("a.b.c.d:port"
// or "[ipv6]:port") and buf with the packet. Returns the packet length, or 0.
int32_t Masterserver_MakePunchReq(const char *masterAddr, const char *targetAddr,
                                  char *outMasterEp, int32_t outcap, void *buf, int32_t cap);

// Host: register a callback that opens a NAT hole toward an address string
// ("a.b.c.d:port" or "[ipv6]:port"), then pump the advertise sockets each frame
// so incoming punch requests fire it.
void Masterserver_SetPunchFn(void (*fn)(const char *addr));
void Masterserver_HostPump(void);

#ifdef __cplusplus
}
#endif

#endif
