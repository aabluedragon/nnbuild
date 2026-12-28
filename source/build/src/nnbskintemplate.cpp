// Local creation only. A server never supplies a path or any skin contents.
#include "compat.h"
#include "nnbskin.h"
#include "../../glue/nnbskinart.h"
#include "nnbvoicepack.h"
#include "log.h"
#include "timer.h"
#include <cerrno>
#include <fstream>
#ifdef __EMSCRIPTEN__
# include <emscripten.h>
#endif

namespace {
using nnbvoice::File;

char const instructions[] =
    "NNBuild player skin\r\n"
    "\r\n"
    "This original training suit works in all NNBuild games. Select it with\r\n"
    "skin custom:NAME in the console, using the folder name in place of NAME.\r\n"
    "For a name with spaces, quote the entire argument.\r\n"
    "\r\n"
    "Edit Sprites.bmp with a pixel editor, keeping its 624 x 576 dimensions.\r\n"
    "Use a 24-bit uncompressed BMP with up to 255 colors plus pure magenta\r\n"
    "(#FF00FF) for transparency. Each cell is 48 x 64. Keep feet at the bottom.\r\n"
    "Cells run left to right, 13 per row, starting with Build tile 1044.\r\n"
    "Angles are front, front diagonal, side, rear diagonal, back. The game\r\n"
    "mirrors the other three angles. Four frames per direction except firing.\r\n"
    " 1044-1063   crouch\r\n"
    " 1064-1068   spare\r\n"
    " 1069-1073   fire (front, back, front diagonal, side, rear diagonal)\r\n"
    " 1074-1093   jump and fall (first and third frames per angle)\r\n"
    " 1094-1113   walk (first of each four also stands, 1094 sets scale)\r\n"
    " 1114-1133   swim\r\n"
    " 1134-1159   spare\r\n"
    " 1160        defeated\r\n"
    "\r\n"
    "Voice (optional)\r\n"
    "Set OneLiners=off in voice.ini to silence quips and taunts. Pain,\r\n"
    "movement and death sounds are independent. Unchanged events keep the\r\n"
    "game sounds. Each game plays only the events it normally makes.\r\n"
    "Put recordings in sounds/ or beside this file. Supported names are\r\n"
    "pain.wav, death.wav, grunt.wav, jump.wav, land.wav, fall.wav,\r\n"
    "gasp.wav, yell.wav and oneliner.wav. Add numbered takes such as\r\n"
    "pain2.wav or oneliner3.wav. Use 8 or 16 bit PCM WAV, mono or stereo,\r\n"
    "8-48 kHz, up to 10 seconds and 2 MB per clip, 64 clips and 8 MB total.\r\n"
    "Classic Shadow Warrior voice files such as SWPAIN03.VOC also work.\r\n"
    "Import the whole ZIP to keep the voice. A BMP alone has no audio.\r\n"
    "\r\n"
    "Choose Import skin in multiplayer player settings or drop the edited\r\n"
    "Sprites.bmp or the ZIP containing it into the game window. The sheet\r\n"
    "takes priority over the old ART. Each changed version gets a new name.\r\n"
    "To build a pack manually, keep this folder at skins/NAME and run\r\n"
    "nnbuild --skin-pack NAME to build skins/NAME.zip from the edited sheet.\r\n"
    "Move any previous ZIP aside first. Restart to load the new version.\r\n"
    "Alternatively, edit the ART directly in a Build art editor. In that case\r\n"
    "ZIP the ART, PALETTE.DAT and voice files without running --skin-pack.\r\n"
    "Other players need the same pack installed. Servers can turn skins off.\r\n";

// Both the output folder and files must be new, including on repeated
// menu clicks. Never truncate someone's artwork or follow a file link.
bool saveNew(std::string const &path, std::string const &data)
{
    int const fd = Bopen(path.c_str(), BO_BINARY | BO_WRONLY | BO_CREAT | O_EXCL, BS_IREAD | BS_IWRITE);
    if (fd < 0)
        return false;
    size_t written = 0;
    while (written < data.size())
    {
        auto const n = Bwrite(fd, data.data()+written, data.size()-written);
        if (n <= 0)
            break;
        written += n;
    }
    if (Bclose(fd) != 0 || written != data.size())
    {
        std::remove(path.c_str());
        return false;
    }
    return true;
}

std::string archive(std::vector<File> const &files)
{
    using namespace nnbzip;
    std::ostringstream out;
    std::vector<ArchiveEntry> entries;
    for (auto const &file : files)
    {
        ArchiveEntry entry;
        entry.offset = (uint32_t)out.tellp();
        entry.name = file.name;
        entry.compressed = entry.bytes = (uint32_t)file.data.size();
        entry.crc = mz_crc32(0, (unsigned char const *)file.data.data(), entry.bytes);
        record(out, entry, false);
        out << file.data;
        entries.push_back(entry);
    }
    return finish(out, entries, 16*1024*1024) ? out.str() : std::string{};
}

bool validName(char const *name)
{
    if (!name || !*name || Bstrlen(name) >= NNB_SKIN_NAME || !Bstrcasecmp(name, "default")
        || name[0] == ' ' || name[Bstrlen(name)-1] == ' ')
        return false;
    for (auto const *p = name; *p; ++p)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
               || *p == '-' || *p == '_' || *p == ' '))
            return false;
    return true;
}

