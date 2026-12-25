#pragma once

// Translate game IDs to the layout used by the original registered
// BLOOD.RFF. Keep the IDs in actors, player state, demos and saves stable.
namespace BloodLegacy
{
constexpr int weapon(int id)
{
    // The seven dual Tesla animations were added before the napalm gun.
    // Use this installation's corresponding single Tesla poses.
    constexpr int single[] = {74, 75, 77, 78, 79, 80, 81};
    return id < 82 ? id : id < 89 ? single[id - 82] : id - 7;
}

// Weapon state and ammo belong to the simulation. All players must run
// the same clock, including when a single Tesla is drawn for two guns.
constexpr int duration(int id, int local)
{
    constexpr int dual[] = {25, 30, 40, 175, 20, 28, 20};
    if (id >= 82 && id <= 88) return dual[id - 82];
    return id == 13 && local == 15 ? 55 : local; // early spray can drop
}

constexpr int pose(int id, int elapsed, int local)
{
    if (id < 82 || id > 88 || elapsed < 0) return elapsed;
    return int((long long)elapsed * local / duration(id, local));
}

// The dual Tesla primary alternates left/right every five clock units,
// the charged shot fires once from each gun after it winds up.
constexpr int dualTrigger(int id, int start, int end)
{
    int const frame = end / 5;
    if (end < 0 || frame * 5 <= start) return 0;
    if (id == 84 && frame < 8) return 2 + frame % 2;
    if (id == 85 && (frame == 30 || frame == 31)) return 5 + frame % 2;
    return id == 86 && frame < 4 ? 1 : 0;
}

constexpr unsigned sequence(unsigned id)
{
    // Trap sequences and the original effects banks.
    if (id < 31) return id;
    if (id <= 34) return id + 101;
    if (id <= 41) return id + 102;
    if (id <= 43) return id + 4057;
    if (id <= 67) return id + 4058;

    // Actor sets were spaced 16 apart instead of 256. Some animations
    // are in separate banks, including player swimming and special deaths.
    unsigned const action = id & 255;
    if (id < 4096 || id >= 12800 || action > 18)
        return id;
    unsigned const base = (id >> 8) * 16;
    switch (base)
    {
        case 256: case 720: // cultists
            if (action == 16) return base == 256 ? 802 : 803;
            if (action == 17) return base == 256 ? 800 : 801;
            break;
        case 512: case 544: // pods
            if (action == 0) return base + 5;
            if (action == 8) return base + 6;
            break;
        case 528: case 560: // tentacles
            if (action == 5) return base + 8;
            break;
        case 656: case 672: // beast
        {
            constexpr unsigned poses[] = {0, 1, 1, 3, 4, 5, 6, 6, 8, 8, 8, 0, 9, 0};
            return action < sizeof(poses)/sizeof(poses[0]) ? 672 + poses[action] : id;
        }
        case 752: // player
        {
            constexpr unsigned poses[] = {0, 1, 2, 3, 4, 5, 8, 8, 8, 12, 13, 13, 16, 0, 14, 15, 17, 18, 19};
            return base + poses[action];
        }
    }
    return action < 16 ? base + action : id;
}
}
