#!/usr/bin/env python3
"""Throws garbage and bent copies of real packets at the echo host's UDP port.

    python3 fuzz.py <host> <udp port> [<recorded.hex>] [--count N] [--seed S]

The host should be the build with address and undefined-behaviour checks
(Makefile, "asan"), started normally (DTLS on). This script only sends; whether
the host survived is for the caller to see (is it still running, did the
checkers report anything, does it still serve). Three kinds of traffic:

  1. N datagrams (default 10000) from addresses the host has never heard of:
     random bytes, and random bytes dressed up as STUN, DTLS and QUIC.
  2. The same from addresses that first sent a proper STUN request, so that the
     host has a peer for them and what looks like DTLS reaches Mbed TLS.
  3. If a recording is given (echo_host --record: one datagram per line, in
     hex, after the host's clock and the sender's port): its packets replayed
     as they are, in the wrong order, cut short, and with bits changed, again
     from addresses with a peer and without.

Ends with a line starting "fuzz: done" that says how much was sent, after a
last STUN request to see that the host still answers.
"""
import os
import random
import socket
import struct
import sys
import time

sys.dont_write_bytecode = True                                   # no __pycache__ in the source tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # python3 -I leaves it out
import sctp_check as sctp                                        # noqa: E402


def dressed_up(rng):
    """Random bytes, some of them shaped like the protocols that share the port."""
    kind = rng.random()
    size = rng.choice([0, 1, 2, 19, 20, 21, 50, 100, 300, 1200, 1500, rng.randint(0, 1500)])
    body = rng.randbytes(size)
    if kind < 0.25:
        return body
    if kind < 0.5:
        # STUN: the fixed number in place; type, length and attributes anything.
        length = len(body) if rng.random() < 0.6 else rng.getrandbits(16)
        if rng.random() < 0.6:
            length &= ~3
        kind_of = rng.choice([0x0001, 0x0001, 0x0101, 0x0111, 0x0011, rng.getrandbits(14)])
        attrs = body
        if rng.random() < 0.5:
            # A user name that starts like ours, and a signature that is not one.
            user = b'nnbuild:' + rng.randbytes(rng.choice([0, 1, 4, 60, 300]))
            attrs = struct.pack('!HH', 6, len(user)) + sctp.pad4(user) + struct.pack('!HH', 8, rng.choice([20, 20, 0, 4, 64])) + rng.randbytes(20)
            if rng.random() < 0.6:
                length = len(attrs)
        return struct.pack('!HHI', kind_of, length & 0xffff, 0x2112a442) + rng.randbytes(12) + attrs
    if kind < 0.85:
        # DTLS records: type 20-23 (or anything from 20 to 63), a version, epoch and
        # sequence number, and a length that may or may not be true.
        out = b''
        for _ in range(rng.randint(1, 3)):
            content = rng.randbytes(rng.choice([0, 1, 12, 13, 40, 200, 1100]))
            if rng.random() < 0.4:
                # A handshake message header: type, length, sequence, fragment offset and length.
                n = len(content)
                content = bytes([rng.choice([1, 1, 1, 16, 20, 11, rng.randrange(256)])]) + rng.choice([n, n, 0, 0xffffff, rng.getrandbits(24)]).to_bytes(3, 'big') \
                    + struct.pack('!H', rng.choice([0, 0, 1, 65535])) + rng.choice([0, 0, n, rng.getrandbits(24)]).to_bytes(3, 'big') \
                    + rng.choice([n, n, 0, rng.getrandbits(24)]).to_bytes(3, 'big') + content
            length = len(content) if rng.random() < 0.7 else rng.getrandbits(16)
            out += bytes([rng.choice([20, 21, 22, 22, 22, 23, rng.randint(20, 63)])]) + rng.choice([b'\xfe\xfd', b'\xfe\xff', b'\xfe\xfc', rng.randbytes(2)]) \
                + struct.pack('!H', rng.choice([0, 0, 1, 2, 65535])) + rng.randbytes(6) + struct.pack('!H', length) + content
        return out
    # QUIC-like: a long header and a full-size packet.
    return bytes([0xc0 | rng.randrange(64)]) + b'\0\0\0\1' + rng.randbytes(1195)


