// Recording a match and watching it again: one recorder, one player and one
// control panel for every game (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage, Exhumed / PowerSlave). The file is nnbdemofile.h.
//
// Why it does not lose sync: a demo is not inputs alone. Every few seconds it
// holds the whole state of the match, the one a player who joins it would be
// sent, and for every tick the check value of the world the tick started in.
// Watching runs the game's own logic on the recorded inputs, as a player of the
// match did; wherever the world is another one than the recorded (it was
// changed between two ticks: a newcomer, a loaded game, the host's word) the
// state is there and is taken. Any moment of it is reached by taking the state
// before it and running the few ticks since, with no sound: that is what
// dragging the slider does, forwards and backwards.
//
// Recording costs the match nothing it could notice: the inputs of a tick are a
// few bytes, and a state is the one the game writes ten times a second for the
// state stream anyway.
//
// The game passes itself as <Game>, once for recording:
//   const char *id()                     "duke", "sw", ... (the --game names)
//   void head(std::string &text)         more "name=value" lines for the HEAD
//   bool mayRerun()                      ticks may be run again (a player of a network match)
//   int32_t tick()                       the number of the tick about to be run
//   uint32_t check()                     the check value of the world now
//   void inputs(nnb_bytes &out)          the inputs the tick being run uses, of everybody
//   void roster(nnb_bytes &out)          who plays, and what the game's state does not hold
//   void level(std::string &file, std::string &title)
//   uint8_t *state(int32_t *size)        the whole state, not packed; free()d here
//   const char *gamegroup()              the group file the game was started with
//   bool anybody()                       somebody plays: a server nobody is on has nothing to record
//   void say(const char *text)           a line for the log
//
// and once for watching:
//   const char *begin(nnb_demoread_t &)  nothing of the game's is running any more. NULL, or why not
//   const char *load(const uint8_t *state, int32_t size, const char *newLevel)    the world is <state>'s; <newLevel>: the
//                                        map file of it if it is another level than the one the world is now (or bool)
//   bool roster(const uint8_t *data, int32_t size)   false if invalid
//   void run(const uint8_t *inputs, int32_t size)                          one tick
//   uint32_t check()
//   void quiet(bool on)                  no sound and no words while ticks are run
//   void hush()                          stop the sounds playing
//   void draw(int32_t smooth)            the world, <smooth> / 65536 of the way to the tick just run
//   int  players(nnb_demoplayer_t *out, int max)       who can be watched now
//   int  watched()   void watch(int id)
//   void end()                           back to nothing running
//   void say(const char *text)
//
// Header-only. The game includes build.h, baselayer.h and the keyboard first.
#pragma once
#ifndef nnbdemo_h_
#define nnbdemo_h_

#include "nnbdemofile.h"
#include "nnbdemofeed.h"
#include "nnbdemolive.h"
#include "nnbspectator.h"
#include "nnbwebjoin.h"
#include "nnbhttp.h"
#include "nnbstream.h"
#include "colmatch.h"
#include "keyboard.h"
#include "timer.h"

#include <deque>
#include <map>
#include <time.h>
#include <signal.h>
#if !defined _WIN32 && !defined __EMSCRIPTEN__
# include <unistd.h>
#endif

enum
{
    NNB_DEMOREC_STATE_SECONDS = 4,     // a state at least this often
    NNB_DEMOREC_HOLD = 45,             // ticks kept back in a network match, where they may be run again
    NNB_DEMOPLAY_BEHIND = 5,           // seconds a live match is watched behind its end
    NNB_DEMOPLAY_AHEAD = 15,           // and how many of a finished one are fetched ahead
    NNB_DEMOREC_WHOLE_EVERY = 40,      // a whole state after this many differences
    NNB_DEMOREC_FROM_WHOLE = 8,        // every how many of them one is from the whole state, not from the state before
    NNB_DEMOREC_BLOCK = 30,            // ticks in a chunk
    NNB_DEMO_TILE = MAXTILES - 30,     // the panel's picture, its ground and the pointer
};

extern char textfont[2048];

// ---------------------------------------------------------------------------
// The recorder.
// ---------------------------------------------------------------------------
struct nnb_demonote_t
{
    int32_t tick, gameTick;
    uint32_t check;
    uint8_t flags;
    bool hasInputs;
    nnb_bytes inputs;
    uint8_t *state;
    int32_t stateSize;
    bool hasRoster, hasLevel;
    nnb_bytes roster;
    std::string levelFile, levelTitle;
};

struct nnb_demorec_t
{
    nnb_demowriter_t w;
    std::string path, title;
    int rate;
    int32_t next;                      // the demo's number of the next tick
    int32_t gameTick;                  // the game's number of the last one
    bool going;                        // <gameTick> is one
    bool haveEnd;                      // <endCheck>: the world as the last tick left it
    uint32_t endCheck;
    bool cut;
    bool skipped;                      // this tick is not recorded
    int32_t commands;                  // of the console, so far
    int32_t lastState;                 // tick of the last state noted
    std::deque<nnb_demonote_t> notes;  // not written yet
    nnb_bytes roster;
    std::string levelFile, levelTitle;
    std::string fullIn;                // the level in which there was no more room on the disk: the next one is tried again
    std::string first, match;          // the file of the match's first part, and what its parts have in common
    int part;
    int32_t earlier;                   // ticks in the parts before
    nnb_bytes putRoster;               // the roster and the level as written
    std::string putLevel;
    int32_t wholeTick, lastTick;
    nnb_bytes whole, last;             // the last whole state written, and the last one that was not (empty: that one was)
    size_t wholePacked;                // and its size in the demo
    int sinceWhole;
    nnb_bytes block, lastInputs;
    int32_t blockTick;
    int blockTicks;
    std::vector<nnb_demoplace_t> places;       // where its states are
    std::vector<nnb_demospan_t> late;  // and the files that came behind the first one
    int wholePlace;                    // the number of the last whole state
    uint32_t wholeSize;                // the bytes from its INDX to its end
    uint32_t indexAt;                  // the last INDX
    std::string mapNow;                // the level's own map
    size_t filesSeen;                  // of the engine's list
    int fileOrder;
    uint64_t inside;                   // bytes of files in it
    std::vector<std::pair<std::string, std::string>> waiting;   // files not looked at yet: name, path
    std::vector<bool> waitingGroup;
    double ms;                         // spent recording
    int32_t states, cuts;
    bool exits;                        // the program is ending: the engine's files are closed
};

static inline bool NNB_DemoRecording(const nnb_demorec_t *r) { return r->w.f != nullptr; }

static inline void NNB_DemoPutBlock(nnb_demorec_t *r)
{
    if (!r->blockTicks)
        return;
    nnb_bytes const z = NNB_DemoLz(r->block.data(), r->block.size());
    uint8_t h[NNB_DEMOTICK_HEAD];
    NNB_StatePut16(h, (uint32_t)r->blockTicks);
    NNB_StatePut32(h + 2, (uint32_t)r->block.size());
    NNB_StatePut32(h + 6, (uint32_t)r->w.bytes - r->indexAt);
    NNB_StatePut32(h + 10, r->places.empty() ? 0 : (uint32_t)r->w.bytes - r->places[(size_t)r->wholePlace].at);
    NNB_StatePut32(h + 14, r->wholeSize);
    NNB_DemoPut(&r->w, "TICK", r->blockTick, h, sizeof(h), z.data(), z.size());
    r->block.clear();
    r->blockTicks = 0;
    r->lastInputs.clear();
}

static inline void NNB_DemoPutState(nnb_demorec_t *r, nnb_demonote_t const &n)
{
    bool diff = !n.hasLevel && !n.hasRoster && !r->whole.empty() && r->sinceWhole < NNB_DEMOREC_WHOLE_EVERY;
    // From the state before, which is the nearest; now and then from the whole
    // one, so that only a few are needed to get to any state.
    bool const nearest = !r->last.empty() && r->sinceWhole % NNB_DEMOREC_FROM_WHOLE;
    nnb_bytes const &base = nearest ? r->last : r->whole;
    int32_t const baseTick = nearest ? r->lastTick : r->wholeTick;
    int32_t const size = n.stateSize, baseSize = (int32_t)base.size();
    std::vector<uint8_t> z((size_t)NNB_StreamDiffBound(size > baseSize ? size : baseSize));
    int32_t zsize = diff ? NNB_StreamDiff(n.state, size, base.data(), baseSize, z.data()) : NNB_ResyncZeroPack(n.state, size, z.data());
    nnb_bytes packed = NNB_DemoLz(z.data(), (size_t)zsize);
    if (diff && packed.size() > r->wholePacked / 2)
    {
        // Little is left of that one (the level began again): a whole one.
        diff = false;
        z.resize((size_t)NNB_StreamDiffBound(size));
        zsize = NNB_ResyncZeroPack(n.state, size, z.data());
        packed = NNB_DemoLz(z.data(), (size_t)zsize);
    }
    // Where it is, for whoever does not read all of the demo.
    int const number = (int)r->places.size();
    bool const fromWhole = diff && !nearest && r->wholePlace != number - 1;
    r->places.push_back({ n.tick, (uint32_t)r->w.bytes, !diff ? number : fromWhole ? r->wholePlace : number - 1 });
    if (!diff || fromWhole)
    {
        r->indexAt = (uint32_t)r->w.bytes;
        nnb_bytes const index = NNB_DemoPutIndex(r->places, diff ? r->wholePlace : 0, r->late);
        NNB_DemoPut(&r->w, "INDX", n.tick, index.data(), index.size());
    }
    if (!diff)
    {
        r->wholePlace = number;
        r->wholePacked = packed.size();
        r->whole.assign(n.state, n.state + size);
        r->wholeTick = n.tick;
        r->last.clear();
        r->sinceWhole = 0;
        // All that is needed to watch from here on.
        NNB_DemoPut(&r->w, "MAPS", n.tick, (const uint8_t *)r->putLevel.data(), r->putLevel.size());
        NNB_DemoPut(&r->w, "PLAY", n.tick, r->putRoster.data(), r->putRoster.size());
    }
    else
    {
        r->last.assign(n.state, n.state + size);
        r->lastTick = n.tick;
        r->sinceWhole++;
    }
    uint8_t h[NNB_DEMOSTATE_HEAD];
    h[0] = (uint8_t)((diff ? 0 : NNB_DEMOSTATE_WHOLE) | n.flags);
    NNB_StatePut32(h + 1, (uint32_t)size);
    NNB_StatePut32(h + 5, (uint32_t)zsize);
    NNB_StatePut32(h + 9, (uint32_t)(diff ? baseTick : n.tick));
    NNB_DemoPut(&r->w, "STAT", n.tick, h, sizeof(h), packed.data(), packed.size());
    if (!diff)
        r->wholeSize = (uint32_t)r->w.bytes - r->indexAt;
    r->states++;
}

// Writes the oldest note.
static inline void NNB_DemoPutNote(nnb_demorec_t *r)
{
    nnb_demonote_t &n = r->notes.front();
    if (n.state || n.hasRoster || n.hasLevel || r->blockTicks >= NNB_DEMOREC_BLOCK)
        NNB_DemoPutBlock(r);
    if (n.hasLevel)
    {
        r->putLevel = n.levelFile;
        r->putLevel += '\0';
        r->putLevel += n.levelTitle;
        r->putLevel += '\0';
    }
    if (n.hasRoster)
        r->putRoster = n.roster;
    if (n.state)
    {
        NNB_DemoPutState(r, n);
        free(n.state);
        n.state = nullptr;
    }
    if (!r->blockTicks)
        r->blockTick = n.tick;
    uint8_t c[4];
    NNB_StatePut32(c, n.check);
    r->block.insert(r->block.end(), c, c + 4);
    NNB_DemoPutCount(r->block, (uint32_t)n.inputs.size());
    for (size_t i = 0; i < n.inputs.size(); i++)
        r->block.push_back((uint8_t)(n.inputs[i] ^ (i < r->lastInputs.size() ? r->lastInputs[i] : 0)));
    r->lastInputs.swap(n.inputs);
    r->blockTicks++;
    r->notes.pop_front();
}

