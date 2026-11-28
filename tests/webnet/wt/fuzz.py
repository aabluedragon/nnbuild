#!/usr/bin/env python3
"""Throw malformed traffic at a WebTransport host and see that it survives.

    python3 fuzz.py <udp port> [capture file] [--garbage N] [--crafted N] [--seed N]

Sends to 127.0.0.1, in four parts:

 1. Garbage: datagrams of random bytes and sizes. Many are dressed up to pass
    the first glance: a QUIC "long header" with version 1 or an unknown
    version, plausible connection ID lengths, 1200 bytes or more.

 2. Replays, if a capture file is given (echo_host --capture: every datagram a
    host received from a real browser): each datagram again, whole, cut short
    and with bits flipped, from addresses the host has not seen.

 3. Crafted opening packets. The first packets of a QUIC connection are sealed
    with keys anyone can work out from the packet itself, so this opens the
    browser's own first packets from the capture, changes what is inside, and
    seals them again under a new connection ID. Unlike garbage, these get
    past the seal and reach the code that reads frames and the TLS hello.
    More packets, valid and not, follow from the same address, to reach the
    code that handles a connection that already exists.

 4. A question the host must still answer: a packet of an unknown QUIC
    version, to which a live host replies with the versions it speaks.

Exits 0 when the host answered at the end.
"""
import argparse
import os
import random
import socket
import struct
import sys
import time

from cryptography.hazmat.primitives import hashes, hmac
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

INITIAL_SALT = bytes.fromhex('38762cf7f55934b34d179ae6a4c80cadccbb7f0a')   # QUIC version 1, RFC 9001


# ---- The keys of opening packets (RFC 9001 section 5.2) -------------------------

def hkdf_extract(salt, key):
    h = hmac.HMAC(salt, hashes.SHA256())
    h.update(key)
    return h.finalize()


def hkdf_expand_label(secret, label, length):
    label = b'tls13 ' + label
    info = struct.pack('>HB', length, len(label)) + label + b'\0'
    out, block, counter = b'', b'', 1
    while len(out) < length:
        h = hmac.HMAC(secret, hashes.SHA256())
        h.update(block + info + bytes([counter]))
        block = h.finalize()
        out += block
        counter += 1
    return out[:length]


def client_initial_keys(dcid):
    secret = hkdf_expand_label(hkdf_extract(INITIAL_SALT, dcid), b'client in', 32)
    return (hkdf_expand_label(secret, b'quic key', 16), hkdf_expand_label(secret, b'quic iv', 12),
            hkdf_expand_label(secret, b'quic hp', 16))


def header_mask(hp, sample):
    encryptor = Cipher(algorithms.AES(hp), modes.ECB()).encryptor()
    return encryptor.update(sample)[:5]


def read_varint(data, at):
    length = 1 << (data[at] >> 6)
    value = data[at] & 0x3f
    for i in range(1, length):
        value = value << 8 | data[at + i]
    return value, at + length


def varint(value):
    if value < 0x40:
        return bytes([value])
    if value < 0x4000:
        return struct.pack('>H', value | 0x4000)
    return struct.pack('>I', value | 0x80000000)


def open_initial(datagram):
    """The inside of a browser's opening packet: (packet number, frames), or None."""
    try:
        if len(datagram) < 1200 or datagram[0] & 0xf0 != 0xc0 or datagram[1:5] != b'\0\0\0\1':
            return None
        at = 5
        dcid = datagram[at + 1:at + 1 + datagram[at]]
        at += 1 + len(dcid)
        at += 1 + datagram[at]                       # source connection ID
        token_length, at = read_varint(datagram, at)
        at += token_length
        length, at = read_varint(datagram, at)
        if len(dcid) < 8 or at + length > len(datagram):
            return None

        key, iv, hp = client_initial_keys(dcid)
        mask = header_mask(hp, datagram[at + 4:at + 20])
        first = datagram[0] ^ (mask[0] & 0x0f)
        pn_length = (first & 3) + 1
        pn_bytes = bytes(a ^ b for a, b in zip(datagram[at:at + pn_length], mask[1:]))
        pn = int.from_bytes(pn_bytes, 'big')
        header = bytes([first]) + datagram[1:at] + pn_bytes
        nonce = bytes(a ^ b for a, b in zip(iv, pn.to_bytes(12, 'big')))
        return pn, AESGCM(key).decrypt(nonce, datagram[at + pn_length:at + length], header)
    except Exception:
        return None


