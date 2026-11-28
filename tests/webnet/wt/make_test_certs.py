#!/usr/bin/env python3
"""Write a stand-in for source/build/src/webnet_certs.cpp with a certificate made now.

    python3 make_test_certs.py <output.cpp>

The test host normally shows the game's built-in certificates. This makes one
throwaway key and certificate instead, valid from yesterday for thirteen days,
so that the transport can be tested whatever state the built-in list is in
(run.sh uses it when WT_TEST_CERTS=1).

The certificate is what platform/gen-webnet-certs.py makes, plus one thing:
an extension. Chrome reads the certificate of a WebTransport server that is
named by hash with a parser that refuses a certificate without the extensions
block (quiche, CertificateView::ParseSingleCertificate), and reports it as
"certificate unknown". Which extension it is does not matter; this one is the
subject alternative name every web server certificate has.
"""
import datetime
import hashlib
import sys

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

key = ec.generate_private_key(ec.SECP256R1())
name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, 'nnbuild')])
today = datetime.datetime.now(datetime.timezone.utc).replace(hour=0, minute=0, second=0, microsecond=0)

cert = (x509.CertificateBuilder()
        .subject_name(name).issuer_name(name)
        .public_key(key.public_key())
        .serial_number(4242)
        .not_valid_before(today - datetime.timedelta(days=1))
        .not_valid_after(today + datetime.timedelta(days=12))
        .add_extension(x509.SubjectAlternativeName([x509.DNSName('nnbuild')]), critical=False)
        .sign(key, hashes.SHA256()))
der = cert.public_bytes(serialization.Encoding.DER)

raw_key = key.private_numbers().private_value.to_bytes(32, 'big')
public = key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
sec1 = key.private_bytes(serialization.Encoding.DER, serialization.PrivateFormat.TraditionalOpenSSL,
                         serialization.NoEncryption())


def c_bytes(data):
    return '\n'.join('    ' + ', '.join('0x%02x' % b for b in data[i:i + 16]) + ','
                     for i in range(0, len(data), 16))


with open(sys.argv[1], 'w') as f:
    f.write('// Written by tests/webnet/wt/make_test_certs.py: a throwaway key and certificate\n'
            '// in place of the built-in ones. Not part of the game.\n\n'
            '#include "webnet.h"\n\n')
    for label, data in (('key_raw', raw_key), ('key_public', public), ('key_sec1', sec1), ('cert', der)):
        f.write('static const unsigned char test_%s[%d] = {\n%s\n};\n\n' % (label, len(data), c_bytes(data)))
    f.write('webnet_blob webnet_key_raw(void) { return { test_key_raw, sizeof(test_key_raw) }; }\n'
            'webnet_blob webnet_key_public(void) { return { test_key_public, sizeof(test_key_public) }; }\n'
            'webnet_blob webnet_key_sec1(void) { return { test_key_sec1, sizeof(test_key_sec1) }; }\n'
            'webnet_blob webnet_cert_rtc(void) { return { nullptr, 0 }; }\n'
            'webnet_blob webnet_cert_wt(int64_t) { return { test_cert, sizeof(test_cert) }; }\n')

print('test certificate: %d bytes, SHA-256 %s' % (len(der), hashlib.sha256(der).hexdigest()))
