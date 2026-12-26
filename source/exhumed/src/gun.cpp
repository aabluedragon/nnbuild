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

#include "build.h"
#include "gun.h"
#include "engine.h"
#include "init.h"
#include "player.h"
#include "exhumed.h"
#include "view.h"
#include "move.h"
#include "status.h"
#include "bubbles.h"
#include "typedefs.h"
#include "sound.h"
#include "ra.h"
#include "snake.h"
#include "grenade.h"
#include "lighting.h"
#include "light.h"
#include "input.h"
#include "util.h"
#include "anims.h"
#include "runlist.h"
#include "bullet.h"
#include "random.h"
#include "trigdat.h"
#include "object.h"
#include "save.h"
#include "kexbreak.h"
#include "kexinv.h"
#include "nnbnet.h"     // NNBuild: lag compensation (ExNet_RewindShotBegin)
#include "nnbzeroping.h"   // NNBuild: this player's own shots are shown at once (every game)
#include "timer.h"
#include <string.h>
#include <assert.h>

Weapon WeaponInfo[] = {
    { kSeqSword,   { 0, 1, 3,  7, -1,  2,  4, 5, 6, 8, 9, 10 }, 0, 0, 0, kTrue },
    { kSeqPistol,  { 0, 3, 2,  4, -1,  1,  0, 0, 0, 0, 0, 0 },  1, 0, 1, kFalse },
    { kSeqM60,     { 0, 5, 6, 16, -1, 21,  0, 0, 0, 0, 0, 0 },  2, 0, 1, kFalse },
    { kSeqFlamer,  { 0, 2, 5,  5,  6,  1,  0, 0, 0, 0, 0, 0 },  3, 4, 1, kFalse },
    { kSeqGrenade, { 0, 2, 3,  4, -1,  1,  0, 0, 0, 0, 0, 0 },  4, 0, 1, kTrue },
    { kSeqCobra,   { 0, 1, 2,  2, -1,  4,  0, 0, 0, 0, 0, 0 },  5, 0, 1, kTrue },
    { kSeqRavolt,  { 0, 1, 2,  3, -1,  4,  0, 0, 0, 0, 0, 0 },  6, 0, 1, kTrue },
    // NNBuild: the Manacle. MANACLE.SEQ (kexmap.py build_manacle_seq):
    // 0 raise, 1 lower, 2 idle, 3 charge (held while fire is down),
    // 4 release (fires on its first frame). Ammo type 7, six shots.
    { kSeqManacle, { 0, 2, 3,  4, -1,  1,  0, 0, 0, 0, 0, 0 },  7, 0, 1, kTrue },
    { kSeqRothands,{ 0, 1, 2, -1, -1, -1,  0, 0, 0, 0, 0, 0 },  7, 0, 0, kTrue },
    { kSeqDead,    { 1, 0, 0,  0,  0,  0,  0, 0, 0, 0, 0, 0 },  0, 1, 0, kFalse },
    { kSeqDeadEx,  { 1, 0, 0,  0,  0,  0,  0, 0, 0, 0, 0, 0 },  0, 1, 0, kFalse },
    { kSeqDeadBrn, { 1, 0, 0,  0,  0,  0,  0, 0, 0, 0, 0, 0 },  0, 1, 0, kFalse }
};
static_assert(kWeaponMummified == kMaxWeapons && kWeaponDeadBrn + 1 == ARRAY_SIZE(WeaponInfo),
              "Keep weapon, mummy and death sequence indices in sync");

short nTemperature[kMaxPlayers];
short nMinAmmo[] = { 0, 24, 51, 50, 1, 0, 0, 0 };
short word_96E26 = 0;

// KEX presents the local weapon as a lightly sprung part of the camera. These
// are render-only, so they deliberately do not enter the player/net state.
static int s_kexTurnSway;
static int s_kexWeaponJumpBob;

bool g_gunAhead;

static struct
{
    int32_t tick, moves;        // the tick being run ahead, and what totalmoves is in it
    bool shown;                 // the weapon is drawn from <view>
} s_ahead;

int g_chosenWeapon;

bool Gun_IsShown(int nPlayer)
{
    // (Not in the match run ahead, net_ahead.cpp: what that shows is not on
    // the gun's record.)
    return !g_gunAhead && !g_nnbAhead && g_nnbZeroPing && nPlayer == nLocalPlayer && ExNet_AsyncPlayer();
}

int32_t Gun_AheadNow(void)
{
    return s_ahead.tick;
}

// A sound of player <nPlayer>'s weapon.
static void GunSound(int nPlayer, int nSound)
{
    if (nSound == -1)
        return;
    if (g_gunAhead ? !NNB_ZpAhead(s_ahead.tick, NNB_ZP_SOUND | (nSound & 0xffff))
                   : Gun_IsShown(nPlayer) && NNB_ZpMatch(ExNet_PresentationTick(), NNB_ZP_SOUND | (nSound & 0xffff)))
        return;
    D3PlayFX(nSound, PlayerList[nPlayer].nSprite);
}

void Gun_HideShown(int nPlayer, int nAnim, bool blood)
{
    if (Gun_IsShown(nPlayer) && NNB_ZpMatchHit(ExNet_PresentationTick(), blood) && nAnim >= 0)
        NNB_ZpHide(GetAnimSprite(nAnim));
}

static void GunImpactFrame(nnb_zpimpact_t const &i, int nFrame, tspriteptr_t t)
{
    seq_DressSprite(t, (int)(intptr_t)i.what, nFrame);
    int const nShade = t->shade + ((sector[i.sect].ceilingstat & 1) ? sector[i.sect].ceilingshade : sector[i.sect].floorshade) + 6;
    t->shade = clamp(nShade, -128, 127);
}

// As BuildAnim, in the picture alone.
void Gun_ShowImpact(int nSeq, int nFlags, int nRepeat, int x, int y, int z, int nSector, bool blood)
{
    NNB_ZpNote(s_ahead.tick, blood ? NNB_ZP_BLOOD : NNB_ZP_PUFF);
    if (nSeq < 0 || (unsigned)nSector >= (unsigned)numsectors)
        return;
    int const nFirst = SeqOffsets[nSeq];
    nnb_zpimpact_t i = {};
    i.x = x;
    i.y = y;
    i.z = z;
    i.sect = nSector;
    i.frames = SeqSize[nFirst];
    i.msPerFrame = 33;
    i.xrepeat = i.yrepeat = nRepeat;
    i.pal = RemapPLU((nFlags & 4) ? 4 : 0);
    i.shade = (nFlags & 4) ? -64 : -12;
    i.cstat = (nFlags & 0x80) ? 2 : 0;
    i.dress = GunImpactFrame;
    i.what = (void const *)(intptr_t)nFirst;
    NNB_ZpImpact(i);
    for (int f = 0; f < i.frames; f++)
    {
        int const nSound = seq_GetFrameSound(nFirst, f);
        if (nSound != -1)
        {
            PlayFXAtXYZ(nSound, x, y, z, nSector);
            break;
        }
    }
}

static int KexWeaponSpring(int value, int target, int divisor)
{
    int const delta = target - value;
    if (!delta)
        return value;

    // Integer render offsets otherwise stop one or two pixels short of the
    // target forever. Keep the response smooth while guaranteeing rest.
    int step = delta / divisor;
    if (!step)
        step = delta < 0 ? -1 : 1;
    return value + step;
}


void RestoreMinAmmo(short nPlayer)
{
    for (int i = 0; i < kMaxWeapons; i++)
    {
        if (i == kWeaponGrenade) {
            continue;
        }

        if ((1 << i) & nPlayerWeapons[nPlayer])
        {
            int const nRestore = g_kexMode ? min((int)nMinAmmo[i], KexInv_AmmoMax(i)) : nMinAmmo[i];
            if (nRestore > PlayerList[nPlayer].nAmmo[i]) {
                PlayerList[nPlayer].nAmmo[i] = (short)nRestore;
            }
        }
    }

    CheckClip(nPlayer);
}

void FillWeapons(short nPlayer)
{
    nPlayerWeapons[nPlayer] = 0xFFFF; // turn on all bits

    for (int i = 0; i < kMaxWeapons; i++)
    {
        if (WeaponInfo[i].bUsesAmmo) {
            PlayerList[nPlayer].nAmmo[i] = g_kexMode ? KexInv_AmmoMax(i) : 99;
        }
    }

    CheckClip(nPlayer);

    if (nPlayer == nLocalPlayer)
    {
        short nWeapon = PlayerList[nPlayer].nCurrentWeapon;
        SetCounter((unsigned)nWeapon < kMaxWeapons ? PlayerList[nPlayer].nAmmo[nWeapon] : 0);
    }
}

