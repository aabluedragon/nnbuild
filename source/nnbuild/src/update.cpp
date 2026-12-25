// --update: NNBuild gets its latest release and takes its own place.
//
//   nnbuild --update              updates, says what it did, and ends
//   nnbuild --update <options>    updates if there is something newer, and then
//                                 starts as if --update had not been there (also
//                                 when there was no way to update: no network)
//
// The release is the latest one on GitHub. Its file for this system is
// downloaded, compared with the size and the SHA-256 that GitHub gives for it,
// and unpacked beside the program; only when all of that is done are the files
// swapped, and swapped back if one of them can not be. Settings, saved games and
// game data are not touched.
//
// For tests, NNB_UPDATE_URL is asked in place of GitHub.

#include "compat.h"
#include "baselayer.h"
#include "log.h"
#include "nnbhttp.h"
#include "nnbstate.h"
#include "sjson.h"
#include "miniz.h"
#include "../../glue/nnbdefaults.h"
#include "update.h"

#include <string>
#include <vector>

#include <errno.h>
#include <sys/stat.h>

#ifdef _WIN32
# define NEED_PROCESS_H
# include "windows_inc.h"
# include <io.h>
#else
# include <fcntl.h>
# if defined(__linux__) || defined(__APPLE__)
#  include <sys/file.h>
# endif
# include <sys/wait.h>
# include <unistd.h>
# ifdef __APPLE__
#  include <mach-o/dyld.h>
# endif
#endif

static char const s_latest[] = "https://api.github.com/repos/aabluedragon/nnbuild/releases/latest";

#if defined _WIN32 && (defined _M_X64 || defined __x86_64__)
static char const s_asset[] = "nnbuild-windows-x64.zip";
#elif defined _WIN32 && (defined _M_IX86 || defined __i386__)
static char const s_asset[] = "nnbuild-windows-x86.zip";
#elif defined __APPLE__ && (defined __aarch64__ || defined __arm64__)
static char const s_asset[] = "nnbuild-macos-arm64.zip";
#elif defined __APPLE__ && defined __x86_64__
static char const s_asset[] = "nnbuild-macos-x64.zip";
#elif defined __linux__ && !defined __ANDROID__ && defined __x86_64__
static char const s_asset[] = "nnbuild-linux-x64.tar.gz";
#elif defined __linux__ && !defined __ANDROID__ && defined __aarch64__
static char const s_asset[] = "nnbuild-linux-arm64.tar.gz";
#elif defined __linux__ && !defined __ANDROID__ && defined __arm__
static char const s_asset[] = "nnbuild-linux-armv7l.tar.gz";
#else
static char const s_asset[] = "";
#endif

typedef std::vector<uint8_t> bytes_t;

