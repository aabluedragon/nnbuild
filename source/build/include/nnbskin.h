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
bool artCrossplaySkinArtName(char const *path, char *out, size_t room);
int NNB_SkinCount();
nnb_skin_t const &NNB_SkinAt(int index);
int NNB_SkinIndex();
int NNB_SkinPreview(int frame);
void NNB_SelectSkin(int index);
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
