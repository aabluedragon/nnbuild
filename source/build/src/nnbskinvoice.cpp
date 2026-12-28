// Custom player audio stays local. A score packet can select an installed
// pack, never a path, sound number or buffer supplied by another machine.
#include "compat.h"
#include "nnbskin.h"
#include "nnbvoicepack.h"
#include "log.h"

#include <fstream>
#include <sstream>

namespace nnbvoice {
using Cue = NNB_SkinCue;

constexpr unsigned maxClip = 2 * 1024 * 1024, maxVoice = 8 * 1024 * 1024;
static Pack packs[NNB_SKIN_MAX + 1];

static char const *const names[] = { "", "pain", "death", "grunt", "jump", "land", "fall", "gasp", "yell", "oneliner" };

static Cue identify(std::string const &name)
{
    size_t const dot = name.find_last_of('.');
    if (dot == std::string::npos || (name.compare(dot, 4, ".wav") && name.compare(dot, 4, ".voc")) || dot + 4 != name.size())
        return Cue::Other;
    auto stem = name.substr(0, dot);
    // Original Shadow Warrior ART packs carry replacements named after
    // individual VOC files. Keep the exact match in SW and let the other
    // games use those recordings for equivalent events.
    if (stem == "jg7001" || stem == "jgb106") return Cue::Pain;
    if (stem == "jg7009" || stem == "jgb340a") return Cue::Gasp;
    if (stem == "swyell13" || stem == "swyell14" || stem == "swyell16" ||
        stem == "swyell22" || stem == "swyell23") return Cue::Pain;
    stem.erase(stem.find_last_not_of("0123456789") + 1);
    if (stem == "swpain" || stem == "choto") return Cue::Pain;
    if (stem == "swdie") return Cue::Death;
    if (stem == "swyell") return Cue::Yell;
    if (stem == "ahh") return Cue::Gasp;
    if (stem == "ahso" || stem == "haha" || stem == "taunt") return Cue::OneLiner;
    for (unsigned i = 1; i < ARRAY_SIZE(names); ++i)
        if (stem == names[i])
            return Cue(i);
    return Cue::Other;
}

static bool settings(std::string const &text, bool &oneLiners)
{
    // Windows editors may save the file with a UTF-8 byte order mark.
    std::istringstream input(nnbzip::lowerPath(text.compare(0, 3, "\xef\xbb\xbf") ? text : text.substr(3)));
    std::string line;
    bool seen = false;
    while (std::getline(input, line))
    {
        line = line.substr(0, line.find_first_of(";#"));
        auto const first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos) continue;
        line = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
        auto const eq = line.find('=');
        if (eq == std::string::npos || seen) return false;
        auto const key = line.substr(0, line.find_first_of(" \t="));
        if ((key != "oneliners" && key != "one_liners" && key != "one-liners") ||
            line.find_first_not_of(" \t", key.size()) != eq)
            return false;
        auto const pos = line.find_first_not_of(" \t", eq + 1);
        if (pos == std::string::npos) return false;
        auto const value = line.substr(pos);
        if (value == "off" || value == "no" || value == "false" || value == "0")
            oneLiners = false;
        else if (value == "on" || value == "yes" || value == "true" || value == "1")
            oneLiners = true;
        else
            return false;
        seen = true;
    }
    return true;
}

// Only bounded, uncompressed PCM clips. No VOC repeat/control blocks or
// sampler loops. Feed the mixer a single ordinary mono WAV so even a stereo
// recording follows the speaking sprite's position.
static int pcm(std::string const &name, std::string &bytes, bool prepare)
{
    using namespace nnbzip;
    auto const p = (unsigned char const *)bytes.data();
    unsigned const size = bytes.size();
    unsigned rate = 0, channels = 0, bits = 0, start = 0, length = 0;
    if (name.compare(name.size() - 4, 4, ".voc") == 0)
    {
        if (size < 32 || Bmemcmp(p, "Creative Voice File\x1a", 20)) return 0;
        unsigned const offset = get16(p + 20);
        if (offset < 26 || offset + 4 > size) return 0;
        unsigned const block = get32(p + offset) >> 8;
        unsigned const end = offset + 4 + block;
        if (end > size || (end < size && (end + 1 != size || p[end]))) return 0;
        auto const data = p + offset + 4;
        if (p[offset] == 1 && block > 2 && !data[1])
        {
            rate = 1000000 / (256 - data[0]);
            channels = 1;
            bits = 8;
            start = offset + 6;
        }
        else if (p[offset] == 9 && block > 12)
        {
            rate = get32(data);
            bits = data[4];
            channels = data[5];
            if (get16(data + 6) != (bits == 16 ? 4 : 0)) return 0;
            start = offset + 16;
        }
        else return 0;
        length = end - start;
    }
    else
    {
        if (size < 44 || Bmemcmp(p, "RIFF", 4) || Bmemcmp(p+8, "WAVE", 4) || get32(p+4) != size-8)
            return 0;
        for (unsigned i = 12; i + 8 <= size; )
        {
            unsigned const n = get32(p + i + 4);
            if (n > size - i - 8) return 0;
            auto const data = p + i + 8;
            if (!Bmemcmp(p + i, "fmt ", 4))
            {
                if (rate || n < 16 || get16(data) != 1) return 0;
                channels = get16(data + 2);
                rate = get32(data + 4);
                bits = get16(data + 14);
            }
            else if (!Bmemcmp(p + i, "data", 4))
            {
                if (start || !n) return 0;
                start = i + 8;
                length = n;
            }
            i += 8 + n + (n & 1);
        }
    }

    if (rate < 8000 || rate > 48000 || (channels != 1 && channels != 2) ||
        (bits != 8 && bits != 16) || !length)
        return 0;
    unsigned const stride = channels * (bits / 8);
    if (length % stride || length / stride > 10 * rate) return 0;
    if (!prepare) return (int)rate;

    unsigned const mono = length / channels;
    std::ostringstream out;
    out << "RIFF"; put32(out, 36 + mono + (mono & 1)); out << "WAVEfmt ";
    put32(out, 16); put16(out, 1); put16(out, 1); put32(out, rate);
    put32(out, rate * (bits / 8)); put16(out, bits / 8); put16(out, bits);
    out << "data"; put32(out, mono);
    if (channels == 1)
        out.write(bytes.data() + start, mono);
    else
        for (auto at = p + start; at < p + start + length; at += stride)
            if (bits == 8)
                out.put(char((at[0] + at[1]) / 2));
            else
                put16(out, ((int16_t)get16(at) + (int16_t)get16(at + 2)) / 2);
    if (mono & 1) out.put(0);
    bytes = out.str();
    return (int)rate;
}

