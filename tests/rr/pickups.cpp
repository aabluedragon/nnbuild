// Exercise the real slot remapping without loading any game files.
#include "compat.h"
#include "build.h"
#include "namesdyn.h"
#include "global.h"

int32_t g_gameType;
int32_t PHEIGHT;
int16_t g_blimpSpawnItems[15];
int16_t WeaponPickupSprites[MAX_WEAPONS];

static bool checkEdition(int flags, char const *edition)
{
    g_gameType = GAMEFLAG_RR | flags;
    G_InitDynamicTiles();

    // Independent stock pickup tile numbers in weapon slot order. The
    // remote gives dynamite, both saw modes give a saw, and the chicken
    // launcher gives a crossbow. Slot 0 keeps its melee icon even though
    // it never drops. Vehicles and the blade have no pickup.
    int const expected[MAX_WEAPONS] = {
        3340, 21, 28, 22, flags & GAMEFLAG_SHAREWARE ? 23 : 26,
        flags & GAMEFLAG_SHAREWARE ? 26 : 23, 25, 29, 27, 24,
        26, 25, 3437, 0, 0, 0, flags & GAMEFLAG_RRRA ? 23 : 0
    };
    bool passed = true;
    for (int i = 0; i < MAX_WEAPONS; ++i)
    {
        if (WeaponPickupSprites[i] == expected[i])
            continue;
        fprintf(stderr, "%s weapon %d expected tile %d, got %d\n",
                edition, i, expected[i], WeaponPickupSprites[i]);
        passed = false;
    }
    return passed;
}

int main()
{
    // Reinitialization must also clear any edition-specific pickups.
    bool passed = checkEdition(GAMEFLAG_RRRA, "Rides Again");
    passed &= checkEdition(GAMEFLAG_SHAREWARE, "Shareware");
    passed &= checkEdition(0, "Retail");
    passed &= checkEdition(GAMEFLAG_RRRA, "Rides Again");
    return passed ? 0 : 1;
}
