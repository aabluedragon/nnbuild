// A test bridge: WebSocket in, UDP out. Each browser connection gets its own
// UDP socket to the game host, and each binary WebSocket message is one datagram.
//
//   node ws_udp_bridge.mjs <ws port> <udp host> <udp port> [32|64]
//
// It lets the web build's network code be tested against a native host before
// (and apart from) the real browser transports. No npm packages.
import { createServer } from 'node:http';
import { createHash } from 'node:crypto';
import { createSocket } from 'node:dgram';

const [wsPort, udpHost, udpPort, hostBits] = process.argv.slice(2);
const hostPointerSize = hostBits === '32' ? 4 : 8;   // what the bridge answers for the host (a real host answers itself)
const server = createServer((req, res) => { res.writeHead(426); res.end('WebSocket only'); });

server.on('upgrade', (req, socket) => {
    const key = req.headers['sec-websocket-key'];
    const accept = createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
    socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n' +
                 `Sec-WebSocket-Accept: ${accept}\r\n\r\n`);
    socket.setNoDelay(true);

    const udp = createSocket('udp4');
    let toHost = 0, toPage = 0;
    // The web build wraps every game datagram (webnet_frag.h): a first byte 0
    // means "whole", 1 means "a piece" (number, index, count follow). A real
    // host unwraps that in its browser transports; here the bridge does.
    const PIECE = 1095;
    let nextNumber = 0;
    const frame = payload => {
        const head = payload.length < 126 ? Buffer.from([0x82, payload.length])
                   : Buffer.from([0x82, 126, payload.length >> 8, payload.length & 255]);
        socket.write(Buffer.concat([head, payload]));
    };
    udp.on('message', msg => {
        toPage++;
        if (msg.length <= 1099) { frame(Buffer.concat([Buffer.from([0]), msg])); return; }
        const count = Math.ceil(msg.length / PIECE), number = nextNumber++ & 0xffff;
        for (let i = 0; i < count; i++)
            frame(Buffer.concat([Buffer.from([1, number & 255, number >> 8, i, count]), msg.subarray(i * PIECE, (i + 1) * PIECE)]));
    });
    const partial = new Map();
    const unwrap = payload => {
        if (payload[0] === 0) return payload.subarray(1);
        if (payload[0] !== 1 || payload.length <= 5) return null;
        const number = payload[1] | (payload[2] << 8), index = payload[3], count = payload[4];
        let entry = partial.get(number);
        if (!entry) { entry = { parts: new Array(count).fill(null), have: 0 }; partial.set(number, entry); if (partial.size > 8) partial.delete(partial.keys().next().value); }
        if (!entry.parts[index]) { entry.parts[index] = payload.subarray(5); entry.have++; }
        if (entry.have < count) return null;
        partial.delete(number);
        return Buffer.concat(entry.parts);
    };
    udp.bind(0, '127.0.0.1');

    let pending = Buffer.alloc(0);
    socket.on('data', chunk => {
        pending = Buffer.concat([pending, chunk]);
        for (;;) {
            if (pending.length < 2) return;
            const opcode = pending[0] & 15, masked = pending[1] & 128;
            let length = pending[1] & 127, offset = 2;
            if (length === 126) { if (pending.length < 4) return; length = pending.readUInt16BE(2); offset = 4; }
            else if (length === 127) { if (pending.length < 10) return; length = Number(pending.readBigUInt64BE(2)); offset = 10; }
            const maskAt = offset; if (masked) offset += 4;
            if (pending.length < offset + length) return;
            const payload = Buffer.from(pending.subarray(offset, offset + length));
            if (masked) for (let i = 0; i < length; i++) payload[i] ^= pending[maskAt + (i & 3)];
            pending = pending.subarray(offset + length);
            if (opcode === 2 && payload[0] === 2) frame(Buffer.from([2, hostPointerSize, 0]));   // "what kind of program are you?"
            else if (opcode === 2) { const game = unwrap(payload); if (game) { toHost++; udp.send(game, Number(udpPort), udpHost); } }
            else if (opcode === 8) { socket.end(); return; }
        }
    });
    const done = () => { console.log(`connection closed: ${toHost} datagrams to the host, ${toPage} to the page`); try { udp.close(); } catch { /* closed */ } };
    socket.on('close', done);
    socket.on('error', () => {});
    console.log('connection opened');
});

server.listen(Number(wsPort), '127.0.0.1', () => console.log(`bridge: ws://127.0.0.1:${wsPort} -> udp ${udpHost}:${udpPort}`));
