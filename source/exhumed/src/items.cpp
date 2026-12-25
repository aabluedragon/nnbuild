//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 sirlemonhead, Nuke.YKT

This file is part of PCExhumed.

PCExhumed is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------

#include "items.h"
#include "anims.h"
#include "player.h"
#include "exhumed.h"
#include "light.h"
#include "lighting.h"
#include "sound.h"
#include "status.h"
#include "engine.h"
#include "sequence.h"
#include "random.h"
#include "init.h"
#include "input.h"
#include "object.h"
#include "save.h"
#include "kexinv.h"
#include "kexbreak.h"
#include "nnboverhead.h"

struct AnimInfo
{
    short a;
    short repeat;
};

AnimInfo nItemAnimInfo[] = {
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { 6, 64 },
    { -1, 48 },
    { 0, 64 },
    { 1, 64 },
    { -1, 32 },
    { 4, 64 },
    { 5, 64 },
    { 16, 64 },
    { 10, 64 },
    { -1, 32 },
    { 8, 64 },
    { 9, 64 },
    { -1, 40 },
    { -1, 32 },
    { 7, 64 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { 14, 64 },
    { 15, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { 17, 48 },
    { 18, 48 },
    { 19, 48 },
    { 20, 48 },
    { 24, 64 },
    { 21, 64 },
    { 23, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { 11, 30 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 },
    { -1, 32 }
};

short nItemMagic[] = { 500, 1000, 100, 500, 400, 200, 700, 0 };

/*

short something
short x/y repeat

*/

short nRegenerates;
short nFirstRegenerate;
short nMagicCount;


void BuildItemAnim(short nSprite)
{
    int nItem = sprite[nSprite].statnum - 906;

    // Kex's rare vase map drop (and any converted Item_Map) already carries
    // the remaster's composited scroll tile. Do not add the classic animated
    // map overlay on top of it; lotag 11 is still retained for pickup logic.
    if (g_kexMode && nItem == 5)
    {
        sprite[nSprite].owner = -1;
        sprite[nSprite].yrepeat = sprite[nSprite].xrepeat = 64;
        return;
    }

    if (nItemAnimInfo[nItem].a >= 0)
    {
        int nAnim = BuildAnim(nSprite, 41, nItemAnimInfo[nItem].a, sprite[nSprite].x, sprite[nSprite].y, sprite[nSprite].z, sprite[nSprite].sectnum, nItemAnimInfo[nItem].repeat, 20);
        int nAnimSprite = GetAnimSprite(nAnim);

        if (nItem == 44) {
            sprite[nAnimSprite].cstat |= 2;
        }

        changespritestat(nAnimSprite, sprite[nSprite].statnum);

        sprite[nAnimSprite].owner = nAnim;
        sprite[nAnimSprite].hitag = sprite[nSprite].hitag;
    }
    else
    {
        sprite[nSprite].owner = -1;
        sprite[nSprite].yrepeat = nItemAnimInfo[nItem].repeat;
        sprite[nSprite].xrepeat = nItemAnimInfo[nItem].repeat;
    }
}

void DestroyItemAnim(short nSprite)
{
    int16_t nAnim = sprite[nSprite].owner;

    if (nAnim >= 0) {
        DestroyAnim(nAnim);
    }
}

void ItemFlash()
{
    // The remaster uses a blue 192-alpha overlay, not a DOS palette wash.
    if (g_kexMode)
        KexHud_PickupFlash();
    else
        TintPalette(16, 16, 16);
}

void FillItems(short nPlayer)
{
    for (int i = 0; i < 6; i++)
    {
        PlayerList[nPlayer].items[i] = 5;
    }

    PlayerList[nPlayer].nMagic = kMaxMagic;

    if (nPlayer == nLocalPlayer)
    {
        ItemFlash();
        SetMagicFrame();
    }

    if (nPlayerItem[nPlayer] == -1) {
        SetPlayerItem(nPlayer, 0);
    }
}

void UseEye(short nPlayer)
{
    if (nPlayerInvisible[nPlayer] >= 0) {
        nPlayerInvisible[nPlayer] = 900;
    }

    int nSprite = PlayerList[nPlayer].nSprite;

    sprite[nSprite].cstat |= 0x8000;

    int const floorSprite = nPlayerFloorSprite[nPlayer];
    if ((unsigned)floorSprite < kMaxSprites)
        sprite[floorSprite].cstat |= 0x8000;

    if (nPlayer == nLocalPlayer)
    {
        ItemFlash();
        D3PlayFX(StaticSound[kSoundItemUse], nSprite);
    }
}

void UseMask(short nPlayer)
{
    PlayerList[nPlayer].nMaskAmount = 1350;
    PlayerList[nPlayer].nAir = 100;

    if (nPlayer == nLocalPlayer)
    {
        SetAirFrame();
        D3PlayFX(StaticSound[kSoundItemUse], PlayerList[nPlayer].nSprite);
    }
}

void UseTorch(short nPlayer)
{
    if (!nPlayerTorch[nPlayer]) {
        SetTorch(nPlayer, 1);
    }

    nPlayerTorch[nPlayer] = 900;
}

void UseHeart(short nPlayer)
{
    if (PlayerList[nPlayer].nHealth < KexInv_MaxHealth(nPlayer)) {
        PlayerList[nPlayer].nHealth = KexInv_MaxHealth(nPlayer);
    }

    if (nPlayer == nLocalPlayer)
    {
        ItemFlash();
        SetHealthFrame(1);
        D3PlayFX(StaticSound[kSoundItemUse], PlayerList[nPlayer].nSprite);
    }
}

// invincibility
void UseScarab(short nPlayer)
{
    if (PlayerList[nPlayer].invincibility < 900) {
        PlayerList[nPlayer].invincibility = 900;
    }

    if (nPlayer == nLocalPlayer)
    {
        ItemFlash();
        D3PlayFX(StaticSound[kSoundItemUse], PlayerList[nPlayer].nSprite);
    }
}

// faster firing
void UseHand(short nPlayer)
{
    nPlayerDouble[nPlayer] = 1350;

    if (nPlayer == nLocalPlayer)
    {
        ItemFlash();
        D3PlayFX(StaticSound[kSoundItemUse], PlayerList[nPlayer].nSprite);
    }
}

void UseItem(short nPlayer, short nItem)
{
    switch (nItem)
    {
        case 0:
            UseHeart(nPlayer);
            break;
        case 1:
            UseScarab(nPlayer);
            break;
        case 2:
            UseTorch(nPlayer);
            break;
        case 3:
            UseHand(nPlayer);
            break;
        case 4:
            UseEye(nPlayer);
            break;
        case 5:
            UseMask(nPlayer);
            break;
        default:
            break;
    }

    PlayerList[nPlayer].items[nItem]--;
    int nItemCount = PlayerList[nPlayer].items[nItem];

    int nMagic = nItemMagic[nItem];

    if (nPlayer == nLocalPlayer)
    {
        BuildStatusAnim(156 + (nItemCount * 2), 0);
    }

    if (!nItemCount)
    {
        for (nItem = 0; nItem < 6; nItem++)
        {
            if (PlayerList[nPlayer].items[nItem] > 0) {
                break;
            }
        }

        if (nItem == 6) {
            nItem = -1;
        }
    }

    PlayerList[nPlayer].nMagic -= nMagic;
    SetPlayerItem(nPlayer, nItem);

    if (nPlayer == nLocalPlayer) {
        SetMagicFrame();
    }
}

void UseCurItem(short nPlayer)
{
    int nItem = nPlayerItem[nPlayer];

    if (nItem >= 0)
    {
        if (PlayerList[nPlayer].items[nItem] > 0)
        {
            if (nItemMagic[nItem] <= PlayerList[nPlayer].nMagic)
            {
                sPlayerInput[nPlayer].nItem = nItem;
            }
        }
    }
}

// TODO - bool return type?
int GrabItem(short nPlayer, short nItem)
{
    if (PlayerList[nPlayer].items[nItem] >= 5) {
        return 0;
    }

    PlayerList[nPlayer].items[nItem]++;

    if (nPlayerItem[nPlayer] < 0 || nItem == nPlayerItem[nPlayer]) {
        SetPlayerItem(nPlayer, nItem);
    }

    return 1;
}

void DropMagic(short nSprite)
{
    if (lFinaleStart) {
        return;
    }

    nMagicCount--;

    if (nMagicCount <= 0)
    {
        int nAnim = BuildAnim(
            -1,
            64,
            0,
            sprite[nSprite].x,
            sprite[nSprite].y,
            sprite[nSprite].z,
            sprite[nSprite].sectnum,
            48,
            4);

        int nAnimSprite = GetAnimSprite(nAnim);

        sprite[nAnimSprite].owner = nAnim;

        AddFlash(sprite[nAnimSprite].sectnum, sprite[nAnimSprite].x, sprite[nAnimSprite].y, sprite[nAnimSprite].z, 128);
        changespritestat(nAnimSprite, 950);

        nMagicCount = RandomSize(2);
    }
}

void InitItems()
{
    nRegenerates = 0;
    nFirstRegenerate = -1;
    nMagicCount = 0;
}

void StartRegenerate(short nSprite)
{
    spritetype *pSprite = &sprite[nSprite];

    for (int i = nFirstRegenerate, count = nRegenerates; count > 0 && (unsigned)i < MAXSPRITES; --count)
    {
        if (i == nSprite)
            return;
        i = sprite[i].ang;
    }

    pSprite->xvel = pSprite->xrepeat;
    pSprite->zvel = pSprite->shade;
    pSprite->yvel = pSprite->pal;
    pSprite->extra = levelnum <= kMap20 ? 270 : 1350;
    pSprite->ang = nFirstRegenerate;

    pSprite->cstat = 0x8000;
    pSprite->xrepeat = 1;
    pSprite->yrepeat = 1;
    pSprite->pal = 1;

    nRegenerates++;
    nFirstRegenerate = nSprite;
}

void DoRegenerates()
{
    int previous = -1;
    int nSprite = nFirstRegenerate;
    for (int remaining = nRegenerates; remaining > 0 && (unsigned)nSprite < MAXSPRITES; --remaining)
    {
        auto &item = sprite[nSprite];
        int const next = item.ang;
        if (item.extra > 0 && --item.extra > 0)
            previous = nSprite;
        else
        {
            BuildAnim(-1, 38, 0, item.x, item.y, item.z, item.sectnum, 64, 4);
            D3PlayFX(StaticSound[kSoundTorchOn], nSprite);
            item.xrepeat = item.yrepeat = item.xvel;
            item.pal = item.yvel;
            item.shade = item.zvel;
            item.xvel = item.yvel = item.zvel = 0;
            item.cstat = item.statnum == kStatExplodeTrigger ? 0x101 : 0;
            item.ang = 0;
            if (previous < 0)
                nFirstRegenerate = next;
            else
                sprite[previous].ang = next;
            --nRegenerates;
        }
        nSprite = next;
    }
}

int GetAnkhPicnum()
{
    // The health meter's ankh stays legible at a distance. The magic burst
    // is mostly transparent between its few thin arcs.
    return seq_GetSeqPicnum(kSeqStatus, 125, 0);
}

void DrawRegenerateMarkers()
{
    int nSprite = nFirstRegenerate;
    for (int left = nRegenerates; left > 0 && (unsigned)nSprite < MAXSPRITES && spritesortcnt < maxspritesonscreen; --left)
    {
        auto const &item = sprite[nSprite];
        if (item.statnum != kStatExplodeTrigger && (unsigned)item.sectnum < (unsigned)numsectors && bitmap_test(gotsector, item.sectnum))
        {
            auto &marker = tsprite[spritesortcnt++];
            marker = {};
            marker.x = item.x;
            marker.y = item.y;
            marker.z = item.z;
            marker.sectnum = item.sectnum;
            marker.owner = nSprite;
            marker.picnum = GetAnkhPicnum();
            marker.xrepeat = marker.yrepeat = NNB_IconRepeat(marker.picnum);
            marker.cstat = CSTAT_SPRITE_ALIGNMENT_WALL;
            marker.ang = ((int(totalclock) & 255) << 3);
            marker.shade = -16;
        }
        nSprite = item.ang;
    }
}

class ItemsLoadSave : public LoadSave
{
public:
    virtual void Load();
    virtual void Save();
};

void ItemsLoadSave::Load()
{
    Read(&nRegenerates, sizeof(nRegenerates));
    Read(&nFirstRegenerate, sizeof(nFirstRegenerate));
    Read(&nMagicCount, sizeof(nMagicCount));
}

void ItemsLoadSave::Save()
{
    Write(&nRegenerates, sizeof(nRegenerates));
    Write(&nFirstRegenerate, sizeof(nFirstRegenerate));
    Write(&nMagicCount, sizeof(nMagicCount));
}

static ItemsLoadSave* myLoadSave;

void ItemsLoadSaveConstruct()
{
    myLoadSave = new ItemsLoadSave();
}
