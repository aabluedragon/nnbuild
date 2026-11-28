// Checks the HTTP/3 byte handling of the WebTransport transport
// (source/build/src/webnet_wt_h3.cpp) against known values, then feeds its
// request reader a few million malformed header blocks. Built with the
// sanitizers as well (make asan), which is where the second part earns its keep.
//
//     selftest [rounds]

#include "webnet_wt_h3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAILED: %s\n", what);
        ++failures;
    }
}

static uint32_t randomState = 0x12345678;

static uint32_t next_random(void)
{
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return randomState;
}

static void test_varints(void)
{
    // The examples of RFC 9000 appendix A.1.
    static const struct
    {
        uint64_t value;
        size_t size;
        uint8_t bytes[8];
    } cases[] = {
        { 37, 1, { 0x25 } },
        { 15293, 2, { 0x7b, 0xbd } },
        { 494878333, 4, { 0x9d, 0x7f, 0x3e, 0x7d } },
        { 151288809941952652ull, 8, { 0xc2, 0x19, 0x7c, 0x5e, 0xff, 0x14, 0xe8, 0x8c } },
    };

    for (auto const &c : cases)
    {
        uint8_t out[8];
        check(webnet_h3::put_varint(out, c.value) == c.size && !memcmp(out, c.bytes, c.size), "put_varint");

        const uint8_t *p = c.bytes;
        uint64_t value = 0;
        check(webnet_h3::get_varint(&p, c.bytes + c.size, &value) && value == c.value && p == c.bytes + c.size, "get_varint");

        p = c.bytes;
        check(!webnet_h3::get_varint(&p, c.bytes + c.size - 1, &value) && p == c.bytes, "get_varint on short input");
    }
}

// A request as a browser sends it, built by hand:
//   :method CONNECT, :scheme https, :authority (spelled out), :path /,
//   :protocol webtransport, origin (spelled out).
static size_t build_request(uint8_t *out, bool coded, const char *protocol)
{
    size_t n = 0;
    out[n++] = 0;      // relies on no earlier headers
    out[n++] = 0;
    out[n++] = 0xcf;   // table entry 15: ":method CONNECT"
    out[n++] = 0xd7;   // table entry 23: ":scheme https"
    out[n++] = 0x50;   // name from table entry 0 (":authority"), value follows
    out[n++] = 15;
    memcpy(out + n, "127.0.0.1:40123", 15);
    n += 15;
    out[n++] = 0xc1;   // table entry 1: ":path /"

    if (coded)
    {
        // ":protocol" and "webtransport", Huffman-coded.
        static const uint8_t name[] = { 0xb9, 0x5d, 0x87, 0x49, 0xc8, 0x7a, 0x3f };
        static const uint8_t value[] = { 0xf0, 0x58, 0xd3, 0x60, 0xea, 0x45, 0x67, 0xb1, 0x3f };
        out[n++] = 0x2f;   // name spelled out, coded, length 7 = the prefix's limit ...
        out[n++] = 0x00;   // ... plus nothing
        memcpy(out + n, name, sizeof(name));
        n += sizeof(name);
        out[n++] = 0x80 | sizeof(value);
        memcpy(out + n, value, sizeof(value));
        n += sizeof(value);
    }
    else
    {
        size_t const length = strlen(protocol);
        out[n++] = 0x27;   // name spelled out, plain, length 7 ...
        out[n++] = 0x02;   // ... plus 2
        memcpy(out + n, ":protocol", 9);
        n += 9;
        out[n++] = (uint8_t)length;
        memcpy(out + n, protocol, length);
        n += length;
    }

    out[n++] = 0x5f;   // name from table entry 90 ("origin"): 15 fills the prefix ...
    out[n++] = 75;     // ... plus 75
    out[n++] = 21;
    memcpy(out + n, "http://127.0.0.1:8080", 21);
    n += 21;
    return n;
}