static uint8_t s_manacleTicks[kMaxPlayers];
static uint8_t s_manacleCharge[kMaxPlayers];

void ResetPlayerWeapons(short nPlayer)
{
    for (int i = 0; i < kMaxWeapons; i++)
    {
        PlayerList[nPlayer].nAmmo[i] = 0;
    }

    PlayerList[nPlayer].nCurrentWeapon = 0;
    PlayerList[nPlayer].nWeaponState = 0;
    PlayerList[nPlayer].nWeaponFrame = 0;

    nPlayerGrenade[nPlayer] = -1;
    nPlayerWeapons[nPlayer] = 1 << kWeaponSword;
    nPlayerOldWeapon[nPlayer] = kWeaponSword;
    nPistolClip[nPlayer] = 6;
    nPlayerClip[nPlayer] = 0;
    s_manacleTicks[nPlayer] = s_manacleCharge[nPlayer] = 0;
}

void InitWeapons()
{
    memset(nPlayerGrenade, 0, sizeof(nPlayerGrenade));
    memset(nGrenadePlayer, 0, sizeof(nGrenadePlayer));
}

// NNBuild: the Manacle charges while fire is held -- one more bolt per
// twelve ticks, to eight -- and lets them all go on release.
#define KEX_MANACLE_AMMO        6
#define KEX_MANACLE_CHARGE_TICKS 12
#define KEX_MANACLE_MAX_CHARGE  8
int KexManacle_LastShot;        // bolts fired by the last release, for the self-test

// A_HitScan gives M60 a RFloatVal(0.0416) roll around both player-view axes.
// One full Build turn is 2*pi radians, so its signed 16-bit random fraction
// is 27 Build angles at the endpoint. Keep both independently sampled, just
// as the two callback arguments are evaluated by KEX.
static int KexM60SpreadAngle()
{
    constexpr int kKexM60SpreadAngle = 27;
    int const signedRandom = RandomSize(16) - 32768;
    return (int)(((int64_t)signedRandom * kKexM60SpreadAngle) / 65536);
}

// machete_fire_left/right both call A_PlayerMelee(160, 20, 80, ...). The
// source action launches a ray from the player actor's 80-unit raised point,
// follows the current view pitch, and limits the *three-dimensional* trace to
// 160 KEX world units. The native sword predates free look, has a 150-unit
// horizontal trace and carries 25 damage, so it cannot represent this action
// in KEX mode without a dedicated bridge.
enum : int
{
    kKexMacheteReach = 160,
    kKexMacheteDamage = 20,
    kKexMacheteHeight = 80,
};

static bool KexMacheteInRange(int x0, int y0, int z0,
                              int x1, int y1, int z1)
{
    // Converted XY is six Build units per KEX unit. Build Z is sixteen times
    // that scale, so reduce it to the same six-unit scale before measuring.
    int64_t const dx = (int64_t)x1 - x0;
    int64_t const dy = (int64_t)y1 - y0;
    int64_t const dz = ((int64_t)z1 - z0) / 16;
    int64_t const limit = (int64_t)kKexMacheteReach * 6;
    return dx * dx + dy * dy + dz * dz <= limit * limit;
}

static int KexPlayerMacheteTrace(short nPlayer, int *x, int *y, int *z,
                                 short *nSector)
{
    short const nSprite = PlayerList[nPlayer].nSprite;
    int const pitch = (fix16_to_int(sPlayerInput[nPlayer].horizon) - 92) << 2;
    int const yaw = sprite[nSprite].ang;
    int const cosPitch = Cos(pitch);
    int const xvect = mulscale14(Cos(yaw), cosPitch);
    int const yvect = mulscale14(Sin(yaw), cosPitch);

    // In KEX, actor Z is up-positive. The source endpoint uses the same
    // forward direction as projectiles, while Build's Z axis is down-positive
    // and is sixteen times its XY world scale.
    vec3_t const start = {
        sprite[nSprite].x,
        sprite[nSprite].y,
        sprite[nSprite].z - kKexMacheteHeight * 16 * 6,
    };
    hitdata_t hitData;
    hitscan(&start, *nSector, xvect, yvect, -Sin(pitch) * 16, &hitData,
            CLIPMASK1);

    if (!KexMacheteInRange(start.x, start.y, start.z,
                           hitData.x, hitData.y, hitData.z))
        return 0;

    *x = hitData.x;
    *y = hitData.y;
    *z = hitData.z;
    *nSector = hitData.sect;
    if (hitData.sprite > -1)
        return hitData.sprite | 0xC000;
    if (hitData.wall > -1)
        return hitData.wall | 0x8000;
    return 0;
}

static bool KexMacheteContractMatches()
{
    int const reach = kKexMacheteReach * 6;
    return kKexMacheteDamage == 20 && kKexMacheteHeight == 80
        && KexMacheteInRange(0, 0, 0, reach, 0, 0)
        && !KexMacheteInRange(0, 0, 0, reach + 1, 0, 0);
}

static int s_kexWeaponSelftest = -1;

static void KexWeapon_RunSelftest(short nSprite)
{
    if (s_kexWeaponSelftest < 0)
        s_kexWeaponSelftest = g_kexMode && Bgetenv("NNB_KEX_WEAPON_TEST") ? 1 : 0;
    if (s_kexWeaponSelftest != 1)
        return;

    s_kexWeaponSelftest = 2;
    int const nPitch = (fix16_to_int(sPlayerInput[nLocalPlayer].horizon) - 92) << 2;
    bool const exact = KexMacheteContractMatches()
        && KexCobraStaff_PlayerTest(nSprite, nPitch);
    OSD_Printf("Kex player weapon test: %s (machete range/damage/height %d/%d/%d, cobra -32/80/8)\n",
               exact ? "PASS" : "FAIL", kKexMacheteReach,
               kKexMacheteDamage, kKexMacheteHeight);
}

// The console remaster puts the grenade before the flame thrower. Keep the
// DOS numeric enum for save/demo compatibility, but use the remaster's order
// for Kex cycling and pickup auto-selection.
static int const s_kexWeaponOrder[] = { kWeaponSword, kWeaponPistol, kWeaponM60,
                                        kWeaponGrenade, kWeaponFlamer, kWeaponStaff,
                                        kWeaponRing, kWeaponManacle };

static int WeaponOrderSlot(int nWeapon)
{
    if (!g_kexMode)
        return nWeapon;
    for (int i = 0; i < (int)ARRAY_SIZE(s_kexWeaponOrder); i++)
        if (s_kexWeaponOrder[i] == nWeapon)
            return i;
    return nWeapon;
}

void SetNewWeapon(short nPlayer, short nWeapon)
{
    if (nWeapon == kWeaponMummified)
    {
        if (PlayerList[nPlayer].nHealth <= 0)
            return;
        PlayerList[nPlayer].nLastWeapon = PlayerList[nPlayer].nCurrentWeapon;
        PlayerList[nPlayer].bIsFiring = kFalse;
        PlayerList[nPlayer].nWeaponState = 5;
        SetPlayerMummified(nPlayer, kTrue);

        PlayerList[nPlayer].nWeaponFrame = 0;
    }
    else
    {
        if (nWeapon < 0)
        {
            nPlayerOldWeapon[nPlayer] = PlayerList[nPlayer].nCurrentWeapon;
        }
        else if (nWeapon != kWeaponGrenade || PlayerList[nPlayer].nAmmo[kWeaponGrenade] > 0)
        {
            short nCurrentWeapon = PlayerList[nPlayer].nCurrentWeapon;

            if (nCurrentWeapon != kWeaponMummified)
            {
                if (PlayerList[nPlayer].bIsFiring || nWeapon == nCurrentWeapon) {
                    return;
                }
            }
            else
            {
                PlayerList[nPlayer].nCurrentWeapon = nWeapon;
                PlayerList[nPlayer].nWeaponFrame = 0;
            }
        }
        else {
            return;
        }
    }

    PlayerList[nPlayer].nNewWeapon = nWeapon;

    if (nPlayer == nLocalPlayer && !g_gunAhead)
    {
        int nCounter;

        if (nWeapon >= kWeaponSword && nWeapon <= kWeaponManacle) {
            nCounter = PlayerList[nPlayer].nAmmo[nWeapon];
        }
        else {
            nCounter = 0;
        }

        SetCounterImmediate(nCounter);
    }
}

void SetNewWeaponImmediate(short nPlayer, short nWeapon)
{
    SetNewWeapon(nPlayer, nWeapon);

    PlayerList[nPlayer].nCurrentWeapon = nWeapon;
    PlayerList[nPlayer].nNewWeapon = -1;
    PlayerList[nPlayer].nWeaponFrame = 0;
    PlayerList[nPlayer].nWeaponState = 0;
}

