// The maps and mods a demo was recorded with, and what it takes to start a game
// for it: glue/nnbdemofeed.h

#include "compat.h"
#include "baselayer.h"
#include "cache1d.h"
#include "log.h"
#include "mmulti.h"
#include "nnbspectator.h"
#include "nnbhttp.h"
#include "timer.h"
#include "vfs.h"
#include "../../glue/nnbdemofeed.h"

#include "sjson.h"
#include "miniz.h"
#include "../../glue/nnbdemolive.h"
#ifdef __EMSCRIPTEN__
# include <emscripten.h>
#endif

#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>

#ifdef _WIN32
# include <direct.h>
# define getcwd _getcwd
#endif

// NukemNet keeps the maps and mods played in its rooms under the MD5 of each
// file, and has a list of ZIP files with bigger ones, searched by the name of a
// file in them.
static char const s_collection[] = "https://nukemnet.blob.core.windows.net/gameres/";
static char const s_catalogue[] = "https://irc.nukemnet.com:9999/addons?";
static uint32_t const s_biggest = 512u << 20;

static std::vector<std::string> s_groups;          // the mods this program was started with for a demo
static std::vector<std::string> s_folders;         // where the game looks first already
static std::vector<std::string> s_restartArgs;     // what was said about recording
static bool s_otherMods;                           // the last demo entered has other mods than the game runs with
const char *(*g_nnbDemoAsk)(const char *path);

static void files_makeFolders(const std::string &path)
{
    for (size_t i = 1; i < path.size(); i++)
        if ((path[i] == '/' || path[i] == '\\') && path[i - 1] != ':')
            buildvfs_mkdir(path.substr(0, i).c_str(), 0755);
}

static std::string files_home(void)
{
    char *const home = Bgethomedir();
    std::string const s = std::string(home && *home ? home : ".") + "/.nnbuild-demofiles";
    Xfree(home);
    return s;
}

// "demofiles" in the folder the program runs in, or in the user's own if
// nothing can be written there.
static std::string files_store(void)
{
    static std::string at;
    if (!at.empty())
        return at;
    char here[BMAX_PATH] = "";
    if (getcwd(here, sizeof(here)))
    {
        at = std::string(here) + "/demofiles";
        buildvfs_mkdir(at.c_str(), 0755);
        std::string const probe = at + "/writable";
        if (FILE *const f = fopen(probe.c_str(), "wb"))
        {
            fclose(f);
            remove(probe.c_str());
            return at;
        }
    }
    at = files_home();
    buildvfs_mkdir(at.c_str(), 0755);
    return at;
}

// (Capitals are the same as small letters.)
static bool files_hasText(const char *in, const char *what)
{
    size_t const n = strlen(what);
    for (; *in; in++)
        if (!Bstrncasecmp(in, what, n))
            return true;
    return false;
}

static bool files_is(const std::string &path, const nnb_demofile_t &e)
{
    // (The size first: a mod can be hundreds of megabytes.)
    FILE *const f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    long const size = ftell(f);
    fclose(f);
    uint32_t n;
    uint8_t md5[16];
    return size >= 0 && (uint32_t)size == e.size && NNB_DemoIdentify(path.c_str(), &n, md5) && n == e.size && !memcmp(md5, e.md5, 16);
}

static bool files_isBytes(const void *data, size_t n, const nnb_demofile_t &e)
{
    nnb_md5_t m;
    uint8_t md5[16];
    if (n != e.size)
        return false;
    NNB_Md5Begin(&m);
    NNB_Md5Add(&m, data, n);
    NNB_Md5End(&m, md5);
    return !memcmp(md5, e.md5, 16);
}

