// Lookup of a single offered file in NukemNet's public mods & maps catalogue.
#include "compat.h"
#include "nnbaddons.h"
#include "nnbhttp.h"
#include "miniz.h"
#include "sjson.h"
#include "../../glue/nnbstate.h"
#include <algorithm>

std::string NNB_AddonEscape(std::string const &text)
{
    std::string out;
    for (unsigned char c : text)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.~", c))
            out += char(c);
        else
        {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", (unsigned)c);
            out += hex;
        }
    }
    return out;
}

static bool sameName(char const *path, char const *name)
{
    char const *base = path;
    for (; *path; ++path)
        if (*path == '/' || *path == '\\')
            base = path + 1;
    return !Bstrcasecmp(base, name);
}

// The central directory gives the sizes even when the local header doesn't.
// Check every span by subtraction so a bad offset cannot wrap on wasm32.
bool NNB_AddonMember(std::vector<uint8_t> const &zip, char const *name, uint32_t size,
                     uint32_t const *crc, nnb_addoncheck_t check, void const *context, std::vector<uint8_t> &out)
{
    size_t const n = zip.size();
    if (n < 22 || !size)
        return false;
    size_t end = n - 22;
    while (memcmp(&zip[end], "PK\5\6", 4) || NNB_StateGet16(&zip[end+20]) != n - 22 - end)
    {
        if (!end || n - 22 - end >= 65535)
            return false;
        --end;
    }
    int const count = NNB_StateGet16(&zip[end+10]);
    size_t at = NNB_StateGet32(&zip[end+16]);
    for (int i = 0; i < count; ++i)
    {
        if (at > end || end - at < 46 || memcmp(&zip[at], "PK\1\2", 4))
            return false;
        auto const *entry = &zip[at];
        unsigned const len = NNB_StateGet16(entry+28);
        unsigned const more = NNB_StateGet16(entry+30) + NNB_StateGet16(entry+32);
        if (len + more > end - at - 46)
            return false;
        at += 46 + len + more;
        uint32_t const checksum = NNB_StateGet32(entry+16);
        if ((NNB_StateGet16(entry+8) & 1) || NNB_StateGet32(entry+24) != size ||
            (crc && *crc != checksum) || !len || memchr(entry+46, 0, len) ||
            !sameName(std::string((char const *)entry+46, len).c_str(), name))
            continue;

        size_t const head = NNB_StateGet32(entry+42);
        if (head > end || end - head < 30 || memcmp(&zip[head], "PK\3\4", 4))
            continue;
        size_t const skip = 30 + NNB_StateGet16(&zip[head+26]) + NNB_StateGet16(&zip[head+28]);
        size_t const packed = NNB_StateGet32(entry+20);
        unsigned const method = NNB_StateGet16(entry+10);
        if (skip > end - head || !packed || packed > end - head - skip ||
            (method != 0 && method != 8) || (!method && packed != size))
            continue;
        auto const *src = &zip[head + skip];
        std::vector<uint8_t> data(size);
        if (!method)
            memcpy(data.data(), src, size);
        else if (tinfl_decompress_mem_to_mem(data.data(), size, src, packed, 0) != size)
            continue;
        if (Bcrc32(data.data(), size, 0) == checksum && (!check || check(context, data.data(), size)))
        {
            out.swap(data);
            return true;
        }
    }
    return false;
}

namespace
{
// Keep the cost of a miss bounded, including a popular filename with many
// unrelated versions. The catalogue accepts archives up to 100 MiB.
constexpr int maxArchive = 100 << 20;
constexpr int maxFile = 192 << 20;
constexpr int maxPage = 2 << 20;
constexpr int pageSize = 50;
constexpr int maxPages = 4;
constexpr int maxCandidates = 8;
constexpr uint32_t queryIdle = 3000, fileIdle = 5000;

struct Candidate
{
    std::string url;
    int32_t size;
    int match;
    bool whole;
};

char const *stringField(sjson_node *item, char const *key)
{
    auto const *value = sjson_find_member(item, key);
    return value && value->tag == SJSON_STRING ? value->string_ : "";
}

int positiveInt(sjson_node *item, char const *key)
{
    auto const *value = sjson_find_member(item, key);
    if (!value || value->tag != SJSON_NUMBER || !(value->number_ > 0 && value->number_ <= INT32_MAX))
        return 0;
    int const i = (int)value->number_;
    return i == value->number_ ? i : 0;
}

bool trustedArchive(std::string const &url)
{
    // Only the catalogue's public add-on store. In particular neither an
    // offer nor an archive member can tell a player where to make a request.
    constexpr char storage[] = "https://storage.nukemnet.com/game-res/addons/";
    constexpr char origin[] = "https://irc.nukemnet.com:9999/addons/";
    return (!url.compare(0, sizeof(storage) - 1, storage) || !url.compare(0, sizeof(origin) - 1, origin)) &&
           url.size() < 2048 && url.find("..") == std::string::npos && url.find_first_of("\\?#\r\n") == std::string::npos;
}
}

struct nnb_addon_t
{
    std::string game, file;
    int32_t size;
    uint32_t crc;
    nnb_addoncheck_t check;
    void const *context;
    uint32_t began, started, last;
    nnb_http_t *http = nullptr;
    std::vector<uint8_t> body;
    std::vector<Candidate> items;
    size_t index = 0;
    int page = 0, tried = 0;
    bool mods = false, lookup = true, more = false;

