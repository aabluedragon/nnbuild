// "Build Engine & Tools" Copyright (c) 1993-1997 Ken Silverman
// Ken Silverman's official web site: "http://www.advsys.net/ken"
// See the included license file "BUILDLIC.TXT" for license info.
//
// This file has been modified from Ken Silverman's original release
// by Jonathon Fowler (jf@jonof.id.au)
// by the EDuke32 team (development@voidpoint.com)

#ifndef mmulti_h_
#define mmulti_h_

#include <stdint.h>
#include "../../glue/nnbslots.h"

#define MAXMULTIPLAYERS 16
#define MMULTI_MTU 1200

enum { MMULTI_MODE_MS = 0, MMULTI_MODE_P2P };

extern int myconnectindex, numplayers, networkmode;
// Set by the host in the slot assignment, before per-game player limits
// are checked. Slot zero is then the coordinator and has no player.
extern int mmulti_dedicated;

// Demos (glue/nnbdemo.h): what goes on, and what is wished for.
enum { NNB_DEMOMODE_NONE, NNB_DEMOMODE_RECORD, NNB_DEMOMODE_PLAY };
extern int  g_nnbDemoMode;
extern char g_nnbDemoRecord[1024];   // record the match: to this file, or "auto" for the next free name; "": do not
extern char g_nnbDemoPlay[1024];     // a demo to be played as soon as nothing else runs
extern volatile int g_nnbDemoStopSignal;   // SIGINT or SIGTERM came while a demo was recorded: end at the next tick, the demo closed

// Whether the game logic has to keep to what every computer does alike: in a
// network game, and in a demo, which another computer runs again later.
static inline int NNB_SharedRules(void) { return networkmode >= 0 || numplayers > 1 || g_nnbDemoMode != NNB_DEMOMODE_NONE; }

// Whether a demo is watched, or about to be: it begins as soon as it can, so no
// pictures and sounds are loaded ahead of their use.
static inline int NNB_DemoWatched(void) { return g_nnbDemoMode == NNB_DEMOMODE_PLAY || g_nnbDemoPlay[0]; }
// Redneck uses this list with its own transport and a separate server
// index. Saved games still store the original sixteen next pointers.
extern int connecthead, connectpoint2[NNB_MAX_SLOTS];
#define MMULTI_SAVED_CONNECT_BYTES (MAXMULTIPLAYERS * sizeof(connectpoint2[0]))
extern char syncstate;
extern int natfree; //Addfaz NatFree

int initmultiplayersparms(int argc, const char * const *argv);
int initmultiplayerscycle(void);

