#pragma once

#include <cstring>

// The compact frag list uses the rightmost 61 of 320 virtual units.
constexpr int NNB_FRAG_MARGIN = 64;

// A pickup and the weapon it selects can have different quote numbers,
// colours and punctuation. Keep word boundaries and any ammo counts.
static inline bool NNB_SameHudNotice(char const *a, char const *b)
{
    auto next = [](char const *&p) {
        while (*p == '^' && p[1] >= '0' && p[1] <= '9')
        {
            p += 2;
            if (*p >= '0' && *p <= '9')
                ++p;
        }
        if (*p == '!' && !p[1])
            ++p;
        unsigned char const c = *p++;
        return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : int(c);
    };
    for (int n = 0;; ++n)
    {
        int const c = next(a);
        if (c != next(b))
            return false;
        if (!c)
            return n > 0;
    }
}

// Return one line and advance the source. Measure with the game's own font,
// prefer whole words, and always consume a character for unbroken names.
// Only the drawing copy is split. Console history retains the original.
template <size_t N, typename Measure>
static inline char const *NNB_HudLine(char (&line)[N], char const *text, int width, Measure measure)
{
    static_assert(N >= 2, "one glyph and terminator");
    int n = 0;
    while (n < int(N) - 1 && text[n] && text[n] != '\n')
        ++n;
    memcpy(line, text, n);
    line[n] = 0;
    if (n > 1 && measure(line) > width)
    {
        int lo = 1, hi = n;
        while (lo + 1 < hi)
        {
            int const mid = (lo + hi) / 2;
            line[mid] = 0;
            if (measure(line) <= width)
                lo = mid;
            else
                hi = mid;
            line[mid] = text[mid];
        }
        n = lo;
        if (text[n] != ' ')
            for (int i = n - 1; i > 0; --i)
                if (line[i] == ' ')
                {
                    n = i;
                    break;
                }
        line[n] = 0;
    }
    text += n;
    while (*text == ' ')
        ++text;
    return *text == '\n' ? text + 1 : text;
}