void SetNewWeaponIfBetter(short nPlayer, short nWeapon)
{
    if (WeaponOrderSlot(nWeapon) > WeaponOrderSlot(PlayerList[nPlayer].nCurrentWeapon)) {
        SetNewWeapon(nPlayer, nWeapon);
    }
}

// NNBuild: the mouse wheel and the weapon menu set the weapon on this computer
// alone, which a network game knew nothing of (and took back). There it goes
// with the next input, as a weapon key does (GetLocalInput).
void ChooseWeapon(int nWeapon)
{
    if (ExNet_Enabled())
    {
        g_chosenWeapon = nWeapon + 1;
        return;
    }
    StopFiringWeapon(nLocalPlayer);
    SetNewWeapon(nLocalPlayer, nWeapon);
}

// The weapon the next one is counted from: the last one chosen.
static int WeaponToStepFrom(void)
{
    return g_chosenWeapon ? g_chosenWeapon - 1 : ExNet_Enabled() ? Gun_WeaponInHand() : PlayerList[nLocalPlayer].nCurrentWeapon;
}

void SelectNextWeapon()
{
    if (PlayerList[nLocalPlayer].bIsFiring)
        return;

    int nCurrentWeapon = WeaponToStepFrom();
    if (nCurrentWeapon == kWeaponMummified)
        return; // can't change weapon when mummified

    int const nStartSlot = WeaponOrderSlot(nCurrentWeapon);
    int nBits = nPlayerWeapons[nLocalPlayer];

    for (int nStep = 1; nStep < kWeaponMummified; nStep++)
    {
        nCurrentWeapon = g_kexMode
            ? s_kexWeaponOrder[(nStartSlot + nStep) % kWeaponMummified]
            : (nCurrentWeapon + 1 >= kWeaponMummified ? 0 : nCurrentWeapon + 1);
        if (((nBits >> nCurrentWeapon) & 1) && nCurrentWeapon != kWeaponMummified)
        {
            int nAmmoType = WeaponInfo[nCurrentWeapon].nAmmoType;
            if (!WeaponInfo[nCurrentWeapon].bUsesAmmo || PlayerList[nLocalPlayer].nAmmo[nAmmoType])
            {
                ChooseWeapon(nCurrentWeapon);
                return;
            }
        }

    }
}

void SelectPreviousWeapon()
{
    if (PlayerList[nLocalPlayer].bIsFiring)
        return;

    int nCurrentWeapon = WeaponToStepFrom();
    if (nCurrentWeapon == kWeaponMummified)
        return; // can't change weapon when mummified

    int const nStartSlot = WeaponOrderSlot(nCurrentWeapon);
    int nBits = nPlayerWeapons[nLocalPlayer];

    for (int nStep = 1; nStep < kWeaponMummified; nStep++)
    {
        nCurrentWeapon = g_kexMode
            ? s_kexWeaponOrder[(nStartSlot + kWeaponMummified - nStep) % kWeaponMummified]
            : (nCurrentWeapon - 1 < 0 ? kWeaponMummified - 1 : nCurrentWeapon - 1);
        if (((nBits >> nCurrentWeapon) & 1) && nCurrentWeapon != kWeaponMummified)
        {
            int nAmmoType = WeaponInfo[nCurrentWeapon].nAmmoType;
            if (!WeaponInfo[nCurrentWeapon].bUsesAmmo || PlayerList[nLocalPlayer].nAmmo[nAmmoType])
            {
                ChooseWeapon(nCurrentWeapon);
                return;
            }
        }

    }
}

void SelectNewWeapon(short nPlayer)
{
    uint16_t nAvailableWeaponBits = nPlayerWeapons[nPlayer];
    int nWeapon = kWeaponSword;
    for (int i = kWeaponMummified - 1; i >= 0; i--)
    {
        int const candidate = g_kexMode ? s_kexWeaponOrder[i] : i;
        if (nAvailableWeaponBits & (1 << candidate))
        {
            if (!WeaponInfo[candidate].bUsesAmmo || PlayerList[nPlayer].nAmmo[WeaponInfo[candidate].nAmmoType])
            {
                nWeapon = candidate;
                break;
            }
        }
    }

    PlayerList[nPlayer].bIsFiring = kFalse;

    SetNewWeapon(nPlayer, nWeapon);
}

void StopFiringWeapon(short nPlayer)
{
    PlayerList[nPlayer].bIsFiring = kFalse;
}

void FireWeapon(short nPlayer)
{
    if (!PlayerList[nPlayer].bIsFiring) {
        PlayerList[nPlayer].bIsFiring = kTrue;
    }
}

void SetWeaponStatus(short nPlayer)
{
    if (nPlayer != nLocalPlayer || g_gunAhead)
        return;

    short nWeapon = PlayerList[nPlayer].nCurrentWeapon;

    if (nWeapon < 0)
    {
        nCounterBullet = -1;
        SetCounterImmediate(0);
    }
    else
    {
        nCounterBullet = WeaponInfo[nWeapon].nAmmoType;
        SetCounterImmediate(PlayerList[nPlayer].nAmmo[nCounterBullet]);
    }
}

uint8_t WeaponCanFire(short nPlayer)
{
    short nWeapon = PlayerList[nPlayer].nCurrentWeapon;
    short nSector = nPlayerViewSect[nPlayer];

    if (!(SectFlag[nSector] & kSectUnderwater) || WeaponInfo[nWeapon].bFireUnderwater)
    {
        short nAmmoType = WeaponInfo[nWeapon].nAmmoType;

        if (WeaponInfo[nWeapon].bUsesAmmo <= PlayerList[nPlayer].nAmmo[nAmmoType]) {
            return kTrue;
        }
    }

    return kFalse;
}

// UNUSED
void ResetSwordSeqs()
{
    WeaponInfo[kWeaponSword].b[2] = 3;
    WeaponInfo[kWeaponSword].b[3] = 7;
}

int CheckCloseRange(short nPlayer, int *x, int *y, int *z, short *nSector)
{
    short hitSect, hitWall, hitSprite;
    int hitX, hitY, hitZ;

    short nSprite = PlayerList[nPlayer].nSprite;

    int xVect = Sin(sprite[nSprite].ang + 512);
    int yVect = Sin(sprite[nSprite].ang);

    vec3_t startPos = { *x, *y, *z };
    hitdata_t hitData;
    hitscan(&startPos, *nSector, xVect, yVect, 0, &hitData, CLIPMASK1);
    hitX = hitData.x;
    hitY = hitData.y;
    hitZ = hitData.z;
    hitSprite = hitData.sprite;
    hitSect = hitData.sect;
    hitWall = hitData.wall;

    int ecx = sintable[150] >> 3;

    uint32_t xDiff = klabs(hitX - *x);
    uint32_t yDiff = klabs(hitY - *y);

    uint32_t sqrtNum = xDiff * xDiff + yDiff * yDiff;

    if (sqrtNum > INT_MAX)
    {
        OSD_Printf("%s %d: overflow\n", EDUKE32_FUNCTION, __LINE__);
        sqrtNum = INT_MAX;
    }

    if (ksqrt(sqrtNum) >= ecx)
        return 0;

    *x = hitX;
    *y = hitY;
    *z = hitZ;
    *nSector = hitSect;

    if (hitSprite > -1) {
        return hitSprite | 0xC000;
    }
    if (hitWall > -1) {
        return hitWall | 0x8000;
    }

    return 0;
}

void CheckClip(short nPlayer)
{
    if (nPlayerClip[nPlayer] <= 0)
    {
        nPlayerClip[nPlayer] = PlayerList[nPlayer].nAmmo[kWeaponM60];

        if (nPlayerClip[nPlayer] > 99) {
            nPlayerClip[nPlayer] = 99;
        }
    }
}

// The sword on something hard.
static void GunSwordSpark(int nPlayer, int x, int y, int z, int nSector)
{
    if (g_gunAhead)
    {
        if (NNB_ZpAhead(s_ahead.tick, NNB_ZP_SHOT | 0x1000))
            Gun_ShowImpact(12, 0, 30, x, y, z, nSector, false);
        return;
    }
    if (Gun_IsShown(nPlayer))
        NNB_ZpMatch(ExNet_PresentationTick(), NNB_ZP_SHOT | 0x1000);
    Gun_HideShown(nPlayer, BuildAnim(-1, 12, 0, x, y, z, nSector, 30, 0), false);
}

