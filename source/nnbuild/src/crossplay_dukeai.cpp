//-------------------------------------------------------------------------
// NNBuild crossplay: Duke enemy AI hosted by a foreign game runtime.
//
// When a non-Duke runtime (currently Shadow Warrior) plays a Duke-family
// level, the enemies must behave exactly like Duke's.  Approximating Duke's
// behavior in the host runtime cannot do that: Duke enemies are defined by
// Duke's CON scripts plus the hard-coded cases in actors.cpp.  So instead of
// reimplementing them, this module brings up the parts of Duke's game state
// the actor system needs and runs Duke's own actor code over the Duke sprites
// in the shared engine sprite array.
//
// Division of labor with the host runtime (see source/sw/game.cpp):
//
//   host                                   this module
//   ----                                   -----------
//   owns the player, weapons, HUD          owns Duke actors, their AI and
//   owns sectors/effectors                 their projectiles/effects
//   parks Duke sprites in a host statnum   restores Duke statnums/picnums
//     and display tiles between tics         for the duration of a Duke tic
//   mirrors its player into here           reports damage dealt to the player
//
// Duke's picnums and statnums are authoritative while Duke code runs, because
// all of its AI keys off them; the host swaps sprites back into its own
// display space after each tic.  The engine's sprite/sector arrays are shared
// by both games, which is what makes this possible at all.
//-------------------------------------------------------------------------

#include "duke3d.h"
#include "actors.h"
#include "player.h"

extern "C"
{
int NNB_DukeAI_CompileScripts(void);
int NNB_DukeAI_BeginLevel(int playerSkill);
int NNB_DukeAI_SpawnMapActor(int spriteNum);
void NNB_DukeAI_SetPlayer(int playerNum, int spriteNum, int32_t x, int32_t y, int32_t z, int32_t ang, int16_t sectnum);
void NNB_DukeAI_SetPlayerUseKey(int playerNum, int useHeld);
void NNB_DukeAI_SetPlayerFireKey(int playerNum, int fireHeld);
void NNB_DukeAI_SetPlayerHealth(int playerNum, int health);
void NNB_DukeAI_SetPlayerHoriz(int playerNum, int32_t q16horiz);
int NNB_DukeAI_SomethingOnPlayer(int playerNum);
void NNB_DukeAI_SetPlayerCount(int count);
int NNB_DukeAI_TakePlayerDamageFor(int playerNum);
void NNB_DukeAI_RunTic(void);
int NNB_DukeAI_IsEnemyTile(int tileNum);
int NNB_DukeAI_IsAdoptableTile(int tileNum);
int NNB_DukeAI_HasActorCode(int tileNum);
int NNB_DukeAI_MapSpriteSolidBits(int tileNum, int mapCstat, int mapHitag);
int NNB_DukeAI_MapSpriteSpawnLotag(int tileNum, int mapLotag);
int NNB_DukeAI_DrinkingSound(void);
int NNB_DukeAI_MonitorSound(void);
int NNB_DukeAI_WaterSound(void);
int NNB_DukeAI_UrinateSound(void);
int NNB_DukeAI_FlushSound(void);
int NNB_DukeAI_PissReliefSound(void);
void NNB_DukeAI_QueueMapObjectDamage(int spriteNum, int dukePicnum, int dukeStat, int hitKind, int damage,
                                    int impactAng, int ownerSprite);
int NNB_DukeAI_TakeEarthquake(void);
int NNB_DukeAI_TileIsTripmine(int tileNum);
int NNB_DukeAI_TileIsLaserLine(int tileNum);
int NNB_DukeAI_TileIsFireExt(int tileNum);
int NNB_DukeAI_MirrorTile(void);
int NNB_DukeAI_SpriteIsNoShade(int spriteNum);
void NNB_DukeAI_ActorState(int spriteNum, int *outStat, int *outAction, int *outMove, int *outCurFrame, int *outStayput);
void NNB_DukeAI_WatchSprite(int spriteNum);
void NNB_DukeAI_WatchedState(int *outStat, int *outXvel, int *outZvel, int *outCurFrame, int *outHitag);
void NNB_DukeAI_WatchedPos(int *outX, int *outY, int *outZ, int *outAng, int *outAction, int *outMove);
int NNB_DukeAI_WatchedFloorDist(void);
int NNB_DukeAI_WatchedPicnum(void);
char const *NNB_DukeAI_SoundFilename(int soundNum);
int NNB_DukeAI_HighestSoundIndex(void);
void NNB_DukeAI_SetSoundHook(int (*hook)(int soundNum, int spriteNum));   // sounds.cpp
void NNB_DukeAI_SetSoundCheckHook(int (*hook)(int soundNum, int spriteNum));   // sounds.cpp
void NNB_DukeAI_SetMapTriggerHook(void (*hook)(int hitag));               // actors.cpp
int NNB_DukeAI_SpriteIsAlive(int spriteNum);
int NNB_DukeAI_SpriteIsEnemy(int spriteNum);
int NNB_DukeAI_PlayerStatnum(void);
int NNB_DukeAI_PlayerTileNumber(void);
void NNB_DukeAI_BeginPlayerSprite(int spriteNum);
void NNB_DukeAI_ForgetPlayer(int playerNum);
int NNB_DukeAI_SpriteHealth(int spriteNum);
void NNB_DukeAI_DamageActor(int spriteNum, int damage, int hitKind, int impactAng, int ownerSprite);
void NNB_DukeAI_MoveActorsOnly(void);   // actors.cpp
}

// Weapon classes the host runtime can report; see NNB_DukeAI_DamageActor().
enum
{
    NNB_DUKEAI_HIT_BULLET,
    NNB_DUKEAI_HIT_MELEE,
    NNB_DUKEAI_HIT_EXPLOSION,
    NNB_DUKEAI_HIT_PROJECTILE,
    // A blast, as opposed to a rocket landing square on something.  Duke keeps
    // these apart and its own code depends on the difference: A_RadiusDamage()
    // leaves RADIUSEXPLOSION in htpicnum, and every dead body in GAME.CON comes
    // apart on `ifwasweapon RADIUSEXPLOSION` and on nothing else.
    NNB_DUKEAI_HIT_RADIUS,
};

// Duke's player health is mirrored, not owned, here: the host applies the
// damage Duke's actors deal to its own player.  The pool is re-armed every tic
// and has to fit sprite.extra, which is 16-bit; it only needs to be far above
// any single tic's damage so Duke's own death handling never runs.
static int32_t const kMirroredPlayerHealth = 30000;

// What was last written into each mirrored player's sprite, so the delta read
// back at the end of the tic is measured against the right baseline.
static int32_t g_dukeAIMirroredHealth[MAXPLAYERS];

static int32_t g_dukeAILevelReady;
static uint8_t g_dukeAIPlayerFresh[MAXPLAYERS];
static uint8_t g_dukeAIPendingDamage[MAXSPRITES];

int NNB_DukeAI_BeginLevel(int playerSkill)
{
    if (!NNB_DukeAI_CompileScripts())
        return 0;

    // Duke's spawn code gates enemies on skill (an enemy whose lotag exceeds
    // ud.player_skill is hidden), and refuses to spawn any of them when
    // monsters are off, so the host's skill has to be mirrored here.
    ud.player_skill = clamp(playerSkill, 0, 4);
    ud.m_player_skill = ud.player_skill;
    ud.multimode = 1;
    ud.coop = 0;

    // Duke's per-sprite actor records must not carry state over from whatever
    // the host runtime did with these sprite slots.
    Bmemset(actor, 0, sizeof(ActorData_t) * MAXSPRITES);

    for (int i = 0; i < MAXSPRITES; ++i)
        A_ResetVars(i);

    // Duke's own premap sets the per-player fields this bridge never runs, and
    // one of them decides whether a slimer may attach at all.  Zeroed statics
    // leave `somethingonplayer` at 0, and Duke only lets a slimer latch on when
    // it reads -1 -- so the leech simply never happened.  The reset is deferred
    // to NNB_DukeAI_SetPlayer(): g_player[].ps is not necessarily wired up yet.
    Bmemset(g_dukeAIPlayerFresh, 0, sizeof(g_dukeAIPlayerFresh));

    g_dukeAILevelReady = 1;
    return 1;
}

int NNB_DukeAI_IsEnemyTile(int tileNum)
{
    if ((unsigned)tileNum >= MAXTILES)
        return 0;

    return A_CheckEnemyTile(tileNum) ? 1 : 0;
}

