#include "maps.h"

#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
void TravelState::add(const Map &source, unsigned id, const std::vector<unsigned> &pinIds)
{
    std::set<unsigned> used;
    auto checkId = [&](unsigned value) {
        if (value == ~0u || locations.count(value) || maps.count(value) || !used.insert(value).second)
            throw std::runtime_error("Invalid map registration");
    };
    if (pinIds.size() != source.pins.size()) throw std::runtime_error("Missing map locations");
    checkId(id);
    for (auto pin : pinIds) checkId(pin);
    maps.emplace(id, ActiveMap{pinIds});
    for (size_t i = 0; i < source.pins.size(); ++i) {
        const auto &pin = source.pins[i];
        locations.emplace(pinIds[i], Location{id, pin.area, int(pin.state), int(pin.state)});
    }
}

void TravelState::apply(const std::vector<MapChange> &changes, std::string_view currentArea)
{
    // WorldMap::RefreshPlayerPins uses the first exact area tag match.
    // Without a match the map keeps its previous player marker.
    auto refresh = [&](unsigned id) {
        if (id == ~0u || currentArea.empty()) return;
        auto &map = maps.at(id);
        for (auto pin : map.pins) if (locations.at(pin).area == currentArea) {
            map.player = pin;
            break;
        }
    };
    using Kind = MapChange::Kind;
    for (auto &change : changes) {
        const auto id = change.object;
        switch (change.kind) {
        case Kind::status: {
            auto it = locations.find(id);
            if (it == locations.end()) break;
            auto &pin = it->second;
            // ScriptCommand.cpp MapLocation::SetStatus. Only the first
            // activation may mark a destination as newly available.
            if (!pin.activatedOnce && pin.state != 2 && change.value == 2) {
                pin.activatedOnce = true;
                if (!change.quiet) pin.recent = true;
            }
            if (pin.state != change.value) {
                pin.lastState = pin.state;
                pin.state = change.value;
            }
            break;
        }
        case Kind::player: {
            auto it = locations.find(change.pin);
            if (it != locations.end() && it->second.map == id) maps.at(id).player = change.pin;
            break;
        }
        case Kind::primary: case Kind::secondary:
            (change.kind == Kind::primary ? primary : secondary) = maps.count(id) ? id : ~0u;
            refresh(primary);
            refresh(secondary);
            break;
        case Kind::gui: gui = change.value; break;
        case Kind::completeEncounter:
            travelStatus = 2;
            visible = true;
            break;
        case Kind::open: visible = true; break;
        case Kind::close: visible = false; break;
        }
    }
}
} // namespace dao::vita::campaign
