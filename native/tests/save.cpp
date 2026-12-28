#include "data/save.h"
#include "physics/world.h"

#include <cmath>
#include <iomanip>
#include <iostream>

int main(int argc, char **argv) try
{
    using namespace dao;
    const bool walk = argc == 4 && std::string(argv[3]) == "--walk";
    if (argc != 3 && !walk)
        throw std::runtime_error("Usage: dao_save INSTALLATION savegame.das [--walk]");
    const data::Installation game(argv[1]);
    const auto party = data::readParty(game, argv[2]);
    const auto area = data::readCollision(game, party.layout);
    const collision::World world(area);
    size_t supported = 0;
    float maxDelta = 0;
    for (const auto &unit : party.characters) {
        const auto capsule = port::physics::creatureCapsule(unit.height, unit.radius, true);
        auto center = unit.feet;
        center.z += capsule.centerAboveFeet;
        const auto test = world.move(capsule, center, 0, 0);
        if (test.ground) ++supported;
        maxDelta = std::max(maxDelta, std::abs(test.center.z - center.z));
        if (walk) {
            std::cout << std::setprecision(9) << unit.feet.x << ' ' << unit.feet.y << ' '
                      << unit.feet.z << ' ' << unit.height << ' ' << unit.radius << ' '
                      << unit.yaw << '\n';
        }
    }
    auto &report = walk ? std::cerr : std::cout;
    report << "resources=" << game.count() << " actors=" << area.actors.size()
           << " shapes=" << world.shapeCount() << " party=" << party.characters.size()
           << " selected_slot=" << party.selected + 1 << " supported=" << supported
           << " max_vertical_delta=" << maxDelta << '\n';
    return supported == party.characters.size() ? 0 : 1;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
