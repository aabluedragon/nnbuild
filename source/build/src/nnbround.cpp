#include "../../glue/nnbround.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace nnbround
{
Limits options;
Result result;
static uint32_t start, duration;
static bool running, advancing, firstProbe, clockProbe;

bool setLimit(bool time, char const *value)
{
    if (!value || *value < '0' || *value > '9') return false;
    int amount = 0;
    while (*value >= '0' && *value <= '9')
    {
        amount = amount * 10 + (*value++ - '0');
        if (amount > 86400) return false;
    }
    if (time)
    {
        if (*value && value[1]) return false;
        if (!*value || *value == 'm' || *value == 'M')
        {
            if (amount > 1440) return false;
            amount *= 60;
        }
        else if (*value != 's' && *value != 'S') return false;
        options.seconds = amount;
    }
    else
    {
        if (*value || amount > maxFrags) return false;
        options.frags = amount;
    }
    return true;
}

static void label(char *out, char const *name)
{
    int n = 0;
    for (auto p = name; p && *p && n < int(sizeof(Entry::name)) - 1; ++p)
    {
        if (*p == '^' && p[1] >= '0' && p[1] <= '9')
        {
            ++p;
            if (p[1] >= '0' && p[1] <= '9') ++p;
            continue;
        }
        if (*p >= ' ' && *p <= '~' && (n || *p != ' ')) out[n++] = *p;
    }
    while (n && out[n-1] == ' ') --n;
    out[n] = 0;
    if (!n) std::strcpy(out, "Player");
}

void Standings::player(char const *name, int score)
{
    if (count == NNB_MAX_SLOTS) return;
    auto &entry = rows[count++];
    entry.score = score;
    label(entry.name, name);
}

void Standings::team(int id, int score, bool total, char const *name)
{
    for (int i = 0; i < count; ++i)
        if (ids[i] == id)
        {
            if (!total) rows[i].score += score;
            return;
        }
    if (count == NNB_MAX_SLOTS) return;
    ids[count] = id;
    char title[sizeof(Entry::name)];
    if (name && *name) std::snprintf(title, sizeof(title), "%s Team", name);
    else std::snprintf(title, sizeof(title), "Team %d", id + 1);
    player(title, score);
}

void reset()
{
    result = {};
    duration = 0;
    running = advancing = firstProbe = clockProbe = false;
}

Clock clockAt(uint32_t now)
{
    if (!duration || intermission()) return {};
    uint32_t const elapsed = now - start;
    return {elapsed >= duration ? 0u : duration - elapsed, duration};
}

ClockLayout Clock::layout(int w, int h) const
{
    if (!left || w < 200 || h < 120) return {};
    int const unit = std::max(1, std::min(w / 300, (h + 100) / 290));
    // The compact roster ends one HUD unit from the right and spans 60
    // units at a corrected 4:3 aspect. Allow room for hours on long rounds.
    int const hours = seconds() / 3600;
    int const digits = hours >= 10 ? 8 : hours ? 7 : 5;
    int const width = std::max((19 + 8 * digits) * unit, std::min(w / 3, h / 4));
    int const x = w - std::max(1, std::min(h / 240, w / 300)) - width;
    // Top margin, 12-unit panel, progress line and a gap before the names.
    return {x, unit, width, unit, (15 * unit * 200 + h - 1) / h};
}

static void report(char const *source)
{
    auto const &r = result;
    std::printf("Round: %s %s limit, %s%s (%d), %d at the top.\n", source,
                r.byFrags ? "frag" : "time", r.tied > 1 ? "tie including " : "winner ",
                r.rows[0].name, r.rows[0].score, r.tied);
    std::fflush(stdout);
}

bool update(uint32_t now, Limits limits, Standings &board, bool canAdvance)
{
    if (result.count)
    {
        if (advancing || !canAdvance || result.left(now)) return false;
        advancing = true;
        return true;
    }
    if (!limits.enabled() || !board.count)
    {
        running = false;  // Empty dedicated servers wait for the first player.
        duration = 0;
        clockProbe = false;
        return false;
    }
    if (!running)
    {
        start = now;
        running = true;
        firstProbe = limits.seconds > 0;
        if (limits.seconds > 0)
        {
            std::printf("Match clock started at %02d:%02d (%d seconds).\n",
                        limits.seconds / 60, limits.seconds % 60, limits.seconds);
            std::fflush(stdout);
        }
    }
    duration = limits.seconds > 0 ? 1000u * limits.seconds : 0;
    bool byFrags = false;
    if (limits.frags > 0)
        for (int i = 0; i < board.count; ++i)
            byFrags |= board.rows[i].score >= limits.frags;
    if (!byFrags && (!duration || clockAt(now).left)) return false;

    // Stable ordering for presentation only. Equal scores share first place.
    for (int i = 1; i < board.count; ++i)
        for (int j = i; j && board.rows[j].score > board.rows[j-1].score; --j)
            std::swap(board.rows[j], board.rows[j-1]);
    result.started = now;
    firstProbe = true;
    result.teams = board.teams;
    result.byFrags = byFrags;
    result.count = std::min(podium, board.count);
    std::copy_n(board.rows, result.count, result.rows);
    while (result.tied < board.count && board.rows[result.tied].score == result.rows[0].score)
        ++result.tied;
    report("host");
    return false;
}

bool probeDue(uint32_t now, uint32_t last)
{
    // Do not wait for the next one-second ping to show a winner.
    bool const send = firstProbe || !last || now - last >= 1000;
    firstProbe = false;
    // Older clients expect an exact-length skin roster after the pings.
    // Keep every other roster in that format on timed servers.
    if (send) clockProbe = duration && !clockProbe;
    return send;
}

static constexpr int clockSize = 11;

int write(uint8_t *data, int room, uint32_t now, bool spectator)
{
    if (!intermission() && (clockProbe || spectator) && room >= clockSize)
    {
        auto const clock = clockAt(now);
        if (!clock.left) return 0;
        data[0] = 'R'; data[1] = 'T'; data[2] = 1;
        for (int b = 0; b < 4; ++b)
        {
            data[3+b] = uint8_t(clock.total >> (8*b));
            data[7+b] = uint8_t(clock.left >> (8*b));
        }
        return clockSize;
    }
    int const left = result.left(now);
    if (!left || room < maxWire) return 0;
    data[0] = 'R'; data[1] = 'D'; data[2] = 1;
    data[3] = result.teams | (result.byFrags << 1);
    data[4] = result.count; data[5] = result.tied;
    data[6] = uint8_t(left); data[7] = uint8_t(left >> 8);
    int n = 8;
    for (int i = 0; i < result.count; ++i)
    {
        auto const &entry = result.rows[i];
        for (int b = 0; b < 4; ++b) data[n++] = uint8_t(uint32_t(entry.score) >> (8*b));
        size_t const size = std::strlen(entry.name) + 1;
        std::memcpy(data+n, entry.name, size);
        n += int(size);
    }
    return n;
}

int read(uint8_t const *data, int size, uint32_t now)
{
    if (size >= clockSize && data[0] == 'R' && data[1] == 'T' && data[2] == 1)
    {
        uint32_t total = 0, left = 0;
        for (int b = 0; b < 4; ++b)
        {
            total |= uint32_t(data[3+b]) << (8*b);
            left |= uint32_t(data[7+b]) << (8*b);
        }
        if (!left || left > total || total > 86400000 || total % 1000) return 0;
        // The two machines' clocks have different origins. Anchor to the
        // host's elapsed time and never rewind for a late or repeated probe.
        if (!intermission() && (!duration || left < clockAt(now).left))
        {
            start = now - (total - left);
            duration = total;
        }
        return clockSize;
    }
    if (size < 8 || data[0] != 'R' || data[1] != 'D' || data[2] != 1 || data[3] > 3) return 0;
    Result next;
    next.teams = data[3] & 1;
    next.byFrags = data[3] & 2;
    next.count = data[4]; next.tied = data[5];
    int const left = data[6] | (data[7] << 8);
    if (!left || left > displayMs || !next.count || next.count > podium ||
        !next.tied || next.tied > NNB_MAX_SLOTS) return 0;
    int n = 8;
    for (int i = 0; i < next.count; ++i)
    {
        if (n + 4 >= size) return 0;
        uint32_t score = 0;
        for (int b = 0; b < 4; ++b) score |= uint32_t(data[n++]) << (8*b);
        auto &entry = next.rows[i];
        entry.score = int32_t(score);
        if (i && (entry.score > next.rows[i-1].score ||
                  (entry.score == next.rows[0].score) != (i < next.tied))) return 0;
        auto const end = std::memchr(data+n, 0, std::min(size_t(size-n), sizeof(entry.name)));
        if (!end) return 0;
        label(entry.name, (char const *)(data+n));
        n = int((uint8_t const *)end - data) + 1;
    }
    // A delayed probe can shorten the countdown, never restart it.
    next.started = now - (displayMs - left);
    if (!result.count || left < result.left(now))
    {
        bool const first = !result.count;
        result = next;
        if (first) report("client");
    }
    return n;
}
}