void MoveWeapons(short nPlayer)
{
    static int dword_96E22 = 0;

    if (nPlayer == nLocalPlayer && !g_gunAhead)
        KexWeapon_RunSelftest(PlayerList[nPlayer].nSprite);
    int const nMoves = g_gunAhead ? s_ahead.moves : totalmoves;

    short nSectFlag = SectFlag[nPlayerViewSect[nPlayer]];

    if ((nSectFlag & kSectUnderwater) && (nMoves & 1)) {
        return;
    }

    if (!g_gunAhead)
        nPilotLightFrame++;

    if (nPilotLightFrame >= nPilotLightCount)
        nPilotLightFrame = 0;

    if (!PlayerList[nPlayer].bIsFiring || (nSectFlag & kSectUnderwater))
        nTemperature[nPlayer] = 0;

    short nPlayerSprite = PlayerList[nPlayer].nSprite;
    short nWeapon = PlayerList[nPlayer].nCurrentWeapon;

    if (nWeapon < -1)
    {
        if (PlayerList[nPlayer].nNewWeapon != -1)
        {
            PlayerList[nPlayer].nCurrentWeapon = PlayerList[nPlayer].nNewWeapon;
            PlayerList[nPlayer].nWeaponState = 0;
            PlayerList[nPlayer].nWeaponFrame = 0;
            PlayerList[nPlayer].nNewWeapon = -1;
        }

        return;
    }

    // loc_26ACC
    short eax = PlayerList[nPlayer].nWeaponState;
    short nSeq = WeaponInfo[nWeapon].nSeq;

    short var_3C = WeaponInfo[nWeapon].b[eax] + SeqOffsets[nSeq];

    int var_1C = (nPlayerDouble[nPlayer] > 0) + 1;

    frames = var_1C - 1;

    for (frames = var_1C; frames > 0; frames--)
    {
        GunSound(nPlayer, seq_GetFrameSound(var_3C, PlayerList[nPlayer].nWeaponFrame));

        PlayerList[nPlayer].nWeaponFrame++;

        if (!g_gunAhead && !g_nnbAhead && ++dword_96E22 >= 15) {
            dword_96E22 = 0;
        }

        if (PlayerList[nPlayer].nWeaponFrame >= SeqSize[var_3C])
        {
            if (PlayerList[nPlayer].nNewWeapon == -1)
            {
                switch (PlayerList[nPlayer].nWeaponState)
                {
                    default:
                        break;

                    case 0:
                    {
                        PlayerList[nPlayer].nWeaponState = 1;
                        SetWeaponStatus(nPlayer);
                        break;
                    }
                    case 1:
                    {
                        if (PlayerList[nPlayer].bIsFiring)
                        {
                            if (!WeaponCanFire(nPlayer))
                            {
                                if (!dword_96E22 && !g_gunAhead) {
                                    D3PlayFX(StaticSound[4], PlayerList[nPlayer].nSprite);
                                }
                            }
                            else
                            {
                                if (nWeapon == kWeaponRing)
                                {
                                    // KEX's Ring of Ra does not arm the DOS
                                    // target-following eye. Its fire frame
                                    // calls A_FireRa, which launches a real
                                    // Proj_Ra_Fire even when no target is
                                    // acquired. Keep the old controller as
                                    // the non-KEX/fallback path.
                                    if (!g_kexMode || !KexRaFire_Available())
                                    {
                                        if (Ra[nPlayer].nTarget == -1)
                                            break;

                                        Ra[nPlayer].nAction = 0;
                                        Ra[nPlayer].nFrame  = 0;
                                        Ra[nPlayer].field_C = 1;
                                    }
                                }

                                PlayerList[nPlayer].nWeaponState = 2;

                                if (nWeapon == 0)
                                    break;

                                if (nWeapon == kWeaponGrenade)
                                {
                                    if (!g_gunAhead)
                                        BuildGrenade(nPlayer);
                                    // Retail Amun bombs consume their ammo in
                                    // bomb_throw, not when bomb_fire begins.
                                    if (!g_kexMode)
                                        AddAmmo(nPlayer, kWeaponGrenade, -1);
                                }
                                else if (nWeapon == kWeaponMummified && !g_gunAhead)
                                {
                                    ShootStaff(nPlayer);
                                }
                            }
                        }
                        break;
                    }

                    case 2:
                    case 6:
                    case 7:
                    case 8:
                    {
                        if (nWeapon == kWeaponPistol && nPistolClip[nPlayer] <= 0)
                        {
                            PlayerList[nPlayer].nWeaponState = 3;
                            PlayerList[nPlayer].nWeaponFrame = 0;

                            nPistolClip[nPlayer] = Min(6, PlayerList[nPlayer].nAmmo[kWeaponPistol]);
                            break;
                        }
                        else if (nWeapon == kWeaponGrenade)
                        {
                            if (!PlayerList[nPlayer].bIsFiring)
                            {
                                PlayerList[nPlayer].nWeaponState = 3;
                                break;
                            }
                            else
                            {
                                if (!g_gunAhead)
                                    KexGrenade_Charge(nPlayer);
                                PlayerList[nPlayer].nWeaponFrame = SeqSize[var_3C] - 1;
                                continue;
                            }
                        }
                        else if (nWeapon == kWeaponManacle)
                        {
                            // The grenade's hold, counting charge: release lets go.
                            if (!PlayerList[nPlayer].bIsFiring)
                            {
                                PlayerList[nPlayer].nWeaponState = 3;
                                break;
                            }
                            if (++s_manacleTicks[nPlayer] >= KEX_MANACLE_CHARGE_TICKS)
                            {
                                s_manacleTicks[nPlayer] = 0;
                                if (s_manacleCharge[nPlayer] < KEX_MANACLE_MAX_CHARGE)
                                    s_manacleCharge[nPlayer]++;
                            }
                            PlayerList[nPlayer].nWeaponFrame = SeqSize[var_3C] - 1;
                            continue;
                        }
                        else if (nWeapon == kWeaponMummified)
                        {
                            PlayerList[nPlayer].nWeaponState = 0;
                            PlayerList[nPlayer].nCurrentWeapon = PlayerList[nPlayer].nLastWeapon;

                            nWeapon = PlayerList[nPlayer].nCurrentWeapon;

                            SetPlayerMummified(nPlayer, kFalse);
                            break;
                        }
                        else
                        {
                            // loc_26D88:
                            if (PlayerList[nPlayer].bIsFiring && WeaponCanFire(nPlayer))
                            {
                                if (nWeapon != kWeaponM60 && nWeapon != kWeaponPistol) {
                                    PlayerList[nPlayer].nWeaponState = 3;
                                }
                            }
                            else
                            {
                                if (WeaponInfo[nWeapon].b[4] == -1)
                                {
                                    PlayerList[nPlayer].nWeaponState = 1;
                                }
                                else
                                {
                                    if (nWeapon == kWeaponFlamer && (nSectFlag & kSectUnderwater))
                                    {
                                        PlayerList[nPlayer].nWeaponState = 1;
                                    }
                                    else
                                    {
                                        PlayerList[nPlayer].nWeaponState = 4;
                                    }
                                }
                            }

                            break;
                        }
                    }

                    case 3:
                    case 9:
                    case 10:
                    case 11:
                    {
                        if (nWeapon == kWeaponMummified)
                        {
                            PlayerList[nPlayer].nCurrentWeapon = PlayerList[nPlayer].nLastWeapon;

                            nWeapon = PlayerList[nPlayer].nCurrentWeapon;

                            PlayerList[nPlayer].nWeaponState = 0;
                            break;
                        }
                        else if (nWeapon == kWeaponRing)
                        {
                            if (!WeaponInfo[nWeapon].bUsesAmmo || PlayerList[nPlayer].nAmmo[WeaponInfo[nWeapon].nAmmoType])
                            {
                                if (!PlayerList[nPlayer].bIsFiring) {
                                    PlayerList[nPlayer].nWeaponState = 1;
                                }
                                else {
                                    break;
                                }
                            }
                            else
                            {
                                SelectNewWeapon(nPlayer);
                            }

                            Ra[nPlayer].field_C = 0;
                            break;
                        }
                        else if (nWeapon == kWeaponM60)
                        {
                            CheckClip(nPlayer);
                            PlayerList[nPlayer].nWeaponState = 1;
                            break;
                        }
                        else if (nWeapon == kWeaponManacle)
                        {
                            if (PlayerList[nPlayer].nAmmo[WeaponInfo[nWeapon].nAmmoType])
                                PlayerList[nPlayer].nWeaponState = 1;
                            else
                                SelectNewWeapon(nPlayer);
                            break;
                        }
                        else if (nWeapon == kWeaponGrenade)
                        {
                            if (!WeaponInfo[nWeapon].bUsesAmmo || PlayerList[nPlayer].nAmmo[WeaponInfo[nWeapon].nAmmoType])
                            {
                                PlayerList[nPlayer].nWeaponState = 0;
                                break;
                            }
                            else
                            {
                                SelectNewWeapon(nPlayer);
                                PlayerList[nPlayer].nWeaponState = 5;

                                PlayerList[nPlayer].nWeaponFrame = SeqSize[WeaponInfo[kWeaponGrenade].b[0] + SeqOffsets[nSeq]] - 1; // CHECKME
                                goto loc_flag; // FIXME
                            }
                        }
                        else
                        {
                            if (PlayerList[nPlayer].bIsFiring && WeaponCanFire(nPlayer)) {
                                PlayerList[nPlayer].nWeaponState = 2;
                                break;
                            }

                            if (WeaponInfo[nWeapon].b[4] == -1)
                            {
                                PlayerList[nPlayer].nWeaponState = 1;
                                break;
                            }

                            if (nWeapon == kWeaponFlamer && (nSectFlag & kSectUnderwater))
                            {
                                PlayerList[nPlayer].nWeaponState = 1;
                            }
                            else
                            {
                                PlayerList[nPlayer].nWeaponState = 4;
                            }
                        }
                        break;
                    }

                    case 4:
                    {
                        PlayerList[nPlayer].nWeaponState = 1;
                        break;
                    }

                    case 5:
                    {
                        PlayerList[nPlayer].nCurrentWeapon = PlayerList[nPlayer].nNewWeapon;

                        nWeapon = PlayerList[nPlayer].nCurrentWeapon;

                        PlayerList[nPlayer].nWeaponState = 0;
                        PlayerList[nPlayer].nNewWeapon = -1;

                        SetWeaponStatus(nPlayer);
                        break;
                    }
                }

                // loc_26FC5
                var_3C = SeqOffsets[WeaponInfo[nWeapon].nSeq] + WeaponInfo[nWeapon].b[PlayerList[nPlayer].nWeaponState];
                PlayerList[nPlayer].nWeaponFrame = 0;
            }
            else
            {
                if (PlayerList[nPlayer].nWeaponState == 5)
                {
                    PlayerList[nPlayer].nCurrentWeapon = PlayerList[nPlayer].nNewWeapon;

                    nWeapon = PlayerList[nPlayer].nCurrentWeapon;

                    PlayerList[nPlayer].nNewWeapon = -1;
                    PlayerList[nPlayer].nWeaponState = 0;
                }
                else
                {
                    PlayerList[nPlayer].nWeaponState = 5;
                }

                PlayerList[nPlayer].nWeaponFrame = 0;
                continue;
            }
        } // end of if (PlayerList[nPlayer].field_34 >= SeqSize[var_3C])

loc_flag:

        // loc_27001
        short nFrameFlag = seq_GetFrameFlag(var_3C, PlayerList[nPlayer].nWeaponFrame);

        if (((!(nSectFlag & kSectUnderwater)) || nWeapon == kWeaponRing) && (nFrameFlag & 4))
        {
            // (The light is this computer's own: it comes with the shot that is shown.)
            if (g_gunAhead ? NNB_ZpAhead(s_ahead.tick, NNB_ZP_FLASH)
                           : !g_nnbAhead && (!Gun_IsShown(nPlayer) || !NNB_ZpMatch(ExNet_PresentationTick(), NNB_ZP_FLASH)))
            {
                BuildFlash(nPlayer, sprite[nPlayerSprite].sectnum, 512);
                AddFlash(
                    sprite[nPlayerSprite].sectnum,
                    sprite[nPlayerSprite].x,
                    sprite[nPlayerSprite].y,
                    sprite[nPlayerSprite].z,
                    0);
            }
        }

        if (nFrameFlag & 0x80)
        {
            int nAction = PlayerList[nPlayer].nAction;

            int var_38 = 1;

            if (nAction < 10 || nAction > 12) {
                var_38 = 0;
            }

            if (nPlayer == nLocalPlayer && !Gun_IsShown(nPlayer)) {
                obobangle = bobangle = 512;
            }

            if (!g_kexMode && nWeapon == kWeaponFlamer
                    && (!(nSectFlag & kSectUnderwater)))
            {
                nTemperature[nPlayer]++;

                if (nTemperature[nPlayer] > 50)
                {
                    nTemperature[nPlayer] = 0;
                    PlayerList[nPlayer].nWeaponState = 4;
                    PlayerList[nPlayer].nWeaponFrame = 0;
                }
            }

            short nAmmoType = WeaponInfo[nWeapon].nAmmoType;
            short nAngle = sprite[nPlayerSprite].ang;
            int theX = sprite[nPlayerSprite].x;
            int theY = sprite[nPlayerSprite].y;
            int theZ = sprite[nPlayerSprite].z;

            int ebp = Cos(nAngle) * (sprite[nPlayerSprite].clipdist << 3);
            int ebx = Sin(nAngle) * (sprite[nPlayerSprite].clipdist << 3);

            if (WeaponInfo[nWeapon].c)
            {
                int ecx;

                int theVal = (nMoves + 101) & (WeaponInfo[nWeapon].c - 1);
                if (theVal & 1)
                    ecx = -theVal;
                else
                    ecx = theVal;

                int var_44 = (nAngle + 512) & kAngleMask;
                ebp += (Cos(var_44) >> 11) * ecx;
                ebx += (Sin(var_44) >> 11) * ecx;
            }

            int nHeight = (-GetSpriteHeight(nPlayerSprite)) >> 1;

            if (nAction < 6)
            {
                nHeight -= 1792;
            }
            else
            {
                if (!var_38)
                {
                    nHeight += 1024;
                }
                else {
                    nHeight -= 2560;
                }
            }

            short nSectorB = sprite[nPlayerSprite].sectnum;

            switch (nWeapon)
            {
                // loc_27266:
                case kWeaponSword:
                {
                    int var_28;

                    if (PlayerList[nPlayer].nWeaponState == 2) {
                        var_28 = 6;
                    }
                    else {
                        var_28 = 9;
                    }

                    int cRange;
                    // NNBuild, lag compensation (glue/nnbrewind.h): the swing
                    // is a trace made at once, so the other players stand
                    // where this player saw them for its length. They return
                    // before anybody is hurt.
                    exnet_rewindshot_t rewindShot;
                    ExNet_RewindShotBegin(&rewindShot, nPlayer, 0, kWeaponSword, theX, theY,
                                          theZ - (GetSpriteHeight(nPlayerSprite) >> 1), nSectorB, nAngle);
                    if (g_kexMode)
                    {
                        cRange = KexPlayerMacheteTrace(nPlayer, &theX, &theY,
                                                       &theZ, &nSectorB);
                    }
                    else
                    {
                        nHeight += (92 - fix16_to_int(sPlayerInput[nPlayer].horizon)) << 6;
                        theZ += nHeight;
                        cRange = CheckCloseRange(nPlayer, &theX, &theY, &theZ,
                                                 &nSectorB);
                    }
                    ExNet_RewindShotBack(&rewindShot);

                    if (g_gunAhead)
                        NNB_ZpAhead(s_ahead.tick, NNB_ZP_SHOT | kWeaponSword);
                    else if (Gun_IsShown(nPlayer))
                        NNB_ZpMatch(ExNet_PresentationTick(), NNB_ZP_SHOT | kWeaponSword);

                    if (cRange)
                    {
                        short nDamage = g_kexMode ? kKexMacheteDamage
                                                   : BulletInfo[kWeaponSword].nDamage;

                        if (nPlayerDouble[nPlayer]) {
                            nDamage *= 2;
                        }

                        if ((cRange & 0xC000) >= 0x8000)
                        {
                            if ((cRange & 0xC000) == 0x8000) // hit wall
                            {
                                // loc_2730E:
                                var_28 += 2;
                            }
                            else if ((cRange & 0xC000) == 0xC000) // hit sprite
                            {
                                short nSprite2 = cRange & 0x3FFF;

                                if (sprite[nSprite2].cstat & 0x50)
                                {
                                    var_28 += 2;
                                }
                                else if (KexBreak_IsProp(nSprite2))
                                {
                                    // the remaster's machete breaks the vases too
                                    if (!g_gunAhead)
                                        runlist_DamageEnemy(nSprite2, nPlayerSprite, nDamage);
                                    var_28++;
                                }
                                else if (sprite[nSprite2].statnum > 90 && sprite[nSprite2].statnum <= 199)
                                {
                                    if (!g_gunAhead)
                                        runlist_DamageEnemy(nSprite2, nPlayerSprite, nDamage);

                                    if (sprite[nSprite2].statnum < 102) {
                                        var_28++;
                                    }
                                    else if (sprite[nSprite2].statnum == 102)
                                    {
                                        // loc_27370:
                                        GunSwordSpark(nPlayer, theX, theY, theZ, nSectorB);
                                    }
                                    else if (sprite[nSprite2].statnum == kStatExplodeTrigger) {
                                        var_28 += 2;
                                    }
                                    else {
                                        var_28++;
                                    }
                                }
                                else
                                {
                                    // loc_27370:
                                    GunSwordSpark(nPlayer, theX, theY, theZ, nSectorB);
                                }
                            }
                        }
                    }

                    ExNet_RewindShotEnd(&rewindShot);

                    // loc_27399:
                    PlayerList[nPlayer].nWeaponState = var_28;
                    PlayerList[nPlayer].nWeaponFrame = 0;
                    break;
                }
                case kWeaponFlamer:
                {
                    if (nSectFlag & kSectUnderwater)
                    {
                        if (!g_gunAhead)
                        {
                            DoBubbles(nPlayer);
                            StopSpriteSound(nPlayerSprite);
                        }
                        PlayerList[nPlayer].nWeaponState = 1;
                        PlayerList[nPlayer].nWeaponFrame = 0;
                        break;
                    }
                    else
                    {
                        if (g_kexMode && seq_IsLoaded(kSeqKexFlame))
                        {
                            // flamethrower_fire invokes A_FireProjectile on
                            // all four frames. Unlike the DOS type-3 flame,
                            // each is a real Proj_Flame actor, launched from
                            // the player puppet's 95.25-unit radius with its
                            // authored -48 radius offset and 80-unit height.
                            int const nPitch = (fix16_to_int(
                                sPlayerInput[nPlayer].horizon) - 92) << 2;
                            if (!g_gunAhead)
                                Bullet_CatchUp(BuildKexPlayerFlameProjectile(nPlayerSprite, nPitch),
                                               nPlayer);   // NNBuild: on by the shooter's lag (--zeroping projectiles)
                            break;
                        }
                        if (var_38) {
                            nHeight += 768;
                        }
                        else {
                            nHeight -= 2560;
                        }

                        // fall through to case 1 (kWeaponPistol)
                        fallthrough__;
                    }
                }

                case kWeaponM60:
                {
                    if (nWeapon == kWeaponM60) { // hack(?) to do fallthrough from kWeapon3 into kWeaponPistol without doing the nQuake[] change
                        nQuake[nPlayer] = 128;
                    }
                    // fall through
                    fallthrough__;
                }
                case kWeaponPistol:
                {
                    int var_50 = (fix16_to_int(sPlayerInput[nPlayer].horizon) - 92) << 2;
                    nHeight -= var_50;

                    int nShotAngle = nAngle;
                    if (g_kexMode && nWeapon == kWeaponM60)
                    {
                        // m60_fire calls A_HitScan(4000, .0416, .0416,
                        // 20, 20, 96, ...): source aim plus independently
                        // signed yaw/pitch spread. The classic hit-scan
                        // target shortcut below would otherwise erase it.
                        nShotAngle = (nShotAngle + KexM60SpreadAngle())
                            & kAngleMask;
                        var_50 += KexM60SpreadAngle();
                    }

                    // A_HitScan traces the player actor's current rotation;
                    // it has no target parameter. Retain DOS target snapping
                    // outside KEX mode for demo/legacy compatibility only.
                    if (!g_kexMode && sPlayerInput[nPlayer].nTarget >= 0)
                    {
                        assert(sprite[sPlayerInput[nPlayer].nTarget].sectnum < kMaxSectors);
                        var_50 = sPlayerInput[nPlayer].nTarget + 10000;
                    }

                    if (g_gunAhead)
                    {
                        // (The flame flies: it is the match's.)
                        if (BulletHitsAtOnce(nAmmoType) && NNB_ZpAhead(s_ahead.tick, NNB_ZP_SHOT | nAmmoType))
                            ShowBulletAhead(nPlayer, nAmmoType, nHeight, nShotAngle, var_50);
                        break;
                    }
                    if (BulletHitsAtOnce(nAmmoType) && Gun_IsShown(nPlayer))
                        NNB_ZpMatch(ExNet_PresentationTick(), NNB_ZP_SHOT | nAmmoType);
                    {
                        int const nBullet = BuildBullet(nPlayerSprite, nAmmoType, ebp, ebx, nHeight,
                                                        nShotAngle, var_50, var_1C);
                        if (!BulletHitsAtOnce(nAmmoType))
                            Bullet_CatchUp(nBullet, nPlayer);   // a projectile: on by the shooter's lag (--zeroping projectiles)
                    }
                    break;
                }

                case kWeaponGrenade:
                {
                    if (!g_gunAhead)
                        ThrowGrenade(nPlayer, ebp, ebx, nHeight - 2560, fix16_to_int(sPlayerInput[nPlayer].horizon) - 92);
                    else if (g_kexMode)
                        AddAmmo(nPlayer, kWeaponGrenade, -1);   // (ThrowGrenade takes it)
                    break;
                }
                case kWeaponStaff:
                {
                    if (g_kexMode && KexCobraStaff_Available())
                    {
                        // cobra_staff_anim's cstafffire calls
                        // A_FireProjectile(Proj_Cobra_Green, 0, 0,
                        // -32, 80, 8); it has neither the DOS snake nor
                        // that controller's quake/recoil side effects.
                        int const nPitch = (fix16_to_int(
                            sPlayerInput[nPlayer].horizon) - 92) << 2;
                        if (!g_gunAhead)
                            KexCobraStaff_PlayerFire(nPlayerSprite, nPitch);
                        break;
                    }
                    nQuake[nPlayer] = 512;
                    if (g_gunAhead)
                        break;
                    BuildSnake(nPlayer, nHeight);

                    nXDamage[nPlayer] -= Sin(sprite[nPlayerSprite].ang + 512) << 9;
                    nYDamage[nPlayer] -= Sin(sprite[nPlayerSprite].ang) << 9;
                    break;
                }
                case kWeaponRing:
                    if (g_kexMode && KexRaFire_Available())
                    {
                        // scripts/p_pspr.txt A_FireRa: the direct player
                        // puppet launch uses its own alternating side offset
                        // and a small, authored eight-tick aim wave.
                        int const nPitch = (fix16_to_int(
                            sPlayerInput[nPlayer].horizon) - 92) << 2;
                        if (!g_gunAhead)
                            KexRaFire_PlayerFire(nPlayerSprite, nPitch);
                    }
                    break;

                case kWeaponManacle:
                {
                    // A_FireBolts emits one bolt plus one per charge step. Each
                    // uses the same authored player aim; it is a stacked beam,
                    // not a spread shot.
                    int const nBolts = 1 + s_manacleCharge[nPlayer];
                    int var_50 = (fix16_to_int(sPlayerInput[nPlayer].horizon) - 92) << 2;
                    nHeight -= var_50;
                    // A_FireBolts uses player yaw/pitch directly; unlike the
                    // DOS arrow, it never locks onto the renderer's target.
                    if (!g_kexMode && sPlayerInput[nPlayer].nTarget >= 0)
                        var_50 = sPlayerInput[nPlayer].nTarget + 10000;
                    for (int i = 0; i < nBolts && !g_gunAhead; i++)
                        Bullet_CatchUp(BuildBullet(nPlayerSprite, 18, ebp, ebx, nHeight, nAngle, var_50, var_1C), nPlayer);
                    if (!g_gunAhead)
                        KexManacle_LastShot = nBolts;
                    s_manacleCharge[nPlayer] = 0;
                    s_manacleTicks[nPlayer] = 0;
                    break;
                }

                case kWeaponMummified:
                {
                    // Manacle added a weapon slot but did not change the bullet table.
                    auto const &blast = BulletInfo[7];
                    short nDamage = blast.nDamage;
                    if (nPlayerDouble[nPlayer]) {
                        nDamage *= 2;
                    }

                    if (!g_gunAhead)
                        runlist_RadialDamageEnemy(nPlayerSprite, nDamage, blast.nRadius);
                    break;
                }
            }

            // end of switch, nw_break_2:
            if (nWeapon < kWeaponMummified)
            {
                if (nWeapon != kWeaponGrenade)
                {
                    // The remaster flamethrower burst contains four firing
                    // callbacks but A_ConsumeAmmo exists only on frame zero.
                    // MoveWeapons has already advanced nWeaponFrame, so one
                    // identifies that first frame in its four-frame sequence.
                    bool const consumeAmmo = !g_kexMode
                        || nWeapon != kWeaponFlamer
                        || PlayerList[nPlayer].nWeaponFrame == 1;
                    if (WeaponInfo[nWeapon].bUsesAmmo && consumeAmmo) {
                        AddAmmo(nPlayer, nAmmoType, -1);
                    }

                    if (nWeapon == kWeaponM60) {
                        nPlayerClip[nPlayer]--;
                    }
                    else if (nWeapon == kWeaponPistol) {
                        nPistolClip[nPlayer]--;
                    }
                }

                if (!WeaponInfo[nWeapon].bUsesAmmo || PlayerList[nPlayer].nAmmo[WeaponInfo[nWeapon].nAmmoType])
                {
                    if (nWeapon == kWeaponM60 && nPlayerClip[nPlayer] <= 0)
                    {
                        PlayerList[nPlayer].nWeaponState = 3;
                        PlayerList[nPlayer].nWeaponFrame = 0;
                        // goto loc_27609:
                    }
                }
                else if (nWeapon != kWeaponGrenade)
                {
                    SelectNewWeapon(nPlayer);
                    // go to loc_27609:
                }
            }
        }
    }
}