def seal_initial(dcid, scid, pn, frames):
    """An opening packet around the given frames, padded to a full datagram."""
    if len(frames) < 1162:
        frames = frames + bytes(1162 - len(frames))
    key, iv, hp = client_initial_keys(dcid)
    pn_bytes = pn.to_bytes(4, 'big')
    header = (bytes([0xc3]) + b'\0\0\0\1' + bytes([len(dcid)]) + dcid + bytes([len(scid)]) + scid + b'\0'
              + varint(4 + len(frames) + 16) + pn_bytes)
    nonce = bytes(a ^ b for a, b in zip(iv, pn.to_bytes(12, 'big')))
    sealed = AESGCM(key).encrypt(nonce, frames, header)
    mask = header_mask(hp, sealed[:16])
    protected = bytes([header[0] ^ (mask[0] & 0x0f)]) + header[1:-4] + bytes(a ^ b for a, b in zip(pn_bytes, mask[1:]))
    return protected + sealed


# ---- Sending --------------------------------------------------------------------

class Sender:
    """Sends from many source ports, so that the host sees many peers."""

    def __init__(self, port, count):
        self.target = ('127.0.0.1', port)
        self.sockets = []
        for _ in range(count):
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.setblocking(False)
            self.sockets.append(s)
        self.sent = 0
        self.answers = 0

    def send(self, data, which=None):
        s = self.sockets[which % len(self.sockets)] if which is not None else random.choice(self.sockets)
        try:
            s.sendto(data, self.target)
            self.sent += 1
        except OSError:
            pass
        # Keep our own buffers empty, and the host's from overflowing.
        if self.sent % 40 == 0:
            self.drain()
            time.sleep(0.004)

    def drain(self):
        for s in self.sockets:
            try:
                while True:
                    s.recv(2048)
                    self.answers += 1
            except OSError:
                pass


def rand_bytes(n):
    return os.urandom(n) if n else b''


def looks_like_quic(rng):
    """Random bytes behind a header that passes the host's first checks."""
    kind = rng.random()
    version = b'\0\0\0\1' if kind < 0.6 else rng.choice([b'\0\0\0\0', b'\x6b\x33\x43\xcf', rand_bytes(4)])
    first = rng.choice([0xc0, 0xc3, 0xd0, 0xe0, 0xf0, 0xff, 0xc0 | rng.randrange(64)])
    dcid = rand_bytes(rng.choice([0, 1, 7, 8, 8, 16, 20, 21, 255]))
    scid = rand_bytes(rng.choice([0, 0, 8, 20, 21, 255]))
    token = rand_bytes(rng.choice([0, 0, 0, 5, 300]))
    body = rand_bytes(rng.randrange(0, 1300))
    length = varint(rng.choice([len(body), len(body), 0, 1, 20000, 0x3fffffff]))
    packet = bytes([first]) + version + bytes([len(dcid)]) + dcid + bytes([len(scid)]) + scid + varint(len(token)) + token \
        + length + body
    if len(packet) < 1200 and rng.random() < 0.8:
        packet += rand_bytes(1200 - len(packet) + rng.randrange(0, 300))
    return packet[:1500]