// Map sprites the host should hand to Duke wholesale.  Enemies are the point of
// this module, and the tripbomb comes with them: Duke's own standable code is
// what lays out its laser line sprites and decides what crossing the beam does,
// so approximating it elsewhere is exactly what this bridge is trying to stop.
// True when Duke's compiled CON has an actor block for this tile, i.e. Duke
// itself would run per-tic code for such a sprite.  Not every one of those tiles
// is flagged as an enemy: E3L6's LIZMANSTAYPUT is a plain `actor` block that
// turns itself into a LIZMAN via `cactor` on its first tic, so an enemy-tile
// test alone leaves it behind on the host's approximation layer.
// The blocking bits Duke's own spawn leaves on a map sprite of this tile.
//
// The host keeps most Duke props on its own approximation layer instead of
// adopting them, so Duke's A_Spawn() never runs for them and the solidity it
// would have applied is lost.  The host used to guess from a short hand-written
// list, and everything missing from it was walk-through: E1L1's rooftop vent
// fan, its grates, every masked wall and every wall switch on the level.  This
// answers the same question from Duke's side, with Duke's own tile names and
// Duke's own generic rules, so it can be kept beside A_Spawn() as that changes.
//
// The per-tile cases are mechanically derived from the cstat assignments in
// A_Spawn(); tiles it makes merely hittable (QUEBALL/STRIPEBALL) are absent,
// and the cases A_Spawn() guards on game state are guarded here the same way.
int NNB_DukeAI_MapSpriteSolidBits(int tileNum, int mapCstat, int mapHitag)
{
    int bits = mapCstat & (CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN);

    if ((unsigned)tileNum >= MAXTILES)
        return bits;

    // A_Spawn()'s generic pass over aligned map sprites, which runs before the
    // per-tile switch and returns straight out of it.
    if ((mapCstat & CSTAT_SPRITE_ALIGNMENT) && tileNum != SPEAKER && tileNum != LETTER && tileNum != DUCK &&
        tileNum != TARGET && tileNum != TRIPBOMB && tileNum != VIEWSCREEN && tileNum != VIEWSCREEN2 &&
        !(tileNum >= CRACK1 && tileNum <= CRACK4))
    {
        if (A_CheckSwitchTileNum(tileNum) && (mapCstat & CSTAT_SPRITE_ALIGNMENT_WALL))
            return bits | CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN;

        // A tagged aligned sprite becomes a shootable faller.
        if (mapHitag)
            return bits | CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN;
    }

    switch (tileGetMapping(tileNum))
    {
    // A_Spawn() assigns these a bare cstat, wiping any blocking bit the map gave
    // them.
    case FEMMAG1__:
    case FEMMAG2__:
    case NATURALLIGHTNING__:
        return 0;

    // Not blocking, but hittable: A_Spawn() assigns a pool ball
    // `cstat = CSTAT_SPRITE_BLOCK_HITSCAN` outright.  Returning nothing at all
    // took that bit away too, so a pool ball could not be shot.
    case QUEBALL__:
    case STRIPEBALL__:
        return CSTAT_SPRITE_BLOCK_HITSCAN;

    // A_Spawn() wipes a camera's cstat down to its invisible bit, so whatever
    // the map said about it is gone.
    case CAMERA1__:
        return g_damageCameras ? (CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN) : 0;

    // A camera pole is not the same case: A_Spawn() only *clears* its invisible
    // bit, so the map's own blocking survives.  Grouping it with CAMERA1 made a
    // solid pole walk-through whenever cameras are not damageable.
    case CAMERAPOLE__:
        return bits | (g_damageCameras ? (CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN) : 0);

    // Blocking, but not to a bullet.  A_Spawn() assigns a masked wall
    // `cstat = <alignment bits> | CSTAT_SPRITE_BLOCK` and a crack
    // `cstat |= 1` (plus the wall-alignment bit when it needs one) -- neither
    // gets CSTAT_SPRITE_BLOCK_HITSCAN, which is why Duke lets you shoot through
    // a fence or a railing.  These return here rather than falling through to
    // the tail below, which would promote the blocking bit into a hitscan bit
    // and stop the shot.
    case MASKWALL1__:
    case MASKWALL2__:
    case MASKWALL3__:
    case MASKWALL4__:
    case MASKWALL5__:
    case MASKWALL6__:
    case MASKWALL7__:
    case MASKWALL8__:
    case MASKWALL9__:
    case MASKWALL10__:
    case MASKWALL11__:
    case MASKWALL12__:
    case MASKWALL13__:
    case MASKWALL14__:
    case MASKWALL15__:
    case CRACK1__:
    case CRACK2__:
    case CRACK3__:
    case CRACK4__:
        return bits | CSTAT_SPRITE_BLOCK;

    case PODFEM1__:
    case NAKED1__:
    case TOUGHGAL__:
    case BLOODYPOLE__:
    // A_Spawn() gives the whole FEM1..FEM10 family, and STATUE, the same
    // blocking pair as PODFEM1 and NAKED1 beside them; they were the only
    // members of that case missing here, so Duke's dancers and statues were
    // walk-through until something adopted them and Duke's own spawn ran.
    case FEM1__:
    case FEM2__:
    case FEM3__:
    case FEM4__:
    case FEM5__:
    case FEM6__:
    case FEM7__:
    case FEM8__:
    case FEM9__:
    case FEM10__:
    case STATUE__:
    case ANTENNA__:
    case BLIMP__:
    case BOTTLE1__:
    case BOTTLE10__:
    case BOTTLE11__:
    case BOTTLE12__:
    case BOTTLE13__:
    case BOTTLE14__:
    case BOTTLE15__:
    case BOTTLE16__:
    case BOTTLE17__:
    case BOTTLE18__:
    case BOTTLE19__:
    case BOTTLE2__:
    case BOTTLE3__:
    case BOTTLE4__:
    case BOTTLE5__:
    case BOTTLE6__:
    case BOTTLE7__:
    case BOTTLE8__:
    case BOUNCEMINE__:
    case BOX__:
    case CACTUS__:
    case CACTUSBROKE__:
    case CAMERALIGHT__:
    case CANWITHSOMETHING__:
    case CANWITHSOMETHING2__:
    case CANWITHSOMETHING3__:
    case CANWITHSOMETHING4__:
    case CHAIR1__:
    case CHAIR2__:
    case CHAIR3__:
    case CONE__:
    case CRANE__:
    case DOMELITE__:
    case DOORSHOCK__:
    case DUCK__:
    case DUKECAR__:
    case DUKELYINGDEAD__:
    case EGG__:
    case EXPLODINGBARREL__:
    case FANSPRITE__:
    case FETUS__:
    case FETUSBROKE__:
    case FIREBARREL__:
    case FIREEXT__:
    case FIREVASE__:
    case FUELPOD__:
    case GRATE1__:
    case HANGLIGHT__:
    case HEAVYHBOMB__:
    case HELECOPT__:
    case HORSEONSIDE__:
    case HYDRENT__:
    case INDY__:
    case IVUNIT__:
    case JURYGUY__:
    case LETTER__:
    case LUKE__:
    case MONK__:
    case MOVIECAMERA__:
    case NUKEBARREL__:
    case NUKEBARRELDENTED__:
    case NUKEBARRELLEAKED__:
    case OCEANSPRITE1__:
    case OCEANSPRITE2__:
    case OCEANSPRITE3__:
    case OCEANSPRITE5__:
    case OOZFILTER__:
    case PANNEL1__:
    case PANNEL2__:
    case PIPE1__:
    case PIPE2__:
    case PIPE3__:
    case PIPE4__:
    case PIPE5__:
    case PIPE6__:
    case POT1__:
    case POT2__:
    case POT3__:
    case RUBBERCAN__:
    case SATELITE__:
    case SCALE__:
    case SEENINE__:
    case SOLARPANNEL__:
    case SPACEMARINE__:
    case STALL__:
    case SUSHIPLATE1__:
    case SUSHIPLATE2__:
    case SUSHIPLATE3__:
    case SUSHIPLATE4__:
    case SUSHIPLATE5__:
    case TARGET__:
    case TIRE__:
    case TOILET__:
    case TREE1__:
    case TREE2__:
    case TRIPODCAMERA__:
    case VACUUM__:
    case VASE__:
    case WAITTOBESEATED__:
    case WATERFOUNTAIN__:
    case WOODENHORSE__:
        bits |= CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN;
        break;

    default:
        break;
    }

    // Solid implies hittable, which is what A_Spawn() does to the bits the *map*
    // supplied -- and it does it before the per-tile switch, so a tile whose own
    // case assigns blocking without hitscan keeps it that way.  Those cases
    // return above rather than reaching this.
    if (bits & CSTAT_SPRITE_BLOCK)
        bits |= CSTAT_SPRITE_BLOCK_HITSCAN;

    return bits;
}