// ---- --zeroping (glue/nnbzeroping.h): this player's own weapon, run ahead of the match ----
//
// What a weapon is and does is in the player and a few arrays beside it. They
// are put aside, the weapon's own code (MoveWeapons) runs the inputs the match
// has not played yet on them, what came out is kept for drawing, and they are
// put back: the match knows nothing of it. While it runs (g_gunAhead) nothing
// is made and nobody is hurt; its sounds and where its shots land are shown.
// It is done anew for every picture (ExNet_RunWeaponAhead, nnbnet.cpp).
struct GunMine
{
    Player player;
    short nClip, nPistol, nTemp, nOldWeapon, nGrenade, nQuakes;
    uint16_t nWeapons;
    uint8_t manacleTicks, manacleCharge;
    RA ra;
};

static GunMine s_aheadSaved, s_aheadView;
static int32_t s_aheadSeed;
static int s_aheadFrames;

static void GunTake(GunMine *m)
{
    int const p = nLocalPlayer;
    *m = { PlayerList[p], nPlayerClip[p], nPistolClip[p], nTemperature[p], nPlayerOldWeapon[p], nPlayerGrenade[p], nQuake[p],
           nPlayerWeapons[p], s_manacleTicks[p], s_manacleCharge[p], Ra[p] };
}

