#pragma once

// A simulation sample on a moving sector. Use the same two wall vertices
// to put it in the car the renderer is actually drawing. Two equal indices
// (including a zero-initialized sample) mean no train. A -1 farId denotes
// a car which only translates.
struct nnb_carframe_t
{
    int16_t wallId, farId;
    vec2_t start, edge;

    bool valid() const { return wallId != farId && (unsigned)wallId < (unsigned)numwalls; }

    void place(vec3_t &pos, fix16_t *ang = nullptr) const
    {
        if (!valid())
            return;
        auto const &a = wall[wallId];
        if ((unsigned)farId < (unsigned)numwalls)
        {
            double const u = (double)wall[farId].x - a.x, v = (double)wall[farId].y - a.y;
            if ((edge.x || edge.y) && (u != edge.x || v != edge.y))
            {
                // Use the rendered chord, including the slight shortening
                // from linear interpolation in a bend. Positions are local
                // to the car, so a held turn still responds immediately.
                double const denom = (double)edge.x * edge.x + (double)edge.y * edge.y;
                double const c = (edge.x * u + edge.y * v) / denom;
                double const s = (edge.x * v - edge.y * u) / denom;
                double const x = (double)pos.x - start.x, y = (double)pos.y - start.y;
                pos.x = a.x + (int32_t)round(c * x - s * y);
                pos.y = a.y + (int32_t)round(s * x + c * y);
                if (ang)
                    *ang += (int32_t)round(atan2(s, c) * (1024. * 65536. / M_PI));
                return;
            }
        }
        pos.x += a.x - start.x;
        pos.y += a.y - start.y;
    }

    void placeSprite(tspritetype &t) const
    {
        if (!valid())
            return;
        fix16_t ang = (t.ang & 2047) << 16;
        place(t.xyz, &ang);
        t.ang = (ang >> 16) & 2047;
    }
};
