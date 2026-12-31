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

    // Chat accepts line breaks explicitly. Clipboard text may originate
    // on either platform, and a pasted line never submits the draft.
    line.paste("abcd\r\nx\rwxyz\n", true);
    assert(!strcmp(buf, "abcd\nx\nwxyz\n"));
    auto view = line.window(5, 3);
    assert(view.first == 5 && view.count == 3 && view.above && !view.below);
    line.moveRow(-1, 5, false);
    line.lineEdge(true, false);
    assert(line.pos == 11);
    line.moveRow(-1, 5, true);
    assert(line.pos == 6);
    line.moveRow(-1, 5, true);
    assert(line.pos == 4); // original column survives the short middle line
    line.copy(clip);
    assert(!strcmp(clip, "\nx\nwxyz"));
    view = line.window(5, 3);
    assert(view.first == 0 && !view.above && view.below);
    line.moveRow(1, 5, false);
    line.lineEdge(false, false);
    assert(!line.selected() && line.pos == 5);
    line.erase(-1);
    assert(!strcmp(buf, "abcdx\nwxyz\n"));
    line.move(1, true, false);
    assert(line.pos == 6);
    line.insertBreak();
    assert(!strcmp(buf, "abcdx\n\nwxyz\n"));
    line.move(-1, true, false);
    assert(line.pos == 0);

    // A soft wrap must not change the packet or the clipboard selection.
    line.selectAll();
    line.paste("one two three", true);
    auto row = line.row(0, 5);
    assert(row.end == 3 && row.next == 4);
    line.moveRow(-1, 5, false);
    assert(line.pos == 7);
    line.moveRow(1, 5, false);
    assert(line.pos == 13);
    line.selectAll();
    line.copy(clip);
    assert(!strcmp(clip, "one two three"));
    line.paste("abcdefghij\r\n0123456789", true);
    assert(!strcmp(buf, "abcdefghij\n0123"));
    line.insertBreak();
    assert(line.len == 15 && line.pos == 15 && !buf[15]);
    row = line.row(0, 5);
    assert(row.next == 5 && row.end == row.next);
    line.seek(5);
    line.moveRow(-1, 5, false);
    assert(line.pos == 0);
    line.moveRow(1, 5, false);
    assert(line.pos == 5);
    line.selectAll();
    line.insertBreak();
    view = line.window(1, 4);
    assert(!strcmp(buf, "\n") && view.first == 0 && view.count == 2);
}