// A file the game read: named in the demo, and put into it if it is a map or a
// mod.
static inline void NNB_DemoPutFile(nnb_demorec_t *r, const std::string &name, const std::string &path, bool group, const char *gamegroup)
{
    uint32_t size;
    uint8_t md5[16];
    // (Every map's demo names the same mods: each is read once.)
    struct known_t { uint32_t size; uint8_t md5[16]; };
    static std::map<std::string, known_t> known;
    auto const before = known.find(path);
    if (group && before != known.end())
    {
        size = before->second.size;
        memcpy(md5, before->second.md5, 16);
    }
    else
    {
        if (!NNB_DemoIdentify(path.c_str(), &size, md5) || !size)
            return;
        known_t k;
        k.size = size;
        memcpy(k.md5, md5, 16);
        known[path] = k;
    }
    uint32_t const at = (uint32_t)r->w.bytes;
    uint8_t flags = group ? NNB_DEMOFILE_GROUP : 0;
    if (NNB_DemoIsGameData(name.c_str(), path.c_str()) || (gamegroup && NNB_DemoSameText(NNB_DemoBaseName(name.c_str()), NNB_DemoBaseName(gamegroup))))
        flags |= NNB_DEMOFILE_GAME;
    else if (size <= NNB_DEMOFILE_MOST && r->inside + size <= NNB_DEMOFILE_MOST_ALL)
        flags |= NNB_DEMOFILE_INSIDE;
    if (!(flags & (NNB_DEMOFILE_INSIDE | NNB_DEMOFILE_GAME)))
        NNB_DemoNoteFile(path, size, md5);
    if (flags & NNB_DEMOFILE_INSIDE)
    {
        FILE *const f = fopen(path.c_str(), "rb");
        std::vector<uint8_t> piece(NNB_DEMOFILE_PIECE);
        uint32_t done = 0;
        for (size_t n; f && (n = fread(piece.data(), 1, piece.size(), f)) > 0; done += (uint32_t)n)
        {
            uint8_t h[24];
            memcpy(h, md5, 16);
            NNB_StatePut32(h + 16, done);
            NNB_StatePut32(h + 20, (uint32_t)n);
            nnb_bytes const z = NNB_DemoLz(piece.data(), n);
            NNB_DemoPut(&r->w, "FDAT", r->next, h, sizeof(h), z.data(), z.size());
        }
        if (f)
            fclose(f);
        r->inside += size;
    }
    uint8_t h[23];
    h[0] = flags;
    NNB_StatePut32(h + 1, size);
    memcpy(h + 5, md5, 16);
    NNB_StatePut16(h + 21, (uint32_t)r->fileOrder++);
    std::string const safe = NNB_DemoSafeName(name.c_str());
    NNB_DemoPut(&r->w, "FILE", r->next, h, sizeof(h), (const uint8_t *)safe.data(), safe.size());
    if (!r->places.empty())
        r->late.push_back({ at, (uint32_t)r->w.bytes - at });
}

// The files read since the last look. <now>: all of them, else one a tick.
static inline void NNB_DemoLookAtFiles(nnb_demorec_t *r, const char *gamegroup, bool now)
{
    vfsusedfile_t const *used;
    size_t const n = (size_t)vfsUsedFiles(&used);
    for (; r->filesSeen < n; r->filesSeen++)
    {
        auto const &u = used[r->filesSeen];
        if (NNB_DemoIsOwnFile(u.name) || (!u.group && NNB_DemoIsDecor(u.name)))
            continue;
        // (A mod that was only looked at - to be checked, or sent to a player - is
        // not one that is played.)
        bool archive = false;
        for (const char *const end : { ".grp", ".zip", ".pk3", ".pk4", ".ssi" })
            archive |= NNB_DemoEndsWith(u.name, end);
        if (archive && !u.group && !NNB_DemoIsGameData(u.name, u.path))
            continue;
        // (The maps played before are in their own demos.)
        if (!u.group && NNB_DemoEndsWith(u.name, ".map") && !NNB_DemoSameText(NNB_DemoBaseName(u.name), r->mapNow.c_str()))
            continue;
        // A file that came out of the game's own data and is the same there is
        // part of the game, not of a mod.
        bool known = false;
        for (size_t i = 0; i < r->filesSeen && !known; i++)
            known = used[i].group == u.group && !strcmp(NNB_DemoSafeName(used[i].name).c_str(), NNB_DemoSafeName(u.name).c_str());
        if (known)
            continue;
        if (!u.group && !NNB_DemoIsGameData(u.name, u.path))
        {
            int const inside = kopen4load(NNB_DemoBaseName(u.name), 2);
            bool same = false;
            if (inside >= 0)
            {
                if (FILE *const f = fopen(u.path, "rb"))
                {
                    std::vector<uint8_t> a(1 << 16), b(1 << 16);
                    size_t k;
                    same = true;
                    while (same && (k = fread(a.data(), 1, a.size(), f)) > 0)
                        same = kread(inside, b.data(), (int32_t)k) == (int32_t)k && !memcmp(a.data(), b.data(), k);
                    same = same && kread(inside, b.data(), 1) <= 0;
                    fclose(f);
                }
                kclose(inside);
            }
            if (same)
                continue;
        }
        r->waiting.push_back({ u.name, u.path });
        r->waitingGroup.push_back(u.group);
    }
    size_t const many = now ? r->waiting.size() : r->waiting.empty() ? 0 : 1;
    for (size_t i = 0; i < many; i++)
        NNB_DemoPutFile(r, r->waiting[i].first, r->waiting[i].second, r->waitingGroup[i], gamegroup);
    r->waiting.erase(r->waiting.begin(), r->waiting.begin() + (ptrdiff_t)many);
    r->waitingGroup.erase(r->waitingGroup.begin(), r->waitingGroup.begin() + (ptrdiff_t)many);
}

// A name for the next demo: demo0001.dmo and on, in the folder the game writes
// in; or the name that was asked for, which becomes x_2.dmo, x_3.dmo and on
// while there are such files: no demo takes the place of an older one.
static inline std::string NNB_DemoNewName(const char *wanted)
{
    auto const taken = [](const std::string &name) {
        FILE *const f = fopen(name.c_str(), "rb");
        if (f)
            fclose(f);
        return f != nullptr;
    };
    std::string const asked = wanted && *wanted ? wanted : "", base = asked.substr(0, asked.rfind('.'));
    std::string name = asked;
    for (int i = 1; i < 100000; i++)
    {
        char n[32];
        snprintf(n, sizeof(n), asked.empty() ? "demo%04d.dmo" : "_%d.dmo", i);
        if (asked.empty())
            name = n;
        else if (i > 1)
            name = base + n;
        if (!taken(name) && !taken(NNB_DemoPartName(name, 2)))
            break;
    }
    return name;
}

static inline void NNB_DemoLookAtFiles(nnb_demorec_t *r, const char *gamegroup, bool now);

// <before>: the recording goes on in another file, the next part of the match.
// The check value of a tick's start: the game's own, which looks at what a game
// of this family parts in, and every sprite, wall and sector's place whole (the
// game's looks at the low byte of many of them).
template <typename Game>
static inline uint32_t NNB_DemoCheck(Game &g)
{
    uint32_t h = g.check() ^ 2166136261u;
    auto const add = [&h](uint32_t v) { h = (h ^ v) * 16777619u; h ^= h >> 15; };
    // (By the engine's lists: their order is the order things happen in. What is
    // in none of them is no sprite, whatever its place in memory says.)
    for (int stat = 0, left = MAXSPRITES; stat < MAXSTATUS; stat++)
      for (int i = headspritestat[stat]; i >= 0 && left > 0; i = nextspritestat[i], left--)
      {
        auto const &s = sprite[i];
        add((uint32_t)i);
        add((uint32_t)s.x);
        add((uint32_t)s.y);
        add((uint32_t)s.z);
        add((uint16_t)s.cstat | (uint32_t)(uint16_t)s.picnum << 16);
        add((uint16_t)s.ang | (uint32_t)(uint16_t)s.statnum << 16);
        add((uint16_t)s.sectnum | (uint32_t)(uint16_t)s.owner << 16);
        add((uint16_t)s.lotag | (uint32_t)(uint16_t)s.hitag << 16);
        add((uint16_t)s.extra | (uint32_t)(uint8_t)s.xrepeat << 16 | (uint32_t)(uint8_t)s.yrepeat << 24);
        add((uint16_t)s.xvel | (uint32_t)(uint16_t)s.yvel << 16);
        add((uint16_t)s.zvel);
      }
    for (int i = 0; i < numwalls; i++)
    {
        add((uint32_t)wall[i].x);
        add((uint32_t)wall[i].y);
    }
    for (int i = 0; i < numsectors; i++)
    {
        add((uint32_t)sector[i].floorz);
        add((uint32_t)sector[i].ceilingz);
    }
    return h;
}

template <typename Game> static inline void NNB_DemoRecStop(nnb_demorec_t *r, Game &g, bool goesOn = false);

// A program that is told to stop while it records (Ctrl+C, SIGTERM from a
// service manager such as PM2 or systemd) closes the demo as at any other end:
// the signal only asks for it, the next tick ends the program
// (NNB_DemoRecTick), and the demo is closed at exit. Were it cut off, the file
// would have no end, and a player would wait at it for more, as at a live
// match. If no tick comes, an alarm ends the program 10 s later anyway (on
// Windows, another Ctrl+C). Without a recording, and at another signal more
// than 2 s after the first, the signal does what it did before. (One stop can
// come as two signals: to the program and to its process group, as from
// timeout(1), or SIGINT and then SIGTERM.)
static void (*g_nnbDemoSignalBefore[2])(int) = { SIG_DFL, SIG_DFL };
static volatile time_t g_nnbDemoSignalAt;

static inline void NNB_DemoOnSignal(int sig)
{
    int const k = sig == SIGTERM ? 1 : 0;
    if (g_nnbDemoMode == NNB_DEMOMODE_RECORD && g_nnbDemoStopSignal && time(nullptr) - g_nnbDemoSignalAt < 2)
    {
        signal(sig, NNB_DemoOnSignal);   // (the same stop)
        return;
    }
    if (g_nnbDemoMode == NNB_DEMOMODE_RECORD && !g_nnbDemoStopSignal)
    {
        g_nnbDemoStopSignal = sig;
        g_nnbDemoSignalAt = time(nullptr);
#if !defined _WIN32 && !defined __EMSCRIPTEN__
        static char const text[] = "\nStopping: the demo being recorded is closed first.\n";
        ssize_t const wrote = write(2, text, sizeof(text) - 1);
        (void)wrote;
        alarm(10);
#endif
        signal(sig, NNB_DemoOnSignal);   // (Windows puts back the default before it calls)
        return;
    }
    signal(sig, g_nnbDemoSignalBefore[k]);
    raise(sig);
}

static inline void NNB_DemoCatchSignals(void)
{
    static bool done;
    if (done)
        return;
    done = true;
    int const sigs[2] = { SIGINT, SIGTERM };
    for (int k = 0; k < 2; k++)
    {
        auto const before = signal(sigs[k], NNB_DemoOnSignal);
        g_nnbDemoSignalBefore[k] = before == SIG_ERR ? SIG_DFL : before;
    }
}

