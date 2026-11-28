#!/usr/bin/env python3
"""Checks webnet_rtc.cpp end to end with the OpenSSL command-line client as the DTLS end.

    python3 dtls_check.py <host> <udp port> <expected certificate SHA-256, hex>
                          [--openssl <program>] [--inject N] [--seed S]

This is not a browser. It is a second, independent DTLS implementation, and with
it everything a browser's connection goes through can be driven from a script:
a STUN request opens the way, `openssl s_client` then makes a real DTLS 1.2
handshake from the same UDP port, and SCTP packets written to its input travel
to the host inside DTLS records, the answers coming back on its output.

Checks: the handshake and what it negotiates; that the certificate is the
built-in one; a ClientHello that arrives in pieces; a full SCTP set-up and
echoes up to the largest datagram through DTLS; that datagrams forged with the
peer's own address (nonsense, replays, bent copies of real packets) do not end
an open connection; and how the host sees both kinds of goodbye. The echo host
is a normal build (no --plain).

Prints one line per check ("ok" or "FAIL") and ends with a line starting
"dtls_check:".
"""
import hashlib
import os
import random
import select
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time

sys.dont_write_bytecode = True                                   # no __pycache__ in the source tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # python3 -I leaves it out
import fuzz                                                      # noqa: E402
import sctp_check as sctp                                        # noqa: E402

results = {'ok': 0, 'failed': 0}


def check(ok, name, detail=''):
    results['ok' if ok else 'failed'] += 1
    print('%s  %s%s' % ('ok  ' if ok else 'FAIL', name, ': ' + str(detail) if detail != '' else ''), flush=True)
    return ok


def open_the_way(host):
    """Sends the STUN request a browser would and gives back the UDP port it came from.
    The host now knows that address; the socket is closed so OpenSSL can use the port."""
    peer = sctp.Peer(host)
    answered = peer.stun()
    port = peer.address[1]
    peer.sock.close()
    return port if answered else 0


def client(openssl, host, port, extra, **pipes):
    return subprocess.Popen([openssl, 's_client', '-dtls1_2', '-connect', '%s:%d' % host,
                             '-bind', '127.0.0.1:%d' % port] + extra, **pipes)