static bool files_write(const std::string &path, const void *data, size_t n)
{
    files_makeFolders(path);
    std::string const part = path + ".part";
    FILE *const f = fopen(part.c_str(), "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, n, f) == n;
    ok = !fclose(f) && ok;
    remove(path.c_str());
    ok = ok && !rename(part.c_str(), path.c_str());
    if (!ok)
        remove(part.c_str());
    return ok;
}

static std::string files_absolute(const std::string &path)
{
    char here[BMAX_PATH] = "";
    if (path[0] == '/' || path[0] == '\\' || path.find(':') != std::string::npos || !getcwd(here, sizeof(here)))
        return path;
    return std::string(here) + "/" + path;
}

// ---- where this computer's own mods are ----
void NNB_DemoNoteFile(const std::string &path, uint32_t size, const uint8_t *md5)
{
#ifndef __EMSCRIPTEN__
    std::string const full = files_absolute(path);
    std::string const list = files_home() + "/known.txt", line = NNB_Md5Text(md5) + " " + std::to_string(size) + " " + full + "\n";
    buildvfs_mkdir(files_home().c_str(), 0755);
    if (FILE *const f = fopen(list.c_str(), "rb"))
    {
        std::string all;
        char b[4096];
        for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0;)
            all.append(b, n);
        fclose(f);
        if (all.find(line) != std::string::npos)
            return;
    }
    if (FILE *const f = fopen(list.c_str(), "ab"))
    {
        fwrite(line.data(), 1, line.size(), f);
        fclose(f);
    }
#else
    (void)path; (void)size; (void)md5;
#endif
}

static std::string files_known(const nnb_demofile_t &e)
{
    FILE *const f = fopen((files_home() + "/known.txt").c_str(), "rb");
    if (!f)
        return std::string();
    std::string const want = NNB_Md5Text(e.md5) + " " + std::to_string(e.size) + " ";
    std::string found;
    char line[BMAX_PATH + 64];
    while (found.empty() && fgets(line, sizeof(line), f))
    {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        if (!s.compare(0, want.size(), want) && files_is(s.substr(want.size()), e))
            found = s.substr(want.size());
    }
    fclose(f);
    return found;
}

// ---- NukemNet ----
static std::string files_escape(const std::string &text)
{
    std::string out;
    for (char const c : text)
    {
        if (isalnum((uint8_t)c) || strchr("-_.~", c))
            out += c;
        else
        {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", (uint8_t)c);
            out += hex;
        }
    }
    return out;
}

static bool files_load(const std::string &url, const char *what, int64_t size, nnb_demotell_t tell, std::vector<uint8_t> &body)
{
    body.clear();
    nnb_httprequest_t r;
    r.url = url;
    nnb_http_t *const h = NNB_HttpStart(r);
    bool go = true;
    while (go && !NNB_HttpDone(h))
    {
        NNB_HttpNap();
        int const status = NNB_HttpStatus(h);
        if (status >= 200 && status < 300)
            NNB_HttpTake(h, body);
        go = body.size() <= s_biggest && (!tell || tell(what, (int64_t)body.size(), NNB_HttpSize(h) > 0 ? NNB_HttpSize(h) : size));
    }
    int const status = NNB_HttpStatus(h);
    bool const ok = go && NNB_HttpError(h).empty() && status >= 200 && status < 300;
    if (ok)
        NNB_HttpTake(h, body);
    else if (status != 404)
        LOG_F(WARNING, "Demo: %s: %s", url.c_str(), NNB_HttpError(h).empty() ? std::to_string(status).c_str() : NNB_HttpError(h).c_str());
    NNB_HttpFree(h);
    return ok;
}

// The file itself, under its MD5.
static bool files_fromCollection(const nnb_demofile_t &e, const std::string &base, const std::string &to, nnb_demotell_t tell)
{
    std::string names[3] = { base, base, base };
    for (char &c : names[1]) c = (char)tolower((uint8_t)c);
    for (char &c : names[2]) c = (char)toupper((uint8_t)c);
    std::vector<uint8_t> body;
    for (int i = 0; i < 3; i++)
    {
        if ((i > 0 && names[i] == names[0]) || (i == 2 && names[2] == names[1]))
            continue;
        if (files_load(s_collection + NNB_Md5Text(e.md5) + "/" + files_escape(names[i]), base.c_str(), e.size, tell, body)
            && files_isBytes(body.data(), body.size(), e))
            return files_write(to, body.data(), body.size());
    }
    return false;
}

