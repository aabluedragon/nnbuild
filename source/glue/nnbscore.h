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
//      flags bit 0 = dedicated, bits 1..5 = number of bots in slots 1..N.
//      Older peers only use bit 0. No data here grants control of a slot.
//
// 2. Drawing helpers: a dark, see-through box behind the rows.
//
// Header-only (static inline), like netshared.h.
//
#include "compat.h"
#include "build.h"
#include "timer.h"
#include "palette.h"
#include "colmatch.h"
#include "nnbskin.h"
#include "nnbbots.h"
#include "nnbround.h"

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

enum { NNB_PING_BOT = -2, NNB_PING_UNKNOWN = -1 };

// Bots never echo a probe. Report them even on a local host with
// no network guests. A real guest can have a round trip of 0 ms.
static inline int NNB_PingOf(nnb_ping_t const *pt, int slot)
{
    if ((unsigned)slot >= NNB_SCORE_MAXSLOTS) return NNB_PING_UNKNOWN;
    if (nnbots::controls(slot) || (slot > 0 && slot <= ((pt->hostFlags >> 1) & 31)))
        return NNB_PING_BOT;
    if (!pt->known) return NNB_PING_UNKNOWN;
    return pt->ms[slot];
}

template <size_t N>
static inline char const *NNB_PingText(int ping, char (&buf)[N])
{
    if (ping == NNB_PING_BOT) return "BOT";
    if (ping < 0) return "...";
    Bsnprintf(buf, N, "%d", ping);
    return buf;
}

static inline int NNB_PingHostHeadless(nnb_ping_t const *pt, int amHost, int iAmHeadless)
{
    if (amHost)
        return iAmHeadless != 0;
    return (pt->hostFlags & NNB_PING_HOSTHEADLESS) != 0;
}