// The other thing A_Spawn() gives a map sprite that the map itself does not:
// a lotag.  Duke's use key finds what is in front of the player with a
// lotag-only neartag() search, so a sprite A_Spawn() never tagged is invisible
// to it -- which is why a Duke water fountain could not be drunk from in the
// host: its lotag is assigned at spawn, and the bridge was carrying the map's
// untagged sprite straight through.
int NNB_DukeAI_MapSpriteSpawnLotag(int tileNum, int mapLotag)
{
    if ((unsigned)tileNum >= MAXTILES)
        return mapLotag;

    switch (tileGetMapping(tileNum))
    {
    case WATERFOUNTAIN__:
    case TOILET__:
    case STALL__:
    case VIEWSCREEN__:
    case VIEWSCREEN2__:
        return 1;

    case PLUG__:
        return 9999;

    default:
        return mapLotag;
    }
}

// CON reads the use key straight out of the player's input bits -- `ifhitspace`
// -- and several of Duke's props answer only through that: the water from a
// broken hydrant, a toilet or a smashed fountain heals a point at a time while
// the key is held, and the microphone and statues talk back.  The host owns
// input, so it has to hand the state over or none of them ever respond.
void NNB_DukeAI_SetPlayerUseKey(int playerNum, int useHeld)
{
    if (!g_dukeAILevelReady || (unsigned)playerNum >= MAXPLAYERS ||
        g_player[playerNum].inputBits == NULL)
        return;

    if (useHeld)
        g_player[playerNum].inputBits->bits |= BIT(SK_OPEN);
    else
        g_player[playerNum].inputBits->bits &= ~BIT(SK_OPEN);
}

// ...and the fire key, for the same reason.  A slimer riding the player's face
// sets its own cstat to 0 -- "Don't block anything if on player" -- so no shot
// can reach it and there is nothing to hit.  Duke kills it by reading SK_FIRE
// out of the player's input directly, which is why firing shakes one off in Duke
// and did nothing here.
void NNB_DukeAI_SetPlayerFireKey(int playerNum, int fireHeld)
{
    if (!g_dukeAILevelReady || (unsigned)playerNum >= MAXPLAYERS ||
        g_player[playerNum].inputBits == NULL)
        return;

    if (fireHeld)
        g_player[playerNum].inputBits->bits |= BIT(SK_FIRE);
    else
        g_player[playerNum].inputBits->bits &= ~BIT(SK_FIRE);
}

// Duke's own sound number for drinking, so the host does not hardcode one.
int NNB_DukeAI_DrinkingSound(void)
{
    return DUKE_DRINKING;
}

// ...and the one a security monitor makes when it picks up a camera.
int NNB_DukeAI_MonitorSound(void)
{
    return MONITOR_ACTIVE;
}

// The gurgle a broken hydrant, toilet or fountain runs with.  CON keeps it going
// with `soundonce`, so the host needs to know which sound that is to check it.
// WATER_GURGLE is one of the fixed definitions that is not exposed as a runtime
// symbol, so the id is used directly the way player.cpp does for the enemy
// pain/dying sounds; the value mirrors soundefs.h.
// The three sounds Duke's toilet uses: the relief on the way in, then the flush
// and the "much better" a second later.  Fixed definitions rather than runtime
// symbols, so the ids are used directly the way player.cpp does for the enemy
// pain/dying sounds; the values mirror soundefs.h.
int NNB_DukeAI_UrinateSound(void)
{
    enum { S_DUKE_URINATE = 28 };
    return S_DUKE_URINATE;
}

int NNB_DukeAI_FlushSound(void)
{
    enum { S_FLUSH_TOILET = 79 };
    return S_FLUSH_TOILET;
}

int NNB_DukeAI_PissReliefSound(void)
{
    enum { S_DUKE_PISSRELIEF = 218 };
    return S_DUKE_PISSRELIEF;
}

int NNB_DukeAI_WaterSound(void)
{
    enum { S_WATER_GURGLE = 220 };
    return S_WATER_GURGLE;
}

int NNB_DukeAI_HasActorCode(int tileNum)
{
    if ((unsigned)tileNum >= MAXTILES)
        return 0;

    return g_tile[tileNum].execPtr != NULL ? 1 : 0;
}

// Nonzero when Duke's own CON would draw this tile's actor at a frame other than
// the sprite's bare picnum -- the actor block names a first action with a
// nonzero start frame or a view type.  A sprite like that has to be adopted or
// it draws its raw map tile forever: the Caribbean add-on's `actor BEACHBATHER1`
// sits on FEM1 with `action BEACHBATHER 2338`, so Duke draws tile 3650 and the
// un-adopted sprite showed stock Duke's dancer instead.  Tiles whose actor draws
// in place (FIRE, CLOCK, the access cards) answer 0 and stay with the host.
extern "C" int NNB_DukeAI_ActorDrawsOffsetFrames(int tileNum)
{
    if ((unsigned)tileNum >= MAXTILES)
        return 0;

    auto const actorPtr = g_tile[tileNum].execPtr;

    if (actorPtr == NULL)
        return 0;

    int32_t const scrofs_action = (int32_t)actorPtr[1];

    if (scrofs_action <= 0 || (unsigned)scrofs_action + ACTION_PARAM_COUNT > (unsigned)g_scriptSize ||
        apScript[scrofs_action + ACTION_PARAM_COUNT] != CON_END)
        return 0;

    return (apScript[scrofs_action + ACTION_STARTFRAME] != 0 ||
            apScript[scrofs_action + ACTION_VIEWTYPE] != 0)
           ? 1 : 0;
}

int NNB_DukeAI_IsAdoptableTile(int tileNum)
{
    if ((unsigned)tileNum >= MAXTILES)
        return 0;

    if (A_CheckEnemyTile(tileNum))
        return 1;

    switch (tileGetMapping(tileNum))
    {
    case TRIPBOMB__:
        return 1;

    // E1L1 opens with Duke's ship coming down on the roof.  A_Spawn() gives a
    // DUKECAR its zvel, and G_MoveActors() flies it down, trails explosions off
    // it, and finally blows it up and shakes the level -- all of it Duke's own
    // code, none of which the bridge was running, so the ship simply hung in the
    // sky.  The earthquake it ends on already has a route out through
    // NNB_DukeAI_TakeEarthquake().
    case DUKECAR__:
    case HELECOPT__:
        return 1;

    // FIREEXT arms the host's charges and drives its effectors by hitag; it is
    // adoptable because the host installs NNB_DukeAI_SetMapTriggerHook() to
    // receive that tag.  Without the hook it would explode without triggering
    // anything, which is why it was previously left out.
    case FIREEXT__:
        return 1;

    // A cracked wall reaches Duke the same way, and for the same reason.  The
    // crack is a STAT_STANDABLE actor: Duke watches it for an explosive hit,
    // and answers by arming the charges that share its hitag, jumping to
    // DETONATE -- which hands that hitag to the host's hook, shakes the room,
    // blows the wall open and deletes the crack.  The bridge classified it as
    // nothing at all, so shooting it did nothing and the crack stayed drawn
    // across a wall that had been opened some other way.
    case CRACK1__:
    case CRACK2__:
    case CRACK3__:
    case CRACK4__:
        return 1;

    // Duke's reactor.  Its whole life is in G_MoveActors() -- it flashes, it
    // damages the player, and when it has taken enough it turns itself and its
    // sparks into the burnt frames and kills the sector's pivot effector -- and
    // that mover already runs under crossplay.  It has no CON actor block at
    // all, so nothing else here would have claimed it; left unclaimed it was
    // walk-through, because A_Spawn()'s `cstat |= BLOCK|BLOCK_HITSCAN` for it
    // never ran.
    case REACTOR__:
    case REACTOR2__:
        return 1;

    // The stay-put bosses.  Both are plain `actor` blocks in GAME.CON rather
    // than `useractor enemy`, so A_CheckEnemyTile() says no and the host's own
    // actor list does not name them either -- they were neither given Duke's AI
    // nor made solid.  BOSS1STAYPUT turns itself into BOSS1 on its first tic
    // through `cactor`, which is exactly the LIZMANSTAYPUT shape this list
    // already exists for.
    case BOSS1STAYPUT__:
    case BOSS4STAYPUT__:
        return 1;

    // A locator is an inert, invisible waypoint, but Duke's RECON navigates by
    // them: A_FindLocator() walks STAT_LOCATOR, and a RECON that cannot find the
    // next one kills itself on the spot.  That is why E1L2's patrol vehicle
    // vanished the moment it woke up.  The host reads locators by scanning every
    // sprite rather than by status list, so handing them to Duke costs it
    // nothing.
    case LOCATORS__:
        return 1;

    // Duke's own destructible props.  Each of these is self-contained in Duke --
    // it burns, breaks or explodes and damages what is nearby without reaching
    // into the map's sector effectors -- so Duke can own them outright and the
    // host stops approximating them.
    case EXPLODINGBARREL__:
    case FIREBARREL__:
    case NUKEBARREL__:
    case FIREVASE__:
    case BOUNCEMINE__:
    case CANWITHSOMETHING__:
    case CANWITHSOMETHING2__:
    case CANWITHSOMETHING3__:
    case CANWITHSOMETHING4__:
        return 1;

    // SEENINE/OOZFILTER charges are deliberately NOT adopted.  Detonating one
    // drives the SE_13 explosive sector that opens the wall, and those effectors
    // are run by the host bridge, not by Duke here -- adopting the charge would
    // make it explode without ever opening anything.  The host applies Duke's
    // own visibility rule to them instead.
    default:
        return 0;
    }
}

