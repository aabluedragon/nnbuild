// Player appearance and audio are local preferences. Neither the level's
// player sprite nor the simulation ever sees a generated tile or sample.
#include "compat.h"
#include "nnbskin.h"
#include "nnbvoicepack.h"
#include "nnbimport.h"
#include "log.h"
#include "osd.h"
#include "timer.h"
#include "vfs.h"

#include <cctype>
#include <string>
#include <vector>

char nnb_customSkin[NNB_SKIN_NAME] = "default";
int32_t nnb_playerOneLiners = 1;
static nnb_skin_t skins[NNB_SKIN_MAX + 1];
static int skinCount = -1;
static nnb_skinwire_t roster;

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
    // A loose ART directly under skins/ has no private folder. Don't
    // let a stray voice.ini there apply to every other loose ART.
    bool const ownFolder = Bstrcmp(folder, "skins") != 0;
    entry.key = nnb_skinwire_t::packKey(nnbvoice::install(skinCount + 1,
        zipped || ownFolder ? entry.path : nullptr, zipped, entry.key));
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
    if (!nnb_customSkin[0] || !Bstrcasecmp(nnb_customSkin, "default") || !Bstrncasecmp(nnb_customSkin, "builtin:", 8))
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

bool NNB_DrawSkinPreview(int tile, int pal, int cx, int bottom, int width, int height,
                         int32_t originX, int32_t originY)
{
    if (!NNB_SkinArt(tile)) return false;
    int const zoom = min((width << 16) / tilesiz[tile].x, (height << 16) / tilesiz[tile].y);
    // The top-left mode ignores world offsets, including origins well
    // outside a tile (SW's Wash Babe, multi-part PowerSlave frames).
    rotatesprite(originX + (cx << 16) - zoom * tilesiz[tile].x / 2,
                 originY + (bottom << 16) - zoom * tilesiz[tile].y,
                 zoom, 0, tile, 0, pal, RS_AUTO|RS_NOCLIP|RS_TOPLEFT, 0, 0, xdim - 1, ydim - 1);
    return true;
}

static nnb_skinchoices_t builtins;

void NNB_SelectSkin(int index)
{
    if (index && builtins.replaceModel) builtins.replaceModel();
    Bstrncpyz(nnb_customSkin, NNB_SkinAt(index).name, sizeof(nnb_customSkin));
}

static char const *requestedSkin;
static int enemyCount;
static uint8_t enemies[nnb_skinwire_t::maxEnemies + 1];
static char const *enemyNames[nnb_skinwire_t::maxEnemies + 1];

int NNB_EnemyCount() { return enemyCount; }

char const *NNB_EnemyName(int id)
{
    return (unsigned)id < ARRAY_SIZE(enemyNames) && enemyNames[id] ? enemyNames[id] : "";
}

int NNB_LocalEnemy()
{
    if (!Bstrncasecmp(nnb_customSkin, "builtin:", 8))
        for (int i = 1; i <= enemyCount; ++i)
            if (!Bstrcasecmp(nnb_customSkin + 8, enemyNames[enemies[i]]))
                return enemies[i];
    return 0;
}

int NNB_SkinChoices() { return 1 + enemyCount + NNB_SkinCount(); }

char const *NNB_SkinChoiceLabel(int row)
{
    return row > 0 && row <= enemyCount ? enemyNames[enemies[row]] :
           NNB_SkinAt(row > enemyCount ? row - enemyCount : 0).label;
}

int NNB_SkinChoice()
{
    if (int const enemy = NNB_LocalEnemy())
        for (int row = 1; row <= enemyCount; ++row)
            if (enemies[row] == enemy)
                return row;
    int const pack = NNB_SkinIndex();
    return pack ? enemyCount + pack : 0;
}

void NNB_SelectSkinChoice(int row)
{
    if (row > 0 && row <= enemyCount)
    {
        if (builtins.replaceModel) builtins.replaceModel();
        Bsnprintf(nnb_customSkin, sizeof(nnb_customSkin), "builtin:%s", enemyNames[enemies[row]]);
    }
    else
        NNB_SelectSkin(row > enemyCount ? row - enemyCount : 0);
}

// SW and PowerSlave read commands before mounting multiplayer art.
// Resolve only appearance commands later, preserving their original order.
static bool waitForSkinArt;
struct SkinCommand { bool list, query; std::string name; };
static std::vector<SkinCommand> pendingSkins;
static void listSkins();

