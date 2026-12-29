// Requests to web servers: include/nnbhttp.h

#include "nnbhttp.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <atomic>

bool NNB_HttpGet(const std::string &url, std::vector<uint8_t> &body, int *status)
{
    nnb_httprequest_t r;
    r.url = url;
    nnb_http_t *const h = NNB_HttpStart(r);
    while (!NNB_HttpDone(h))
        NNB_HttpNap();
    NNB_HttpTake(h, body);
    int const code = NNB_HttpStatus(h);
    bool const ok = NNB_HttpError(h).empty() && code >= 200 && code < 300;
    NNB_HttpFree(h);
    if (status)
        *status = code;
    return ok;
}

#ifdef __EMSCRIPTEN__
// ---- a web page: platform/web/nnbhttp-lib.js ----
#include <emscripten.h>
#include "nnbwebwait.h"

extern "C" {
int nnb_http_start(const char *url, const char *method, const char *headers, const void *body, int bodySize,
                   double from, double to, int maxBytes, int followRedirects);
void nnb_http_header(int id, const char *name, char *to, int size);
int nnb_http_status(int id);
int nnb_http_done(int id);          // 1 done, -1 failed
double nnb_http_size(int id);
int nnb_http_have(int id);
void nnb_http_take(int id, void *to);
void nnb_http_error(int id, char *to, int size);
void nnb_http_free(int id);
}

struct nnb_http_t { int id; };

nnb_http_t *NNB_HttpStart(const nnb_httprequest_t &r)
{
    std::string headers;
    for (auto const &h : r.headers)
        headers += h + "\n";
    return new nnb_http_t { nnb_http_start(r.url.c_str(), r.method.empty() ? "GET" : r.method.c_str(),
        headers.c_str(), r.body.data(), (int)r.body.size(), (double)r.from, (double)r.to, r.maxBytes, r.followRedirects) };
}

bool NNB_HttpDone(nnb_http_t *h) { return nnb_http_done(h->id) != 0; }
int NNB_HttpStatus(nnb_http_t *h) { return nnb_http_status(h->id); }
int64_t NNB_HttpSize(nnb_http_t *h) { return (int64_t)nnb_http_size(h->id); }

std::string NNB_HttpHeader(nnb_http_t *h, const char *name)
{
    char text[200] = "";
    nnb_http_header(h->id, name, text, sizeof(text));
    return text;
}

size_t NNB_HttpTake(nnb_http_t *h, std::vector<uint8_t> &to)
{
    int const n = nnb_http_have(h->id);
    if (n <= 0)
        return 0;
    size_t const at = to.size();
    to.resize(at + (size_t)n);
    nnb_http_take(h->id, &to[at]);
    return (size_t)n;
}

std::string NNB_HttpError(nnb_http_t *h)
{
    char text[200] = "";
    if (nnb_http_done(h->id) < 0)
        nnb_http_error(h->id, text, sizeof(text));
    return text;
}

void NNB_HttpFree(nnb_http_t *h)
{
    nnb_http_free(h->id);
    delete h;
}

void NNB_HttpNap(void) { nnb_webWait(2); }

#else
// ---- the programs ----
#ifdef _WIN32
# ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
# endif
# ifndef NOMINMAX
#  define NOMINMAX
# endif
# include <windows.h>
# include <winhttp.h>
# ifdef _MSC_VER
#  pragma comment(lib, "winhttp.lib")
# endif
typedef CRITICAL_SECTION httplock_t;
static void http_lockInit(httplock_t *l) { InitializeCriticalSection(l); }
static void http_lockEnd(httplock_t *l) { DeleteCriticalSection(l); }
static void http_lock(httplock_t *l) { EnterCriticalSection(l); }
static void http_unlock(httplock_t *l) { LeaveCriticalSection(l); }
#else
# include <dlfcn.h>
# include <pthread.h>
# include <unistd.h>
typedef pthread_mutex_t httplock_t;
static void http_lockInit(httplock_t *l) { pthread_mutex_init(l, nullptr); }
static void http_lockEnd(httplock_t *l) { pthread_mutex_destroy(l); }
static void http_lock(httplock_t *l) { pthread_mutex_lock(l); }
static void http_unlock(httplock_t *l) { pthread_mutex_unlock(l); }
#endif

