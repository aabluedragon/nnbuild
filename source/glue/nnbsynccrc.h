// The CRC-16 of the per-tick desync check (CCITT polynomial 0x1021), shared by
// the games whose sync code comes from the same 3D Realms original (Duke Nukem
// 3D and Ion Fury, Redneck Rampage, Shadow Warrior). Each game keeps its own
// table (the check runs over the whole world every tick); this fills it and
// updates a running CRC with one byte.
#pragma once
#ifndef nnbsynccrc_h_
#define nnbsynccrc_h_

static inline void NNB_SyncCrcInit(int table[256])
{
    for (int j = 0; j < 256; j++)
    {
        int k = j << 8, a = 0;
        for (int i = 7; i >= 0; i--)
        {
            if (((k ^ a) & 0x8000) > 0)
                a = ((a << 1) & 65535) ^ 0x1021;
            else
                a = ((a << 1) & 65535);
            k = ((k << 1) & 65535);
        }
        table[j] = a & 65535;
    }
}

#define NNB_SYNC_UPDATECRC(table, dcrc, xz) ((dcrc) = ((table)[((dcrc) >> 8) ^ ((xz) & 255)] ^ ((dcrc) << 8)))

#endif
