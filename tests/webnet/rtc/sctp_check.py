#!/usr/bin/env python3
"""Checks the SCTP and STUN code of webnet_rtc.cpp directly, then throws garbage at it.

    python3 sctp_check.py <host> <udp port> [--fuzz N] [--seed S] [--quick]

--quick leaves out the checks that have to wait for time-outs (about 35 s).

The echo host must be a test build started with --plain (see Makefile, "asan"):
SCTP then travels in plain UDP with no DTLS around it, so this script can play
the browser's SCTP end with nothing but the standard library. A real browser
on a loopback connection never loses or reorders anything and never cuts a
message up, so this is where those paths are tested: reassembly, reports of
missing chunks, FORWARD-TSN in both directions, the receive window.

Prints one line per check ("ok" or "FAIL") and ends with a line starting
"sctp_check:".
"""
import hashlib
import hmac
import os
import random
import socket
import struct
import sys
import time
import zlib

UFRAG = b'nnbuild'
PASSWORD = b'nnbuildnnbuildnnbuildnnbuild'

DATA, INIT, INIT_ACK, SACK, HEARTBEAT, HEARTBEAT_ACK, ABORT = 0, 1, 2, 3, 4, 5, 6
SHUTDOWN, SHUTDOWN_ACK, ERROR, COOKIE_ECHO, COOKIE_ACK, FORWARD_TSN = 7, 8, 9, 10, 11, 192
END, BEGIN, UNORDERED = 1, 2, 4
WHOLE = UNORDERED | BEGIN | END

CRC32C = []
for n in range(256):
    c = n
    for _ in range(8):
        c = (c >> 1) ^ (0x82f63b78 if c & 1 else 0)
    CRC32C.append(c)


def crc32c(data):
    c = 0xffffffff
    for b in data:
        c = CRC32C[(c ^ b) & 255] ^ (c >> 8)
    return c ^ 0xffffffff


def pad4(b):
    return b + b'\0' * (-len(b) % 4)


def chunk(kind, flags, body):
    return pad4(struct.pack('!BBH', kind, flags, 4 + len(body)) + body)


def packet(tag, chunks, sport=5000, dport=5000):
    """An SCTP packet with a correct checksum (which goes in lowest byte first)."""
    p = struct.pack('!HHII', sport, dport, tag, 0) + b''.join(chunks)
    return p[:8] + struct.pack('<I', crc32c(p)) + p[12:]


def parse(p):
    """(tag, [(type, flags, body)]) of a packet, or None if it is not a sound one."""
    if len(p) < 16:
        return None
    if struct.unpack('<I', p[8:12])[0] != crc32c(p[:8] + b'\0\0\0\0' + p[12:]):
        return None
    tag = struct.unpack('!I', p[4:8])[0]
    chunks, pos = [], 12
    while pos + 4 <= len(p):
        kind, flags, size = struct.unpack('!BBH', p[pos:pos + 4])
        if size < 4 or pos + size > len(p):
            return None
        chunks.append((kind, flags, p[pos + 4:pos + size]))
        pos += size + (-size % 4)
    return tag, chunks


def stun_request(their_ufrag, password=PASSWORD, ufrag=UFRAG):
    """A Binding Request as a browser sends it. Returns (message, transaction id)."""
    txid = os.urandom(12)
    user = ufrag + b':' + their_ufrag
    attrs = struct.pack('!HH', 0x0006, len(user)) + pad4(user)
    attrs += struct.pack('!HHI', 0x0024, 4, 1845501695)            # PRIORITY
    attrs += struct.pack('!HHQ', 0x802a, 8, 0x1122334455667788)    # ICE-CONTROLLING
    attrs += struct.pack('!HH', 0x0025, 0)                         # USE-CANDIDATE
    head = struct.pack('!HHI', 0x0001, len(attrs) + 24, 0x2112a442) + txid
    attrs += struct.pack('!HH', 0x0008, 20) + hmac.new(password, head + attrs, hashlib.sha1).digest()
    head = struct.pack('!HHI', 0x0001, len(attrs) + 8, 0x2112a442) + txid
    attrs += struct.pack('!HHI', 0x8028, 4, zlib.crc32(head + attrs) ^ 0x5354554e)
    return head + attrs, txid


