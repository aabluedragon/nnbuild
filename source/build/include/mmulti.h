// "Build Engine & Tools" Copyright (c) 1993-1997 Ken Silverman
// Ken Silverman's official web site: "http://www.advsys.net/ken"
// See the included license file "BUILDLIC.TXT" for license info.
//
// This file has been modified from Ken Silverman's original release
// by Jonathon Fowler (jf@jonof.id.au)
// by the EDuke32 team (development@voidpoint.com)

#ifndef mmulti_h_
#define mmulti_h_

#define MAXMULTIPLAYERS 16

enum { MMULTI_MODE_MS = 0, MMULTI_MODE_P2P };

extern int myconnectindex, numplayers, networkmode;
extern int connecthead, connectpoint2[MAXMULTIPLAYERS];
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
int mmulti_slotconnected(int slot);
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
// From release 1.0.7 on (mmulti on enet) a host also answers a 9-byte question
// (the eight above and MMULTI_PROTOCOL) with 10 bytes: the 9-byte answer and its
// own MMULTI_PROTOCOL. Older hosts answer only the 8-byte one, which is how a
// player tells that the host it wants to join is an older release.
// Raise it whenever two builds can no longer play together, also when only a
// game's own data changes (the Duke snapshot gained Ion Fury's sound record
// and projectile defaults in 1.0.8: protocol 2), so a mismatched player is
// told so instead of failing on the snapshot.
#define MMULTI_PROTOCOL 2

// Why joining cannot work, once that is known (the host runs another version
// of the program); NULL while it is not. A game waiting in
// initmultiplayerscycle() shows it and stops waiting.
const char *mmulti_connecterror(void);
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
// datimeoutcount: milliseconds of silence before the transport gives up on a
// connection (0: the default, 60000). daresendagaincount is unused.
void mmulti_setpackettimeout(int datimeoutcount, int daresendagaincount);
void mmulti_uninitmultiplayers(void);
void mmulti_sendlogon(void);
void mmulti_sendlogoff(void);
int mmulti_getoutputcirclesize(void);
void mmulti_logslotstate(int slot, const char *why);
void mmulti_sendpacket(int other, unsigned char *bufptr, int messleng);
int mmulti_getpacket(int *other, unsigned char *bufptr);
int mmulti_getpacket_sized(int *other, unsigned char *bufptr, int capacity);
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
