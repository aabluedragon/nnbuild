#ifndef NNBUILD_EDITORTOOLS_H
#define NNBUILD_EDITORTOOLS_H

#include "editorlive.h"
#include "editorproject.h"

namespace DukeEditor {

int ObjectSector(Board const &board, ObjectRef object);
std::string ObjectLabel(ObjectRef object);
vec2_t ObjectPosition(Board const &board, ObjectRef object);
int LayerAt(Board const &board, vec2_t point, int preferred, bool filtered, int z);

struct PlayPoint
{
    vec2_t xy{};
    int sector = -1, angle = -1;
    int platform = -1;
    int spawn = -1;
};
bool MakePlayStart(Board &copy, PlayPoint point, GameTarget target, std::string &error);
std::string SpawnLabel(Board const &board, int sprite);
std::array<vec2_t, 4> PlatformCorners(uspritetypev7 const &sprite);
bool IsPlatform(uspritetypev7 const &sprite);
int PlatformAt(Board const &board, int section, vec2_t point, bool filtered, int z);
int SpriteFloor(Board const &board, int sprite);
bool AddCatwalk(Board &board, int section, vec2_t center, int tile, int length, int width,
                int height, int angle, std::string &error);

enum class Mechanism { Lift, Door, Trap, Light };
struct MechanismSetup
{
    Mechanism type = Mechanism::Lift;
    int section = -1, firstStop = -1, secondStop = -1;
    int speed = 256, drop = 384, lightShade = -12, lightPalette = 0;
    std::vector<int> buttons;
};
bool DukeMechanisms(GameTarget target);
const char *MechanismName(Mechanism type);
std::vector<int> Neighbors(Board const &board, int section);
bool AddMechanism(Board &board, MechanismSetup const &setup, GameTarget target, int &tag, std::string &error);

struct MapLink
{
    ObjectRef source, target;
    int tag;
};
std::vector<MapLink> MapLinks(Board const &board);
bool TranslateObjects(Board &board, std::vector<ObjectRef> const &objects, vec3_t offset, std::string &error);
bool AlignWalls(Board &board, std::vector<ObjectRef> const &objects, std::string &error);
bool SetObjectHeight(Board &board, std::vector<ObjectRef> const &objects, int height, std::string &error);

// An opening drawn on a wall's face, cut as sector strips behind the wall.
enum class OpeningShape { Rectangle, Ellipse, Arch, Polygon };
struct WallOpening
{
    int wall = -1;
    OpeningShape shape = OpeningShape::Rectangle;
    // Rectangles, ellipses and arches fill a box. Its lower-left corner is u
    // units along the wall from the wall's first vertex and v z units above
    // the floor below the box's center. A polygon lists (u, v) corners, with
    // v measured from the floor below the middle of its span.
    int u = 0, v = 0, width = 0, height = 0;
    std::vector<vec2_t> points;
    int slices = 0; // curved edges; 0 picks a count from the width
    int depth = 64; // niche depth, or the thickest wall to cut through
};
// A slice boundary along the wall: u, and the top and bottom z just left and
// right of it (a polygon can step there).
struct OpeningStation
{
    double u, topLeft, topRight, bottomLeft, bottomRight;
};
struct OpeningResult
{
    int firstSector = -1, sectors = 0;
    std::string summary;
};
const char *OpeningShapeName(OpeningShape shape);
bool OpeningProfile(Board const &board, WallOpening const &opening, std::vector<OpeningStation> &stations,
                    std::string &error);
bool AddWallOpening(Board &board, WallOpening const &opening, OpeningResult &result, std::string &error);

struct MapIssue
{
    ObjectRef object;
    std::string message;
};
std::vector<MapIssue> CheckMap(Board const &board, GameTarget target, bool modern, MapSettings const &settings,
                              std::string const &assetRoot, bool loadedTarget);

} // namespace DukeEditor

#endif