struct nnb_http_t
{
    nnb_httprequest_t request;
    nnb_httpanswer_t answer;               // its body holds what has not been taken yet
    httplock_t lock;
    std::atomic<int> status { 0 }, done { 0 }, stop { 0 };
    std::atomic<int64_t> size { -1 };
    int64_t received = 0;                  // only used by the receiving thread
    std::atomic<int> users { 2 };          // the caller and the thread: the last one deletes it
};

// One of a pair of header lines.
static void http_header(nnb_http_t *h, const char *data, size_t n)
{
    std::string const line(data, n);
    size_t const colon = line.find(':');
    if (colon == std::string::npos)
    {
        // (The status line of another answer: after a redirect.)
        if (!line.compare(0, 5, "HTTP/"))
            h->answer.headers.clear();
        return;
    }
    std::string name = line.substr(0, colon), value = line.substr(colon + 1);
    while (!value.empty() && isspace((unsigned char)value.front()))
        value.erase(value.begin());
    while (!value.empty() && isspace((unsigned char)value.back()))
        value.pop_back();
    for (char &c : name)
        c = (char)tolower((unsigned char)c);
    h->answer.headers[name] = value;
}

// The answer's head is here.
static void http_begins(nnb_http_t *h, int status)
{
    auto const at = h->answer.headers.find("content-length");
    if (at != h->answer.headers.end() && h->answer.headers.find("content-encoding") == h->answer.headers.end())
        h->size = (int64_t)strtoll(at->second.c_str(), nullptr, 10);
    h->answer.status = status;
    h->status = status;
}

static bool http_body(nnb_http_t *h, const char *data, size_t n)
{
    h->received += n;
    if (h->request.maxBytes > 0 && h->received > h->request.maxBytes)
    {
        h->answer.error = "response too large";
        return false;
    }
    http_lock(&h->lock);
    h->answer.body.append(data, n);
    http_unlock(&h->lock);
    return !h->stop;
}

static std::string http_range(const nnb_httprequest_t &r)
{
    return "Range: bytes=" + std::to_string(r.from) + "-" + (r.to >= 0 ? std::to_string(r.to - 1) : std::string());
}

#ifdef _WIN32
static std::wstring http_widen(const std::string &text)
{
    int const n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    std::wstring out((size_t)n, L'\0');
    if (n)
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), &out[0], n);
    return out;
}

static std::string http_narrow(const wchar_t *text, int length)
{
    int const n = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, text, length, &out[0], n, nullptr, nullptr);
    return out;
}

