// The web build's one network connection: to the host of the match it joins.
//
// A web page cannot send UDP, which is what a match uses between native
// players. A host therefore also takes players over WebTransport and over a
// WebRTC data channel, both on its ordinary UDP port (source/build/include/
// webnet.h), and this file is what the program calls instead of a socket
// (source/build/src/mmulti.cpp). It is an Emscripten "JavaScript library": the
// functions here become C functions the program can call.
//
// The connections themselves are made by nnbWebTransportConnect (webnet-wt.js)
// and nnbWebRtcConnect (webnet-rtc.js). Each gives an object with send(bytes),
// close(), and onmessage / onclose to be set.
addToLibrary({
  $NNBNet: {
    link: null,        // the open connection
    state: 0,          // 0 none, 1 connecting, 2 open, 3 failed or closed
    attempt: 0,        // counts connects, so a late answer to an old one is ignored
    inbox: [],         // datagrams received and not yet read by the program (Uint8Array), oldest first
    inboxMax: 2048,
    leaving: false,    // the page has been asked to close the connection when it is left

    isAddress(host) {
      return /^\d{1,3}(\.\d{1,3}){3}$/.test(host) || host.includes(':');
    },

    close() {
      const link = NNBNet.link;
      NNBNet.link = null;
      NNBNet.state = 0;
      NNBNet.inbox.length = 0;
      NNBNet.attempt++;
      if (link) {
        link.onmessage = link.onclose = null;
        try { link.close(); } catch (e) { /* already gone */ }
      }
    },

    // A test connection: a WebSocket to a small program that passes the
    // datagrams on over UDP. It is not used for real matches.
    viaSocket(host, port, timeoutMs) {
      return new Promise((resolve, reject) => {
        const literal = host.includes(':') ? '[' + host + ']' : host;
        const socket = new WebSocket('ws://' + literal + ':' + port);
        socket.binaryType = 'arraybuffer';
        const link = {
          send: bytes => { if (socket.readyState === 1) socket.send(bytes); },
          close: () => socket.close(),
          onmessage: null, onclose: null,
        };
        const timer = setTimeout(() => { socket.close(); reject(new Error('no answer')); }, timeoutMs);
        socket.onopen = () => { clearTimeout(timer); resolve(link); };
        socket.onerror = () => { clearTimeout(timer); reject(new Error('could not connect')); };
        socket.onmessage = ev => { if (link.onmessage) link.onmessage(new Uint8Array(ev.data)); };
        socket.onclose = () => { if (link.onclose) link.onclose(); };
      });
    },

    transports(host, port, kind, rtcHash, wtHashes, timeoutMs) {
      const ways = [];
      const webTransport = () => nnbWebTransportConnect(host, port, wtHashes, timeoutMs);
      const webRtc = () => nnbWebRtcConnect(host, port, rtcHash, timeoutMs);
      const canWebTransport = typeof WebTransport === 'function' && typeof nnbWebTransportConnect === 'function' && wtHashes.length > 0;
      // WebRTC is told where to go by number; only the browser's own
      // WebTransport can look a name up (see webnet-rtc.js).
      const named = !NNBNet.isAddress(host);
      const canWebRtc = typeof RTCPeerConnection === 'function' && typeof nnbWebRtcConnect === 'function' && !named;

      if (kind === 1) { if (canWebRtc) ways.push(['WebRTC', webRtc]); }
      else if (kind === 2) { if (canWebTransport) ways.push(['WebTransport', webTransport]); }
      else if (kind === 3) ways.push(['a test bridge', () => NNBNet.viaSocket(host, port, timeoutMs)]);
      else {
        if (canWebTransport) ways.push(['WebTransport', webTransport]);
        if (canWebRtc) ways.push(['WebRTC', webRtc]);
      }
      return ways;
    },

    // WebTransport is normally quickest. Give it a head start, but don't
    // spend its entire timeout on a network that blocks QUIC. A transport
    // being open is insufficient: make sure game datagrams get through in
    // both directions. Only the first host to answer WEBNET_FRAG_HELLO
    // gets an ENet connection. These probes cannot take player slots.
    connect(ways, current, starting, ping) {
      return new Promise((resolve, reject) => {
        let next = 0, pending = 0, fallback, settled = false;
        const probes = new Set();
        const finish = (answer, error) => {
          settled = true;
          clearTimeout(fallback);
          for (const stop of probes) stop();
          if (answer) resolve(answer);
          else reject(error || new Error('No usable connection'));
        };
        const start = lastError => {
          if (settled) return;
          clearTimeout(fallback);
          if (!current()) { finish(); return; }
          if (next === ways.length) {
            if (!pending) finish(null, lastError);
            return;
          }
          const [name, open] = ways[next++];
          if (starting) starting(name);
          ++pending;
          if (next < ways.length) fallback = setTimeout(start, 1200);

          const failed = error => {
            --pending;
            start(error);
          };
          let opening;
          try { opening = open(); } catch (error) { failed(error); return; }
          opening.then(link => {
            if (settled || !current()) { link.close(); failed(); return; }
            const query = new Uint8Array(ping ? [2, 0] : [2]);
            const deadline = performance.now() + 5000;
            const stop = keep => {
              clearInterval(interval);
              probes.delete(stop);
              link.onmessage = link.onclose = null;
              if (!keep) link.close();
            };
            const probe = () => {
              if (!current() || performance.now() >= deadline) {
                stop();
                failed(new Error('No game datagrams over ' + name));
                return;
              }
              try { link.send(query); } catch (error) { stop(); failed(error); }
            };
            // Older hosts can't echo a ping number. Keep greetings a full
            // ping timeout apart so a late one won't time the next query.
            const interval = setInterval(probe, ping ? 1500 : 150);
            probes.add(stop);
            link.onclose = () => { stop(); failed(new Error(name + ' closed')); };
            link.onmessage = hello => {
              if (hello[0] !== 2 || hello.length < 2 || settled || !current()) return;
              stop(true);
              finish({ name, link, hello });
            };
            if (!settled) probe();
          }, failed);
        };
        start();
      });
    },

    open(host, port, kind, rtcHash, wtHashes) {
      NNBNet.close();
      NNBNet.state = 1;

      // Leaving the page ends the connection properly, so the host lets the
      // player go at once instead of waiting for its silence to run out.
      if (!NNBNet.leaving) {
        NNBNet.leaving = true;
        addEventListener('pagehide', () => NNBNet.close());
      }
      const attempt = NNBNet.attempt;
      if (host === 'localhost') host = '127.0.0.1';

      const ways = NNBNet.transports(host, port, kind, rtcHash, wtHashes, 8000);
      if (!ways.length && !NNBNet.isAddress(host))
        Module['nnbJoinFailure'] = "This page needs the server's IP address.";

      const current = () => attempt === NNBNet.attempt;
      const starting = name => { if (Module['nnbJoinTransport']) Module['nnbJoinTransport'](name); };
      NNBNet.connect(ways, current, starting).then(({ name, link, hello }) => {
        if (!current()) { link.close(); return; }
        NNBNet.link = link;
        NNBNet.inbox.push(hello);   // mmulti checks snapshot compatibility before ENet connects
        NNBNet.state = 2;
        let lastPoll = -Infinity;
        link.onmessage = bytes => {
          if (NNBNet.link !== link) return;
          if (NNBNet.inbox.length >= NNBNet.inboxMax) NNBNet.inbox.shift();
          NNBNet.inbox.push(bytes);
          // A throttled background tab can go longer than the server's
          // timeout without a timer callback. Service the live connection
          // in batches. Don't request pictures or wake on every packet.
          const poll = Module['nnbBrowserWait']?.['pollNetwork'];
          if (poll && document.hidden) {
            const now = performance.now();
            if (now - lastPoll >= 250) {
              lastPoll = now;
              poll();
            }
          }
        };
        link.onclose = () => {
          if (NNBNet.link !== link) return;
          NNBNet.link = null;
          NNBNet.state = 3;
          err('The connection to the host was closed.');
          if (Module['nnbLinkClosed']) Module['nnbLinkClosed']();
        };
        out('Connected to ' + host + ':' + port + ' over ' + name + '.');
      }, error => {
        if (!current()) return;
        NNBNet.state = 3;
        err('Could not connect to ' + host + ':' + port + ' (' + error.message + ')');
      });
    },
  },

  // void nnb_webnet_open(const char *host, int port, int kind, const unsigned char *rtcCertHash,
  //                      const unsigned char *wtCertHashes, int wtCertHashCount);
  nnb_webnet_open__deps: ['$NNBNet', '$UTF8ToString'],
  nnb_webnet_open__sig: 'vpiippi',
  nnb_webnet_open: (hostPtr, port, kind, rtcHashPtr, wtHashesPtr, wtHashCount) => {
    const copy = (ptr, size) => HEAPU8.slice(ptr, ptr + size);
    const wtHashes = [];
    for (let i = 0; i < wtHashCount; i++) wtHashes.push(copy(wtHashesPtr + 32 * i, 32));
    NNBNet.open(UTF8ToString(hostPtr), port, kind, copy(rtcHashPtr, 32), wtHashes);
  },

  // int nnb_webnet_state(void);   0 none, 1 connecting, 2 open, 3 failed or closed
  nnb_webnet_state__deps: ['$NNBNet'],
  nnb_webnet_state__sig: 'i',
  nnb_webnet_state: () => NNBNet.state,

  // int nnb_webnet_send(const void *data, int size);
  nnb_webnet_send__deps: ['$NNBNet'],
  nnb_webnet_send__sig: 'ipi',
  nnb_webnet_send: (ptr, size) => {
    if (!NNBNet.link) return 0;
    try { NNBNet.link.send(HEAPU8.slice(ptr, ptr + size)); } catch (e) { return 0; }
    return 1;
  },

  // int nnb_webnet_recv(void *data, int capacity);   the size of the datagram, or 0
  nnb_webnet_recv__deps: ['$NNBNet'],
  nnb_webnet_recv__sig: 'ipi',
  nnb_webnet_recv: (ptr, capacity) => {
    while (NNBNet.inbox.length) {
      const bytes = NNBNet.inbox.shift();
      if (bytes.length > capacity) continue;
      HEAPU8.set(bytes, ptr);
      return bytes.length;
    }
    return 0;
  },

  // void nnb_webnet_close(void);
  nnb_webnet_close__deps: ['$NNBNet'],
  nnb_webnet_close__sig: 'v',
  nnb_webnet_close: () => NNBNet.close(),

  // The lobby's list of matches, for the game's JOIN GAME screen. A native
  // build asks the lobby by UDP; a page asks it for the same list over HTTP
  // (the lobby's /list.json, source/nnbuild/src/masterserver.cpp). A page
  // served over https may only ask over https, where a public lobby sits
  // behind a web server on the usual port; a page served over http (a test on
  // one's own computer) asks the lobby's own port.
  $NNBLobby: { asked: 0, done: 0, text: '' },

  nnb_lobby_list_begin__deps: ['$NNBLobby', '$UTF8ToString'],
  nnb_lobby_list_begin__sig: 'vpp',
  nnb_lobby_list_begin: (lobbyPtr, gamePtr) => {
    const lobby = UTF8ToString(lobbyPtr), game = UTF8ToString(gamePtr);
    const asked = ++NNBLobby.asked;
    NNBLobby.done = 0;
    NNBLobby.text = '';

    const parts = /^(\[[^\]]+\]|[^:]+)(?::(\d+))?$/.exec(lobby) || [null, lobby, ''];
    const url = (location.protocol === 'https:' ? 'https://' + parts[1] : 'http://' + parts[1] + ':' + (parts[2] || 23519))
              + '/list.json' + (game ? '?game=' + encodeURIComponent(game) : '');

    const fail = why => {
      if (asked !== NNBLobby.asked || NNBLobby.done) return;
      NNBLobby.done = -1;
      console.warn('The lobby at ' + url + ' gave no list: ' + why);
    };
    const timer = setTimeout(() => fail('no answer'), 6000);

    // One line per match, its fields separated by tabs; the last field is the
    // match's info as key=value pairs separated by the character 31.
    const clean = value => String(value == null ? '' : value).replace(/[^\x20-\x7e]/g, '?');
    fetch(url, { cache: 'no-store' })
      .then(answer => answer.ok ? answer.json() : Promise.reject(new Error('status ' + answer.status)))
      .then(list => {
        clearTimeout(timer);
        if (asked !== NNBLobby.asked || NNBLobby.done) return;
        NNBLobby.text = (list.servers || []).map(s => [
          clean(s.address), clean(s.address6), s.players | 0, s.maxplayers | 0, clean(s.name), clean(s.map), clean(s.game),
          Object.keys(s.info || {}).map(key => clean(key) + '=' + clean(s.info[key])).join('\x1f'),
        ].join('\t')).join('\n');
        NNBLobby.done = 1;
      })
      .catch(err => { clearTimeout(timer); fail(err && err.message ? err.message : err); });
  },

  // int nnb_lobby_list_asked(void): counts the lists asked for, so the program
  // knows a new one from the same one read again.
  nnb_lobby_list_asked__deps: ['$NNBLobby'],
  nnb_lobby_list_asked__sig: 'i',
  nnb_lobby_list_asked: () => NNBLobby.asked,

  // The ping of each listed match (masterserver.h, Masterserver_Ping). A page
  // cannot send UDP, so it opens the connection its host takes on its game port
  // (WebTransport, or WebRTC when the page has no WebTransport), asks "what are
  // you?" (webnet_frag.h's HELLO, which the host answers at once) a few times,
  // keeps the best time and closes the connection. Making the connection is not
  // counted.
  $NNBPing: { gen: 0, ms: [] },

  // void nnb_lobby_ping_begin(const char *hosts, const unsigned char *rtcCertHash,
  //                           const unsigned char *wtCertHashes, int wtCertHashCount, int gen);
  // hosts: one "address:port" a line, "" for a match not to be asked.
  nnb_lobby_ping_begin__deps: ['$NNBPing', '$NNBNet', '$UTF8ToString'],
  nnb_lobby_ping_begin__sig: 'vpppii',
  nnb_lobby_ping_begin: (hostsPtr, rtcHashPtr, wtHashesPtr, wtHashCount, gen) => {
    const copy = (ptr, size) => HEAPU8.slice(ptr, ptr + size);
    const rtcHash = copy(rtcHashPtr, 32), wtHashes = [];
    for (let i = 0; i < wtHashCount; i++) wtHashes.push(copy(wtHashesPtr + 32 * i, 32));
    const hosts = UTF8ToString(hostsPtr).split('\n');
    if (hosts.length && hosts[hosts.length - 1] === '') hosts.pop();
    NNBPing.gen = gen;
    NNBPing.ms = hosts.map(h => h ? -1 : -2);

    const pingOne = async (spec, index) => {
      const m = /^\[([^\]]+)\](?::(\d+))?$/.exec(spec) || /^([^:]+)(?::(\d+))?$/.exec(spec);
      if (!m) return -2;
      let host = m[1] === 'localhost' ? '127.0.0.1' : m[1];
      const port = +(m[2] || 23513);
      const ways = NNBNet.transports(host, port, 0, rtcHash, wtHashes, 5000);
      const { link, hello } = await NNBNet.connect(ways, () => gen === NNBPing.gen, null, true);
      const numbered = hello.length >= 4;
      let best = -2;
      try {
        for (let k = 1; k <= 4 && gen === NNBPing.gen; k++) {
          const t0 = performance.now();
          const answered = await new Promise(resolve => {
            const timer = setTimeout(() => resolve(false), 1500);
            link.onmessage = bytes => {
              if (bytes[0] !== 2 || (numbered && bytes[3] !== k)) return;
              clearTimeout(timer);
              resolve(true);
            };
            link.send(new Uint8Array(numbered ? [2, k] : [2]));
          });
          if (answered) {
            const ms = Math.round(performance.now() - t0);
            if (best < 0 || ms < best) best = ms;
            if (gen === NNBPing.gen) NNBPing.ms[index] = best;
          }
        }
      } finally { link.onmessage = null; try { link.close(); } catch (e) { /* gone */ } }
      return best;
    };
    hosts.forEach((spec, i) => {
      if (!spec) return;
      pingOne(spec, i).then(ms => { if (gen === NNBPing.gen && NNBPing.ms[i] < 0) NNBPing.ms[i] = ms < 0 ? -2 : ms; },
                            () => { if (gen === NNBPing.gen && NNBPing.ms[i] < 0) NNBPing.ms[i] = -2; });
    });
  },

  // int nnb_lobby_ping_get(int index, int gen): ms, -1 asking, -2 no answer.
  nnb_lobby_ping_get__deps: ['$NNBPing'],
  nnb_lobby_ping_get__sig: 'iii',
  nnb_lobby_ping_get: (index, gen) => gen === NNBPing.gen && index < NNBPing.ms.length ? NNBPing.ms[index] : -1,

  // 0: no answer yet. 1: the list is in the buffer (possibly empty). -1: the lobby could not be asked.
  nnb_lobby_list_poll__deps: ['$NNBLobby', '$stringToUTF8'],
  nnb_lobby_list_poll__sig: 'ipi',
  nnb_lobby_list_poll: (outPtr, capacity) => {
    if (!NNBLobby.done) return 0;
    if (NNBLobby.done < 0) return -1;
    stringToUTF8(NNBLobby.text, outPtr, capacity);
    return 1;
  },
});