def stun_response_ok(r, txid, address):
    """Is r a correct Binding Success for this transaction, naming `address`?"""
    if len(r) < 20 or struct.unpack('!H', r[:2])[0] != 0x0101 or r[8:20] != txid:
        return False
    if struct.unpack('!H', r[2:4])[0] + 20 != len(r):
        return False
    pos, mapped, signed, summed = 20, None, False, False
    while pos + 4 <= len(r):
        kind, size = struct.unpack('!HH', r[pos:pos + 4])
        value = r[pos + 4:pos + 4 + size]
        if kind == 0x0020 and value[1] == 1:
            port = struct.unpack('!H', value[2:4])[0] ^ 0x2112
            ip = bytes(a ^ b for a, b in zip(value[4:8], r[4:8]))
            mapped = (socket.inet_ntoa(ip), port)
        elif kind == 0x0020 and value[1] == 2:
            # IPv6: scrambled with the fixed number and the transaction id together.
            port = struct.unpack('!H', value[2:4])[0] ^ 0x2112
            ip = bytes(a ^ b for a, b in zip(value[4:20], r[4:20]))
            mapped = (socket.inet_ntop(socket.AF_INET6, ip), port)
        elif kind == 0x0008:
            head = r[:2] + struct.pack('!H', pos + 24 - 20) + r[4:20]
            signed = hmac.compare_digest(value, hmac.new(PASSWORD, head + r[20:pos], hashlib.sha1).digest())
        elif kind == 0x8028:
            head = r[:2] + struct.pack('!H', pos + 8 - 20) + r[4:20]
            summed = struct.unpack('!I', value)[0] == zlib.crc32(head + r[20:pos]) ^ 0x5354554e
        pos += 4 + size + (-size % 4)
    return mapped == tuple(address[:2]) and signed and summed


