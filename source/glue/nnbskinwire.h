#pragma once
#include "nnbslots.h"

// Optional tail on a scoreboard probe. Only locally installed skins are usable.
// An echo contains one key. The server assigns the slot from the connection.
#include <cstdint>
#include <cstring>

struct nnb_skinwire_t
{
    enum { slots = NNB_MAX_SLOTS, offerSize = 7 + slots * 4, replySize = 8, timeoutMs = 5000 };

    // Reserve 32 identifiers for native art. Stable game-specific IDs are
    // independent of local menu order. Old servers with custom skins on
    // already relay them as opaque keys. No packet sizes change.
    enum { maxEnemies = 32 };
    static constexpr uint32_t enemyKey(int id)
    {
        return id > 0 && id <= maxEnemies ? 0x4e4e5300u + id : 0;
    }
    static constexpr int enemyId(uint32_t key)
    {
        return key - enemyKey(1) < maxEnemies ? int(key - 0x4e4e5300u) : 0;
    }
    static constexpr uint32_t packKey(uint32_t key)
    {
        return enemyId(key) ? key ^ 0x80000000u : key;
    }

    uint32_t keys[slots] = {};
    uint32_t changed[slots] = {};
    uint32_t offered = 0;
    bool allowed = false;

    void clear(int slot)
    {
        if ((unsigned)slot < slots)
            keys[slot] = 0;
    }

    bool enabled(uint32_t now) const { return allowed && now - offered < timeoutMs; }
    uint32_t get(int slot, uint32_t now) const
    {
        return (unsigned)slot < slots && now - changed[slot] < timeoutMs ? keys[slot] : 0;
    }

    static void put(uint8_t *out, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            out[i] = (uint8_t)(v >> (8 * i));
    }

    static uint32_t read(uint8_t const *data)
    {
        return (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
    }

    int offer(uint8_t *out, int room, bool allow, int host, uint32_t local, uint32_t now)
    {
        if (room < offerSize)
            return 0;
        if (!allow)
        {
            // The server switch governs imported files, not stock actors.
            if (!enemyId(local)) local = 0;
            for (auto &key : keys)
                if (!enemyId(key)) key = 0;
        }
        out[0] = 'S'; out[1] = 'K'; out[3] = allow;
        // Offer v1 has two mask bytes. Only the sixteenth remote player
        // on a dedicated host needs the third byte of v2.
        bool const wide = host == 16 ? local : get(16, now);
        out[2] = wide ? 2 : 1;
        uint32_t mask = 0;
        int n = wide ? 7 : 6;
        for (int i = 0; i < slots; ++i)
        {
            uint32_t const key = i == host ? local : get(i, now);
            if (!key)
                continue;
            mask |= 1u << i;
            put(out + n, key);
            n += 4;
        }
        out[4] = (uint8_t)mask;
        out[5] = (uint8_t)(mask >> 8);
        if (wide)
            out[6] = (uint8_t)(mask >> 16);
        return n;
    }

    bool receive(uint8_t const *data, int size, uint32_t now)
    {
        if (size < 6 || size > offerSize || std::memcmp(data, "SK", 2) ||
            (data[2] != 1 && data[2] != 2) || data[3] > 1)
            return false;
        bool const wide = data[2] == 2;
        if (wide && (size < 7 || data[6] != 1))
            return false;
        int const mask = data[4] | (data[5] << 8) | (wide ? 1 << 16 : 0);

        nnb_skinwire_t next = {};
        next.allowed = data[3] != 0;
        next.offered = now;
        int n = wide ? 7 : 6;
        for (int i = 0; i < slots; ++i)
            if (mask & (1u << i))
            {
                if (size - n < 4)
                    return false;
                next.keys[i] = read(data + n);
                if (!next.keys[i] || (!next.allowed && !enemyId(next.keys[i])))
                    return false;
                next.changed[i] = now;
                n += 4;
            }

        if (n != size)
            return false;
        *this = next;
        return true;
    }

    int reply(uint8_t *out, int room, uint32_t local) const
    {
        if ((!allowed && local && !enemyId(local)) || room < replySize)
            return 0;
        std::memcpy(out, "SK\1\2", 4);
        put(out + 4, local);
        return replySize;
    }

    void accept(int slot, uint8_t const *data, int len, bool allow, uint32_t now)
    {
        if ((unsigned)slot >= slots || len != replySize || std::memcmp(data, "SK\1\2", 4))
            return;
        uint32_t const key = read(data + 4);
        keys[slot] = allow || enemyId(key) ? key : 0;
        changed[slot] = now;
    }
};