def bent(rng, datagram):
    """A recorded datagram as it is, cut short, lengthened, or with bits changed."""
    how = rng.random()
    if how < 0.2:
        return datagram
    out = bytearray(datagram)
    if how < 0.5:
        out = out[:rng.randint(0, len(out))]
    elif how < 0.6:
        out += rng.randbytes(rng.randint(1, 200))
    for _ in range(rng.choice([0, 1, 1, 2, 8])):
        if out:
            out[rng.randrange(len(out))] ^= 1 << rng.randrange(8)
    return bytes(out)


class Sender:
    def __init__(self, host):
        self.host = host
        self.sent = 0

    def send(self, sock, data):
        try:
            sock.sendto(data, self.host)
        except OSError:
            return                       # e.g. the host is gone: the caller will see that
        self.sent += 1
        if self.sent % 100 == 0:
            time.sleep(0.004)            # no faster than the host can take them in, or the kernel drops them unseen


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 2
    host = (args[0], int(args[1]))
    recording = args[2] if len(args) > 2 and not args[2].startswith('--') else None
    count = int(args[args.index('--count') + 1]) if '--count' in args else 10000
    seed = int(args[args.index('--seed') + 1]) if '--seed' in args else int(time.time())
    rng = random.Random(seed)
    out = Sender(host)

    recorded = []
    if recording and os.path.exists(recording):
        with open(recording) as f:
            # Each line: clock, port, hex. An empty datagram has no third field.
            # The host may still be writing the file: a last line that was cut
            # short is left out.
            for fields in (line.split() for line in f):
                if not fields:
                    continue
                try:
                    recorded.append(bytes.fromhex(fields[2]) if len(fields) > 2 else b'')
                except ValueError:
                    pass
    real_dtls = [d for d in recorded if d and 20 <= d[0] <= 63]

    # 1. Strangers.
    strangers = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(4)]
    for _ in range(count):
        out.send(rng.choice(strangers), dressed_up(rng))
    from_strangers = out.sent

    # 2 and 3. Addresses with a peer. A peer whose handshake goes wrong is closed,
    # and its name is then no longer answered, so before every few datagrams each
    # address sends a proper STUN request under a new name: if its peer is gone,
    # that makes a new one. (The answers are not read. That these datagrams got
    # as far as Mbed TLS shows in the host's log, as failed handshakes.)
    known = [sctp.Peer(host) for _ in range(6)]
    for round_ in range(count // 10):
        peer = known[round_ % len(known)]
        out.send(peer.sock, sctp.stun_request(os.urandom(3).hex().encode())[0])
        for _ in range(10):
            if real_dtls and rng.random() < 0.5:
                data = bent(rng, rng.choice(real_dtls))
            else:
                data = dressed_up(rng)
            out.send(peer.sock, data)
    to_peers = out.sent - from_strangers

    # 3, continued: whole recorded conversations, replayed from a new address.
    replays = 0
    if recorded:
        for round_ in range(60):
            peer = sctp.Peer(host)
            how = round_ % 4
            sequence = list(recorded[:400])
            if how == 1:
                rng.shuffle(sequence)
            for datagram in sequence:
                if how == 2:
                    datagram = bent(rng, datagram)
                elif how == 3 and rng.random() < 0.3:
                    out.send(peer.sock, datagram)          # twice
                out.send(peer.sock, datagram)
            replays += 1
            peer.sock.close()
    replayed = out.sent - from_strangers - to_peers

    # Does it still answer?
    time.sleep(0.2)
    last = sctp.Peer(host)
    answers = any(last.stun(timeout=0.5) for _ in range(3))

    print('fuzz: seed %d; recording: %s' % (seed, '%d datagrams (%d of them DTLS)' % (len(recorded), len(real_dtls)) if recorded else 'none'))
    print('fuzz: done: %d datagrams sent (%d from strangers, %d to peers, %d in %d replayed conversations); the host %s'
          % (out.sent, from_strangers, to_peers, replayed, replays, 'still answers STUN' if answers else 'DOES NOT ANSWER'))
    return 0 if answers else 1


if __name__ == '__main__':
    sys.exit(main())