// Tile predicates the host uses to classify the Duke sprites it is holding.
// Outside a Duke tic those sprites carry the host's display tiles, so the host
// asks about the Duke tile it recorded rather than the sprite's current one.
int NNB_DukeAI_TileIsTripmine(int tileNum)
{
    return (unsigned)tileNum < MAXTILES && tileGetMapping(tileNum) == TRIPBOMB__;
}

// Duke's mirror marker tile.  Duke and the host both recognise a mirror the same
// way -- a wall whose overpicnum is the mirror tile with cstat bit 32 -- so the
// host only needs to know which tile number Duke means.  It is a dynamic name,
// so it has to be read from here rather than hardcoded.
int NNB_DukeAI_MirrorTile(void)
{
    return MIRROR;
}

// Duke lights most sprites from their sector and only uses the sprite's own
// shade for actors flagged NOSHADE.
// Duke's internal state for one actor, so a host can tell a stuck actor from one
// that is deliberately holding position.
void NNB_DukeAI_ActorState(int spriteNum, int *outStat, int *outAction, int *outMove, int *outCurFrame,
                          int *outStayput)
{
    if ((unsigned)spriteNum >= MAXSPRITES)
        return;

    if (outStat)     *outStat = sprite[spriteNum].statnum;
    if (outAction)   *outAction = AC_ACTION_ID(actor[spriteNum].t_data);
    if (outMove)     *outMove = AC_MOVE_ID(actor[spriteNum].t_data);
    if (outCurFrame) *outCurFrame = AC_CURFRAME(actor[spriteNum].t_data);
    if (outStayput)  *outStayput = actor[spriteNum].actorstayput;
}

int NNB_DukeAI_SpriteIsNoShade(int spriteNum)
{
    if ((unsigned)spriteNum >= MAXSPRITES)
        return 0;

    return A_CheckSpriteFlags(spriteNum, SFLAG_NOSHADE) ? 1 : 0;
}

int NNB_DukeAI_TileIsFireExt(int tileNum)
{
    return (unsigned)tileNum < MAXTILES && tileGetMapping(tileNum) == FIREEXT__;
}

int NNB_DukeAI_TileIsLaserLine(int tileNum)
{
    return (unsigned)tileNum < MAXTILES && tileGetMapping(tileNum) == LASERLINE__;
}

// Runs Duke's own map-sprite spawn for one sprite, which is what gives the
// actor its Duke statnum, Duke health (CON "strength"), clipdist, cstat and
// actor_t state.  The caller must have restored the sprite's Duke picnum.
int NNB_DukeAI_SpawnMapActor(int spriteNum)
{
    if (!g_dukeAILevelReady || (unsigned)spriteNum >= MAXSPRITES)
        return 0;

    if (sprite[spriteNum].statnum >= MAXSTATUS)
        return 0;

    A_ResetVars(spriteNum);
    A_Spawn(-1, spriteNum);

    return 1;
}

// Duke's actors pick targets from every connected player, so each of the host's
// players is mirrored into its own Duke slot.  Mirroring only the local player
// would also make the AI follow a different target on every client, which cannot
// survive a lockstep netgame.
void NNB_DukeAI_SetPlayerCount(int count)
{
    if (!g_dukeAILevelReady)
        return;

    count = clamp(count, 1, MAXPLAYERS);

    for (int i = 0; i < count; ++i)
    {
        G_MaybeAllocPlayer(i);
        g_player[i].connected = 1;
    }

    for (int i = count; i < MAXPLAYERS; ++i)
        g_player[i].connected = 0;

    ud.multimode = count;
}

// This player number stands for somebody else from now on, or for nobody.
void NNB_DukeAI_ForgetPlayer(int playerNum)
{
    if ((unsigned)playerNum < MAXPLAYERS)
        g_dukeAIPlayerFresh[playerNum] = 0;
}

void NNB_DukeAI_SetPlayer(int playerNum, int spriteNum, int32_t x, int32_t y, int32_t z, int32_t ang, int16_t sectnum)
{
    if (!g_dukeAILevelReady || (unsigned)spriteNum >= MAXSPRITES || (unsigned)playerNum >= MAXPLAYERS)
        return;

    DukePlayer_t *const pPlayer = g_player[playerNum].ps;
    if (pPlayer == NULL)
        return;

    if (!g_dukeAIPlayerFresh[playerNum])
    {
        g_dukeAIPlayerFresh[playerNum] = 1;
        pPlayer->somethingonplayer = -1;
        pPlayer->on_crane          = -1;   // same sentinel, same reason: 0 reads as "sprite 0 has me"
        pPlayer->q16horiz          = F16(100);
        pPlayer->pyoff             = 0;
    }

    pPlayer->opos = pPlayer->pos;
    pPlayer->pos = { x, y, z };

    // Duke's line-of-sight checks start from the player's sector, so it has to
    // be the sector the player is actually standing in.  The host's own sector
    // field is allowed to disagree with the player's position for a tic or two
    // while walking or falling, and feeding that through makes cansee() fail --
    // which reads as actors and tripbombs never noticing the player at all.
    int16_t validatedSect = sectnum;
    updatesector(x, y, &validatedSect);
    pPlayer->cursectnum = (validatedSect >= 0) ? validatedSect : sectnum;
    pPlayer->q16ang = fix16_from_int(ang & 2047);
    pPlayer->i = (int16_t)spriteNum;
    pPlayer->on_ground = 1;
    pPlayer->dead_flag = 0;
    pPlayer->jetpack_on = 0;
    pPlayer->holoduke_on = -1;
    pPlayer->newowner = -1;
    pPlayer->curr_weapon = PISTOL_WEAPON;

    // Duke keeps player health on the player's sprite.  The host owns the real
    // health, so a value is written here and whatever moved it is read back at
    // the end of the tic.  It used to be a flat 30000-point pool, which made
    // every health test in CON meaningless: `ifphealthl MAXPLAYERHEALTH` was
    // permanently false, so the props that only give you something when you are
    // hurt -- the water from a hydrant, a toilet, a fountain -- never fired.
    // The host's real health goes in instead; NNB_DukeAI_SetPlayerHealth()
    // overwrites this for players whose health the host has told us about.
    sprite[spriteNum].extra = kMirroredPlayerHealth;
    g_dukeAIMirroredHealth[playerNum] = kMirroredPlayerHealth;
}

// The host's real health for this player, so Duke's own health tests mean what
// they say.  Floored at 1: Duke treats a sprite at zero extra as a corpse, and a
// tic in which its actors outdamage the player's remaining health would
// otherwise have every actor react to a dead player before the host has even
// been told.
void NNB_DukeAI_SetPlayerHealth(int playerNum, int health)
{
    if (!g_dukeAILevelReady || (unsigned)playerNum >= MAXPLAYERS)
        return;

    DukePlayer_t *const pPlayer = g_player[playerNum].ps;
    if (pPlayer == NULL || (unsigned)pPlayer->i >= MAXSPRITES)
        return;

    int32_t const mirrored = health > 1 ? health : 1;

    sprite[pPlayer->i].extra = mirrored;
    g_dukeAIMirroredHealth[playerNum] = mirrored;
}