bool installed(char const *name)
{
    for (int i = 1; i <= NNB_SkinCount(); ++i)
        if (!Bstrcasecmp(name, NNB_SkinAt(i).name))
            return true;
    return false;
}

char result[40];
uint32_t resultTime;

bool fail(char const *reason)
{
    LOG_F(ERROR, "Player skins: %s", reason);
    Bstrcpy(result, "Check console");
    resultTime = timerGetTicks();
    return false;
}

} // namespace

char const *NNB_SkinTemplateLabel()
{
    return result[0] && timerGetTicks() - resultTime < 3500 ? result : "New skin template";
}

bool NNB_SkinTemplate(char const *requested, bool live, bool pack)
{
    if ((requested || pack) && !validName(requested))
        return fail("Use 1-39 letters, digits, spaces, - or _ for the skin name. Default is reserved.");
    if (live && NNB_SkinCount() >= NNB_SKIN_MAX)
        return fail("All 64 skin slots are in use. Remove a pack and restart first.");
    if (Bmkdir("skins", 0755) != 0 && errno != EEXIST)
        return fail("Cannot create the skins directory here.");

    std::string name, root, zip;
    bool folder = !pack;
#ifdef __EMSCRIPTEN__
    folder = false; // Persist a normal, removable skin ZIP in the browser.
#endif
    for (int i = 1; ; ++i)
    {
        if (i > NNB_SKIN_MAX)
            return fail("Choose another name with skintemplate NAME.");
        name = requested ? requested : i == 1 ? "MySkin" : "MySkin" + std::to_string(i);
        root = "skins/" + name;
        zip = root + ".zip";
        if (!pack)
        {
            struct Bstat info;
            if ((live && installed(name.c_str())) || !Bstat(zip.c_str(), &info) || !Bstat(root.c_str(), &info))
            {
                if (requested)
                    return fail("That skin already exists. Choose a different name.");
                continue;
            }
        }
        break;
    }

    nnbskinart::Sheet sheet;
    if (pack)
    {
        std::ifstream input(root + "/Sprites.bmp", std::ios::binary);
        if (!sheet.load(input))
            return fail("Expected skins/NAME/Sprites.bmp as a 624 x 576 uncompressed 24-bit bitmap.");
    }
    else
        for (int tile = nnbskinart::first; tile <= nnbskinart::last; ++tile)
            sheet.draw(tile);

    std::vector<File> files = { {name+".ART", {}}, {"PALETTE.DAT", {}} };
    if (!sheet.compile(files[0].data, files[1].data))
        return fail("Use 1 to 255 colors plus pure magenta for transparency.");
    if (!pack)
    {
        files.push_back({"Sprites.bmp", sheet.bitmap()});
        files.push_back({"README.txt", instructions});
        files.push_back({"voice.ini", "# Set to off to silence spoken quips and taunts.\r\nOneLiners=on\r\n"});
        files.push_back({"sounds/README.txt",
                         "Place your own PCM WAV recordings here. Start with pain.wav, death.wav\r\n"
                         "and oneliner.wav. See ../README.txt for all names and audio limits.\r\n"
                         "Set OneLiners=off in ../voice.ini for a character who skips quips.\r\n"});
    }
    else
    {
        nnbvoice::Pack voice;
        if (auto const error = voice.readFolder(root)) return fail(error);
        voice.append(files);
    }
    if (folder)
    {
        if (Bmkdir(root.c_str(), 0755) != 0)
            return fail("Cannot create a new folder under skins/.");
        if (Bmkdir((root + "/sounds").c_str(), 0755) != 0)
            return fail("Cannot create the skin's sounds folder.");
        for (auto const &file : files)
            if (!saveNew(root + "/" + file.name, file.data))
                return fail("Could not save all files. Check folder permissions and available space.");
    }
    else
    {
        std::string const data = archive(files);
        if (data.empty() || !saveNew(zip, data))
            return fail("Cannot create a new ZIP. Move any previous ZIP aside first.");
#ifdef __EMSCRIPTEN__
        // Download the saved bytes. Passing size_t to JS as a byte offset
        // would mix BigInt lengths and numeric heap addresses on Memory64.
        EM_ASM({ Module['nnbSkinExport']?.(UTF8ToString($0)); }, name.c_str());
#endif
    }
    char cwd[BMAX_PATH];
    LOG_F(INFO, "Player skins: saved %s/%s", Bgetcwd(cwd, sizeof(cwd)) ? cwd : ".", (folder ? root : zip).c_str());
    if (live)
    {
        int const index = NNB_AddSkinTemplate(name.c_str(), folder);
        if (index <= 0)
            return fail("Skin saved. Restart the game to load it.");
        NNB_SelectSkin(index);
    }
    Bsnprintf(result, sizeof(result), "Made %.12s", name.c_str());
    resultTime = timerGetTicks();
    return true;
}