def mutate(rng, data):
    data = bytearray(data)
    choice = rng.random()
    if choice < 0.35 and data:
        for _ in range(rng.randrange(1, 4)):
            data[rng.randrange(len(data))] ^= 1 << rng.randrange(8)
    elif choice < 0.55 and data:
        at = rng.randrange(len(data))
        data[at:at + rng.randrange(1, 9)] = rand_bytes(rng.randrange(1, 9))
    elif choice < 0.7:
        data = data[:rng.randrange(len(data) + 1)]
    elif choice < 0.85:
        at = rng.randrange(len(data) + 1)
        data[at:at] = rand_bytes(rng.randrange(1, 40))
    else:
        # A frame type of our choosing at the front, with random bytes for its fields.
        data[0:0] = bytes([rng.choice([0x02, 0x03, 0x06, 0x08, 0x0f, 0x10, 0x18, 0x1c, 0x1d, 0x1e, 0x30, 0x31,
                                       rng.randrange(256)])]) + rand_bytes(rng.randrange(0, 24))
    return bytes(data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('port', type=int)
    parser.add_argument('capture', nargs='?')
    parser.add_argument('--garbage', type=int, default=10000)
    parser.add_argument('--crafted', type=int, default=1500)
    parser.add_argument('--seed', type=int, default=1)
    args = parser.parse_args()

    rng = random.Random(args.seed)
    sender = Sender(args.port, 48)

    # Part 1: garbage.
    for _ in range(args.garbage):
        choice = rng.random()
        if choice < 0.45:
            sender.send(looks_like_quic(rng))
        elif choice < 0.6:
            sender.send(bytes([rng.randrange(0x40, 0x80)]) + rand_bytes(rng.randrange(0, 1400)))   # like a short packet
        else:
            sender.send(rand_bytes(rng.randrange(1, 1500)))
    garbage = sender.sent
    print('garbage: %d datagrams' % garbage)

    # Part 2: replays of real traffic.
    captured = []
    if args.capture and os.path.exists(args.capture):
        with open(args.capture, 'rb') as f:
            blob = f.read()
        at = 0
        while at + 2 <= len(blob):
            size = blob[at] << 8 | blob[at + 1]
            captured.append(blob[at + 2:at + 2 + size])
            at += 2 + size
    sample = captured[:400]
    for index, datagram in enumerate(sample):
        which = index // 8                        # a few datagrams per address, in their order
        sender.send(datagram, which)
        sender.send(datagram, which)              # and again, as a duplicate
        if datagram:
            sender.send(datagram[:rng.randrange(len(datagram))], which + 7)
            flipped = bytearray(datagram)
            for _ in range(rng.randrange(1, 4)):
                flipped[rng.randrange(len(flipped))] ^= 1 << rng.randrange(8)
            sender.send(bytes(flipped), which + 13)
    print('replays: %d datagrams from a capture of %d' % (sender.sent - garbage, len(captured)))

    # Part 3: crafted opening packets, from the browser's own where there are any.
    opened = [x for x in (open_initial(d) for d in captured[:2000]) if x]
    flights = []
    for pn, frames in opened:                     # packet number 0 starts a connection's first flight
        if pn == 0 or not flights:
            flights.append([])
        flights[-1].append((pn, frames))
    print('crafted: %d opening packets of %d connections were opened for reuse' % (len(opened), len(flights)))

    before = sender.sent
    for i in range(args.crafted):
        which = i % len(sender.sockets)
        dcid, scid = rand_bytes(rng.choice([8, 8, 12, 20])), rand_bytes(rng.choice([0, 0, 8, 20]))
        style = rng.random()

        if flights and style < 0.75:
            # A real first flight with something changed. One time in eight
            # nothing is changed: a full handshake's worth of work for the host.
            flight = rng.choice(flights)
            untouched = rng.random() < 0.125
            for pn, frames in flight:
                if not untouched and rng.random() < 0.7:
                    frames = mutate(rng, frames)
                sender.send(seal_initial(dcid, scid, pn if rng.random() < 0.9 else rng.randrange(1 << 20), frames[:1300]), which)
        elif style < 0.9:
            # Random bytes where the frames should be.
            sender.send(seal_initial(dcid, scid, 0, rand_bytes(rng.randrange(1, 1200))), which)
        else:
            # A hello made of noise: CRYPTO frame, offset 0, then a TLS handshake header.
            noise = b'\x01' + struct.pack('>I', rng.randrange(1, 600))[1:] + rand_bytes(rng.randrange(0, 600))
            sender.send(seal_initial(dcid, scid, 0, b'\x06\x00' + varint(len(noise)) + noise), which)

        # Then traffic for the connection that may now exist at that address.
        for _ in range(rng.randrange(0, 4)):
            follow = rng.random()
            if follow < 0.4:
                sender.send(bytes([rng.randrange(0x40, 0x80)]) + rand_bytes(rng.randrange(20, 1300)), which)
            elif follow < 0.7:
                sender.send(looks_like_quic(rng), which)
            else:
                sender.send(seal_initial(dcid, scid, rng.randrange(1, 100), rand_bytes(rng.randrange(1, 1200))), which)
        time.sleep(0.002)
    print('crafted: %d datagrams' % (sender.sent - before))

    # Part 4: is anybody home? Asked from a fresh address, a few times.
    time.sleep(0.5)
    sender.drain()
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.settimeout(1.0)
    alive = False
    for _ in range(5):
        question = bytes([0xc0]) + b'\x1a\x2a\x3a\x4a' + bytes([8]) + rand_bytes(8) + bytes([8]) + rand_bytes(8) + bytes(1200)
        probe.sendto(question, sender.target)
        try:
            answer = probe.recv(2048)
            if len(answer) >= 7 and answer[0] & 0x80 and answer[1:5] == b'\0\0\0\0':
                alive = True
                break
        except OSError:
            pass

    print('total: %d datagrams sent, %d answers seen, host %s' % (sender.sent, sender.answers, 'ALIVE' if alive else 'NOT ANSWERING'))
    return 0 if alive else 1


if __name__ == '__main__':
    sys.exit(main())