// The host's view pitch.  A slimer riding the player's face places itself from
// this every tic -- `s->z += (100 - horiz) << 4` -- so without it the thing sits
// at a fixed height and refuses to follow where the player is looking.
void NNB_DukeAI_SetPlayerHoriz(int playerNum, int32_t q16horiz)
{
    if (!g_dukeAILevelReady || (unsigned)playerNum >= MAXPLAYERS)
        return;

    DukePlayer_t *const pPlayer = g_player[playerNum].ps;
    if (pPlayer == NULL)
        return;

    pPlayer->q16horiz = q16horiz;
}

// Which sprite, if any, is currently latched onto this player's face.
int NNB_DukeAI_SomethingOnPlayer(int playerNum)
{
    if (!g_dukeAILevelReady || (unsigned)playerNum >= MAXPLAYERS)
        return -1;

    DukePlayer_t *const pPlayer = g_player[playerNum].ps;
    if (pPlayer == NULL)
        return -1;

    return pPlayer->somethingonplayer;
}

// Damage Duke's actors dealt to a mirrored player since the last call.
int NNB_DukeAI_TakePlayerDamageFor(int playerNum)
{
    if (!g_dukeAILevelReady || (unsigned)playerNum >= MAXPLAYERS)
        return 0;

    DukePlayer_t *const pPlayer = g_player[playerNum].ps;
    if (pPlayer == NULL || (unsigned)pPlayer->i >= MAXSPRITES)
        return 0;

    // Signed on purpose: Duke's CON moves this pool both ways.  `addphealth`
    // raises it -- drinking from a hydrant, a toilet or a fountain is nothing but
    // that -- and discarding anything below zero here threw every one of those
    // away, so the host's health never moved no matter what the player drank.
    int32_t const delta = g_dukeAIMirroredHealth[playerNum] - sprite[pPlayer->i].extra;
    sprite[pPlayer->i].extra = g_dukeAIMirroredHealth[playerNum];

    return delta;
}

// Duke decides what is an enemy from the actor's own SFLAG_BADGUY, which stays
// correct through every animation frame the actor cycles through.
int NNB_DukeAI_SpriteIsEnemy(int spriteNum)
{
    if ((unsigned)spriteNum >= MAXSPRITES || sprite[spriteNum].statnum >= MAXSTATUS)
        return 0;

    return A_CheckEnemySprite(&sprite[spriteNum]) ? 1 : 0;
}

// Duke's CON "definesound" table, exposed so the host can pair Duke's sounds
// with its own copies of the same files instead of carrying a hand-written
// table of sound numbers.
char const *NNB_DukeAI_SoundFilename(int soundNum)
{
    if (!g_dukeAILevelReady || (unsigned)soundNum > (unsigned)g_highestSoundIdx || g_sounds == NULL)
        return NULL;

    sound_t const *const pSound = g_sounds[soundNum];

    return (pSound != NULL && pSound->filename != NULL && pSound->filename[0] != '\0') ? pSound->filename : NULL;
}

int NNB_DukeAI_HighestSoundIndex(void)
{
    return g_dukeAILevelReady ? g_highestSoundIdx : 0;
}

int NNB_DukeAI_PlayerStatnum(void)
{
    return STAT_PLAYER;
}

int NNB_DukeAI_PlayerTileNumber(void)
{
    return APLAYER;
}

// Duke's actors only treat a sprite as the player if it looks like Duke's own
// player sprite: APLAYER, with yvel holding the player index and health in
// extra.  The host restores its own values after the tic.
void NNB_DukeAI_BeginPlayerSprite(int spriteNum)
{
    if (!g_dukeAILevelReady || (unsigned)spriteNum >= MAXSPRITES)
        return;

    sprite[spriteNum].picnum = APLAYER;
    sprite[spriteNum].yvel = 0;
    sprite[spriteNum].extra = kMirroredPlayerHealth;
}

int NNB_DukeAI_SpriteIsAlive(int spriteNum)
{
    if ((unsigned)spriteNum >= MAXSPRITES)
        return 0;

    return sprite[spriteNum].statnum < MAXSTATUS && sprite[spriteNum].extra > 0;
}

int NNB_DukeAI_SpriteHealth(int spriteNum)
{
    if ((unsigned)spriteNum >= MAXSPRITES)
        return 0;

    return sprite[spriteNum].extra;
}

// Damage dealt by the host's weapons.  Duke's own weapons hand an actor its
// damage through these actor_t fields and let the actor's CON "ifhitweapon"
// state react, which is where Duke's pain, knockback, gibbing and death
// behavior all come from; the host's weapons therefore do exactly the same.
void NNB_DukeAI_DamageActor(int spriteNum, int damage, int hitKind, int impactAng, int ownerSprite)
{
    if (!g_dukeAILevelReady || (unsigned)spriteNum >= MAXSPRITES || damage <= 0)
        return;

    if (sprite[spriteNum].statnum >= MAXSTATUS)
        return;

    // Duke actors react to *what* hit them, so map the host's weapon classes to
    // the Duke tiles its own weapons would have left in htpicnum.  The tile
    // names are dynamic, so this mapping belongs on this side of the bridge.
    int16_t weaponTile;
    switch (hitKind)
    {
    case NNB_DUKEAI_HIT_MELEE:      weaponTile = KNEE; break;
    case NNB_DUKEAI_HIT_EXPLOSION:  weaponTile = RPG; break;
    case NNB_DUKEAI_HIT_RADIUS:     weaponTile = RADIUSEXPLOSION; break;
    case NNB_DUKEAI_HIT_PROJECTILE: weaponTile = FIRELASER; break;
    default:                       weaponTile = SHOTSPARK1; break;
    }

    actor[spriteNum].htpicnum = weaponTile;
    actor[spriteNum].htextra += damage;
    actor[spriteNum].htang = (int16_t)(impactAng & 2047);
    actor[spriteNum].htowner = (int16_t)ownerSprite;

    g_dukeAIPendingDamage[spriteNum] = 1;
}

// Duke promotes a sleeping actor the instant it is hit.  The host's damage
// arrives while Duke's sprite lists are swapped out, so the promotion is done
// here, at the top of the tic, where changespritestat() is safe.
static void NNB_DukeAI_ApplyPendingDamage(void)
{
    for (int spriteNum = 0; spriteNum < MAXSPRITES; ++spriteNum)
    {
        if (!g_dukeAIPendingDamage[spriteNum])
            continue;

        g_dukeAIPendingDamage[spriteNum] = 0;

        if (sprite[spriteNum].statnum >= MAXSTATUS)
            continue;

        if (!A_CheckSpriteFlags(spriteNum, SFLAG_NODAMAGEPUSH) && sprite[spriteNum].extra > 0)
        {
            if ((sprite[spriteNum].cstat & CSTAT_SPRITE_ALIGNMENT) == CSTAT_SPRITE_ALIGNMENT_FACING)
                sprite[spriteNum].ang = (actor[spriteNum].htang + 1024) & 2047;

            sprite[spriteNum].xvel = (int16_t)-(actor[spriteNum].htextra << 2);

            int16_t sectNum = sprite[spriteNum].sectnum;
            if ((unsigned)sectNum < MAXSECTORS)
            {
                pushmove(&sprite[spriteNum].xyz, &sectNum, 128L, 4L << 8, 4L << 8, CLIPMASK0);
                if (sectNum != sprite[spriteNum].sectnum && (unsigned)sectNum < MAXSECTORS)
                    changespritesect(spriteNum, sectNum);
            }
        }

        if (sprite[spriteNum].statnum == STAT_ZOMBIEACTOR)
        {
            changespritestat(spriteNum, STAT_ACTOR);
            actor[spriteNum].timetosleep = SLEEPTIME;
        }
    }
}

// One actor can be watched from the host; its Duke-space state is captured at
// the end of the tic, while its statnum and picnum still mean Duke's things.
static int g_dukeAIWatchSprite = -1;
static int g_dukeAIWatchStat, g_dukeAIWatchXvel, g_dukeAIWatchZvel, g_dukeAIWatchCurFrame, g_dukeAIWatchHitag;

void NNB_DukeAI_WatchSprite(int spriteNum)
{
    g_dukeAIWatchSprite = spriteNum;
}

void NNB_DukeAI_WatchedPos(int *outX, int *outY, int *outZ, int *outAng, int *outAction, int *outMove)
{
    if ((unsigned)g_dukeAIWatchSprite >= MAXSPRITES)
        return;

    if (outX)      *outX = sprite[g_dukeAIWatchSprite].x;
    if (outY)      *outY = sprite[g_dukeAIWatchSprite].y;
    if (outZ)      *outZ = sprite[g_dukeAIWatchSprite].z;
    if (outAng)    *outAng = sprite[g_dukeAIWatchSprite].ang;
    if (outAction) *outAction = AC_ACTION_ID(actor[g_dukeAIWatchSprite].t_data);
    if (outMove)   *outMove = AC_MOVE_ID(actor[g_dukeAIWatchSprite].t_data);
}