template <typename Game>
static inline bool NNB_DemoRecStart(nnb_demorec_t *r, Game &g, const char *path, int rate, const nnb_demorec_t *before = nullptr)
{
    nnb_democarry_t last;              // the demo before this one, of the same match
    if (before)
    {
        last.part = before->part;
        last.earlier = before->earlier + before->next;
        last.match = before->match;
        last.first = before->first;
    }
    else
        std::swap(last, g_nnbDemoCarry);
    std::string const first = last.part ? last.first : NNB_DemoNewName(path);
    std::string match = last.match;
    int const part = last.part + 1, earlier = last.earlier;
    if (match.empty())
    {
        // Something no other match has.
        uint8_t md5[16];
        double const now = timerGetFractionalTicks();
        time_t const day = time(nullptr);
        uint32_t const world = NNB_DemoCheck(g);
        nnb_md5_t m;
        NNB_Md5Begin(&m);
        NNB_Md5Add(&m, &now, sizeof(now));
        NNB_Md5Add(&m, &day, sizeof(day));
        NNB_Md5Add(&m, &world, sizeof(world));
        NNB_Md5Add(&m, &r, sizeof(r));
        NNB_Md5End(&m, md5);
        match = NNB_Md5Text(md5).substr(0, 16);
    }
    *r = nnb_demorec_t();
    r->first = first;
    r->match = match;
    r->part = part;
    r->earlier = earlier;
    r->path = NNB_DemoPartName(first, part);
    r->w.f = fopen(r->path.c_str(), "wb");
    if (!r->w.f)
    {
        g.say(("The demo " + r->path + " could not be made.").c_str());
        return false;
    }
    r->rate = rate;
    r->cut = true;
    g_nnbDemoMode = NNB_DEMOMODE_RECORD;
    // (However the program ends, short of a crash.)
    static nnb_demorec_t *open;
    open = r;
    static bool const atEnd = !atexit([] {
        Game game;
        open->exits = true;
        NNB_DemoRecStop(open, game);
    });
    (void)atEnd;
    NNB_DemoCatchSignals();
    uint8_t h[NNB_DEMO_HEAD];
    memcpy(h, NNB_DEMO_MAGIC, 8);
    NNB_StatePut32(h + 8, NNB_DEMO_VERSION);
    r->w.failed = fwrite(h, 1, sizeof(h), r->w.f) != sizeof(h);
    r->w.bytes = sizeof(h);

    char text[64];
    time_t const now = time(nullptr);
    strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", gmtime(&now));
    std::string mapName, mapTitle;
    g.level(mapName, mapTitle);
    r->mapNow = NNB_DemoBaseName(mapName.c_str());
    r->w.live = g_nnbDemoStream[0] != 0;
    if (r->w.live)
    {
        NNB_DemoLiveBegin(part);
        r->w.copy.assign(h, h + sizeof(h));
    }
    std::string head = std::string("game=") + g.id() + "\nrate=" + std::to_string(rate) + "\nrecorded=" + text + "\nmatch=" + match
                       + "\npart=" + std::to_string(part) + (r->w.live ? "\nlive=1\n" : "\n");
    g.head(head);
    NNB_DemoPut(&r->w, "HEAD", 0, (const uint8_t *)head.data(), head.size());
    NNB_DemoLookAtFiles(r, g.gamegroup(), true);
    g.say(("Recording the demo " + r->path + ".").c_str());
    return true;
}

// The world was changed by something other than the players' inputs.
static inline void NNB_DemoRecCut(nnb_demorec_t *r) { r->cut = true; NNB_SpectatorCut(); }

// The game's count of ticks starts again: the ticks so far are final.
static inline void NNB_DemoRecNewCount(nnb_demorec_t *r)
{
    while (r->w.f && !r->notes.empty())
        NNB_DemoPutNote(r);
    r->going = r->haveEnd = false;
    NNB_DemoRecCut(r);
}

// Right before a tick is run. Starts and ends the recording too, as
// g_nnbDemoRecord says.
template <typename Game>
static inline void NNB_DemoRecTick(nnb_demorec_t *r, Game &g, int rate)
{
    if (g_nnbDemoStopSignal && g_nnbDemoMode == NNB_DEMOMODE_RECORD)
    {
        g.say(g_nnbDemoStopSignal == SIGINT ? "Stopped (SIGINT): the demo is closed." : "Stopped (SIGTERM): the demo is closed.");
        exit(EXIT_SUCCESS);            // (the demo is closed at exit: NNB_DemoRecStart)
    }
    if (g_nnbDemoMode == NNB_DEMOMODE_PLAY)
        return;
    if (NNB_SpectatorHosting())
    {
        if (!g.anybody())
            NNB_SpectatorIdle();
        else
        {
            nnb_bytes roster;
            std::string file, title;
            g.roster(roster);
            g.level(file, title);
            if (NNB_SpectatorBegin(g.tick(), rate, roster, NNB_DemoBaseName(file.c_str())))
            {
                int32_t size = 0;
                uint8_t *state = g.state(&size);
                NNB_SpectatorState(g.id(), state, size);
                free(state);
            }
        }
        if (!r->w.f && !g_nnbDemoRecord[0])
            return;
    }
    NNB_DemoLivePoll();
    r->skipped = !g.anybody();
    if (r->skipped && g_nnbDemoRecord[0])
    {
        r->cut = true;                 // (what is missing between two ticks)
        return;
    }
    if (!r->w.f && !r->fullIn.empty())
    {
        // (No room on the disk: not another file every tick.)
        std::string file, title;
        g.level(file, title);
        if (g_nnbDemoRecord[0] && file == r->fullIn)
            return;
        r->fullIn.clear();
    }
    if (!r->w.f && g_nnbDemoRecord[0] && !NNB_DemoRecStart(r, g, strcmp(g_nnbDemoRecord, "auto") ? g_nnbDemoRecord : "", rate))
        g_nnbDemoRecord[0] = 0;
    // (A test ends the recording by itself: NNB_DEMORECSECS.)
    static int const testSecs = getenv("NNB_DEMORECSECS") ? atoi(getenv("NNB_DEMORECSECS")) : 0;
    if (testSecs && r->w.f && r->earlier + r->next >= testSecs * rate)
        g_nnbDemoRecord[0] = 0;
    // (And it gives commands to the console, as if typed, so many seconds after
    // the first tick recorded: NNB_DEMORECCMD="<seconds>:<command>;...")
    static bool const testCommands = getenv("NNB_DEMORECCMD") ? (NNB_DemoTestCommands(), true) : false;
    (void)testCommands;
    if (r->w.f && !g_nnbDemoRecord[0])
        NNB_DemoRecStop(r, g);
    if (!r->w.f)
        return;
    double const t0 = timerGetFractionalTicks();
    int32_t const tick = g.tick();
    uint32_t const check = NNB_DemoCheck(g);
    if (r->commands != g_osdDispatched)
    {
        // (A cheat, an item given: not all of it is in the check value.)
        r->commands = g_osdDispatched;
        r->cut = true;
    }
    if (r->going && tick != r->gameTick + 1)
    {
        // Ticks run again (the host's state was taken a little late): what was
        // noted of them is not what happened. Or another count of ticks.
        if (tick <= r->gameTick && !r->notes.empty() && tick >= r->notes.front().gameTick)
        {
            bool same = false;
            while (!r->notes.empty() && r->notes.back().gameTick >= tick)
            {
                nnb_demonote_t &n = r->notes.back();
                r->next = n.tick;
                same = n.check == check;
                if (n.state)
                {
                    free(n.state);
                    r->cut |= (n.flags & NNB_DEMOSTATE_CUT) != 0;
                    r->lastState = n.tick - NNB_DEMOREC_STATE_SECONDS * r->rate;   // (due again)
                }
                if (n.hasRoster)
                    r->roster.clear();
                if (n.hasLevel)
                    r->levelFile.clear();
                r->notes.pop_back();
            }
            // Back in the world the tick started in the first time: the ticks
            // before lead here. Another one: the host's, which is the truth.
            r->haveEnd = false;
            r->cut |= !same;
        }
        else
            r->cut = true;
    }
    if (r->haveEnd && check != r->endCheck)
        r->cut = true;

    std::string file, title;
    g.level(file, title);
    if (r->next && !r->levelFile.empty() && (file != r->levelFile || title != r->levelTitle || r->w.bytes > NNB_DEMO_MOST))
    {
        // Another level: another demo.
        std::string const go = g_nnbDemoRecord;
        nnb_demorec_t const before = *r;
        NNB_DemoRecStop(r, g, true);
        if (!NNB_DemoRecStart(r, g, "", rate, &before))
        {
            g_nnbDemoRecord[0] = 0;
            return;
        }
        Bstrncpyz(g_nnbDemoRecord, go.c_str(), sizeof(g_nnbDemoRecord));
    }
    nnb_demonote_t n = {};
    n.tick = r->next;
    n.gameTick = tick;
    n.check = check;
    if (file != r->levelFile || title != r->levelTitle)
    {
        n.hasLevel = r->cut = true;
        n.levelFile = r->levelFile = file;
        n.levelTitle = r->levelTitle = title;
    }
    nnb_bytes roster;
    g.roster(roster);
    if (roster != r->roster || n.hasLevel)
    {
        n.hasRoster = r->cut = true;
        r->roster = n.roster = roster;
    }
    if (r->cut || r->next - r->lastState >= NNB_DEMOREC_STATE_SECONDS * r->rate)
    {
        n.state = g.state(&n.stateSize);
        if (n.state)
        {
            n.flags = r->cut ? NNB_DEMOSTATE_CUT : 0;
            r->cuts += r->cut;
            r->cut = false;
            r->lastState = r->next;
        }
    }
    r->notes.push_back(n);
    r->next++;
    r->going = true;
    r->gameTick = tick;
    r->haveEnd = false;
    r->ms += timerGetFractionalTicks() - t0;
}

// In the tick, once the inputs it uses are there (a bot makes its own only then).
template <typename Game>
static inline void NNB_DemoRecInputs(nnb_demorec_t *r, Game &g)
{
    if (NNB_SpectatorHosting())
    {
        nnb_bytes inputs;
        g.inputs(inputs);
        NNB_SpectatorInputs(inputs, NNB_SpectatorCheckDue() ? NNB_DemoCheck(g) : 0);
    }
    if (!r->w.f || r->notes.empty() || r->haveEnd || r->skipped)
        return;
    nnb_demonote_t &n = r->notes.back();
    n.inputs.clear();
    g.inputs(n.inputs);
    n.hasInputs = true;
}

// Right after the tick was run.
template <typename Game>
static inline void NNB_DemoRecTickEnd(nnb_demorec_t *r, Game &g)
{
    if (!r->w.f || r->notes.empty() || r->skipped)
        return;
    double const t0 = timerGetFractionalTicks();
    if (!r->notes.back().hasInputs)
    {
        // It was not run after all.
        nnb_demonote_t &n = r->notes.back();
        free(n.state);
        if (n.hasRoster)
            r->roster.clear();
        if (n.hasLevel)
            r->levelFile.clear();
        r->next = n.tick;
        r->notes.pop_back();
        r->going = r->haveEnd = false;
        r->cut = true;
        return;
    }
    r->endCheck = NNB_DemoCheck(g);
    r->haveEnd = true;
    size_t const keep = g.mayRerun() ? NNB_DEMOREC_HOLD : 0;
    while (r->notes.size() > keep)
        NNB_DemoPutNote(r);
    NNB_DemoLookAtFiles(r, g.gamegroup(), false);
    if (r->w.live)
        NNB_DemoLiveAdd(r->w.copy);
    if (r->w.failed)
    {
        g.say(("The demo " + r->path + " ends here: it could not be written (is the disk full?). The next map is tried again.").c_str());
        std::string const path = r->path, level = r->levelFile;
        bool const nothing = r->next < r->rate;
        NNB_DemoRecStop(r, g);
        r->fullIn = level;
        if (nothing)
            remove(path.c_str());
        return;
    }
    r->ms += timerGetFractionalTicks() - t0;
}

template <typename Game>
static inline void NNB_DemoRecStop(nnb_demorec_t *r, Game &g, bool goesOn)
{
    if (!r->w.f)
        return;
    if (g_nnbDemoCarry.goesOn)
    {
        goesOn = true;
        g_nnbDemoCarry.part = r->part;
        g_nnbDemoCarry.earlier = r->earlier + r->next;
        g_nnbDemoCarry.match = r->match;
        g_nnbDemoCarry.first = r->first;
    }
    while (!r->notes.empty())
        NNB_DemoPutNote(r);
    NNB_DemoPutBlock(r);
    if (!r->exits)
        NNB_DemoLookAtFiles(r, g.gamegroup(), true);
    nnb_bytes const index = NNB_DemoPutIndex(r->places, 0, r->late);
    uint8_t h[NNB_DEMODONE_SIZE];
    NNB_StatePut32(h, (uint32_t)(index.size() + NNB_DEMO_CHUNK));
    NNB_StatePut32(h + 4, goesOn ? (uint32_t)r->part + 1 : 0);
    NNB_DemoPut(&r->w, "INDX", r->next, index.data(), index.size());
    NNB_DemoPut(&r->w, "DONE", r->next, h, sizeof(h));
    fclose(r->w.f);
    r->w.f = nullptr;
    NNB_DemoPageState("recorded", r->path.c_str());
    if (r->w.live)
    {
        NNB_DemoLiveAdd(r->w.copy);
        NNB_DemoLiveEnd();
        if (!goesOn || g_nnbDemoCarry.goesOn)
            NNB_DemoLiveFinish(5000);
    }
    char text[400];
    snprintf(text, sizeof(text), "Demo %s: %d:%02d recorded, %.1f MB, %d states (%d of them where the world changed between ticks), %.2f ms a tick.",
             r->path.c_str(), r->next / r->rate / 60, r->next / r->rate % 60, (double)r->w.bytes / 1048576.0, r->states, r->cuts,
             r->ms / (r->next ? r->next : 1));
    g.say(text);
    *r = nnb_demorec_t();
    g_nnbDemoMode = NNB_DEMOMODE_NONE;
}

