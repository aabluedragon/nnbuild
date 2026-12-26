#pragma once

// The editor and skin exporter write the same uncompressed ZIP records.
// Names are UTF-8. Offsets and lengths are classic ZIP32.
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace nnbzip {

constexpr uint32_t zipLocal = 0x04034b50, zipCentral = 0x02014b50, zipEnd = 0x06054b50;

inline uint16_t get16(unsigned char const *data)
{
    return uint16_t(data[0]) | uint16_t(data[1]) << 8;
}

inline uint32_t get32(unsigned char const *data)
{
    return uint32_t(get16(data)) | uint32_t(get16(data + 2)) << 16;
}

inline void put16(std::ostream &out, uint32_t value)
{
    out.put(char(value));
    out.put(char(value >> 8));
}

inline void put32(std::ostream &out, uint32_t value)
{
    put16(out, value);
    put16(out, value >> 16);
}

struct ArchiveEntry
{
    std::string name;
    uint32_t offset = 0, compressed = 0, bytes = 0, crc = 0;
    uint16_t method = 0, flags = 0x800;
    bool directory = false;
};

inline void record(std::ostream &out, ArchiveEntry const &entry, bool central)
{
    put32(out, central ? zipCentral : zipLocal);
    if (central) put16(out, 0x314); // ZIP 2.0 with Unix attributes.
    put16(out, 20);
    put16(out, entry.flags);
    put16(out, entry.method);
    put16(out, 0);
    put16(out, 33); // 1980-01-01
    put32(out, entry.crc);
    put32(out, entry.compressed);
    put32(out, entry.bytes);
    put16(out, entry.name.size() + entry.directory);
    put16(out, 0);
    if (central)
    {
        put16(out, 0);
        put16(out, 0);
        put16(out, 0);
        put32(out, entry.directory ? (0040700u << 16) | 16 : 0100600u << 16);
        put32(out, entry.offset);
    }
    out << entry.name;
    if (entry.directory) out.put('/');
}

inline bool finish(std::ostream &out, std::vector<ArchiveEntry> const &entries, std::streamoff maxArchiveBytes)
{
    if (entries.size() > UINT16_MAX)
        return false;
    auto const central = out.tellp();
    for (auto const &entry : entries)
        record(out, entry, true);
    auto const end = out.tellp();
    if (central < 0 || end < 0 || end > maxArchiveBytes)
        return false;
    put32(out, zipEnd);
    put16(out, 0);
    put16(out, 0);
    put16(out, entries.size());
    put16(out, entries.size());
    put32(out, end - central);
    put32(out, central);
    put16(out, 0);
    return bool(out);
}

} // namespace nnbzip