// Distance from the watched actor to the floor Duke believes is under it.  This
// is what CON's iffloordistl tests, and it is how a jetpack trooper decides to
// stop flying and walk.
int NNB_DukeAI_WatchedFloorDist(void)
{
    if ((unsigned)g_dukeAIWatchSprite >= MAXSPRITES)
        return -1;

    return (actor[g_dukeAIWatchSprite].floorz - sprite[g_dukeAIWatchSprite].z) >> 8;
}

int NNB_DukeAI_WatchedPicnum(void)
{
    return (unsigned)g_dukeAIWatchSprite < MAXSPRITES ? sprite[g_dukeAIWatchSprite].picnum : -1;
}

void NNB_DukeAI_WatchedState(int *outStat, int *outXvel, int *outZvel, int *outCurFrame, int *outHitag)
{
    if (outStat)     *outStat = g_dukeAIWatchStat;
    if (outXvel)     *outXvel = g_dukeAIWatchXvel;
    if (outZvel)     *outZvel = g_dukeAIWatchZvel;
    if (outCurFrame) *outCurFrame = g_dukeAIWatchCurFrame;
    if (outHitag)    *outHitag = g_dukeAIWatchHitag;
}


// Damage the host asks Duke to deal to one of its own map props.
//
// The host keeps props (breakables, cracks, tape, hydrants) on its own layer so
// they keep animating, so they are not in Duke's status lists and Duke's damage
// code never sees them -- the host reimplemented that code instead, and the copy
// kept drifting: wrong break sounds, props that survived a blast, hydrants that
// sprayed no water, cracks left on a wall Duke had already blown open.  The prop
// is handed to Duke instead: the queue drains at the top of a Duke tic, where
// Duke's status lists are installed, and each hit spawns its prop through
// Duke's own A_Spawn() and fills in Duke's damage inbox.  From there Duke breaks
// it from inside its own actor tic, which is where a Duke prop breaks.
//
// Whatever Duke spawns in response (water, glass, scrap, explosions) lands in
// Duke's lists and the host adopts it when it takes the lists back, which is the
// same path an enemy's gibs already take.
struct NNB_DukeAIMapObjectHit
{
    int16_t spriteNum;
    int16_t dukePicnum;
    int16_t dukeStat;
    int16_t weaponTile;
    int16_t damage;
    int16_t impactAng;
    int16_t ownerSprite;
};

static NNB_DukeAIMapObjectHit g_dukeAIMapObjectHits[256];
static int32_t g_dukeAIMapObjectHitCount;

void NNB_DukeAI_QueueMapObjectDamage(int spriteNum, int dukePicnum, int dukeStat, int hitKind, int damage,
                                    int impactAng, int ownerSprite)
{
    if (!g_dukeAILevelReady || (unsigned)spriteNum >= MAXSPRITES || (unsigned)dukePicnum >= MAXTILES)
        return;

    if (g_dukeAIMapObjectHitCount >= (int32_t)ARRAY_SIZE(g_dukeAIMapObjectHits))
        return;

    // One entry per sprite per tic: draining the queue splices the sprite into a
    // Duke status list, and a second entry would splice it in twice and make the
    // list circular.  Further hits on the same prop in the same tic add their
    // damage to the entry already there, the way Duke's own damage inbox
    // accumulates within a tic.
    for (int32_t i = 0; i < g_dukeAIMapObjectHitCount; ++i)
    {
        if (g_dukeAIMapObjectHits[i].spriteNum != spriteNum)
            continue;

        g_dukeAIMapObjectHits[i].damage = (int16_t)min(32000, g_dukeAIMapObjectHits[i].damage + max(1, damage));
        return;
    }

    int16_t weaponTile;
    switch (hitKind)
    {
    case NNB_DUKEAI_HIT_MELEE:      weaponTile = KNEE; break;
    case NNB_DUKEAI_HIT_EXPLOSION:  weaponTile = RPG; break;
    case NNB_DUKEAI_HIT_RADIUS:     weaponTile = RADIUSEXPLOSION; break;
    case NNB_DUKEAI_HIT_PROJECTILE: weaponTile = FIRELASER; break;
    default:                       weaponTile = SHOTSPARK1; break;
    }

    g_dukeAIMapObjectHits[g_dukeAIMapObjectHitCount++] = { (int16_t)spriteNum,  (int16_t)dukePicnum,
                                                           (int16_t)dukeStat,   weaponTile,
                                                           (int16_t)max(1, damage), (int16_t)(impactAng & 2047),
                                                           (int16_t)ownerSprite };
}

static void NNB_DukeAI_ApplyMapObjectDamage(void)
{
    int32_t const count = g_dukeAIMapObjectHitCount;
    g_dukeAIMapObjectHitCount = 0;

    if (count <= 0)
        return;

    // Which slots the engine still counts as free.  A slot on that chain must
    // never be spliced into a status list: it would stay on the free chain as
    // well, welding the two together, and the engine would then hand the same
    // slot out again -- 16000 free slots collapsed to 175 that way, and the next
    // spawn failed with a world barely 300 sprites deep.
    static uint8_t onFreeList[MAXSPRITES];
    Bmemset(onFreeList, 0, sizeof(onFreeList));
    for (int32_t sn = headspritestat[MAXSTATUS], guard = 0; sn >= 0 && guard <= MAXSPRITES;
         sn = nextspritestat[sn], ++guard)
        onFreeList[sn] = 1;

    for (int32_t i = 0; i < count; ++i)
    {
        NNB_DukeAIMapObjectHit const &hit = g_dukeAIMapObjectHits[i];
        int const spriteNum = hit.spriteNum;

        if (sprite[spriteNum].statnum >= MAXSTATUS || onFreeList[spriteNum])
            continue;

        // Restore the sprite's Duke tile and hand it to Duke's own spawn, which
        // is what decides its Duke status list, its CON strength, its clipdist
        // and its actor_t state -- the same call the bridge makes when it adopts
        // an enemy.  Duke's props break from inside their own actor tic
        // (G_MoveStandables reads actor[].htextra through A_IncurDamage), so a
        // prop that is not spawned and listed as Duke's would never break no
        // matter what damage it was handed.
        //
        // A_Spawn() expects the sprite to be linked, and inside a Duke tic the
        // host's sprites are in no status list at all -- the swap cleared the
        // list heads and relinked only Duke's own, while sprite[].statnum still
        // reads the host's parking list.  Splicing it in by hand first is what
        // makes changespritestat() inside A_Spawn() valid; asking the engine to
        // move it from a list it is not in leaves that list circular and hangs
        // the next walk over it.
        sprite[spriteNum].picnum = hit.dukePicnum;
        {
            int16_t const statnum = (int16_t)((unsigned)hit.dukeStat < MAXSTATUS ? hit.dukeStat : 0);
            int16_t const head = headspritestat[statnum];

            sprite[spriteNum].statnum = statnum;
            nextspritestat[spriteNum] = head;
            prevspritestat[spriteNum] = -1;

            if (head >= 0)
                prevspritestat[head] = (int16_t)spriteNum;

            headspritestat[statnum] = (int16_t)spriteNum;
        }

        A_ResetVars(spriteNum);
        A_Spawn(-1, spriteNum);

        if (sprite[spriteNum].statnum >= MAXSTATUS)
            continue;

        // Duke's damage inbox, exactly as its own hitscan fills it in.  This is
        // what the props that break from inside their own actor tic read.
        actor[spriteNum].htpicnum = hit.weaponTile;
        actor[spriteNum].htextra += hit.damage;
        actor[spriteNum].htang = hit.impactAng;
        actor[spriteNum].htowner = (int16_t)((unsigned)hit.ownerSprite < MAXSPRITES ? hit.ownerSprite
                                                                                    : (int16_t)spriteNum);

        // ...and A_DamageObject(), which is where Duke breaks the rest of them:
        // its projectile code calls it on impact rather than leaving it to the
        // prop's own tic.  It reads the *source* sprite -- that tile is what
        // decides whether this counts as an explosion, which is the difference
        // between a tree that catches fire and one that shrugs the hit off --
        // so give it one and take it away again.
        int const sourceSprite = A_InsertSprite(sprite[spriteNum].sectnum, sprite[spriteNum].x, sprite[spriteNum].y,
                                                sprite[spriteNum].z, hit.weaponTile, -32, 0, 0,
                                                hit.impactAng, 0, 0, spriteNum, 5);

        if (sourceSprite < 0)
            continue;

        sprite[sourceSprite].extra = hit.damage;
        sprite[sourceSprite].owner = (int16_t)((unsigned)hit.ownerSprite < MAXSPRITES ? hit.ownerSprite : spriteNum);
        sprite[sourceSprite].cstat = CSTAT_SPRITE_INVISIBLE;

        A_DamageObject_Internal(spriteNum, sourceSprite);

        if (sprite[sourceSprite].statnum < MAXSTATUS)
            A_DeleteSprite(sourceSprite);
    }
}

