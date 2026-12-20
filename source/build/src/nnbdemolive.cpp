// A match as a live stream: glue/nnbdemolive.h

#include "compat.h"
#include "baselayer.h"
#include "build.h"
#include "log.h"
#include "timer.h"
#include "vfs.h"
#include "nnbhttp.h"
#include "../../glue/nnbdemofile.h"
#include "../../glue/nnbdemolive.h"

#include <deque>

char g_nnbDemoStream[1024];
int g_nnbDemoStreamDelay;

enum
{
    EVERY = 1000,                      // ms between two requests
    TRIES = 8,
    MOST_WAITING = 64 << 20,
    MOST_AT_ONCE = 4 << 20,
};

// What is to be added to a file.
struct liveitem_t
{
    std::string to;
    uint32_t at;                       // its place there
    nnb_bytes data;
    double due;
};

static std::deque<liveitem_t> s_queue;
static size_t s_waiting;
static nnb_http_t *s_http;             // of the first in the queue
static int s_tries;
static double s_again;
static std::string s_where;            // the address all this is for
static bool s_broken;

static std::string s_file;             // the one being written
static uint32_t s_size;                // how much of it is in the queue or sent
static nnb_bytes s_more;               // not yet in the queue
static double s_moreSince;

static bool live_isAddress(const std::string &s) { return !s.compare(0, 7, "http://") || !s.compare(0, 8, "https://"); }

static void live_queue(void)
{
    if (s_more.empty() || s_broken)
    {
        s_more.clear();
        return;
    }
    size_t const n = s_more.size();
    s_waiting += n;
    // (If the line is slow, more goes into one request.)
    if (!g_nnbDemoStreamDelay && s_queue.size() > 1 && s_queue.back().to == s_file && s_queue.back().data.size() + n <= MOST_AT_ONCE)
        s_queue.back().data.insert(s_queue.back().data.end(), s_more.begin(), s_more.end());
    else
        s_queue.push_back({ s_file, s_size, s_more, timerGetFractionalTicks() + g_nnbDemoStreamDelay * 1000.0 });
    s_size += (uint32_t)n;
    s_more.clear();
    if (s_waiting > (size_t)MOST_WAITING * (g_nnbDemoStreamDelay > 120 ? 4 : 1))
    {
        LOG_F(ERROR, "Live stream: this line is too slow for it. It ends here.");
        s_broken = true;
    }
}

void NNB_DemoLiveBegin(int part)
{
    if (s_where != g_nnbDemoStream)
    {
        s_where = g_nnbDemoStream;
        s_broken = false;
    }
    // A folder: a demo in it.
    std::string to = s_where;
    size_t const end = to.find('?');
    if (!NNB_DemoEndsWith(to.substr(0, end).c_str(), ".dmo"))
    {
        std::string const more = end == std::string::npos ? std::string() : to.substr(end);
        to.resize(min(end, to.size()));
        if (to.back() != '/' && to.back() != '\\')
            to += "/";
        if (!live_isAddress(to))
            buildvfs_mkdir(to.c_str(), 0755);
        to += "live.dmo" + more;
    }
    s_file = NNB_DemoPartAddress(to, 1, part);
    s_size = 0;
    s_more.clear();
}

void NNB_DemoLiveAdd(std::vector<uint8_t> &bytes)
{
    if (bytes.empty() || s_file.empty())
        return;
    if (s_more.empty())
        s_moreSince = timerGetFractionalTicks();
    s_more.insert(s_more.end(), bytes.begin(), bytes.end());
    bytes.clear();
}

void NNB_DemoLiveEnd(void)
{
    live_queue();
    s_file.clear();
}

static std::string live_key(void)
{
    // (A file, for a key that is replaced while the match goes on.)
    std::string key;
    if (const char *const file = getenv("NNB_STREAM_AUTH_FILE"))
        if (FILE *const f = fopen(file, "rb"))
        {
            char b[4096];
            size_t const n = fread(b, 1, sizeof(b), f);
            fclose(f);
            key.assign(b, n);
        }
    if (key.empty())
        if (const char *const e = getenv("NNB_STREAM_AUTH"))
            key = e;
    while (!key.empty() && (uint8_t)key.back() <= 32)
        key.pop_back();
    return key;
}

static void live_sent(void)
{
    s_waiting -= s_queue.front().data.size();
    s_queue.pop_front();
    s_tries = 0;
}

static void live_poll(bool hurry)
{
    double const now = timerGetFractionalTicks();
    if (!s_more.empty() && (hurry || now - s_moreSince >= EVERY))
        live_queue();
    if (s_broken)
    {
        if (s_http)
            NNB_HttpFree(s_http);
        s_http = nullptr;
        s_queue.clear();
        s_waiting = 0;
        return;
    }
    if (s_http)
    {
        if (!NNB_HttpDone(s_http))
            return;
        int const status = NNB_HttpStatus(s_http);
        std::string const error = NNB_HttpError(s_http);
        NNB_HttpFree(s_http);
        s_http = nullptr;
        if (error.empty() && status >= 200 && status < 300)
            live_sent();
        else if (++s_tries >= TRIES || status == 401 || status == 403 || status == 405 || status == 501)
        {
            LOG_F(ERROR, "Live stream: %s could not be written: %s%s. The stream ends here.", s_queue.front().to.substr(0, s_queue.front().to.find('?')).c_str(),
                  error.empty() ? std::to_string(status).c_str() : error.c_str(),
                  status != 501 ? "" : s_queue.front().at ? " (the web server does not add to a file: PUT with Content-Range)" : " (the web server takes no PUT)");
            s_broken = true;
            return;
        }
        else
            s_again = now + 250.0 * (1 << s_tries);
    }
    if (s_queue.empty() || now < s_again || (!hurry && now < s_queue.front().due))
        return;
    liveitem_t const &e = s_queue.front();
    if (live_isAddress(e.to))
    {
        nnb_httprequest_t r;
        r.url = e.to;
        r.method = "PUT";
        r.body.assign(e.data.begin(), e.data.end());
        r.headers.push_back("Content-Type: application/octet-stream");
        if (e.at)
            r.headers.push_back("Content-Range: bytes " + std::to_string(e.at) + "-" + std::to_string(e.at + e.data.size() - 1) + "/*");
        std::string const key = live_key();
        if (!key.empty())
            r.headers.push_back("Authorization: " + key);
        s_http = NNB_HttpStart(r);
        return;
    }
    FILE *const f = fopen(e.to.c_str(), e.at ? "ab" : "wb");
    bool ok = f && fwrite(e.data.data(), 1, e.data.size(), f) == e.data.size();
    ok = f && !fclose(f) && ok;
    if (!ok)
    {
        LOG_F(ERROR, "Live stream: %s could not be written. The stream ends here.", e.to.c_str());
        s_broken = true;
        return;
    }
    live_sent();
}

void NNB_DemoLivePoll(void)
{
    if (s_http || !s_queue.empty() || !s_more.empty())
        live_poll(false);
}

void NNB_DemoLiveFinish(int ms)
{
    double const until = timerGetFractionalTicks() + ms;
    while ((s_http || !s_queue.empty() || !s_more.empty()) && timerGetFractionalTicks() < until)
    {
        live_poll(true);
        if (s_http)
            NNB_HttpNap();
    }
}
