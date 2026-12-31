#pragma once

// Host-owned deathmatch rounds. The result is a snapshot, independent of
// the game's live slot table, prediction, save states and replayed ticks.
#include "nnbslots.h"
#include <stdint.h>

namespace nnbround
{
struct Limits
{
    int seconds = -1, frags = -1; // omitted: inherit a game-specific setting
    bool enabled() const { return seconds > 0 || frags > 0; }
    Limits withDefaults(int time, int score) const
    {
        return { seconds < 0 ? time : seconds, frags < 0 ? score : frags };
    }
};
extern Limits options;
// The original Duke new-game packet carries the frag setting in one byte.
constexpr int maxFrags = 255;
bool setLimit(bool time, char const *value);

struct Entry
{
    int score;
    char name[25];
};

struct Standings
{
    explicit Standings(bool teams = false) : teams(teams) {}
    void player(char const *name, int score);
    // Games that track one total per team must not count it once per member.
    void team(int id, int score, bool total, char const *name = nullptr);
    bool teams;
    int count = 0;
    Entry rows[NNB_MAX_SLOTS];
private:
    int ids[NNB_MAX_SLOTS];
};

constexpr int displayMs = 8000, podium = 3;
struct Result
{
    int count = 0, tied = 0;
    bool teams = false, byFrags = false;
    Entry rows[podium] = {};
    uint32_t started = 0;

    int left(uint32_t now) const
    {
        uint32_t const elapsed = now - started;
        return count && elapsed < displayMs ? displayMs - elapsed : 0;
    }
};

// All times are unsigned millisecond clock samples, including across wrap.
extern Result result;
// Keep sending neutral ticks during the countdown so chat, disconnects and
// the synchronized level switch still run through the normal network path.
inline bool intermission() { return result.count != 0; }
void reset();
bool update(uint32_t now, Limits limits, Standings &board, bool canAdvance = true); // true once, when the host should advance
struct ClockLayout
{
    int x, y, width, unit; // screen pixels
    int scoreTop;         // first clear row in the games' 320 x 200 HUD
};
struct Clock
{
    uint32_t left, total; // milliseconds, both zero for an untimed match
    int seconds() const { return (left + 999) / 1000; }
    ClockLayout layout(int screenWidth, int screenHeight) const;
};
Clock clockAt(uint32_t now);
bool probeDue(uint32_t now, uint32_t last);

// Optional prefix before the skin offer in a host's scoreboard probe.
// Either the match clock or the final standings. Never consumed from a player.
constexpr int maxWire = 8 + podium * (4 + sizeof(Entry::name));
int write(uint8_t *data, int room, uint32_t now, bool spectator = false);
int read(uint8_t const *data, int size, uint32_t now);
}