// ---- SHA-256 ----
static std::string up_sha256(const bytes_t &data)
{
    static uint32_t const k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
        0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
        0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
        0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
        0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    auto const turn = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    bytes_t tail(data.end() - (ptrdiff_t)(data.size() % 64), data.end());
    tail.push_back(0x80);
    while (tail.size() % 64 != 56)
        tail.push_back(0);
    for (int i = 7; i >= 0; i--)
        tail.push_back((uint8_t)(((uint64_t)data.size() * 8) >> (8 * i)));
    size_t const whole = data.size() / 64, blocks = whole + tail.size() / 64;
    for (size_t b = 0; b < blocks; b++)
    {
        uint8_t const *const p = b < whole ? &data[b * 64] : &tail[(b - whole) * 64];
        uint32_t w[64], s[8];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ (w[i - 2] >> 10));
        memcpy(s, h, sizeof(s));
        for (int i = 0; i < 64; i++)
        {
            uint32_t const a = s[7] + (turn(s[4], 6) ^ turn(s[4], 11) ^ turn(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
            uint32_t const c = (turn(s[0], 2) ^ turn(s[0], 13) ^ turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            memmove(s + 1, s, 7 * sizeof(s[0]));
            s[4] += a;
            s[0] = a + c;
        }
        for (int i = 0; i < 8; i++)
            h[i] += s[i];
    }
    char text[65];
    for (int i = 0; i < 8; i++)
        snprintf(text + i * 8, 9, "%08x", h[i]);
    return text;
}

// ---- files ----
#ifdef _WIN32
static std::wstring up_wide(const std::string &s)
{
    int const n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring out((size_t)max(n, 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &out[0], n);
    out.resize(wcslen(out.c_str()));
    return out;
}
static bool up_rename(const std::string &from, const std::string &to) { return MoveFileExW(up_wide(from).c_str(), up_wide(to).c_str(), MOVEFILE_REPLACE_EXISTING) != 0; }
static bool up_remove(const std::string &path) { return DeleteFileW(up_wide(path).c_str()) != 0; }
static bool up_exists(const std::string &path) { return GetFileAttributesW(up_wide(path).c_str()) != INVALID_FILE_ATTRIBUTES; }
static FILE *up_create(const std::string &path) { return _wfopen(up_wide(path).c_str(), L"wb"); }
#else
static bool up_rename(const std::string &from, const std::string &to) { return !rename(from.c_str(), to.c_str()); }
static bool up_remove(const std::string &path) { return !remove(path.c_str()); }
static bool up_exists(const std::string &path) { struct stat st; return !lstat(path.c_str(), &st); }
static FILE *up_create(const std::string &path) { return fopen(path.c_str(), "wb"); }
#endif

static bool up_write(const std::string &path, const bytes_t &data, bool program)
{
    FILE *const f = up_create(path);
    if (!f)
        return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = !fflush(f) && ok;
#ifndef _WIN32
    ok = !fsync(fileno(f)) && ok;
#endif
    ok = !fclose(f) && ok;
#ifndef _WIN32
    ok = !chmod(path.c_str(), program ? 0755 : 0644) && ok;
#else
    UNREFERENCED_PARAMETER(program);
#endif
    if (!ok)
        up_remove(path);
    return ok;
}

// Where this program is, its links followed.
static std::string up_findProgram(void)
{
#ifdef _WIN32
    std::wstring w(32768, L'\0');
    DWORD const n = GetModuleFileNameW(nullptr, &w[0], (DWORD)w.size());
    if (!n || n >= w.size())
        return std::string();
    int const size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)n, nullptr, 0, nullptr, nullptr);
    std::string out((size_t)size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)n, &out[0], size, nullptr, nullptr);
    return out;
#elif defined __APPLE__
    char path[4096];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size))
        return std::string();
    char *const real = realpath(path, nullptr);
    std::string const out = real ? real : path;
    free(real);
    return out;
#else
    char path[4096];
    ssize_t const n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    return n > 0 ? std::string(path, (size_t)n) : std::string();
#endif
}

// Several dedicated servers can share an installation. On Linux, after
// another instance updates it, /proc/self/exe acquires a " (deleted)"
// suffix. Keep the resolved launch path from before that change.
static std::string const &up_program()
{
    static std::string const program = up_findProgram();
    return program;
}

