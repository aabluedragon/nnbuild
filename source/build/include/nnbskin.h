#pragma once

#include "build.h"
#include "../../glue/nnbskinwire.h"

// Index zero uses the game's own player appearance. Indices never go on
// the wire or into a savegame. The local preference is stored by name.
enum { NNB_SKIN_MAX = 64, NNB_SKIN_NAME = 40 };
struct nnb_skin_t
{
    char name[NNB_SKIN_NAME];
    char label[15];
    char path[BMAX_PATH];
    char art[BMAX_PATH];
    uint32_t key;
};

extern char nnb_customSkin[NNB_SKIN_NAME];
// Built-in appearances keep the game's native network messages and art.
// The common selector also handles local packs without sending filenames.
struct nnb_skinchoices_t
{
    int count = 1;
    char const *(*name)(int) = nullptr;
    int (*current)() = nullptr;
    void (*choose)(int) = nullptr;
    int (*parse)(char const *) = nullptr;
};
void NNB_RegisterSkinCommands();
void NNB_ConfigureSkins(nnb_skinchoices_t choices = {});
void NNB_RequestSkin(char const *name);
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
enum class NNB_SkinPose { Stand, Run, Fire, Jump, Fall, Crouch, Swim, Dead };
bool NNB_DrawPlayerSkin(tspriteptr_t t, int slot, int index, int viewX, int viewY,
                        NNB_SkinPose pose, int baseHeight);
