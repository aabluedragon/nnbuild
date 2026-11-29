#!/usr/bin/env python3
"""Passes UDP between one player and a host and holds every packet for a while.

Usage: udp_delay.py <listen port> <host port> <delay in ms, each way> [seconds to run]

The player connects to 127.0.0.1:<listen port>. The host sees this program as
the player. A player that comes back from another port takes the place of the
one before. Two games on one computer answer each other at once, which hides
mistakes in the order of things; with this in between they do not.
"""
import heapq
import select
import socket
import sys
import time

listen_port, host_port = int(sys.argv[1]), int(sys.argv[2])
delay = int(sys.argv[3]) / 1000.0
run_for = float(sys.argv[4]) if len(sys.argv) > 4 else 300.0

front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
front.bind(("127.0.0.1", listen_port))
back = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
back.bind(("127.0.0.1", 0))
host = ("127.0.0.1", host_port)
player = None
waiting = []    # (time to send, order of arrival, socket, data, destination)
order = 0
to_host = to_player = 0
end = time.monotonic() + run_for

while time.monotonic() < end:
    now = time.monotonic()
    while waiting and waiting[0][0] <= now:
        _, _, sock, data, destination = heapq.heappop(waiting)
        try:
            sock.sendto(data, destination)
        except OSError:
            pass
    pause = min(0.05, max(0.0, waiting[0][0] - now)) if waiting else 0.05
    ready, _, _ = select.select([front, back], [], [], pause)
    for sock in ready:
        try:
            data, source = sock.recvfrom(65535)
        except OSError:     # the answer to a packet nobody took
            continue
        order += 1
        if sock is front:
            player = source
            heapq.heappush(waiting, (time.monotonic() + delay, order, back, data, host))
            to_host += 1
        elif player:
            heapq.heappush(waiting, (time.monotonic() + delay, order, front, data, player))
            to_player += 1

print("passed %d packets to the host and %d to the player, %d ms each way" % (to_host, to_player, int(delay * 1000)))
