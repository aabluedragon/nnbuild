#include "nnbjs_sandbox.h"
#include "nnbsha256.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
# ifndef NOMINMAX
#  define NOMINMAX
# endif
# include <windows.h>
# include <direct.h>
# include <io.h>
#else
# include <unistd.h>
#endif

namespace nnbjs
{
namespace
{
constexpr char dataFolder[] = ".nnbuild-mod-data";
constexpr size_t maxFileBytes = 16 * 1024 * 1024;
constexpr size_t maxDataBytes = 32 * 1024 * 1024;
constexpr size_t maxEntries = 1024;

std::string lower(std::string value)
{
    for (char &c : value)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

std::string slashes(std::string value)
{
    std::replace(value.begin(), value.end(), '\\', '/');
    return value;
}

bool absolute(std::string const &path)
{
#ifdef _WIN32
    return path.size() >= 3 && path[1] == ':' && path[2] == '/';
#else
    return !path.empty() && path[0] == '/';
#endif
}

bool validName(std::string const &s)
{
    if (s.empty() || s.size() > 255 || s.back() == ' ' || s.back() == '.' ||
        s.find_first_of("\\/:*?\"<>|") != std::string::npos)
        return false;
    for (unsigned char c : s)
        if (c < 32 || c == 127) return false;
#ifdef _WIN32
    // Do not pass an alternate stream, DOS device or short-name alias to Win32.
    auto stem = lower(s.substr(0, s.find('.')));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (s.find('~') != std::string::npos || stem == "con" || stem == "prn" || stem == "aux" ||
        stem == "nul" || stem == "conin$" || stem == "conout$" ||
        ((!stem.compare(0, 3, "com") || !stem.compare(0, 3, "lpt")) &&
         ((stem.size() == 4 && stem[3] >= '0' && stem[3] <= '9') ||
          stem.substr(3) == "\xc2\xb9" || stem.substr(3) == "\xc2\xb2" || stem.substr(3) == "\xc2\xb3")))
        return false;
#endif
    return true;
}

// Normalize both styles of separator. Only module imports can walk up to a
// parent within the source root. Data files never need parent components.
bool relativeName(std::string const &input, bool module, std::string &out)
{
    if (input.empty() || input.size() > 4096 || input.front() == '/' || input.front() == '\\')
        return false;
    out.clear();
    size_t depth = 0;
    for (size_t i = 0; i < input.size();)
    {
        auto const end = input.find_first_of("/\\", i);
        auto const part = input.substr(i, end - i);
        i = end == std::string::npos ? input.size() : end + 1;
        if (part == "." || part.empty()) continue;
        if (module && part == ".." && depth)
        {
            --depth;
            out.resize(depth ? out.rfind('/') : 0);
            continue;
        }
        if (!validName(part) || ++depth > 32) return false;
        if (!out.empty()) out += '/';
        out += part;
    }
    if (out.empty()) out = ".";
    return true;
}

std::string parentOf(std::string const &name)
{
    auto const pos = name.rfind('/');
    if (pos == std::string::npos) return {};
    return name.substr(0, pos + (pos == 0 || (pos == 2 && name[1] == ':')));
}

#ifdef _WIN32
// Paths come from the UTF-8 JS API. Never let a multibyte code page or
// Windows device-name normalization reinterpret an already checked path.
std::wstring wide(std::string const &name)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.c_str(), -1, nullptr, 0);
    if (!n) return {};
    std::wstring result(n, 0);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.c_str(), -1, &result[0], n)) return {};
    result.pop_back();
    std::replace(result.begin(), result.end(), L'/', L'\\');
    return result;
}

std::string narrow(wchar_t const *name)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string result(n, 0);
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, &result[0], n, nullptr, nullptr)) return {};
    result.pop_back();
    return slashes(result);
}

bool inspect(HANDLE handle, Info &out)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    out.directory = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    out.size = (int64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    return out.directory || info.nNumberOfLinks == 1;
}
#else
bool inspect(struct stat const &s, Info &out)
{
    out.directory = S_ISDIR(s.st_mode);
    out.size = s.st_size;
    return out.directory || (S_ISREG(s.st_mode) && s.st_nlink == 1);
}
#endif

// All operations on a protected file go through a pinned parent. Never
// validate a path with realpath and then reopen an unchecked absolute name.
// Private data and executable modules use this same boundary.
class Node
{
    std::string leaf;
#ifdef _WIN32
    std::vector<HANDLE> parents;
    std::wstring path;
#else
    int parent = -1;
#endif
public:
    Node() = default;
    Node(Node const &) = delete;
    Node &operator=(Node const &) = delete;
    ~Node()
    {
#ifdef _WIN32
        for (auto handle : parents) CloseHandle(handle);
#else
        if (parent >= 0) close(parent);
#endif
    }