static void GunPut(GunMine const &m)
{
    int const p = nLocalPlayer;
    PlayerList[p] = m.player;
    nPlayerClip[p] = m.nClip;
    nPistolClip[p] = m.nPistol;
    nTemperature[p] = m.nTemp;
    nPlayerOldWeapon[p] = m.nOldWeapon;
    nPlayerGrenade[p] = m.nGrenade;
    nQuake[p] = m.nQuakes;
    nPlayerWeapons[p] = m.nWeapons;
    s_manacleTicks[p] = m.manacleTicks;
    s_manacleCharge[p] = m.manacleCharge;
    Ra[p] = m.ra;
}

void Gun_AheadReset(void)
{
    s_ahead.shown = false;
    NNB_ZpReset();
}

void Gun_AheadBegin(void)
{
    GunTake(&s_aheadSaved);
    s_aheadSeed = RandomGetSeed();
    s_aheadFrames = frames;
}

void Gun_AheadEnd(bool shown)
{
    GunTake(&s_aheadView);
    GunPut(s_aheadSaved);
    RandomSetSeed(s_aheadSeed);
    frames = s_aheadFrames;
    s_ahead.shown = shown;
}

// One tick of it: what FuncPlayer does to a weapon, and MoveWeapons. <pos>,
// <sect>, <ang>: where the prediction has the player.
void Gun_AheadTick(int32_t tick, int32_t moves, PlayerInput const &input, vec3_t const &pos, int sect, int ang)
{
    int const nPlayer = nLocalPlayer;
    auto &player = PlayerList[nPlayer];
    if (player.nHealth <= 0 || player.bIsMummified || player.nCurrentWeapon >= kWeaponMummified || (unsigned)sect >= (unsigned)numsectors)
        return;

    spritetype *const pSprite = &sprite[player.nSprite];
    vec3_t const oldPos = pSprite->xyz;
    int16_t const oldAng = pSprite->ang, oldSect = pSprite->sectnum;
    auto const oldInput = sPlayerInput[nPlayer];

    pSprite->xyz = pos;
    pSprite->ang = ang & kAngleMask;
    pSprite->sectnum = sect;    // (not its place in the sector's list: that is the match's)
    sPlayerInput[nPlayer] = input;
    if ((unsigned)input.nTarget >= (unsigned)kMaxSprites || sprite[input.nTarget].statnum >= MAXSTATUS)
        sPlayerInput[nPlayer].nTarget = -1;
    RandomSetSeed(NNB_ZpSeed(tick) | 1);
    s_ahead.tick = tick;
    s_ahead.moves = moves;
    g_gunAhead = true;

    if (nQuake[nPlayer])
    {
        nQuake[nPlayer] = -nQuake[nPlayer];
        if (nQuake[nPlayer] > 0)
            nQuake[nPlayer] = max(nQuake[nPlayer] - 512, 0);
    }
    if (input.buttons & kButtonFire)
        FireWeapon(nPlayer);
    else
        StopFiringWeapon(nPlayer);
    int const nKey = (input.buttons >> 13) & 0xF;
    if (nKey && (nPlayerWeapons[nPlayer] & (1 << (nKey - 1))))
        SetNewWeapon(nPlayer, nKey - 1);
    MoveWeapons(nPlayer);

    g_gunAhead = false;
    sPlayerInput[nPlayer] = oldInput;
    pSprite->xyz = oldPos;
    pSprite->ang = oldAng;
    pSprite->sectnum = oldSect;
}

