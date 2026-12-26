#pragma once

// Shared ZIP32 reader for projects and skins. Validate the entire directory
// before reading any payload. Both stored and raw deflate entries can have
// data descriptors. The central size bounds writes even for corrupt streams.
#include "nnbzip.h"
#include "miniz.h"
#include <algorithm>
#include <istream>
#include <set>

namespace nnbzip {

inline std::string lowerPath(std::string path)
{
    for (auto &ch : path)
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
    return path;
}

inline bool validPath(std::string const &path)
{
    if (path.empty() || path.size() >= BMAX_PATH - 1 || path.back() == '/')
        return false;
    for (unsigned char c : path)
        if (c < 32 || c == '\\' || c == ':' || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*')
            return false;
    for (size_t begin = 0, end; begin < path.size(); begin = end + 1)
    {
        end = path.find('/', begin);
        if (end == std::string::npos) end = path.size();
        if (end == begin || path[end - 1] == '.' || path[end - 1] == ' ' || end - begin > 255)
            return false;
        auto component = lowerPath(path.substr(begin, end - begin));
        auto const dot = component.find('.');
        if (dot != std::string::npos) component.resize(dot);
        if (component == "con" || component == "nul" || component == "prn" || component == "aux" ||
            (component.size() == 4 && (component.compare(0, 3, "com") == 0 || component.compare(0, 3, "lpt") == 0) &&
             component[3] >= '1' && component[3] <= '9'))
            return false;
    }
    return true;
}

inline bool readDirectory(std::istream &in, std::vector<ArchiveEntry> &files, uint32_t &central,
                          uint32_t maxArchiveBytes, unsigned maxAssets)
{
    in.seekg(0, std::ios::end);
    auto const length = in.tellg();
    if (length < 22 || length > maxArchiveBytes)
        return false;
    size_t const size = std::min<std::streamoff>(length, 65557);
    std::vector<unsigned char> tail(size);
    in.seekg(length - std::streamoff(size));
    if (!in.read(reinterpret_cast<char *>(tail.data()), size))
        return false;
    int footer = size - 22;
    while (footer >= 0 && (get32(&tail[footer]) != zipEnd || footer + 22u + get16(&tail[footer + 20]) != size))
        --footer;
    if (footer < 0)
        return false;
    auto const end = &tail[footer];
    uint32_t const directorySize = get32(end + 12);
    unsigned const entries = get16(end + 10);
    central = get32(end + 16);
    if (!entries || entries > maxAssets || get16(end + 4) || get16(end + 6) || get16(end + 8) != entries ||
        uint64_t(central) + directorySize != uint64_t(length) - size + footer)
        return false;

    in.seekg(central);
    std::set<std::string> names;
    uint64_t unpacked = 0;
    for (unsigned i = 0; i < entries; ++i)
    {
        unsigned char header[46];
        if (!in.read(reinterpret_cast<char *>(header), sizeof(header)) || get32(header) != zipCentral)
            return false;
        ArchiveEntry entry;
        entry.flags = get16(header + 8);
        entry.method = get16(header + 10);
        entry.crc = get32(header + 16);
        entry.compressed = get32(header + 20);
        entry.bytes = get32(header + 24);
        entry.offset = get32(header + 42);
        uint16_t const nameSize = get16(header + 28);
        auto const mode = get16(header + 40) & 0170000;
        if (!nameSize || nameSize >= BMAX_PATH || get16(header + 34) ||
            (entry.flags & ~0x80e) || (entry.method != 0 && entry.method != 8) ||
            (mode && mode != 0040000 && mode != 0100000) ||
            entry.offset >= central || uint64_t(entry.compressed) + entry.offset > central)
            return false;
        entry.name.resize(nameSize);
        if (!in.read(&entry.name[0], nameSize))
            return false;
        entry.directory = entry.name.back() == '/';
        if (entry.directory)
            entry.name.pop_back();
        if (!validPath(entry.name) || !names.insert(lowerPath(entry.name)).second ||
            (entry.directory && entry.bytes) || (!entry.method && entry.compressed != entry.bytes))
            return false;
        unpacked += entry.bytes;
        if (unpacked > maxArchiveBytes)
            return false;
        in.seekg(get16(header + 30) + get16(header + 32), std::ios::cur);
        files.push_back(std::move(entry));
    }
    return in.tellg() == std::streamoff(uint64_t(central) + directorySize);
}

inline bool extract(std::istream &in, std::ostream &out, ArchiveEntry const &entry, uint32_t central)
{
    in.seekg(entry.offset);
    unsigned char local[30];
    if (!in.read(reinterpret_cast<char *>(local), sizeof(local)) || get32(local) != zipLocal ||
        get16(local + 6) != entry.flags || get16(local + 8) != entry.method || get16(local + 26) != entry.name.size())
        return false;
    std::string name(entry.name.size(), '\0');
    if (!in.read(&name[0], name.size()) || name != entry.name)
        return false;
    in.seekg(get16(local + 28), std::ios::cur);
    if (!in || uint64_t(in.tellg()) + entry.compressed > central)
        return false;

    unsigned char input[32768], output[32768];
    uint32_t left = entry.compressed, bytes = 0, crc = 0;
    auto write = [&](unsigned char const *data, size_t size) {
        if (size > entry.bytes - bytes)
            return false;
        out.write(reinterpret_cast<const char *>(data), size);
        crc = mz_crc32(crc, data, size);
        bytes += size;
        return bool(out);
    };
    if (entry.method == 0)
    {
        while (left)
        {
            size_t const length = std::min<size_t>(left, sizeof(input));
            if (!in.read(reinterpret_cast<char *>(input), length) || !write(input, length))
                return false;
            left -= length;
        }
    }
    else
    {
        mz_stream stream{};
        if (mz_inflateInit2(&stream, -MZ_DEFAULT_WINDOW_BITS) != MZ_OK)
            return false;
        int result = MZ_OK;
        do
        {
            if (!stream.avail_in && left)
            {
                stream.avail_in = std::min<size_t>(left, sizeof(input));
                if (!in.read(reinterpret_cast<char *>(input), stream.avail_in))
                    break;
                left -= stream.avail_in;
                stream.next_in = input;
            }
            stream.next_out = output;
            stream.avail_out = sizeof(output);
            result = mz_inflate(&stream, MZ_NO_FLUSH);
            if (!write(output, sizeof(output) - stream.avail_out))
            {
                result = MZ_DATA_ERROR;
                break;
            }
        } while (result == MZ_OK);
        bool const finished = result == MZ_STREAM_END && !left && !stream.avail_in;
        mz_inflateEnd(&stream);
        if (!finished)
            return false;
    }
    return bytes == entry.bytes && crc == entry.crc;
}

} // namespace nnbzip
