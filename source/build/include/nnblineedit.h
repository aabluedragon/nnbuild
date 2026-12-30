// Single-line input shared by the console and each game's chat prompt.
// The games use single-byte bitmap fonts. Keep text terminated at every
// edit, even after a history recall or a paste that fills the entire line.
#pragma once

#include <string.h>

struct nnb_line_t
{
    char *buf;
    int limit, len, pos, anchor, start;

    void bind(char *storage, int capacity)
    {
        buf = storage;
        limit = capacity - 1;
        buf[limit] = 0;
        anchor = pos = len = (int)strlen(buf);
        start = 0;
    }

    int first() const { return anchor < pos ? anchor : pos; }
    int last() const { return anchor > pos ? anchor : pos; }
    bool selected() const { return pos != anchor; }

    void scroll(int columns)
    {
        if (columns < 1) columns = 1;
        if (start > len - columns) start = len > columns ? len - columns : 0;
        if (start > pos) start = pos;
        if (start + columns < pos) start = pos - columns;
    }

    void seek(int to, bool extend = false)
    {
        pos = to < 0 ? 0 : to > len ? len : to;
        if (!extend) anchor = pos;
    }

    void selectAll() { anchor = 0; pos = len; }

    void move(int direction, bool word, bool extend)
    {
        int to = pos;
        if (selected() && !extend && !word)
            to = direction < 0 ? first() : last();
        else if (!word)
            to += direction;
        else if (direction < 0)
        {
            while (to > 0 && buf[to-1] == ' ') --to;
            while (to > 0 && buf[to-1] != ' ') --to;
        }
        else
        {
            while (to < len && buf[to] != ' ') ++to;
            while (to < len && buf[to] == ' ') ++to;
        }
        seek(to, extend);
    }

    void removeSelection()
    {
        if (!selected()) return;
        int const a = first(), b = last();
        memmove(buf + a, buf + b, len - b + 1);
        len -= b - a;
        seek(a);
    }

    void erase(int direction, bool word = false)
    {
        if (!selected()) move(direction, word, true);
        removeSelection();
    }

    void insert(char ch, bool overwrite = false)
    {
        if (ch < 32 || ch > 126) return;
        if (selected()) removeSelection();
        else if (overwrite && pos < len)
        {
            buf[pos] = ch;
            seek(pos + 1);
            return;
        }
        if (len >= limit) return;
        memmove(buf + pos + 1, buf + pos, len - pos + 1);
        buf[pos] = ch;
        ++len;
        seek(pos + 1);
    }

    // Pasting must never execute commands or send messages. Accept only
    // the first line. An empty paste leaves the current selection intact.
    void paste(char const *text)
    {
        for (; text && *text && *text != '\n' && *text != '\r'; ++text)
        {
            if (len == limit && !selected()) break;
            insert(*text == '\t' ? ' ' : *text);
        }
    }

    void copy(char *out) const
    {
        int const n = last() - first();
        memcpy(out, buf + first(), n);
        out[n] = 0;
    }
};