namespace {

constexpr uint32_t maxSkinBytes = 16u * 1024 * 1024;

std::string skinBase(std::string const &path)
{
    size_t const slash = path.find_last_of("/\\");
    return path.substr(slash == std::string::npos ? 0 : slash + 1);
}

std::string skinStem(std::string const &filename)
{
    auto name = skinBase(filename);
    name = name.substr(0, name.find_last_of('.'));
    for (char &c : name)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              c == '-' || c == '_' || c == ' '))
            c = '_';
    name = name.substr(0, NNB_SKIN_NAME - 1);
    name.erase(0, name.find_first_not_of(' '));
    name.erase(name.find_last_not_of(' ') + 1);
    return validName(name.c_str()) && nnbzip::validPath(name) ? name : "PlayerSkin";
}

// Read only skin data. No archive paths, scripts or other files are installed.
// An edited template normally still contains the original, now stale ART.
char const *readSkin(std::ifstream &input, std::string const &filename, std::string &sheet, File &art,
                     std::string &palette, nnbvoice::Pack &voice)
{
    auto const dot = filename.find_last_of('.');
    auto const ext = dot == std::string::npos ? "" : nnbzip::lowerPath(filename.substr(dot));
    input.seekg(0, std::ios::end);
    auto const length = input.tellg();
    if (length <= 0 || length > maxSkinBytes)
        return "Choose a nonempty skin up to 16 MB.";
    input.seekg(0);
    if (ext == ".bmp" || ext == ".art")
    {
        std::string &dst = ext == ".bmp" ? sheet : art.data;
        dst.resize((size_t)length);
        if (!input.read(&dst[0], length))
            return "Could not read the skin.";
        art.name = skinBase(filename);
        if (!nnbzip::validPath(art.name) || art.name[0] == '.')
            art.name = skinStem(filename) + ".ART";
        return nullptr;
    }
    if (ext != ".zip")
        return "Choose Sprites.bmp, a player ART or a skin ZIP.";

    std::vector<nnbzip::ArchiveEntry> entries;
    uint32_t central;
    if (!nnbzip::readDirectory(input, entries, central, 2 * maxSkinBytes, 256))
        return "Invalid or oversized skin ZIP. Use a standard, unencrypted ZIP.";
    for (auto const &entry : entries)
    {
        if (entry.directory) continue;
        auto const base = skinBase(entry.name);
        if (base[0] == '.' || entry.name.find("__MACOSX/") == 0) continue;
        auto const lower = nnbzip::lowerPath(base);
        bool const isArt = lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".art") == 0;
        std::string *dst = isArt ? &art.data : lower == "sprites.bmp" ? &sheet :
                           lower == "palette.dat" ? &palette : nullptr;
        if (!dst) continue;
        if (!dst->empty()) return "Keep just one player skin in each ZIP.";
        if (!entry.bytes || entry.bytes > (isArt ? maxSkinBytes : 2u * 1024 * 1024))
            return "Invalid skin file size in ZIP.";
        std::ostringstream bytes;
        if (!nnbzip::extract(input, bytes, entry, central))
            return "Cannot read the ZIP. Check the file and try again.";
        *dst = bytes.str();
        if (isArt) art.name = base;
    }
    return voice.readZip(input, entries, central);
}

} // namespace

