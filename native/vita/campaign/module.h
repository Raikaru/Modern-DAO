#pragma once

#include "area.h"
#include "maps.h"
#include "world/area.h"
#include <set>

namespace dao::vita::campaign {
// CCModule keeps a live index. The most recently registered equal tag is
// at offset zero. Callers own IDs and add/remove on spawn/destruction.
class NamedObjects {
    std::map<std::string, std::vector<unsigned>, std::less<>> slots_;
public:
    const auto &entries() const { return slots_; }
    void add(std::string_view tag, unsigned id);
    bool remove(std::string_view tag, unsigned id);
    unsigned find(std::string_view tag, int offset = 0) const;
};

// Authored campaign metadata. Instantiate once for a new campaign. Saved
// locals belong to the caller's live module and override these defaults.
struct Module {
    struct Arrival {
        std::string areaList, area;
        world::Point position, facing;
    } arrival;

    std::string handler, clientHandler;
    Locals defaults;
    std::vector<Map> maps;
    std::set<std::string> cutscenes; // Installed names, no scene content.
    // Missing on older packs where the scene index only had literals
    // referenced by the module. An absent entry in a known map means
    // that the scene has no completion script.
    std::optional<std::map<std::string,std::string>> cutsceneEnds;
    Scripts scripts;
    std::optional<std::vector<std::string>> packages;
    std::set<std::string,std::less<>> chunkLayouts; // globally visible outdoor rooms

    ScriptObject instantiate(unsigned id) const;
    // CCModule queues load, adds start only for a new game, then runs
    // character-stage selection immediately before the queue is drained.
    static Signal charStage(unsigned module);
    static std::vector<Signal> initialEvents(unsigned module, bool restored);
    // The event scheduler owns ordering, elapsed delay, and commit. Only
    // deliver due signals addressed to the given module instance here.
    AreaEffects receive(AreaContext context, const Signal &signal) const;
    void bindCutscenes(AreaContext &context) const;
    AreaEffects finishCutscene(AreaContext context, std::string_view resource) const;
    world::Bytes encode() const;
    static Module decode(const world::Bytes &bytes);
};
} // namespace dao::vita::campaign
