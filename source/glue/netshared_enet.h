#pragma once
//
// NNBuild shared netcode glue that needs the engine's ENet types. Included only
// by the enet-transport games (Blood, Redneck Rampage) - NOT by Shadow Warrior, which
// uses mmulti. Include AFTER enet.h and netshared.h (both are pulled in by those games'
// engine/netcode headers before this).
//
#include "netshared.h"
#include "nnbmapfiles.h"
#include "enet_budget.h"
#include "nnblatejoin.h"

// ENet negotiates the smaller channel count. Only a new client and a new
// host have the additional channel for content replies.
static inline void NNB_EnetFileReply(ENetPeer *host, uint8_t channel, uint32_t id, uint8_t answer)
{
    if (!host || host->channelCount <= channel)
        return;
    uint8_t bytes[6];
    NNB_XferPackReply(NNB_FILE_HEADER, id, answer, bytes);
    auto *packet = enet_packet_create(bytes, sizeof(bytes), ENET_PACKET_FLAG_RELIABLE);
    if (packet && enet_peer_send(host, channel, packet) < 0)
        enet_packet_destroy(packet);
}

// A reply belongs to this connection, not a player number in the packet.
// Both ENet games allocate up to two peers per slot plus two spares.
template<int Slots, int Channel>
struct nnb_enetfiles_t
{
    nnb_filebatch_t batches[2 * Slots + 2];

    nnb_filebatch_t &forPeer(ENetPeer *peer)
    {
        return batches[peer - peer->host->peers];
    }

    bool begin(ENetPeer *peer, nnb_mapfiles_t const &files, nnb_sendfn send, char const *tag)
    {
        auto &batch = forPeer(peer);
        if (batch.replaceQueuedMap(files))
            return false;
        return batch.begin(files, send, peer, NNB_FILE_HEADER, NNB_FILE_CHUNK,
                           tag, peer->channelCount > Channel);
    }

    bool pending(ENetHost const *host) const
    {
        for (size_t i = 0; i < host->peerCount; ++i)
            if (batches[i].pending && host->peers[i].state != ENET_PEER_STATE_DISCONNECTED)
                return true;
        return false;
    }

    void poll(ENetHost *host, uint32_t reason)
    {
        auto const now = timerGetTicks();
        for (size_t i = 0; i < host->peerCount; ++i)
            if (batches[i].expired(now) && host->peers[i].state == ENET_PEER_STATE_CONNECTED)
                enet_peer_disconnect(&host->peers[i], reason);
    }

    // Consume file replies before sender-slot lookup, gameplay and relaying.
    template<typename Finish>
    bool handle(ENetEvent const &event, Finish finish)
    {
        auto &batch = forPeer(event.peer);
        if (event.type != ENET_EVENT_TYPE_RECEIVE)
        {
            batch.pending = false;
            return false;
        }
        if (event.channelID != Channel)
            return false;
        if (batch.reply(event.packet->data, (int)event.packet->dataLength))
            finish(event.peer);
        enet_packet_destroy(event.packet);
        return true;
    }
};

// A full IPv6 address can exceed 32 bytes. Keep conversion failures
// printable even when the OS leaves the destination untouched.
struct nnb_enetip_t
{
    char text[64];

    explicit nnb_enetip_t(ENetPeer *peer)
    {
        if (enet_address_get_host_ip(&peer->address, text, sizeof(text)) != 0)
            Bstrcpy(text, "?");
    }
};

// A restarted client may still own a place while its old connection waits
// to time out. Match the complete endpoint and remote ENet slot. Two
// players behind the same NAT, or using the same name, can play together.
static inline bool NNB_EnetReplaces(ENetPeer const *next, ENetPeer const *old)
{
    return old && old != next && old->host == next->host && old->connectID != next->connectID &&
           old->outgoingPeerID == next->outgoingPeerID && old->address.port == next->address.port &&
           !memcmp(&old->address.host, &next->address.host, sizeof(old->address.host));
}

