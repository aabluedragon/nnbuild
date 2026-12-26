// g++ -std=c++14 -Isource/glue tests/statestream/hudtext.cpp -o /tmp/hudtext && /tmp/hudtext
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include "nnbhudtext.h"

int main()
{
    auto width = [](const char *s) {
        int size = 0;
        for (; *s; ++s)
            size += *s == 'W' ? 3 : 1;
        return size;
    };
    char line[16];
    const char *original = "ab cd WWW\n  xy";
    auto next = NNB_HudLine(line, original, 7, width);
    assert(!strcmp(line, "ab cd"));
    next = NNB_HudLine(line, next, 7, width);
    assert(!strcmp(line, "WW"));
    next = NNB_HudLine(line, next, 7, width);
    assert(!strcmp(line, "W"));
    next = NNB_HudLine(line, next, 7, width);
    assert(!strcmp(line, "  xy") && !*next);
    assert(!strcmp(original, "ab cd WWW\n  xy"));

    // Long names, explicit blank lines, exact fits and narrow viewports.
    next = "WWWWW\n\nABC   DEF";
    for (int i = 0; i < 5; ++i)
    {
        next = NNB_HudLine(line, next, 1, width);
        assert(!strcmp(line, "W"));
    }
    next = NNB_HudLine(line, next, 3, width);
    assert(!line[0]);
    next = NNB_HudLine(line, next, 3, width);
    assert(!strcmp(line, "ABC") && !strcmp(next, "DEF"));
    char shortLine[3];
    next = NNB_HudLine(shortLine, next, 9, width);
    assert(!strcmp(shortLine, "DE") && !strcmp(next, "F"));
}