// ---------------------------------------------------------------------------
// The panel: drawn by itself into a picture of the game's palette, which is
// shown over the world like any other 2D picture. So it looks the same in the
// software renderer, in OpenGL and in the browser, and in every game.
// ---------------------------------------------------------------------------
struct nnb_demoplayer_t { int id; std::string name; uint8_t r, g, b; };

enum
{
    NNB_DEMOBUTTON_PREVMAP, NNB_DEMOBUTTON_BACK, NNB_DEMOBUTTON_PLAY, NNB_DEMOBUTTON_ON, NNB_DEMOBUTTON_NEXTMAP,
    NNB_DEMOBUTTON_SLOWER, NNB_DEMOBUTTON_FASTER, NNB_DEMOBUTTON_PREVPOV, NNB_DEMOBUTTON_NEXTPOV, NNB_DEMOBUTTON_SAVEMAP, NNB_DEMOBUTTON_EXIT,
    NNB_DEMOBUTTONS, NNB_DEMOBAR = NNB_DEMOBUTTONS
};

struct nnb_demorect_t { int x, y, w, h; };

struct nnb_demopanel_t
{
    int width, height, scale;          // of the picture, and the size of a dot of the font in it
    int screenW, screenH;              // it was made for
    bool small;                        // no room for everything
    std::vector<uint8_t> dots;
    nnb_demorect_t at[NNB_DEMOBUTTONS + 1];
    uint8_t ground, light, text, dim, mark, played, track, hover, off;
    bool colours;
    std::string shown;                 // what the picture shows, in words: it is drawn again when that changes
    bool held, dragging;               // the mouse's button
    int over;                          // what the pointer is on, or -1
};

static inline void NNB_DemoFill(nnb_demopanel_t *p, int x, int y, int w, int h, uint8_t colour)
{
    for (int i = max(x, 0); i < min(x + w, p->width); i++)
        for (int j = max(y, 0); j < min(y + h, p->height); j++)
            p->dots[(size_t)i * (size_t)p->height + (size_t)j] = colour;
}

static inline int NNB_DemoTextWidth(const nnb_demopanel_t *p, const std::string &t) { return (int)t.size() * 8 * p->scale; }

static inline void NNB_DemoText(nnb_demopanel_t *p, int x, int y, const std::string &t, uint8_t colour)
{
    int const s = p->scale;
    for (size_t k = 0; k < t.size(); k++)
        for (int row = 0; row < 8; row++)
        {
            uint8_t const bits = (uint8_t)textfont[(uint8_t)t[k] * 8 + row];
            for (int col = 0; col < 8; col++)
                if (bits & (0x80 >> col))
                    NNB_DemoFill(p, x + ((int)k * 8 + col) * s, y + row * s, s, s, colour);
        }
}

static inline std::string NNB_DemoUpper(const std::string &t)
{
    std::string out;
    for (size_t i = 0; i < t.size(); i++)
    {
        // (Duke's names carry their colours as ^ and digits.)
        if (t[i] == '^' && i + 1 < t.size() && isdigit((uint8_t)t[i + 1]))
        {
            i += i + 2 < t.size() && isdigit((uint8_t)t[i + 2]) ? 2 : 1;
            continue;
        }
        out += (char)toupper((uint8_t)t[i]);
    }
    return out;
}

static inline std::string NNB_DemoClock(int32_t seconds)
{
    char t[24];
    if (seconds >= 3600)
        snprintf(t, sizeof(t), "%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else
        snprintf(t, sizeof(t), "%d:%02d", seconds / 60, seconds % 60);
    return t;
}

static inline uint8_t NNB_DemoColour(int r, int g, int b) { return (uint8_t)paletteGetClosestColorUpToIndex(r, g, b, 254); }

// What a player's palette makes of the colours it changes: the player's colour.
static inline void NNB_DemoPalColour(nnb_demoplayer_t *who, int pal)
{
    int n = 0, r = 0, g = 0, b = 0;
    if ((unsigned)pal < MAXPALOOKUPS && palookup[pal] && palookup[0] && palookup[pal] != palookup[0])
        for (int i = 1; i < 255; i++)
            if (palookup[pal][i] != palookup[0][i])
            {
                auto const &c = curpalette[(uint8_t)palookup[pal][i]];
                int const weight = c.r + c.g + c.b;       // (the bright ones show best)
                n += weight;
                r += c.r * weight;
                g += c.g * weight;
                b += c.b * weight;
            }
    if (!n)
        r = 120, g = 160, b = 255, n = 1;
    r /= n, g /= n, b /= n;
    int const most = max(max(r, g), max(b, 1));
    who->r = (uint8_t)min(255, r * 235 / most);
    who->g = (uint8_t)min(255, g * 235 / most);
    who->b = (uint8_t)min(255, b * 235 / most);
}

static inline void NNB_DemoPanelSetup(nnb_demopanel_t *p)
{
    if (p->screenW != xdim || p->screenH != ydim)
    {
        p->screenW = p->width = xdim;
        p->screenH = ydim;
        p->scale = max(1, min((ydim + 240) / 480, xdim / 400));
        p->small = xdim / p->scale < 540;
        p->height = (p->small ? 60 : 66) * p->scale;
        p->shown.clear();
        p->dots.assign((size_t)p->width * (size_t)p->height, 255);
    }
    if (!p->colours)
    {
        p->ground = NNB_DemoColour(14, 14, 20);
        p->light = NNB_DemoColour(70, 76, 96);
        p->text = NNB_DemoColour(236, 236, 236);
        p->dim = NNB_DemoColour(132, 136, 148);
        p->mark = NNB_DemoColour(240, 200, 40);
        p->played = NNB_DemoColour(116, 150, 214);
        p->track = NNB_DemoColour(52, 58, 78);
        p->hover = NNB_DemoColour(110, 120, 150);
        p->off = NNB_DemoColour(38, 40, 50);
        p->colours = true;
    }
}

// What the panel shows of the demo.
struct nnb_demoshow_t
{
    int32_t tick, ticks;
    int rate, level, levels;
    std::string levelName, pov, speed, hint;
    uint8_t povColour;
    bool playing, canSave, live;
    int first = 0;                     // maps before the first of these
    std::vector<int32_t> marks;        // where a level begins
};

static inline void NNB_DemoPanelUpload(nnb_demopanel_t *p)
{
    if (tilesiz[NNB_DEMO_TILE].x != p->width || tilesiz[NNB_DEMO_TILE].y != p->height || !waloff[NNB_DEMO_TILE])
    {
        tileCreate(NNB_DEMO_TILE, p->width, p->height);
        if (tileCreate(NNB_DEMO_TILE + 1, p->width, p->height))
            memset((void *)waloff[NNB_DEMO_TILE + 1], p->ground, (size_t)p->width * (size_t)p->height);
        tileInvalidate(NNB_DEMO_TILE + 1, -1, -1);
    }
    if (waloff[NNB_DEMO_TILE])
        memcpy((void *)waloff[NNB_DEMO_TILE], p->dots.data(), p->dots.size());
    tileInvalidate(NNB_DEMO_TILE, -1, -1);
}

static inline void NNB_DemoPanelDraw(nnb_demopanel_t *p, nnb_demoshow_t const &d)
{
    NNB_DemoPanelSetup(p);
    int const s = p->scale, pad = 10 * s, barW = p->width - 2 * pad;
    int const handle = d.ticks > 0 ? (int)((int64_t)barW * d.tick / d.ticks) : 0;
    char words[400];
    snprintf(words, sizeof(words), "%d %d %d %d %d %s %s %s %d %s %d %d", handle, d.tick / d.rate, d.ticks / d.rate, d.first + d.level, d.levels, d.levelName.c_str(), d.pov.c_str(),
             d.speed.c_str(), d.povColour, d.hint.c_str(), d.live * 4 + d.playing * 2 + d.canSave, p->over);
    if (p->shown == words)
        return;
    p->shown = words;
    std::fill(p->dots.begin(), p->dots.end(), (uint8_t)255);
    NNB_DemoFill(p, 0, 0, p->width, s, p->light);

    // MAP 10/17: IOD          POV: ANON          56:27 / 1:38:12
    int y = 5 * s;
    std::string const clock = NNB_DemoClock(d.tick / d.rate) + " / " + (d.live ? std::string("LIVE") : NNB_DemoClock(d.ticks / d.rate));
    int const clockX = p->width - pad - NNB_DemoTextWidth(p, clock);
    std::string pov = "POV: " + NNB_DemoUpper(d.pov);
    // (In a narrow picture the level's name gets all the room there is.)
    int const povX = p->small ? clockX - 2 * pad - NNB_DemoTextWidth(p, pov) : (p->width - NNB_DemoTextWidth(p, pov)) / 2;
    std::string map = (d.levels > 1 ? "MAP " + std::to_string(d.first + d.level + 1) + "/" + std::to_string(d.levels) : std::string("MAP")) + ": " + NNB_DemoUpper(d.levelName);
    size_t const room = (size_t)max(0, (povX - pad) / (8 * s) - 1);
    if (map.size() > room)
        map.resize(room);
    NNB_DemoText(p, pad, y, map, p->text);
    NNB_DemoText(p, povX, y, pov, d.povColour);
    NNB_DemoText(p, clockX, y, clock, p->text);

    // The slider.
    y += 12 * s;
    p->at[NNB_DEMOBAR] = { pad, y - 3 * s, barW, 14 * s };
    NNB_DemoFill(p, pad, y + s, barW, 6 * s, p->track);
    NNB_DemoFill(p, pad, y + s, handle, 6 * s, p->played);
    for (int32_t const at : d.marks)
        if (at > 0 && d.ticks > 0)
            NNB_DemoFill(p, pad + (int)((int64_t)barW * at / d.ticks) - s / 2, y, max(s, 2), 8 * s, p->mark);
    NNB_DemoFill(p, pad + handle - 2 * s, y - 2 * s, 4 * s, 12 * s, p->text);

    // The buttons.
    y += 13 * s;
    struct { int id; const char *text; } const row[] = {
        { NNB_DEMOBUTTON_PREVMAP, "|<" }, { NNB_DEMOBUTTON_BACK, "-10S" }, { NNB_DEMOBUTTON_PLAY, d.playing ? "PAUSE" : "PLAY " }, { NNB_DEMOBUTTON_ON, "+10S" },
        { NNB_DEMOBUTTON_NEXTMAP, ">|" }, { NNB_DEMOBUTTON_SLOWER, "<" }, { -1, d.speed.c_str() }, { NNB_DEMOBUTTON_FASTER, ">" },
        { NNB_DEMOBUTTON_PREVPOV, "<" }, { -2, "POV" }, { NNB_DEMOBUTTON_NEXTPOV, ">" }, { NNB_DEMOBUTTON_SAVEMAP, p->small ? "SAVE" : "SAVE MAP" }, { NNB_DEMOBUTTON_EXIT, "EXIT" } };
    int const inset = (p->small ? 3 : 5) * s, gap = (p->small ? 2 : 5) * s;
    int all = -gap;
    for (auto const &b : row)
        all += NNB_DemoTextWidth(p, b.id == -1 ? "1/8X" : b.text) + (b.id < 0 ? 0 : 2 * inset) + (b.id == -1 || b.id == -2 || b.id == NNB_DEMOBUTTON_FASTER || b.id == NNB_DEMOBUTTON_NEXTPOV ? 0 : gap);
    int x = max(0, (p->width - all) / 2);
    for (size_t i = 0; i < sizeof(row) / sizeof(row[0]); i++)
    {
        auto const &b = row[i];
        // (< 2X > and < POV > are one button each, of three parts.)
        bool const joined = b.id == -1 || b.id == -2 || b.id == NNB_DEMOBUTTON_FASTER || b.id == NNB_DEMOBUTTON_NEXTPOV;
        if (i && !joined)
            x += gap;
        std::string const t = b.text;
        int const w = NNB_DemoTextWidth(p, b.id == -1 ? "1/8X" : t) + (b.id < 0 ? 0 : 2 * inset), h = 14 * s;
        bool const off = b.id == NNB_DEMOBUTTON_SAVEMAP && !d.canSave;
        NNB_DemoFill(p, x, y, w, h, off ? p->off : b.id >= 0 && p->over == b.id ? p->hover : p->light);
        NNB_DemoText(p, x + (w - NNB_DemoTextWidth(p, t)) / 2, y + 3 * s, t, off ? p->dim : p->text);
        if (b.id >= 0)
            p->at[b.id] = { x, y, w, h };
        x += w;
    }
    // The keys, or what goes on. (In a narrow picture shorter: "K:POV M:SAVE MAP", and cut off if need be.)
    std::string hint = d.hint;
    auto const shorten = [&](const char *from, const char *to) {
        if (NNB_DemoTextWidth(p, hint) > barW)
            for (size_t at = 0; (at = hint.find(from, at)) != std::string::npos; at += strlen(to))
                hint.replace(at, strlen(from), to);
    };
    shorten(": ", ":");
    shorten(" | ", " ");
    while (!hint.empty() && NNB_DemoTextWidth(p, hint) > barW)
        hint.pop_back();
    NNB_DemoText(p, (p->width - NNB_DemoTextWidth(p, hint)) / 2, y + (p->small ? 16 : 18) * s, hint, p->dim);

    NNB_DemoPanelUpload(p);
}

static inline void NNB_DemoPanelShow(const nnb_demopanel_t *p)
{
    int const y = (ydim - p->height) << 16, how = RS_TOPLEFT | RS_NOCLIP;
    rotatesprite(0, y, 65536, 0, NNB_DEMO_TILE + 1, 0, 0, how | RS_TRANS1, 0, 0, xdim - 1, ydim - 1);
    rotatesprite(0, y, 65536, 0, NNB_DEMO_TILE, 0, 0, how, 0, 0, xdim - 1, ydim - 1);
}

// The pointer (the mouse is let go of, but its own pointer stays hidden in the
// game's window).
static inline void NNB_DemoPointer(const nnb_demopanel_t *p, int x, int y)
{
    static const char *const shape[] = { "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X...XXXXX", "X..X", "X.X", "XX", "X" };
    static int made;
    int const s = p->scale, w = 9 * s, h = 13 * s, tile = NNB_DEMO_TILE + 2;
    if (made != s || !waloff[tile])
    {
        made = s;
        auto const out = (uint8_t *)tileCreate(tile, w, h);
        if (!out)
            return;
        memset(out, 255, (size_t)w * (size_t)h);
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w && i / s < (int)strlen(shape[j / s]); i++)
                out[i * h + j] = shape[j / s][i / s] == 'X' ? p->ground : p->text;
        tileInvalidate(tile, -1, -1);
    }
    rotatesprite(x << 16, y << 16, 65536, 0, tile, 0, 0, RS_TOPLEFT | RS_NOCLIP, 0, 0, xdim - 1, ydim - 1);
}