// Out of a ZIP file of the catalogue.
static bool files_fromZip(const std::vector<uint8_t> &zip, const nnb_demofile_t &e, const std::string &base, const std::string &to)
{
    // The end of the list of files, behind which only a comment may stand.
    size_t const n = zip.size();
    size_t end = n >= 22 ? n - 22 : 0;
    while (end > 0 && n - end < 22 + 65535 && memcmp(&zip[end], "PK\5\6", 4))
        end--;
    if (n < 22 || memcmp(&zip[end], "PK\5\6", 4))
        return false;
    int const files = (int)NNB_StateGet16(&zip[end + 10]);
    size_t at = NNB_StateGet32(&zip[end + 16]);
    for (int i = 0; i < files && at + 46 <= n && !memcmp(&zip[at], "PK\1\2", 4); i++)
    {
        uint32_t const method = NNB_StateGet16(&zip[at + 10]), packed = NNB_StateGet32(&zip[at + 20]), size = NNB_StateGet32(&zip[at + 24]);
        uint32_t const name = NNB_StateGet16(&zip[at + 28]), more = NNB_StateGet16(&zip[at + 30]) + NNB_StateGet16(&zip[at + 32]);
        size_t const head = NNB_StateGet32(&zip[at + 42]);
        if (at + 46 + name > n)
            return false;
        std::string const file((const char *)&zip[at + 46], name);
        at += 46 + (size_t)name + more;
        if (size != e.size || !NNB_DemoSameText(NNB_DemoBaseName(file.c_str()), base.c_str()) || head + 30 > n)
            continue;
        size_t const from = head + 30 + NNB_StateGet16(&zip[head + 26]) + NNB_StateGet16(&zip[head + 28]);
        if (from > n || packed > n - from || (method && method != 8) || (!method && packed != size))
            continue;
        std::vector<uint8_t> out(size);
        if (!method)
            memcpy(out.data(), &zip[from], size);
        else if (tinfl_decompress_mem_to_mem(out.data(), out.size(), &zip[from], packed, 0) != size)
            continue;
        if (files_isBytes(out.data(), out.size(), e))
            return files_write(to, out.data(), out.size());
    }
    return false;
}

struct files_item_t { std::string url; double size; };

// One page of the catalogue: the entries whose own file is the one wanted, or
// all of them. The number of entries there are altogether.
static int files_page(const std::string &query, const char *md5, const char *what, nnb_demotell_t tell, std::vector<files_item_t> &out)
{
    std::vector<uint8_t> body;
    if (!files_load(s_catalogue + query, what, -1, tell, body))
        return 0;
    body.push_back(0);
    int total = 0;
    sjson_context *const ctx = sjson_create_context(0, 0, nullptr);
    if (sjson_node *const root = sjson_decode(ctx, (const char *)body.data()))
    {
        total = sjson_get_int(root, "total", 0);
        if (sjson_node *const items = sjson_find_member(root, "items"))
        {
            sjson_node *item;
            sjson_foreach(item, items)
            {
                const char *const url = sjson_get_string(item, "url", "");
                if (!strncmp(url, "https://", 8) && (!md5 || NNB_DemoSameText(sjson_get_string(item, "md5", ""), md5)))
                    out.push_back({ url, sjson_get_double(item, "size", 0) });
            }
        }
    }
    sjson_destroy_context(ctx);
    return total;
}

