#include "editortools.h"

#include <algorithm>
#include <cmath>

// Openings drawn on a wall's face. Build has no holes in walls, so the cut
// splits the wall where the shape's slices meet it and puts one sector strip
// behind each slice. A strip's floor and ceiling are planes that slope along
// the wall (heinum, measured from the strip's first wall, which runs through
// the wall's thickness), so the strips follow the shape's bottom and top.

namespace DukeEditor {
namespace {

constexpr double pi = 3.14159265358979323846;
constexpr double minimumSlice = 2.0;
constexpr int maximumHeinum = 32767;

struct Vec
{
    double x, y;
};

Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
Vec operator*(Vec a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
double cross(Vec a, Vec b) { return a.x * b.y - a.y * b.x; }
Vec vec(vec2_t p) { return {double(p.x), double(p.y)}; }
vec2_t point(Vec p) { return {int(std::lround(p.x)), int(std::lround(p.y))}; }
bool same(vec2_t a, vec2_t b) { return a.x == b.x && a.y == b.y; }

int64_t orient(vec2_t a, vec2_t b, vec2_t p)
{
    return (int64_t(b.x) - a.x) * (int64_t(p.y) - a.y) - (int64_t(b.y) - a.y) * (int64_t(p.x) - a.x);
}

double length(vec2_t a, vec2_t b) { return std::hypot(double(b.x) - a.x, double(b.y) - a.y); }

// The wall's line: u runs from its first vertex to its second, depth runs
// away from the wall's sector (Build loops keep their sector on the left in
// y-up terms, so outward is the right-hand normal).
struct Frame
{
    vec2_t a{}, b{};
    Vec origin{}, along{}, out{};
    double length = 0;

    Vec at(double u, double depth = 0) const { return origin + along * u + out * depth; }
    double u(Vec p) const { return dot(p - origin, along); }
    double depth(Vec p) const { return dot(p - origin, out); }
};

Frame frameOf(Board const &board, int wall)
{
    Frame f;
    f.a = board.walls[wall].xy;
    f.b = board.walls[board.walls[wall].point2].xy;
    f.origin = vec(f.a);
    f.length = length(f.a, f.b);
    if (f.length > 0)
    {
        f.along = (vec(f.b) - f.origin) * (1 / f.length);
        f.out = {f.along.y, -f.along.x};
    }
    return f;
}

int findWall(Board const &board, int sector, vec2_t from, vec2_t to)
{
    if (unsigned(sector) >= board.sectors.size())
        return -1;
    auto const &s = board.sectors[sector];
    for (int i = s.wallptr; i < s.wallptr + s.wallnum; ++i)
        if (same(board.walls[i].xy, from) && same(board.walls[board.walls[i].point2].xy, to))
            return i;
    return -1;
}

// Replace a wall with consecutive pieces. pieces[0] starts where the wall
// started and the last piece ends where it ended. Indexes above the wall move
// up; the pieces start unlinked.
void replaceWall(Board &board, int index, std::vector<uwalltypev7> pieces)
{
    int const extra = int(pieces.size()) - 1;
    int const owner = board.wallSector(index);
    if (extra < 0 || owner < 0)
        return;
    for (auto &w : board.walls)
    {
        if (w.point2 > index) w.point2 += extra;
        if (w.nextwall > index) w.nextwall += extra;
    }
    for (auto &s : board.sectors)
        if (s.wallptr > index)
            s.wallptr += extra;
    board.sectors[owner].wallnum += extra;
    int const end = board.walls[index].point2;
    board.walls.insert(board.walls.begin() + index + 1, extra, uwalltypev7{});
    for (int i = 0; i <= extra; ++i)
    {
        auto &w = board.walls[index + i];
        w = pieces[i];
        w.point2 = i < extra ? index + i + 1 : end;
        w.nextwall = w.nextsector = -1;
    }
}

void link(Board &board, int a, int b)
{
    board.walls[a].nextwall = b;
    board.walls[a].nextsector = board.wallSector(b);
    board.walls[b].nextwall = a;
    board.walls[b].nextsector = board.wallSector(a);
}

// A piece of a split wall keeps the original's texture running across it.
uwalltypev7 piece(uwalltypev7 const &original, double originalLength, vec2_t start, double from, double to)
{
    auto w = original;
    w.xy = start;
    double const texels = original.xrepeat * 8.0 / std::max(originalLength, 1.0);
    w.xrepeat = clamp(int(std::lround(original.xrepeat * (to - from) / std::max(originalLength, 1.0))), 1, 255);
    double const offset = (original.cstat & 8) ? (originalLength - to) * texels : from * texels;
    w.xpanning = uint8_t((original.xpanning + int(std::lround(offset))) & 255);
    return w;
}

// A new wall inside the cut, in the cut wall's material.
uwalltypev7 inner(uwalltypev7 const &material, vec2_t from, vec2_t to)
{
    uwalltypev7 w{};
    w.xy = from;
    w.picnum = material.picnum;
    w.overpicnum = material.overpicnum;
    w.shade = material.shade;
    w.pal = material.pal;
    w.cstat = material.cstat & (8 | 256);
    w.yrepeat = material.yrepeat ? material.yrepeat : 8;
    w.xrepeat = clamp(int(std::lround(length(from, to) * w.yrepeat / 1024)), 1, 255);
    w.nextwall = w.nextsector = -1;
    w.extra = -1;
    return w;
}

void makeSolid(uwalltypev7 &w)
{
    w.cstat &= ~(2 | 16 | 32);
    w.nextwall = w.nextsector = -1;
}

// Shift a wall's vertical panning so that, anchored at height to, its texture
// rows sit where they did when it was anchored at height from. The engine
// draws row (z - anchor) * yrepeat / 2048 + ypanning * rows / 256.
void keepRows(uwalltypev7 &w, int32_t from, int32_t to)
{
    if (from == to || unsigned(w.picnum) >= MAXTILES || tilesiz[w.picnum].y <= 0)
        return;
    int rows = 1;
    while (rows < tilesiz[w.picnum].y)
        rows <<= 1;
    double const texels = (double(to) - from) * w.yrepeat / 2048;
    w.ypanning = uint8_t(int(std::lround(w.ypanning + texels * 256 / rows)) & 255);
}

// A piece that becomes a window into the cut. Its upper and lower parts align
// to its own sector's ceiling (bit 4), which matches a solid wall aligned to
// that ceiling; for a floor-aligned wall, shift the panning to keep the rows.
void makeWindow(uwalltypev7 &w, usectortypev7 const &owner, bool floorAligned)
{
    w.cstat = (w.cstat & ~(1 | 2 | 16 | 32 | 64 | 128 | 512)) | 4;
    if (floorAligned)
        keepRows(w, owner.floorz, owner.ceilingz);
}

// Station values along the shape's edges between neighbours, for a station
// added where the room behind has a corner.
OpeningStation between(OpeningStation const &left, OpeningStation const &right, double u)
{
    double const t = (u - left.u) / std::max(right.u - left.u, 1e-9);
    double const top = left.topRight + (right.topLeft - left.topRight) * t;
    double const bottom = left.bottomRight + (right.bottomLeft - left.bottomRight) * t;
    return {u, top, top, bottom, bottom};
}

// About one slice per 32 units, keeping the outermost slices of a round edge
// at least four units wide and their slope within Build's heinum range (rise
// is the curve's height in z units over its half width).
int automaticSlices(double width, double rise)
{
    int count = clamp(int(std::lround(width / 32)), 6, 24);
    count += count & 1;
    double const half = width / 2;
    auto steep = [&](int n) {
        double const a = pi / n;
        return rise * std::sin(a) / (half * (1 - std::cos(a))) * 256 > maximumHeinum;
    };
    while (count > 4 && (half * (1 - std::cos(pi / count)) < 4 || steep(count)))
        count -= 2;
    return count;
}

struct Hit
{
    int wall = -1;
    double t = 0;
};

// The first wall a ray from the cut wall meets within the limit.
Hit cast(Board const &board, Vec origin, Vec direction, double limit, int skip)
{
    Hit best;
    best.t = limit;
    for (int i = 0; i < int(board.walls.size()); ++i)
    {
        if (i == skip)
            continue;
        Vec const p = vec(board.walls[i].xy), q = vec(board.walls[board.walls[i].point2].xy);
        Vec const edge = q - p;
        double const denominator = cross(direction, edge);
        if (std::abs(denominator) < 1e-9)
            continue;
        double const t = cross(p - origin, edge) / denominator;
        double const s = cross(p - origin, direction) / denominator;
        if (t >= -1e-6 && t <= best.t && s >= -1e-9 && s <= 1 + 1e-9)
        {
            best.wall = i;
            best.t = t;
        }
    }
    return best;
}

bool strictlyInside(std::array<vec2_t, 4> const &quad, vec2_t p)
{
    for (int i = 0; i < 4; ++i)
        if (orient(quad[i], quad[(i + 1) % 4], p) <= 0)
            return false;
    return true;
}

bool insideOrOn(std::array<vec2_t, 4> const &quad, vec2_t p)
{
    for (int i = 0; i < 4; ++i)
        if (orient(quad[i], quad[(i + 1) % 4], p) < 0)
            return false;
    return true;
}

bool properlyCross(vec2_t a, vec2_t b, vec2_t c, vec2_t d)
{
    auto const o1 = orient(a, b, c), o2 = orient(a, b, d), o3 = orient(c, d, a), o4 = orient(c, d, b);
    return ((o1 > 0 && o2 < 0) || (o1 < 0 && o2 > 0)) && ((o3 > 0 && o4 < 0) || (o3 < 0 && o4 > 0));
}

bool segmentsTouch(vec2_t a, vec2_t b, vec2_t c, vec2_t d)
{
    auto on = [](vec2_t p, vec2_t q, vec2_t r) {
        return orient(p, q, r) == 0 && r.x >= std::min(p.x, q.x) && r.x <= std::max(p.x, q.x) &&
               r.y >= std::min(p.y, q.y) && r.y <= std::max(p.y, q.y);
    };
    return properlyCross(a, b, c, d) || on(a, b, c) || on(a, b, d) || on(c, d, a) || on(c, d, b);
}

// A changed sector's loops stay simple near the cut: no wall that starts or
// ends at one of the cut's corners touches a wall it does not join, and no
// corner folds back on itself. Older quirks elsewhere in the sector are left
// alone.
bool simpleLoops(Board const &board, int sector, std::vector<vec2_t> const &corners)
{
    auto const &s = board.sectors[sector];
    int const first = s.wallptr, end = s.wallptr + s.wallnum;
    auto isCorner = [&](vec2_t p) {
        return std::find_if(corners.begin(), corners.end(), [&](vec2_t c) { return same(c, p); }) != corners.end();
    };
    for (int i = first; i < end; ++i)
    {
        auto const &w = board.walls[i];
        vec2_t const a = w.xy, b = board.walls[w.point2].xy, c = board.walls[board.walls[w.point2].point2].xy;
        bool const nearCorner = isCorner(a) || isCorner(b);
        if (isCorner(b) && orient(a, b, c) == 0 &&
            (int64_t(b.x - a.x) * (c.x - b.x) + int64_t(b.y - a.y) * (c.y - b.y)) < 0)
            return false;
        for (int j = first; j < end; ++j)
        {
            auto const &o = board.walls[j];
            if (j == i || j == w.point2 || o.point2 == i)
                continue;
            vec2_t const p = o.xy, q = board.walls[o.point2].xy;
            if ((nearCorner || isCorner(p) || isCorner(q)) && j > i && segmentsTouch(a, b, p, q))
                return false;
        }
    }
    return true;
}

} // namespace

const char *OpeningShapeName(OpeningShape shape)
{
    switch (shape)
    {
        case OpeningShape::Ellipse: return "ellipse";
        case OpeningShape::Arch: return "arch";
        case OpeningShape::Polygon: return "polygon";
        default: return "rectangle";
    }
}

bool OpeningProfile(Board const &board, WallOpening const &opening, std::vector<OpeningStation> &stations,
                    std::string &error)
{
    auto fail = [&](char const *message) { error = message; return false; };
    stations.clear();
    if (unsigned(opening.wall) >= board.walls.size())
        return fail("Choose an existing wall.");
    int const sector = board.wallSector(opening.wall);
    auto const frame = frameOf(board, opening.wall);
    if (sector < 0 || frame.length < 16)
        return fail("Choose a wall at least 16 units long.");
    auto floorBelow = [&](double u) {
        return double(board.floorAt(sector, point(frame.at(clamp(u, 0.0, frame.length)))));
    };

    if (opening.shape == OpeningShape::Polygon)
    {
        std::vector<Vec> corners;
        for (auto const &p : opening.points)
            if (corners.empty() || corners.back().x != p.x || corners.back().y != p.y)
                corners.push_back({double(p.x), double(p.y)});
        while (corners.size() > 1 && corners.front().x == corners.back().x && corners.front().y == corners.back().y)
            corners.pop_back();
        if (corners.size() < 3 || corners.size() > 256)
            return fail("Draw a polygon with 3 to 256 corners.");
        double low = corners[0].x, high = low;
        for (auto const &c : corners)
            low = std::min(low, c.x), high = std::max(high, c.x);
        double const floor = floorBelow((low + high) / 2);
        for (auto &c : corners)
            c.y = floor - c.y; // v above the floor to z
        std::vector<double> columns;
        for (auto const &c : corners)
            columns.push_back(c.x);
        std::sort(columns.begin(), columns.end());
        columns.erase(std::unique(columns.begin(), columns.end()), columns.end());
        if (columns.size() < 2)
            return fail("The polygon needs some width along the wall.");
        int const count = corners.size();
        for (size_t j = 0; j < columns.size(); ++j)
            stations.push_back({columns[j], 0, 0, 0, 0});
        for (size_t j = 0; j + 1 < columns.size(); ++j)
        {
            double const left = columns[j], right = columns[j + 1], middle = (left + right) / 2;
            int edges[2], found = 0;
            for (int i = 0; i < count; ++i)
            {
                auto const p = corners[i], q = corners[(i + 1) % count];
                if (std::min(p.x, q.x) < middle && std::max(p.x, q.x) > middle)
                {
                    if (found == 2)
                        return fail("The polygon must be one span at every point along the wall, with no overhangs.");
                    edges[found++] = i;
                }
            }
            if (found != 2)
                return fail("The polygon must be one span at every point along the wall, with no overhangs.");
            auto zAt = [&](int edge, double u) {
                auto const p = corners[edge], q = corners[(edge + 1) % count];
                return p.y + (q.y - p.y) * (u - p.x) / (q.x - p.x);
            };
            int const upper = zAt(edges[0], middle) < zAt(edges[1], middle) ? edges[0] : edges[1];
            int const lower = upper == edges[0] ? edges[1] : edges[0];
            stations[j].topRight = zAt(upper, left);
            stations[j].bottomRight = zAt(lower, left);
            stations[j + 1].topLeft = zAt(upper, right);
            stations[j + 1].bottomLeft = zAt(lower, right);
        }
        stations.front().topLeft = stations.front().topRight;
        stations.front().bottomLeft = stations.front().bottomRight;
        stations.back().topRight = stations.back().topLeft;
        stations.back().bottomRight = stations.back().bottomLeft;
        for (auto const &s : stations)
            if (s.topLeft > s.bottomLeft + 1e-6 || s.topRight > s.bottomRight + 1e-6)
                return fail("The polygon's edges cross. Draw a simple outline.");
    }
    else
    {
        if (opening.width < 8 || opening.height < 64)
            return fail("Draw a shape at least 8 units wide and 64 z units tall.");
        double const width = opening.width, left = opening.u, center = left + width / 2;
        double const bottom = floorBelow(center) - opening.v, top = bottom - opening.height;
        if (opening.shape == OpeningShape::Rectangle)
        {
            stations.push_back({left, top, top, bottom, bottom});
            stations.push_back({left + width, top, top, bottom, bottom});
        }
        else
        {
            // A round top rises half the width (16 z units per unit across).
            double const rise = opening.shape == OpeningShape::Ellipse ? opening.height / 2.0 :
                                std::min<double>(opening.height, width / 2 * 16);
            int const count = opening.slices > 0 ? clamp(opening.slices, 2, 64) : automaticSlices(width, rise);
            double const spring = opening.shape == OpeningShape::Ellipse ? (top + bottom) / 2 : top + rise;
            for (int k = 0; k <= count; ++k)
            {
                double const angle = pi * (1 - double(k) / count);
                double const s = (k == 0 || k == count) ? 0 : std::sin(angle);
                double const u = k == 0 ? left : k == count ? left + width : center + width / 2 * std::cos(angle);
                double const z = spring - rise * s;
                double const low = opening.shape == OpeningShape::Ellipse ? spring + rise * s : bottom;
                stations.push_back({u, z, z, low, low});
            }
        }
    }
    return true;
}

bool AddWallOpening(Board &board, WallOpening const &request, OpeningResult &result, std::string &error)
{
    auto fail = [&](std::string message) { error = std::move(message); return false; };
    if (unsigned(request.wall) >= board.walls.size())
        return fail("Choose an existing wall.");
    if (request.depth < 8 || request.depth > 4096)
        return fail("Use a depth from 8 to 4096 units.");
    std::vector<OpeningStation> stations;
    if (!OpeningProfile(board, request, stations, error))
        return false;

    Board next = board;
    int wall = request.wall, sector = next.wallSector(wall);
    auto const frame = frameOf(next, wall);
    double const lengthAlong = frame.length;
    if (stations.front().u < -0.5 || stations.back().u > lengthAlong + 0.5)
        return fail("The shape runs past the end of the wall. Keep it between the wall's corners.");
    stations.front().u = std::max(stations.front().u, 0.0);
    stations.back().u = std::min(stations.back().u, lengthAlong);
    if (stations.back().u - stations.front().u < 8)
        return fail("Draw a shape at least 8 units wide.");

    // The shape has to fit the wall's face between this side's floor and ceiling.
    for (auto const &s : stations)
    {
        auto const at = point(frame.at(s.u));
        double const floor = next.floorAt(sector, at), ceiling = next.ceilingAt(sector, at);
        if (std::min(s.topLeft, s.topRight) < ceiling - 1)
            return fail("The shape reaches above the ceiling. Keep it on the wall's face.");
        if (std::max(s.bottomLeft, s.bottomRight) > floor + 1)
            return fail("The shape reaches below the floor. Keep it on the wall's face.");
    }

    enum class Cut { Niche, Passage, Doorway, Carve } cut = Cut::Niche;
    auto const original = next.walls[wall];
    int beyond = -1;          // the room a portal cut is carved into
    double limit = request.depth;
    if (original.nextwall >= 0)
    {
        int const twin = original.nextwall, other = original.nextsector;
        if (unsigned(twin) >= next.walls.size() || next.walls[twin].nextwall != wall || other == sector ||
            next.wallSector(twin) != other || !same(next.walls[twin].xy, frame.b) ||
            !same(next.walls[next.walls[twin].point2].xy, frame.a))
            return fail("This portal's two sides do not match. Run Check map and repair it first.");

        // A four-wall sector with solid sides and a portal opposite is a
        // doorway through a thick wall. When it is no deeper than the depth,
        // the cut replaces it; otherwise the portal is carved into the room.
        auto const &room = next.sectors[other];
        int farWall = -1;
        bool doorway = room.wallnum == 4;
        for (int i = room.wallptr; doorway && i < room.wallptr + room.wallnum; ++i)
        {
            if (i == twin || next.walls[i].nextwall < 0)
                continue;
            if (farWall >= 0 || i == next.walls[twin].point2 || next.walls[i].point2 == twin)
                doorway = false;
            farWall = i;
        }
        double thickness = 0;
        if (doorway && farWall >= 0)
        {
            double const d1 = frame.depth(vec(next.walls[farWall].xy));
            double const d2 = frame.depth(vec(next.walls[next.walls[farWall].point2].xy));
            doorway = std::min(d1, d2) > 0 && next.walls[farWall].nextsector != sector;
            thickness = std::max(d1, d2);
        }
        if (doorway && farWall >= 0 && thickness <= request.depth + 0.5)
        {
            if (room.lotag || room.hitag)
                return fail("The doorway sector " + std::to_string(other) +
                            " behind this portal has tags. Clear them or cut from another wall.");
            for (int i = 0; i < int(next.sprites.size()); ++i)
                if (next.sprites[i].sectnum == other)
                    return fail("Sprite " + std::to_string(i) + " is in the doorway sector " + std::to_string(other) +
                                " behind this portal. Move it before cutting.");
            if (next.startSector == other)
                return fail("The player start is in the doorway behind this portal. Move it before cutting.");
            next.deleteSector(other);
            if (sector > other)
                --sector;
            wall = findWall(next, sector, frame.a, frame.b);
            if (wall < 0)
                return fail("The portal changed while removing its doorway.");
            makeSolid(next.walls[wall]);
            cut = Cut::Doorway;
            limit = thickness + 1;
        }
        else
        {
            cut = Cut::Carve;
            beyond = other;
        }
    }

    // Where each slice boundary meets the back of the cut.
    struct Back
    {
        bool hit = false, forced = false;
        int wall = -1;
        double t = 0;
        vec2_t at{};
    };
    std::vector<Back> backs;
    auto castAt = [&](double u, double inset) {
        Back back;
        auto const hit = cast(next, frame.at(u + inset), frame.out, limit, wall);
        back.hit = hit.wall >= 0;
        back.wall = hit.wall;
        back.t = hit.t;
        return back;
    };
    if (cut != Cut::Carve)
    {
        size_t hits = 0;
        for (size_t k = 0; k < stations.size(); ++k)
        {
            double const inset = k == 0 ? 0.5 : k + 1 == stations.size() ? -0.5 : 0;
            backs.push_back(castAt(stations[k].u, inset));
            hits += backs.back().hit;
            if (backs.back().hit && backs.back().t < 1)
                return fail("Sector " + std::to_string(next.wallSector(backs.back().wall)) +
                            " touches this wall with no space between them. Draw on a portal or a thicker wall.");
        }
        if (hits && hits != stations.size())
            return fail("Part of the opening meets the room behind the wall and part does not. "
                        "Move the opening or change the depth.");
        if (!hits && cut == Cut::Doorway)
            return fail("Could not find the room on the far side of the doorway.");
        if (hits && cut == Cut::Niche)
            cut = Cut::Passage;
    }

    if (cut == Cut::Passage || cut == Cut::Doorway)
    {
        // The room behind may have corners within the opening. Give each one
        // a slice boundary of its own so every strip ends on one straight wall.
        std::vector<vec2_t> handled;
        for (int guard = 0; guard < 512; ++guard)
        {
            bool added = false;
            for (size_t k = 0; k + 1 < stations.size() && !added; ++k)
            {
                auto const middle = castAt((stations[k].u + stations[k + 1].u) / 2, 0);
                if (!middle.hit)
                    return fail("The room behind the wall does not cover the whole opening.");
                auto const &w = next.walls[middle.wall];
                for (vec2_t corner : {w.xy, next.walls[w.point2].xy})
                {
                    if (std::find_if(handled.begin(), handled.end(), [&](vec2_t p) { return same(p, corner); }) != handled.end())
                        continue;
                    double const u = frame.u(vec(corner)), depth = frame.depth(vec(corner));
                    if (depth <= 0 || depth > limit + 1 || u <= stations.front().u - minimumSlice ||
                        u >= stations.back().u + minimumSlice)
                        continue;
                    handled.push_back(corner);
                    size_t nearest = 0;
                    for (size_t j = 1; j < stations.size(); ++j)
                        if (std::abs(stations[j].u - u) < std::abs(stations[nearest].u - u))
                            nearest = j;
                    if (std::abs(stations[nearest].u - u) < minimumSlice)
                    {
                        backs[nearest].forced = true;
                        backs[nearest].at = corner;
                    }
                    else if (u > stations.front().u && u < stations.back().u)
                    {
                        size_t j = 1;
                        while (stations[j].u < u)
                            ++j;
                        stations.insert(stations.begin() + j, between(stations[j - 1], stations[j], u));
                        Back back;
                        back.hit = back.forced = true;
                        back.at = corner;
                        backs.insert(backs.begin() + j, back);
                    }
                    else
                        continue;
                    added = true;
                    break;
                }
            }
            if (!added)
                break;
        }
    }

    int const count = int(stations.size()) - 1;
    if (next.sectors.size() + count > MAXSECTORSV7 || next.walls.size() + 7 * size_t(count) + 8 > MAXWALLSV7)
        return fail("The opening would exceed the classic map limits. Use fewer slices.");

    std::vector<vec2_t> front(count + 1), back(count + 1);
    double const depth = request.depth;
    for (int k = 0; k <= count; ++k)
    {
        double const u = stations[k].u;
        front[k] = u <= 0.5 ? frame.a : u >= lengthAlong - 0.5 ? frame.b : point(frame.at(u));
        if (cut == Cut::Niche || cut == Cut::Carve)
            back[k] = point(frame.at(u, depth));
        else if (backs[k].forced)
            back[k] = backs[k].at;
        else
            back[k] = point(frame.at(u, backs[k].t));
    }

    // Each strip is a convex quad, front edge on the wall, back edge behind it.
    std::vector<int> ignored{wall};
    if (cut == Cut::Carve)
        ignored.push_back(original.nextwall);
    std::vector<int> farWalls(count, -1), farSectors(count, beyond);
    if (cut == Cut::Passage || cut == Cut::Doorway)
        for (int k = 0; k < count; ++k)
        {
            auto const middle = castAt((stations[k].u + stations[k + 1].u) / 2, 0);
            if (!middle.hit)
                return fail("The room behind the wall does not cover the whole opening.");
            auto const &w = next.walls[middle.wall];
            Vec const p = vec(w.xy), q = vec(next.walls[w.point2].xy), edge = q - p;
            double const span = std::hypot(edge.x, edge.y);
            if (w.nextwall >= 0)
                return fail("The wall behind the opening is a portal into sector " + std::to_string(w.nextsector) +
                            ". Cut from a wall with solid space behind it.");
            if (dot(frame.out, {-edge.y, edge.x}) <= 0)
                return fail("Sectors overlap behind this wall. Run Check map first.");
            for (int j : {k, k + 1})
            {
                Vec const at = vec(back[j]);
                double const along = dot(at - p, edge) / (span * span);
                if (std::abs(cross(edge, at - p)) / span > 1.5 || along < -1 / span || along > 1 + 1 / span)
                    return fail("The wall behind the opening has a corner within it that is too close to a slice. "
                                "Move the opening a little.");
            }
            farWalls[k] = middle.wall;
            farSectors[k] = next.wallSector(middle.wall);
            ignored.push_back(middle.wall);
        }

    for (int k = 0; k < count; ++k)
    {
        std::array<vec2_t, 4> const quad{front[k], back[k], back[k + 1], front[k + 1]};
        for (int i = 0; i < 4; ++i)
            if (orient(quad[i], quad[(i + 1) % 4], quad[(i + 2) % 4]) <= 0)
                return fail("A slice is too thin to build. Use fewer slices or a wider opening.");
        if (length(front[k], front[k + 1]) < minimumSlice || length(back[k], back[k + 1]) < minimumSlice)
            return fail("A slice is too thin to build. Use fewer slices or a wider opening.");
        for (int i = 0; i < int(next.walls.size()); ++i)
        {
            if (std::find(ignored.begin(), ignored.end(), i) != ignored.end())
                continue;
            vec2_t const p = next.walls[i].xy, q = next.walls[next.walls[i].point2].xy;
            bool blocked = strictlyInside(quad, p);
            for (int e = 0; e < 4 && !blocked; ++e)
                blocked = properlyCross(quad[e], quad[(e + 1) % 4], p, q);
            if (blocked)
                return fail(cut == Cut::Carve ?
                    "The cut does not fit inside sector " + std::to_string(beyond) + ". Reduce the depth or move the opening." :
                    "The opening would run into sector " + std::to_string(next.wallSector(i)) +
                    ". Reduce the depth or move the opening.");
        }
        vec2_t const center{int((int64_t(quad[0].x) + quad[1].x + quad[2].x + quad[3].x) / 4),
                            int((int64_t(quad[0].y) + quad[1].y + quad[2].y + quad[3].y) / 4)};
        if (cut == Cut::Carve)
        {
            if (!next.containsPoint(beyond, center))
                return fail("The cut does not fit inside sector " + std::to_string(beyond) + ". Reduce the depth.");
            for (int i = 0; i < int(next.sprites.size()); ++i)
                if (next.sprites[i].sectnum == beyond && insideOrOn(quad, next.sprites[i].xy))
                    return fail("Sprite " + std::to_string(i) + " stands where the cut goes. Move it or reduce the depth.");
            if (next.startSector == beyond && insideOrOn(quad, {next.start.x, next.start.y}))
                return fail("The player start stands where the cut goes. Move it or reduce the depth.");
        }
        else
        {
            int const inside = next.sectorAt(center);
            if (inside >= 0)
                return fail("The opening would overlap sector " + std::to_string(inside) +
                            ". Reduce the depth or move the opening.");
        }
    }

    // Split the walls. Pieces are built from the records as they are now and
    // applied from the highest wall index down, so the indexes stay valid.
    struct Replacement
    {
        int wall;
        std::vector<uwalltypev7> pieces;
    };
    std::vector<Replacement> replacements;
    auto const cutWall = next.walls[wall];
    bool const floorAligned = (cutWall.cstat & 4) != 0;
    {
        // Solid from the first corner to the shape, one window per strip,
        // solid again to the second corner.
        Replacement r{wall, {}};
        auto add = [&](vec2_t from, vec2_t to, bool window) {
            auto w = piece(cutWall, lengthAlong, from, clamp(frame.u(vec(from)), 0.0, lengthAlong),
                           clamp(frame.u(vec(to)), 0.0, lengthAlong));
            if (window)
                makeWindow(w, next.sectors[sector], floorAligned);
            else
                makeSolid(w);
            r.pieces.push_back(w);
        };
        if (!same(frame.a, front[0]))
            add(frame.a, front[0], false);
        for (int k = 0; k < count; ++k)
            add(front[k], front[k + 1], true);
        if (!same(front[count], frame.b))
            add(front[count], frame.b, false);
        replacements.push_back(std::move(r));
    }
    if (cut == Cut::Carve)
    {
        int const twin = original.nextwall;
        auto const material = next.walls[twin];
        Replacement r{twin, {}};
        auto add = [&](uwalltypev7 w) { r.pieces.push_back(w); };
        vec2_t const b = frame.b, a = frame.a;
        if (!same(front[count], b))
        {
            auto w = piece(material, lengthAlong, b, 0, lengthAlong - stations[count].u);
            makeSolid(w);
            add(w);
        }
        add(inner(material, front[count], back[count]));
        for (int k = count; k > 0; --k)
        {
            auto w = inner(material, back[k], back[k - 1]);
            auto const run = piece(material, lengthAlong, back[k], lengthAlong - stations[k].u,
                                   lengthAlong - stations[k - 1].u);
            w.xrepeat = run.xrepeat;
            w.xpanning = run.xpanning;
            w.cstat |= 4;
            add(w);
        }
        add(inner(material, back[0], front[0]));
        if (!same(front[0], a))
        {
            auto w = piece(material, lengthAlong, front[0], lengthAlong - stations[0].u, lengthAlong);
            makeSolid(w);
            add(w);
        }
        replacements.push_back(std::move(r));
    }
    if (cut == Cut::Passage || cut == Cut::Doorway)
    {
        std::vector<int> unique = farWalls;
        std::sort(unique.begin(), unique.end());
        unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
        for (int farWall : unique)
        {
            auto const material = next.walls[farWall];
            vec2_t const c = material.xy, e = next.walls[material.point2].xy;
            double const span = length(c, e);
            Vec const direction = (vec(e) - vec(c)) * (1 / span);
            std::vector<std::pair<double, vec2_t>> splits;
            for (int k = 0; k <= count; ++k)
            {
                bool const onWall = (k < count && farWalls[k] == farWall) || (k > 0 && farWalls[k - 1] == farWall);
                if (onWall && !same(back[k], c) && !same(back[k], e))
                    splits.push_back({dot(vec(back[k]) - vec(c), direction), back[k]});
            }
            std::sort(splits.begin(), splits.end(), [](auto const &x, auto const &y) { return x.first < y.first; });
            Replacement r{farWall, {}};
            std::vector<std::pair<double, vec2_t>> starts{{0.0, c}};
            for (auto const &s : splits)
                if (!same(s.second, starts.back().second))
                    starts.push_back(s);
            for (size_t i = 0; i < starts.size(); ++i)
            {
                double const to = i + 1 < starts.size() ? starts[i + 1].first : span;
                auto w = piece(material, span, starts[i].second, clamp(starts[i].first, 0.0, span), clamp(to, 0.0, span));
                makeSolid(w);
                r.pieces.push_back(w);
            }
            replacements.push_back(std::move(r));
        }
    }
    std::sort(replacements.begin(), replacements.end(), [](auto const &x, auto const &y) { return x.wall > y.wall; });
    for (auto &r : replacements)
        replaceWall(next, r.wall, std::move(r.pieces));

    // The strips. Each loop runs front corner to back corner first, so the
    // first wall crosses the wall's thickness and slopes run along the wall.
    int const firstSector = next.sectors.size();
    int32_t const rowAnchor = (cutWall.cstat & 4) && cutWall.nextwall < 0 ? next.sectors[sector].floorz :
                              next.sectors[sector].ceilingz;
    for (int k = 0; k < count; ++k)
    {
        int const base = next.walls.size();
        vec2_t const corners[4] = {front[k], back[k], back[k + 1], front[k + 1]};
        for (int i = 0; i < 4; ++i)
        {
            auto w = inner(cutWall, corners[i], corners[(i + 1) % 4]);
            if (i == 1)
            {
                // The back of a niche continues the cut wall's texture.
                auto const run = piece(cutWall, lengthAlong, back[k], stations[k].u, stations[k + 1].u);
                w.xrepeat = run.xrepeat;
                w.xpanning = run.xpanning;
            }
            w.point2 = base + (i + 1) % 4;
            next.walls.push_back(w);
        }
        auto strip = next.sectors[sector];
        strip.wallptr = base;
        strip.wallnum = 4;
        strip.ceilingstat = strip.floorstat = 0;
        strip.ceilingpicnum = strip.floorpicnum = cutWall.picnum;
        strip.ceilingshade = strip.floorshade = cutWall.shade;
        strip.ceilingpal = strip.floorpal = cutWall.pal;
        strip.ceilingxpanning = strip.ceilingypanning = strip.floorxpanning = strip.floorypanning = 0;
        strip.lotag = strip.hitag = 0;
        strip.extra = -1;
        double const run = length(front[k], back[k]);
        double const width = orient(front[k], back[k], front[k + 1]) / std::max(run, 1.0);
        auto const &left = stations[k], &right = stations[k + 1];
        double const leftHeight = left.bottomRight - left.topRight, rightHeight = right.bottomLeft - right.topLeft;
        auto plane = [&](double zLeft, double zRight, int32_t &z, int16_t &heinum, uint16_t &stat) {
            double slope = (zRight - zLeft) * 256 / width;
            bool anchorRight = false;
            if (std::abs(slope) > maximumHeinum)
            {
                // Too steep for Build: keep the taller end exact.
                slope = clamp(slope, -double(maximumHeinum), double(maximumHeinum));
                anchorRight = rightHeight > leftHeight;
            }
            int const h = int(std::lround(slope));
            z = int32_t(std::lround(anchorRight ? zRight - h * width / 256 : zLeft));
            heinum = h;
            if (h)
                stat |= 2;
        };
        plane(left.bottomRight, right.bottomLeft, strip.floorz, strip.floorheinum, strip.floorstat);
        plane(left.topRight, right.topLeft, strip.ceilingz, strip.ceilingheinum, strip.ceilingstat);
        // Walls inside the cut align to the strip's ceiling; keep the cut
        // wall's rows so the texture does not step from slice to slice.
        for (int i = 0; i < 3; ++i)
            keepRows(next.walls[base + i], rowAnchor, strip.ceilingz);
        next.sectors.push_back(strip);
    }

    auto fault = [&] { return fail("The cut could not be joined to the walls around it."); };
    int const cutSector = sector;
    for (int k = 0; k < count; ++k)
    {
        int const base = next.sectors[firstSector + k].wallptr;
        int const face = findWall(next, cutSector, front[k], front[k + 1]);
        if (face < 0)
            return fault();
        link(next, face, base + 3);
        if (k + 1 < count)
            link(next, base + 2, next.sectors[firstSector + k + 1].wallptr);
        if (cut == Cut::Niche)
            continue;
        int const backWall = findWall(next, farSectors[k], back[k + 1], back[k]);
        if (backWall < 0)
            return fault();
        link(next, base + 1, backWall);
    }
    // The far room's new windows align to its own ceiling, like the cut side.
    std::vector<int> changed{cutSector};
    if (cut != Cut::Niche)
        for (int k = 0; k < count; ++k)
        {
            int const backWall = next.walls[next.sectors[firstSector + k].wallptr + 1].nextwall;
            int const farSector = next.wallSector(backWall);
            makeWindow(next.walls[backWall], next.sectors[farSector], false);
            changed.push_back(farSector);
        }
    for (int k = 0; k < count; ++k)
        changed.push_back(firstSector + k);
    std::sort(changed.begin(), changed.end());
    changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
    std::vector<vec2_t> corners = front;
    corners.insert(corners.end(), back.begin(), back.end());
    for (int s : changed)
        if (!simpleLoops(next, s, corners))
            return fail("The cut would leave a zero-width spike or touching walls in sector " + std::to_string(s) +
                        ". Move the opening away from the corner.");

    std::string const name = OpeningShapeName(request.shape);
    std::string const shape = (name[0] == 'a' || name[0] == 'e' ? "n " : " ") + name;
    std::string const sectors = count == 1 ? "1 sector" : std::to_string(count) + " sectors";
    switch (cut)
    {
        case Cut::Niche:
            result.summary = "Cut a" + shape + " niche " + std::to_string(request.depth) + " deep (" + sectors + ")";
            break;
        case Cut::Passage:
        {
            int const target = next.walls[next.sectors[firstSector].wallptr + 1].nextsector;
            result.summary = "Cut a" + shape + " passage into sector " + std::to_string(target) + " (" + sectors + ")";
            break;
        }
        case Cut::Doorway:
        {
            int const target = next.walls[next.sectors[firstSector].wallptr + 1].nextsector;
            result.summary = "Replaced the doorway sector with a" + shape +
                             " opening into sector " + std::to_string(target) + " (" + sectors + ")";
            break;
        }
        case Cut::Carve:
            result.summary = "Cut a" + shape + " opening through the portal, " + std::to_string(request.depth) +
                             " deep into sector " + std::to_string(beyond) + " (" + sectors + ")";
            break;
    }
    result.firstSector = firstSector;
    result.sectors = count;
    board = std::move(next);
    return true;
}

} // namespace DukeEditor
