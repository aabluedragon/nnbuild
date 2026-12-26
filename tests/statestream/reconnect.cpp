// A process can restart on its previous UDP port before the server times
// it out. The new client also starts with ENet peer 0. Exercise the actual
// loopback handshake, then let the server evict all three stale peers.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <cstring>

#define UNREFERENCED_PARAMETER(x) ((void)(x))
#define ENET_IMPLEMENTATION
#include "enet.h"

static ENetPeer *join(ENetHost *server, ENetHost *client)
{
    assert(enet_host_connect(client, &server->address, 1, 0));
    bool ready = false;
    ENetPeer *joined = nullptr;
    auto const start = enet_time_get();
    while (!ready || !joined)
    {
        assert(enet_time_get() - start < 2000);
        ENetEvent ev;
        if (enet_host_service(client, &ev, 1) > 0)
        {
            assert(ev.type == ENET_EVENT_TYPE_CONNECT);
            ready = true;
        }
        if (enet_host_service(server, &ev, 1) > 0)
        {
            assert(ev.type == ENET_EVENT_TYPE_CONNECT);
            joined = ev.peer;
        }
    }
    return joined;
}

int main()
{
    assert(enet_initialize() == 0);
    ENetAddress local{};
    char loopback[] = "127.0.0.1";
    // A previous IPv6 interface (or stack data) must not select an
    // interface when reconnecting to an IPv4 server on Windows.
    local.sin6_scope_id = 0xfffe;
    local.port = 23520;
    assert(enet_address_set_host(&local, loopback) == 0);
    assert(local.sin6_scope_id == 0 && local.port == 23520);
    local.port = 0;
    ENetHost *server = enet_host_create(&local, 5, 1, 0, 0);
    assert(server && server->address.port);
    ENetHost *client = nullptr;
    ENetPeer *connections[4]{};
    for (unsigned i = 0; i < 4; ++i)
    {
        if (client)
            enet_host_destroy(client);  // simulate an exit without a quit
        client = enet_host_create(&local, 1, 1, 0, 0);
        assert(client && client->address.port);
        local.port = client->address.port;
        client->randomSeed = 123 + i;   // even restarts within one millisecond
        connections[i] = join(server, client);
        for (unsigned j = 0; j < i; ++j)
            assert(connections[j]->outgoingSessionID != connections[i]->outgoingSessionID);
    }
    for (int i = 0; i < 3; ++i)
        enet_peer_disconnect_now(connections[i], 1);
    char reply[] = "still playing";
    auto *packet = enet_packet_create(reply, sizeof(reply), ENET_PACKET_FLAG_RELIABLE);
    assert(packet && !enet_peer_send(connections[3], 0, packet));
    enet_host_flush(server);
    ENetEvent ev;
    assert(enet_host_service(client, &ev, 2000) == 1);
    assert(ev.type == ENET_EVENT_TYPE_RECEIVE);
    assert(ev.packet->dataLength == sizeof(reply) && !memcmp(ev.packet->data, reply, sizeof(reply)));
    enet_packet_destroy(ev.packet);
    enet_host_destroy(client);
    enet_host_destroy(server);
    enet_deinitialize();
}