static bool files_fromCatalogue(const nnb_demofile_t &e, const std::string &base, const std::string &to, nnb_demotell_t tell)
{
    // The very file: a mod that is loaded as the one file it is.
    std::vector<files_item_t> items;
    std::string const md5 = NNB_Md5Text(e.md5);
    int const page = 100;
    for (int at = 0, total = 1; at < total && at < 20 * page && items.empty(); at += page)
        total = files_page("md5=" + md5 + "&limit=" + std::to_string(page) + "&offset=" + std::to_string(at), md5.c_str(), base.c_str(), tell, items);
    // Else the ones with a file of this name in them, the small ones first.
    std::vector<files_item_t> named;
    if (items.empty())
        files_page("in=files&q=" + files_escape(base), nullptr, base.c_str(), tell, named);
    std::stable_sort(named.begin(), named.end(), [](const files_item_t &a, const files_item_t &b) { return a.size < b.size; });
    items.insert(items.end(), named.begin(), named.end());
    std::vector<uint8_t> body;
    for (size_t i = 0; i < items.size() && i < 8; i++)
    {
        if (!files_load(items[i].url, base.c_str(), (int64_t)items[i].size, tell, body))
            continue;
        if (files_isBytes(body.data(), body.size(), e))
            return files_write(to, body.data(), body.size());
        if (files_fromZip(body, e, base, to))
            return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
static std::string files_find(const nnb_demofile_t &e, const std::vector<std::string> &dirs, nnb_demotell_t tell)
{
    std::string const base = NNB_DemoBaseName(e.name.c_str()), store = files_store() + "/files/" + NNB_Md5Text(e.md5) + "/" + e.name;
    std::string const known = files_known(e);
    if (!known.empty())
        return known;
    std::vector<std::string> places = { store };
    for (auto const &d : dirs)
        for (const char *const sub : { "", "addons/", "maps/", "mods/" })
        {
            places.push_back(d + "/" + sub + base);
            if (base != e.name)
                places.push_back(d + "/" + sub + e.name);
        }
    for (auto const &p : places)
        if (files_is(p, e))
            return p;
    LOG_F(INFO, "Demo: looking for %s (%u bytes, MD5 %s) in NukemNet's maps and mods", e.name.c_str(), e.size, NNB_Md5Text(e.md5).c_str());
    if (files_fromCollection(e, base, store, tell) || files_fromCatalogue(e, base, store, tell))
    {
        LOG_F(INFO, "Demo: downloaded %s", store.c_str());
        return store;
    }
    return std::string();
}

void NNB_DemoGetFiles(nnb_demoread_t *in, const std::vector<std::string> &dirs, nnb_demotell_t tell, nnb_demofiles_t *out)
{
    std::string inside;
    for (auto const &e : in->files)
        if ((e.flags & NNB_DEMOFILE_INSIDE) && inside.empty())
        {
            inside = files_store() + "/" + NNB_DemoFolder(in);
            if (NNB_DemoUnpack(in, inside.c_str()))
                LOG_F(ERROR, "Demo: the files in it could not all be unpacked into %s.", inside.c_str());
            LOG_F(INFO, "Demo: its files are in %s", inside.c_str());
            out->folders.push_back(inside);
        }
    std::vector<const nnb_demofile_t *> order;
    for (auto const &e : in->files)
        order.push_back(&e);
    std::stable_sort(order.begin(), order.end(), [](const nnb_demofile_t *a, const nnb_demofile_t *b) { return a->order < b->order; });
    for (auto const *e : order)
    {
        // (Of the games' own data only what was loaded as a mod is: an add-on.)
        if ((e->flags & NNB_DEMOFILE_GAME)
            && !files_hasText(in->head.c_str(), ("\ngroup=" + std::string(NNB_DemoBaseName(e->name.c_str())) + "\n").c_str()))
            continue;
        std::string path = inside + "/" + e->name;
        if (!(e->flags & NNB_DEMOFILE_INSIDE))
        {
            path = files_find(*e, dirs, tell);
            if (path.empty())
            {
                char text[400];
                snprintf(text, sizeof(text), "%s%s (%.1f MB, MD5 %s)", out->missing.empty() ? "" : ", ", e->name.c_str(), e->size / 1048576.0, NNB_Md5Text(e->md5).c_str());
                out->missing += text;
                continue;
            }
            if (!(e->flags & NNB_DEMOFILE_GROUP) && path.size() > e->name.size())
                out->folders.push_back(path.substr(0, path.size() - e->name.size() - 1));
        }
        if (e->flags & NNB_DEMOFILE_GROUP)
            out->groups.push_back(path);
    }
}

// ---------------------------------------------------------------------------
// The options a demo may give the game: what was played, and nothing else. (A
// demo comes from anybody.)
bool NNB_DemoGameOption(const std::string &name, bool *isFile)
{
    static struct { const char *name; bool file; } const all[] = {
        { "--con", true }, { "-x", true }, { "-con", true }, { "--def", true }, { "-h", true }, { "-def", true }, { "-mx", true }, { "-mh", true },
        { "--ini", true }, { "-ini", true }, { "--rff", true }, { "-rff", true }, { "-art", true }, { "-snd", true }, { "-addon", false },
        { "--game.levels", false }, { "--game.items", false }, { "--game.weapons", false } };
    for (auto const &o : all)
        if (NNB_DemoSameText(o.name, name.c_str()))
        {
            *isFile = o.file;
            return true;
        }
    return false;
}

static bool s_started;
bool NNB_DemoStarted(void) { return s_started && !getenv("NNB_DEMO_BACK"); }        // (gameselect.cpp: G_DemoAsk)

void NNB_DemoPageState(const char *state, const char *text)
{
#ifdef __EMSCRIPTEN__
    EM_ASM({ if (Module['nnbDemoState']) Module['nnbDemoState'](UTF8ToString($0), UTF8ToString($1)); }, state, text);
#else
    (void)state; (void)text;
#endif
}

bool NNB_DemoPageTell(const char *what, int64_t got, int64_t all)
{
    static std::string last;
    if (!what || got < 0)
        return true;
    std::string const text = std::string("Downloading ") + what + (all > 0 ? ": " + std::to_string(min(got, all) * 100 / all) + "%" : "");
    if (text != last)
        NNB_DemoPageState("loading", (last = text).c_str());
    return true;
}

// One of these names, alone or with =value.
static bool files_word(const char *arg, std::initializer_list<const char *> names, const char **value)
{
    *value = nullptr;
    for (const char *const name : names)
    {
        size_t const n = strlen(name);
        if (Bstrncasecmp(arg, name, n) || (arg[n] && arg[n] != '='))
            continue;
        if (arg[n])
            *value = arg + n + 1;
        return true;
    }
    return false;
}

bool NNB_DemoOption(int argc, char const * const *argv, int *index, std::string *play, bool net)
{
    const char *const arg = argv[*index], *value;
    const char *const next = *index + 1 < argc ? argv[*index + 1] : nullptr;
    if (files_word(arg, { "--spectator", "-spectator" }, &value))
    {
        if (!value && next && *next != '-')
            value = argv[++*index];
        if (!value && next && files_word(next, { "--connect", "-connect" }, &value))
        {
            ++*index;
            if (!value && *index + 1 < argc)
                value = argv[++*index];
        }
        if (!value && next && (!Bstrcasecmp(next, "-net") || !Bstrcasecmp(next, "--net")))
        {
            *index = argc - 1;
            value = argv[*index];
        }
        if (const char *why = NNB_SpectatorRequest(value, true))
        {
            LOG_F(ERROR, "--spectator <host:port>: %s", why);
            exit(EXIT_FAILURE);
        }
        return true;
    }
    if (files_word(arg, { "--stream-demo" }, &value))
    {
        if (!value && next)
            value = argv[++*index];
        s_restartArgs.insert(s_restartArgs.end(), { "--stream-demo", value ? value : "" });
        std::string to = value ? value : "";
        if (!to.empty() && !NNB_DemoIsUrl(to.c_str()))
            to = files_absolute(to);
        Bstrncpyz(g_nnbDemoStream, to.c_str(), sizeof(g_nnbDemoStream));
        if (g_nnbDemoStream[0] && !g_nnbDemoRecord[0])
            Bstrcpy(g_nnbDemoRecord, "auto");
        return true;
    }
    if (files_word(arg, { "--stream-delay" }, &value))
    {
        if (!value && next)
            value = argv[++*index];
        s_restartArgs.insert(s_restartArgs.end(), { "--stream-delay", value ? value : "0" });
        g_nnbDemoStreamDelay = value ? clamp(atoi(value), 0, 3600) : 0;
        return true;
    }
    if (files_word(arg, { "--record-on" }, &value))        // (from NNB_DemoCarryArg)
    {
        nnb_democarry_t &c = g_nnbDemoCarry;
        char match[33] = "";
        int from = 0;
        if (value && sscanf(value, "%d,%d,%32[0-9a-f],%n", &c.part, &c.earlier, match, &from) == 3 && from && c.part > 0 && c.part < 10000)
        {
            c.match = match;
            c.first = value + from;
        }
        else
            c = nnb_democarry_t();
        return true;
    }
    if (files_word(arg, { "--record" }, &value) || (!net && files_word(arg, { "-record", "-r" }, &value)))
    {
        // (A file's name may follow; it is not a demo to be watched.)
        if (!value && next && NNB_DemoEndsWith(next, ".dmo"))
            value = argv[++*index];
        s_restartArgs.push_back(value && *value ? std::string("--record=") + value : "--record");
        std::string const to = !value || !*value ? "auto" : NNB_DemoEndsWith(value, ".dmo") ? value : std::string(value) + ".dmo";
        Bstrncpyz(g_nnbDemoRecord, to.c_str(), sizeof(g_nnbDemoRecord));
        return true;
    }
    if (files_word(arg, { "--playback" }, &value) || (!net && files_word(arg, { "-playback", "-pb" }, &value)))
    {
        if (!value && next)
            value = argv[++*index];
        *play = value ? value : "";
        size_t const name = play->find_last_of("/\\");
        if (!play->empty() && !NNB_DemoIsUrl(play->c_str()) && play->find('.', name == std::string::npos ? 0 : name) == std::string::npos)
            *play += ".dmo";
        return true;
    }
    if (net)
        return false;
    if (arg[0] == '-' && (arg[1] == 'd' || arg[1] == 'D') && (arg[2] ? NNB_DemoEndsWith(arg, ".dmo") : next && NNB_DemoEndsWith(next, ".dmo")))
    {
        *play = arg[2] ? arg + 2 : argv[++*index];
        return true;
    }
    if (arg[0] != '-' && (NNB_DemoEndsWith(arg, ".dmo") || (NNB_DemoIsUrl(arg) && strstr(arg, ".dmo"))))
    {
        *play = arg;
        return true;
    }
    return false;
}

bool NNB_DemoPrepare(nnb_demostart_t *s, const std::vector<std::string> &dirs, nnb_demotell_t tell)
{
    s_started = true;
    nnb_demoread_t own, *in = &own;
    if (NNB_DemoIsUrl(s->path.c_str()) || NNB_DemoGrows(s->path.c_str()))
    {
        nnb_demofeed_t *feed = NNB_DemoFeedOpen(s->path.c_str());
        timerInit(120);
        double grew = timerGetFractionalTicks();
        while (!feed->begun() && feed->error.empty())
        {
            // (A file here that nobody writes on any more will never begin.)
            if (NNB_DemoIsUrl(s->path.c_str()) || NNB_DemoGrows(s->path.c_str()))
                grew = timerGetFractionalTicks();
            else if (timerGetFractionalTicks() - grew > 5000)
            {
                feed->error = "it was cut off before its first moment";
                break;
            }
            NNB_HttpNap();
            feed = NNB_DemoFeedUpdate(feed);
            if (tell && !tell(NNB_DemoBaseName(s->path.c_str()), -1, -1))
                break;
        }
        in = &feed->in;
        if (!feed->begun())
            s->error = feed->error.empty() ? "it was not downloaded" : feed->error;
    }
    else if (const char *const why = NNB_DemoOpen(in, s->path.c_str()))
        s->error = why;
    if (s->error.empty())
    {
        s->game = NNB_DemoHeadGet(in->head, "game");
        LOG_F(INFO, "Demo %s: of %s, recorded with %s on %s UTC", s->path.c_str(), s->game.c_str(), NNB_DemoHeadGet(in->head, "program").c_str(),
              NNB_DemoHeadGet(in->head, "recorded").c_str());
        nnb_demofiles_t files;
        NNB_DemoGetFiles(in, dirs, tell, &files);
        if (!files.missing.empty())
            s->error = "it was recorded with " + files.missing + ", which is neither on this computer nor in NukemNet's collection. Put it beside the demo";
        for (auto const &f : files.folders)
        {
            s->args.push_back("-j");
            s->args.push_back(f);
        }
        for (auto const &g : files.groups)
        {
            s->args.push_back("-g");
            s->args.push_back(g);
        }
        s_groups = files.groups;
        s_folders = files.folders;
        // "arg=" lines: a name, and its value in the next one.
        std::vector<std::string> given;
        for (size_t at = 0; at < in->head.size();)
        {
            size_t end = in->head.find('\n', at);
            if (end == std::string::npos)
                end = in->head.size();
            if (!in->head.compare(at, 4, "arg="))
                given.push_back(in->head.substr(at + 4, end - at - 4));
            at = end + 1;
        }
        for (size_t i = 0; i + 1 < given.size(); i += 2)
        {
            bool isFile = false;
            if (!NNB_DemoGameOption(given[i], &isFile))
            {
                LOG_F(WARNING, "Demo: an option in it is not used: %s", given[i].c_str());
                continue;
            }
            s->args.push_back(given[i]);
            s->args.push_back(isFile ? NNB_DemoSafeName(given[i + 1].c_str()) : given[i + 1]);
        }
        s->args.push_back("-noautoload");
    }
    s->args.push_back("--skip-menu");
    s->args.push_back("-nologo");
    if (in == &own)
        NNB_DemoClose(in);
    return s->error.empty();
}

const std::vector<std::string> &NNB_DemoRestartArgs(void) { return s_restartArgs; }

nnb_democarry_t g_nnbDemoCarry;

std::string NNB_DemoCarryArg(void)
{
    nnb_democarry_t const &c = g_nnbDemoCarry;
    return c.part ? "--record-on=" + std::to_string(c.part) + "," + std::to_string(c.earlier) + "," + c.match + "," + files_absolute(c.first) : std::string();
}

bool NNB_DemoOtherMods(void) { return s_otherMods; }

const char *NNB_DemoAgain(const char *path)
{
#ifdef __EMSCRIPTEN__
    NNB_DemoPageState("again", path);
    return nullptr;
#else
    if (!strncmp(path, "file://", 7))
        path += 7;                     // (NNB_DemoGrows)
    return g_nnbDemoAsk ? g_nnbDemoAsk(path) : "it was recorded with other mods";
#endif
}

// ---- the console ----
static int files_cmdRecord(osdcmdptr_t parm)
{
    if (g_nnbDemoMode == NNB_DEMOMODE_PLAY)
        OSD_Printf("record: a demo is being watched.\n");
    else if (g_nnbDemoMode == NNB_DEMOMODE_RECORD)
        OSD_Printf("record: the match is being recorded already (stoprecord ends it).\n");
    else
    {
        std::string to = parm->numparms > 0 ? parm->parms[0] : "auto";
        if (parm->numparms > 0 && !NNB_DemoEndsWith(to.c_str(), ".dmo"))
            to += ".dmo";
        Bstrncpyz(g_nnbDemoRecord, to.c_str(), sizeof(g_nnbDemoRecord));
        OSD_Printf("record: every match is recorded from now on.\n");
    }
    return OSDCMD_OK;
}

static int files_cmdStopRecord(osdcmdptr_t)
{
    OSD_Printf(g_nnbDemoRecord[0] ? "stoprecord: no match is recorded any more.\n" : "stoprecord: nothing is being recorded.\n");
    g_nnbDemoRecord[0] = 0;            // (the recorder ends the file at the next tick)
    return OSDCMD_OK;
}

// The demos in the folder the game runs in, the newest last.
static std::vector<std::string> files_demos(void)
{
    std::vector<std::pair<time_t, std::string>> found;
    if (DIR *const d = opendir("."))
    {
        while (struct dirent const *const e = readdir(d))
        {
            struct stat st;
            if (NNB_DemoEndsWith(e->d_name, ".dmo") && !stat(e->d_name, &st))
                found.push_back({ st.st_mtime, e->d_name });
        }
        closedir(d);
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> out;
    for (auto const &f : found)
        out.push_back(f.second);
    return out;
}

static int files_cmdDemos(osdcmdptr_t)
{
    auto const all = files_demos();
    size_t const from = all.size() > 40 ? all.size() - 40 : 0;
    for (size_t i = from; i < all.size(); i++)
    {
        nnb_demoread_t in;
        if (NNB_DemoOpen(&in, all[i].c_str()))
            OSD_Printf("%d: %s  (not a demo of NNBuild)\n", (int)i + 1, all[i].c_str());
        else
        {
            int const secs = in.ticks / max(atoi(NNB_DemoHeadGet(in.head, "rate").c_str()), 1);
            OSD_Printf("%d: %s  %s  %s  %d:%02d\n", (int)i + 1, all[i].c_str(), NNB_DemoHeadGet(in.head, "game").c_str(), NNB_DemoHeadGet(in.head, "recorded").c_str(),
                       secs / 60, secs % 60);
            NNB_DemoClose(&in);
        }
    }
    OSD_Printf("%d demo%s in this folder. playdemo <number or name> plays one.\n", (int)all.size(), all.size() == 1 ? "" : "s");
    return OSDCMD_OK;
}

static int files_cmdPlayDemo(osdcmdptr_t parm)
{
    if (parm->numparms != 1)
        return OSDCMD_SHOWHELP;
    std::string name = parm->parms[0];
    auto const all = files_demos();
    if (name.find_first_not_of("0123456789") == std::string::npos && atoi(name.c_str()) > 0 && (size_t)atoi(name.c_str()) <= all.size())
        name = all[(size_t)atoi(name.c_str()) - 1];
    const char *const why = !g_nnbDemoAsk ? "this program has no games" : g_nnbDemoMode == NNB_DEMOMODE_PLAY ? "one is being watched" : g_nnbDemoAsk(name.c_str());
    if (why)
        OSD_Printf("playdemo: %s cannot be played: %s.\n", name.c_str(), why);
    return OSDCMD_OK;
}

static const char *s_testCmd;
static double s_testFrom;
static void files_testCommand(void)
{
    if (!s_testCmd || !*s_testCmd || timerGetFractionalTicks() < s_testFrom + atoi(s_testCmd) * 1000.0)
        return;
    std::string const all = s_testCmd;
    size_t const colon = all.find(':'), semi = all.find(';');
    s_testCmd = semi == std::string::npos ? nullptr : s_testCmd + semi + 1;
    std::string const cmd = all.substr(colon + 1, semi == std::string::npos ? semi : semi - colon - 1);
    LOG_F(INFO, "Test: %s", cmd.c_str());
    OSD_Dispatch(cmd.c_str());
}
void NNB_DemoTestCommands(void)
{
    s_testCmd = getenv("NNB_DEMORECCMD");
    s_testFrom = timerGetFractionalTicks();
    g_osdBeforeQueued = files_testCommand;
}

static int files_cmdSpectate(osdcmdptr_t parm)
{
    if (parm->numparms != 1)
        return OSDCMD_SHOWHELP;
    if (const char *why = NNB_SpectatorRequest(parm->parms[0]))
        OSD_Printf("Cannot spectate: %s.\n", why);
    return OSDCMD_OK;
}

void NNB_DemoCommands(void)
{
    OSD_RegisterFunction("spectate", "spectate <host:port>: watch a match without joining as a player", files_cmdSpectate);
    OSD_RegisterFunction("record", "record [file]: records every match from now on as a demo (.dmo)", files_cmdRecord);
    OSD_RegisterFunction("stoprecord", "stoprecord: ends the recording", files_cmdStopRecord);
    OSD_RegisterFunction("demos", "demos: lists the demos in the game's folder", files_cmdDemos);
    OSD_RegisterFunction("playdemo", "playdemo <number, file or web address>: plays a demo or a live stream", files_cmdPlayDemo);
}

// ---------------------------------------------------------------------------
const char *NNB_DemoEnter(nnb_demoread_t *in)
{
    static std::string why;
    s_otherMods = false;
    nnb_demofiles_t files;
#ifdef __EMSCRIPTEN__
    NNB_DemoGetFiles(in, {}, NNB_DemoPageTell, &files);
#else
    NNB_DemoGetFiles(in, {}, nullptr, &files);
#endif
    if (!files.missing.empty())
        return (why = "it was recorded with " + files.missing + ", which was not found").c_str();
    for (auto const &f : files.folders)
        if (std::find(s_folders.begin(), s_folders.end(), f) == s_folders.end())
        {
            addsearchpath(f.c_str());
            s_folders.push_back(f);
        }
    // (A mod can not be loaded by a game that runs.)
    vfsusedfile_t const *used;
    int const n = vfsUsedFiles(&used);
    for (auto const &g : files.groups)
    {
        bool loaded = std::find(s_groups.begin(), s_groups.end(), g) != s_groups.end();
        for (int i = 0; i < n && !loaded; i++)
            loaded = used[i].group && NNB_DemoSameText(NNB_DemoBaseName(used[i].name), NNB_DemoBaseName(g.c_str()));
        s_otherMods = !loaded;
        if (!loaded)
            return (why = std::string("it was recorded with another mod: ") + NNB_DemoBaseName(g.c_str())).c_str();
    }
    return nullptr;
}