void mmulti_initmultiplayers(int argc, const char * const *argv, char damultioption, char dacomrateoption, char dapriority);
void mmulti_allowlatejoin(int minplayers);
// A host takes players who join from a web browser (webnet.h) unless this is
// called with 0 before the match is set up. Builds without that support ignore it.
void mmulti_allowwebplayers(int allow);
int mmulti_webplayersallowed(void);   // whether this program, as a host, takes them
// --clientport <port> (glue/netargs.h): the UDP port a joining player binds
// when the -net words name no /p. 0 or a port out of range: none asked.
void mmulti_setclientport(int port);
int mmulti_clientport(void);
int mmulti_slotconnected(int slot);
int mmulti_filechannel(int slot);
int mmulti_takefilereply(int slot, uint8_t *reply);
void mmulti_filereply(uint8_t type, uint32_t id, uint8_t answer);
// Mark a peer lost without releasing it to the queue. The simulation
// retires it on the agreed tick and calls mmulti_dropslot.
int mmulti_markgone(int slot);
int mmulti_barriersilent(int slot, uint32_t waited, uint32_t timeout);
void mmulti_setcallbacks(int (*bancheck)(int ip), void (*joinnotify)(int ip), int (*reconnectnotify)(int slot));
int mmulti_getslotip(int slot);
// Full textual address of a slot ("a.b.c.d:port" or "[ipv6]:port"); "" if empty.
void mmulti_getslotaddrstr(int slot, char *out, int outsize);
int mmulti_getport(void);
// "Are you there?" A player who can reach a host over IPv4 and over IPv6 asks
// over both before choosing one. The question is MMULTI_PROBE_QUERY followed by
// four bytes of the asker's choosing (8 bytes in all). The host answers from its
// game socket with MMULTI_PROBE_REPLY, the same four bytes, and one byte holding
// the number of free player slots (9 bytes). No player slot is used, and the
// answer is no larger than the question.
#define MMULTI_PROBE_QUERY "NBPQ"
#define MMULTI_PROBE_REPLY "NBPR"
#ifdef __EMSCRIPTEN__
// The web build: the certificate hashes a page is to accept from a host
// (WebRTC's, and wtCount WebTransport ones in a row).
void mmulti_webcerts(const unsigned char **rtcHash, const unsigned char **wtHashes, int *wtCount);
#endif
// From release 1.0.7 on (mmulti on enet) a host also answers a 9-byte question
// (the eight above and MMULTI_PROTOCOL) with 10 bytes: the 9-byte answer and its
// own MMULTI_PROTOCOL. Older hosts answer only the 8-byte one, which is how a
// player tells that the host it wants to join is an older release.
// Raise it whenever two builds can no longer play together, also when only a
// game's own data changes (the Duke snapshot gained Ion Fury's sound record
// and projectile defaults in 1.0.8: protocol 2), so a mismatched player is
// told so instead of failing on the snapshot.
// 3: one file-transfer protocol for every game (glue/nnbxfer.h); the other
// games' file messages changed shape.
// 4: the state a joiner receives is one container for every game
// (glue/nnbstate.h), and the late-join messages are laid out by one writer
// (glue/nnbpacket.h).
// 5: Ion Fury's variables that hold one player's state are per-player
// (gamevars.h, GAMEVAR_EACHPLAYER); the state a joiner receives lays them out
// so, and the scripts are compiled for it.
// 6: so are its few player arrays (GAMEARRAY_EACHPLAYER: the Loverboy's locked
// targets, the item pocket, dialog lines); a block per player in that state.
// 7: the state a joiner receives is the same from 32-bit and 64-bit programs
// in every game (mmulti_portablesnapshot), and Shadow Warrior's carries the
// Duke state when it plays Duke Nukem 3D's levels.
// 8: Shadow Warrior in Duke Nukem 3D's levels runs the same on every computer
// (player starts, the player Duke's actors chase, quakes).
// 9: Lo Wang in Duke Nukem 3D's levels jumps and crouches as Duke does, his
// sword hits Duke's enemies harder, and players send each other their skins.
// 10: a player comes into a running Duke Nukem 3D / Ion Fury match while it
// goes on (the state, then every tick's input since, to catch up; GO names the
// tick), and Ion Fury without monsters plays at its normal skill.
// 11: Exhumed's host says whether it only watches (no window), in the roster
// at the start and in the state a joiner receives; its player is then not in
// the world. In Duke Nukem 3D / Ion Fury and Shadow Warrior, monsters no longer
// go after a host that only watches, so the world goes on differently from 10's.
// 12: Duke Nukem 3D / Ion Fury keep the game logic's record of sounds the same
// on every computer (a player's own sounds, the sounds only one computer
// hears, a sound restarted by the sound card, ambient sounds left out), and
// their scripts read rendmode and htdispicnum alike everywhere: the world goes
// on differently from 11's.
// 13: Ion Fury: Aftershock's scripts replace the game's own states for every
// call to them (prependstate; weapon key 0 chooses the Home Wrecker): the
// world goes on differently from 12's.
// 14: async netplay is every game's default (glue/nnbasync.h): the host never
// waits for a player, makes every tick with stand-ins for late inputs, and its
// timing byte tells each player its lead, not its lag (a 13 player would run
// its clock further ahead at every report). Exhumed's ticks come from the host
// (EXNET_PT_TICK) and its roster says which mode the match is in.
// 15: state sync (glue/nnbresync.h): the host's state of the match repairs a
// player's in place. A 14 player would take the three new messages for
// nothing and never be repaired, and a 14 host would not answer them.
// 16: the state stream (glue/nnbstream.h): the host sends the state of the
// match all the time, on a second lane (enet's channel 1) that a 15 program
// does not open.
// 17: a dedicated host's slot has no player sprite in the simulation.
// 18: --zeroping's projectiles and environment (glue/nnbzpfields.h): the host's
// choice rides in every input, and a projectile is moved on by the shooter's
// lag on every machine, which a 17 program does not do.
// 19: Ion Fury's pickups that come back (actors.cpp, STAT_NNB_ITEMRESPAWN): one
// the scripts remove with nobody near is not brought back, and one that turns
// into another tile where it lies is not taken for taken. An 18 program brings
// both back after 26 seconds, which a 19 one does not.
// 20: no-stop joins (a newcomer is taken in while the match runs, its inputs
// numbered from the tick it comes in at, glue/nnbasync.h), the turning a
// player has yet to see used (the owed ledger), PowerSlave's --respawn
// (RSPN) and its grenades and snakes drawn ahead. A 19 program numbers a
// newcomer's inputs from the tick the host's state was taken and stops the
// match for it.
// 23: headless assignment flag and PowerSlave's nine-slot input mask.
#define MMULTI_PROTOCOL 23

// Why joining cannot work, once that is known (the host runs another version
// of the program); NULL while it is not. A game waiting in
// initmultiplayerscycle() shows it and stops waiting.
const char *mmulti_connecterror(void);
// End the hosted match explicitly. Reconnects and pack switches use
// mmulti_uninitmultiplayers directly and must not signal a shutdown.
int mmulti_endhost(void);
// During active play the host sends game packets each tick. Pass 0 in a
// lobby, during a transfer or at a level barrier where silence is normal.
// Set joining while waiting for initial content or a late-join snapshot.
const char *mmulti_hostclosed(int playing, int joining);
// A connected player waiting for a place on a full host (1 is next),
// or -1 while the host is gathering the starting players.
// While queued the host has answered, so a connection retry is unnecessary.
int mmulti_queueposition(void);
// The message a host sends, in the old protocol, to a player running a release
// before 1.0.7 that tries to join: one the older game understands as "another
// version" and stops on. Without it such a player gets no answer at all.
void mmulti_setlegacyreject(const unsigned char *msg, int len);

