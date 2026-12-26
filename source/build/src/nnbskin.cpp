// Player appearance is a local rendering preference. Neither the level's
// player sprite nor the simulation ever sees a generated skin tile.
#include "compat.h"
#include "nnbskin.h"
#include "log.h"
#include "osd.h"
#include "timer.h"
#include "vfs.h"

char nnb_customSkin[NNB_SKIN_NAME] = "default";
static nnb_skin_t skins[NNB_SKIN_MAX + 1];
static int skinCount = -1;
static nnb_skinwire_t roster;

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
// The browser stages one file outside the saved game directory. Validate it
// with the same reader as the native menu before saving anything to IndexedDB.
extern "C" EMSCRIPTEN_KEEPALIVE int nnb_web_check_skin(int zipped)
{
    char name[BMAX_PATH];
    if (zipped && !artCrossplaySkinArtName("/skin-check", name, sizeof(name)))
        return 0;
    return artCrossplayCustomPlayerArtKey(zipped ? "/skin-check" : "/", zipped ? name : "skin-check", 1094) != 0;
}
#endif

// ART player packs use Shadow Warrior's 5-direction layout. The games
// supply the pose and reference height, independent of their tile IDs.
static void addSkin(char const *folder, char const *file, bool zipped)
{
    if (skinCount >= NNB_SKIN_MAX || !file || file[0] == '.' || Bstrlen(file) < 5)
        return;

    char relative[BMAX_PATH], *path = nullptr;
    if (Bsnprintf(relative, sizeof(relative), "%s/%s", folder, file) >= (int)sizeof(relative)
        || findfrompath(relative, &path) < 0 || !path)
        return;

    nnb_skin_t entry = {};
    Bstrncpyz(entry.path, path, sizeof(entry.path));
    Xfree(path);
    if (zipped)
    {
        if (!artCrossplaySkinArtName(entry.path, entry.art, sizeof(entry.art)))
            return;
    }
    else
    {
        size_t const n = Bstrlen(entry.path), filename = Bstrlen(file);
        if (n <= filename)
            return;
        entry.path[n - filename - 1] = 0;
        Bstrncpyz(entry.art, file, sizeof(entry.art));
    }

    entry.key = artCrossplayCustomPlayerArtKey(entry.path, entry.art, 1094);
    if (!entry.key)
        return;
    Bstrncpyz(entry.name, file, min<size_t>(Bstrlen(file) - 3, sizeof(entry.name)));
    for (char &c : entry.name)
        if (c && ((unsigned char)c < 32 || c == '"' || c == ';' || c == '^' || c == '\\'))
            c = '_';
    for (int i = 0; i <= skinCount; ++i)
        if (skins[i].key == entry.key || !Bstrcasecmp(skins[i].name, entry.name))
            return;
    Bstrncpyz(entry.label, entry.name, sizeof(entry.label));
    skins[++skinCount] = entry;
}

static void scanFolder(char const *path, bool zipped)
{
    auto files = klistpath(path, zipped ? "*.zip" : "*.ART", BUILDVFS_FIND_FILE);
    for (auto *file = files; file && skinCount < NNB_SKIN_MAX; file = file->next)
        addSkin(path, file->name, zipped);
    klistfree(files);
}

int NNB_SkinCount()
{
    if (skinCount >= 0)
        return skinCount;
    skinCount = 0;
    Bstrcpy(skins[0].name, "Default");
    Bstrcpy(skins[0].label, "Default");
    scanFolder("skins", true);
    scanFolder("skins", false);
    auto directories = klistpath("skins", "*", BUILDVFS_FIND_DIR);
    for (auto *dir = directories; dir && skinCount < NNB_SKIN_MAX; dir = dir->next)
    {
        if (dir->name[0] == '.')
            continue;
        char path[BMAX_PATH];
        if (Bsnprintf(path, sizeof(path), "skins/%s", dir->name) < (int)sizeof(path))
            scanFolder(path, false);
    }
    klistfree(directories);
    return skinCount;
}

nnb_skin_t const &NNB_SkinAt(int index)
{
    int const count = NNB_SkinCount();
    return skins[(unsigned)index <= (unsigned)count ? index : 0];
}