void NNB_ConfigureEnemies(int count, char const *(*name)(int))
{
    enemyCount = 0;
    Bmemset(enemyNames, 0, sizeof(enemyNames));
    for (int id = 1; id <= count && id <= nnb_skinwire_t::maxEnemies; ++id)
    {
        char const *label = name(id);
        if (!label || !*label || Bstrlen(label) >= NNB_SKIN_NAME - 8)
            continue;
        enemies[++enemyCount] = id;
        enemyNames[id] = label;
    }
    waitForSkinArt = false;
    for (auto const &cmd : pendingSkins)
        if (cmd.list) listSkins();
        else NNB_ChooseSkin(cmd.query ? nullptr : cmd.name.c_str());
    pendingSkins.clear();
}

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

static bool sameSkinName(char const *a, char const *b)
{
    auto skip = [](char c) { return c == ' ' || c == '-' || c == '_'; };
    for (;;)
    {
        while (skip(*a)) ++a;
        while (skip(*b)) ++b;
        if (!*a || !*b) return *a == *b;
        if (Btolower((unsigned char)*a) != Btolower((unsigned char)*b)) return false;
        ++a;
        ++b;
    }
}

void NNB_ChooseSkin(char const *name)
{
    if (waitForSkinArt)
    {
        pendingSkins.push_back({false, !name, name ? name : ""});
        return;
    }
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
        if (!pack && !builtInName(index)[0] && enemyCount)
        {
            char *end = nullptr;
            long const n = Bstrtol(value, &end, 10);
            for (int i = 1; i <= enemyCount; ++i)
            {
                int const id = enemies[i], number = builtins.count + id - 1;
                if ((end != value && !*end && n == number) || sameSkinName(value, enemyNames[id]))
                {
                    NNB_SelectSkinChoice(i);
                    LOG_F(INFO, "Player skin/profile: %s (%d)", enemyNames[id], number);
                    return;
                }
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
        LOG_F(INFO, "Custom player skin selected: %s%s", NNB_SkinAt(custom).name, nnbvoice::description(custom));
    else if (int const id = NNB_LocalEnemy())
        LOG_F(INFO, "Player skin/profile: %s (%d)", enemyNames[id], builtins.count + id - 1);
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

void NNB_ConfigureSkins(nnb_skinchoices_t choices, bool waitForArt)
{
    builtins = choices;
    waitForSkinArt = waitForArt;
    // Duke's existing numeric skin cvar also accepts this selector.
    if (!choices.parse)
        OSD_RegisterFunction("skin", "skin [name|number|custom:pack|default]: change multiplayer appearance", skinCommand);
}

// Shared by the native game selector and the single-game web clients.
// Keep the original argument alive until the game has read its config.
bool NNB_SkinOption(int argc, char const *const *argv, int *index)
{
    char const *arg = argv[*index];
    if (*arg != '-') return false;
    arg += (arg[1] == '-') ? 2 : 1;
    char const *value = Bstrchr(arg, '=');
    size_t const n = value ? (size_t)(value - arg) : Bstrlen(arg);
    if (!((n == 4 && !Bstrncasecmp(arg, "skin", n)) || (n == 3 && !Bstrncasecmp(arg, "skn", n))))
        return false;
    if (value)
    {
        ++value;
        while (std::isspace((unsigned char)*value)) ++value;
    }
    else if (*index + 1 < argc && argv[*index + 1][0] != '-')
        value = argv[++(*index)];
    if (!value || !*value)
        LOG_F(WARNING, "--skin requires a built-in number or name, custom pack name, or default.");
    else
        requestedSkin = value;
    return true;
}

void NNB_ApplyRequestedSkin()
{
    NNB_ImportsReady();
    // Profile scripts can restore both a native appearance and a pack.
    // Apply launch arguments only once, after those settings are read.
    if (requestedSkin)
    {
        NNB_ChooseSkin(requestedSkin);
        requestedSkin = nullptr;
    }
}

static void listSkins()
{
    if (waitForSkinArt)
    {
        pendingSkins.push_back({true, false, {}});
        return;
    }
    int const selected = NNB_SkinIndex(), native = currentBuiltIn(), enemy = NNB_LocalEnemy();
    for (int i = 0; i < builtins.count; ++i)
        if (builtInName(i)[0])
            LOG_F(INFO, "%c %s (built-in %d)", !selected && !enemy && i == native ? '*' : ' ', builtInName(i), i);
    for (int i = 1; i <= enemyCount; ++i)
    {
        int const id = enemies[i];
        LOG_F(INFO, "%c %s (built-in %d)", enemy == id ? '*' : ' ', enemyNames[id], builtins.count + id - 1);
    }
    for (int i = 1; i <= NNB_SkinCount(); ++i)
        LOG_F(INFO, "%c %s (custom%s)", i == selected ? '*' : ' ', NNB_SkinAt(i).name, nnbvoice::description(i));
}

void NNB_RegisterSkinCommands()
{
    OSD_RegisterFunction("playerskin", "playerskin [name|number|custom:pack|default]: change multiplayer appearance", skinCommand);
    OSD_RegisterFunction("listskins", "listskins: show built-in and installed player skins", [](osdcmdptr_t) -> int
    {
        listSkins();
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

static uint32_t localSkinKey(bool allowPacks)
{
    if (int const enemy = NNB_LocalEnemy())
        return nnb_skinwire_t::enemyKey(enemy);
    return allowPacks ? skins[NNB_SkinIndex()].key : 0;
}

int NNB_OfferSkins(uint8_t *data, int room, int host, bool dedicated)
{
    uint32_t const key = dedicated ? 0 : localSkinKey(build_allowCustomPlayerSkins);
    return roster.offer(data, room, build_allowCustomPlayerSkins, host, key, timerGetTicks());
}

int NNB_ReceiveSkins(uint8_t const *data, int size, uint8_t *reply, int room, int local)
{
    bool const previous = roster.allowed;
    if (!roster.receive(data, size, timerGetTicks()))
        return 0;
    if (previous != roster.allowed && getenv("NNB_SKINLOG"))
        LOG_F(INFO, "Player skins: server policy %d", (int)roster.allowed);
    if (roster.allowed && getenv("NNB_SKINLOG"))
        for (int i = 0; i < roster.slots; ++i)
            if (i != local && roster.keys[i])
                NNB_FindSkin(roster.keys[i], i);
    // Default players have nothing to send. A change back to the default
    // needs an explicit zero only until it is visible in the host's roster.
    uint32_t const key = localSkinKey(roster.allowed);
    return key || roster.get(local, timerGetTicks()) ? roster.reply(reply, room, key) : 0;
}

void NNB_AcceptSkin(int slot, uint8_t const *data, int size)
{
    roster.accept(slot, data, size, build_allowCustomPlayerSkins, timerGetTicks());
}

bool NNB_SkinsVisible(int local, bool host)
{
    if (local < 0) return false;
    bool const packs = host ? build_allowCustomPlayerSkins : roster.enabled(timerGetTicks());
    if (!packs) return false;
    if (NNB_SkinIndex()) return true;
    for (auto const key : roster.keys)
        if (key && !nnb_skinwire_t::enemyId(key)) return NNB_SkinCount() > 0;
    return false;
}

static int skinFrame(NNB_SkinPose pose, int direction, int frame)
{
    static int const shoot[] = { 1069, 1071, 1072, 1073, 1070 };
    switch (pose)
    {
        case NNB_SkinPose::Throw:
        case NNB_SkinPose::Melee:
        case NNB_SkinPose::Fire:   return shoot[direction];
        case NNB_SkinPose::CrouchFire:
        case NNB_SkinPose::Crawl:
        case NNB_SkinPose::Crouch: return 1044 + direction * 4 + frame;
        case NNB_SkinPose::Swim:   return 1114 + direction * 4 + frame;
        case NNB_SkinPose::Jump:   return 1074 + direction * 4;
        case NNB_SkinPose::Fall:   return 1076 + direction * 4;
        case NNB_SkinPose::Climb:  return 1024 + direction * 4 + frame;
        case NNB_SkinPose::Dying:  return 1152 + frame;
        case NNB_SkinPose::Dead:   return 1160;
        case NNB_SkinPose::Pain:
        case NNB_SkinPose::Stand:  return 1094 + direction * 4;
        case NNB_SkinPose::Run:    return 1094 + direction * 4 + frame;
    }
    return -1;
}

int NNB_FindSkin(uint32_t key, int slot)
{
    if (!key || nnb_skinwire_t::enemyId(key))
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

int NNB_PlayerEnemy(int slot, int local)
{
    if ((unsigned)slot >= nnb_skinwire_t::slots) return 0;
    if (slot == local) return NNB_LocalEnemy();
    int const id = nnb_skinwire_t::enemyId(roster.get(slot, timerGetTicks()));
    return enemyNames[id] ? id : 0;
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
    int const oldFoot = (NNB_SkinBottom(t->picnum, centered) - t->yoffset) * t->yrepeat;
    int const height = tilesiz[reference].y;
    int const ry = clamp((baseHeight + height / 2) / height, 1, 255);
    t->xrepeat = clamp((t->xrepeat * ry + t->yrepeat / 2) / t->yrepeat, 1, 255);
    t->yrepeat = ry;
    int const foot = NNB_SkinBottom(tile, centered) * ry;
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

// Some actors (including SW's stationary characters) have attack and
// idle art, but no death strip. Rotate the loaded sprite towards the
// ground in nine steps. The lowest opaque row of each cropped frame meets
// the floor. Like other generated tiles, these live only for this level.
struct FallStrip { int source; int16_t tiles[8]; };
static std::vector<FallStrip> falls;
static nnb_skinbody_t bodies[MAXSPRITES];
static bool haveBodies;
static uint16_t bottomPadding[MAXTILES]; // transparent rows + 1, zero until first use

void NNB_ClearSkinBodies()
{
    falls.clear();
    Bmemset(bottomPadding, 0, sizeof(bottomPadding));
    Bmemset(bodies, -1, sizeof(bodies));
    haveBodies = false;
}

void NNB_RecordSkinBody(int body, int source, int slot, int id)
{
    if ((unsigned)body >= MAXSPRITES || (unsigned)source >= MAXSPRITES || (unsigned)slot >= NNB_MAX_SLOTS)
        return;
    bodies[body] = { (int16_t)source, (int8_t)slot, (int8_t)id };
    if (id > 0) haveBodies = true;
}

bool NNB_HaveSkinBodies() { return haveBodies; }

nnb_skinbody_t const *NNB_SkinBody(int body, int source)
{
    return (unsigned)body < MAXSPRITES && source >= 0 && bodies[body].source == source ? &bodies[body] : nullptr;
}

int NNB_FallingFrame(int src, int frame)
{
    if ((unsigned)src >= MAXUSERTILES || !NNB_SkinArt(src) || (unsigned)frame > 8) return -1;
    if (!frame) return src;
    auto it = falls.begin();
    while (it != falls.end() && it->source != src) ++it;
    if (it == falls.end()) it = falls.insert(it, FallStrip{src, {}});
    int16_t &cached = it->tiles[frame - 1];
    if (cached && waloff[cached]) return cached;
    int const w = tilesiz[src].x, h = tilesiz[src].y;
    if (w > 256 || h > 256) return -1;
    int const angle = frame * frame * 8;
    int const c = sintable[angle + 512], s = sintable[angle];
    int const width = ((w*c + h*s) >> 14) + 2, height = ((w*s + h*c) >> 14) + 2;
    std::vector<uint8_t> pixels(width * height, 255);
    if (!waloff[src]) tileLoad(src);
    auto const *data = (uint8_t const *)waloff[src];
    if (!data) return -1;
    int left = width, right = -1, top = height, bottom = -1;
    for (int x = 0; x < width; ++x)
        for (int y = 0; y < height; ++y)
        {
            int const u = 2*x + 1 - width, v = 2*y + 1 - height;
            int const sx = (u*c + v*s + (w << 14)) >> 15;
            int const sy = (v*c - u*s + (h << 14)) >> 15;
            if ((unsigned)sx >= (unsigned)w || (unsigned)sy >= (unsigned)h || data[sx*h+sy] == 255) continue;
            pixels[x*height+y] = data[sx*h+sy];
            left = min(left, x); right = max(right, x);
            top = min(top, y); bottom = max(bottom, y);
        }
    if (bottom < top) return -1;
    int const result = artCrossplayReserveTile(right - left + 1, bottom - top + 1);
    if (result < 0) return -1;
    for (int x = left; x <= right; ++x)
        Bmemcpy((uint8_t *)waloff[result] + (x-left)*(bottom-top+1), &pixels[x*height+top], bottom-top+1);
    tileInvalidate(result, -1, -1);
    cached = result;
    return result;
}

// A few otherwise complete corpse images (Billy Ray and the SS officer)
// have transparent rows below the body. Measure those once per level.
// Living animation frames keep their authored stride and hover.
static int restingPadding(int tile)
{
    if (bottomPadding[tile]) return bottomPadding[tile] - 1;
    int const w = tilesiz[tile].x, h = tilesiz[tile].y;
    if (!waloff[tile]) tileLoad(tile);
    auto const *pixels = (uint8_t const *)waloff[tile];
    if (!pixels) return 0;
    for (int y = h - 1; y >= 0; --y)
        for (int x = 0; x < w; ++x)
            if (pixels[x*h+y] != 255)
            {
                bottomPadding[tile] = h - y;
                return h - y - 1;
            }
    bottomPadding[tile] = 1;
    return 0;
}

// Use a fixed standing scale across all poses. A short frame is supposed
// to be short. Its tile origin, including a centered sprite's half-height,
// is not the ground. Only change the transient copy used for drawing.
bool NNB_PlaceEnemy(tspriteptr_t t, int slot, int enemy, NNB_SkinPose pose, int tile,
                    int xr, int yr, int foot, bool flip, int palette)
{
    if (!NNB_SkinArt(tile) || !t->xrepeat || !t->yrepeat ||
        (t->cstat & (CSTAT_SPRITE_ALIGNMENT | CSTAT_SPRITE_INVISIBLE))) return false;
    t->picnum = tile;
    // Some actor ART has its own animation for map previews. Letting
    // Build advance a second time can turn an idle pose into a walk.
    t->clipdist = (t->clipdist & ~TSPR_FLAGS_SLAB) | TSPR_FLAGS_NO_AUTOANIM;
    t->pal = palette;
    t->xoffset = t->yoffset = 0;
    t->xrepeat = clamp(xr, 1, 255);
    t->yrepeat = clamp(yr, 1, 255);
    t->cstat &= ~(CSTAT_SPRITE_XFLIP | CSTAT_SPRITE_YFLIP);
    if (flip) t->cstat |= CSTAT_SPRITE_XFLIP;
    int const pad = pose == NNB_SkinPose::Dead || pose == NNB_SkinPose::Dying ? restingPadding(tile) : 0;
    t->z = foot - (NNB_SkinBottom(tile, t->cstat & CSTAT_SPRITE_YCENTER) - pad) * 4 * t->yrepeat;
    if (enemy) NNB_TraceEnemy(slot, NNB_EnemyName(enemy), pose, t);
    return true;
}

void NNB_TraceEnemy(int slot, char const *name, NNB_SkinPose pose, tspriteptr_t t, int pieces)
{
    static char const *const trace = getenv("NNB_SKINLOG");
    if (!trace || (unsigned)slot >= NNB_MAX_SLOTS) return;
    // Measure the rendered result (including multi-piece SEQs) rather
    // than logging the floor position requested by the caller.
    int foot = INT_MIN;
    for (int i = 0; i < pieces; ++i)
    {
        auto const &s = t[i];
        int const bottom = NNB_SkinBottom(s.picnum, s.cstat & CSTAT_SPRITE_YCENTER) - s.yoffset;
        int const pad = pose == NNB_SkinPose::Dead || pose == NNB_SkinPose::Dying ? restingPadding(s.picnum) : 0;
        foot = max(foot, s.z + (bottom - pad) * 4 * s.yrepeat);
    }
    static char const *const actions[] = { "stand", "run", "fire", "jump", "fall", "crouch", "swim",
        "dead", "dying", "crawl", "crouch-fire", "pain", "melee", "climb", "throw" };
    static_assert(ARRAY_SIZE(actions) == (unsigned)NNB_SkinPose::Throw + 1, "skin poses");
    static struct Trace { char const *name; int pose, tile, foot; uint32_t when; } last[NNB_MAX_SLOTS][2];
    auto &prev = last[slot][pose == NNB_SkinPose::Dead];
    uint32_t const now = timerGetTicks();
    if (prev.name == name && prev.pose == (int)pose && now - prev.when < 1000 &&
        (Bstrcmp(trace, "frames") ||
         (prev.tile == t->picnum &&
          (pose != NNB_SkinPose::Dying || prev.foot == foot || now - prev.when < 50)))) return;
    prev = {name, (int)pose, t->picnum, foot, now};
    LOG_F(INFO, "Enemy skin: slot %d, %s, %s, tile %d, size %dx%d, z %d, foot %d, flip %d", slot, name,
          actions[(int)pose], (int)t->picnum, (int)t->xrepeat, (int)t->yrepeat, t->z, foot,
          !!(t->cstat & CSTAT_SPRITE_XFLIP));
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
