#pragma once
#include "nnbslots.h"
//
// NNBuild: the pieces of the in-game player list (the scoreboard held on the
// Show_Scoreboard key, Backslash by default) that are the same in Shadow
// Warrior, Blood, Redneck Rampage and Exhumed. Duke has its own (screens.cpp).
//
// 1. Ping. The host sends a small probe to every player once a second; each
//    player sends it straight back, and the host takes the time the round trip
//    took. The probe also carries the list of times the host measured, so
//    every player can show everybody's ping, as in Duke. The probe says, too,
//    whether the host plays (a host without a window does not): its row is
//    left out of the list then, as Duke leaves out a dedicated host.
//
//    Nothing here is part of the game: these packets are never read by the
//    game's simulation and change no synchronised state, so they cannot cause
//    a desync. Each game passes them over its own transport, under a packet
//    type of its own.
//
//    Wire: [type][kind][time:4][flags:1][count:1][count x ping:2]
//      kind 0 = probe (host -> player), 1 = echo (player -> host, time only)
//
// 2. Drawing helpers: a dark, see-through box behind the rows.
//
// Header-only (static inline), like netshared.h.
//
#include "compat.h"
#include "build.h"
#include "timer.h"
#include "palette.h"
#include "nnbskin.h"

#define NNB_SCORE_MAXSLOTS NNB_MAX_SLOTS
#define NNB_PING_HOSTHEADLESS 1   // flags: the host has no window and does not play

enum { NNB_PING_PROBE = 0, NNB_PING_ECHO = 1 };

typedef struct
{
    uint16_t ms[NNB_SCORE_MAXSLOTS];   // last round trip per slot, in milliseconds
    uint32_t lastProbe;                // host: when it last sent probes
    uint8_t  hostFlags;                // NNB_PING_*, as the host said
    uint8_t  known;                    // a probe (or, on the host, an echo) has arrived
} nnb_ping_t;

// Host: builds the probe if one is due (once a second). Returns its length, or
// 0 if none is due yet; then send the buffer to every other connected player.
// buf needs 9 + 2*NNB_SCORE_MAXSLOTS bytes.
// What the scoreboard shows: the ping of a player slot in ms (-1: not known
// yet), and whether the host has no window and plays no part (it is then left
// off the board). The host knows the latter of itself.
static inline int NNB_PingOf(nnb_ping_t const *pt, int slot)
{
    if ((unsigned)slot >= NNB_SCORE_MAXSLOTS || !pt->known)
        return -1;
    return pt->ms[slot];
}

static inline int NNB_PingHostHeadless(nnb_ping_t const *pt, int amHost, int iAmHeadless)
{
    if (amHost)
        return iAmHeadless != 0;
    return (pt->hostFlags & NNB_PING_HOSTHEADLESS) != 0;
}

static inline int NNB_PingMakeProbe(nnb_ping_t *pt, uint8_t type, int nslots, int hostHeadless, uint8_t *buf)
{
    uint32_t const now = timerGetTicks();
    if (pt->lastProbe && (uint32_t)(now - pt->lastProbe) < 1000)
        return 0;
    pt->lastProbe = now ? now : 1;
    pt->hostFlags = hostHeadless ? NNB_PING_HOSTHEADLESS : 0;
    if (nslots > NNB_SCORE_MAXSLOTS) nslots = NNB_SCORE_MAXSLOTS;
    if (nslots < 0) nslots = 0;
    int j = 0;
    buf[j++] = type;
    buf[j++] = NNB_PING_PROBE;
    buf[j++] = (uint8_t)now; buf[j++] = (uint8_t)(now >> 8); buf[j++] = (uint8_t)(now >> 16); buf[j++] = (uint8_t)(now >> 24);
    buf[j++] = pt->hostFlags;
    buf[j++] = (uint8_t)nslots;
    for (int i = 0; i < nslots; i++)
    {
        buf[j++] = (uint8_t)pt->ms[i];
        buf[j++] = (uint8_t)(pt->ms[i] >> 8);
    }
    return j;
}