int NNB_AddSkinTemplate(char const *name, bool folder)
{
    int const before = NNB_SkinCount();
    char path[BMAX_PATH], file[BMAX_PATH];
    Bsnprintf(path, sizeof(path), "skins/%s", name);
    Bsnprintf(file, sizeof(file), "%s.%s", name, folder ? "ART" : "zip");
    // Append without invalidating existing menu entries or changing the
    // indices of skins already in view during a match.
    addSkin(folder ? path : "skins", file, !folder);
    return skinCount > before ? skinCount : 0;
}

int NNB_SkinIndex()
{
    if (!nnb_customSkin[0] || !Bstrcasecmp(nnb_customSkin, "default"))
        return 0;
    int const count = NNB_SkinCount();
    for (int i = 1; i <= count; ++i)
        if (!Bstrcasecmp(nnb_customSkin, skins[i].name))
            return i;
    return 0;
}

int NNB_SkinPreview(int frame)
{
    auto const &pack = NNB_SkinAt(NNB_SkinIndex());
    return pack.key ? artCrossplayLoadCustomPlayerTile(pack.key, pack.path, pack.art, 1098 + (frame & 3)) : -1;
}

void NNB_SelectSkin(int index)
{
    Bstrncpyz(nnb_customSkin, NNB_SkinAt(index).name, sizeof(nnb_customSkin));
}

static nnb_skinchoices_t builtins;
static char const *requestedSkin;

static char const *builtInName(int index)
{
    if ((unsigned)index >= (unsigned)builtins.count)
        return "";
    return builtins.name ? builtins.name(index) : "Default";
}

static int currentBuiltIn()
{
    return builtins.current ? builtins.current() : 0;
}

void NNB_ChooseSkin(char const *name)
{
    int custom = NNB_SkinIndex();
    if (name)
    {
        bool const pack = !Bstrncasecmp(name, "custom:", 7);
        bool const stock = !Bstrncasecmp(name, "builtin:", 8);
        char const *value = name + (pack ? 7 : stock ? 8 : 0);
        int index = -1;
        if (!pack && value[0])
        {
            if (!Bstrcasecmp(value, "default"))
                index = 0;
            else if (builtins.parse)
                index = builtins.parse(value);
            else
            {
                char *end = nullptr;
                long const n = Bstrtol(value, &end, 10);
                if (!*end && n >= 0 && n < builtins.count)
                    index = (int)n;
                for (int i = 0; index < 0 && i < builtins.count; ++i)
                    if (!Bstrcasecmp(value, builtInName(i)))
                        index = i;
            }
        }
        custom = 0;
        if (!builtInName(index)[0] && !stock)
            for (int i = 1; i <= NNB_SkinCount(); ++i)
                if (!Bstrcasecmp(value, NNB_SkinAt(i).name))
                {
                    custom = i;
                    break;
                }
        if (!custom && !builtInName(index)[0])
        {
            LOG_F(WARNING, "Unknown player skin '%s'. Use listskins for choices.", name);
            return;
        }
        NNB_SelectSkin(custom);
        if (!custom && builtins.choose)
            builtins.choose(index);
    }
    if (custom)
        LOG_F(INFO, "Custom player skin selected: %s", NNB_SkinAt(custom).name);
    else
        LOG_F(INFO, "Player skin/profile: %s (%d)", builtInName(currentBuiltIn()), currentBuiltIn());
}

static int skinCommand(osdcmdptr_t parm)
{
    if (parm->numparms > 1)
        return OSDCMD_SHOWHELP;
    NNB_ChooseSkin(parm->numparms ? parm->parms[0] : nullptr);
    return OSDCMD_OK;
}

void NNB_ConfigureSkins(nnb_skinchoices_t choices)
{
    builtins = choices;
    // Duke's existing numeric skin cvar also accepts this selector.
    if (!choices.parse)
        OSD_RegisterFunction("skin", "skin [name|number|custom:pack|default]: change multiplayer appearance", skinCommand);
}

void NNB_RequestSkin(char const *name) { requestedSkin = name; }