    bool bind(std::string const &root, std::string const &relative, bool createStorage = false)
    {
        if (!absolute(root) || relative.empty()) return false;
        std::string dir = root;
        if (dir.back() != '/') dir += '/';
        auto const slash = relative.rfind('/');
        if (slash != std::string::npos) dir += relative.substr(0, slash + 1);
        leaf = relative.substr(slash + 1);
        // Only the two host-selected private directories can be auto-created.
        auto const start = createStorage ? parentOf(parentOf(root)).size() : std::string::npos;
#ifdef _WIN32
        size_t pos = 3;
#else
        size_t pos = 1;
        parent = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (parent < 0) return false;
#endif
        while (pos < dir.size())
        {
            size_t const end = dir.find('/', pos);
            if (end == std::string::npos || end <= pos) return false;
            bool const make = pos > start && end <= root.size();
#ifdef _WIN32
            auto const name = wide(dir.substr(0, end));
            if (name.empty()) return false;
            if (make && !CreateDirectoryW(name.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                return false;
            HANDLE h = CreateFileW(name.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE) return false;
            parents.push_back(h);
            Info info;
            if (!inspect(h, info) || !info.directory) return false;
#else
            auto const name = dir.substr(pos, end - pos);
            if (make && mkdirat(parent, name.c_str(), 0700) && errno != EEXIST) return false;
            int next = openat(parent, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (next < 0) return false;
            close(parent);
            parent = next;
            if (make)
            {
                struct stat st{};
                if (fstat(parent, &st) || st.st_uid != geteuid() || (st.st_mode & 0022)) return false;
            }
#endif
            pos = end + 1;
        }
#ifdef _WIN32
        path = wide(leaf == "." ? dir : dir + leaf);
        if (path.empty()) return false;
#endif
        return true;
    }

    bool info(Info &out) const
    {
#ifdef _WIN32
        HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        bool ok = inspect(h, out);
        CloseHandle(h);
        return ok;
#else
        struct stat st{};
        return !fstatat(parent, leaf.c_str(), &st, AT_SYMLINK_NOFOLLOW) && inspect(st, out);
#endif
    }

    FILE *file(bool write, bool append = false) const
    {
        if (leaf == ".") return nullptr;
        // Truncate only after validating the open handle, including link count.
        Info info;
#ifdef _WIN32
        HANDLE h = CreateFileW(path.c_str(), write ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ,
            nullptr, write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) return nullptr;
        if (!inspect(h, info) || info.directory || (write && !append && !SetEndOfFile(h)))
        {
            CloseHandle(h);
            return nullptr;
        }
        int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), _O_BINARY |
            (write ? _O_WRONLY : _O_RDONLY) | (append ? _O_APPEND : 0));
        if (fd < 0) { CloseHandle(h); return nullptr; }
#else
        int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (write ? O_WRONLY | O_CREAT : O_RDONLY);
        int fd = openat(parent, leaf.c_str(), flags | (append ? O_APPEND : 0), 0600);
        if (fd < 0) return nullptr;
        struct stat st{};
        if (fstat(fd, &st) || !inspect(st, info) || info.directory || (write && !append && ftruncate(fd, 0)))
        {
            close(fd);
            return nullptr;
        }
#endif
        FILE *handle = fdopen(fd, write ? (append ? "ab" : "wb") : "rb");
        if (!handle) close(fd);
        return handle;
    }

    bool mkdir() const
    {
        Info existing;
        if (info(existing)) return existing.directory;
#ifdef _WIN32
        return CreateDirectoryW(path.c_str(), nullptr) != 0;
#else
        return !mkdirat(parent, leaf.c_str(), 0700);
#endif
    }

    bool remove() const
    {
        Info existing;
        if (!info(existing) || existing.directory) return false;
#ifdef _WIN32
        return DeleteFileW(path.c_str()) != 0;
#else
        return !unlinkat(parent, leaf.c_str(), 0);
#endif
    }

    bool rename(Node const &dest) const
    {
        Info existing;
        if (leaf == "." || dest.leaf == "." || !info(existing)) return false;
#ifdef _WIN32
        if (GetFileAttributesW(dest.path.c_str()) != INVALID_FILE_ATTRIBUTES && !dest.info(existing))
            return false;
        return MoveFileExW(path.c_str(), dest.path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
        struct stat st{};
        if (!fstatat(dest.parent, dest.leaf.c_str(), &st, AT_SYMLINK_NOFOLLOW) && !inspect(st, existing))
            return false;
        return !renameat(parent, leaf.c_str(), dest.parent, dest.leaf.c_str());
#endif
    }

    bool list(std::vector<std::string> &out) const
    {
#ifdef _WIN32
        Info dir;
        // Pin the final directory too. FindFirstFileW takes a path, so the
        // parent handles alone would leave this last component replaceable.
        HANDLE pin = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (pin == INVALID_HANDLE_VALUE) return false;
        if (!inspect(pin, dir) || !dir.directory) { CloseHandle(pin); return false; }
        WIN32_FIND_DATAW data{};
        auto const pattern = path + (path.back() == L'\\' ? L"*" : L"\\*");
        HANDLE h = FindFirstFileW(pattern.c_str(), &data);
        if (h == INVALID_HANDLE_VALUE)
        {
            bool const empty = GetLastError() == ERROR_FILE_NOT_FOUND;
            CloseHandle(pin);
            return empty;
        }
        do
        {
            std::string const name = narrow(data.cFileName);
            if (name != "." && name != "..") out.push_back(name);
        } while (out.size() <= maxEntries && FindNextFileW(h, &data));
        bool ok = GetLastError() == ERROR_NO_MORE_FILES;
        FindClose(h);
        CloseHandle(pin);
        return ok && out.size() <= maxEntries;
#else
        int fd = openat(parent, leaf.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) return false;
        DIR *dir = fdopendir(fd);
        if (!dir) { close(fd); return false; }
        errno = 0;
        while (auto entry = readdir(dir))
        {
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) out.emplace_back(entry->d_name);
            if (out.size() > maxEntries) break;
        }
        bool ok = !errno && out.size() <= maxEntries;
        closedir(dir);
        return ok;
#endif
    }
};

bool readFile(FILE *file, std::string &out)
{
    if (!file) return false;
    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = size >= 0 && size_t(size) <= maxFileBytes && !fseek(file, 0, SEEK_SET);
    if (ok)
    {
        out.resize(size);
        ok = !size || fread(&out[0], 1, out.size(), file) == out.size();
    }
    fclose(file);
    return ok;
}

// Count actual private data (including data left by earlier sessions). Never
// follow links. Fail closed if a file cannot be accounted for.
bool account(std::string const &root, std::string const &relative, size_t &count, size_t &bytes, int depth)
{
    if (depth > 32) return false;
    Node dir;
    std::vector<std::string> entries;
    if (!dir.bind(root, relative) || !dir.list(entries)) return false;
    for (auto const &name : entries)
    {
        if (!validName(name) || ++count > maxEntries) return false;
        auto const child = relative == "." ? name : relative + "/" + name;
        Node file;
        Info st;
        if (!file.bind(root, child) || !file.info(st)) return false;
        if (st.directory)
        {
            if (!account(root, child, count, bytes, depth + 1)) return false;
        }
        else
        {
            if (st.size < 0 || uint64_t(st.size) > maxDataBytes - bytes) return false;
            bytes += size_t(st.size);
        }
    }
    return true;
}

bool withinQuota(std::string const &root, Node const &file, size_t added, bool append)
{
    size_t count = 0, bytes = 0;
    if (!account(root, ".", count, bytes, 0)) return false;
    Info old;
    if (file.info(old))
    {
        if (old.directory || old.size < 0 || uint64_t(old.size) > bytes) return false;
        if (!append) bytes -= size_t(old.size);
        else if (uint64_t(old.size) + added > maxFileBytes) return false;
    }
    else if (count >= maxEntries) return false;
    return added <= maxFileBytes && added <= maxDataBytes - bytes;
}

// Relative paths are private by default. Explicit host filesystem grants
// restore legacy paths. The data: prefix always addresses private storage.
struct Target
{
    Node node;
    std::string host;
    bool bind(Sandbox const &sandbox, std::string const &path, bool write = false)
    {
        if (path.empty() || path.find('\0') != std::string::npos) return false;
        bool const data = !path.compare(0, 5, "data:");
        if (!data && sandbox.allows(Read))
        {
            if (write && !sandbox.allows(Write)) return false;
            host = path;
            return true;
        }
        std::string name;
        return relativeName(data ? path.substr(5) : path, false, name) &&
               node.bind(sandbox.storage(), name, true);
    }
};
} // namespace

