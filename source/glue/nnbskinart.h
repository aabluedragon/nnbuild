#pragma once

// A portable, editable player sheet. Only the exported ART and palette
// participate in the game. No installed game data is needed to make one.
#include "nnbzip.h"
#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace nnbskinart {

enum {
    first = 1044, last = 1160, frames = last - first + 1,
    columns = 13, rows = 9, width = 48, height = 64,
    sheetWidth = columns * width, sheetHeight = rows * height,
    pixels = sheetWidth * sheetHeight, mask = 0xff00ff
};
static_assert(columns * rows == frames && sheetWidth % 4 == 0, "skin sheet layout");

struct Sheet
{
    // Tile-major, column-major, in the same order as Build ART.
    std::vector<uint32_t> rgb;

    Sheet() : rgb(pixels, mask) {}

    static int index(int x, int y)
    {
        int const cell = y / height * columns + x / width;
        return (cell * width + x % width) * height + y % height;
    }

    // A little articulated training suit. Facing runs from front to back,
    // with the other three angles supplied by the game's own mirroring.
    void draw(int tile)
    {
        bool const crouch = tile < 1064, fire = tile >= 1069 && tile <= 1073;
        bool const air = tile >= 1074 && tile <= 1093, swim = tile >= 1114 && tile < 1134;
        static int const aim[] = {0, 4, 1, 2, 3};
        int const side = fire ? aim[tile-1069] : (tile >= 1064 && tile < 1069) ? tile-1064 :
                         tile >= 1134 ? 0 : (tile - (crouch ? 1044 : air ? 1074 : swim ? 1114 : 1094)) / 4;
        int const stride[] = {0, 1, 0, -1};
        int const frame = (tile - (crouch ? 1044 : 1074)) & 3;
        int const move = fire || tile >= 1134 ? 0 : stride[frame];
        int const profile = 2 - std::abs(2-side);
        int const drop = crouch ? 16 : (move != 0 ? 2 : 0);
        int const y = drop + 21, cx = 24;
        enum : uint32_t { edge = 0x101828, shadow = 0x243450, steel = 0x496180, light = 0x9aacbc,
                          plate = 0xe87528, gold = 0xffb848, visor = 0x30dcc8, shine = 0xc0fff8 };
        auto box = [&](int x, int top, int w, int h, uint32_t color)
        {
            for (int i = std::max(x, 0); i < std::min(x+w, int(width)); ++i)
                for (int j = std::max(top, 0); j < std::min(top+h, int(height)); ++j)
                    rgb[((tile-first)*width + i)*height + j] = color;
        };
        auto panel = [&](int x, int top, int w, int h, uint32_t color)
        {
            box(x, top, w, h, edge);
            box(x+1, top+1, w-2, h-2, color);
            box(x+1, top+1, w-2, 1, color == plate ? gold : light);
        };
        if (tile >= 1134 || swim)
        {
            int const base = swim ? 40 : 63;
            panel(2, base-10, 21, 10, steel);
            panel(1, base-7 + move*3, 12, 7, shadow);
            panel(17, base-16, 20, 16, plate);
            panel(33, base-14, 14, 14, steel);
            panel(35, base-9, 12, 6, visor);
            panel(18, base-7, 12, 7, shadow);
            return;
        }

        for (int k : {-1, 1})
        {
            int const step = k * move;
            int const leg = cx + k * (6-profile) + step * profile * 2;
            int const foot = 64 - (step > 0 ? 5 : 0) - (air && k == (frame < 2 ? 1 : -1) ? 9 : 0);
            panel(leg-4, y+15, 9, foot-y-16, k < 0 ? shadow : steel);
            panel(leg-4+profile, foot-10, 8, 7, plate);
            panel(leg-5+profile, foot-5, 11, 5, shadow);
        }
        panel(cx-10+profile, y-2, 20-2*profile, 23, steel);
        panel(cx-10+profile, y, 20-2*profile, 11, plate);
        panel(cx-9+profile, y+14, 18-2*profile, 6, shadow);
        panel(cx-3+profile, y+14, 6, 6, light);
        box(cx-5+profile, y+4, 10-profile, 4, edge);
        box(cx-4+profile, y+5, 6, 2, side >= 3 ? gold : visor);
        for (int k : {-1, 1})
        {
            int const arm = cx + k*(11-2*profile);
            int const hand = (fire ? y+1 : y+14-k*move*5) - (air ? (frame < 2 ? 4 : 12) : 0);
            panel(arm-4, std::min(y, hand), 9, std::abs(hand-y)+7, shadow);
            panel(arm-5, y-2, 10, 10, plate);
            int const offset = fire ? 3*profile : -k * move * profile;
            panel(arm-4+offset, hand, 9, 8, steel);
            if (fire)
                panel(arm-3+offset, hand+1, 7, 6, edge);
        }
        panel(cx-9, y-18, 18, 18, steel);
        panel(cx-7, y-19, 14, 5, plate);
        if (side < 3)
        {
            panel(cx-8+profile*4, y-12, 16-profile*4, 8, edge);
            box(cx-6+profile*4, y-10, 12-profile*4, 3, visor);
            box(cx-4+profile*4, y-10, 2, 2, shine);
        }
        panel(cx-9+profile, y-6, 5, 5, shadow);
    }

