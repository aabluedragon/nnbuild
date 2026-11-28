#!/usr/bin/env python3
"""Check that today's built-in WebTransport certificate is one a browser accepts.

    python3 check_cert.py <directory of webnet_certs_data.inc>

Exits 0 when it is, 1 when it is not (and says why), 2 when it cannot tell.

A browser that is given a certificate's hash still applies a few rules to the
certificate itself (WebTransport, "custom certificate requirements"): X.509
version 3, an ECDSA P-256 key, valid now, valid for no more than 14 days.
Chrome in addition refuses one without an extensions block.
"""
import base64
import datetime
import re
import sys

from cryptography import x509
from cryptography.hazmat.primitives.asymmetric import ec

try:
    directory = sys.argv[1]
    hashes = open(directory + '/webnet_certs_hashes.inc').read()
    data = open(directory + '/webnet_certs_data.inc').read()

    base = int(re.search(r'#define WEBNET_WT_CERT_BASE (\d+)', hashes).group(1))
    period = int(re.search(r'#define WEBNET_WT_CERT_PERIOD (\d+)', hashes).group(1))
    lengths = [int(n) for n in re.search(r'webnet_wt_cert_len\[\w+\] = \{(.*?)\};', data, re.S).group(1).split(',') if n.strip()]
    text = ''.join(re.findall(r'"([A-Za-z0-9+/=]+)"', data[data.index('webnet_wt_cert_base64'):]))
    everything = base64.b64decode(text)

    now = datetime.datetime.now(datetime.timezone.utc)
    window = (int(now.timestamp()) - base) // period
    if window < 0 or window >= len(lengths):
        print('check_cert: the built-in certificates do not cover today')
        sys.exit(1)
    start = sum(lengths[:window])
    cert = x509.load_der_x509_certificate(everything[start:start + lengths[window]])
except SystemExit:
    raise
except Exception as error:
    print('check_cert: cannot read the built-in certificates: %s' % error)
    sys.exit(2)

problems = []
if cert.version != x509.Version.v3:
    problems.append('it is not X.509 version 3')
if not isinstance(cert.public_key(), ec.EllipticCurvePublicKey) or cert.public_key().curve.name != 'secp256r1':
    problems.append('its key is not ECDSA P-256')
if not cert.not_valid_before_utc <= now <= cert.not_valid_after_utc:
    problems.append('it is not valid today')
if cert.not_valid_after_utc - cert.not_valid_before_utc > datetime.timedelta(days=14):
    problems.append('it is valid for more than 14 days')
if len(cert.extensions) == 0:
    problems.append('it has no extensions, and Chrome refuses such a certificate ("certificate unknown")')

for problem in problems:
    print("check_cert: today's built-in certificate (window %d): %s" % (window, problem))
sys.exit(1 if problems else 0)