class Peer:
    """One pretend browser: a UDP socket, and on it an SCTP association with the host."""

    def __init__(self, host, window=1 << 20, family=socket.AF_INET):
        self.host = host
        self.sock = socket.socket(family, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
        self.sock.bind(('::1' if family == socket.AF_INET6 else '127.0.0.1', 0))
        self.address = self.sock.getsockname()
        self.ufrag = os.urandom(3).hex().encode()
        self.window = window
        self.tag = random.getrandbits(32) | 1
        self.tsn = random.getrandbits(32)        # our next TSN
        self.their_tag = 0
        self.their_cum = 0                       # the host's TSNs we have, in sequence
        self.auto_sack = True
        self.cookie = b''

    def raw(self, data):
        self.sock.sendto(data, self.host)

    def send(self, *chunks, tag=None):
        self.raw(packet(self.their_tag if tag is None else tag, chunks))

    def recv_raw(self, timeout):
        self.sock.settimeout(max(timeout, 0.0005))
        try:
            return self.sock.recvfrom(4096)[0]
        except socket.timeout:
            return None

    def stun(self, timeout=0.5, **how):
        request, txid = stun_request(self.ufrag, **how)
        self.raw(request)
        end = time.time() + timeout
        while time.time() < end:
            r = self.recv_raw(end - time.time())
            if r is not None and stun_response_ok(r, txid, self.address):
                return True
        return False

    def take(self, datagram):
        """The chunks of one datagram from the host. Acknowledges its DATA as a browser would."""
        parsed = parse(datagram)
        if not parsed or parsed[0] != self.tag:
            return [('bad', 0, datagram)]
        newest = None
        for kind, _, body in parsed[1]:
            if kind == DATA:
                newest = struct.unpack('!I', body[:4])[0]
        if newest is not None and self.auto_sack:
            self.their_cum = newest              # nothing is lost on the loopback
            self.send(chunk(SACK, 0, struct.pack('!IIHH', newest, self.window, 0, 0)))
        return parsed[1]

    def chunks(self, timeout):
        """Every chunk that arrives within `timeout`."""
        got, end = [], time.time() + timeout
        while time.time() < end:
            r = self.recv_raw(end - time.time())
            if r is None:
                break
            got += self.take(r)
        return got

    def wait_for(self, kind, timeout=1.0):
        """The first chunk of a type, as (flags, body, seconds until its datagram arrived), and
        everything seen until then. Returns as soon as it is there, so the time is a real one."""
        seen, start = [], time.time()
        while time.time() - start < timeout:
            r = self.recv_raw(timeout - (time.time() - start))
            if r is None:
                break
            waited = time.time() - start
            found = None
            for c in self.take(r):
                seen.append(c)
                if c[0] == kind and found is None:
                    found = (c[1], c[2], waited)
            if found:
                return found, seen
        return None, seen

    def drain(self, quiet):
        """Datagrams as they come, unread, until none has come for `quiet` seconds. For a burst:
        reading them in Python while they arrive would lose some to our own slowness."""
        got = []
        while True:
            r = self.recv_raw(quiet)
            if r is None:
                return got
            got.append(r)

    def connect(self):
        if not self.stun():
            return 'no answer to STUN'
        init = struct.pack('!IIHHI', self.tag, self.window, 16, 16, self.tsn) + struct.pack('!HH', 0xc000, 4)
        self.send(chunk(INIT, 0, init), tag=0)
        ack, _ = self.wait_for(INIT_ACK)
        if not ack:
            return 'no INIT-ACK'
        body = ack[1]
        self.their_tag, _, _, _, their_tsn = struct.unpack('!IIHHI', body[:16])
        self.their_cum = (their_tsn - 1) & 0xffffffff
        self.their_first = their_tsn
        params, pos = {}, 16
        while pos + 4 <= len(body):
            kind, size = struct.unpack('!HH', body[pos:pos + 4])
            params[kind] = body[pos + 4:pos + size]
            pos += size + (-size % 4)
        self.params = params
        if 7 not in params:
            return 'no cookie in INIT-ACK'
        self.cookie = params[7]
        self.send(chunk(COOKIE_ECHO, 0, self.cookie))
        if not self.wait_for(COOKIE_ACK)[0]:
            return 'no COOKIE-ACK'
        return None

    def data(self, payload, flags=WHOLE, ppid=53, stream=0, tsn=None):
        """A DATA chunk with the next TSN (or a given one)."""
        if tsn is None:
            tsn = self.tsn
            self.tsn = (self.tsn + 1) & 0xffffffff
        return chunk(DATA, flags, struct.pack('!IHHI', tsn, stream, 0, ppid) + payload)

    def echo(self, payload, timeout=1.0, **how):
        """Sends one message and returns what comes back as DATA: (flags, ppid, payload) or None."""
        self.send(self.data(payload, **how))
        got, _ = self.wait_for(DATA, timeout)
        if not got:
            return None
        return got[0], struct.unpack('!I', got[1][8:12])[0], got[1][12:]

    def abort(self):
        self.send(chunk(ABORT, 0, b''))


results = {'ok': 0, 'failed': 0}


def check(ok, name, detail=''):
    results['ok' if ok else 'failed'] += 1
    print('%s  %s%s' % ('ok  ' if ok else 'FAIL', name, ': ' + str(detail) if detail != '' else ''), flush=True)
    return ok


def sack_of(chunks):
    """(cumulative TSN, gap blocks, duplicates) of the last SACK among some chunks, or None."""
    for kind, _, body in reversed(chunks):
        if kind == SACK:
            cum, _, gaps, dups = struct.unpack('!IIHH', body[:12])
            blocks = [struct.unpack('!HH', body[12 + 4 * i:16 + 4 * i]) for i in range(gaps)]
            repeats = [struct.unpack('!I', body[12 + 4 * gaps + 4 * i:16 + 4 * gaps + 4 * i])[0] for i in range(dups)]
            return cum, blocks, repeats
    return None


def behaviour(host):
    # ---- STUN ----
    stranger = Peer(host)
    stranger.send(chunk(INIT, 0, struct.pack('!IIHHI', 5, 65536, 1, 1, 9)), tag=0)
    check(stranger.recv_raw(0.2) is None, 'an address that has not sent STUN gets no answer to INIT')
    check(not stranger.stun(timeout=0.2, password=b'wrongwrongwrongwrongwrong'), 'STUN with the wrong password is not answered')
    check(not stranger.stun(timeout=0.2, ufrag=b'someoneelse'), 'STUN for another user name is not answered')
    check(stranger.stun(), 'STUN with our name and password is answered correctly (address, signature, checksum)')
    check(stranger.stun(), 'a repeated STUN request is answered again')

    # ---- Setting up ----
    p = Peer(host)
    problem = p.connect()
    if not check(problem is None, 'INIT, INIT-ACK, COOKIE-ECHO, COOKIE-ACK', problem or ''):
        return
    check(0xc000 in p.params and 192 in p.params.get(0x8008, b''), 'INIT-ACK says FORWARD-TSN is supported')
    p.send(chunk(COOKIE_ECHO, 0, p.cookie))
    check(p.wait_for(COOKIE_ACK, 0.3)[0] is not None, 'a repeated COOKIE-ECHO is acknowledged again')

    forger = Peer(host)
    forger.stun()
    forger.their_tag = p.their_tag
    forger.send(chunk(COOKIE_ECHO, 0, p.cookie))
    check(forger.recv_raw(0.2) is None, "another peer's cookie is refused")
    bent = bytearray(p.cookie)
    bent[5] ^= 1
    forger.send(chunk(COOKIE_ECHO, 0, bytes(bent)))
    check(forger.recv_raw(0.2) is None, 'a changed cookie is refused')

    # ---- Echo ----
    sizes_ok = True
    for size in (1, 2, 3, 4, 5, 700, 1099, 1100):
        payload = os.urandom(size)
        got = p.echo(payload)
        sizes_ok = sizes_ok and got == (WHOLE, 53, payload)
    check(sizes_ok, 'messages of 1 to 1100 bytes come back intact, unordered, in one chunk')

    p.send(p.data(os.urandom(1101)))
    got, seen = p.wait_for(DATA, 0.2)
    check(got is None and sack_of(seen) is not None, 'a message over 1100 bytes is acknowledged but not delivered')

    payload = os.urandom(50)
    check(p.echo(payload, flags=BEGIN | END) == (WHOLE, 53, payload), 'a message sent as "ordered" is delivered too')
    got = p.echo(b'text', ppid=51)
    check(got is not None and got[2] == b'text', 'a text message is delivered')
    p.send(p.data(b'\0', ppid=57))
    got, seen = p.wait_for(DATA, 0.2)
    check(got is None and sack_of(seen) is not None, 'an empty message is acknowledged and not delivered')

    bad = bytearray(packet(p.their_tag, [p.data(b'damaged', tsn=p.tsn)]))
    bad[9] ^= 0x40
    p.raw(bytes(bad))
    check(p.chunks(0.2) == [], 'a packet with a wrong checksum is ignored')
    p.send(p.data(b'wrong tag', tsn=p.tsn), tag=p.their_tag ^ 0x10)
    check(p.chunks(0.2) == [], 'a packet with a wrong verification tag is ignored')

    # ---- Acknowledging ----
    p.send(p.data(b'\0', ppid=57))
    got, _ = p.wait_for(SACK, 0.5)
    check(got is not None and got[2] < 0.1, 'a lone packet is acknowledged shortly', '%.0f ms' % (got[2] * 1000 if got else -1))
    p.send(p.data(b'\0', ppid=57))
    p.send(p.data(b'\0', ppid=57))
    got, _ = p.wait_for(SACK, 0.5)
    check(got is not None and got[2] < 0.015, 'the second packet is acknowledged at once', '%.1f ms' % (got[2] * 1000 if got else -1))

    # ---- Missing and repeated chunks ----
    base = p.tsn
    p.tsn = (base + 1) & 0xffffffff
    p.send(p.data(b'\0', ppid=57))                       # base+1: base is missing
    got = sack_of(p.chunks(0.1))
    check(got == ((base - 1) & 0xffffffff, [(2, 2)], []), 'a missing chunk is reported at once', got)
    p.send(p.data(b'\0', ppid=57, tsn=(base + 3) & 0xffffffff))
    got = sack_of(p.chunks(0.1))
    check(got is not None and got[1] == [(2, 2), (4, 4)], 'two separate runs are reported', got)
    p.send(p.data(b'\0', ppid=57, tsn=base))
    got = sack_of(p.chunks(0.1))
    check(got is not None and got[0] == (base + 1) & 0xffffffff and got[1] == [(2, 2)], 'filling a hole moves the cumulative point', got)
    p.send(p.data(b'\0', ppid=57, tsn=base))
    got = sack_of(p.chunks(0.1))
    check(got is not None and got[2] == [base], 'a repeated chunk is reported as a duplicate', got)
    p.send(p.data(b'\0', ppid=57, tsn=(base + 2) & 0xffffffff))
    got = sack_of(p.chunks(0.1))
    check(got == ((base + 3) & 0xffffffff, [], []), 'the sequence is whole again', got)
    p.tsn = (base + 4) & 0xffffffff

    # ---- Messages in several chunks ----
    parts = [os.urandom(100), os.urandom(100), os.urandom(100)]
    p.send(p.data(parts[0], flags=UNORDERED | BEGIN))
    p.send(p.data(parts[1], flags=UNORDERED))
    p.send(p.data(parts[2], flags=UNORDERED | END))
    got, _ = p.wait_for(DATA, 0.5)
    check(got is not None and got[1][12:] == b''.join(parts), 'a message in three chunks is put together')

    base = p.tsn
    order = [(2, UNORDERED | END), (0, UNORDERED | BEGIN), (1, UNORDERED)]
    for index, flags in order:
        p.send(p.data(parts[index], flags=flags, tsn=(base + index) & 0xffffffff))
    p.tsn = (base + 3) & 0xffffffff
    got, _ = p.wait_for(DATA, 0.5)
    check(got is not None and got[1][12:] == b''.join(parts), 'and when its chunks arrive out of order')

    base = p.tsn                                         # first and last arrive, the middle never does
    p.send(p.data(parts[0], flags=UNORDERED | BEGIN, tsn=base))
    p.send(p.data(parts[2], flags=UNORDERED | END, tsn=(base + 2) & 0xffffffff))
    p.chunks(0.05)
    p.send(chunk(FORWARD_TSN, 0, struct.pack('!I', (base + 2) & 0xffffffff)))
    seen = p.chunks(0.2)
    got = sack_of(seen)
    check(got is not None and got[0] == (base + 2) & 0xffffffff and not any(c[0] == DATA for c in seen),
          'FORWARD-TSN past a missing chunk moves the cumulative point and delivers nothing', got)
    p.tsn = (base + 3) & 0xffffffff
    p.send(p.data(parts[1], flags=UNORDERED, tsn=(base + 1) & 0xffffffff))   # the middle, too late
    seen = p.chunks(0.2)
    check(not any(c[0] == DATA for c in seen), 'a chunk that arrives after it was given up is not delivered')

    base = p.tsn                                         # 4 x 600 bytes: more than a reassembled message may be
    for index in range(4):
        flags = UNORDERED | (BEGIN if index == 0 else 0) | (END if index == 3 else 0)
        p.send(p.data(os.urandom(600), flags=flags))
    seen = p.chunks(0.2)
    check(not any(c[0] == DATA for c in seen), 'a reassembled message that is too long is dropped')

    for index in range(60):                              # 60 first parts and nothing else: the store must not grow
        p.send(p.data(os.urandom(200), flags=UNORDERED | BEGIN))
    p.chunks(0.2)
    payload = os.urandom(300)
    check(p.echo(payload) == (WHOLE, 53, payload), 'the connection works after 60 unfinished messages')

    base = (p.tsn + 5000) & 0xffffffff                   # far beyond the window we are tracked in
    p.send(p.data(b'far ahead', tsn=base))
    seen = p.chunks(0.2)
    check(not any(c[0] == DATA for c in seen), 'a chunk far ahead of the sequence is not taken')
    p.send(chunk(FORWARD_TSN, 0, struct.pack('!I', base)))
    got = sack_of(p.chunks(0.2))
    check(got is not None and got[0] == base, 'FORWARD-TSN may jump any distance', got)
    p.tsn = (base + 1) & 0xffffffff
    payload = os.urandom(64)
    check(p.echo(payload) == (WHOLE, 53, payload), 'and the connection works after the jump')

    # ---- Other chunks ----
    info = struct.pack('!HH', 1, 4 + 12) + os.urandom(12)
    p.send(chunk(HEARTBEAT, 0, info))
    got, _ = p.wait_for(HEARTBEAT_ACK, 0.5)
    check(got is not None and got[1] == info, 'HEARTBEAT is answered with the same information')

    payload = os.urandom(20)
    p.send(chunk(0x81, 0, b'skip me'), p.data(payload))
    got, seen = p.wait_for(DATA, 0.5)
    check(got is not None and got[1][12:] == payload and not any(c[0] == ERROR for c in seen),
          'an unknown chunk marked "skip" is skipped silently')
    p.send(chunk(0xc1, 0, b'skip and tell'), p.data(payload))
    got, seen = p.wait_for(DATA, 0.5)
    seen += p.chunks(0.1)
    check(got is not None and any(c[0] == ERROR and c[2][:2] == b'\0\6' for c in seen),
          'an unknown chunk marked "skip and report" is reported, and the rest is read')
    stopped_at = p.tsn
    p.send(chunk(0x41, 0, b'stop and tell'), p.data(payload, tsn=stopped_at))
    seen = p.chunks(0.3)
    check(any(c[0] == ERROR for c in seen) and not any(c[0] == DATA for c in seen),
          'an unknown chunk marked "stop and report" is reported, and the rest is not read')

    p.send(p.data(b'\x03\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00x', ppid=50, stream=4))
    got, _ = p.wait_for(DATA, 0.5)
    check(got is not None and got[1][8:13] == struct.pack('!I', 50) + b'\x02' and got[1][4:6] == b'\0\4',
          'a DATA_CHANNEL_OPEN is answered with DATA_CHANNEL_ACK on its stream')
    payload = os.urandom(10)
    p.send(p.data(payload, stream=4))
    got, _ = p.wait_for(DATA, 0.5)
    check(got is not None and got[1][4:6] == b'\0\4' and got[1][12:] == payload, 'echoes go out on the stream the page uses')

    # ---- IPv6 ----
    # The host's socket takes both families; everything above came from 127.0.0.1.
    try:
        six = Peer(('::1', host[1]), family=socket.AF_INET6)
    except OSError as error:
        six = None
        print('skip  IPv6: this machine has no IPv6 loopback (%s)' % error, flush=True)
    if six is not None:
        check(six.stun(), 'STUN over IPv6 is answered, naming the IPv6 address it came from')
        problem = six.connect()
        payload = os.urandom(700)
        check(problem is None and six.echo(payload) == (WHOLE, 53, payload), 'a connection over IPv6 is set up and echoes', problem or '')
        six.abort()

    # ---- Sixteen players at once ----
    crowd = [Peer(host) for _ in range(16)]
    problems = [x.connect() for x in crowd]
    check(not any(problems), 'sixteen connections are open at once', [x for x in problems if x] or '')
    own, exchanged = True, 0
    for round_ in range(3):
        payloads = [os.urandom(60 + round_) for _ in crowd]
        for x, payload in zip(crowd, payloads):
            x.send(x.data(payload))
        for x, payload in zip(crowd, payloads):
            got, _ = x.wait_for(DATA, 1.0)
            own = own and got is not None and got[1][12:] == payload
            exchanged += 1
        for x in crowd:
            own = own and not any(c[0] == DATA for c in x.chunks(0.003))   # nothing meant for another
    check(own, "each of the sixteen gets its own echoes and no one else's", '%d datagrams' % exchanged)
    for x in crowd:
        x.abort()
        x.sock.close()

    # ---- The host's own FORWARD-TSN ----
    q = Peer(host)
    q.connect()
    q.auto_sack = False
    first = q.their_first
    for index in range(3):
        q.send(q.data(b'echo %d' % index))
    q.chunks(0.1)
    # "I have your first and third, not your second."
    q.send(chunk(SACK, 0, struct.pack('!IIHHHH', first, q.window, 1, 0, 2, 2)))
    got, _ = q.wait_for(FORWARD_TSN, 0.3)
    check(got is not None and got[1][:4] == struct.pack('!I', (first + 2) & 0xffffffff) and got[2] < 0.05,
          'told of a missing chunk, the host sends FORWARD-TSN past it at once', '%.1f ms' % (got[2] * 1000 if got else -1))
    q.send(chunk(SACK, 0, struct.pack('!IIHH', (first + 2) & 0xffffffff, q.window, 0, 0)))

    q.send(q.data(b'the last one'))                      # its echo is never acknowledged
    start = time.time()
    q.chunks(0.05)
    got, _ = q.wait_for(FORWARD_TSN, 2.5)
    waited = time.time() - start
    check(got is not None and got[1][:4] == struct.pack('!I', (first + 3) & 0xffffffff) and 0.8 < waited < 1.4,
          'an unacknowledged last chunk is given up after about a second', '%.2f s' % waited)
    got, _ = q.wait_for(FORWARD_TSN, 2.5)
    check(got is not None, 'and FORWARD-TSN is repeated while it goes unacknowledged')
    q.send(chunk(SACK, 0, struct.pack('!IIHH', (first + 3) & 0xffffffff, q.window, 0, 0)))
    got, _ = q.wait_for(FORWARD_TSN, 2.2)
    check(got is None, 'and no longer once it is acknowledged')
    q.auto_sack = True
    q.abort()

    # ---- The browser's receive window ----
    small = Peer(host, window=3000)
    small.connect()
    small.auto_sack = False
    small.send(small.data(b'NNB-BURST 40 1000'))
    arrived = [c for c in small.chunks(0.3) if c[0] == DATA]
    check(len(arrived) == 3, 'with a 3000-byte window, 3 of 40 datagrams of 1000 bytes are sent', len(arrived))
    newest = struct.unpack('!I', arrived[-1][2][:4])[0] if arrived else 0
    small.send(chunk(SACK, 0, struct.pack('!IIHH', newest, small.window, 0, 0)))
    payload = os.urandom(900)
    small.auto_sack = True
    check(small.echo(payload) == (WHOLE, 53, payload), 'and sending resumes once they are acknowledged')
    small.abort()

    wide = Peer(host)
    wide.connect()
    wide.send(wide.data(b'NNB-BURST 400 1000'))
    arrived, patterns_ok, indexes = 0, True, set()
    for datagram in wide.drain(0.5):
        for kind, _, body in wide.take(datagram):
            if kind == DATA:
                arrived += 1
                data = body[12:]
                index = struct.unpack('!I', data[1:5])[0]
                indexes.add(index)
                patterns_ok = patterns_ok and len(data) == 1000 and all(data[k] == (index * 31 + k * 7) & 255 for k in range(9, 1000))
    # What does not arrive here was lost between two sockets of this machine (our
    # receive buffer is small), not by the host: its log says how many it sent.
    check(arrived >= 360 and patterns_ok and len(indexes) == arrived,
          'a burst of 400 datagrams of 1000 bytes arrives intact, none twice', '%d of 400' % arrived)
    payload = os.urandom(100)
    check(wide.echo(payload) == (WHOLE, 53, payload), 'and the connection works after the burst')
    wide.abort()

    # ---- Ending ----
    p.abort()
    time.sleep(0.05)
    p.send(p.data(b'after the end'))
    check(p.chunks(0.2) == [], 'after ABORT the association is gone')
    check(not p.stun(timeout=0.3), "and the ended connection's STUN requests are no longer answered")
    p.ufrag = os.urandom(3).hex().encode()
    check(p.stun(), 'but a new connection from the same address is')
    problem = p.connect()
    payload = os.urandom(33)
    check(problem is None and p.echo(payload) == (WHOLE, 53, payload), 'and can be set up and used', problem or '')
    p.send(chunk(SHUTDOWN, 0, struct.pack('!I', p.their_cum)))
    got, _ = p.wait_for(SHUTDOWN_ACK, 0.5)
    check(got is not None, 'SHUTDOWN is answered with SHUTDOWN-ACK')


def timeouts(host):
    """What silence does, which takes half a minute to see. Returns a connection that is still open."""
    quiet, pinged, knocking = Peer(host), Peer(host), Peer(host)
    problems = [quiet.connect(), pinged.connect()]
    knocking.stun()                                      # asks to come in and then never sets anything up
    start = time.time()
    answered = 0
    gone_at_20 = None
    for step in range(1, 7):                             # every 5 s, as a browser checks that the host is there
        time.sleep(max(0, start + 5 * step - time.time()))
        answered += pinged.stun()
        if step == 4:
            gone_at_20 = not knocking.stun(timeout=0.3)
    time.sleep(max(0, start + 31.5 - time.time()))

    check(not any(problems) and quiet.echo(b'anyone there?', timeout=0.5) is None and not quiet.stun(timeout=0.3),
          'a connection that says nothing for 30 s is closed', 'checked after %.1f s' % (time.time() - start))
    payload = os.urandom(20)
    check(answered == 6 and pinged.echo(payload) == (WHOLE, 53, payload),
          'one that only answers the STUN checks every 5 s stays open, with no data at all', '%d of 6 checks answered' % answered)
    check(gone_at_20 is True, 'a peer that never sets up its channel is let go (seen at 20 s; the limit is 15 s)')
    return pinged


def crowding(host, keeper):
    """More peers than the host holds."""
    knockers = [Peer(host) for _ in range(40)]
    answered = sum(k.stun(timeout=0.05) for k in knockers)
    check(16 <= answered <= 32, 'the host holds at most 32 peers and turns the rest away', '%d of 40 newcomers answered' % answered)
    time.sleep(3.2)
    late = Peer(host)
    check(late.stun(), 'a peer still not set up after 3 s gives way to a newcomer when the host is full')
    payload = os.urandom(20)
    check(keeper.echo(payload) == (WHOLE, 53, payload), 'an open connection never gives way')
    for k in knockers:
        k.sock.close()
    keeper.abort()


def fuzz(host, count, seed):
    """Random and bent packets at an established association. The host must keep running and serving."""
    rng = random.Random(seed)
    made = [0]

    def fresh():
        made[0] += 1
        peer = Peer(host)
        return peer if peer.connect() is None else None

    p = fresh()
    if not check(p is not None, 'fuzz: an association to aim at'):
        return
    kinds = [DATA, INIT, INIT_ACK, SACK, HEARTBEAT, HEARTBEAT_ACK, ERROR, COOKIE_ECHO, COOKIE_ACK, FORWARD_TSN, 64, 130, 193]
    sent = ended = 0
    alive = True

    def replace(old):
        """A new association in place of the old one, which must then echo."""
        if old is not None:
            old.abort()
            old.sock.close()
        new = fresh()
        payload = os.urandom(40)
        return new if new is not None and new.echo(payload) == (WHOLE, 53, payload) else None

    for round_ in range(count):
        if round_ % 100 == 99:
            # Is the association still there? Garbage can end one properly (a chunk
            # that happens to be an ABORT or SHUTDOWN): then the rest would be fired
            # at nothing. A HEARTBEAT is answered whatever state the sequence is in.
            p.chunks(0.001)
            p.send(chunk(HEARTBEAT, 0, struct.pack('!HH', 1, 8) + b'live'))
            if p.wait_for(HEARTBEAT_ACK, 0.2)[0] is None:
                ended += 1
                p = replace(p)
        if round_ % 2000 == 1999 and p is not None:
            p = replace(p)                                # the host must go on taking new ones
        if p is None:
            alive = False
            break

        choice = rng.random()
        if choice < 0.35:
            # A sound packet of random chunks: random type, flags and content.
            parts = []
            for _ in range(rng.randint(1, 4)):
                kind = rng.choice(kinds) if rng.random() < 0.8 else rng.randrange(256)
                if kind in (ABORT, SHUTDOWN):
                    kind = DATA
                parts.append(chunk(kind, rng.randrange(256), rng.randbytes(rng.choice([0, 1, 3, 4, 8, 12, 13, 16, 20, 52, 200, rng.randint(0, 1100)]))))
            out = packet(p.their_tag if rng.random() < 0.9 else rng.getrandbits(32), parts)
        elif choice < 0.6:
            # DATA and FORWARD-TSN with TSNs near and far from where we are.
            near = (p.tsn + rng.choice([0, 1, 2, -1, -5, 7, 100, 4095, 4096, 4097, 70000, 0x7fffffff, 0x80000000, rng.getrandbits(32)])) & 0xffffffff
            if rng.random() < 0.7:
                body = struct.pack('!IHHI', near, rng.choice([0, 0, 1, 65535]), rng.getrandbits(16), rng.choice([50, 51, 53, 56, 57, 0, rng.getrandbits(32)]))
                out = packet(p.their_tag, [chunk(DATA, rng.randrange(8), body + rng.randbytes(rng.choice([0, 1, 2, 100, 1100])))])
            else:
                out = packet(p.their_tag, [chunk(FORWARD_TSN, 0, struct.pack('!I', near) + rng.randbytes(rng.choice([0, 4, 8])))])
        elif choice < 0.75:
            # SACKs that claim anything.
            cum = (p.their_cum + rng.choice([0, 1, -1, 5, 3000, rng.getrandbits(32)])) & 0xffffffff
            gaps = rng.randint(0, 20)
            body = struct.pack('!IIHH', cum, rng.choice([0, 1, 1500, 1 << 20, 0xffffffff]), gaps if rng.random() < 0.8 else rng.getrandbits(16), rng.randint(0, 5))
            body += b''.join(struct.pack('!HH', rng.getrandbits(16), rng.getrandbits(16)) for _ in range(gaps))
            out = packet(p.their_tag, [chunk(SACK, 0, body)])
        elif choice < 0.9:
            # A sound packet, then cut short or with bytes changed (some with the checksum mended).
            out = bytearray(packet(p.their_tag, [p.data(rng.randbytes(rng.randint(1, 600)), tsn=p.tsn), chunk(HEARTBEAT, 0, rng.randbytes(20))]))
            if rng.random() < 0.5:
                out = out[:rng.randint(0, len(out))]
            for _ in range(rng.randint(1, 4)):
                if len(out) > 12:
                    out[rng.randrange(12, len(out))] ^= 1 << rng.randrange(8)
            if rng.random() < 0.7 and len(out) >= 12:
                out[8:12] = struct.pack('<I', crc32c(bytes(out[:8]) + b'\0\0\0\0' + bytes(out[12:])))
            out = bytes(out)
        else:
            out = rng.randbytes(rng.choice([0, 1, 11, 12, 15, 16, 17, 100, 1200, 1500]))

        p.raw(out)
        sent += 1
        if sent % 64 == 0:
            p.chunks(0.001)                               # empty our socket; acknowledge what the host sent

    check(alive, 'fuzz: the host kept serving',
          '%d packets, seed %d, %d associations made, %d ended by the garbage itself' % (sent, seed, made[0], ended))
    if p is not None:
        p.abort()
    return sent


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 2
    host = (args[0], int(args[1]))
    count = int(args[args.index('--fuzz') + 1]) if '--fuzz' in args else 20000
    seed = int(args[args.index('--seed') + 1]) if '--seed' in args else int(time.time())
    random.seed(seed)

    behaviour(host)
    if '--quick' not in args:
        crowding(host, timeouts(host))
    sent = fuzz(host, count, seed) or 0

    # After all that, a plain connection must still work.
    last = Peer(host)
    problem = last.connect()
    payload = os.urandom(500)
    check(problem is None and last.echo(payload) == (WHOLE, 53, payload), 'a new connection works after everything', problem or '')
    last.abort()

    if results['failed']:
        print('sctp_check: %d of %d checks FAILED (seed %d)' % (results['failed'], results['ok'] + results['failed'], seed))
        return 1
    print('sctp_check: all passed (%d checks, %d fuzz packets, seed %d)' % (results['ok'], sent, seed))
    return 0


if __name__ == '__main__':
    sys.exit(main())
