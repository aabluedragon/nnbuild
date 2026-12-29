#pragma once

#include "build.h"
#include "../../glue/nnbskinwire.h"

// Index zero uses the game's own player appearance. Indices never go on
// the wire or into a savegame. The local preference is stored by name.
enum { NNB_SKIN_MAX = 64, NNB_SKIN_NAME = 40, NNB_SKIN_CHOICES = 1 + nnb_skinwire_t::maxEnemies + NNB_SKIN_MAX };
struct nnb_skin_t
{
    char name[NNB_SKIN_NAME];
    char label[15];
    char path[BMAX_PATH];
    char art[BMAX_PATH];
    uint32_t key;
};

extern char nnb_customSkin[NNB_SKIN_NAME];
extern int32_t nnb_playerOneLiners;
// Built-in appearances keep the game's native network messages and art.
// The common selector also handles local packs without sending filenames.
struct nnb_skinchoices_t
{
    int count = 1;
    char const *(*name)(int) = nullptr;
    int (*current)() = nullptr;
    void (*choose)(int) = nullptr;
    int (*parse)(char const *) = nullptr;
    // Some games have a separate legacy model bit (including a voice).
    // Switching to a new character must also retire that model.
    void (*replaceModel)() = nullptr;
};
void NNB_RegisterSkinCommands();
void NNB_ConfigureSkins(nnb_skinchoices_t choices = {}, bool waitForArt = false);
// Stable enemy IDs are 1..count. The callback returns null for missing
// artwork. Call once after this game's tiles and sequences are available.
void NNB_ConfigureEnemies(int count, char const *(*name)(int));
int NNB_EnemyCount();
int NNB_LocalEnemy();
int NNB_PlayerEnemy(int slot, int local);
char const *NNB_EnemyName(int id);
// Shared menu order: default, available native enemies, imported packs.
int NNB_SkinChoices();
char const *NNB_SkinChoiceLabel(int row);
int NNB_SkinChoice();
void NNB_SelectSkinChoice(int row);
bool NNB_SkinOption(int argc, char const *const *argv, int *index);
void NNB_ApplyRequestedSkin();
void NNB_ChooseSkin(char const *name);
bool artCrossplaySkinArtName(char const *path, char *out, size_t room);
uint32_t artCrossplaySkinBufferKey(char const *data, int32_t size, char const *artFile, int16_t sourceTile);
// Local, explicit user action. Returns a diagnostic on failure, nullptr on success.
char const *NNB_ImportSkin(char const *path, char const *filename);
int NNB_SkinCount();
nnb_skin_t const &NNB_SkinAt(int index);
int NNB_SkinIndex();
int NNB_SkinPreview(int frame);
// Position and bounds in menu pixels, optional scrolling origin in 16.16.
bool NNB_DrawSkinPreview(int tile, int pal, int cx, int bottom, int width, int height,
                         int32_t originX = 0, int32_t originY = 0);
void NNB_SelectSkin(int index);
bool NNB_SkinTemplate(char const *name = nullptr, bool live = true, bool pack = false);
char const *NNB_SkinTemplateLabel();
int NNB_AddSkinTemplate(char const *name, bool folder);
void NNB_ResetSkins();
void NNB_ForgetSkin(int slot);
int NNB_OfferSkins(uint8_t *data, int room, int host, bool dedicated);
int NNB_ReceiveSkins(uint8_t const *data, int size, uint8_t *reply, int room, int local);
void NNB_AcceptSkin(int slot, uint8_t const *data, int size);
void NNB_TraceSkin(int slot, int index, int frame, int height);
bool NNB_SkinsVisible(int local, bool host);
int NNB_PlayerSkin(int slot, int local, bool host);
int NNB_FindSkin(uint32_t key, int slot);
enum class NNB_SkinPose { Stand, Run, Fire, Jump, Fall, Crouch, Swim, Dead, Dying, Crawl, CrouchFire, Pain, Melee, Climb, Throw };
inline bool NNB_SkinArt(int tile)
{
    return (unsigned)tile < MAXTILES && tilesiz[tile].x > 1 && tilesiz[tile].y > 1;
}
// A skin has selected the exact pose and view. Don't let ART animation
// advance it again, including when projecting the same frame onto a floor.
inline void NNB_SetSkinFrame(tspriteptr_t t, int tile)
{
    t->picnum = tile;
    t->clipdist = (t->clipdist & ~TSPR_FLAGS_SLAB) | TSPR_FLAGS_NO_AUTOANIM;
}
// Build's facing sprites round an odd height up at the centre, in
// software and Polymost alike. Return the bottom offset in tile pixels.
inline int NNB_SkinBottom(int tile, bool centered)
{
    return (centered ? (tilesiz[tile].y + 1) / 2 : 0) - picanm[tile].yofs;
}
bool artCrossplayHasSkinTile(int game, int tile);
// Renderer-only identity for an existing body. The source tag (owner
// or XSPRITE index) guards against reuse of the sprite slot.
struct nnb_skinbody_t { int16_t source; int8_t slot, id; };
void NNB_ClearSkinBodies();
void NNB_RecordSkinBody(int body, int source, int slot, int id);
nnb_skinbody_t const *NNB_SkinBody(int body, int source);
bool NNB_HaveSkinBodies();
int NNB_FallingFrame(int tile, int stage); // 0 (upright) to 8 (on the floor)
void NNB_TraceEnemy(int slot, char const *name, NNB_SkinPose pose, tspriteptr_t t, int pieces = 1);
bool NNB_PlaceEnemy(tspriteptr_t t, int slot, int enemy, NNB_SkinPose pose, int tile,
                    int xr, int yr, int foot, bool flip, int palette);
bool NNB_DrawPlayerSkin(tspriteptr_t t, int slot, int index, int viewX, int viewY,
                        NNB_SkinPose pose, int baseHeight);
