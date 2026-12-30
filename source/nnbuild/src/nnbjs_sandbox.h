// The JS host's file and permission boundary. Uses the OS directly, never the
// game's search paths, archive mounts or network file bindings.
#pragma once

#include "../../glue/nnbscriptpath.h"
#include <cstdint>
#include <string>
#include <vector>

namespace nnbjs
{
enum Permission : unsigned
{
    Read = 1, Write = 2, Network = 4, Console = 8, Chat = 16, Server = 32
};

// Only raw local launch arguments can create these grants. Server is a
// separate entry point and is never a requestable permission.
unsigned permission(std::string const &name);
bool parsePermissions(std::string const &list, unsigned &grants);
bool isReserved(std::string const &path);
bool isAutomatic(std::string const &path);
std::string canonicalPath(std::string const &path);
std::string entryPath(std::string const &path);
std::vector<std::string> autoEntries(std::string const &base);

struct Info
{
    int64_t size = 0;
    bool directory = false;
};

class Sandbox
{
public:
    // entry is a canonical script filename, or a project's canonical root.
    Sandbox(std::string const &home, std::string const &entry, bool project, unsigned granted,
            std::string const &projectIdentity = {}, std::vector<std::string> const &otherEntries = {});

    const unsigned grants;
    bool allows(Permission p) const { return (grants & p) == p; }

    std::string const &root() const { return sourceRoot; }
    std::string const &storage() const { return dataRoot; }
    // A module is always loaded from the script's own source tree, even
    // when the script was granted access to host data files.
    std::string resolve(std::string const &base, std::string const &name) const;
    bool source(std::string const &path, std::string &out) const;

    bool read(std::string const &path, std::string &out) const;
    bool write(std::string const &path, std::string const &data, bool append) const;
    bool remove(std::string const &path) const;
    bool rename(std::string const &from, std::string const &to) const;
    bool mkdir(std::string const &path) const;
    bool info(std::string const &path, Info &out) const;
    bool list(std::string const &path, std::vector<std::string> &out) const;

private:
    std::string sourceRoot, dataRoot;
    std::vector<std::string> privateSources;
};
}