// Serialize writers to the whole release directory, including data files.
// Never block a running server waiting for another server's download.
struct up_lock_t
{
    bool acquired;
    explicit up_lock_t(std::string const &program)
    {
        std::string const dir = program.substr(0, program.find_last_of("/\\") + 1);
#ifdef _WIN32
        handle = CreateFileW(up_wide(dir + ".nnbuild-update.lock").c_str(), GENERIC_WRITE | DELETE,
                             0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        acquired = handle != INVALID_HANDLE_VALUE;
#elif defined(__linux__) || defined(__APPLE__)
        fd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        acquired = fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;
#else
        acquired = false;
#endif
    }
#ifdef _WIN32
    HANDLE handle;
    ~up_lock_t() { if (acquired) CloseHandle(handle); }
#elif defined(__linux__) || defined(__APPLE__)
    int fd;
    ~up_lock_t() { if (fd >= 0) close(fd); }
#endif
    up_lock_t(up_lock_t const &) = delete;
    up_lock_t &operator=(up_lock_t const &) = delete;
};

// ---- archives ----
struct upfile_t { std::string name; bytes_t data; bool program; };

// The name without the folder all of the archive is in, or "" for one that does
// not stay below it.
static std::string up_inner(const std::string &name)
{
    size_t const cut = name.find('/');
    std::string const out = cut == std::string::npos ? std::string() : name.substr(cut + 1);
    if (out.empty() || out[0] == '/' || out.back() == '/' || out.find("..") != std::string::npos || out.find_first_of("\\:") != std::string::npos)
        return std::string();
    return out;
}

static bool up_inflate(const uint8_t *from, size_t n, bytes_t &out, size_t size)
{
    out.resize(size);
    return tinfl_decompress_mem_to_mem(out.data(), size, from, n, 0) == size;
}

static bool up_unzip(const bytes_t &zip, std::vector<upfile_t> &files)
{
    size_t const n = zip.size();
    size_t end = n >= 22 ? n - 22 : 0;
    while (end > 0 && n - end < 22 + 65535 && memcmp(&zip[end], "PK\5\6", 4))
        end--;
    if (n < 22 || memcmp(&zip[end], "PK\5\6", 4))
        return false;
    int const count = (int)NNB_StateGet16(&zip[end + 10]);
    size_t at = NNB_StateGet32(&zip[end + 16]);
    for (int i = 0; i < count; i++)
    {
        if (at + 46 > n || memcmp(&zip[at], "PK\1\2", 4))
            return false;
        uint32_t const method = NNB_StateGet16(&zip[at + 10]), packed = NNB_StateGet32(&zip[at + 20]), size = NNB_StateGet32(&zip[at + 24]);
        uint32_t const name = NNB_StateGet16(&zip[at + 28]), more = NNB_StateGet16(&zip[at + 30]) + NNB_StateGet16(&zip[at + 32]);
        size_t const head = NNB_StateGet32(&zip[at + 42]);
        if (at + 46 + name > n || head + 30 > n)
            return false;
        upfile_t f;
        f.name = up_inner(std::string((const char *)&zip[at + 46], name));
        f.program = false;
        at += 46 + (size_t)name + more;
        if (f.name.empty())
            continue;
        size_t const from = head + 30 + NNB_StateGet16(&zip[head + 26]) + NNB_StateGet16(&zip[head + 28]);
        if (from > n || packed > n - from || size > (256u << 20))
            return false;
        if (!method && packed == size)
            f.data.assign(zip.begin() + (ptrdiff_t)from, zip.begin() + (ptrdiff_t)(from + size));
        else if (method != 8 || !up_inflate(&zip[from], packed, f.data, size))
            return false;
        files.push_back(std::move(f));
    }
    return !files.empty();
}

static bool up_untar(const bytes_t &gz, std::vector<upfile_t> &files)
{
    size_t at = 10;
    if (gz.size() < 18 || gz[0] != 0x1f || gz[1] != 0x8b || gz[2] != 8)
        return false;
    if (gz[3] & 4) at += 2 + (size_t)NNB_StateGet16(&gz[at]);
    for (int bit : { 8, 16 })
        if (gz[3] & bit)
        {
            while (at < gz.size() && gz[at]) at++;
            at++;
        }
    if (gz[3] & 2) at += 2;
    uint32_t const size = NNB_StateGet32(&gz[gz.size() - 4]);
    bytes_t tar;
    if (at + 8 > gz.size() || size > (512u << 20) || !up_inflate(&gz[at], gz.size() - at - 8, tar, size))
        return false;
    for (at = 0; at + 512 <= tar.size() && tar[at];)
    {
        auto const field = [&](int from, int n) { std::string s((const char *)&tar[at + (size_t)from], (size_t)n); return s.substr(0, s.find('\0')); };
        size_t const n = strtoul(field(124, 12).c_str(), nullptr, 8);
        char const kind = (char)tar[at + 156];
        upfile_t f;
        f.name = up_inner(field(345, 155).empty() ? field(0, 100) : field(345, 155) + "/" + field(0, 100));
        f.program = (strtoul(field(100, 8).c_str(), nullptr, 8) & 0100) != 0;
        at += 512;
        if (n > tar.size() - at)
            return false;
        if ((kind == '0' || !kind) && !f.name.empty())
        {
            f.data.assign(tar.begin() + (ptrdiff_t)at, tar.begin() + (ptrdiff_t)(at + n));
            files.push_back(std::move(f));
        }
        at += (n + 511) & ~(size_t)511;
    }
    return !files.empty();
}

// ---- putting them in place ----
struct upswap_t { std::string path; bool had, swapped; };

static std::string up_swapAll(std::vector<upswap_t> &all)
{
    for (auto &s : all)
    {
        up_remove(s.path + ".old");
        if ((s.had && !up_rename(s.path, s.path + ".old")) || !up_rename(s.path + ".new", s.path))
        {
            std::string const why = s.path + " could not be replaced";
            if (s.had && !up_exists(s.path))
                up_rename(s.path + ".old", s.path);
            for (auto const &back : all)
            {
                if (back.swapped)
                {
                    up_remove(back.path);
                    if (back.had)
                        up_rename(back.path + ".old", back.path);
                }
                up_remove(back.path + ".new");
            }
            return why + "; nothing was changed";
        }
        s.swapped = true;
    }
    for (auto const &s : all)
        up_remove(s.path + ".old");        // (Windows keeps the one that runs: up_tidy)
    return std::string();
}

#ifndef _WIN32
// Runs a program without a word. Its exit status, or -1.
static int up_run(std::vector<std::string> const &args)
{
    pid_t const pid = fork();
    if (!pid)
    {
        int const null = open("/dev/null", O_RDWR);
        for (int i = 0; null >= 0 && i < 3; i++)
            dup2(null, i);
        std::vector<char *> argv;
        for (auto const &a : args)
            argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        execv(argv[0], argv.data());
        _exit(127);
    }
    int status = -1;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
}
#endif

#ifdef __APPLE__
// The program is in a bundle, which is signed as a whole and replaced as one.
static std::string up_bundle(const bytes_t &zip, const std::string &bundle, nnb_updatepermit_t const &permit)
{
    std::string const dir = bundle.substr(0, bundle.rfind('/')), work = dir + "/.nnbuild-update";
    up_run({ "/bin/rm", "-rf", work });
    if (mkdir(work.c_str(), 0755) || !up_write(work + "/new.zip", zip, false))
        return "there is no writing in " + dir;
    std::string top = s_asset;
    top.resize(top.size() - 4);
    std::string const fresh = work + "/" + top + "/NNBuild.app";
    std::string why;
    if (up_run({ "/usr/bin/ditto", "-x", "-k", work + "/new.zip", work }) || !up_exists(fresh + "/Contents/MacOS/nnbuild"))
        why = "what was downloaded could not be unpacked";
    else if (permit && !permit())
        why = "the server is no longer idle";
    else if (!up_rename(bundle, work + "/old.app"))
        why = bundle + " could not be replaced; nothing was changed";
    else if (!up_rename(fresh, bundle))
    {
        up_rename(work + "/old.app", bundle);
        why = bundle + " could not be replaced; nothing was changed";
    }
    up_run({ "/bin/rm", "-rf", work });
    return why;
}
#endif

static std::string up_install(const bytes_t &data, const std::string &program, nnb_updatepermit_t const &permit)
{
    size_t const cut = program.find_last_of("/\\");
    std::string const dir = program.substr(0, cut + 1), own = program.substr(cut + 1);
#ifdef __APPLE__
    size_t const app = program.rfind(".app/Contents/MacOS/");
    if (app != std::string::npos)
        return up_bundle(data, program.substr(0, app + 4), permit);
#endif
    std::vector<upfile_t> files;
    bool const tar = !memcmp(s_asset + strlen(s_asset) - 3, ".gz", 3);
    if (!(tar ? up_untar(data, files) : up_unzip(data, files)))
        return "what was downloaded could not be unpacked";
    // In the folder a release was unpacked into, all of its files are replaced.
    // Where somebody put the program alone, it stays alone.
    bool const release = up_exists(dir + "eduke32.dat");
    std::vector<upswap_t> all;
    bool found = false;
    for (auto const &f : files)
    {
        std::string name = f.name;
        bool isProgram = f.program;
        size_t const inBundle = name.rfind(".app/Contents/MacOS/nnbuild");
        if (name == "nnbuild" || name == "nnbuild.exe" || (inBundle != std::string::npos && inBundle + 27 == name.size()))
            name = own, found = isProgram = true;
        else if (name.find('/') != std::string::npos || (!release && !up_exists(dir + name)))
            continue;
        std::string const path = dir + name;
        if (!up_write(path + ".new", f.data, isProgram))
        {
            for (auto const &s : all)
                up_remove(s.path + ".new");
            return "there is no writing in " + dir;
        }
        all.push_back({ path, up_exists(path), false });
#ifdef __linux__
        // (A program this system can not start is of no use in this one's place.)
        if (name == own && up_run({ path + ".new", "--version" }))
        {
            for (auto const &s : all)
                up_remove(s.path + ".new");
            return "the new program does not start on this system: it needs newer libraries than there are here";
        }
#endif
    }
    if (!found || (permit && !permit()))
    {
        for (auto const &s : all)
            up_remove(s.path + ".new");
        return found ? "the server is no longer idle" : "the program was not in what was downloaded";
    }
    return up_swapAll(all);
}

// ---------------------------------------------------------------------------
// 1.0.9 comes before 1.0.10.
static int up_compare(const char *a, const char *b)
{
    while (*a || *b)
    {
        char *enda, *endb;
        long const x = strtol(a, &enda, 10), y = strtol(b, &endb, 10);
        if (x != y)
            return x < y ? -1 : 1;
        a = *enda == '.' ? enda + 1 : "";
        b = *endb == '.' ? endb + 1 : "";
    }
    return 0;
}

static bool up_get(const char *url, const char *what, int64_t size, nnb_updatetell_t tell,
                   nnb_updatepermit_t const &permit, bytes_t &out, std::string &why)
{
    nnb_httprequest_t r;
    r.url = url;
    r.headers.push_back("Accept: application/vnd.github+json, application/octet-stream");
    nnb_http_t *const h = NNB_HttpStart(r);
    bool go = true;
    while (go && !NNB_HttpDone(h))
    {
        NNB_HttpNap();
        NNB_HttpTake(h, out);
        go = (!permit || permit()) && out.size() < (1u << 29)
            && (!tell || !what || tell(what, (int64_t)out.size(), size));
    }
    NNB_HttpTake(h, out);
    int const status = NNB_HttpStatus(h);
    if (go && permit && !permit())
        go = false;
    if (!go)
        why = "it was given up";
    else if (!NNB_HttpError(h).empty())
        why = NNB_HttpError(h);
    else if (status == 403 || status == 429)
        why = "GitHub has been asked too often from here; try again in an hour";
    else if (status != 200)
        why = "the web server answered " + std::to_string(status);
    else if (what && tell && !tell(what, (int64_t)out.size(), size))
        why = "it was given up";
    NNB_HttpFree(h);
    return why.empty();
}

nnb_update_t NNB_Update(nnb_updatetell_t tell, nnb_updatepermit_t const &permit)
{
    nnb_update_t u;
    u.result = nnb_update_t::FAILED;
    std::string const program = u.program = up_program();
    if (!s_asset[0] || program.empty())
    {
        u.text = "There is no ready-made NNBuild for this system to update to. Build it from its source.";
        return u;
    }
    const char *const url = getenv("NNB_UPDATE_URL") ? getenv("NNB_UPDATE_URL") : s_latest;
    std::string const cannot = "NNBuild could not be updated: ";
    std::string why, from, sum;
    bytes_t body;
    int64_t size = 0;
    if (!up_get(url, nullptr, -1, tell, permit, body, why))
    {
        u.text = cannot + why + ".";
        return u;
    }
    body.push_back(0);
    sjson_context *const ctx = sjson_create_context(0, 0, nullptr);
    if (sjson_node *const root = sjson_decode(ctx, (const char *)body.data()))
    {
        u.version = sjson_get_string(root, "tag_name", "");
        u.version.erase(0, strcspn(u.version.c_str(), "0123456789"));
        if (sjson_node *const assets = sjson_find_member(root, "assets"))
        {
            sjson_node *a;
            sjson_foreach(a, assets)
                if (!strcmp(sjson_get_string(a, "name", ""), s_asset))
                {
                    from = sjson_get_string(a, "browser_download_url", "");
                    sum = sjson_get_string(a, "digest", "");
                    size = (int64_t)sjson_get_double(a, "size", 0);
                }
        }
    }
    sjson_destroy_context(ctx);
    if (u.version.empty())
    {
        u.text = cannot + "the answer about the latest release was not understood.";
        return u;
    }
    int const order = up_compare(u.version.c_str(), NNB_VERSION);
    if (order <= 0)
    {
        u.result = nnb_update_t::LATEST;
        u.text = order ? "NNBuild " NNB_VERSION " is newer than the latest release, " + u.version + "." : std::string("NNBuild " NNB_VERSION " is the latest version.");
        return u;
    }
    if (from.empty() || sum.compare(0, 7, "sha256:"))
    {
        u.text = cannot + u.version + " has no " + s_asset + " (yet).";
        return u;
    }
    up_lock_t const lock(program);
    if (!lock.acquired)
    {
        u.result = nnb_update_t::BUSY;
        u.text = cannot + "the installation folder is busy or cannot be locked.";
        return u;
    }
    // Is there any use in downloading it?
    std::string const probe = program + ".new";
    if (!up_write(probe, bytes_t(), false))
    {
        u.text = cannot + "there is no writing in the folder it is in (" + program.substr(0, program.find_last_of("/\\")) + ").";
        return u;
    }
    up_remove(probe);
    LOG_F(INFO, "Updating NNBuild from " NNB_VERSION " to %s: %s", u.version.c_str(), from.c_str());
    body.clear();
    std::string const what = "NNBuild " + u.version;
    if (permit && tell)
        tell(what.c_str(), 0, size);
    if (up_get(from.c_str(), what.c_str(), size, tell, permit, body, why))
    {
        if ((int64_t)body.size() != size || up_sha256(body) != sum.substr(7))
            why = "what was downloaded is not what was released (its checksum differs)";
        else
            why = up_install(body, program, permit);
    }
    if (!why.empty())
    {
        u.text = cannot + why + ".";
        return u;
    }
    u.result = nnb_update_t::UPDATED;
    u.text = "NNBuild was updated from " NNB_VERSION " to " + u.version + ".";
    return u;
}

void NNB_UpdateTidy(void)
{
    (void)up_program();
#ifdef _WIN32
    // The program that updated itself could not delete what it was running from.
    std::string const old = up_program() + ".old";
    if (up_exists(old))
        up_remove(old);
#endif
}