void NNB_ApplyRequestedSkin()
{
    // Profile scripts can restore both a native appearance and a pack.
    // Apply launch arguments only once, after those settings are read.
    if (requestedSkin)
    {
        NNB_ChooseSkin(requestedSkin);
        requestedSkin = nullptr;
    }
}

void NNB_RegisterSkinCommands()
{
    OSD_RegisterFunction("playerskin", "playerskin [name|number|custom:pack|default]: change multiplayer appearance", skinCommand);
    OSD_RegisterFunction("listskins", "listskins: show built-in and installed player skins", [](osdcmdptr_t) -> int
    {
        int const selected = NNB_SkinIndex(), native = currentBuiltIn();
        for (int i = 0; i < builtins.count; ++i)
            if (builtInName(i)[0])
                LOG_F(INFO, "%c %s (built-in %d)", !selected && i == native ? '*' : ' ', builtInName(i), i);
        for (int i = 1; i <= NNB_SkinCount(); ++i)
            LOG_F(INFO, "%c %s (custom)", i == selected ? '*' : ' ', NNB_SkinAt(i).name);
        return OSDCMD_OK;
    });
    OSD_RegisterFunction("skintemplate", "skintemplate [name]: create and select an editable skin", [](osdcmdptr_t p) -> int
    {
        if (p->numparms > 1)
            return OSDCMD_SHOWHELP;
        NNB_SkinTemplate(p->numparms ? p->parms[0] : nullptr);
        return OSDCMD_OK;
    });
}

void NNB_ResetSkins() { roster = {}; }
void NNB_ForgetSkin(int slot) { roster.clear(slot); }

int NNB_OfferSkins(uint8_t *data, int room, int host, bool dedicated)
{
    uint32_t const key = !dedicated && build_allowCustomPlayerSkins ? skins[NNB_SkinIndex()].key : 0;
    return roster.offer(data, room, build_allowCustomPlayerSkins, host, key, timerGetTicks());
}

int NNB_ReceiveSkins(uint8_t const *data, int size, uint8_t *reply, int room, int local)
{
    bool const previous = roster.allowed;
    if (!roster.receive(data, size, timerGetTicks()))
        return 0;
    if (previous != roster.allowed && getenv("NNB_SKINLOG"))
        LOG_F(INFO, "Player skins: server policy %d", (int)roster.allowed);
    if (!roster.allowed)
        return 0;
    if (getenv("NNB_SKINLOG"))
        for (int i = 0; i < roster.slots; ++i)
            if (i != local && roster.keys[i])
                NNB_FindSkin(roster.keys[i], i);
    // Default players have nothing to send. A change back to the default
    // needs an explicit zero only until it is visible in the host's roster.
    uint32_t const key = skins[NNB_SkinIndex()].key;
    return key || roster.get(local, timerGetTicks()) ? roster.reply(reply, room, key) : 0;
}

void NNB_AcceptSkin(int slot, uint8_t const *data, int size)
{
    roster.accept(slot, data, size, build_allowCustomPlayerSkins, timerGetTicks());
}

bool NNB_SkinsVisible(int local, bool host)
{
    if (!(host ? build_allowCustomPlayerSkins : roster.enabled(timerGetTicks())))
        return false;
    if (local < 0)
        return false;
    if (NNB_SkinIndex())
        return true;
    for (auto const key : roster.keys)
        if (key)
            return NNB_SkinCount() > 0;
    return false;
}

static int skinFrame(NNB_SkinPose pose, int direction, int frame)
{
    static int const shoot[] = { 1069, 1071, 1072, 1073, 1070 };
    switch (pose)
    {
        case NNB_SkinPose::Fire:   return shoot[direction];
        case NNB_SkinPose::Crouch: return 1044 + direction * 4 + frame;
        case NNB_SkinPose::Swim:   return 1114 + direction * 4 + frame;
        case NNB_SkinPose::Jump:   return 1074 + direction * 4;
        case NNB_SkinPose::Fall:   return 1076 + direction * 4;
        case NNB_SkinPose::Dead:   return 1160;
        case NNB_SkinPose::Stand:  return 1094 + direction * 4;
        case NNB_SkinPose::Run:    return 1094 + direction * 4 + frame;
    }
    return -1;
}