    std::string bitmap() const
    {
        using namespace nnbzip;
        std::ostringstream out;
        put16(out, 0x4d42); put32(out, 54 + pixels*3); put32(out, 0); put32(out, 54);
        put32(out, 40); put32(out, sheetWidth); put32(out, sheetHeight);
        put16(out, 1); put16(out, 24); put32(out, 0); put32(out, pixels*3);
        for (int i = 0; i < 4; ++i)
            put32(out, 0);
        for (int y = sheetHeight-1; y >= 0; --y)
            for (int x = 0; x < sheetWidth; ++x)
            {
                auto const color = rgb[index(x, y)];
                put16(out, color); out.put(char(color >> 16));
            }
        return out.str();
    }

    // Editors can also save the RGB sheet top-down or with a fourth byte.
    // Avoid loading an arbitrary image or allocating from file dimensions.
    bool load(std::istream &in)
    {
        using namespace nnbzip;
        uint8_t h[54];
        if (!in.read((char *)h, sizeof(h)) || get16(h) != 0x4d42 || get32(h+14) < 40 ||
            get32(h+18) != sheetWidth || get16(h+26) != 1 || get32(h+30) ||
            get32(h+10) < 14 || get32(h+14) > get32(h+10)-14 || get32(h+10) > 65536)
            return false;
        int32_t const rows = int32_t(get32(h+22));
        int const bits = get16(h+28);
        if ((rows != sheetHeight && rows != -sheetHeight) || (bits != 24 && bits != 32))
            return false;
        int const stride = bits/8;
        in.seekg(get32(h+10));
        for (int line = 0; line < sheetHeight; ++line)
        {
            int const y = rows > 0 ? sheetHeight-1-line : line;
            uint8_t row[sheetWidth*4];
            if (!in.read((char *)row, sheetWidth*stride))
                return false;
            for (int x = 0; x < sheetWidth; ++x)
                rgb[index(x, y)] = get16(row+x*stride) | (uint32_t(row[x*stride+2]) << 16);
        }
        return true;
    }

    bool compile(std::string &art, std::string &palette) const
    {
        using namespace nnbzip;
        std::ostringstream out;
        put32(out, 1); put32(out, frames); put32(out, first); put32(out, last);
        for (int i = 0; i < frames; ++i)
            put16(out, width);
        for (int i = 0; i < frames; ++i)
            put16(out, height);
        for (int i = 0; i < frames; ++i)
            put32(out, 0);
        // Keep artist colors exact at Build's six-bit DAC precision.
        std::vector<int16_t> lookup(64*64*64, -1);
        palette.assign(768, 0);
        int count = 0;
        for (uint32_t color : rgb)
        {
            if (color == mask)
            {
                out.put(char(255));
                continue;
            }
            int const r = color >> 18, g = (color >> 10) & 63, b = (color >> 2) & 63;
            int16_t &slot = lookup[(r*64 + g)*64 + b];
            if (slot < 0)
            {
                if (count == 255)
                    return false;
                slot = count++;
                palette[slot*3] = char(r);
                palette[slot*3+1] = char(g);
                palette[slot*3+2] = char(b);
            }
            out.put(char(slot));
        }
        art = out.str();
        return count != 0;
    }
};

} // namespace nnbskinart
