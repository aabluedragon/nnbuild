// A demo that is not a file on this computer but on a web site, watched while it
// is downloaded - and, if the match is being played now, while it grows; and the
// maps and mods a demo needs. (build/src/nnbdemofeed.cpp and nnbdemofiles.cpp;
// the same code in the programs and in a web page.)
//
// The address is that of the .dmo file, and any web server will do that can give
// a part of a file (a "Range" request):
//
//   - The file is read from its beginning on, and plays as soon as its first
//     state is here. Beside that its last bytes are read. They say how long it
//     is and where its states are, so any later moment can be gone to without
//     what lies in between.
//   - If it does not end as a finished demo does, the match is still being
//     played. The last TICK says where the state before it is; from there it is
//     read to its end, and what is added to it since is asked for every second.
//     (NNB_DemoLive*, nnbdemolive.h, writes such a file on a web server.)
//   - A server may also send a demo as one answer that has no end (and no
//     "Content-Length"): the demo, what is added to it as it comes, and behind
//     its end the demo of the next map. Whoever comes late need not be sent all of
//     the first one: its beginning, the last whole state, and everything from the
//     last INDX on will do. (tests/demo/server.py: /stream/.)
//   - A finished demo can say that the match goes on in another one, with the
//     next map. That is <next>. If the match is still being played there,
//     whoever opens the first one's address is taken to it at once.
//
// A file on this computer that is being recorded right now is watched in the same
// way (NNB_DemoGrows).
#pragma once
#ifndef nnbdemofeed_h_
#define nnbdemofeed_h_

#include "nnbdemofile.h"

struct nnb_demofeed_t
{
    nnb_demoread_t in;          // what is here of it
    std::string url;
    int32_t ticks = 0;          // how long it is, as far as is known
    int32_t from = 0;           // the first moment that can be gone to
    bool live = false;          // it is still being recorded
    enum { NONE, COMING, HERE };
    int next = NONE;            // the match goes on in another demo, and its beginning is here
    bool later = false;         // and that is the one to be watched
    bool again = false;         // the index of <in> was made again: what was remembered of it is of no use (the reader takes this back)
    std::string error;

    // Takes over what has come since.
    virtual void update(void) = 0;
    // Whether the moment <tick> can be gone to. Fetches what is missing for it
    // and for the <ahead> ticks behind it.
    virtual bool want(int32_t tick, int32_t ahead) = 0;
    // The feed of the demo it goes on in, when that is HERE; this one is deleted.
    virtual nnb_demofeed_t *goOn(void) = 0;
    // The same match's demo number <part> (from 1), of those there are known to be.
    // False: it can not be gone to. Once it has begun, NNB_DemoFeedUpdate returns its
    // feed.
    virtual bool goTo(int part) = 0;
    // Not to the one asked for with goTo after all: this one goes on.
    virtual void stay(void) = 0;
    // The part asked for with goTo that is being loaded, or 0.
    virtual int goingTo(void) const = 0;
    virtual int partNumber(void) const = 0;
    virtual int parts(void) const = 0;
    // How long each part of the match is (<ticks>[0] the first one), when that is
    // known of all of them: then the player shows the whole match on one
    // timeline. The other parts' lengths are read from their last bytes alone.
    virtual bool outline(std::vector<int32_t> &ticks) const = 0;
    // The beginning is here: what it was recorded with is known, and it can be
    // watched from some moment on.
    virtual bool begun(void) const = 0;
    virtual ~nnb_demofeed_t() {}
};

static inline bool NNB_DemoIsUrl(const char *path) { return path && (!strncmp(path, "https://", 8) || !strncmp(path, "http://", 7)); }

// Whether a file is being recorded right now.
bool NNB_DemoGrows(const char *path);

// The feed of an address, or of a file that grows: the one that is open already, or a new one. It stays
// open until NNB_DemoFeedClose.
nnb_demofeed_t *NNB_DemoFeedOpen(const char *url);
// Takes over what has come since. Returns the feed to go on with: another one if
// the match has gone on since.
nnb_demofeed_t *NNB_DemoFeedUpdate(nnb_demofeed_t *feed);
void NNB_DemoFeedClose(void);