// ---------------------------------------------------------------------------
// The player.
// ---------------------------------------------------------------------------
// A match is as many demos as levels were played, one after the other on the
// same time line.
struct nnb_demopart_t
{
    std::string path;
    std::string file, title;           // the level
    int32_t at, ticks;                 // where it begins, how long it is
};

struct nnb_demoplay_t
{
    nnb_demoread_t own;
    nnb_demoread_t *in;                // <own>, or what a feed has got
    nnb_demofeed_t *feed;              // a demo from a web site, or null
    std::vector<nnb_demopart_t> parts;
    int part;                          // the one <in> is
    int rate;
    int32_t pos;                       // the next tick to run: the world is as it was before it
    int level;                         // the part whose level the game has loaded, or -1
    int roster;                        // the one it was told of (an index of in.rosters), or -1
    nnb_bytes rosterBytes;
    std::string map;                   // the file of the level the world is of
    int wholeAt;                       // the whole state in <whole>, or -1
    nnb_bytes whole;
    int blockAt;                       // the block in <ticks>, or -1
    std::vector<std::pair<uint32_t, nnb_bytes>> ticks;
    bool quiet;
    bool differs;                      // the world is not the recorded one, until the next state
    int32_t ran, differed, loaded;     // for the log
    double loadMs;
    std::string error;
    int32_t hurt = -1;                 // the tick at which the file turned out to be damaged (NNB_DemoPastDamage)
};

// The part of the match a moment of it is in.
static inline int NNB_DemoPartAt(const nnb_demoplay_t *p, int32_t at)
{
    int part = 0;
    for (size_t i = 0; i < p->parts.size() && p->parts[i].at <= at; i++)
        part = (int)i;
    return part;
}

static inline int32_t NNB_DemoNow(const nnb_demoplay_t *p) { return p->parts[(size_t)p->part].at + max(p->pos, 0); }
static inline int32_t NNB_DemoEnd(const nnb_demoplay_t *p) { return p->parts.back().at + p->parts.back().ticks; }

// What was remembered of <in> is of no use any more: another part, or pieces
// came that belong before others.
static inline void NNB_DemoForget(nnb_demoplay_t *p)
{
    p->wholeAt = p->blockAt = -1;
    p->ticks.clear();
}

// The parts of the match the demo <path> is of, as far as they lie beside it.
static inline void NNB_DemoFindParts(nnb_demoplay_t *p, const char *path)
{
    auto const note = [&](const std::string &name, const nnb_demoread_t &in) {
        nnb_demopart_t part;
        part.path = name;
        if (!in.levels.empty())
        {
            part.file = in.levels[0].file;
            part.title = in.levels[0].title;
        }
        part.at = p->parts.empty() ? 0 : NNB_DemoEnd(p);
        part.ticks = in.ticks;
        p->parts.push_back(part);
    };
    std::string const match = NNB_DemoHeadGet(p->in->head, "match");
    int const mine = atoi(NNB_DemoHeadGet(p->in->head, "part").c_str());
    p->part = 0;
    std::string first = path;
    if (mine > 1)
    {
        char n[16];
        snprintf(n, sizeof(n), "-%02d.", mine);
        size_t const at = first.rfind(n);
        if (at == std::string::npos)
            first.clear();             // (it was given another name)
        else
            first.erase(at, strlen(n) - 1);
    }
    if (p->feed || match.empty() || !mine || first.empty())
    {
        note(path, *p->in);
        return;
    }
    // (One that is missing in between ends the search on its side of this one.)
    for (int i = 1; i < 1000; i++)
    {
        std::string const name = NNB_DemoPartName(first, i);
        if (i == mine)
        {
            p->part = (int)p->parts.size();
            note(path, *p->in);
            continue;
        }
        nnb_demoread_t other;
        bool const ok = !NNB_DemoOpen(&other, name.c_str()) && NNB_DemoHeadGet(other.head, "match") == match && other.ticks && !other.states.empty();
        if (ok)
            note(name, other);
        else if (i < mine)
            p->parts.clear();
        NNB_DemoClose(&other);
        if (!ok && i > mine)
            break;
    }
}

// Another part is the one being watched.
static inline bool NNB_DemoOpenPart(nnb_demoplay_t *p, int part)
{
    if (part == p->part)
        return true;
    if (const char *const why = NNB_DemoOpen(&p->own, p->parts[(size_t)part].path.c_str()))
    {
        p->error = why;
        return false;
    }
    p->part = part;
    p->roster = -1;
    p->pos = -1;
    NNB_DemoForget(p);
    if (const char *const why = NNB_DemoEnter(p->in))
    {
        p->error = why;
        return false;
    }
    return true;
}

// The last state at or before a tick, or -1.
static inline int NNB_DemoStateAt(const nnb_demoplay_t *p, int32_t tick)
{
    int lo = 0, hi = (int)p->in->states.size();
    while (lo < hi)
    {
        int const mid = (lo + hi) / 2;
        if (p->in->states[(size_t)mid].tick <= tick)
            lo = mid + 1;
        else
            hi = mid;
    }
    while (--lo >= 0 && (p->in->states[(size_t)lo].flags & NNB_DEMOSTATE_BAD)) { }
    return lo;
}

// What is in the demo of one state: a whole one, or the difference put onto what
// is in <out>.
static inline bool NNB_DemoUnpackOne(nnb_demoplay_t *p, int state, nnb_bytes &out)
{
    auto const &s = p->in->states[(size_t)state];
    nnb_bytes b;
    if (!NNB_DemoGet(p->in, s.chunk, b) || b.size() < NNB_DEMOSTATE_HEAD)
        return false;
    uint32_t const raw = NNB_StateGet32(&b[1]), zsize = NNB_StateGet32(&b[5]);
    if (raw > (1u << 30) || zsize > (1u << 30))
        return false;
    nnb_bytes z(zsize);
    if (!NNB_DemoUnLz(b.data() + NNB_DEMOSTATE_HEAD, b.size() - NNB_DEMOSTATE_HEAD, z.data(), zsize))
        return false;
    if (s.flags & NNB_DEMOSTATE_WHOLE)
    {
        out.resize(raw);
        return NNB_ResyncZeroUnpack(z.data(), (int32_t)zsize, out.data(), (int32_t)raw);
    }
    size_t const size = max((size_t)raw, out.size());
    out.resize(size, 0);
    if (!NNB_StreamXor(z.data(), (int32_t)zsize, out.data(), (int32_t)size, nullptr))
        return false;
    out.resize(raw);
    return true;
}

// The state <state>: the whole one before it, and the differences from there on.
static inline bool NNB_DemoUnpackState(nnb_demoplay_t *p, int state, nnb_bytes &out)
{
    std::vector<int> way;
    for (; !(p->in->states[(size_t)state].flags & NNB_DEMOSTATE_WHOLE); state = p->in->states[(size_t)state].base)
        way.push_back(state);
    if (p->wholeAt != state)
    {
        p->wholeAt = -1;
        if (!NNB_DemoUnpackOne(p, state, p->whole))
            return false;
        p->wholeAt = state;
    }
    out = p->whole;
    for (size_t i = way.size(); i--;)
        if (!NNB_DemoUnpackOne(p, way[i], out))
            return false;
    return true;
}

// Only valid indices may enter the game's global player chain. In a
// late-join match, the listed slots need not be contiguous.
static inline bool NNB_DemoRosterValid(int slots, int head, uint32_t listed, int limit)
{
    return slots > 0 && slots <= limit && (unsigned)head < (unsigned)limit &&
           (listed & (1u << head)) && !(listed >> limit);
}

template <typename Game>
static inline bool NNB_DemoTakeRoster(nnb_demoplay_t *p, Game &g)
{
    int at = -1;
    for (size_t i = 0; i < p->in->rosters.size() && p->in->chunks[(size_t)p->in->rosters[i]].tick <= p->pos; i++)
        at = (int)i;
    nnb_bytes b;
    if (at < 0 || at == p->roster)
        return true;
    if (!NNB_DemoGet(p->in, p->in->rosters[(size_t)at], b) ||
        ((p->roster < 0 || b != p->rosterBytes) && !g.roster(b.data(), (int32_t)b.size())))
    {
        p->error = "a roster in it is damaged";
        return false;
    }
    p->roster = at;
    p->rosterBytes = std::move(b);
    return true;
}

// The world as it has come to be, byte by byte against the recorded state: says
// which of it differs (for tests).
template <typename Game>
static inline void NNB_DemoVerify(nnb_demoplay_t *p, Game &g, int state)
{
    nnb_bytes was;
    int32_t size = 0;
    uint8_t *const now = NNB_DemoUnpackState(p, state, was) ? g.state(&size) : nullptr;
    if (!now)
        return;
    int differ = 0;
    std::string where;
    static FILE *const list = fopen("verify.txt", "w");
    for (int32_t i = 0; i < min(size, (int32_t)was.size()); i++)
        if (now[i] != was[(size_t)i])
        {
            if (differ < 24)
                where += " " + std::to_string(i) + ":" + std::to_string(was[(size_t)i]) + ">" + std::to_string(now[i]);
            if (list)
                fprintf(list, "%d %d %d %d %d\n", p->part, p->pos, i, was[(size_t)i], now[i]);
            differ++;
        }
    for (int k = 0; k < 2; k++)         // (both, for a script that knows their layout)
        if (FILE *const f = fopen(("verify-" + std::to_string(p->part) + "-" + std::to_string(p->pos) + (k ? "-now.bin" : "-was.bin")).c_str(), "wb"))
        {
            fwrite(k ? now : was.data(), 1, k ? (size_t)size : was.size(), f);
            fclose(f);
        }
    char text[160];
    snprintf(text, sizeof(text), "Demo: verified tick %d: %d of %d bytes differ from the recorded state (%d bytes).", p->pos, differ, size, (int)was.size());
    g.say((text + where).c_str());
    free(now);
}

