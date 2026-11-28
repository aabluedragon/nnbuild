// Connecting to a game host from a web page over WebRTC, with no server in between.
//
// A page cannot send UDP, which is what a match is played over. It can open a
// WebRTC data channel, which carries the same kind of small datagrams. Two
// WebRTC ends normally exchange "session descriptions" through a signalling
// server before they can connect. An NNBuild host needs none: everything it
// would say in its description is fixed (the values below, shared with
// source/build/include/webnet_rtc_ids.h, and the hash of the certificate every
// host shows), except its address, which the player supplies. So this file
// writes the host's description itself and hands it to the browser, which then
// connects straight to the host's UDP port. The host's side is
// source/build/src/webnet_rtc.cpp.
//
// One function is defined, as a global:
//
//   nnbWebRtcConnect(host, port, fingerprintSha256, timeoutMs)
//
//     host                the host's address: an IPv4 or IPv6 literal ("203.0.113.5",
//                         "2001:db8::1" or "[2001:db8::1]"). A name will not do: a
//                         description may hold one, but Chromium then never uses
//                         that candidate (tried in Chromium 156), and a page has
//                         no way to look a name up itself.
//     port                its UDP port
//     fingerprintSha256   the SHA-256 of the hosts' certificate, a Uint8Array(32)
//                         (webnet_rtc_cert_sha256 in webnet_certs_hashes.inc)
//     timeoutMs           how long to try
//
//   It returns a promise. That resolves, once the channel is open, to an object
//   with
//     send(Uint8Array)    sends one datagram (at most 1100 bytes); returns false if
//                         it was dropped because the channel is closed or backed up
//     close()             ends the connection
//     onmessage           set this to a function(Uint8Array), called per datagram
//     onclose             set this to a function(), called once when the connection
//                         ends for any reason other than close()
//   and rejects with an Error if the connection fails or takes longer than
//   timeoutMs.
//
// Datagrams may be lost or arrive out of order, exactly as with UDP.

'use strict';

// These must match source/build/include/webnet_rtc_ids.h.
var NNB_RTC_ICE_UFRAG = 'nnbuild';
var NNB_RTC_ICE_PWD = 'nnbuildnnbuildnnbuildnnbuild';
var NNB_RTC_SCTP_PORT = 5000;
var NNB_RTC_CHANNEL_ID = 0;

// The browser queues what the network cannot take yet. A datagram that would
// have to wait behind this much is better lost, as it would be with UDP.
var NNB_RTC_MAX_BUFFERED = 256 * 1024;

function nnbWebRtcConnect(host, port, fingerprintSha256, timeoutMs) {
    return new Promise(function (resolve, reject) {
        var address = String(host).replace(/^\[|\]$/g, '');
        var ipv6 = address.indexOf(':') >= 0;
        var settled = false, closed = false, timer = null;
        var pc, channel;

        // What the caller gets once the channel is open.
        var connection = {
            onmessage: null,
            onclose: null,
            send: function (bytes) {
                if (closed || channel.readyState !== 'open' || channel.bufferedAmount > NNB_RTC_MAX_BUFFERED)
                    return false;
                try {
                    channel.send(bytes);
                    return true;
                } catch (error) {
                    return false;
                }
            },
            close: function () {
                finish(null);
            },
        };

        // Ends everything, once. Before the channel opened this rejects the
        // promise; after, it tells the caller (unless the caller asked for it).
        function finish(error) {
            if (closed)
                return;
            closed = true;
            clearTimeout(timer);
            try { channel.onmessage = channel.onopen = channel.onclose = channel.onerror = null; } catch (e) { /* never made */ }
            try { pc.onconnectionstatechange = null; pc.close(); } catch (e) { /* never made */ }

            if (!settled) {
                settled = true;
                reject(error || new Error('WebRTC: closed before the connection was made'));
            } else if (error && connection.onclose) {
                connection.onclose();
            }
        }

        try {
            if (!(fingerprintSha256 instanceof Uint8Array) || fingerprintSha256.length !== 32)
                throw new Error('WebRTC: the certificate hash must be 32 bytes');

            // No STUN or TURN servers: the host has a reachable address, and the
            // browser's own address shows in the packets it sends there.
            pc = new RTCPeerConnection({ iceServers: [] });

            // Both ends make channel 0 on their own ("negotiated"), so no opening
            // message is needed. Unordered and with no retransmissions, it
            // behaves like UDP: a datagram arrives once, late ones are not waited for.
            channel = pc.createDataChannel('nnbuild', {
                negotiated: true, id: NNB_RTC_CHANNEL_ID, ordered: false, maxRetransmits: 0,
            });
            channel.binaryType = 'arraybuffer';

            channel.onopen = function () {
                if (closed || settled)
                    return;
                settled = true;
                clearTimeout(timer);
                resolve(connection);
            };
            channel.onmessage = function (event) {
                if (connection.onmessage && event.data instanceof ArrayBuffer)
                    connection.onmessage(new Uint8Array(event.data));
            };
            channel.onclose = function () {
                finish(new Error('WebRTC: the host closed the connection'));
            };
            pc.onconnectionstatechange = function () {
                // "disconnected" can still recover; "failed" cannot.
                if (pc.connectionState === 'failed' || pc.connectionState === 'closed')
                    finish(new Error('WebRTC: the connection to the host was lost'));
            };

            timer = setTimeout(function () {
                finish(new Error('WebRTC: no answer from ' + address + ' port ' + port));
            }, timeoutMs);

            pc.createOffer().then(function (offer) {
                return pc.setLocalDescription(offer);
            }).then(function () {
                // Our offer names its one section ("mid"); the answer must use the same name.
                var mid = /^a=mid:(.*)$/m.exec(pc.localDescription.sdp);
                return pc.setRemoteDescription({
                    type: 'answer',
                    sdp: nnbWebRtcHostDescription(address, ipv6, port, fingerprintSha256, mid ? mid[1].trim() : '0'),
                });
            }).catch(function (error) {
                finish(error instanceof Error ? error : new Error(String(error)));
            });
        } catch (error) {
            finish(error);
        }
    });
}

// The session description a host would send if it could: one data channel
// section, answered by an "ICE lite" end (one that only answers connectivity
// checks) that waits for the browser to start the DTLS handshake, reachable at
// exactly one address.
function nnbWebRtcHostDescription(address, ipv6, port, fingerprintSha256, mid) {
    var family = ipv6 ? 'IP6' : 'IP4';
    var hash = Array.prototype.map.call(fingerprintSha256, function (byte) {
        return (byte < 16 ? '0' : '') + byte.toString(16).toUpperCase();
    }).join(':');

    return [
        'v=0',
        'o=- 1 1 IN IP4 0.0.0.0',
        's=-',
        't=0 0',
        'a=ice-lite',
        'a=group:BUNDLE ' + mid,
        'm=application ' + port + ' UDP/DTLS/SCTP webrtc-datachannel',
        'c=IN ' + family + ' ' + address,
        'a=mid:' + mid,
        'a=ice-ufrag:' + NNB_RTC_ICE_UFRAG,
        'a=ice-pwd:' + NNB_RTC_ICE_PWD,
        'a=fingerprint:sha-256 ' + hash,
        'a=setup:passive',
        'a=sctp-port:' + NNB_RTC_SCTP_PORT,
        'a=max-message-size:1200',
        'a=candidate:1 1 udp 2130706431 ' + address + ' ' + port + ' typ host',
        'a=end-of-candidates',
        '',
    ].join('\r\n');
}
