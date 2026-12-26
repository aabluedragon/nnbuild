// Local creation only. A server never supplies a path or any skin contents.
#include "compat.h"
#include "nnbskin.h"
#include "../../glue/nnbskinart.h"
#include "miniz.h"
#include "log.h"
#include "timer.h"
#include <cerrno>
#include <fstream>
#ifdef __EMSCRIPTEN__
# include <emscripten.h>
#endif

namespace {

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
    "Keep this folder at skins/NAME. From the directory containing skins/ run\r\n"
    "nnbuild --skin-pack NAME to build skins/NAME.zip from the edited sheet.\r\n"
    "Move any previous ZIP aside first. Restart to load the new version.\r\n"
    "Alternatively, edit the ART directly in a Build art editor. In that case\r\n"
    "ZIP the ART and PALETTE.DAT together without running --skin-pack.\r\n"
    "Other players need the same pack installed. Servers can turn skins off.\r\n";

struct File
{
    std::string name, data;
};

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
    }
    if (folder)
    {
        if (Bmkdir(root.c_str(), 0755) != 0)
            return fail("Cannot create a new folder under skins/.");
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
        EM_ASM({
            const bytes = HEAPU8.slice($0, $0 + $1);
            const url = URL.createObjectURL(new Blob([bytes], {type:'application/zip'}));
            const a = document.createElement('a');
            a.href = url;
            a.download = UTF8ToString($2) + '.zip';
            a.click();
            setTimeout(() => URL.revokeObjectURL(url), 30000);
            Module['nnbSkinExport']?.();
        }, data.data(), data.size(), name.c_str());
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