static bool readClip(std::istream *input, std::string const &path, uint32_t central,
                     nnbzip::ArchiveEntry const &source, std::string &data)
{
    if (central)
    {
        std::ifstream zip;
        if (!input)
        {
            zip.open(path, std::ios::binary);
            input = &zip;
        }
        std::ostringstream out;
        if (!nnbzip::extract(*input, out, source, central)) return false;
        data = out.str();
        return true;
    }

    std::ifstream file(path + "/" + source.name, std::ios::binary);
    data.resize(source.bytes);
    return file.read(&data[0], source.bytes) && file.peek() == std::char_traits<char>::eof();
}

static uint32_t checksum(std::string const &data, uint32_t seed = 0)
{
    return mz_crc32(seed, (unsigned char const *)data.data(), data.size());
}

char const *Pack::add(std::istream *input, std::string const &folder, nnbzip::ArchiveEntry entry)
{
    if (entry.directory || entry.name.find("__MACOSX/") == 0) return nullptr;
    auto const name = nnbzip::lowerPath(entry.name.substr(entry.name.find_last_of('/') + 1));
    bool const config = name == "voice.ini";
    auto const cue = identify(name);
    if (!config && cue == Cue::Other) return nullptr;
    if (!entry.bytes || entry.bytes > (config ? 4096u : maxClip) || bytes + entry.bytes > maxVoice)
        return "Use up to 2 MB per voice clip, 8 MB total and 4 KB for voice.ini.";
    bytes += entry.bytes;
    std::string data;
    if (!readClip(input, folder, central, entry, data))
        return "Could not read the skin's voice files.";
    if (config)
    {
        if (configured || !settings(data, oneLiners))
            return "Use one voice.ini with OneLiners=on or OneLiners=off.";
        configured = true;
        return nullptr;
    }

    if (clips.size() >= 64) return "Use at most 64 voice clips.";
    if (!pcm(name, data, false))
        return "Use PCM WAV or single-block VOC, 8 or 16 bits, 8-48 kHz, up to 10 seconds.";
    auto const it = std::lower_bound(clips.begin(), clips.end(), name,
        [](Clip const &c, std::string const &s) { return c.name < s; });
    if (it != clips.end() && it->name == name)
        return "Give each voice clip a unique filename.";
    if (!central) entry.crc = checksum(data);
    clips.insert(it, Clip{std::move(entry), name, std::move(data), cue});
    return nullptr;
}

char const *Pack::readZip(std::istream &input, std::vector<nnbzip::ArchiveEntry> const &entries, uint32_t directory)
{
    central = directory;
    for (auto const &entry : entries)
        if (auto const error = add(&input, {}, entry)) return error;
    return nullptr;
}

char const *Pack::readFolder(std::string const &folder)
{
    for (auto const prefix : { "", "sounds/" })
    {
        auto dir = Bopendir((folder + "/" + prefix).c_str());
        if (!dir) continue;
        char const *error = nullptr;
        while (auto file = Breaddir(dir))
        {
            if (!(file->mode & BS_IFREG) || !nnbzip::validPath(file->name)) continue;
            nnbzip::ArchiveEntry entry;
            entry.name = std::string(prefix) + file->name;
            entry.bytes = (uint64_t)file->size > maxClip ? maxClip + 1 : (uint32_t)file->size;
            if ((error = add(nullptr, folder, std::move(entry)))) break;
        }
        Bclosedir(dir);
        if (error) return error;
    }
    return nullptr;
}

