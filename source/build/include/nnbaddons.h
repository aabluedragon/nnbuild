#pragma once

#include <stdint.h>
#include <string>
#include <vector>

// The public NukemNet catalogue lists ZIPs. A host may be loading a ZIP
// directly (including a PK3), or just one of the files inside it.
constexpr char NNB_ADDON_CATALOGUE[] = "https://irc.nukemnet.com:9999/addons?";
std::string NNB_AddonEscape(std::string const &text);

struct nnb_addon_t;
struct nnb_addonprogress_t
{
    int32_t done = 0, total = 0;     // total == 0 while looking up a file
    uint32_t started = 0;
};

using nnb_addoncheck_t = bool (*)(void const *, uint8_t const *, size_t);
nnb_addon_t *NNB_AddonStart(char const *game, char const *file, int32_t size, uint32_t crc, uint32_t now,
                            nnb_addoncheck_t check = nullptr, void const *context = nullptr);
// Poll from the normal network pump. 0: pending, 1: the exact requested bytes
// have been moved to 'out', -1: use the game server. No disk or game state.
int NNB_AddonPoll(nnb_addon_t *, uint32_t now, nnb_addonprogress_t &progress, std::vector<uint8_t> &out);
void NNB_AddonFree(nnb_addon_t *);

// Shared with demo playback. Never install an archive's paths or other entries.
bool NNB_AddonMember(std::vector<uint8_t> const &zip, char const *name, uint32_t size,
                     uint32_t const *crc, nnb_addoncheck_t check, void const *context, std::vector<uint8_t> &out);
