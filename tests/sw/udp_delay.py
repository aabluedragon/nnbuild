#!/usr/bin/env python3
"""Relays UDP between one player and a host, holding every packet for a while.

Usage: udp_delay.py <listen port> <host port> <delay ms each way> [seconds to run]

The player connects to 127.0.0.1:<listen port>; the host sees the relay as the
player. Two copies of a game on one computer exchange packets in no time at
all, which hides mistakes in the order of things; this puts a real distance
between them. One relay serves one player (start one per player). A player
that is started again is taken as the same player when it uses the same port.
"""
import heapq, select, socket, sys, time

listen_port, host_port, delay = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]) / 1000.0
run_for = float(sys.argv[4]) if len(sys.argv) > 4 else 300.0
front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
front.bind(("127.0.0.1", listen_port))
back = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
back.bind(("127.0.0.1", 0))
host = ("127.0.0.1", host_port)
player = None
queue = []      # (due time, order, socket, data, destination)
order = 0
count = [0, 0]
end = time.monotonic() + run_for
while time.monotonic() < end:
    now = time.monotonic()
    while queue and queue[0][0] <= now:
        _, _, sock, data, dest = heapq.heappop(queue)
        try:
            sock.sendto(data, dest)
        except OSError:
            pass
    wait = min(0.05, max(0.0, queue[0][0] - now)) if queue else 0.05
    ready, _, _ = select.select([front, back], [], [], wait)
    for sock in ready:
        try:
            data, source = sock.recvfrom(65535)
        except OSError:
            continue    # the other end has gone (a killed player): keep relaying
        order += 1
        if sock is front:
            player = source
            heapq.heappush(queue, (time.monotonic() + delay, order, back, data, host))
            count[0] += 1
        elif player:
            heapq.heappush(queue, (time.monotonic() + delay, order, front, data, player))
            count[1] += 1
print(f"relayed {count[0]} packets to the host and {count[1]} to the player, {int(delay * 1000)} ms each way")