// ---- the maps and mods ----

// Says what is being done to whoever waits: <got> of <all> bytes (-1: unknown).
// Returning false gives up.
typedef bool (*nnb_demotell_t)(const char *what, int64_t got, int64_t all);

struct nnb_demofiles_t
{
    std::vector<std::string> folders;  // to be searched by the game first
    std::vector<std::string> groups;   // mods to be loaded, in their order
    std::string missing;               // what could not be found, for the user; empty if all is here
};

// Gets the files a demo was recorded with, those that are not the game's own
// data. The small ones are in it. A bigger one is looked for by its MD5: where
// it was when this computer recorded with it, beside the demo and in <dirs>,
// among those downloaded before, and then in NukemNet's collection of maps and
// mods, from where it is downloaded.
void NNB_DemoGetFiles(nnb_demoread_t *in, const std::vector<std::string> &dirs, nnb_demotell_t tell, nnb_demofiles_t *out);
// Notes where a mod is that was recorded with.
void NNB_DemoNoteFile(const std::string &path, uint32_t size, const uint8_t *md5);

// Everything the program needs to know to start a game for a demo.
struct nnb_demostart_t
{
    std::string path;                  // a file or an address
    std::string game, rate;
    std::vector<std::string> args;     // options for the game
    std::string error;                 // it can not be played
};
// Takes an option about demos out of a command line: --record, --stream-demo,
// --stream-delay, and the demo to be watched, which goes to <play>. <net>: behind
// -net, whose own options may look like the short ones.
bool NNB_DemoOption(int argc, char const * const *argv, int *index, std::string *play, bool net);
// Whether a demo may give this option to the game, and whether it names a file.
bool NNB_DemoGameOption(const std::string &name, bool *isFile);
// The options about recording and streaming the program was started with: for
// one that takes its place (a server that changes its mods, a player who joins).
const std::vector<std::string> &NNB_DemoRestartArgs(void);
// A match that goes on in the program that takes this one's place: what its next
// demo has to know. The recorder fills it in when <goesOn> is set, and whoever
// starts the program gives it NNB_DemoCarryArg().
struct nnb_democarry_t
{
    bool goesOn = false;
    int part = 0, earlier = 0;         // of the last demo (0: none); ticks in all so far
    std::string match, first;
};
extern nnb_democarry_t g_nnbDemoCarry;
std::string NNB_DemoCarryArg(void);
// Whether what NNB_DemoEnter found missing are mods, which a running game can not
// load. NNB_DemoAgain then starts the program again for that demo (the web page
// is loaded again). Returns why it could not.
bool NNB_DemoOtherMods(void);
const char *NNB_DemoAgain(const char *path);
// Plays a demo chosen while the program runs, however that has to be done. Set by
// the launcher, or by the game if it is alone.
extern const char *(*g_nnbDemoAsk)(const char *path);
// The console's commands for demos, in every game.
void NNB_DemoTestCommands(void);      // begins NNB_DEMORECCMD, the console commands of a test
void NNB_DemoCommands(void);
// Whether the program was started to play a demo, and for nothing else.
bool NNB_DemoStarted(void);
// Tells the web page what has become of a demo: "loading" (a map
// or mod, with how far), "playing", "ended" (its last moment is seen), "exit",
// "error", or "recorded" with a file's name. (Nothing in the programs.)
void NNB_DemoPageState(const char *state, const char *text);
// A nnb_demotell_t that tells the page ("loading").
bool NNB_DemoPageTell(const char *what, int64_t got, int64_t all);
bool NNB_DemoPrepare(nnb_demostart_t *s, const std::vector<std::string> &dirs, nnb_demotell_t tell);
// Once the game runs: the same for another part of the match, or for a demo
// that fits the game as it runs. NULL, or why it can not be watched.
const char *NNB_DemoEnter(nnb_demoread_t *in);

#endif
