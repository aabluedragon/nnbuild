// Game datagrams between the web build and an NNBuild host, over WebTransport.
//
// A page cannot send UDP. It can open a WebTransport session, which is QUIC,
// and exchange unreliable datagrams over it; a host answers WebTransport on
// its ordinary game port (source/build/src/webnet_wt.cpp). One function is
// defined here:
//
//     nnbWebTransportConnect(host, port, certHashes, timeoutMs)
//
//   host         an IPv4 address, an IPv6 address (with or without brackets),
//                or a name
//   port         the host's UDP port
//   certHashes   an array of Uint8Array(32): the SHA-256 hashes of the
//                certificates the host may show. A host has no certificate
//                from an authority; every host shows the same built-in one
//                for today's ten-day window, and the page names it by hash
//                (webnet_wt_cert_sha256[] in webnet_certs_hashes.inc). Pass
//                the hashes of the previous, the current and the next window,
//                because the two clocks need not agree.
//   timeoutMs    how long to wait for the session to open
//
// It returns a promise for an object with
//
//     send(bytes)        sends one datagram (a Uint8Array); false once closed
//     close()            ends the session
//     onmessage          set to a function(Uint8Array), called per datagram
//     onclose            set to a function(reason), called once when the
//                        session has ended, whichever side ended it
//     closed             true once it has
//     maxDatagramSize    the largest datagram the browser will send, in bytes
//
// and rejects when the session cannot be opened in time. The page must be a
// secure context (https, or http on localhost). There are no dependencies.
//
// Sizes: the host keeps every packet to 1200 bytes and asks the browser to do
// the same, which leaves room for a datagram of at least 1100 bytes
// (WEBNET_MAX_DATAGRAM) in both directions from the moment the session opens.
// With Chrome 158 maxDatagramSize reads 1169 as soon as the promise resolves.
//
// Limits a caller should know about:
//  - Chrome refuses ports it considers unsafe (6000, 6665-6669 and so on),
//    and connections through a proxy.
//  - A page from the public internet that connects to an address on the
//    local network makes Chrome ask the player for permission first.
//  - The host's certificate is only valid around its ten-day window, by the
//    browser's clock: a browser whose date is wrong by days cannot connect.

function nnbWebTransportConnect(host, port, certHashes, timeoutMs) {
    'use strict';

    return new Promise(function (resolve, reject) {
        if (typeof WebTransport !== 'function') {
            reject(new Error('This browser has no WebTransport.'));
            return;
        }

        // An IPv6 address needs brackets in a URL. The path is not looked at by the host.
        const name = host.indexOf(':') >= 0 && host.charAt(0) !== '[' ? '[' + host + ']' : host;
        const url = 'https://' + name + ':' + port + '/nnbuild';

        let transport;
        try {
            transport = new WebTransport(url, {
                serverCertificateHashes: certHashes.map(function (hash) {
                    return { algorithm: 'sha-256', value: hash };
                }),
                // Datagrams over HTTP/2 would be carried by TCP and arrive late instead of not at all.
                requireUnreliable: true,
                congestionControl: 'low-latency',
            });
        } catch (error) {
            reject(error);
            return;
        }

        let settled = false;    // the promise has been resolved or rejected
        let closed = false;
        let onmessage = null;
        let backlog = [];       // datagrams that arrived before onmessage was set
        let writer = null;

        const connection = {
            send: function (bytes) {
                if (closed || !writer)
                    return false;
                // A copy, because the browser reads the bytes later and the
                // caller's are usually a view of the game's memory, which
                // will have changed by then.
                writer.write(bytes.slice()).catch(function () { /* the session is ending */ });
                return true;
            },
            close: function () {
                try { transport.close(); } catch (error) { /* already closed */ }
            },
            onclose: null,
            get onmessage() { return onmessage; },
            set onmessage(handler) {
                onmessage = handler;
                if (handler) {
                    const waiting = backlog;
                    backlog = [];
                    waiting.forEach(function (bytes) { handler(bytes); });
                }
            },
            get closed() { return closed; },
            get maxDatagramSize() { return transport.datagrams.maxDatagramSize; },
        };

        function finish(reason) {
            if (closed)
                return;
            closed = true;
            clearTimeout(timer);
            if (!settled) {
                settled = true;
                reject(reason instanceof Error ? reason : new Error(String(reason)));
            } else if (connection.onclose) {
                connection.onclose(reason && reason.message ? reason.message : 'closed');
            }
        }

        const timer = setTimeout(function () {
            if (settled)
                return;
            finish(new Error('The host did not answer in time.'));
            try { transport.close(); } catch (error) { /* never opened */ }
        }, timeoutMs);

        transport.closed.then(function (info) {
            finish(new Error(info && info.reason ? info.reason : 'closed'));
        }, finish);

        transport.ready.then(function () {
            if (closed)
                return;

            const datagrams = transport.datagrams;

            // The browser keeps arriving datagrams until the page reads them
            // and, by default, only one: a burst from the host would lose all
            // but the newest. Outgoing ones may wait for the network; one
            // that has waited a second is no use to the game any more.
            try {
                datagrams.incomingHighWaterMark = 2048;
                datagrams.outgoingHighWaterMark = 2048;
                datagrams.outgoingMaxAge = 1000;
            } catch (error) { /* not adjustable in this browser */ }

            // Newer browsers hand out writers with createWritable(); older ones have one fixed stream.
            let reader;
            try {
                const writable = datagrams.writable || datagrams.createWritable();
                writer = writable.getWriter();
                reader = datagrams.readable.getReader();
            } catch (error) {
                // Some browsers expose WebTransport without usable datagram
                // streams. Let the caller try WebRTC without waiting.
                finish(error);
                connection.close();
                return;
            }

            (function read() {
                reader.read().then(function (result) {
                    if (result.done)
                        return;
                    if (onmessage)
                        onmessage(result.value);
                    else if (backlog.length < 256)
                        backlog.push(result.value);
                    read();
                }, function () { /* the session ended; transport.closed reports it */ });
            })();

            settled = true;
            clearTimeout(timer);
            resolve(connection);
        }, finish);
    });
}