int NNB_FindSkin(uint32_t key, int slot)
{
    if (!key)
        return 0;
    int const count = NNB_SkinCount();
    for (int i = 1; i <= count; ++i)
        if (skins[i].key == key)
            return i;
    static bool const trace = getenv("NNB_SKINLOG") != nullptr;
    if (trace && (unsigned)slot < nnb_skinwire_t::slots)
    {
        static uint32_t missing[nnb_skinwire_t::slots];
        if (missing[slot] != key)
            LOG_F(INFO, "Player skins: default for slot %d, no local match", slot);
        missing[slot] = key;
    }
    return 0;
}

int NNB_PlayerSkin(int slot, int local, bool host)
{
    if (!(host ? build_allowCustomPlayerSkins : roster.enabled(timerGetTicks())))
        return 0;
    return slot == local ? NNB_SkinIndex() : NNB_FindSkin(roster.get(slot, timerGetTicks()), slot);
}

bool NNB_DrawPlayerSkin(tspriteptr_t t, int slot, int index, int viewX, int viewY,
                        NNB_SkinPose pose, int baseHeight)
{
    if (!t->xrepeat || !t->yrepeat || index <= 0 || index > skinCount || baseHeight <= 0 ||
        (t->cstat & (CSTAT_SPRITE_ALIGNMENT | CSTAT_SPRITE_INVISIBLE)))
        return false;
    uint32_t const now = timerGetTicks();
    auto const &s = skins[index];
    int const angle = getangle(t->x - viewX, t->y - viewY);
    int const rotation = ((t->ang + 3072 + 128 - angle) & 2047) >> 8;
    int const direction = rotation > 4 ? 8 - rotation : rotation;
    int const frame = skinFrame(pose, direction, (now / 105) & 3);
    int const tile = artCrossplayLoadCustomPlayerTile(s.key, s.path, s.art, frame);
    int const reference = artCrossplayLoadCustomPlayerTile(s.key, s.path, s.art, 1094);
    if (tile < 0 || reference < 0 || !tilesiz[reference].y || (unsigned)t->picnum >= MAXTILES)
        return false;

    // Scale consistently across poses. Anchor at the original sprite's
    // feet, including offsets for games that draw from the centre.
    bool const centered = t->cstat & CSTAT_SPRITE_YCENTER;
    int const oldFoot = ((centered ? tilesiz[t->picnum].y / 2 : 0) - picanm[t->picnum].yofs - t->yoffset) * t->yrepeat;
    int const height = tilesiz[reference].y;
    int const ry = clamp((baseHeight + height / 2) / height, 1, 255);
    t->xrepeat = clamp((t->xrepeat * ry + t->yrepeat / 2) / t->yrepeat, 1, 255);
    t->yrepeat = ry;
    int const foot = ((centered ? tilesiz[tile].y / 2 : 0) - picanm[tile].yofs) * ry;
    t->z += (oldFoot - foot) * 4;
    t->xoffset = t->yoffset = 0;
    t->picnum = tile;
    t->pal = 0;
    t->cstat &= ~CSTAT_SPRITE_XFLIP;
    if (rotation > 0 && rotation < 4 && pose != NNB_SkinPose::Dead)
        t->cstat |= CSTAT_SPRITE_XFLIP;

    NNB_TraceSkin(slot, index, frame, tilesiz[tile].y * ry);
    return true;
}

void NNB_TraceSkin(int slot, int index, int frame, int height)
{
    static bool const trace = getenv("NNB_SKINLOG") != nullptr;
    if (!trace || (unsigned)slot >= nnb_skinwire_t::slots)
        return;

    static uint32_t last[nnb_skinwire_t::slots];
    uint32_t const now = timerGetTicks();
    if (!last[slot] || now - last[slot] >= 1000)
    {
        LOG_F(INFO, "Custom player skin: slot %d, %s, frame %d, height %d", slot, NNB_SkinAt(index).name, frame, height);
        last[slot] = now;
    }
}