// Duke shakes the view by setting a countdown; the host has its own quake, so
// it takes the value and drives its own.
int NNB_DukeAI_TakeEarthquake(void)
{
    int const tics = g_earthquakeTime;
    g_earthquakeTime = 0;
    return tics;
}

void NNB_DukeAI_RunTic(void)
{
    if (!g_dukeAILevelReady)
        return;

    NNB_DukeAI_ApplyPendingDamage();
    NNB_DukeAI_ApplyMapObjectDamage();
    NNB_DukeAI_MoveActorsOnly();

    // Duke's actors queue the damage they deal in the target's actor record;
    // it is Duke's player code that turns that into lost health.  The host owns
    // the player, so run just that step here and report the result.
    for (int i = 0; i < ud.multimode; ++i)
        if (g_player[i].ps != NULL && (unsigned)g_player[i].ps->i < MAXSPRITES)
            A_IncurDamage(g_player[i].ps->i);

    if ((unsigned)g_dukeAIWatchSprite < MAXSPRITES)
    {
        g_dukeAIWatchStat = sprite[g_dukeAIWatchSprite].statnum;
        g_dukeAIWatchXvel = sprite[g_dukeAIWatchSprite].xvel;
        g_dukeAIWatchZvel = sprite[g_dukeAIWatchSprite].zvel;
        g_dukeAIWatchCurFrame = AC_CURFRAME(actor[g_dukeAIWatchSprite].t_data);
        g_dukeAIWatchHitag = sprite[g_dukeAIWatchSprite].hitag;
    }
}

// ---------------------------------------------------------------------------
// Player skins, for a host running Duke's levels.
//
// Duke already carries the skin machinery -- it can draw its own player as any
// of the stock enemies, as Lo Wang, or as Shelly -- so a Shadow Warrior runtime
// asking to be drawn as one of Duke's skins needs the same lookup rather than a
// second copy of it.  The host works in its own animation states, so what crosses
// here is a state and a frame, not one of Duke's CON action numbers.
// ---------------------------------------------------------------------------
extern "C" int NNB_DukeAI_PlayerSkinCount(void) { return MAXPLAYERSKINS; }

extern "C" char const *NNB_DukeAI_PlayerSkinName(int skin)
{
    return (unsigned)skin < MAXPLAYERSKINS ? g_playerSkinNames[skin] : "";
}

extern "C" int NNB_DukeAI_PlayerSkinUsable(int skin)
{
    if ((unsigned)skin >= MAXPLAYERSKINS)
        return 0;

    // On a host that is not Duke, P_ValidateSkin()'s art check reads the host's
    // own tiles at Duke's tile numbers and answers about the wrong game; what
    // matters there is only whether Duke's data is on hand to bring across.
    if (artCrossplayRuntimeGame() != ART_CROSSPLAY_GAME_DUKE)
        return P_SkinIsCrossplayProfile(skin) ? P_ValidateSkin(skin) == skin
                                              : artCrossplayHasForeignGameData(ART_CROSSPLAY_GAME_DUKE);

    return P_ValidateSkin(skin) == skin;
}

// The host's states, in the order the bridge passes them.  Mapped onto the
// APLAYER action each one corresponds to, because that is what Duke's own skin
// lookup is written in terms of.
extern "C" int NNB_DukeAI_PlayerSkinTile(int skin, int state, int frame, int direction)
{
    static struct { int32_t start, frames; } const stateAction[] = {
        {  0, 1 },   // standing
        { 20, 4 },   // walking or running
        { 45, 4 },   // walking backwards
        { 40, 1 },   // attacking
        { 50, 1 },   // jumping or falling
        { 70, 1 },   // ducking
        {106, 1 },   // taking a hit
        {106, 5 },   // dying
        {126, 1 },   // dead
    };

    if ((unsigned)state >= ARRAY_SIZE(stateAction))
        return -1;

    int32_t const start = stateAction[state].start;
    int32_t const frames = stateAction[state].frames;
    int32_t tile;

    if (skin == 0)
    {
        // Duke himself, whose art P_SkinRenderTile() does not answer for because
        // Duke's own renderer draws APLAYER directly.  Same arithmetic, though:
        // APLAYER is directional, five views to a frame.
        tile = APLAYER + start + clamp(direction, 0, 4) + 5 * (klabs(frame) % max(frames, 1));
    }
    else
    {
        tile = P_SkinRenderTile(skin, start, frames, frame, direction);
    }

    if (tile < 0)
        return -1;

    // A host that is not Duke has none of Duke's art loaded, so the tile number
    // means nothing until it is brought across.  P_SkinRenderTile() already does
    // this for the Lo Wang skin, which is the same trick in the other direction.
    if (artCrossplayRuntimeGame() != ART_CROSSPLAY_GAME_DUKE && !P_SkinIsCrossplayProfile(skin))
        tile = artCrossplayLoadForeignGameTile(ART_CROSSPLAY_GAME_DUKE, (int16_t)tile);

    return tile;
}

//-------------------------------------------------------------------------
// The state of Duke's side of a level, for a player who joins a running
// match: the host's runtime (Shadow Warrior) writes it into its late-join
// snapshot and the joiner reads it back over the level it has just loaded, so
// Duke's actors go on exactly as they do on the other machines. Without it a
// joiner's Duke actors started from the level's beginning and the match went
// out of sync at once.
//
// What is written is what Duke's own actor code changes while a level runs
// (the engine's sprites and sectors travel in the host's snapshot): the actor
// records, sector animations, cyclers, animated walls, the deletion queue, the
// earthquake, Duke's player records (mirrors of the host's players), the CON
// variables and arrays, and this bridge's own tables. Everything else -- the
// compiled scripts, tile tables, sound names -- comes from the same game data
// on every machine and was set up by the level load.
//-------------------------------------------------------------------------

static uint32_t const kDukeAIStateMagic = 0x44414953;   // "SIAD"

// The state is the same for 32-bit and 64-bit programs, so either kind can
// join a match the other hosts: CON values (intptr_t, of the program's pointer
// size) travel as 64-bit numbers. The other records hold no field whose size
// depends on the kind of program.
static void DukeAI_PutValues(void (*write)(void const *, size_t, void *), void *ctx, intptr_t const *values, size_t count)
{
    int64_t buf[256];
    while (count > 0)
    {
        size_t const n = min<size_t>(count, ARRAY_SIZE(buf));
        for (size_t i = 0; i < n; i++)
            buf[i] = values[i];
        write(buf, n * sizeof(int64_t), ctx);
        values += n, count -= n;
    }
}

static bool DukeAI_GetValues(int (*read)(void *, size_t, void *), void *ctx, intptr_t *values, size_t count)
{
    int64_t buf[256];
    while (count > 0)
    {
        size_t const n = min<size_t>(count, ARRAY_SIZE(buf));
        if (read(buf, n * sizeof(int64_t), ctx) != 0)
            return false;
        for (size_t i = 0; i < n; i++)
            values[i] = (intptr_t)buf[i];
        values += n, count -= n;
    }
    return true;
}

// The CON variables whose values travel: not those that point at engine or
// game fields (covered where those fields are), nor the read-only ones, which
// mirror the engine (the renderer in use, for one) and can differ between
// two programs that play the same match -- rendmode points at the OpenGL
// renderer's setting in a program that has one and is a plain value in the
// web build.
static bool DukeAI_VarTravels(int i)
{
    return !(aGameVars[i].flags & (GAMEVAR_INT32PTR | GAMEVAR_INT16PTR | GAMEVAR_INT8PTR | GAMEVAR_Q16PTR |
                                   GAMEVAR_READONLY));
}