// Open a NAT / firewall hole toward addr ("a.b.c.d:port" or "[ipv6]:port").
void mmulti_punchto_str(const char *addr);
// Send raw bytes from the game socket to addr (v4 or v6) - used to deliver
// masterserver NAT-punch requests from the real game endpoint.
void mmulti_sendraw_str(const char *addr, const void *buf, int len);
void mmulti_dropslot(int slot);
// Nonzero when the connection this player came in on has ended: at once for a
// player in a web browser (webnet.h) whose page closed it, and for any player
// after a long silence (enet gives up after a minute; the games act sooner).
int mmulti_slotgone(int slot);
// Also deliver ordered packets from a slot that isn't in the active connect
// list yet - used so the host can hear a late joiner during the state
// transfer, before it's folded into the running game. Pass -1 to clear.
void mmulti_setextraslot(int slot);
// Host: nonzero once the match has started and takes no players in while it
// runs (no --latejoin): new connections are refused, and told why.
void mmulti_setclosed(int closed);
// datimeoutcount: milliseconds of silence before the transport gives up on a
// connection (0: the default, 60000). daresendagaincount is unused.
void mmulti_setpackettimeout(int datimeoutcount, int daresendagaincount);
void mmulti_uninitmultiplayers(void);
void mmulti_sendlogon(void);
void mmulti_sendlogoff(void);
int mmulti_getoutputcirclesize(void);
// Reliable messages to <slot> still on their way.
int mmulti_slotwindow(int slot);
int mmulti_keybudget(int slot, int chunk);
int mmulti_slotrtt(int slot);   // round trip time to that player, milliseconds
int mmulti_slotjoinrtt(int slot);   // measured before the normal RTT average has settled
unsigned mmulti_netcopies(void);   // small reliable packets sent again early, so far (enet.h)
void mmulti_logslotstate(int slot, const char *why);
void mmulti_sendpacket(int other, unsigned char *bufptr, int messleng);
// A stream baseline can arrive independently of the game's tick inputs.
void mmulti_sendkey(int other, const unsigned char *bufptr, int messleng);
// The lane that may lose some (the state stream): one datagram, sent once.
#define MMULTI_STREAM_MAX 1040
void mmulti_sendstream(int other, const unsigned char *bufptr, int messleng);
int mmulti_getstream(int *other, unsigned char *bufptr, int capacity);
int mmulti_getpacket(int *other, unsigned char *bufptr);
int mmulti_getpacket_sized(int *other, unsigned char *bufptr, int capacity);
// Pumps the transport until at most <limit> reliable messages are still on
// their way (0: until all are delivered). pump (NULL: handleevents) runs each
// time round, to keep the window alive. Returns 0 if nothing was acknowledged
// for <stallms> (the peer stopped taking them), 1 otherwise. Shared by every
// game that streams a snapshot or files over mmulti.
int mmulti_drainoutput(int limit, unsigned int stallms, void (*pump)(void));

// Makes the list of players (connecthead, connectpoint2) from the slots set in
// <mask>, lowest first, looking at slots below <maxslots>. Returns how many
// there are (connecthead is -1 when none). Every game's roster changes (a
// player joins or leaves at an agreed tick) end here.
int mmulti_connectlist_set(unsigned int mask, int maxslots);

#ifdef __EMSCRIPTEN__
// The web build cannot start itself again the way a native build does: it
// asks its page to load it again (nnbRestart in platform/web/index.html).
//   "join" <address>   come back as a player joining that host
//   "menu" <reason>    come back at the menu, saying why
//   "again"            come back with the same options (rejoin after a desync)
//   "bits" <32|64>     come back as the 32-bit or the 64-bit web build
// Does not return. Shared by every game's web build.
void mmulti_webrestart(const char *what, const char *value);
#endif
// Set by a game whose late-join snapshot reads the same in 32-bit and 64-bit
// programs: its web build then joins a host of the other kind as it is,
// rather than loading its other build (or giving up, where the browser has
// only the one).
extern int mmulti_portablesnapshot;
void mmulti_flushpackets(void);
void mmulti_generic(int other, unsigned char *bufptr, int messleng, int command);
int isvalidipaddress(const char *st);

void nfIncCP(void); //Addfaz NatFree
int nfCheckHF(int other); //Addfaz NatFree
int nfCheckCP(int other); //Addfaz NatFree

#define initmultiplayers mmulti_initmultiplayers
#define sendpacket mmulti_sendpacket
#define setpackettimeout mmulti_setpackettimeout
#define uninitmultiplayers mmulti_uninitmultiplayers
#define sendlogon mmulti_sendlogon
#define sendlogoff mmulti_sendlogoff
#define getoutputcirclesize mmulti_getoutputcirclesize
#define getpacket mmulti_getpacket
#define flushpackets mmulti_flushpackets
#define genericmultifunction mmulti_generic

#endif  // mmulti_h_