static void http_perform(nnb_http_t *h)
{
    // One session for all: it keeps connections open for the next request.
    static HINTERNET const session = WinHttpOpen(L"NNBuild", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    nnb_httprequest_t const &r = h->request;
    std::wstring const url = http_widen(r.url);
    static const size_t mostPath = 4096;
    std::wstring host(256, L'\0'), path(mostPath, L'\0'), extra(mostPath, L'\0');
    URL_COMPONENTS parts {};
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = &host[0];
    parts.dwHostNameLength = (DWORD)host.size();
    parts.lpszUrlPath = &path[0];
    parts.dwUrlPathLength = (DWORD)path.size();
    parts.lpszExtraInfo = &extra[0];
    parts.dwExtraInfoLength = (DWORD)extra.size();
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
    {
        h->answer.error = "invalid URL";
        return;
    }
    std::wstring const target = std::wstring(path[0] ? path.c_str() : L"/") + extra.c_str();
    HINTERNET const connection = session ? WinHttpConnect(session, host.c_str(), parts.nPort, 0) : nullptr;
    HINTERNET const handle = connection ? WinHttpOpenRequest(connection, http_widen(r.method.empty() ? "GET" : r.method).c_str(), target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                             WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    auto const failed = [&](const char *what) {
        char text[80];
        snprintf(text, sizeof(text), "%s (error %lu)", what, (unsigned long)GetLastError());
        h->answer.error = text;
    };
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!handle)
        failed("no HTTP client");
    else if (!r.followRedirects && !WinHttpSetOption(handle, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)))
        failed("cannot disable redirects");
    else
    {
        WinHttpSetTimeouts(handle, 10000, 10000, 30000, 30000);
        std::wstring headers;
        for (auto const &line : r.headers)
            headers += http_widen(line) + L"\r\n";
        if (r.from >= 0)
            headers += http_widen(http_range(r)) + L"\r\n";
        DWORD const size = (DWORD)r.body.size();
        if (!WinHttpSendRequest(handle, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : (DWORD)-1L,
                                size ? (LPVOID)r.body.data() : WINHTTP_NO_REQUEST_DATA, size, size, 0)
            || !WinHttpReceiveResponse(handle, nullptr))
            failed("the request failed");
        else
        {
            DWORD status = 0, n = sizeof(status);
            WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &n, WINHTTP_NO_HEADER_INDEX);
            DWORD raw = 0;
            WinHttpQueryHeaders(handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &raw, WINHTTP_NO_HEADER_INDEX);
            if (raw)
            {
                std::wstring all(raw / sizeof(wchar_t) + 1, L'\0');
                if (WinHttpQueryHeaders(handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, &all[0], &raw, WINHTTP_NO_HEADER_INDEX))
                {
                    std::string const text = http_narrow(all.c_str(), (int)(raw / sizeof(wchar_t)));
                    for (size_t at = 0; at < text.size();)
                    {
                        size_t end = text.find("\r\n", at);
                        if (end == std::string::npos)
                            end = text.size();
                        http_header(h, &text[at], end - at);
                        at = end + 2;
                    }
                }
            }
            std::wstring last(mostPath, L'\0');
            DWORD lastSize = (DWORD)(last.size() * sizeof(wchar_t));
            h->answer.url = WinHttpQueryOption(handle, WINHTTP_OPTION_URL, &last[0], &lastSize) ? http_narrow(last.c_str(), (int)wcslen(last.c_str())) : r.url;
            http_begins(h, (int)status);
            std::string piece;
            for (;;)
            {
                DWORD available = 0, received = 0;
                if (!WinHttpQueryDataAvailable(handle, &available))
                {
                    failed("the connection was lost");
                    break;
                }
                if (!available)
                    break;
                piece.resize(available);
                if (!WinHttpReadData(handle, &piece[0], available, &received))
                {
                    failed("the connection was lost");
                    break;
                }
                if (!received || !http_body(h, piece.data(), received))
                    break;
            }
        }
    }
    if (handle)
        WinHttpCloseHandle(handle);
    if (connection)
        WinHttpCloseHandle(connection);
}

#else
// What is used of libcurl's interface (its numbers do not change).
namespace curl
{
typedef void CURL;
struct list;
enum
{
    OK = 0,
    WRITEDATA = 10001, URL = 10002, POSTFIELDS = 10015, USERAGENT = 10018, LOW_SPEED_LIMIT = 19, LOW_SPEED_TIME = 20, HTTPHEADER = 10023,
    HEADERDATA = 10029, CUSTOMREQUEST = 10036, FOLLOWLOCATION = 52, CONNECTTIMEOUT = 78, NOSIGNAL = 99, WRITEFUNCTION = 20011, HEADERFUNCTION = 20079,
    POSTFIELDSIZE_LARGE = 30120, HTTPGET = 80, TCP_NODELAY = 121,
    EFFECTIVE_URL = 0x100001, RESPONSE_CODE = 0x200002
};
static CURL *(*init)(void);
static int (*setopt)(CURL *, int, ...);
static int (*perform)(CURL *);
static int (*getinfo)(CURL *, int, ...);
static void (*reset)(CURL *);
static const char *(*strerror)(int);
static list *(*append)(list *, const char *);
static void (*freeAll)(list *);

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int state;                          // 0 not tried, 1 ready, -1 there is none
static std::vector<CURL *> &idle = *new std::vector<CURL *>;       // kept with their connections, for the next request (and never deleted: a request may outlive main)

static CURL *take(void)
{
    pthread_mutex_lock(&lock);
    if (!state)
    {
        state = -1;
#ifdef __APPLE__
        static const char *const names[] = { "/usr/lib/libcurl.4.dylib", "libcurl.4.dylib", "libcurl.dylib" };
#else
        static const char *const names[] = { "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so" };
#endif
        for (const char *name : names)
        {
            void *const lib = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
            if (!lib)
                continue;
            auto const global = (int (*)(long))dlsym(lib, "curl_global_init");
            init = (CURL *(*)(void))dlsym(lib, "curl_easy_init");
            setopt = (int (*)(CURL *, int, ...))dlsym(lib, "curl_easy_setopt");
            perform = (int (*)(CURL *))dlsym(lib, "curl_easy_perform");
            getinfo = (int (*)(CURL *, int, ...))dlsym(lib, "curl_easy_getinfo");
            reset = (void (*)(CURL *))dlsym(lib, "curl_easy_reset");
            strerror = (const char *(*)(int))dlsym(lib, "curl_easy_strerror");
            append = (list *(*)(list *, const char *))dlsym(lib, "curl_slist_append");
            freeAll = (void (*)(list *))dlsym(lib, "curl_slist_free_all");
            if (global && init && setopt && perform && getinfo && reset && strerror && append && freeAll)
            {
                global(3);                 // CURL_GLOBAL_ALL
                state = 1;
                break;
            }
            dlclose(lib);
        }
    }
    CURL *c = nullptr;
    if (state > 0 && !idle.empty())
    {
        c = idle.back();
        idle.pop_back();
    }
    else if (state > 0)
        c = init();
    pthread_mutex_unlock(&lock);
    return c;
}

static void give(CURL *c)
{
    reset(c);
    pthread_mutex_lock(&lock);
    idle.push_back(c);
    pthread_mutex_unlock(&lock);
}
}