// Which variables travel, and as what: both sides must agree, or the values
// would be read into the wrong variables.
static uint32_t DukeAI_VarFingerprint(void)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < g_gameVarCount; i++)
    {
        unsigned const kind = !DukeAI_VarTravels(i) ? 0 : (aGameVars[i].flags & GAMEVAR_PERPLAYER) ? 1
                            : (aGameVars[i].flags & GAMEVAR_PERACTOR) ? 2 : 3;
        h = (h ^ kind) * 16777619u;
    }
    return h;
}

// An array's storage: elements of intptr_t, or bytes (8- and 16-bit arrays,
// bit maps), which are the same on every kind of program.
static bool DukeAI_ArrayOfValues(int i) { return !(aGameArrays[i].flags & GAMEARRAY_SIZE_MASK); }

extern "C" void NNB_DukeAI_WriteState(void (*write)(void const *, size_t, void *), void *ctx)
{
    auto put = [&](void const *p, size_t n) { write(p, n, ctx); };
    int32_t const header[5] = { (int32_t)kDukeAIStateMagic, MAXSPRITES, g_gameVarCount, g_gameArrayCount,
                                (int32_t)DukeAI_VarFingerprint() };
    put(header, sizeof(header));

    put(actor, sizeof(ActorData_t) * MAXSPRITES);
    put(&g_animateCount, sizeof(g_animateCount));
    put(sectorAnims, sizeof(sectorAnims));
    put(&g_numCyclers, sizeof(g_numCyclers));
    put(cyclers, sizeof(cyclers));
    put(&g_numAnimWalls, sizeof(g_numAnimWalls));
    put(animwall, sizeof(animwall));
    put(g_origins, sizeof(g_origins));
    put(&g_spriteDeleteQueuePos, sizeof(g_spriteDeleteQueuePos));
    put(&g_spriteDeleteQueueSize, sizeof(g_spriteDeleteQueueSize));
    put(SpriteDeletionQueue, sizeof(SpriteDeletionQueue));
    put(&g_earthquakeTime, sizeof(g_earthquakeTime));
    put(&g_globalRandom, sizeof(g_globalRandom));

    for (int i = 0; i < MAXPLAYERS; i++)
    {
        uint8_t const present = g_player[i].ps != NULL;
        put(&present, 1);
        if (present)
            put(g_player[i].ps, sizeof(DukePlayer_t));
    }

    // CON variables: the values, not the records (which hold this machine's
    // pointers); DukeAI_VarTravels says which.
    for (int i = 0; i < g_gameVarCount; i++)
    {
        unsigned const flags = aGameVars[i].flags;
        if (!DukeAI_VarTravels(i))
            continue;
        if (flags & GAMEVAR_PERPLAYER)
            DukeAI_PutValues(write, ctx, aGameVars[i].pValues, MAXPLAYERS);
        else if (flags & GAMEVAR_PERACTOR)
            DukeAI_PutValues(write, ctx, aGameVars[i].pValues, MAXSPRITES);
        else
            DukeAI_PutValues(write, ctx, &aGameVars[i].lValue, 1);
    }
    for (int i = 0; i < g_gameArrayCount; i++)
    {
        if (aGameArrays[i].flags & GAMEARRAY_SYSTEM)
            continue;   // the engine's own tables (tile sizes, what was drawn)
        int64_t const size = aGameArrays[i].size;
        put(&size, sizeof(size));
        size_t const bytes = Gv_GetArrayAllocSize(i);
        if (bytes > 0 && DukeAI_ArrayOfValues(i))
            DukeAI_PutValues(write, ctx, aGameArrays[i].pValues, bytes / sizeof(intptr_t));
        else if (bytes > 0)
            put(aGameArrays[i].pValues, bytes);
    }

    put(g_dukeAIMirroredHealth, sizeof(g_dukeAIMirroredHealth));
    put(&g_dukeAILevelReady, sizeof(g_dukeAILevelReady));
    put(g_dukeAIPlayerFresh, sizeof(g_dukeAIPlayerFresh));
    put(g_dukeAIPendingDamage, sizeof(g_dukeAIPendingDamage));
    put(g_dukeAIMapObjectHits, sizeof(g_dukeAIMapObjectHits));
    put(&g_dukeAIMapObjectHitCount, sizeof(g_dukeAIMapObjectHitCount));
}

// Returns 0 when it worked. <read> returns 0 when it read all it was asked for.
extern "C" int NNB_DukeAI_ReadState(int (*read)(void *, size_t, void *), void *ctx)
{
    auto get = [&](void *p, size_t n) { return read(p, n, ctx) == 0; };
    int32_t header[5];
    if (!get(header, sizeof(header)))
        return -1;
    if (header[0] != (int32_t)kDukeAIStateMagic || header[1] != MAXSPRITES || header[2] != g_gameVarCount ||
        header[3] != g_gameArrayCount || header[4] != (int32_t)DukeAI_VarFingerprint())
    {
        LOG_F(ERROR, "Crossplay: the host's Duke state does not fit this game (its scripts differ?)");
        return -1;
    }

    bool ok = get(actor, sizeof(ActorData_t) * MAXSPRITES) && get(&g_animateCount, sizeof(g_animateCount)) &&
              get(sectorAnims, sizeof(sectorAnims)) && get(&g_numCyclers, sizeof(g_numCyclers)) &&
              get(cyclers, sizeof(cyclers)) && get(&g_numAnimWalls, sizeof(g_numAnimWalls)) &&
              get(animwall, sizeof(animwall)) && get(g_origins, sizeof(g_origins)) &&
              get(&g_spriteDeleteQueuePos, sizeof(g_spriteDeleteQueuePos)) &&
              get(&g_spriteDeleteQueueSize, sizeof(g_spriteDeleteQueueSize)) &&
              get(SpriteDeletionQueue, sizeof(SpriteDeletionQueue)) && get(&g_earthquakeTime, sizeof(g_earthquakeTime)) &&
              get(&g_globalRandom, sizeof(g_globalRandom));
    if (!ok)
        return -1;

    for (int i = 0; i < MAXPLAYERS; i++)
    {
        uint8_t present = 0;
        if (!get(&present, 1))
            return -1;
        if (!present)
            continue;
        DukePlayer_t incoming;
        if (!get(&incoming, sizeof(incoming)))
            return -1;
        G_MaybeAllocPlayer(i);   // (a newcomer has not met the others yet)
        if (g_player[i].ps)
            *g_player[i].ps = incoming;
    }

    for (int i = 0; i < g_gameVarCount; i++)
    {
        unsigned const flags = aGameVars[i].flags;
        if (!DukeAI_VarTravels(i))
            continue;
        if (flags & GAMEVAR_PERPLAYER)
            ok = DukeAI_GetValues(read, ctx, aGameVars[i].pValues, MAXPLAYERS);
        else if (flags & GAMEVAR_PERACTOR)
            ok = DukeAI_GetValues(read, ctx, aGameVars[i].pValues, MAXSPRITES);
        else
            ok = DukeAI_GetValues(read, ctx, &aGameVars[i].lValue, 1);
        if (!ok)
            return -1;
    }
    for (int i = 0; i < g_gameArrayCount; i++)
    {
        if (aGameArrays[i].flags & GAMEARRAY_SYSTEM)
            continue;
        int64_t size = 0;
        if (!get(&size, sizeof(size)))
            return -1;
        if (size != aGameArrays[i].size)
        {
            // A script resized it (resizearray): take the host's size.
            size_t const bytes = Gv_GetArrayAllocSizeForCount(i, (size_t)size);
            aGameArrays[i].pValues = (intptr_t *)Xrealloc(aGameArrays[i].pValues, bytes);
            aGameArrays[i].size = (intptr_t)size;
        }
        size_t const bytes = Gv_GetArrayAllocSize(i);
        if (bytes > 0 && DukeAI_ArrayOfValues(i))
            ok = DukeAI_GetValues(read, ctx, aGameArrays[i].pValues, bytes / sizeof(intptr_t));
        else if (bytes > 0)
            ok = get(aGameArrays[i].pValues, bytes);
        if (!ok)
            return -1;
    }

    ok = get(g_dukeAIMirroredHealth, sizeof(g_dukeAIMirroredHealth)) &&
         get(&g_dukeAILevelReady, sizeof(g_dukeAILevelReady)) && get(g_dukeAIPlayerFresh, sizeof(g_dukeAIPlayerFresh)) &&
         get(g_dukeAIPendingDamage, sizeof(g_dukeAIPendingDamage)) &&
         get(g_dukeAIMapObjectHits, sizeof(g_dukeAIMapObjectHits)) &&
         get(&g_dukeAIMapObjectHitCount, sizeof(g_dukeAIMapObjectHitCount));
    return ok ? 0 : -1;
}