def handshake_only(openssl, host, extra):
    """Connects, lets OpenSSL print what was negotiated, and closes (end of input makes it
    send DTLS's goodbye). Returns OpenSSL's output."""
    port = open_the_way(host)
    if not port:
        return ''
    p = client(openssl, host, port, extra, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        return p.communicate(timeout=15)[0].decode('latin-1')
    except subprocess.TimeoutExpired:
        p.kill()
        return p.communicate()[0].decode('latin-1') + '\n(timed out)'


def certificate_sha256(output):
    """SHA-256 of the certificate OpenSSL printed (as PEM), in hex."""
    begin, end = output.find('-----BEGIN CERTIFICATE-----'), output.find('-----END CERTIFICATE-----')
    if begin < 0 or end < 0:
        return ''
    import base64
    der = base64.b64decode(''.join(output[begin:end].splitlines()[1:]))
    return hashlib.sha256(der).hexdigest()


class Relay(threading.Thread):
    """Stands between OpenSSL and the host: OpenSSL talks to one socket here, and what it
    sends goes on to the host from another, which is the address the host knows the peer
    by. That lets this script add datagrams of its own from that very address, as someone
    forging the player's address could, and keeps what the client really sent for replay."""

    def __init__(self, host):
        super().__init__(daemon=True)
        self.host = host
        self.outer = sctp.Peer(host)                     # towards the host; sends the STUN request
        self.inner = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.inner.bind(('127.0.0.1', 0))                # OpenSSL connects here
        self.port = self.inner.getsockname()[1]
        self.client = None
        self.from_client = []
        self.running = True
        self.opened = self.outer.stun()

    def run(self):
        while self.running:
            for sock in select.select([self.inner, self.outer.sock], [], [], 0.05)[0]:
                try:
                    data, sender = sock.recvfrom(4096)
                except OSError:
                    continue
                if sock is self.inner:
                    self.client = sender
                    self.from_client.append(data)
                    self.outer.sock.sendto(data, self.host)
                elif self.client:
                    self.inner.sendto(data, self.client)

    def inject(self, data):
        self.outer.sock.sendto(data, self.host)


class Tunnel:
    """SCTP through OpenSSL: each write to its input becomes one DTLS record, and what
    the host sends comes out of its output as a stream of SCTP packets."""

    def __init__(self, openssl, host):
        self.relay = Relay(host)
        self.port = self.relay.port if self.relay.opened else 0
        self.relay.start()
        # -quiet: nothing but the data on its output, and the input is sent as it
        # is (no command letters, no stopping at end of input).
        self.process = subprocess.Popen([openssl, 's_client', '-dtls1_2', '-connect', '127.0.0.1:%d' % self.relay.port,
                                         '-quiet', '-nocommands', '-mtu', '1400'],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        self.buffer = b''
        self.tag = int.from_bytes(os.urandom(4), 'big') | 1
        self.tsn = int.from_bytes(os.urandom(4), 'big')
        self.their_tag = 0

    def write(self, tag, *chunks):
        self.process.stdin.write(sctp.packet(tag, chunks))
        time.sleep(0.02)                 # so that two packets are never read, and sent, as one record

    def packets(self, timeout):
        """SCTP packets that have arrived, waiting up to `timeout` for the first."""
        out, end = [], time.time() + timeout
        fd = self.process.stdout.fileno()
        while True:
            # A packet has no length of its own. Each starts with the same eight
            # bytes (the ports and our tag) and has a checksum, so the stream is
            # cut wherever those bytes start again and the checksum fits.
            prefix = struct.pack('!HHI', 5000, 5000, self.tag)
            while self.buffer.startswith(prefix):
                cut, found = self.buffer.find(prefix, 12), None
                while found is None:
                    piece = self.buffer if cut < 0 else self.buffer[:cut]
                    if sctp.parse(piece):
                        found = piece
                    elif cut < 0:
                        break
                    else:
                        cut = self.buffer.find(prefix, cut + 1)
                if found is None:
                    break
                out.append(sctp.parse(found)[1])
                self.buffer = self.buffer[len(found):]
            wait = end - time.time()
            if out and not select.select([fd], [], [], 0.03)[0]:
                return out
            if wait <= 0 or not select.select([fd], [], [], wait)[0]:
                return out
            more = os.read(fd, 65536)
            if not more:
                return out
            self.buffer += more

    def chunks(self, timeout):
        return [c for p in self.packets(timeout) for c in p]

    def connect(self):
        init = struct.pack('!IIHHI', self.tag, 1 << 20, 16, 16, self.tsn) + struct.pack('!HH', 0xc000, 4)
        self.write(0, sctp.chunk(sctp.INIT, 0, init))
        ack = [c for c in self.chunks(3) if c[0] == sctp.INIT_ACK]
        if not ack:
            return 'no INIT-ACK through DTLS'
        body = ack[0][2]
        self.their_tag = struct.unpack('!I', body[:4])[0]
        pos, cookie = 16, None
        while pos + 4 <= len(body):
            kind, size = struct.unpack('!HH', body[pos:pos + 4])
            if kind == 7:
                cookie = body[pos + 4:pos + size]
            pos += size + (-size % 4)
        if cookie is None:
            return 'no cookie'
        self.write(self.their_tag, sctp.chunk(sctp.COOKIE_ECHO, 0, cookie))
        if not any(c[0] == sctp.COOKIE_ACK for c in self.chunks(2)):
            return 'no COOKIE-ACK'
        return None

    def echo(self, payload):
        body = struct.pack('!IHHI', self.tsn, 0, 0, 53) + payload
        self.tsn = (self.tsn + 1) & 0xffffffff
        self.write(self.their_tag, sctp.chunk(sctp.DATA, sctp.WHOLE, body))
        for kind, _, got in self.chunks(2):
            if kind == sctp.DATA:
                # Acknowledge it, as a browser would.
                self.write(self.their_tag, sctp.chunk(sctp.SACK, 0, got[:4] + struct.pack('!IHH', 1 << 20, 0, 0)))
                return got[12:]
        return None

    def close(self):
        self.relay.running = False
        try:
            self.process.stdin.close()
        except OSError:
            pass
        self.process.terminate()
        try:
            self.process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.process.kill()


def forged_datagrams(t, count, seed):
    """Forged datagrams into the open connection of tunnel `t`.

    Anyone who knows a player's address can send the host datagrams that claim to
    come from it. Without the keys they can only be nonsense, and nonsense must be
    dropped, not end the connection. (--inject 0 leaves this out, so that a host
    recording the session records nothing but what the OpenSSL client sent.)"""
    def still_echoes():
        payload = os.urandom(200)
        return t.echo(payload) == payload

    # A record from before the handshake's end (skipped as out of place), then a
    # few bytes that are not a whole record.
    t.relay.inject(bytes([22, 0xfe, 0xfd, 0, 0]) + bytes(6) + struct.pack('!H', 4) + b'\1\2\3\4' + b'stray')
    time.sleep(0.05)
    check(still_echoes(), 'a forged datagram with stray bytes after a record does not end the connection')

    rng = random.Random(seed)
    real = list(t.relay.from_client)
    kinds = {'shaped': 0, 'replayed': 0, 'bent': 0}
    survived = True
    for round_ in range(count):
        pick = rng.random()
        if pick < 0.4:
            data, kind = fuzz.dressed_up(rng), 'shaped'
        elif pick < 0.55:
            data, kind = rng.choice(real), 'replayed'            # the client's own packets, again
        else:
            data, kind = fuzz.bent(rng, rng.choice(real)), 'bent'
        t.relay.inject(data)
        kinds[kind] += 1
        if round_ % 100 == 99:
            time.sleep(0.004)
        if round_ % 1000 == 999 and not still_echoes():
            survived = False
            break
    check(survived and still_echoes(), 'the connection survives forged, replayed and bent datagrams from its own address',
          '%d sent: %d shaped like STUN, DTLS or QUIC, %d replays of the client\'s own packets, %d of those cut or changed; seed %d'
          % (sum(kinds.values()), kinds['shaped'], kinds['replayed'], kinds['bent'], seed))


def main():
    args = sys.argv[1:]
    if len(args) < 3:
        print(__doc__)
        return 2
    host = (args[0], int(args[1]))
    expected = args[2].lower()
    openssl = args[args.index('--openssl') + 1] if '--openssl' in args else 'openssl'
    injections = int(args[args.index('--inject') + 1]) if '--inject' in args else 5000
    seed = int(args[args.index('--seed') + 1]) if '--seed' in args else int(time.time())
    if not shutil.which(openssl):
        print('dtls_check: skipped (no %s program)' % openssl)
        return 3
    version = subprocess.run([openssl, 'version'], capture_output=True).stdout.decode().strip()

    # ---- The handshake ----
    out = handshake_only(openssl, host, ['-mtu', '1400'])
    check('Protocol: DTLSv1.2' in out or 'Protocol  : DTLSv1.2' in out, 'a DTLS 1.2 handshake with %s completes' % version)
    check('Cipher is ECDHE-ECDSA-AES128-GCM-SHA256' in out, 'with ECDHE-ECDSA and AES-128-GCM',
          next((line.strip() for line in out.splitlines() if 'Cipher is' in line), 'no cipher line'))
    check('Extended master secret: yes' in out, 'and the extended master secret')
    seen = certificate_sha256(out)
    check(seen == expected, 'the certificate shown is the built-in one', seen or 'none seen')

    # A ClientHello too long for one packet, as a browser's is when it offers a
    # post-quantum key share. A long list of made-up protocol names makes it so;
    # the small MTU makes OpenSSL cut it up.
    names = ','.join('nnbuild-padding-%03d-%s' % (i, 'x' * 40) for i in range(12))
    out = handshake_only(openssl, host, ['-mtu', '300', '-alpn', names])
    check('Cipher is ECDHE-ECDSA-AES128-GCM-SHA256' in out, 'a ClientHello sent in several pieces is put together',
          'the client was given an MTU of 300 and %d bytes of protocol names to offer' % len(names))

    # ---- SCTP through DTLS ----
    t = Tunnel(openssl, host)
    problem = t.connect() if t.port else 'no answer to STUN'
    if check(problem is None, 'SCTP is set up through DTLS', problem or ''):
        sizes, intact = (1, 2, 100, 999, 1100), 0
        for size in sizes:
            payload = os.urandom(size)
            intact += t.echo(payload) == payload
        check(intact == len(sizes), 'datagrams of 1 to 1100 bytes are echoed intact through DTLS', '%d of %d' % (intact, len(sizes)))
        many, intact = 100, 0
        for _ in range(many):
            payload = os.urandom(1 + int.from_bytes(os.urandom(2), 'big') % 1100)
            intact += t.echo(payload) == payload
        check(intact == many, '%d more of random sizes' % many, '%d of %d' % (intact, many))

        if injections:
            forged_datagrams(t, injections, seed)

        t.write(t.their_tag, sctp.chunk(sctp.ABORT, 0, b''))
        payload = os.urandom(10)
        check(t.echo(payload) is None, 'after ABORT nothing more is echoed')
    t.close()

    if results['failed']:
        print('dtls_check: %d of %d checks FAILED' % (results['failed'], results['ok'] + results['failed']))
        return 1
    print('dtls_check: all passed (%d checks, client: %s)' % (results['ok'], version))
    return 0


if __name__ == '__main__':
    sys.exit(main())
