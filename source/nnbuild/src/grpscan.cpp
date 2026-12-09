#define NNBUILD_FURY_CRC (int32_t)0xE175FB41
#define NNBUILD_FURY_BASE_CRC (int32_t)0xF3A52423

// Ion Fury comes as two different fury.grp files: the game alone, and the game
// with its expansion Aftershock (Steam and GOG replace the first with the
// second for those who have the expansion). They are different games to play
// together (Net_LobbyBaseGameName) and each has its own definitions file
// (G_DefaultDefFile).
#define DUKE_GRP_EXTRA_INTERNAL_ENTRIES \
    { "Ion Fury: Aftershock", NNBUILD_FURY_CRC, 160826590, GAMEFLAG_FURY|GAMEFLAG_NOCLASSIC|GAMEFLAG_NOPOLYMER, 0, "scripts/main.con", NULL }, \
    { "Ion Fury", NNBUILD_FURY_BASE_CRC, 92644105, GAMEFLAG_FURY|GAMEFLAG_NOCLASSIC|GAMEFLAG_NOPOLYMER, 0, "scripts/main.con", NULL },

#define DUKE_GRP_EXTRA_SCRIPT_SYMBOLS \
    scriptfile_addsymbolvalue("GAMEFLAG_FURY", GAMEFLAG_FURY); \
    scriptfile_addsymbolvalue("GAMEFLAG_STANDALONE", GAMEFLAG_STANDALONE); \
    scriptfile_addsymbolvalue("GAMEFLAG_NOCLASSIC", GAMEFLAG_NOCLASSIC); \
    scriptfile_addsymbolvalue("FURY_CRC", NNBUILD_FURY_CRC);

#include "../../build/include/duke_grpscan_wrapper.cpp.inc"

#undef DUKE_GRP_EXTRA_SCRIPT_SYMBOLS
#undef DUKE_GRP_EXTRA_INTERNAL_ENTRIES

// Ion Fury without Aftershock: its fury.grp is not Aftershock's (whose
// definitions, ashock.def, it does not have). Any other fury.grp counts as
// Aftershock, the one this program played first.
bool G_FuryWithoutAftershock(void)
{
    if (!FURY)
        return false;
    if (g_selectedGrp && g_selectedGrp->type)
    {
        if (g_selectedGrp->type->crcval == NNBUILD_FURY_BASE_CRC)
            return true;
        if (g_selectedGrp->type->crcval == NNBUILD_FURY_CRC)
            return false;
    }
    return g_gameNamePtr && !Bstrcmp(g_gameNamePtr, "Ion Fury");
}

// True when a file with this checksum and size is a known base game archive
// (not an add-on), so a multiplayer peer is expected to own it already.
bool G_IsBaseGrp(uint32_t crc, int32_t size)
{
    for (auto const *grp = listgrps; grp; grp = grp->next)
        if (!grp->dependency && !(grp->game & GAMEFLAG_ADDON) &&
            static_cast<uint32_t>(grp->crcval) == crc && grp->size == size)
            return true;
    return false;
}

#undef NNBUILD_FURY_BASE_CRC
#undef NNBUILD_FURY_CRC
