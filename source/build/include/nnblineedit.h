// Text editing shared by the console and each game's chat prompt.
// The games use single-byte bitmap fonts. Keep text terminated at every
// edit, even after a history recall or a paste that fills the entire line.
#pragma once

#include <string.h>

struct nnb_line_t
{
    char *buf;
    int limit, len, pos, anchor, start, preferredColumn;

    void bind(char *storage, int capacity)
    {
        buf = storage;
        limit = capacity - 1;
        buf[limit] = 0;
        anchor = pos = len = (int)strlen(buf);
        start = 0;
        preferredColumn = -1;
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
        preferredColumn = -1;
    }

    void selectAll() { anchor = 0; seek(len, true); }

    void move(int direction, bool word, bool extend)
    {
        int to = pos;
        if (selected() && !extend && !word)
            to = direction < 0 ? first() : last();
        else if (!word)
            to += direction;
        else if (direction < 0)
        {
            while (to > 0 && buf[to-1] <= ' ') --to;
            while (to > 0 && buf[to-1] > ' ') --to;
        }
        else
        {
            while (to < len && buf[to] > ' ') ++to;
            while (to < len && buf[to] <= ' ') ++to;
        }
        seek(to, extend);
    }

    // A soft wrap never edits the message. Keep the break's byte offset
    // so the caret, selection and clipboard agree even on empty rows.
    struct row_t { int first, end, next; };
    row_t row(int first, int columns) const
    {
        int end = first;
        if (columns < 1) columns = 1;
        while (end < len && buf[end] != '\n' && end-first < columns) ++end;
        if (end == len || buf[end] == '\n') return { first, end, end+1 };
        for (int i = end; i > first; --i)
            if (buf[i] == ' ') return { first, i, i+1 };
        return { first, end, end };
    }

    // Chat scrolls by rows, the console by characters. The two editors
    // have independent start offsets.
    struct window_t { int first, count; bool above, below; };
    window_t window(int columns, int rows)
    {
        int count = 0, current = 0;
        for (int i = 0; i <= len; i = row(i, columns).next)
        {
            if (i <= pos) current = count;
            ++count;
        }
        if (rows > count) rows = count;
        if (rows < 1) rows = 1;
        if (start > count - rows) start = count - rows;
        if (start > current) start = current;
        if (start + rows <= current) start = current + 1 - rows;
        int first = 0;
        for (int i = 0; i < start; ++i) first = row(first, columns).next;
        return { first, rows, start > 0, start + rows < count };
    }

    void moveRow(int direction, int columns, bool extend)
    {
        row_t here = row(0, columns), previous = here;
        while (pos >= here.next)
        {
            previous = here;
            here = row(here.next, columns);
        }
        if (direction < 0 ? !here.first : here.next > len) return;
        row_t const dest = direction < 0 ? previous : row(here.next, columns);
        int const column = preferredColumn < 0 ? pos - here.first : preferredColumn;
        seek(dest.first + column < dest.next ? dest.first + column : dest.next - 1, extend);
        preferredColumn = column;
    }

    void lineEdge(bool end, bool extend)
    {
        int to = pos;
        if (end)
            while (to < len && buf[to] != '\n') ++to;
        else
            while (to > 0 && buf[to-1] != '\n') --to;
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

private:
    void put(char ch, bool overwrite)
    {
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

public:
    void insert(char ch, bool overwrite = false)
    {
        if (ch >= 32 && ch <= 126) put(ch, overwrite);
    }

    void insertBreak() { put('\n', false); }

    // In chat, paste line breaks as data. The console takes only the
    // first line. Neither path synthesizes an Enter key.
    void paste(char const *text, bool multiline = false)
    {
        for (; text && *text; ++text)
        {
            if (len == limit && !selected()) break;
            if (*text == '\r' || *text == '\n')
            {
                if (!multiline) break;
                if (*text == '\r' && text[1] == '\n') ++text;
                insertBreak();
            }
            else insert(*text == '\t' ? ' ' : *text);
        }
    }

    void copy(char *out) const
    {
        int const n = last() - first();
        memcpy(out, buf + first(), n);
        out[n] = 0;
    }
};