// The world becomes state <state>'s.
template <typename Game>
static inline bool NNB_DemoLoad(nnb_demoplay_t *p, Game &g, int state)
{
    double const t0 = timerGetFractionalTicks();
    nnb_bytes b;
    if (!NNB_DemoUnpackState(p, state, b))
    {
        // (Nothing was changed yet, and the one before is as good, with more ticks to run.)
        p->in->states[(size_t)state].flags |= NNB_DEMOSTATE_BAD;
        p->error = "a state in it is damaged";
        p->hurt = p->in->states[(size_t)state].tick;
        return false;
    }
    p->pos = p->in->states[(size_t)state].tick;
    p->map.clear();
    for (auto const &l : p->in->levels)
        if (l.tick <= p->pos || p->map.empty())
            p->map = l.file;
    if (!NNB_DemoTakeRoster(p, g))
        return false;
    if (const char *const why = g.load(b.data(), (int32_t)b.size(), p->level != p->part ? p->map.c_str() : nullptr))
    {
        // (The states are the ones a player of a match is sent, and so is this.)
        p->error = strstr(why, "other game data") ? "it was recorded with another version of the game's data or of NNBuild" : why;
        return false;
    }
    p->level = p->part;
    p->roster = -1;                    // (once more on top of the state)
    if (!NNB_DemoTakeRoster(p, g))
        return false;
    p->differs = false;
    p->loaded++;
    p->loadMs = timerGetFractionalTicks() - t0;
    return true;
}

// Runs the next tick. False: that was the last there is here, or it went wrong
// (p->error).
template <typename Game>
static inline bool NNB_DemoStep(nnb_demoplay_t *p, Game &g)
{
    if (p->pos >= p->in->ticks)
        return false;
    // The block the tick is in.
    if (p->blockAt < 0 || p->pos < p->in->blocks[(size_t)p->blockAt].tick
        || p->pos >= p->in->blocks[(size_t)p->blockAt].tick + p->in->blocks[(size_t)p->blockAt].count)
    {
        int lo = 0, hi = (int)p->in->blocks.size();
        while (lo < hi)
        {
            int const mid = (lo + hi) / 2;
            if (p->in->blocks[(size_t)mid].tick <= p->pos)
                lo = mid + 1;
            else
                hi = mid;
        }
        p->blockAt = -1;
        p->ticks.clear();
        if (lo <= 0 || p->pos >= p->in->blocks[(size_t)lo - 1].tick + p->in->blocks[(size_t)lo - 1].count)
        {
            // (It has not come yet; or the file has a hole.)
            if (!p->feed)
            {
                p->error = "a part of it is damaged";
                p->hurt = p->pos;
            }
            return false;
        }
        nnb_bytes b, raw, last;
        bool ok = lo > 0 && NNB_DemoGet(p->in, p->in->blocks[(size_t)lo - 1].chunk, b);
        if (ok)
        {
            uint32_t const n = NNB_StateGet32(&b[2]);
            raw.resize(n > (1u << 28) ? 0 : n);
            ok = !raw.empty() && NNB_DemoUnLz(b.data() + NNB_DEMOTICK_HEAD, b.size() - NNB_DEMOTICK_HEAD, raw.data(), raw.size());
        }
        for (size_t at = 0; ok && at < raw.size();)
        {
            uint32_t check = 0, n = 0;
            ok = at + 4 <= raw.size();
            if (ok)
                check = NNB_StateGet32(&raw[at]);
            at += 4;
            ok = ok && NNB_DemoGetCount(raw.data(), raw.size(), &at, &n) && n <= raw.size() - at;
            if (!ok)
                break;
            nnb_bytes in(raw.begin() + (ptrdiff_t)at, raw.begin() + (ptrdiff_t)(at + n));
            for (size_t i = 0; i < in.size() && i < last.size(); i++)
                in[i] ^= last[i];
            at += n;
            last = in;
            p->ticks.push_back({ check, in });
        }
        if (!ok || p->pos - p->in->blocks[(size_t)lo - 1].tick >= (int32_t)p->ticks.size())
        {
            p->error = "a part of it is damaged";
            p->hurt = p->pos;
            return false;
        }
        p->blockAt = lo - 1;
    }
    auto const &t = p->ticks[(size_t)(p->pos - p->in->blocks[(size_t)p->blockAt].tick)];

    // A state of this very tick that has to be taken, or that is here to put a
    // world right which is not the recorded one.
    int const state = NNB_DemoStateAt(p, p->pos);
    bool const here = state >= 0 && p->in->states[(size_t)state].tick == p->pos;
    bool same = NNB_DemoCheck(g) == t.first;
    // (A test: NNB_DEMOVERIFY=1 compares the world with every state it comes by.)
    static bool const verify = getenv("NNB_DEMOVERIFY") && atoi(getenv("NNB_DEMOVERIFY"));
    if (verify && here)
        NNB_DemoVerify(p, g, state);
    if (here && (!same || (p->in->states[(size_t)state].flags & NNB_DEMOSTATE_CUT)))
    {
        int32_t const pos = p->pos;
        if (!NNB_DemoLoad(p, g, state))
        {
            if (p->hurt < 0)
                return false;
            p->hurt = -1;
            p->error.clear();          // (on as it is, until the next one)
        }
        p->pos = pos;
        same = NNB_DemoCheck(g) == t.first;
    }
    else if (!NNB_DemoTakeRoster(p, g))
        return false;
    if (!same)
    {
        p->differed++;
        if (!p->differs)
        {
            char text[120];
            snprintf(text, sizeof(text), "Demo: tick %d does not start in the recorded world; the next state puts it right.", p->pos);
            g.say(text);
        }
        p->differs = true;
    }
    g.run(t.second.data(), (int32_t)t.second.size());
    p->pos++;
    p->ran++;
    return true;
}

template <typename Game>
static inline void NNB_DemoQuiet(nnb_demoplay_t *p, Game &g, bool on)
{
    if (p->quiet != on)
        g.quiet(p->quiet = on);
}

// One step of a way to the moment <goal> of the match: takes a state if that is
// nearer, and runs ticks for <budget> ms at most. True when there (or it went
// wrong).
template <typename Game>
static inline bool NNB_DemoSeek(nnb_demoplay_t *p, Game &g, int32_t goal, double budget)
{
    int const part = NNB_DemoPartAt(p, goal);
    if (part != p->part)
    {
        g.hush();
        if (!NNB_DemoOpenPart(p, part))
            return true;
    }
    goal -= p->parts[(size_t)part].at;
    if (p->feed && !p->feed->want(goal, 0))
        return false;           // (it is on its way)
    goal = clamp(goal, 0, p->in->ticks);
    for (;;)
    {
        int const state = NNB_DemoStateAt(p, goal);
        if (state >= 0 ? p->pos <= goal && p->in->states[(size_t)state].tick <= p->pos : p->pos <= goal && p->level == p->part)
            break;
        if (state < 0)
        {
            p->error = "a state in it is damaged";
            p->hurt = goal;
            return true;
        }
        g.hush();
        if (NNB_DemoLoad(p, g, state))
            break;
        if (p->hurt < 0)
            return true;
        p->hurt = -1;
        p->error.clear();              // (the one before it)
    }
    double const until = timerGetFractionalTicks() + budget;
    NNB_DemoQuiet(p, g, true);
    while (p->pos < goal && p->error.empty() && timerGetFractionalTicks() < until)
        if (!NNB_DemoStep(p, g))
            break;
    bool const there = p->pos >= goal || !p->error.empty();
    if (there)
        NNB_DemoQuiet(p, g, false);
    return there;
}

// A file that is damaged somewhere: on from the next moment that is whole. False:
// there is none (p->error stays).
template <typename Game>
static inline bool NNB_DemoPastDamage(nnb_demoplay_t *p, Game &g)
{
    if (p->hurt < 0 || p->feed)
        return false;
    int32_t const hurt = p->hurt;
    p->hurt = -1;
    for (size_t i = 0; i < p->in->states.size(); i++)
    {
        nnb_bytes b;
        if (p->in->states[i].tick <= hurt || !NNB_DemoUnpackState(p, (int)i, b))
            continue;
        g.hush();
        p->error.clear();
        p->blockAt = -1;
        NNB_DemoQuiet(p, g, false);
        if (!NNB_DemoLoad(p, g, (int)i))
            return false;
        char text[120];
        snprintf(text, sizeof(text), "Demo: it is damaged at %s; it goes on at %s.", NNB_DemoClock(hurt / p->rate).c_str(), NNB_DemoClock(p->pos / p->rate).c_str());
        g.say(text);
        return true;
    }
    if (p->level != p->part || p->pos <= 0)
        return false;
    // Nothing more of this level: it ends here.
    p->error.clear();
    p->in->ticks = p->parts[(size_t)p->part].ticks = min(p->pos, hurt);
    NNB_DemoQuiet(p, g, false);
    g.say("Demo: the rest of it is damaged.");
    return true;
}

// Where a demo's map goes when it is saved: the folder the game writes in,
// under its own name, or the next free one when another file has that.
static inline std::string NNB_DemoSaveMap(nnb_demoread_t *in, const nnb_demopart_t &level)
{
    const nnb_demofile_t *found = nullptr;
    for (auto const &e : in->files)
        if ((e.flags & NNB_DEMOFILE_INSIDE) && NNB_DemoSameText(NNB_DemoBaseName(e.name.c_str()), NNB_DemoBaseName(level.file.c_str())))
            found = &e;
    if (!found)
        return "THIS MAP IS PART OF THE GAME";
    std::string const base = NNB_DemoBaseName(found->name.c_str());
    size_t const dot = base.rfind('.');
    for (int i = 0; i < 1000; i++)
    {
        std::string const name = i ? base.substr(0, dot) + "_" + std::to_string(i) + (dot == std::string::npos ? "" : base.substr(dot)) : base;
        uint32_t size;
        uint8_t md5[16];
        if (NNB_DemoIdentify(name.c_str(), &size, md5))
        {
            if (size == found->size && !memcmp(md5, found->md5, 16))
                return name + " IS THERE ALREADY";
            continue;
        }
        return NNB_DemoExtract(in, *found, name.c_str()) ? "SAVED " + name : "COULD NOT SAVE " + name;
    }
    return "COULD NOT SAVE THE MAP";
}

static inline bool NNB_DemoKey(int sc)
{
    if (!KB_KeyPressed(sc))
        return false;
    KB_ClearKeyDown(sc);
    return true;
}

// A feed's demo is the one being watched from now on.
static inline void NNB_DemoTakeFeed(nnb_demoplay_t *p)
{
    p->in = &p->feed->in;
    nnb_demopart_t part = {};
    part.path = p->feed->url;
    if (!p->in->levels.empty())
    {
        part.file = p->in->levels[0].file;
        part.title = p->in->levels[0].title;
    }
    part.ticks = p->feed->ticks;
    p->parts.assign(1, part);
    p->part = 0;
    p->pos = p->level = p->roster = -1;
    p->feed->again = false;
    NNB_DemoForget(p);
}

// Where to begin with a live stream, and to go back to when it is <behind>:
// far enough from its end that the next piece is here before it is needed.
static inline int32_t NNB_DemoLiveAt(const nnb_demoplay_t *p) { return max(p->feed->from, p->parts[0].ticks - NNB_DEMOPLAY_BEHIND * p->rate); }

// The games' own data of a demo that is here in another version: its name, or
// nothing. (By the size: working out the MD5 of a large file would keep the
// viewer waiting.)
static inline std::string NNB_DemoOtherData(nnb_demoread_t const *in)
{
    vfsusedfile_t const *used;
    int const n = vfsUsedFiles(&used);
    for (auto const &e : in->files)
    {
        if (!(e.flags & NNB_DEMOFILE_GAME) || !(e.flags & NNB_DEMOFILE_GROUP))
            continue;
        const char *other = nullptr;
        for (int i = 0; i < n; i++)
        {
            if (!used[i].group || !NNB_DemoSameText(NNB_DemoBaseName(used[i].name), NNB_DemoBaseName(e.name.c_str())))
                continue;
            struct stat st;
            if (!stat(used[i].path, &st) && (uint32_t)st.st_size == e.size)
            {
                other = nullptr;
                break;
            }
            other = used[i].name;
        }
        if (other)
            return NNB_DemoBaseName(e.name.c_str());
    }
    return std::string();
}

#include "nnbspectatorview.h"

