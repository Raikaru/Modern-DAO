#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace dao::vita::campaign {
// Map coordinates are authored pixels. Keep localization IDs for the
// game's talk table, separate from both world coordinates and translated UI.
struct MapPoint {
    int x{}, y{};
};
struct MapPin {
    std::string tag, area, waypoint;
    MapPoint position;
    unsigned state{}, terrain{}, type{}, name{}, tooltip{};
};
struct MapTrail {
    std::string first, second;
    std::vector<MapPoint> path;
};
struct Map {
    std::string resource, tag;
    unsigned type{};
    std::vector<MapPin> pins;
    std::vector<MapTrail> trails;
};

struct MapChange {
    enum class Kind { status, player, primary, secondary, gui, open, close, completeEncounter };
    Kind kind;
    unsigned object{~0u}, pin{~0u};
    int value{};
    bool quiet{};
};
struct TravelState {
    struct Location {
        unsigned map;
        std::string area;
        int state, lastState;
        bool activatedOnce{}, recent{};
    };
    struct ActiveMap {
        std::vector<unsigned> pins;
        unsigned player{~0u};
    };
    std::map<unsigned, ActiveMap> maps;
    std::map<unsigned, Location> locations;
    unsigned primary{~0u}, secondary{~0u};
    int gui{}, travelStatus{};
    bool visible{};

    // The host registers the same live IDs in NamedObjects.
    void add(const Map &source, unsigned id, const std::vector<unsigned> &pinIds);
    void apply(const std::vector<MapChange> &changes, std::string_view currentArea);
};
} // namespace dao::vita::campaign
