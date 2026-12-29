// Exercise the real asynchronous lookup without sending any requests.
#include "compat.h"
#include "nnbaddons.h"
#include "nnbhttp.h"
#include "crc32.h"
#include <cassert>
#include <deque>
#include <fstream>
#include <iterator>

#define ABORT_IF_F(c, ...) assert(!(c))
#define SJSON_IMPLEMENT
#include "sjson.h"

using Bytes = std::vector<uint8_t>;
struct Response
{
    std::string url, body;
    int status = 200;
    bool stalls = false;
};
struct nnb_http_t { Response response; bool read = false; };
static std::deque<Response> queue;
static int openRequests;

nnb_http_t *NNB_HttpStart(nnb_httprequest_t const &request)
{
    assert(!request.followRedirects && request.maxBytes > 0);
    assert(!queue.empty() && request.url == queue.front().url);
    auto h = new nnb_http_t{queue.front()};
    assert(h->response.body.size() <= (size_t)request.maxBytes);
    ++openRequests;
    queue.pop_front();
    return h;
}

bool NNB_HttpDone(nnb_http_t *h) { return !h->response.stalls && h->read; }
int NNB_HttpStatus(nnb_http_t *h) { return h->response.status; }
std::string NNB_HttpError(nnb_http_t *) { return {}; }
void NNB_HttpFree(nnb_http_t *h) { --openRequests; delete h; }
size_t NNB_HttpTake(nnb_http_t *h, Bytes &to)
{
    if (h->read)
        return 0;
    h->read = true;
    auto const &body = h->response.body;
    to.insert(to.end(), body.begin(), body.end());
    return body.size();
}

static std::string load(char const *name)
{
    std::ifstream stream(name, std::ios::binary);
    assert(stream);
    return {std::istreambuf_iterator<char>(stream), {}};
}

static std::string const host = "https://storage.nukemnet.com/game-res/addons/";
static std::string const query = std::string(NNB_ADDON_CATALOGUE) + "in=files&q=a%20%26%20b.map&limit=50&offset=0";
static std::string const mods = std::string(NNB_ADDON_CATALOGUE) + "type=mod&limit=50&offset=0";

static std::string entry(std::string const &url, std::string const &body, std::string game = "duke3d_shareware")
{
    return "{\"url\":\"" + url + "\",\"size\":" + std::to_string(body.size()) +
           ",\"files\":[\"folder/A & B.MAP\"],\"targets\":[{\"gameId\":\"" + game + "\"}]}";
}

static std::string page(std::string const &items)
{
    return "{\"total\":2,\"items\":[" + items + "]}";
}

static void check(bool expect, std::string const &bytes = "abc", char const *file = "a & b.map",
                  nnb_addoncheck_t accept = nullptr)
{
    uint32_t now = UINT32_MAX-400;
    auto const a = NNB_AddonStart("duke3d", file, (int)bytes.size(), Bcrc32(bytes.data(), bytes.size(), 0), now, accept);
    Bytes got;
    nnb_addonprogress_t progress;
    int result = 0;
    for (int n = 0; !result && n < 200; ++n)
    {
        result = NNB_AddonPoll(a, now, progress, got);
        assert(progress.done <= progress.total && (result == 1 || got.empty()));
        now += 100;
    }
    NNB_AddonFree(a);
    assert(result == (expect ? 1 : -1));
    assert(!expect || got == Bytes(bytes.begin(), bytes.end()));
    assert(queue.empty() && !openRequests);
}

int main()
{
    initcrc32table();
    auto const good = load("good"), other = load("other"), stored = load("stored");
    auto const first = host + "a.zip", second = host + "b.zip";
    for (auto const &zip : {stored, good})
    {
        queue = {{query, page(entry(first, zip))}, {first, zip}};
        check(true);
    }
    // A same-name, same-size variant, then the right file. Another game is a lower priority.
    queue = {{query, page(entry(first, other) + "," + entry(second, good, "another"))}, {first, other}, {second, good}};
    check(true);
    queue = {{query, page(entry(first, other))}, {first, other}};
    check(false);
    queue = {{query, page(entry(first, other, "another") + "," + entry(second, good))}, {second, good}};
    check(true);
    // Prefer the requested edition to another edition of the same game.
    queue = {{query, page(entry(first, other) + "," + entry(second, good, "duke3d"))}, {second, good}};
    check(true);
    // A game-specific revision check can reject an otherwise exact match.
    queue = {{query, page(entry(first, good))}, {first, good}};
    check(false, "abc", "a & b.map", [](void const *, uint8_t const *, size_t) { return false; });
    // A whole mod is the exact offered PK3, possibly renamed by the host.
    queue = {{mods, page(entry(first, good))}, {first, good}};
    check(true, good, "renamed.pk3");
    queue = {{query, page("")}};
    check(false);
    for (std::string const url : {"file:///tmp/x", "https://storage.nukemnet.com.evil.example/game-res/addons/a.zip",
                                 "https://storage.nukemnet.com/game-res/addons/../outside"})
    {
        queue = {{query, page(entry(url, good))}};
        check(false);
    }
    queue = {{query, page(entry(first, good))}, {first, good.substr(1)}};
    check(false);
    auto broken = good;
    broken[0] = 0;
    queue = {{query, page(entry(first, good))}, {first, broken}};
    check(false);
    queue = {{query, page(entry(first, good))}, {first, "", 404}};
    check(false);
    queue = {{query, page(entry(first, good))}, {first, good.substr(0, 3), 200, true}};
    check(false);
    queue = {{query, "", 0, true}};
    check(false);
    queue = {{query, "", 503}};
    check(false);
    queue = {{query, "invalid"}};
    check(false);
    queue = {{query, "{\"items\":[{\"url\":99,\"size\":\"1\"}]}"}};
    check(false);
    queue = {{query, page("{\"url\":\"" + first + "\",\"size\":12.5,\"files\":[\"a & b.map\"]}")}};
    check(false);
    assert(!NNB_AddonStart("duke3d", "a & b.map", INT32_MAX, 0, 0));
    queue = {{query, "", 0, true}};
    NNB_AddonFree(NNB_AddonStart("duke3d", "a & b.map", 3, 0, 0));
    assert(!openRequests && queue.empty());
    puts("PASS NukemNet catalogue, ZIP members, whole mods, validation, timeouts and cancellation");
}