int Gun_ViewQuake(void)
{
    return s_ahead.shown ? s_aheadView.nQuakes : nQuake[nLocalPlayer];
}

int Gun_WeaponInHand(void)
{
    auto const &player = s_ahead.shown ? s_aheadView.player : PlayerList[nLocalPlayer];
    return player.nNewWeapon >= 0 ? player.nNewWeapon : player.nCurrentWeapon;
}

static void DrawWeaponsNow(int smooth);

static bool s_drawingAhead;  // testing aid (NNB_WEAPONLOG)

void DrawWeapons(int smooth)
{
    s_drawingAhead = false;
    if (!s_ahead.shown || PlayerList[nLocalPlayer].nHealth <= 0 || PlayerList[nLocalPlayer].nCurrentWeapon >= kWeaponMummified)
        return DrawWeaponsNow(smooth);
    GunMine match;
    GunTake(&match);
    GunPut(s_aheadView);
    s_drawingAhead = true;
    DrawWeaponsNow(smooth);
    s_drawingAhead = false;
    GunPut(match);
}

static void DrawWeaponsNow(int smooth)
{
    if (bCamera) {
        return;
    }

    short nWeapon = PlayerList[nLocalPlayer].nCurrentWeapon;
    if (nWeapon < -1) {
        return;
    }

    short var_34 = PlayerList[nLocalPlayer].nWeaponState;

    short var_30 = SeqOffsets[WeaponInfo[nWeapon].nSeq];

    short var_28 = var_30 + WeaponInfo[nWeapon].b[var_34];

    int8_t nShade = sector[initsect].ceilingshade;

    int nDouble = nPlayerDouble[nLocalPlayer];
    int nPal = kPalNormal;

    if (nDouble)
    {
        if (word_96E26) {
            nPal = kPalRedBrite;
        }

        word_96E26 = word_96E26 == 0;
    }

    nPal = RemapPLU(nPal);

    int nVal = totalvel[nLocalPlayer] >> 1;

    // CHECKME - not & 0x7FF?
    int nBobAngle = angle_interpolate16(obobangle, bobangle, smooth);
    {
        int ownVel, ownAngle;   // NNBuild: our own sway in a match (ExNet_OwnBob)
        if (ExNet_OwnBob(&ownVel, &ownAngle))
            nVal = ownVel >> 1, nBobAngle = ownAngle;
    }
    int	yOffset = (nVal * (sintable[nBobAngle & 0x3FF] >> 8)) >> 9;
    {
        static bool const bobLog = Bgetenv("NNB_BOBLOG") != nullptr;   // testing aid: the weapon's sway, picture by picture
        if (bobLog)
            fprintf(stderr, "boblog: at %.1f ms angle %d vel %d y %d\n", timerGetFractionalTicks(), nBobAngle, nVal, yOffset);
    }
    if (g_kexMode)
        yOffset = (int)(yOffset * clamp(kex_view_bob_height, .5f, 10.f));

    int xOffset = 0;

    if (var_34 == 1)
    {
        xOffset = ((Sin(nBobAngle + 512) >> 8) * nVal) >> 8;
    }
    else
    {
        xOffset = 0;
        obobangle = bobangle = 512;
        ExNet_OwnBobSet(512);
    }

    if (g_kexMode && var_34 == 1)
    {
        // Exhumed's input angle is the yaw consumed on the most recent game
        // tick.  It gives the remaster-style weapon lag on a turn without
        // changing aim, movement or any networked state.
        int const turnTarget = clamp(-(int)sPlayerInput[nLocalPlayer].nAngle * 2, -16, 16);
        s_kexTurnSway = KexWeaponSpring(s_kexTurnSway, turnTarget, 3);
        xOffset += (int)(s_kexTurnSway * clamp(kex_turn_sway, .1f, 1.f));

        // The native KEX w_jumpSpringApply option applies the weapon spring
        // to vertical player motion. Build already exposes that motion as the
        // local puppet's zvel; retaining a small spring makes the effect a
        // presentation setting rather than a change to jump physics.
        int const nPlayerSprite = PlayerList[nLocalPlayer].nSprite;
        int const jumpTarget = kex_weapon_jump_bobbing && (unsigned)nPlayerSprite < (unsigned)kMaxSprites
            ? clamp(-sprite[nPlayerSprite].zvel / 256, -24, 24) : 0;
        s_kexWeaponJumpBob = KexWeaponSpring(s_kexWeaponJumpBob, jumpTarget, 4);
        yOffset += s_kexWeaponJumpBob;
    }
    else
    {
        s_kexTurnSway = 0;
        s_kexWeaponJumpBob = 0;
    }

    if ((nWeapon == kWeaponDead || nWeapon == kWeaponDeadEx) && windowxy2.y != 0)
    {
        // If the current "weapon" is either the normal or explosive death arm (which are treated as "weapons"),
        // and the window's Y does not equal zero (to avoid inadvertent division by zero below), we determine
        // special X offsets, since these two produce "gun sequences" that are cut off on the side for screen
        // ratios that are wider than standard/4:3.
        //
        // Rot/mummy and burn death arm "weapons" don't suffer from this issue (they have intrinsically wider art).
        //
        // The xOffset calculated below is later added to the standard X offset of 160 when the "gun sequence"
        // is being drawn.
        float screenRatio = (float)windowxy2.x / windowxy2.y; // Safe from division by zero.
        float newX        = ceil(120 * screenRatio);

        // For standard 4:3 ratio (1.333333) or slimmer, we want to add nothing (take the max between zero and
        // xOffset), all wider ratios must offset.
        //
        // Examples which result in no change:
        // 120 * 1.25       == 150, so (150 - 160) == -10 offset (slimmer than 4:3)
        // 120 * 1.333333   == 160, so (160 - 160) == 0 offset (this is 4:3)
        //
        // Examples which result in positive offsets (all wider than 4:3):
        // 120 * 1.5        == 180, so (180 - 160) == +20 offset
        // 120 * 1.6        == 192, so (192 - 160) == +32 offset
        // 120 * 1.706667   == 205, so (205 - 160) == +45 offset
        // 120 * 1.777778   == 214, so (214 - 160) == +54 offset
        xOffset = max(0, int(newX) - 160);
    }

    if (nWeapon < 0) {
        nShade = sprite[PlayerList[nLocalPlayer].nSprite].shade;
    }

    int const drawFrame = PlayerList[nLocalPlayer].nWeaponFrame;
    int const drawState = var_34;
    NNB_ZpDrawnLog(nWeapon, drawState, drawFrame, s_drawingAhead);   // testing aid
    if (nWeapon == 3 && drawState == 1) {
        // If the weapon is the flamer, draw the pilot light that sits at the muzzle.
        seq_DrawPilotLightSeq(xOffset, yOffset);
    }
    seq_DrawGunSequence(var_28, drawFrame, xOffset, yOffset, nShade, nPal);

    if (nWeapon != kWeaponM60)
        return;

    switch (drawState)
    {
        default:
            return;

        case 0:
        {
            int nClip = nPlayerClip[nLocalPlayer];

            if (nClip <= 0)
                return;

            int nSeqOffset;

            if (nClip <= 3)
            {
                nSeqOffset = var_30 + 1;
            }
            else if (nClip <= 6)
            {
                nSeqOffset = var_30 + 2;
            }
            else if (nClip <= 25)
            {
                nSeqOffset = var_30 + 3;
            }
            else if (nClip > 25)
            {
                nSeqOffset = var_30 + 4;
            }

            seq_DrawGunSequence(nSeqOffset, drawFrame, xOffset, yOffset, nShade, nPal);
            return;
        }
        case 1:
        {
            int nClip = nPlayerClip[nLocalPlayer];

            short edx = (nClip % 3) * 4;

            if (nClip <= 0) {
                return;
            }

            seq_DrawGunSequence(var_30 + 8, edx, xOffset, yOffset, nShade, nPal);

            if (nClip <= 3) {
                return;
            }

            seq_DrawGunSequence(var_30 + 9, edx, xOffset, yOffset, nShade, nPal);

            if (nClip <= 6) {
                return;
            }

            seq_DrawGunSequence(var_30 + 10, edx, xOffset, yOffset, nShade, nPal);

            if (nClip <= 25) {
                return;
            }

            seq_DrawGunSequence(var_30 + 11, edx, xOffset, yOffset, nShade, nPal);
            return;
        }
        case 2:
        {
            int nClip = nPlayerClip[nLocalPlayer];

            short dx = drawFrame;

            if (nClip <= 0) {
                return;
            }

            seq_DrawGunSequence(var_30 + 8, dx, xOffset, yOffset, nShade, nPal);

            if (nClip <= 3) {
                return;
            }

            seq_DrawGunSequence(var_30 + 9, dx, xOffset, yOffset, nShade, nPal);

            if (nClip <= 6) {
                return;
            }

            seq_DrawGunSequence(var_30 + 10, dx, xOffset, yOffset, nShade, nPal);

            if (nClip <= 25) {
                return;
            }

            seq_DrawGunSequence(var_30 + 11, dx, xOffset, yOffset, nShade, nPal);
            return;
        }

        case 3:
        case 4:
            return;

        case 5:
        {
            int nClip = nPlayerClip[nLocalPlayer];

            short ax = PlayerList[nLocalPlayer].nWeaponFrame;

            if (nClip <= 0) {
                return;
            }

            int nSeqOffset;

            if (nClip <= 3)
            {
                nSeqOffset = var_30 + 20;
            }
            else if (nClip <= 6)
            {
                nSeqOffset = var_30 + 19;
            }
            else if (nClip <= 25)
            {
                nSeqOffset = var_30 + 18;
            }
            else
            {
                nSeqOffset = var_30 + 17;
            }

            seq_DrawGunSequence(nSeqOffset, ax, xOffset, yOffset, nShade, nPal);
            return;
        }
    }
}

