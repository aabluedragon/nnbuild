#!/usr/bin/env python3
"""Relays UDP between one player and a host, holding every packet for a while.

Usage: udp_delay.py <listen port> <host port> <delay ms each way> [seconds to run]
                    [loss percent] [jitter ms]

The player connects to 127.0.0.1:<listen port>; the host sees the relay as the
player. Two copies of a game on one computer exchange packets in no time at
all, which hides mistakes in the order of things; this puts a real distance
between them. With a loss percent, that share of the packets (each way) is
dropped; with a jitter, each packet is held up to that much longer, at
random, so that packets also arrive out of order, as on the internet.
With UDP_STALL=<every ms>:<ms> in the environment, the player's packets to
the host are held back for that long once in every such stretch, and then go
on together, as over a wireless line that stalls now and then (the host sends
ticks without the player's inputs meanwhile: its stand-ins).
UDP_RETURN_STALL uses the same format for the opposite direction, so a client
can receive a burst of authoritative ticks and a newer snapshot together.
UDP_RETURN_HOLD=<datagram number>:<ms> delays just that one datagram from
the host, counting from 1, so a later datagram can arrive before it.
UDP_BASELINE_HOLD=<ms> delays the first state stream key datagram. The host
must still be able to deliver ticks during the transfer.
UDP_KEY_STALL=<offset ms>:<duration ms> holds outgoing packets once, timed
from the first key press in UDP_KEY_LOG so it can straddle a key release.
One relay serves one player (start one per player). A player
that is started again is taken as the same player when it uses the same port.
"""
import heapq, os, random, select, socket, sys, time

listen_port, host_port, delay = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]) / 1000.0
run_for = float(sys.argv[4]) if len(sys.argv) > 4 else 300.0
loss = float(sys.argv[5]) / 100.0 if len(sys.argv) > 5 else 0.0
jitter = float(sys.argv[6]) / 1000.0 if len(sys.argv) > 6 else 0.0
rng = random.Random(listen_port)
stall_every, stall_ms = (float(v) / 1000.0 for v in (os.environ.get("UDP_STALL") or "0:0").split(":"))
return_stall = tuple(float(v) / 1000.0 for v in (os.environ.get("UDP_RETURN_STALL") or "0:0").split(":"))
hold_number, hold_ms = map(int, (os.environ.get("UDP_RETURN_HOLD") or "0:0").split(":"))
baseline_ms = int(os.environ.get("UDP_BASELINE_HOLD") or "0")
key_offset, key_duration = (float(v) / 1000 for v in (os.environ.get("UDP_KEY_STALL") or "0:0").split(":"))
key_start = None
key_held = False
stalls = 0
first_packet = None
front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
front.bind(("127.0.0.1", listen_port))
back = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
back.bind(("127.0.0.1", 0))
host = ("127.0.0.1", host_port)
player = None
queue = []      # (due time, order, socket, data, destination)
order = 0
count = [0, 0]
dropped = [0, 0]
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
        way = 0 if sock is front else 1
        if way == 0:
            player = source
        elif not player:
            continue
        received = time.monotonic()
        if first_packet is None:
            first_packet = received
        count[way] += 1
        if loss and rng.random() < loss:
            dropped[way] += 1
            continue
        due = received + delay + (rng.random() * jitter if jitter else 0.0)
        if way == 1 and baseline_ms > 0 and b"NNBK" in data:
            due += baseline_ms / 1000.0
            print(f"held baseline datagram {count[way]} for {baseline_ms} ms at {received:.6f}", flush=True)
            baseline_ms = 0
        if way == 0 and key_duration:
            if key_start is None:
                try:
                    with open(os.environ["UDP_KEY_LOG"]) as keys:
                        first = keys.readline().split()
                    if len(first) == 4 and first[0] == "K" and first[2] == "down":
                        key_start = float(first[1]) / 1000 + key_offset
                except FileNotFoundError:
                    pass
            if key_start is not None and key_start <= received < key_start + key_duration:
                due += key_start + key_duration - received
                if not key_held:
                    print("held input during scripted key stall", flush=True)
                    key_held = True
        if way == 1 and count[way] == hold_number and hold_ms > 0:
            due += hold_ms / 1000.0
            print(f"held host datagram {hold_number} ({len(data)} bytes) for {hold_ms} ms", flush=True)
        every, duration = (stall_every, stall_ms) if way == 0 else return_stall
        # Start each outage the same distance into the connection, so a
        # recovery test cannot accidentally spend its first hold joining.
        if every > 0 and received - first_packet >= every:
            into = (received - first_packet) % every
            if into < duration:
                due += duration - into
                stalls += 1
        if way == 0:
            heapq.heappush(queue, (due, order, back, data, host))
        else:
            heapq.heappush(queue, (due, order, front, data, player))
print(f"relayed {count[0]} packets to the host and {count[1]} to the player, {int(delay * 1000)} ms each way"
      f" (+ up to {int(jitter * 1000)} ms), dropped {dropped[0]} and {dropped[1]}"
      + (f"; {stalls} held back by the stalls" if stall_every or return_stall[0] else ""))
