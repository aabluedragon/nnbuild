// Read-only joins. A spectator has a transport peer, never a game slot.
#pragma once

#include <stdint.h>
#include <string>
#include <vector>

struct _ENetHost;
struct _ENetEvent;
struct _ENetPacket;

// All three host transports must do this BEFORE dispatching a game event.
bool NNB_SpectatorEvent(const _ENetEvent &event, int limit, bool passwordProtected = false);
void NNB_SpectatorListen(const _ENetHost *host);
void NNB_SpectatorReset();
void NNB_BroadcastPlayers(_ENetHost *host, uint8_t channel, _ENetPacket *packet);
int NNB_SpectatorCount();
static inline bool NNB_SpectatorHosting() { return NNB_SpectatorCount() != 0; }

// Called by the game's tick sequencer. No recording, player input queue,
// ready barrier or pause button is involved.
using nnb_spec_bytes = std::vector<uint8_t>;
void NNB_SpectatorCut();
void NNB_SpectatorIdle();
bool NNB_SpectatorBegin(int tick, int rate, nnb_spec_bytes const &roster, std::string const &map);
void NNB_SpectatorState(const char *game, const uint8_t *state, int32_t size);
bool NNB_SpectatorCheckDue();
void NNB_SpectatorInputs(nnb_spec_bytes const &inputs, uint32_t check);

// Start in the same game, using the player's own local files.
const char *NNB_SpectatorRequest(const char *endpoint, bool fromStartup = false);
bool NNB_SpectatorPending();
// A dedicated server can open a separate desktop client on its bound port.
// The child reads the user's settings but must not overwrite the host's
// configuration or its log when it exits.
enum class NNB_LocalClient { Inactive, Spectator, Player };
extern const char *(*g_nnbOpenLocalClient)(int port, NNB_LocalClient role);
extern void (*g_nnbPollLocalClient)();
extern NNB_LocalClient g_nnbServerClient;
const char *NNB_LocalClientLog(NNB_LocalClient role, const char *fallback = nullptr);
void NNB_RegisterLocalClientCommands();
extern char g_spectatorLabel[24];
bool NNB_SpectatorSelected();
void NNB_ToggleSpectator();
const char *NNB_SpectatorAddress(const char *path);

struct nnb_spectator_frame
{
    enum Type { Waiting = 1, World, Inputs, Round } type = Waiting;
    int rate = 0;
    uint32_t check = 0;
    std::string game, map;
    nnb_spec_bytes roster, bytes;
};

const char *NNB_SpectatorConnect(const char *endpoint, bool mmulti);
const char *NNB_SpectatorPoll();
int NNB_SpectatorQueued();
nnb_spectator_frame NNB_SpectatorNext();
void NNB_SpectatorResync();
void NNB_SpectatorClose();
