// The desync check of the games whose netcode comes from the same 3D Realms
// original, Shadow Warrior and Redneck Rampage: every tick each machine works
// out a few check bytes over the game's state (the game's own *Sync functions),
// keeps them in a ring per player (the player's syncval / syncvalhead), sends
// its own along with its input and compares when they are in. One
// implementation for both; each game passes its player array, who is in the
// match, and how a difference is reported.
//
// Who compares what: the host hears from every player and compares each one's
// bytes with its own; a player hears from the host only and compares its own
// bytes with the host's. (Shadow Warrior's copy waited until every player's
// bytes had arrived, which a player never gets in a match of three or more:
// its players never compared.)
//
// Duke Nukem 3D / Ion Fury tag each check with its tick instead (sync.cpp),
// which late joining relies on; Blood and Exhumed compare one checksum of
// their own. The CRC the checks are made with is shared: nnbsynccrc.h.
#pragma once
#ifndef nnbsyncstream_h_
#define nnbsyncstream_h_

#include <stdint.h>

template <typename Player>
static inline int NNB_SyncRingSize(const Player *pl)
{
    return (int)(sizeof(pl[0].syncval) / sizeof(pl[0].syncval[0]));
}

// This tick's check bytes for this machine: func[0..] until a NULL.
template <typename Player, typename Func>
static inline void NNB_SyncRecord(Player *pl, int me, Func const *func)
{
    int const ring = NNB_SyncRingSize(pl);
    for (int i = 0; func[i]; i++)
        pl[me].syncval[pl[me].syncvalhead & (ring - 1)][i] = (*func[i])();
    pl[me].syncvalhead++;
}

// Appends this machine's unsent check bytes (at most four ticks) to a packet.
template <typename Player, typename Byte>
static inline void NNB_SyncAddToPacket(Player *pl, int me, int nbytes, int *tail, Byte *buf, int *j)
{
    int const ring = NNB_SyncRingSize(pl);
    for (int count = 0; pl[me].syncvalhead != *tail && count < 4; count++)
    {
        for (int sb = 0; sb < nbytes; sb++)
            buf[(*j)++] = pl[me].syncval[*tail & (ring - 1)][sb];
        (*tail)++;
    }
}

// Takes <other>'s check bytes from the rest of a packet and compares every
// tick that is in from those it is compared with. <present>(i): player i is in
// the match; <report>(byte, player, tick): the first difference in check byte
// <byte>. stat[byte] is set while it differs. Returns how many ticks it compared.
template <typename Player, typename Stat, typename Present, typename Report>
static inline int NNB_SyncFromPacket(Player *pl, int me, int host, int other, int nbytes,
                                     const uint8_t *buf, int len, int *j, int *tottail, Stat *stat,
                                     Present present, Report report)
{
    int const ring = NNB_SyncRingSize(pl);
    while (*j < len)
    {
        for (int sb = 0; sb < nbytes && *j < len; sb++)
            pl[other].syncval[pl[other].syncvalhead & (ring - 1)][sb] = buf[(*j)++];
        pl[other].syncvalhead++;
    }

    int compared = 0;
    for (;;)
    {
        if (pl[host].syncvalhead == *tottail || pl[me].syncvalhead == *tottail)
            return compared;

        if (me == host)
            for (int i = connecthead; i >= 0; i = connectpoint2[i])
                if (present(i) && pl[i].syncvalhead == *tottail)
                    return compared;

        int const slot = *tottail & (ring - 1);
        for (int i = connecthead; i >= 0; i = connectpoint2[i])
        {
            if (i == host || !present(i) || (me != host && i != me))
                continue;
            for (int sb = 0; sb < nbytes; sb++)
                if (pl[i].syncval[slot][sb] != pl[host].syncval[slot][sb])
                {
                    if (!stat[sb])
                        report(sb, i, *tottail);
                    stat[sb] = 1;
                }
        }

        (*tottail)++;
        compared++;
    }
}

#endif