// Build a probe once a second. Only the host writes these flags.
static inline int NNB_PingMakeProbe(nnb_ping_t *pt, uint8_t type, int nslots, int hostHeadless, uint8_t *buf)
{
    uint32_t const now = timerGetTicks();
    if (!nnbround::probeDue(now, pt->lastProbe))
        return 0;
    pt->lastProbe = now ? now : 1;
    pt->hostFlags = (hostHeadless ? NNB_PING_HOSTHEADLESS : 0) | (nnbots::count << 1);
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
enum { NNB_PROBE_ROOM = 8 + NNB_SCORE_MAXSLOTS * 2 + nnbround::maxWire + nnb_skinwire_t::offerSize,
       NNB_ECHO_ROOM = 6 + nnb_skinwire_t::replySize };

static inline int NNB_PingSkinProbe(nnb_ping_t *pt, uint8_t type, int slots, int headless, int host, uint8_t *buf,
                                   bool skins = true)
{
    int n = NNB_PingMakeProbe(pt, type, slots, headless, buf);
    if (!n) return 0;
    n += nnbround::write(buf + n, NNB_PROBE_ROOM - n, pt->lastProbe);
    return skins ? n + NNB_OfferSkins(buf + n, NNB_PROBE_ROOM - n, host, headless) : n;
}

static inline int NNB_PingSkinReply(nnb_ping_t *pt, uint8_t const *pkt, int len, int host, int local, uint8_t *reply)
{
    int const n = NNB_PingReceive(pt, pkt, len, host, 0, reply);
    if (!n || len < 8 || pkt[7] > NNB_SCORE_MAXSLOTS)
        return n;
    int skip = 8 + 2 * pkt[7];
    if (skip < len) skip += nnbround::read(pkt + skip, len - skip, timerGetTicks());
    return skip < len ? n + NNB_ReceiveSkins(pkt + skip, len - skip, reply + n, NNB_ECHO_ROOM - n, local) : n;
}

static inline void NNB_PingSkinEcho(uint8_t const *pkt, int len, int slot)
{
    if (len == NNB_ECHO_ROOM && pkt[1] == NNB_PING_ECHO)
        NNB_AcceptSkin(slot, pkt + 6, len - 6);
}

// Draw one clipped, flat tile instead of looking for a dark patch of game
// art. A texture that darkens in software may stay bright in Polymost.
// The reserved slot immediately precedes the demo controls (nnbdemo.h).
static inline void NNB_ScoreBackdrop(int32_t x1, int32_t y1, int32_t x2, int32_t y2, bool compact = false)
{
    constexpr int tile = MAXTILES - 31, side = 16;
    if (!waloff[tile])
    {
        if (!tileCreate(tile, side, side))
            return;
        Bmemset((void *)waloff[tile], paletteGetClosestColorUpToIndex(0, 0, 0, 254), side * side);
        tileInvalidate(tile, -1, -1);
    }
    int32_t const screenwidth = scale(240 << 16, xdim, ydim);
    int32_t const offset = (screenwidth - (320 << 16)) / (compact ? 1 : 2);
    int32_t const cx1 = scale((x1 << 16) + offset, xdim, screenwidth);
    int32_t const cx2 = scale((x2 << 16) + offset, xdim, screenwidth);
    int32_t ya = mulscale16((y1 << 16) + rotatesprite_y_offset - (200 << 15), rotatesprite_yxaspect) + (200 << 15);
    int32_t yb = mulscale16((y2 << 16) + rotatesprite_y_offset - (200 << 15), rotatesprite_yxaspect) + (200 << 15);
    int32_t const cy1 = scale(ya, ydim, 200 << 16);
    int32_t const cy2 = scale(yb, ydim, 200 << 16);
    int const zoom = divscale16(max(x2 - x1, y2 - y1) + 3, side);
    int flags = RS_AUTO | RS_NOCLIP | RS_TOPLEFT | RS_NOMASK;
    if (compact)
        flags |= RS_ALIGN_R;
    if (videoGetRenderMode() != REND_CLASSIC || blendtable[0])
        flags |= RS_TRANS1 | RS_TRANS2;

    rotatesprite_((x1 - 1) * 65536, (y1 - 1) * 65536, zoom, 0, tile, 0, 0, flags, 0, 0,
                  max(0, cx1), max(0, cy1), min(xdim - 1, cx2), min(ydim - 1, cy2));
}

static inline int NNB_ScoreTop()
{
    return nnbround::clockAt(timerGetTicks()).layout(xdim, ydim).scoreTop;
}

// Duke's compact frag list, in virtual 320 x 200 coordinates. Use the
// game's own small lettering and player palette. Keep the score column
// fixed even for negative scores, wide nicknames and gaps in the roster.
struct nnb_fraglist_t
{
    static constexpr int x = 259, width = 60, height = 5;
    int (*glyph)(int);
    int y = max(8, NNB_ScoreTop());

    int tile(int ch) const
    {
        int const t = glyph(ch >= '!' && ch <= '}' ? Btoupper(ch) : '?');
        return (unsigned)t < MAXTILES && tilesiz[t].x && tilesiz[t].y ? t : -1;
    }

    // Right aligned values and left aligned names both receive an exact
    // pixel budget. Truncate only the name, never the number.
    int text(int edge, int room, char const *str, int pal, bool right, int shade) const
    {
        int const a = tile('A');
        if (a < 0 || !str || room <= 0)
            return 0;
        int const h = tilesiz[a].y;
        int zoom = min(65536, divscale16(height, h));
        int const least = zoom * 3 / 5;
        int glyphs[16], pixels = 0, count = 0;
        while (count < 16 && str[count])
        {
            int const t = str[count] == ' ' ? -1 : tile((uint8_t)str[count]);
            int const add = t < 0 ? 3 : tilesiz[t].x + 1;
            if (!right && (int64_t)(pixels + add) * least > (room << 16))
                break;
            glyphs[count++] = t;
            pixels += add;
        }
        if (!pixels)
            return 0;
        zoom = min(zoom, divscale16(room, pixels));
        int pos = (edge << 16) - (right ? pixels * zoom : 0);
        int const top = (y << 16) + ((height << 16) - h * zoom) / 2;
        for (int i = 0; i < count; ++i)
        {
            int const t = glyphs[i];
            if (t >= 0)
                rotatesprite_fs(pos, top, zoom, 0, t, shade, pal, RS_AUTO | RS_NOCLIP | RS_TOPLEFT | RS_ALIGN_R);
            pos += (t < 0 ? 3 : tilesiz[t].x + 1) * zoom;
        }
        return (pixels * zoom + 65535) >> 16;
    }

    void row(char const *name, int score, int pal, int shade = -127, int blueFlag = -1, int redFlag = -1)
    {
        NNB_ScoreBackdrop(x, y, x + width, y + height, true);
        char value[16];
        Bsnprintf(value, sizeof(value), "%d", score);
        int end = x + width;
        end -= text(end, width / 2, value, pal, true, shade);
        if (redFlag >= 0)
            end -= text(end, 6, "F", redFlag, true, shade);
        if (blueFlag >= 0)
            end -= text(end, 6, "F", blueFlag, true, shade);
        text(x + 1, min(49, end - x - 3), name && *name ? name : "PLAYER", pal, false, shade);
        y += height + 1;
    }
};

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