static void test_requests(void)
{
    uint8_t block[256];
    webnet_h3::request r;

    size_t n = build_request(block, false, "webtransport");
    check(webnet_h3::read_request(block, n, &r) && r.is_webtransport(), "plain request");
    check(!strcmp(r.method, "CONNECT") && !strcmp(r.protocol, "webtransport"), "plain request fields");

    n = build_request(block, true, "");
    check(webnet_h3::read_request(block, n, &r) && r.is_webtransport(), "Huffman-coded request");
    check(!strcmp(r.protocol, "webtransport"), "Huffman-coded protocol");

    n = build_request(block, false, "webtransport-h3");
    check(webnet_h3::read_request(block, n, &r) && r.is_webtransport(), "request under the newer protocol name");

    n = build_request(block, false, "websocket");
    check(webnet_h3::read_request(block, n, &r) && !r.is_webtransport(), "request for something else");

    // A plain GET: table entries 17, 23, 1 and an authority.
    static const uint8_t get[] = { 0, 0, 0xd1, 0xd7, 0xc1, 0x50, 1, 'x' };
    check(webnet_h3::read_request(get, sizeof(get), &r) && !r.is_webtransport() && !strcmp(r.method, "GET"), "GET request");

    // Cut short anywhere, the block is refused rather than read past its end.
    n = build_request(block, true, "");
    for (size_t cut = 0; cut < n; ++cut)
    {
        uint8_t *copy = (uint8_t *)malloc(cut ? cut : 1);   // its own allocation, so a sanitizer sees an overrun
        memcpy(copy, block, cut);
        bool const ok = webnet_h3::read_request(copy, cut, &r);
        check(!ok || !r.is_webtransport() || cut >= 41, "truncated request");   // the protocol ends at byte 41
        free(copy);
    }

    // A block that refers to headers sent earlier cannot be read.
    static const uint8_t dynamic[] = { 2, 0, 0x80 };
    check(!webnet_h3::read_request(dynamic, sizeof(dynamic), &r), "request relying on earlier headers");
}

static void test_output(void)
{
    uint8_t out[webnet_h3::MAX_PREFACE + webnet_h3::MAX_RESPONSE];

    size_t n = webnet_h3::write_control_preface(out);
    check(n > 3 && n <= webnet_h3::MAX_PREFACE && out[0] == 0x00 && out[1] == 0x04 && out[2] == n - 3, "control preface");

    // Every setting must be a pair of numbers that ends exactly at the frame's end.
    const uint8_t *p = out + 3, *end = out + n;
    bool sawWebTransport = false, sawDatagrams = false, sawConnect = false;
    while (p < end)
    {
        uint64_t id, value;
        if (!webnet_h3::get_varint(&p, end, &id) || !webnet_h3::get_varint(&p, end, &value))
            break;
        sawWebTransport |= id == 0x2b603742 && value == 1;
        sawDatagrams |= id == 0x33 && value == 1;
        sawConnect |= id == 0x08 && value == 1;
    }
    check(p == end && sawWebTransport && sawDatagrams && sawConnect, "settings");

    n = webnet_h3::write_response(out, 200);
    check(n <= webnet_h3::MAX_RESPONSE && out[0] == 0x01 && out[1] == n - 2 && out[2] == 0 && out[3] == 0 && out[4] == 0xd9,
          "response 200");
    n = webnet_h3::write_response(out, 404);
    check(n == 5 && out[4] == 0xdb, "response 404");
    n = webnet_h3::write_response(out, 400);
    check(n == 6 && out[4] == 0xff && out[5] == 4, "response 400");
}

static void fuzz_requests(long rounds)
{
    uint8_t good[256];
    size_t const goodSize = build_request(good, true, "");
    unsigned long accepted = 0;

    for (long i = 0; i < rounds; ++i)
    {
        // Half the blocks are noise, half are the good request with a few bytes changed.
        size_t size = next_random() % 200;
        uint8_t *block = (uint8_t *)malloc(size ? size : 1);

        if (i & 1)
        {
            if (size > goodSize)
                size = goodSize;
            memcpy(block, good, size);
            for (unsigned k = next_random() % 4; k > 0 && size > 0; --k)
                block[next_random() % size] = (uint8_t)next_random();
        }
        else
        {
            for (size_t k = 0; k < size; ++k)
                block[k] = (uint8_t)next_random();
            if (size > 2 && (i & 2))
                block[0] = block[1] = 0;   // get past the first check more often
        }

        webnet_h3::request r;
        if (webnet_h3::read_request(block, size, &r))
        {
            ++accepted;
            check(strlen(r.method) < sizeof(r.method) && strlen(r.protocol) < sizeof(r.protocol), "field lengths");
        }
        free(block);
    }

    printf("fuzz: %ld header blocks, %lu read without complaint\n", rounds, accepted);
}

int main(int argc, char **argv)
{
    long const rounds = argc > 1 ? atol(argv[1]) : 2000000;

    test_varints();
    test_requests();
    test_output();
    fuzz_requests(rounds);

    printf(failures ? "selftest: %d FAILED\n" : "selftest: all passed\n", failures);
    return failures ? 1 : 0;
}