uint32_t Pack::key(uint32_t art) const
{
    // Preserve the exact old key for an art-only skin, including a new
    // starter template. Directory order, ZIP compression, comments and
    // local filenames have no effect on a voice match.
    if (oneLiners && clips.empty()) return art;
    uint32_t key = checksum(oneLiners ? "voice/on" : "voice/off", art);
    for (auto const &clip : clips)
    {
        uint8_t crc[4];
        nnb_skinwire_t::put(crc, clip.source.crc);
        key = mz_crc32(checksum(clip.name, key), crc, sizeof(crc));
    }
    return key ? key : 1;
}

void Pack::append(std::vector<File> &files)
{
    if (configured)
        files.push_back({"voice.ini", oneLiners ? "OneLiners=on\r\n" : "OneLiners=off\r\n"});
    for (auto &clip : clips)
        files.push_back({"sounds/" + clip.name, std::move(clip.data)});
}

uint32_t install(int index, char const *path, bool zipped, uint32_t art)
{
    auto &pack = packs[index];
    pack = {};
    if (!path) return art;
    char const *error = nullptr;
    if (zipped)
    {
        std::ifstream input(path, std::ios::binary);
        std::vector<nnbzip::ArchiveEntry> entries;
        uint32_t central;
        if (!nnbzip::readDirectory(input, entries, central, 32u * 1024 * 1024, 256))
            return art; // A legacy ART-only ZIP can still work.
        error = pack.readZip(input, entries, central);
    }
    else
        error = pack.readFolder(path);
    if (error)
    {
        LOG_F(WARNING, "Player skins: %s, using game audio. %s", path, error);
        pack = {};
        return art;
    }
    // A user can have 64 packs installed. Pin only the samples actually
    // used by this match. The mixer can still be reading a previous skin
    // after a player switches or leaves.
    for (auto &clip : pack.clips)
        std::string().swap(clip.data);
    return pack.key(art);
}

char const *description(int index)
{
    auto const &pack = packs[index];
    if (!pack.oneLiners) return pack.clips.empty() ? ", one-liners off" : ", custom voice, one-liners off";
    return pack.clips.empty() ? "" : ", custom voice";
}

static Clip *select(Pack &pack, int slot, Cue cue, char const *original)
{
    Clip *options[64];
    unsigned count = 0;
    for (auto &clip : pack.clips)
    {
        if (clip.cue != cue) continue;
        if (original && !Bstrcasecmp(clip.name.c_str(), original)) return &clip;
        options[count++] = &clip;
    }
    if (!count) return nullptr;
    // Local playback only. Never advance the game's random generator.
    static unsigned next[NNB_MAX_SLOTS][ARRAY_SIZE(names)];
    return options[next[slot][(unsigned)cue]++ % count];
}
} // namespace nnbvoice

nnb_skinvoice_t NNB_SkinVoice(int index, int slot, NNB_SkinCue cue, char const *original)
{
    using namespace nnbvoice;
    if ((unsigned)index > NNB_SKIN_MAX || (unsigned)slot >= NNB_MAX_SLOTS || cue == Cue::Other)
        return {};
    // Pack zero is the game's own voice. The listener's setting also
    // applies when a server disallows packs or a remote skin is missing.
    Pack &pack = packs[index];
    static bool const trace = getenv("NNB_SKINLOG") != nullptr;
    if (cue == Cue::OneLiner && (!nnb_playerOneLiners || !pack.oneLiners))
    {
        if (trace) LOG_F(INFO, "Skin voice: slot %d, one-liner muted", slot);
        return {nullptr, 0, 0, true};
    }
    if (pack.clips.empty()) return {};
    auto clip = select(pack, slot, cue, original);
    if (!clip && cue == Cue::Fall) clip = select(pack, slot, Cue::Death, nullptr);
    if (!clip && cue == Cue::Jump) clip = select(pack, slot, Cue::Grunt, nullptr);
    if (!clip) return {};

    if (!clip->rate)
    {
        static size_t cached = 0;
        clip->rate = -1;
        if (cached + clip->source.bytes + 44 > 64u * 1024 * 1024 ||
            !readClip(nullptr, NNB_SkinAt(index).path, pack.central, clip->source, clip->data) ||
            (!pack.central && checksum(clip->data) != clip->source.crc) ||
            (clip->rate = pcm(clip->name, clip->data, true)) <= 0)
        {
            LOG_F(WARNING, "Player skins: cannot load %s, using game audio.", clip->name.c_str());
            std::string().swap(clip->data);
            clip->rate = -1;
            return {};
        }
        cached += clip->data.size();
    }
    if (clip->rate < 0) return {};
    if (trace) LOG_F(INFO, "Skin voice: slot %d, %s, %s", slot, names[(unsigned)cue], clip->name.c_str());
    return {&clip->data[0], (int)clip->data.size(), clip->rate, false};
}

nnb_skinvoice_t NNB_PlayerVoice(int slot, int local, bool host, NNB_SkinCue cue)
{
    if ((unsigned)slot >= NNB_MAX_SLOTS || cue == NNB_SkinCue::Other) return {};
    return NNB_SkinVoice(NNB_PlayerSkin(slot, local, host), slot, cue);
}