// Both ENet games use [sender, command, transfer id, piece]. The separate
// channel is negotiated with newer peers only. Resyncs need all earlier
// player inputs to arrive first and always use the ordered game channel.
static inline void NNB_EnetSendStatePiece(ENetPeer *peer, int gameChannel, int keyChannel, bool key,
                                          uint8_t sender, uint8_t command, uint8_t id,
                                          const uint8_t *piece, int len)
{
    if (!peer || len <= 0)
        return;
    ENetPacket *const packet = enet_packet_create(nullptr, 3 + len, ENET_PACKET_FLAG_RELIABLE);
    if (!packet)
        return;
    packet->data[0] = sender;
    packet->data[1] = command;
    packet->data[2] = id;
    memcpy(packet->data + 3, piece, len);
    int const channel = key && peer->channelCount > (size_t)keyChannel ? keyChannel : gameChannel;
    if (enet_peer_send(peer, channel, packet) < 0)
        enet_packet_destroy(packet);
}

// Client NAT hole-punch: ask <masterAddr> to punch a hole toward <target> ("ip:port"),
// then fire the returned request out our own game <socket> so the master learns our real
// endpoint. enet_address_set_host (getaddrinfo) resolves IPv4 to IPv4-mapped; set_host_ip
// only parses IPv6 literals. <tag> names the game for the log line.
static inline void NNB_SendPunch(const char *masterAddr, const char *target, ENetSocket socket, const char *tag)
{
    if (!Masterserver_MakePunchReq) return;
    char msEp[128]; unsigned char pbuf[160];
    int32_t const plen = Masterserver_MakePunchReq(masterAddr, target, msEp, sizeof(msEp), pbuf, sizeof(pbuf));
    if (plen <= 0) return;
    char host[64]; Bstrncpyz(host, msEp, sizeof(host));
    char *colon = strrchr(host, ':'); int port = 0;
    if (colon) { *colon = 0; port = atoi(colon + 1); }
    ENetAddress addr; memset(&addr, 0, sizeof(addr));
    if (enet_address_set_host(&addr, host) == 0)
    {
        addr.port = (enet_uint16)port;
        ENetBuffer b; b.data = pbuf; b.dataLength = plen;
        enet_socket_send(socket, &addr, &b, 1);
        LOG_F(INFO, "%s: requested NAT punch to %s via masterserver %s", tag, target, msEp);
    }
}

// The drain of the state sent in pieces (glue/nnblatejoin.h NNB_ChunkSend) on
// enet: wait until no more than <window> bytes to <peer> wait to be
// acknowledged, keeping <host> serviced meanwhile (what it receives waits for
// the game's own packet loop). False: the connection ended, or the peer
// acknowledged nothing for 10 seconds.
static inline bool NNB_EnetDrainPeer(ENetHost *host, ENetPeer *peer, uint32_t window)
{
    uint32_t least = UINT32_MAX, progress = timerGetTicks();
    for (;;)
    {
        enet_host_service(host, NULL, 0);
        if (peer->state != ENET_PEER_STATE_CONNECTED)
            return false;
        uint32_t const pending = NNB_EnetPeerUnacked(peer);
        if (pending <= window)
            return true;
        uint32_t const now = timerGetTicks();
        if (pending < least)
        {
            least = pending;
            progress = now;
        }
        else if (now - progress > 10000)
            return false;
        enet_host_service(host, NULL, 1);
    }
}

// In a running match queue the state without blocking simulation. For a
// lockstep join also wait for space in the reliable window between pieces.
// Both paths must detect a missing peer or a failed send so the game can
// release the slot instead of waiting for a state that will never arrive.
static inline bool NNB_EnetQueueJoinState(ENetPeer *peer, int channel, uint8_t const *header, int headerSize,
                                         uint8_t const *data, int size, int chunk, uint32_t window = 0)
{
    if (!peer || !data || peer->state != ENET_PEER_STATE_CONNECTED)
        return false;
    bool queued = true;
    return NNB_ChunkSend(header, headerSize, data, size, chunk,
        [&](uint8_t const *bytes, int len) {
            ENetPacket *const packet = enet_packet_create(const_cast<uint8_t *>(bytes), len, ENET_PACKET_FLAG_RELIABLE);
            queued = packet && enet_peer_send(peer, channel, packet) == 0;
            if (packet && !queued)
                enet_packet_destroy(packet);
        },
        [&] { return queued && (!window || NNB_EnetDrainPeer(peer->host, peer, window)); });
}
