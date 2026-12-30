// c++ -std=c++14 -Isource/build/include tests/statestream/lineedit.cpp -o /tmp/nnb-edit && /tmp/nnb-edit
#include "nnblineedit.h"
#include <cassert>

int main()
{
    char buf[16] = "one  two three";
    char clip[sizeof(buf)];
    nnb_line_t line{};
    line.bind(buf, sizeof(buf));
    line.move(-1, true, false);
    assert(line.pos == 9 && !line.selected());
    line.move(-1, true, true);
    line.copy(clip);
    assert(!strcmp(clip, "two "));
    line.move(1, false, false);
    assert(!line.selected() && line.pos == 9);
    line.move(-1, true, true);
    line.move(-1, true, true);
    line.move(1, true, true);
    line.removeSelection();
    assert(!strcmp(buf, "one  three"));
    line.paste(clip);
    assert(!strcmp(buf, "one  two three"));
    line.seek(5);
    line.seek(7, true);
    line.copy(clip);
    assert(!strcmp(clip, "tw"));
    line.insert('T', true);
    assert(!strcmp(buf, "one  To three"));
    line.insert('W', true);
    assert(!strcmp(buf, "one  TW three"));
    line.erase(-1, true);
    line.erase(1, true);
    assert(!strcmp(buf, "one  three"));
    line.selectAll();
    line.paste("\nignored");
    assert(line.selected() && !strcmp(buf, "one  three"));
    line.paste("echo\tOK\r\nquit");
    assert(!strcmp(buf, "echo OK") && !line.selected());
    line.paste("0123456789");
    line.insert('!', true);
    assert(!strcmp(buf, "echo OK01234567"));
    assert(line.len == 15 && line.pos == 15);
    line.scroll(5);
    assert(line.start == 10);
    line.seek(0);
    line.scroll(5);
    assert(line.start == 0);
    line.erase(-1);
    assert(line.pos == 0 && line.len == 15);
    line.selectAll();
    line.paste("map");
    assert(line.pos == 3 && !strcmp(buf, "map"));
    line.seek(0);
    line.erase(1, true);
    assert(!*buf && line.len == 0);
}