// Both sides: handles a packet of the ping type from slot `from`. If an answer
// is to go back to `from`, writes it into `reply` (6 bytes) and returns its
// length; otherwise returns 0.
static inline int NNB_PingReceive(nnb_ping_t *pt, const uint8_t *pkt, int len, int from, int amHost, uint8_t *reply)
{
    if (len < 6 || from < 0 || from >= NNB_SCORE_MAXSLOTS)
        return 0;
    uint32_t const t = pkt[2] | (pkt[3] << 8) | (pkt[4] << 16) | ((uint32_t)pkt[5] << 24);
    if (pkt[1] == NNB_PING_PROBE && !amHost)
    {
        if (len >= 8)
        {
            pt->hostFlags = pkt[6];
            int n = pkt[7];
            if (n > NNB_SCORE_MAXSLOTS) n = NNB_SCORE_MAXSLOTS;
            if (len < 8 + 2 * n) n = (len - 8) / 2;
            for (int i = 0; i < n; i++)
                pt->ms[i] = (uint16_t)(pkt[8 + 2 * i] | (pkt[9 + 2 * i] << 8));
            pt->known = 1;
        }
        reply[0] = pkt[0];
        reply[1] = NNB_PING_ECHO;
        reply[2] = pkt[2]; reply[3] = pkt[3]; reply[4] = pkt[4]; reply[5] = pkt[5];
        return 6;
    }
    if (pkt[1] == NNB_PING_ECHO && amHost)
    {
        uint32_t const rtt = timerGetTicks() - t;
        pt->ms[from] = (uint16_t)(rtt > 9999 ? 9999 : rtt);
        pt->known = 1;
    }
    return 0;
}

// A compatible host appends an optional roster to its existing score
// probe. Old peers stop after the pings. A client only sends its local
// choice if the host requests it. No extra round trip or change to ticks.
enum { NNB_PROBE_ROOM = 8 + NNB_SCORE_MAXSLOTS * 2 + nnb_skinwire_t::offerSize,
       NNB_ECHO_ROOM = 6 + nnb_skinwire_t::replySize };

static inline int NNB_PingSkinProbe(nnb_ping_t *pt, uint8_t type, int slots, int headless, int host, uint8_t *buf)
{
    int const n = NNB_PingMakeProbe(pt, type, slots, headless, buf);
    return n ? n + NNB_OfferSkins(buf + n, NNB_PROBE_ROOM - n, host, headless) : 0;
}

static inline int NNB_PingSkinReply(nnb_ping_t *pt, uint8_t const *pkt, int len, int host, int local, uint8_t *reply)
{
    int const n = NNB_PingReceive(pt, pkt, len, host, 0, reply);
    if (!n || len < 8 || pkt[7] > NNB_SCORE_MAXSLOTS)
        return n;
    int const skip = 8 + 2 * pkt[7];
    return skip < len ? n + NNB_ReceiveSkins(pkt + skip, len - skip, reply + n, NNB_ECHO_ROOM - n, local) : n;
}

static inline void NNB_PingSkinEcho(uint8_t const *pkt, int len, int slot)
{
    if (len == NNB_ECHO_ROOM && pkt[1] == NNB_PING_ECHO)
        NNB_AcceptSkin(slot, pkt + 6, len - 6);
}

// A tile for the box below: `preferred` if it will do, else the first tile of
// the game that does (looked for once). It must have no see-through pixels
// (rotatesprite leaves them out even when told not to, when it blends) and
// no pixels that stay bright in the dark (the "fullbright" colours).
static inline int16_t NNB_ScoreSolidTile(int16_t preferred)
{
    static int16_t s_found = -2, s_for = -1;
    if (s_found != -2 && s_for == preferred)
        return s_found;
    s_for = preferred;
    s_found = -1;
    for (int pass = 0; pass < 2 && s_found < 0; pass++)
    {
        int const first = pass ? 0 : preferred, last = pass ? MAXTILES : preferred + 1;
        for (int i = max(0, first); i < last && i < MAXTILES; i++)
        {
            int const w = tilesiz[i].x, h = tilesiz[i].y;
            if (w < 8 || h < 8 || w > 512 || h > 512)
                continue;
            if (!waloff[i] && !tileLoad((int16_t)i))
                continue;
            const uint8_t *p = (const uint8_t *)waloff[i];
            const uint8_t *dark = palookup[0] ? (const uint8_t *)palookup[0] + ((numshades - 1) << 8) : NULL;
            int k = 0;
            while (k < w * h && p[k] != 255
                   && (!dark || curpalette[dark[p[k]]].r + curpalette[dark[p[k]]].g + curpalette[dark[p[k]]].b < 96))
                k++;
            if (k == w * h)
            {
                s_found = (int16_t)i;
                break;
            }
        }
    }
    return s_found;
}