char const *NNB_ImportSkin(char const *path, char const *filename)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) return "Cannot open that skin file.";
    File art;
    std::string bitmap, palette;
    nnbvoice::Pack voice;
    if (auto const error = readSkin(input, filename, bitmap, art, palette, voice))
        return error;
    if (!bitmap.empty())
    {
        nnbskinart::Sheet sheet;
        std::istringstream bytes(bitmap);
        if (!sheet.load(bytes))
            return "Use a 624 x 576 uncompressed 24-bit or 32-bit BMP.";
        std::string compiled, colors;
        if (!sheet.compile(compiled, colors))
            return "Use 1 to 255 colors plus magenta for transparency.";
        // A voice-only edit to a template must also match copies installed
        // directly under skins/. Keep its ART name when the sheet agrees.
        if (art.data != compiled || palette != colors)
        {
            art.data = std::move(compiled);
            palette = std::move(colors);
            // Editing only a color can leave the indexed pixel bytes unchanged.
            // Include the palette in the wire identity and keep that identity
            // independent of local filename collisions on another player's PC.
            char internal[32];
            Bsnprintf(internal, sizeof(internal), "Skin-%08x.ART", (unsigned)mz_crc32(0, (unsigned char const *)palette.data(), palette.size()));
            art.name = internal;
        }
    }
    if (art.data.empty())
        return "Skin ZIP needs Sprites.bmp or a player ART.";
    if (!palette.empty() && palette.size() < 768)
        return "Incomplete skin palette.";
    uint32_t const artKey = artCrossplaySkinBufferKey(art.data.data(), (int32_t)art.data.size(), art.name.c_str(), 1094);
    if (!artKey) return "Invalid player ART. It must include standing tile 1094.";
    uint32_t const key = voice.key(artKey);

    for (int i = 1; i <= NNB_SkinCount(); ++i)
        if (NNB_SkinAt(i).key == key)
        {
            NNB_SelectSkin(i);
            return nullptr;
        }
    if (NNB_SkinCount() >= NNB_SKIN_MAX)
        return "All 64 skin slots are in use. Remove a pack and restart first.";

    auto const stem = skinStem(filename);
    std::string name, dest;
    if (Bmkdir("skins", 0755) != 0 && errno != EEXIST)
        return "Cannot create the skins folder.";
    for (int i = 1; i <= NNB_SKIN_MAX + 1; ++i)
    {
        std::string const suffix = i == 1 ? "" : "-" + std::to_string(i);
        name = stem.substr(0, NNB_SKIN_NAME - 1 - suffix.size()) + suffix;
        dest = "skins/" + name + ".zip";
        struct Bstat info;
        if (!installed(name.c_str()) && Bstat(dest.c_str(), &info) && Bstat(("skins/" + name).c_str(), &info))
            break;
        dest.clear();
    }
    if (dest.empty()) return "Choose another skin name.";

    std::vector<File> files;
    files.push_back(std::move(art));
    if (!palette.empty()) files.push_back({"PALETTE.DAT", std::move(palette)});
    voice.append(files);
    auto const data = archive(files);
    if (data.empty() || !saveNew(dest, data))
        return "Could not save the skin. Check its size and folder permissions.";
    int const index = NNB_AddSkinTemplate(name.c_str(), false);
    if (index <= 0)
    {
        std::remove(dest.c_str());
        return "Could not load the saved skin.";
    }
    NNB_SelectSkin(index);
    return nullptr;
}