static size_t http_onHeader(char *data, size_t size, size_t count, void *h)
{
    http_header((nnb_http_t *)h, data, size * count);
    return size * count;
}

struct httpwrite_t { nnb_http_t *h; curl::CURL *c; };

static size_t http_onBody(char *data, size_t size, size_t count, void *opaque)
{
    auto const w = (httpwrite_t *)opaque;
    if (!w->h->status)
    {
        long status = 0;
        curl::getinfo(w->c, curl::RESPONSE_CODE, &status);
        http_begins(w->h, (int)status);
    }
    return http_body(w->h, data, size * count) ? size * count : 0;
}

static void http_perform(nnb_http_t *h)
{
    curl::CURL *const c = curl::take();
    if (!c)
    {
        h->answer.error = "libcurl is not installed on this system";
        return;
    }
    nnb_httprequest_t const &r = h->request;
    httpwrite_t w = { h, c };
    curl::list *headers = nullptr;
    for (auto const &line : r.headers)
        headers = curl::append(headers, line.c_str());
    if (r.from >= 0)
        headers = curl::append(headers, http_range(r).c_str());
    if (!r.body.empty())
        headers = curl::append(headers, "Expect:");
    curl::setopt(c, curl::URL, r.url.c_str());
    if (headers)
        curl::setopt(c, curl::HTTPHEADER, headers);
    curl::setopt(c, curl::USERAGENT, "NNBuild");
    curl::setopt(c, curl::FOLLOWLOCATION, r.followRedirects ? 1L : 0L);
    curl::setopt(c, curl::NOSIGNAL, 1L);
    curl::setopt(c, curl::TCP_NODELAY, 1L);
    curl::setopt(c, curl::CONNECTTIMEOUT, 10L);
    curl::setopt(c, curl::LOW_SPEED_LIMIT, 1L);
    curl::setopt(c, curl::LOW_SPEED_TIME, 30L);
    curl::setopt(c, curl::WRITEFUNCTION, http_onBody);
    curl::setopt(c, curl::WRITEDATA, &w);
    curl::setopt(c, curl::HEADERFUNCTION, http_onHeader);
    curl::setopt(c, curl::HEADERDATA, h);
    if (!r.body.empty())
    {
        curl::setopt(c, curl::POSTFIELDSIZE_LARGE, (int64_t)r.body.size());
        curl::setopt(c, curl::POSTFIELDS, r.body.data());
    }
    if (!r.method.empty() && r.method != "GET")
        curl::setopt(c, curl::CUSTOMREQUEST, r.method.c_str());
    int const code = curl::perform(c);
    long status = 0;
    const char *last = nullptr;
    curl::getinfo(c, curl::RESPONSE_CODE, &status);
    curl::getinfo(c, curl::EFFECTIVE_URL, &last);
    h->answer.url = last ? last : r.url;
    if (code != curl::OK)
        h->answer.error = curl::strerror(code);
    else if (!h->status)
        http_begins(h, (int)status);
    if (headers)
        curl::freeAll(headers);
    curl::give(c);
}
#endif

