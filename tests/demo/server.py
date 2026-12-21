#!/usr/bin/env python3
"""A small web server for tests of demos that are watched while they are recorded.

  server.py <folder> <port> [--auth "Bearer x"] [--rate <KB/s>] [--delay <ms>] [--noranges]

It shows what a server of live demos has to do:

PUT <file>: the file begins again. PUT with "Content-Range: bytes <a>-<b>/*": these
bytes are added to it.

GET <file>: the file as it is, or the part of it that a Range asks for (also its last
<n> bytes, "bytes=-<n>").

GET /stream/<file>: one answer without an end. The demo's beginning, its last whole
state, all from its last INDX on, then what is added to it, and after its DONE the
same of the demo it goes on in.

--auth: PUT needs this Authorization header. --rate and --delay: of every GET.
--noranges: Range is not looked at. A line for each request goes to stdout.
"""
import argparse, os, re, struct, sys, time
from email.utils import formatdate
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

a = argparse.ArgumentParser()
a.add_argument('folder')
a.add_argument('port', type=int)
a.add_argument('--auth', default='')
a.add_argument('--rate', type=float, default=0)
a.add_argument('--delay', type=float, default=0)
a.add_argument('--noranges', action='store_true')
o = a.parse_args()
root = os.path.realpath(o.folder)

def chunks(f, at):
    """The whole chunks of a demo (source/glue/nnbdemofile.h) from <at> on: type, place, end, first bytes."""
    size = os.fstat(f.fileno()).st_size
    while at + 16 <= size:
        f.seek(at)
        kind, n, tick, crc = struct.unpack('<4sIII', f.read(16))
        if at + 16 + n > size:
            break
        yield kind, at, at + 16 + n, f.read(min(n, 18))
        at += 16 + n

def part_name(path, part):
    """NNB_DemoPartName: x.dmo, x-02.dmo, x-03.dmo..."""
    base = re.sub(r'(-\d\d+)?\.dmo$', '', path)
    return base + ('-%02d' % part if part > 1 else '') + '.dmo'

class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def path_of(self):
        p = os.path.realpath(os.path.join(root, self.path.split('?')[0].lstrip('/')))
        return p if p == root or p.startswith(root + os.sep) else None

    def head(self, status, size, extra=()):
        self.send_response(status)
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Access-Control-Allow-Headers', 'Authorization, Content-Type, Range')
        self.send_header('Access-Control-Allow-Methods', 'GET, HEAD, PUT, OPTIONS')
        self.send_header('Content-Length', str(size))
        self.send_header('Cache-Control', 'no-cache')
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()

    def do_OPTIONS(self):
        self.head(204, 0)

    def do_GET(self):
        time.sleep(o.delay / 1000)
        if self.path.startswith('/stream/'):
            return self.do_stream()
        p = self.path_of()
        if p and os.path.isdir(p):
            p = os.path.join(p, 'index.html')
        if not p or not os.path.isfile(p):
            return self.head(404, 0)
        data = open(p, 'rb').read()
        status, extra, all_ = 200, [], len(data)
        m = not o.noranges and re.match(r'bytes=(\d*)-(\d*)$', self.headers.get('Range', ''))
        if m and not m[1] and m[2]:
            m = (None, str(max(all_ - int(m[2]), 0)), '')       # (its last bytes: "bytes=-<n>")
        if m and m[1]:
            first, last = int(m[1]), int(m[2]) if m[2] else all_ - 1
            if first >= all_:
                return self.head(416, 0, [('Content-Range', 'bytes */%d' % all_)])
            data, status = data[first:last + 1], 206
            extra = [('Content-Range', 'bytes %d-%d/%d' % (first, first + len(data) - 1, all_))]
        kind = {'.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm'}
        extra.append(('Content-Type', kind.get(os.path.splitext(p)[1], 'application/octet-stream')))
        extra.append(('Last-Modified', formatdate(os.path.getmtime(p), usegmt=True)))
        self.head(status, len(data), extra)
        if self.command == 'HEAD':
            return
        if not o.rate:
            self.wfile.write(data)
            return
        step = max(1, int(o.rate * 1024 / 20))
        for i in range(0, len(data), step):
            self.wfile.write(data[i:i + step])
            time.sleep(0.05)

    do_HEAD = do_GET

    def do_stream(self):
        self.path = self.path[7:]
        p = self.path_of()
        if not p or not os.path.isfile(p):
            return self.head(404, 0)
        self.send_response(200)
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Connection', 'close')
        self.end_headers()
        self.close_connection = True
        late = True                     # (the first one is joined where it is now)
        while True:
            for wait in range(300):     # (the next map may take a while to begin)
                if os.path.isfile(p) and os.path.getsize(p) > 12:
                    break
                time.sleep(0.2)
            else:
                return
            with open(p, 'rb') as f:
                at = 0
                if late:
                    key = whole = first = None
                    for kind, place, end, data in chunks(f, 12):
                        if kind == b'INDX' and first is None:
                            first = place
                        if kind == b'TICK':
                            back, back_whole, size = struct.unpack('<III', data[6:18])
                            key, whole = place - back, (place - back_whole, place - back_whole + size)
                        if kind == b'DONE':
                            key = None  # (it is over: all of it)
                    if key and key > first:
                        for a, b in ((0, first),) + ((whole,) if whole[0] < key else ()):
                            f.seek(a)
                            self.wfile.write(f.read(b - a))
                        at = key
                late = False
                # What is there, then what is added. Its DONE says what comes behind it.
                last, next_part, sent = max(at, 12), None, at
                idle = time.time()
                while next_part is None:
                    f.seek(sent)
                    data = f.read()
                    if data:
                        self.wfile.write(data)
                        self.wfile.flush()
                        sent += len(data)
                        idle = time.time()
                    elif time.time() - idle > 600:
                        return
                    for kind, place, end, head in chunks(f, last):
                        last = end
                        if kind == b'DONE':
                            next_part = struct.unpack('<II', head[:8])[1]
                    if next_part is None:
                        time.sleep(0.2)
            if not next_part:
                return
            p = part_name(p, next_part)

    def do_PUT(self):
        data = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        if o.auth and self.headers.get('Authorization') != o.auth:
            return self.head(403, 0)
        p = self.path_of()
        if not p:
            return self.head(400, 0)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        m = re.match(r'bytes (\d+)-(\d+)/(\*|\d+)$', self.headers.get('Content-Range', ''))
        if not m:
            with open(p + '.part', 'wb') as f:
                f.write(data)
            os.replace(p + '.part', p)
            return self.head(201, 0)
        # (The same bytes may come twice: after an answer that was lost.)
        first = int(m[1])
        if not os.path.isfile(p) or os.path.getsize(p) < first or int(m[2]) - first + 1 != len(data):
            return self.head(409, 0)
        with open(p, 'r+b') as f:
            f.seek(first)
            f.write(data)
        self.head(200, 0)

    def log_message(self, form, *args):
        print('%.2f %s' % (time.time(), form % args), self.headers.get('Range', ''), flush=True)

ThreadingHTTPServer(('127.0.0.1', o.port), Handler).serve_forever()
