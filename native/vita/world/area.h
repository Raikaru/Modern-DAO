#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dao::vita::world {
// Little-endian data file for one area, separate from art and collision.
// The same layout can serve several campaign areas with different casts,
// event handlers and game state. IDs are GFF record indices local to one
// source area. The live game assigns its own object IDs after spawning.
using Word = std::uint32_t;
using Text = Word; // NUL-terminated string in the area's text table
inline constexpr Word unknown = ~Word(0);
using Bytes = std::vector<std::uint8_t>;

enum class Type : Word { area, waypoint, trigger, placeable, creature, store, stage, sound, reverb };
enum class Value : Word { integer, real, text, resource, object };
struct Point { float x = 0, y = 0, z = 0; };
struct Variable {
    Text name = 0;
    Value type = Value::integer;
    // A text-table offset for strings and resource names. Object slots in
    // area templates are unbound until the runtime gives them a live ID.
    Word data = 0;
};
struct Lock {
    std::int32_t pickLock = 10;
    Word keyRequired = 0, autoRemoveKey = 1;
    Text keyName = 0;
    // The interaction state table determines whether an action is locked.
    // The legacy Locked field is usually absent and does not replace it.
    Word locked = unknown, isStatic = 0;
};
// Sparse extension for CCObject and CCCreature. Keep a separate table so
// old worlds and noninteractive placements retain their small row size.
struct Behavior {
    Word index = 0;
    Text conversation = 0;
    Word group = unknown, overrideSet = 0, overrideValue = 0;
    Word plotGiver = unknown, race = unknown, rank = unknown;
    Word package = unknown, packageAI = unknown, combatant = unknown;
    // Version 3 additions. Unknown differs from an explicitly saved zero.
    Word team = unknown, charType = unknown, stealth = unknown;
};
static_assert(sizeof(Behavior) == 56);
struct Object {
    Word record = 0;
    Type type = Type::area;
    Text tag = 0, resource = 0, script = 0;
    Point feet{};
    float yaw = 0, interactRadius = 0;
    Word active = 1, firstPoint = 0, points = 0, firstVar = 0, variables = 0;
    Word appearance = unknown, state = unknown, plot = unknown, interactive = unknown;
    Word lock = unknown; // index into locks for placeables
};
static_assert(sizeof(Point) == 12 && sizeof(Variable) == 12 &&
              sizeof(Object) == 80 && sizeof(Lock) == 24);
struct Destination {
    std::string_view area, waypoint;
    explicit operator bool() const { return !area.empty(); }
};

bool equal(std::string_view a, std::string_view b);
bool resourceName(std::string_view name);

class Area {
public:
    Text layout = 0;
    std::vector<Object> objects;
    std::vector<Point> points;
    std::vector<Variable> variables;
    std::vector<Lock> locks;
    std::vector<Behavior> behaviors;
    std::vector<char> strings{0};

    std::string_view text(Text ref) const;
    const Behavior *behavior(unsigned index) const;
    const Object *unique(Type type, std::string_view tag) const;
    const Variable *variable(const Object &owner, std::string_view name) const;
    std::string_view stringValue(const Object &owner, std::string_view name) const;
    // A configured link is a candidate for the original event script.
    // Looking one up must never teleport the player or skip plot checks.
    Destination configuredLink(const Object &owner) const;
    const Object *arrival(Destination target) const;
    bool containsXY(const Object &trigger, Point feet) const;
    std::size_t bytes() const;
    void validate() const;
    Bytes encode() const;
    static Area decode(const void *data, std::size_t size);
    static Area read(const std::string &directory, std::string_view resource);
};
} // namespace dao::vita::world