// Plays a demo from beginning to end, until the user leaves. NULL, or why it
// could not be played. <path>: a file, or the address of a demo on a web site
// or of a live stream.
//
// For tests, NNB_DEMOTEST holds steps apart by commas: "wait:<ms>",
// "seek:<seconds>", "speed:<times, in eighths>", "pov", "pause", "map:<+1/-1>",
// "save", "hide", "shot" (a picture, demo0000.png and on), "click:<button>", "end" (waits for the last
// tick), "exit", "quit" (the program too).
template <typename Game>
static inline const char *NNB_DemoPlay(const char *path, Game &g, bool mmulti = true)
{
    if (const char *address = NNB_SpectatorAddress(path))
        return NNB_SpectatorPlay(address, g, mmulti);
    static std::string error;
    nnb_demoplay_t play = {};
    nnb_demoplay_t *const p = &play;
    p->level = p->roster = p->wholeAt = p->blockAt = p->pos = -1;
    p->in = &p->own;
    if (NNB_DemoIsUrl(path) || NNB_DemoGrows(path))
    {
        // (Who started the program for it has waited for its beginning.)
        p->feed = NNB_DemoFeedOpen(path);
        for (double const until = timerGetFractionalTicks() + 30000; !p->feed->begun() && p->feed->error.empty() && timerGetFractionalTicks() < until && !quitevent;)
        {
            handleevents();
            p->feed = NNB_DemoFeedUpdate(p->feed);
            NNB_HttpNap();
        }
        if (!p->feed->begun())
        {
            error = p->feed->error.empty() ? "it could not be downloaded" : p->feed->error;
            NNB_DemoFeedClose();
            return error.c_str();
        }
        NNB_DemoTakeFeed(p);
    }
    else if (const char *const why = NNB_DemoOpen(p->in, path))
        return (error = why).c_str();
    p->rate = max(1, atoi(NNB_DemoHeadGet(p->in->head, "rate").c_str()));
    if (p->in->states.empty() || !p->in->ticks)
    {
        NNB_DemoClose(p->in);
        return "there is nothing in it";
    }
    if (!p->feed)
        NNB_DemoFindParts(p, path);
    auto const close = [&] {
        if (p->feed)
            NNB_DemoFeedClose();
        else
            NNB_DemoClose(p->in);
    };
    g_nnbDemoMode = NNB_DEMOMODE_PLAY;
    const char *why = NNB_DemoEnter(p->in);
    if (why && NNB_DemoOtherMods())
    {
        std::string const from = p->feed ? p->feed->url : p->in->path;
        why = NNB_DemoAgain(from.c_str());
        if (!why)
        {
            g_nnbDemoMode = NNB_DEMOMODE_NONE;
            close();
            return nullptr;
        }
    }
    if (!why)
        why = g.begin(*p->in);
    if (why)
    {
        error = why;
        g_nnbDemoMode = NNB_DEMOMODE_NONE;
        close();
        return error.c_str();
    }
    {
        char text[400];
        snprintf(text, sizeof(text), "Demo %s: %s, level %d of %d in %s, %d states%s.", path, NNB_DemoClock(p->parts[(size_t)p->part].ticks / p->rate).c_str(), p->part + 1,
                 (int)p->parts.size(), NNB_DemoClock(NNB_DemoEnd(p) / p->rate).c_str(), (int)p->in->states.size(),
                 p->feed ? p->feed->live ? " so far, live" : "" : p->in->ended ? "" : " (the recording was cut short)");
        g.say(text);
        for (auto const &e : p->in->files)
        {
            snprintf(text, sizeof(text), "Demo: %s %s, %u bytes, MD5 %s%s", e.flags & NNB_DEMOFILE_GAME ? "game data" : e.flags & NNB_DEMOFILE_GROUP ? "mod" : "file",
                     e.name.c_str(), e.size, NNB_Md5Text(e.md5).c_str(), e.flags & NNB_DEMOFILE_INSIDE ? " (in the demo)" : "");
            g.say(text);
        }
    }
    std::string const otherData = NNB_DemoOtherData(p->in);
    if (!otherData.empty())
        g.say(("Demo: it was recorded with another version of " + otherData + " than the one here. What is seen may jump every few seconds.").c_str());

    // <speed>: in eighths.
    static const int speeds[] = { 1, 2, 4, 8, 16, 32, 64, 128 };
    static const char *const speedNames[] = { "1/8X", "1/4X", "1/2X", "1X", "2X", "4X", "8X", "16X" };
    int speed = 3;
    bool playing = true, hidden = false, leave = false, wasPlaying = true;
    bool ended = false;                // it stands still because its last moment was reached: it goes on from anywhere else
    // Moments of the match from here on: p->parts.
    bool following = p->feed && p->feed->live;         // stays at the end of a live stream
    int32_t goal = following ? NNB_DemoLiveAt(p) : p->feed ? p->feed->from : p->parts[(size_t)p->part].at;     // where the world is on its way to, or -1
    double waiting = 0;                // since when for a piece of it
    bool seen = false;                 // the first picture of it
    if (const char *const at = strstr(path, "#t="))        // (an address may say where to begin, in seconds)
    {
        goal = clamp((int32_t)(atof(at + 3) * p->rate), 0, NNB_DemoEnd(p));
        following = false;
    }
    double part = 0;                   // of a tick, played
    double last = timerGetFractionalTicks();
    std::string toast;
    double toastUntil = 0;
    if (!otherData.empty())
    {
        toast = "Recorded with another version of " + otherData;
        toastUntil = last + 8000;
    }
    nnb_demopanel_t panel = {};
    panel.over = -1;
    auto const pointerWanted = g_mousePointerWanted;
    g_mousePointerWanted = [](void) -> int32_t { return 1; };
    bool const locked = g_mouseLockedToWindow;
    mouseLockToWindow(0);
    KB_FlushKeyboardQueue();

    std::vector<std::string> test;
    if (const char *e = getenv("NNB_DEMOTEST"))
        for (std::string s = e; !s.empty();)
        {
            size_t const cut = s.find(',');
            test.push_back(s.substr(0, cut));
            s = cut == std::string::npos ? std::string() : s.substr(cut + 1);
        }
    size_t testAt = 0;
    bool quitAfter = false, shot = false;
    double testWait = 0;
    int pointerX = -1, pointerY = -1;  // the pointer goes away when it has not moved for a while
    double pointerMoved = 0;

    // A match on a web site whose parts' lengths are all known is one timeline,
    // as are files beside each other. A moment in another part than the one
    // here is gone to by going to that part first: <jumpTo> (from 0), and there
    // to <jumpAt>.
    int jumpTo = -1;
    int32_t jumpAt = 0;
    bool outlined = false;

    // Another demo of the match, on a web site: p->feed is its feed already.
    auto const otherFeed = [&](bool atEnd) {
        g.hush();
        NNB_DemoTakeFeed(p);
        p->level = -2;                 // (something is loaded, but another level)
        following = atEnd && p->feed->live;
        goal = following ? NNB_DemoLiveAt(p) : p->feed->from;
        if (jumpTo >= 0 && p->feed->partNumber() == jumpTo + 1)
        {
            goal = clamp(jumpAt, p->feed->from, NNB_DemoEnd(p));
            following = p->feed->live && goal >= NNB_DemoLiveAt(p);
        }
        jumpTo = -1;
        part = 0;
        if (const char *const why = NNB_DemoEnter(p->in))
            p->error = why;
    };

    while (!leave && p->error.empty())
    {
        double const now = timerGetFractionalTicks(), dt = min(now - last, 250.0);
        last = now;

        // ---- what the user does ----
        handleevents();
        if (quitevent)
            break;
        bool const console = (osd->flags & OSD_CAPTURE) != 0;
        int action = -1;
        if (p->feed)
        {
            nnb_demofeed_t *const before = p->feed;
            p->feed = NNB_DemoFeedUpdate(p->feed);
            if (p->feed != before)
            {
                otherFeed(true);
                if (!p->error.empty())
                    break;
            }
            if (p->feed->again)
            {
                p->feed->again = false;
                p->roster = -1;
                NNB_DemoForget(p);
            }
            if (!p->feed->error.empty())
            {
                // (What could be watched has been watched.)
                p->error = p->feed->error;
                break;
            }
            p->parts[0].ticks = p->feed->ticks;
        }
        if (jumpTo >= 0 && (!p->feed || p->feed->goingTo() != jumpTo + 1))
            jumpTo = -1;               // (that part could not be loaded)
        int32_t const end = NNB_DemoEnd(p);
        bool const live = p->feed && p->feed->live;
        int const levelNow = goal >= 0 ? NNB_DemoPartAt(p, goal) : p->part;
        auto const go = [&](int32_t to) {
            following = live && to >= NNB_DemoLiveAt(p);
            goal = following ? NNB_DemoLiveAt(p) : clamp(to, p->feed ? p->feed->from : 0, end);
            part = 0;
            if (ended && goal < end)
                playing = true, ended = false;
        };
        // The whole match (<all> ticks, 0: only this part is known), where each part begins, and the moment it is at.
        std::vector<int32_t> lengths, starts;
        int32_t all = 0;
        int const mine = p->feed ? p->feed->partNumber() - 1 : 0;
        if (p->feed && p->feed->outline(lengths) && mine < (int)lengths.size())
            for (size_t i = 0; i < lengths.size(); i++)
            {
                starts.push_back(all);
                all += (int)i == mine ? end : lengths[i];
            }
        if (all && !outlined)
        {
            outlined = true;
            g.say(("Demo: the match has " + std::to_string(starts.size()) + " maps, " + NNB_DemoClock(all / p->rate) + (live ? " so far." : " in all.")).c_str());
        }
        if (jumpTo >= (int)starts.size())
            jumpTo = -1;
        int32_t const nowAll = !all ? 0 : jumpTo >= 0 ? starts[(size_t)jumpTo] + jumpAt : starts[(size_t)mine] + (goal >= 0 ? goal : NNB_DemoNow(p));
        auto const goAll = [&](int32_t to) {
            if (!all)
            {
                go(to);
                return;
            }
            to = clamp(to, 0, all);
            int i = (int)starts.size() - 1;
            while (i > 0 && to < starts[(size_t)i])
                i--;
            if (i == mine)
            {
                if (jumpTo >= 0)
                    p->feed->stay();
                jumpTo = -1;
                if (to - starts[(size_t)i] != NNB_DemoNow(p) || goal >= 0)
                    go(to - starts[(size_t)i]);
            }
            else if (i == jumpTo || p->feed->goTo(i + 1))
            {
                jumpTo = i;
                jumpAt = to - starts[(size_t)i];
                if (ended)
                    playing = true, ended = false;
            }
        };
        auto const seekBy = [&](int seconds) {
            if (all)
                goAll(nowAll + seconds * p->rate);
            else
                go((goal >= 0 ? goal : NNB_DemoNow(p)) + seconds * p->rate);
        };
        auto const changeSpeed = [&](int by) { speed = clamp(speed + by, 0, (int)ARRAY_SIZE(speeds) - 1); };
        if (!console)
        {
            if (NNB_DemoKey(sc_Escape)) action = NNB_DEMOBUTTON_EXIT;
            if (NNB_DemoKey(sc_Space)) action = NNB_DEMOBUTTON_PLAY;
            if (NNB_DemoKey(sc_Tab)) hidden = !hidden;
            if (NNB_DemoKey(sc_K)) action = KB_KeyPressed(sc_LeftShift) || KB_KeyPressed(sc_RightShift) ? NNB_DEMOBUTTON_PREVPOV : NNB_DEMOBUTTON_NEXTPOV;
            if (NNB_DemoKey(sc_M)) action = NNB_DEMOBUTTON_SAVEMAP;
            if (NNB_DemoKey(sc_LeftArrow) || NNB_DemoKey(sc_kpad_4)) action = NNB_DEMOBUTTON_BACK;
            if (NNB_DemoKey(sc_RightArrow) || NNB_DemoKey(sc_kpad_6)) action = NNB_DEMOBUTTON_ON;
            if (NNB_DemoKey(sc_PgUp)) action = NNB_DEMOBUTTON_PREVMAP;
            if (NNB_DemoKey(sc_PgDn)) action = NNB_DEMOBUTTON_NEXTMAP;
            if (NNB_DemoKey(sc_UpArrow) || NNB_DemoKey(sc_kpad_8) || NNB_DemoKey(sc_Equals) || NNB_DemoKey(sc_kpad_Plus)) action = NNB_DEMOBUTTON_FASTER;
            if (NNB_DemoKey(sc_DownArrow) || NNB_DemoKey(sc_kpad_2) || NNB_DemoKey(sc_Minus) || NNB_DemoKey(sc_kpad_Minus)) action = NNB_DEMOBUTTON_SLOWER;
            if (NNB_DemoKey(sc_Home)) goAll(0);
            if (NNB_DemoKey(sc_End)) goAll(all ? all : end);
            if (NNB_DemoKey(sc_Period) && !playing && goal < 0) go(NNB_DemoNow(p) + 1);
            if (NNB_DemoKey(sc_Comma) && !playing && goal < 0) go(NNB_DemoNow(p) - 1);
        }

        // ---- the mouse ----
        int const mouseX = xres > 0 ? scale(g_mouseAbs.x, xdim, xres) : 0, mouseY = yres > 0 ? scale(g_mouseAbs.y, ydim, yres) : 0;
        bool const pointing = !console && !hidden && appactive && g_mouseInsideWindow;
        if (mouseX != pointerX || mouseY != pointerY || (mouseReadHeldButtons() & 1))
            pointerX = mouseX, pointerY = mouseY, pointerMoved = now;
        bool const down = pointing && (mouseReadHeldButtons() & 1);
        int const px = mouseX, py = mouseY - (ydim - panel.height);
        if (!panel.dragging)
        {
            panel.over = -1;
            for (int i = 0; pointing && panel.scale && i <= NNB_DEMOBAR; i++)
                if (px >= panel.at[i].x && px < panel.at[i].x + panel.at[i].w && py >= panel.at[i].y && py < panel.at[i].y + panel.at[i].h)
                    panel.over = i;
        }
        if (down && !panel.held)
        {
            if (panel.over == NNB_DEMOBAR)
            {
                panel.dragging = true;
                wasPlaying = playing || ended;
                ended = false;
            }
            else if (panel.over >= 0)
                action = panel.over;
        }
        if (panel.dragging)
        {
            auto const &bar = panel.at[NNB_DEMOBAR];
            int32_t const want = (int32_t)((int64_t)(all ? all : end) * clamp(px - bar.x, 0, bar.w) / max(bar.w, 1));
            if (all)
                goAll(want);
            else if (want != NNB_DemoNow(p))
                go(want);
            playing = false;
            if (!down)
            {
                panel.dragging = false;
                playing = wasPlaying;
            }
        }
        panel.held = down;

        // ---- a test's steps ----
        if (testAt < test.size() && now >= testWait && goal < 0 && !shot)
        {
            std::string const &s = test[testAt];
            size_t const colon = s.find(':');
            std::string const what = s.substr(0, colon), arg = colon == std::string::npos ? "" : s.substr(colon + 1);
            bool done = true;
            if (what == "wait") testWait = now + atof(arg.c_str());
            else if (what == "seek") goAll((int32_t)(atof(arg.c_str()) * p->rate));
            else if (what == "speed") { for (int i = 0; i < (int)ARRAY_SIZE(speeds); i++) if (speeds[i] == atoi(arg.c_str())) speed = i; }
            else if (what == "pov") action = NNB_DEMOBUTTON_NEXTPOV;
            else if (what == "pause") action = NNB_DEMOBUTTON_PLAY;
            else if (what == "map") action = atoi(arg.c_str()) < 0 ? NNB_DEMOBUTTON_PREVMAP : NNB_DEMOBUTTON_NEXTMAP;
            else if (what == "save") action = NNB_DEMOBUTTON_SAVEMAP;
            else if (what == "hide") hidden = !hidden;
            else if (what == "shot") shot = true;
            else if (what == "click") action = atoi(arg.c_str());
            else if (what == "end") done = !live && NNB_DemoNow(p) >= end;
            else if (what == "exit") leave = true;
            else if (what == "quit") leave = quitAfter = true;
            if (done)
                testAt++;
        }

        switch (action)
        {
        case NNB_DEMOBUTTON_EXIT: leave = true; break;
        case NNB_DEMOBUTTON_PLAY:
            playing = !playing;
            if (playing && !live && NNB_DemoNow(p) >= end)
                go(0);
            break;
        case NNB_DEMOBUTTON_BACK: seekBy(-10); break;
        case NNB_DEMOBUTTON_ON: seekBy(10); break;
        case NNB_DEMOBUTTON_PREVMAP:
        {
            // The beginning of this level, or of the one before if this one has only just begun.
            int32_t const at = goal >= 0 ? goal : NNB_DemoNow(p), begin = p->parts[(size_t)levelNow].at;
            jumpTo = -1;
            if (p->feed && at <= 2 * p->rate && p->feed->goTo(p->feed->partNumber() - 1))
                break;
            go(at - begin > 2 * p->rate || !levelNow ? begin : p->parts[(size_t)levelNow - 1].at);
            break;
        }
        case NNB_DEMOBUTTON_NEXTMAP:
            jumpTo = -1;
            if (levelNow + 1 < (int)p->parts.size())
                go(p->parts[(size_t)levelNow + 1].at);
            else if (p->feed && !p->feed->goTo(p->feed->partNumber() + 1))
                go(end);
            break;
        case NNB_DEMOBUTTON_FASTER: changeSpeed(1); break;
        case NNB_DEMOBUTTON_SLOWER: changeSpeed(-1); break;
        case NNB_DEMOBUTTON_NEXTPOV:
        case NNB_DEMOBUTTON_PREVPOV:
        {
            nnb_demoplayer_t who[16];
            int const n = g.players(who, 16);
            int at = 0;
            for (int i = 0; i < n; i++)
                if (who[i].id == g.watched())
                    at = i;
            if (n > 0)
                g.watch(who[(at + (action == NNB_DEMOBUTTON_NEXTPOV ? 1 : n - 1)) % n].id);
            break;
        }
        case NNB_DEMOBUTTON_SAVEMAP:
            toast = NNB_DemoSaveMap(p->in, p->parts[(size_t)p->part]);
            toastUntil = now + 3000;
            g.say(("Demo: " + toast).c_str());
            break;
        }

        // ---- the world ----
        bool buffering = false;
        if (goal >= 0)
        {
            if (NNB_DemoSeek(p, g, goal, 24.0))
                goal = -1;
            else
                buffering = p->feed && !NNB_DemoHas(p->in, goal - p->parts[(size_t)p->part].at);
        }
        else if (playing && jumpTo < 0)        // (on the way to another part, this one stands still)
        {
            double pace = p->rate * speeds[speed] / 8000.0;
            if (following && speed == 3)
            {
                // Back to where a live stream should be watched, if a piece of it
                // came late: a little faster, or at once.
                int32_t const behind = end - NNB_DemoNow(p) - NNB_DEMOPLAY_BEHIND * p->rate;
                if (behind > 2 * NNB_DEMOPLAY_BEHIND * p->rate)
                    go(end);
                else if (behind > NNB_DEMOPLAY_BEHIND * p->rate / 2)
                    pace *= 1.1;
            }
            if (p->feed)
                p->feed->want(p->pos, (live ? NNB_DEMOPLAY_BEHIND : NNB_DEMOPLAY_AHEAD) * p->rate * max(speeds[speed] / 8, 1));
            part += dt * pace;
            double const until = now + 30.0;
            for (; goal < 0 && part >= 1.0 && p->error.empty(); part -= 1.0)
            {
                if (!NNB_DemoStep(p, g))
                {
                    part = 0;
                    if (!p->error.empty())
                        break;
                    if (p->part + 1 < (int)p->parts.size())
                        goal = p->parts[(size_t)p->part + 1].at;       // on into the next level
                    else if (p->feed && p->feed->next == nnb_demofeed_t::HERE)
                    {
                        // The same, of one on a web site.
                        p->feed = p->feed->goOn();
                        otherFeed(following);
                    }
                    else if (p->feed && (live || p->pos < p->parts[0].ticks || p->feed->next))
                        buffering = true;
                    else
                    {
                        playing = seen = false;
                        ended = true;
                        NNB_DemoPageState("ended", "");
                    }
                    break;
                }
                if (timerGetFractionalTicks() > until)
                {
                    part = 0;          // (this computer can not go faster than that)
                    break;
                }
            }
        }
        if (!p->error.empty())
        {
            if (!NNB_DemoPastDamage(p, g))
                break;
            goal = -1;
            part = 0;
        }
        if (jumpTo >= 0)
            buffering = true;
        if (!buffering)
            waiting = 0;
        else if (waiting <= 0)
            waiting = now;

        // ---- the picture ----
        if (p->level == -1)
        {
            NNB_HttpNap();             // (there is nothing to be seen yet)
            continue;
        }
        if (!engineFPSLimit())
            continue;
        // (Every picture is drawn whole: nothing the game draws to stay may be
        // repeated on top of the panel.)
        int const pages = numpages;
        numpages = 1;
        g.draw(goal >= 0 || buffering || p->pos >= p->in->ticks ? 65536 : (int32_t)(part * 65536));

        nnb_demoplayer_t who[16];
        int const n = g.players(who, 16);
        nnb_demoshow_t show;
        show.povColour = 0;
        for (int i = 0; i < n; i++)
            if (who[i].id == g.watched() || !i)
            {
                show.pov = who[i].name;
                show.povColour = NNB_DemoColour(who[i].r, who[i].g, who[i].b);
            }
        show.tick = all ? nowAll : goal >= 0 ? goal : NNB_DemoNow(p);
        show.ticks = all ? all : end;
        show.rate = p->rate;
        show.level = goal >= 0 ? NNB_DemoPartAt(p, goal) : p->part;
        show.levels = (int)p->parts.size();
        if (p->feed)
            show.first = p->feed->partNumber() - 1, show.levels = p->feed->parts();
        show.live = live;
        auto const &level = p->parts[(size_t)show.level];
        show.levelName = level.title.empty() ? level.file : level.title;
        show.canSave = false;
        for (auto const &e : p->in->files)
            show.canSave |= (e.flags & NNB_DEMOFILE_INSIDE) && NNB_DemoSameText(NNB_DemoBaseName(e.name.c_str()), NNB_DemoBaseName(level.file.c_str()));
        show.speed = speedNames[speed];
        show.playing = panel.dragging ? wasPlaying : playing;
        if (all)
            show.marks = starts, show.levels = (int)starts.size();
        else
            for (auto const &l : p->parts)
                show.marks.push_back(l.at);
        show.hint = now < toastUntil ? NNB_DemoUpper(toast) : waiting > 0 && now - waiting > 700 ? live && following ? "WAITING FOR THE MATCH TO GO ON" : "LOADING..." : "DRAG: SCRUB | TAB: HIDE | SPACE: PAUSE | K: POV | M: SAVE MAP | ESC";
        if (!hidden)
        {
            NNB_DemoPanelDraw(&panel, show);
            NNB_DemoPanelShow(&panel);
            if (pointing && !g_mousePointerTouch && now - pointerMoved < 3000)
                NNB_DemoPointer(&panel, mouseX, mouseY);
        }
        if (shot)
            videoCaptureScreen("demo0000.png", 0), shot = false;
        videoNextPage();
        numpages = pages;
        if (!seen && playing && goal < 0)
        {
            seen = true;
            NNB_DemoPageState("playing", "");
        }
    }

    NNB_DemoQuiet(p, g, false);
    g.hush();
    g_mousePointerWanted = pointerWanted;
    mouseLockToWindow(locked);
    KB_FlushKeyboardQueue();
    KB_ClearKeysDown();
    {
        char text[200];
        snprintf(text, sizeof(text), "Demo: %d ticks run, %d states taken, %d ticks did not start in the recorded world.", p->ran, p->loaded, p->differed);
        g.say(text);
    }
    if (!p->error.empty() && NNB_DemoOtherMods())
    {
        // It goes on with other mods: the program has to begin again with them.
        std::string const from = p->feed ? p->feed->url : p->in->path;
        close();
        g_nnbDemoMode = NNB_DEMOMODE_NONE;
        if (const char *const no = NNB_DemoAgain(from.c_str()))
            p->error = no;
        else
        {
            g.end();
            return nullptr;
        }
    }
    NNB_DemoPageState(p->error.empty() ? "exit" : "error", p->error.c_str());
    // (A program started to play a demo has nothing else to do.)
    if (quitAfter || (p->error.empty() && NNB_DemoStarted()))
        exit(0);
    g.end();
    g_nnbDemoMode = NNB_DEMOMODE_NONE;
    error = p->error;
    close();
    return error.empty() ? nullptr : error.c_str();
}

#endif // nnbdemo_h_