// A dark, see-through box from (x1,y1) to (x2,y2) in the 320x200 space of the
// status bar, drawn with a tile of the game (scaled and darkened to black).
// Same conversion to screen pixels as Duke's get_xdim/get_ydim.
static inline void NNB_ScoreBackdrop(int16_t picnum, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    picnum = NNB_ScoreSolidTile(picnum);
    if ((unsigned)picnum >= MAXTILES || tilesiz[picnum].x <= 0 || tilesiz[picnum].y <= 0)
        return;
    int32_t const screenwidth = scale(240 << 16, xdim, ydim);
    int32_t const cx1 = scale((x1 << 16) + (screenwidth >> 1) - (160 << 16), xdim, screenwidth);
    int32_t const cx2 = scale((x2 << 16) + (screenwidth >> 1) - (160 << 16), xdim, screenwidth);
    int32_t ya = mulscale16((y1 << 16) + rotatesprite_y_offset - (200 << 15), rotatesprite_yxaspect) + (200 << 15);
    int32_t yb = mulscale16((y2 << 16) + rotatesprite_y_offset - (200 << 15), rotatesprite_yxaspect) + (200 << 15);
    int32_t const cy1 = scale(ya, ydim, 200 << 16);
    int32_t const cy2 = scale(yb, ydim, 200 << 16);
    // The tile, scaled to about 32 units, side by side over the box (and
    // clipped to it). Twice at half strength: three quarters dark, and the
    // view still shows through.
    int32_t const w = tilesiz[picnum].x, h = tilesiz[picnum].y;
    int32_t const z = max(divscale16(32, w), divscale16(32, h));
    // Without the tile's animation, which would draw another tile in its place.
    uint8_t const animbak = picanm[picnum].sf;
    picanm[picnum].sf = 0;
    // The software renderer needs the game's blend table to see through; a
    // game that has none (Exhumed) gets a solid box.
    int const seeThrough = videoGetRenderMode() != REND_CLASSIC || blendtable[0] != NULL;
    int32_t const stepx = w * z, stepy = h * z;   // 16.16
    for (int pass = 0; pass < (seeThrough ? 2 : 1); pass++)
        for (int32_t ty = (y1 - 1) << 16; ty < ((y2 + 1) << 16); ty += stepy)
            for (int32_t tx = (x1 - 1) << 16; tx < ((x2 + 1) << 16); tx += stepx)
                rotatesprite_(tx, ty, z, 0, picnum, 127, 0,
                              (seeThrough ? RS_TRANS1 : 0) | RS_AUTO | RS_NOCLIP | RS_TOPLEFT | RS_NOMASK, 0, 0,
                              max(0, cx1), max(0, cy1), min(xdim - 1, cx2), min(ydim - 1, cy2));
    picanm[picnum].sf = animbak;
}

// 3. The players who left. Their rows stay (their score is part of the
//    match), below those still playing, under a thin line and a small title
//    (NNB_SCORE_LEFT_TITLE, in the game's own small font).
#define NNB_SCORE_LEFT_TITLE "DISCONNECTED PLAYERS"

// The order of the rows: the <n> slots for which <shown> is true, those for
// which <connected> is true first, each part in slot order. Returns how many
// are in <order>; <*playing> is how many of them come first.
template <typename Shown, typename Connected>
static inline int NNB_ScoreOrder(int n, Shown shown, Connected connected, int *order, int *playing)
{
    int k = 0;
    for (int pass = 0; pass < 2; pass++)
    {
        for (int i = 0; i < n; i++)
            if (shown(i) && (connected(i) ? 0 : 1) == pass)
                order[k++] = i;
        if (pass == 0)
            *playing = k;
    }
    return k;
}

extern "C" int32_t paletteGetClosestColorWithBlacklist(int32_t r, int32_t g, int32_t b, int32_t lastokcol, uint8_t const *blacklist);

// A thin, light line from x1 to x2 at y, in the same 320x200 space.
static inline void NNB_ScoreRule(int32_t x1, int32_t x2, int32_t y)
{
    int32_t const screenwidth = scale(240 << 16, xdim, ydim);
    int32_t const cx1 = scale((x1 << 16) + (screenwidth >> 1) - (160 << 16), xdim, screenwidth);
    int32_t const cx2 = scale((x2 << 16) + (screenwidth >> 1) - (160 << 16), xdim, screenwidth);
    int32_t const ya = mulscale16((y << 16) + rotatesprite_y_offset - (200 << 15), rotatesprite_yxaspect) + (200 << 15);
    int32_t const cy = clamp(scale(ya, ydim, 200 << 16), 0, ydim - 1);
    static int s_col = -1;
    if (s_col < 0)
        s_col = paletteGetClosestColorWithBlacklist(160, 160, 160, 255, NULL);   // (colmatch.h)
    // (renderDrawLine's place is in twelve bits of a pixel.)
    int const thick = max(1, ydim / 400);
    for (int t = 0; t < thick && cy + t < ydim; t++)
        renderDrawLine(max(0, cx1) << 12, (cy + t) << 12, min(xdim - 1, cx2) << 12, (cy + t) << 12, (char)s_col);
}

