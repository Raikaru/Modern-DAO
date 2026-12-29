#pragma once

#include "area/scene.h"
#include "area/stream.h"
#include "campaign/catalog.h"
#include "campaign/interaction.h"
#include "random.h"

#include <map>
#include <memory>
#include <optional>
#include <string>

namespace dao::vita::adventure {
struct Start {
    std::string resource, waypoint;
    unsigned snapshot = 0;
    GameRandom stream{};
};
struct Files {
    std::string directory;
    std::uint32_t budget = 0;
    Start start;
    campaign::Interactions rules;
    campaign::Snapshot party;

    // The start file is an explicit opt-in. All files are private, produced
    // off-device. Normal asset and benchmark modes never require them.
    static Files read(const std::string &directory, std::uint32_t budget);
};

struct Progress {
    unsigned loaded = 0, refused = 0, orders = 0, arrivals = 0;
    unsigned instructions = 0, randomWords = 0;
};

// Executes one gameplay session. The renderer and its GXM context stay on
// the owner thread. The loader stages only one target's immutable data.
class Session {
public:
    explicit Session(Files files);
    bool busy() const { return bool(pending); }
    bool ready() const { return pending && pending->loader->ready(); }
    const Progress &stats() const { return totals; }
    const world::Area &area() const { return active; }
    const Scene &scene() const;
    const std::vector<campaign::Signal> &signals() const { return posted; }
    const GameRandom &stream() const { return random; }
    // Returns false when a recoverable load fails and the original scene
    // remains usable. A renderer allocation failure can require a reload.
    bool finish(Renderer &renderer);
    void tick(Input controls);
    void prepare(Frame &frame, unsigned width, unsigned height, float fraction);
    const char *message() const { return messageTicks ? notice : nullptr; }

    struct Target {
        unsigned index;
        float distance;
        bool inReach, visible;
    };
    std::optional<Target> nearest() const;
    // Submit a use by index within the active area. This still checks range,
    // visibility, action and the original compiled script. No travel by tag.
    bool use(unsigned index, unsigned slot = 0);

private:
    struct State {
        unsigned id = world::unknown;
        std::map<unsigned, unsigned> ids, states;
        std::map<unsigned, campaign::Locals> locals;
    };
    struct Staging {
        world::Area target;
        world::Object entry;
        bool overrideEntry = false;
        std::unique_ptr<AreaLoader> loader;
        campaign::AreaEffects effects;
        unsigned owner = world::unknown;
    };
    Files files;
    GameRandom random;
    world::Area active;
    std::unique_ptr<Scene> current;
    std::unique_ptr<Staging> pending;
    campaign::ScriptObject module;
    std::map<std::string, State> states;
    std::vector<campaign::Signal> posted;
    unsigned nextId = 0;
    Progress totals;
    char notice[80]{};
    unsigned messageTicks = 0;

    unsigned allocate();
    std::string name() const;
    unsigned live(unsigned index);
    void say(const char *text);
    void stage(const std::string &key, const std::string &tag,
               campaign::AreaEffects effects, unsigned owner);
    campaign::AreaContext context(unsigned owner);
    Target measure(unsigned index) const;
    void apply(unsigned owner, campaign::AreaEffects effects);
    bool offered(const world::Object &object, unsigned slot) const;
};
} // namespace dao::vita::adventure