class GunLoadSave : public LoadSave
{
public:
    virtual void Load();
    virtual void Save();
};

void GunLoadSave::Load()
{
    // The state of a network match holds every player's (an ordinary save
    // the local player's alone): how hot each flamethrower is decides when it
    // stops firing, and the host's own value read into this computer's own
    // player put the two apart.
    if (LoadSave::IsNetworkSnapshot())
    {
        Read(nTemperature, sizeof(nTemperature));
        Read(s_manacleTicks, sizeof(s_manacleTicks));
        Read(s_manacleCharge, sizeof(s_manacleCharge));
    }
    else
        Read(&nTemperature[nLocalPlayer], sizeof(nTemperature[nLocalPlayer]));
    ReadMine(&word_96E26, sizeof(word_96E26));   // (drawing only: this computer's)
}

void GunLoadSave::Save()
{
    if (LoadSave::IsNetworkSnapshot())
    {
        Write(nTemperature, sizeof(nTemperature));
        Write(s_manacleTicks, sizeof(s_manacleTicks));
        Write(s_manacleCharge, sizeof(s_manacleCharge));
    }
    else
        Write(&nTemperature[nLocalPlayer], sizeof(nTemperature[nLocalPlayer]));
    Write(&word_96E26, sizeof(word_96E26));
}

static GunLoadSave* myLoadSave;

void GunLoadSaveConstruct()
{
    myLoadSave = new GunLoadSave();
}