unsigned permission(std::string const &name)
{
    if (name == "fs-read") return Read;
    if (name == "fs") return Read | Write;
    if (name == "network") return Network;
    if (name == "console") return Console;
    if (name == "chat") return Chat;
    return 0;
}

bool parsePermissions(std::string const &list, unsigned &grants)
{
    unsigned requested = 0;
    for (size_t pos = 0;;)
    {
        auto const comma = list.find(',', pos);
        unsigned p = permission(list.substr(pos, comma - pos));
        if (!p) return false;
        requested |= p;
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    grants = requested;
    return true;
}

bool isReserved(std::string const &path)
{
    auto const full = "/" + lower(slashes(path)) + "/";
    return full.find("/netcache/") != std::string::npos ||
           full.find(std::string("/") + dataFolder + "/") != std::string::npos;
}

bool isAutomatic(std::string const &path)
{
    return ("/" + lower(slashes(path)) + "/").find("/autojs/") != std::string::npos;
}

std::string canonicalPath(std::string const &path)
{
    if (path.empty() || path.find('\0') != std::string::npos) return {};
#ifdef _WIN32
    auto const name = wide(path);
    if (name.empty() || name.front() == L'\\' || name.find(L':', 2) != std::wstring::npos) return {};
    // Normalize short names even on XP. The actual open of each component
    // uses OPEN_REPARSE_POINT, so normalization does not authorize aliases.
    wchar_t expanded[4096], result[4096];
    auto const len = GetFullPathNameW(name.c_str(), 4096, expanded, nullptr);
    if (!len || len >= 4096) return {};
    auto const n = GetLongPathNameW(expanded, result, 4096);
    if (!n || n >= 4096) return {};
    std::string const full = narrow(result);
    return absolute(full) ? full : std::string{};
#else
    char *full = realpath(path.c_str(), nullptr);
    if (!full) return {};
    std::string result(full);
    free(full);
    return result;
#endif
}

std::string entryPath(std::string const &path)
{
    if (!isSource(path) || isReserved(path)) return {};
    auto const full = canonicalPath(path);
    if (!isSource(full) || isReserved(full)) return {};
    auto const dir = parentOf(full);
    auto const leaf = full.substr(full.rfind('/') + 1);
    Node file;
    Info st;
    return validName(leaf) && file.bind(dir, leaf) && file.info(st) && !st.directory ? full : std::string{};
}

// Shared by the debugger and loader. Never follow an auto-discovered
// directory or entry link into a different mod, operator folder or cache.
std::vector<std::string> autoEntries(std::string const &base)
{
    std::vector<std::string> entries, names;
    auto const root = canonicalPath(base);
    Node folder;
    if (root.empty() || isReserved(base) || isReserved(root) ||
        !folder.bind(root, "autojs") || !folder.list(names)) return entries;
    for (auto const &name : names)
    {
        if (!validName(name) || name.front() == '.' || isReserved(name)) continue;
        for (auto const index : {"/index.ts", "/index.js"})
        {
            auto const path = "autojs/" + name + index;
            Node file;
            Info st;
            if (!file.bind(root, path) || !file.info(st) || st.directory) continue;
            entries.push_back(root + (root.back() == '/' ? "" : "/") + path);
            break;
        }
    }
    return entries;
}

Sandbox::Sandbox(std::string const &home, std::string const &entry, bool project, unsigned granted,
                 std::string const &projectIdentity, std::vector<std::string> const &otherEntries)
    : grants(project || !absolute(entry) || isReserved(entry) || !projectIdentity.empty() ? 0u : granted)
{
    if (isReserved(entry) || isReserved(projectIdentity) || !absolute(entry) ||
        (allows(Server) && isAutomatic(entry))) return;
    sourceRoot = project ? entry : parentOf(entry);
    // An operator may run a mod from the game root with admin/ below it,
    // or an operator entry may have gameplay mods underneath its folder.
    // Exclude the nested entry's whole directory, or just its filename
    // when the two entries are siblings. Match case-insensitively too.
    auto const prefix = lower(sourceRoot + (sourceRoot.back() == '/' ? "" : "/"));
    for (auto const &other : otherEntries)
    {
        auto const path = lower(other);
        if (path.compare(0, prefix.size(), prefix)) continue;
        auto const slash = path.rfind('/');
        privateSources.push_back(slash + 1 == prefix.size() ? path : path.substr(0, slash + 1));
    }
    auto const base = canonicalPath(home);
    if (!absolute(base) || isReserved(base)) return;
    // Do not trust a mod to name its storage. The full canonical entry path
    // distinguishes equal basenames. Projects launched from ZIPs supply the
    // original archive identity instead of a random extraction directory.
    std::string identity = project ? "project:" : allows(Server) ? "server:" : "mod:";
    identity += projectIdentity.empty() ? entry : projectIdentity;
    dataRoot = base + (base.back() == '/' ? "" : "/") + dataFolder + "/" + NNB_SHA256({identity.begin(), identity.end()});
}

std::string Sandbox::resolve(std::string const &base, std::string const &name) const
{
    if (sourceRoot.empty() || name.empty() || isReserved(name)) return {};
    auto const prefix = sourceRoot.back() == '/' ? sourceRoot : sourceRoot + "/";
    auto path = slashes(name);
    if (absolute(path))
    {
        if (path.compare(0, prefix.size(), prefix)) return {};
        path.erase(0, prefix.size());
    }
    else
    {
        if (path.front() == '/' || path.find(':') != std::string::npos) return {};
        if (!base.compare(0, prefix.size(), prefix))
            path = base.substr(prefix.size(), base.rfind('/') + 1 - prefix.size()) + path;
    }
    std::string relative;
    if (!relativeName(path, true, relative) || !isSource(relative) || isReserved(relative)) return {};
    if (grants && isAutomatic(relative)) return {};
    auto const result = prefix + relative;
    if (!privateSources.empty())
    {
        auto const key = lower(result);
        for (auto const &other : privateSources)
            if (other.back() == '/' ? !key.compare(0, other.size(), other) : key == other)
                return {};
    }
    return result;
}

bool Sandbox::source(std::string const &path, std::string &out) const
{
    if (sourceRoot.empty() || path.empty() || path != resolve({}, path)) return false;
    Node file;
    return file.bind(sourceRoot, path.substr(sourceRoot.size() + (sourceRoot.back() != '/'))) &&
           readFile(file.file(false), out);
}

bool Sandbox::read(std::string const &path, std::string &out) const
{
    Target t;
    return t.bind(*this, path) && readFile(t.host.empty() ? t.node.file(false) : fopen(t.host.c_str(), "rb"), out);
}

bool Sandbox::write(std::string const &path, std::string const &data, bool append) const
{
    Target t;
    if (!t.bind(*this, path, true)) return false;
    if (t.host.empty() && !withinQuota(dataRoot, t.node, data.size(), append)) return false;
    FILE *f = t.host.empty() ? t.node.file(true, append) : fopen(t.host.c_str(), append ? "ab" : "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return !fclose(f) && ok;
}

bool Sandbox::remove(std::string const &path) const
{
    Target t;
    return t.bind(*this, path, true) && (t.host.empty() ? t.node.remove() : !unlink(t.host.c_str()));
}

bool Sandbox::rename(std::string const &from, std::string const &to) const
{
    Target a, b;
    if (!a.bind(*this, from, true) || !b.bind(*this, to, true) || a.host.empty() != b.host.empty()) return false;
    return a.host.empty() ? a.node.rename(b.node) : !::rename(a.host.c_str(), b.host.c_str());
}

bool Sandbox::mkdir(std::string const &path) const
{
    Target t;
    if (!t.bind(*this, path, true)) return false;
    if (t.host.empty())
    {
        Info existing;
        if (t.node.info(existing)) return existing.directory;
        return withinQuota(dataRoot, t.node, 0, false) && t.node.mkdir();
    }
#ifdef _WIN32
    if (!_mkdir(t.host.c_str())) return true;
#else
    if (!::mkdir(t.host.c_str(), 0755)) return true;
#endif
    Info existing;
    return errno == EEXIST && info(path, existing) && existing.directory;
}

bool Sandbox::info(std::string const &path, Info &out) const
{
    Target t;
    if (!t.bind(*this, path)) return false;
    if (t.host.empty()) return t.node.info(out);
    struct stat st{};
    if (stat(t.host.c_str(), &st)) return false;
    out = {st.st_size, S_ISDIR(st.st_mode)};
    return true;
}

bool Sandbox::list(std::string const &path, std::vector<std::string> &out) const
{
    Target t;
    if (!t.bind(*this, path)) return false;
    if (t.host.empty()) return t.node.list(out);
    auto dir = opendir(t.host.c_str());
    if (!dir) return false;
    while (auto entry = readdir(dir))
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) out.emplace_back(entry->d_name);
    closedir(dir);
    return true;
}
}