static void http_unuse(nnb_http_t *h)
{
    if (--h->users)
        return;
    http_lockEnd(&h->lock);
    delete h;
}

// A file of this computer.
static void http_file(nnb_http_t *h)
{
    nnb_httprequest_t const &r = h->request;
    FILE *const f = fopen(r.url.c_str() + 7, "rb");
    if (!f)
    {
        http_begins(h, 404);
        return;
    }
    fseek(f, 0, SEEK_END);
    int64_t const size = ftell(f), from = r.from > 0 ? r.from : 0, to = r.to >= 0 && r.to < size ? r.to : size;
    if (from < to)
        h->answer.headers["content-length"] = std::to_string(to - from);
    http_begins(h, r.from < 0 ? 200 : from < to ? 206 : 416);
    fseek(f, (long)from, SEEK_SET);
    char part[65536];
    for (int64_t left = to - from; left > 0;)
    {
        size_t const n = fread(part, 1, left < (int64_t)sizeof(part) ? (size_t)left : sizeof(part), f);
        if (!n || !http_body(h, part, n))
            break;
        left -= (int64_t)n;
    }
    fclose(f);
}

static void http_run(nnb_http_t *h)
{
    if (!h->request.url.compare(0, 7, "file://"))
        http_file(h);
    else
        http_perform(h);
    h->done = 1;
    http_unuse(h);
}

#ifdef _WIN32
static DWORD WINAPI http_thread(LPVOID h) { http_run((nnb_http_t *)h); return 0; }
#else
static void *http_thread(void *h) { http_run((nnb_http_t *)h); return nullptr; }
#endif

nnb_http_t *NNB_HttpStart(const nnb_httprequest_t &request)
{
    auto const h = new nnb_http_t;
    h->request = request;
    http_lockInit(&h->lock);
#ifdef _WIN32
    HANDLE const thread = CreateThread(nullptr, 0, http_thread, h, 0, nullptr);
    bool const runs = thread != nullptr;
    if (runs)
        CloseHandle(thread);
#else
    pthread_t thread;
    bool const runs = !pthread_create(&thread, nullptr, http_thread, h);
    if (runs)
        pthread_detach(thread);
#endif
    if (!runs)
    {
        h->answer.error = "no thread for the request";
        h->done = 1;
        h->users = 1;
    }
    return h;
}

void NNB_HttpRun(const nnb_httprequest_t &request, nnb_httpanswer_t &answer)
{
    nnb_http_t h;
    h.request = request;
    http_lockInit(&h.lock);
    http_perform(&h);
    http_lockEnd(&h.lock);
    answer = h.answer;
}

bool NNB_HttpDone(nnb_http_t *h) { return h->done != 0; }
int NNB_HttpStatus(nnb_http_t *h) { return h->status; }
int64_t NNB_HttpSize(nnb_http_t *h) { return h->size; }

std::string NNB_HttpHeader(nnb_http_t *h, const char *name)
{
    if (!h->status)
        return std::string();
    auto const at = h->answer.headers.find(name);
    return at == h->answer.headers.end() ? std::string() : at->second;
}

size_t NNB_HttpTake(nnb_http_t *h, std::vector<uint8_t> &to)
{
    http_lock(&h->lock);
    size_t const n = h->answer.body.size();
    to.insert(to.end(), h->answer.body.begin(), h->answer.body.end());
    h->answer.body.clear();
    http_unlock(&h->lock);
    return n;
}

std::string NNB_HttpError(nnb_http_t *h) { return h->done ? h->answer.error : std::string(); }

void NNB_HttpFree(nnb_http_t *h)
{
    h->stop = 1;
    http_unuse(h);
}

void NNB_HttpNap(void)
{
#ifdef _WIN32
    Sleep(2);
#else
    usleep(2000);
#endif
}
#endif
