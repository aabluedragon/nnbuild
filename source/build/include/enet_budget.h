#pragma once

// Included after enet.h by both the mmulti and direct ENet transports.
// The long level-loading grace period is for slow clients. A player
// whose connection went completely silent before the wait began can
// instead use the normal in-game timeout. Acks, including ones for map
// downloads, and pings count even when there is no gameplay input.
static inline bool NNB_EnetBarrierSilent(ENetPeer const *peer, uint32_t waited, uint32_t timeout)
{
    if (waited < timeout || !peer || !peer->host || !peer->lastReceiveTime)
        return false;
    return ENET_TIME_DIFFERENCE(peer->host->serviceTime, peer->lastReceiveTime) >= waited;
}

// Bytes of reliable data to <peer> not acknowledged yet: in flight, and still
// waiting to go.
static inline uint32_t NNB_EnetPeerUnacked(ENetPeer const *peer)
{
    uint32_t pending = peer->reliableDataInTransit;
    for (ENetListIterator it = enet_list_begin(&peer->outgoingReliableCommands);
         it != enet_list_end(&peer->outgoingReliableCommands); it = enet_list_next(it))
        pending += ((ENetOutgoingCommand const *)it)->fragmentLength;
    return pending;
}

// ENet shares its reliable byte window between channels. Keep a quarter
// free for live inputs, control packets and retransmits while sending a key.
// Count queued bytes too: a host can pump several times before ENet flushes.
// Older peers share the ordered input lane, so also retain its small burst.
static inline int NNB_EnetKeyBudget(ENetPeer const *peer, int keyChannel, int chunk)
{
    if (!peer || peer->state != ENET_PEER_STATE_CONNECTED || chunk <= 0)
        return 0;
    uint32_t const window = (peer->packetThrottle * peer->windowSize) / ENET_PEER_PACKET_THROTTLE_SCALE;
    uint32_t const piece = (uint32_t)chunk + 9; // sender, command, transfer id, piece header
    uint32_t const limit = window * 3 / 4;
    uint32_t const pending = NNB_EnetPeerUnacked(peer);
    // At the minimum throttle ENet still sends one MTU at a time.
    // A continuous trickle of small tick packets can keep pending above
    // zero indefinitely. Allow one piece behind them, never a second.
    if (limit < piece * 2)
        return pending < piece ? 1 : 0;
    int const count = pending < limit ? (int)((limit - pending) / piece) : 0;
    return peer->channelCount <= (size_t)keyChannel && count > 4 ? 4 : count;
}
