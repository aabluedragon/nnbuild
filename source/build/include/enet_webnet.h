// Players in web browsers on enet (Blood, Redneck Rampage): see enet.cpp and
// NETCODE.md §7d. On a desktop host, the game's enet host also answers
// WebTransport and WebRTC on its UDP port; a browser player is then an
// ordinary enet peer. The web build needs none of these calls: its enet goes
// through the page by itself.
#pragma once

typedef struct _ENetHost ENetHost;

// Lets players in web browsers join through this host's socket, unless the
// program was told not to (--noweb). One host at a time.
void enet_webnet_attach(ENetHost *host);
// Notify all players, including browser clients, before detaching the
// transport. The grace period is shared by all peers.
void enet_shutdown_server(ENetHost *host, unsigned int reason);
// Before the host is destroyed.
void enet_webnet_detach(void);
// Whether the match is running: a page asks before it joins (webnet_frag.h).
void enet_webnet_set_running(int running);