    void start(std::string const &url, int limit, uint32_t now)
    {
        body.clear();
        started = last = now;
        nnb_httprequest_t req;
        req.url = url;
        req.maxBytes = limit;
        req.followRedirects = false;
        http = NNB_HttpStart(req);
    }

    void search(uint32_t now)
    {
        // "files" searches members only. For a mod loaded as a single PK3
        // or ZIP the archive's own filename need not even match the offer.
        std::string const query = mods ? "type=mod" : "in=files&q=" + NNB_AddonEscape(file);
        lookup = true;
        items.clear();
        index = 0;
        start(NNB_ADDON_CATALOGUE + query + "&limit=" + std::to_string(pageSize) +
              "&offset=" + std::to_string(page++ * pageSize), maxPage, now);
    }

    bool parse()
    {
        body.push_back(0);
        auto const ctx = sjson_create_context(0, 0, nullptr);
        auto const root = sjson_decode(ctx, (char const *)body.data());
        auto const entries = root ? sjson_find_member(root, "items") : nullptr;
        bool const ok = entries && entries->tag == SJSON_ARRAY;
        if (ok)
        {
            std::string const family = game.substr(0, game.find('_'));
            more = page < maxPages && page * pageSize < positiveInt(root, "total");
            sjson_node *item;
            sjson_foreach(item, entries)
            {
                int const bytes = positiveInt(item, "size");
                std::string const url = stringField(item, "url");
                if (!bytes || bytes > maxArchive || !trustedArchive(url))
                    continue;
                bool const whole = bytes == size && (mods || sameName(stringField(item, "filename"), file.c_str()));
                bool member = false;
                sjson_node *v;
                sjson_foreach(v, sjson_find_member(item, "files"))
                    if (v->tag == SJSON_STRING && sameName(v->string_, file.c_str()))
                        member = true;
                if (!member && !whole)
                    continue;
                int match = 0;
                sjson_foreach(v, sjson_find_member(item, "targets"))
                {
                    char const *id = stringField(v, "gameId");
                    if (!Bstrcasecmp(id, game.c_str()))
                    {
                        match = 2;
                        break;
                    }
                    if (!Bstrncasecmp(id, family.c_str(), family.size()) &&
                        (!id[family.size()] || id[family.size()] == '_'))
                        match = 1;
                }
                items.push_back({url, bytes, match, whole});
            }
        }
        sjson_destroy_context(ctx);
        std::stable_sort(items.begin(), items.end(), [](Candidate const &a, Candidate const &b) {
            if (a.whole != b.whole) return a.whole;
            if (a.match != b.match) return a.match > b.match;
            return a.size < b.size;
        });
        return ok;
    }
};

nnb_addon_t *NNB_AddonStart(char const *game, char const *file, int32_t size, uint32_t crc, uint32_t now,
                            nnb_addoncheck_t check, void const *context)
{
    if (size <= 0 || size > maxFile)
        return nullptr;
    auto const a = new nnb_addon_t{};
    a->file = file;
    a->game = game;
    a->size = size;
    a->crc = crc;
    a->check = check;
    a->context = context;
    a->began = now;
    char const *ext = strrchr(file, '.');
    a->mods = ext && (!Bstrcasecmp(ext, ".zip") || !Bstrcasecmp(ext, ".pk3") || !Bstrcasecmp(ext, ".pk4"));
    a->search(now);
    return a;
}

int NNB_AddonPoll(nnb_addon_t *a, uint32_t now, nnb_addonprogress_t &p, std::vector<uint8_t> &out)
{
    if (!a || !a->http)
        return -1;
    auto const h = a->http;
    bool const done = NNB_HttpDone(h);
    int const status = NNB_HttpStatus(h);
    if (NNB_HttpTake(h, a->body))
        a->last = now;
    p.started = a->started;
    p.total = a->lookup ? 0 : a->items[a->index].size;
    p.done = a->lookup ? 0 : (int32_t)a->body.size();
    if (now - a->began > 12000 || now - a->last > (a->lookup ? queryIdle : fileIdle))
        return -1;
    if (!done && (!status || status == 200))
        return 0;
    bool const ok = status == 200 && done && NNB_HttpError(h).empty();
    NNB_HttpFree(h);
    a->http = nullptr;

    if (a->lookup)
    {
        if (!ok || !a->parse())
            return -1;
    }
    else
    {
        if (ok && p.done == p.total)
        {
            if (p.done == a->size && Bcrc32(a->body.data(), p.done, 0) == a->crc &&
                (!a->check || a->check(a->context, a->body.data(), a->body.size())))
            {
                out.swap(a->body);
                return 1;
            }
            if (NNB_AddonMember(a->body, a->file.c_str(), a->size, &a->crc, a->check, a->context, out))
                return 1;
        }
        ++a->index;
    }
    if (a->tried >= maxCandidates)
        return -1;
    if (a->index < a->items.size())
    {
        auto const &item = a->items[a->index];
        ++a->tried;
        a->lookup = false;
        a->start(item.url, item.size, now);
    }
    else if (a->more || a->mods)
    {
        if (!a->more)
        {
            a->mods = false;
            a->page = 0;
        }
        a->search(now);
    }
    else
        return -1;

    p = {0, a->lookup ? 0 : a->items[a->index].size, now};
    return 0;
}

void NNB_AddonFree(nnb_addon_t *a)
{
    if (a && a->http)
        NNB_HttpFree(a->http);
    delete a;
}
