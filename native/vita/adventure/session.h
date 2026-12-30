#pragma once

#include "area/scene.h"
#include "area/stream.h"
#include "area/ui/panel.h"
#include "campaign/catalog.h"
#include "campaign/dialog.h"
#include "campaign/interaction.h"
#include "campaign/bank.h"
#include "campaign/module.h"
#include "campaign/plots.h"
#include "campaign/progression.h"
#include "campaign/saved_objects.h"
#include "campaign/talk.h"
#include "campaign/worksheets.h"
#include "random.h"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace dao::vita::adventure {
struct Start {
    std::string resource, waypoint;
    unsigned snapshot = 0;
    GameRandom stream{};
    // Only --area-actors packs preserve original placement coordinates.
    bool placedActors = false;
};
struct Files {
    std::string directory;
    // Only the QA edition reads a catalog. The standalone build uses
    // the converter's ordinary areas, scenes and root directories.
    std::map<std::string,std::string> catalog;
    std::uint32_t budget = 0;
    unsigned maxActors=Population::capacity;
    Start start;
    campaign::Interactions rules;
    campaign::Snapshot party;
    std::optional<campaign::SavedObjects> saved;
    std::optional<campaign::ActiveEffects> effects;
    campaign::Module definition;
    campaign::Plots plots;
    std::unique_ptr<campaign::ScriptBank> programs;
    std::unique_ptr<campaign::DialogBank> dialogs;
    std::unique_ptr<campaign::Worksheets> tables;
    campaign::TalkTables text;

    // The start file is an explicit opt-in. All files are private, produced
    // off-device. Normal asset and benchmark modes never require them.
    static Files read(const std::string &directory, std::uint32_t budget);
    static Files readCache(const std::string &directory, const std::string &release, std::uint32_t budget);
    std::string areas() const;
    std::string scenes(const std::string &resource) const;
private:
    std::string path(const std::string &name) const;
    void load();
};

struct Progress {
    unsigned loaded = 0, refused = 0, orders = 0, arrivals = 0;
    unsigned instructions = 0, randomWords = 0;
    unsigned triggerEntries = 0, triggerExits = 0, triggerErrors = 0;
    unsigned moduleEvents = 0, objectEvents = 0, pendingReceivers = 0, eventErrors = 0;
    unsigned conversations = 0, lines = 0, replies = 0, plotChanges = 0;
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
    // Gameplay and scripts read fixed-step state, including while an
    // interpolated frame is being presented.
    std::optional<campaign::ScriptLocation> location(unsigned id) const;
    unsigned leaderId() const { return files.party.party.front().id; }
    std::size_t pendingEvents() const { return posted.size(); }
    const campaign::TravelState &travel() const { return map; }
    bool partySelection() const { return picker; }
    const auto &popups() const { return requests; }
    const std::string &lastError() const { return failure; }
    bool paused() const { return panel.active(); }
    const ui::Panel &activePanel() const { return panel; }
    bool conversing() const { return talking.has_value(); }
    std::optional<int> balance() const { return files.party.money; }
    const campaign::Inventory *inventory() const
    {
        return files.saved && files.saved->inventory ? &*files.saved->inventory : nullptr;
    }
    void pause();
    void press(ui::Panel::Key key);
    void overlay(Frame &frame) const { panel.draw(frame); }
    const GameRandom &stream() const { return random; }
    // Returns false when a recoverable load fails and the original scene
    // remains usable. A renderer allocation failure can require a reload.
    bool finish(Renderer &renderer);
    void tick(Input controls, Physics::Clock clock=nullptr);
    void prepare(Frame &frame, unsigned width, unsigned height, float fraction);
    const char *message() const { return messageTicks ? notice : nullptr; }

    struct Target {
        unsigned index;
        float distance;
        bool inReach, visible;
    };
    std::optional<Target> nearest() const;
    // Position of a visible party member or a uniquely bound resident.
    std::optional<Vec3> speakerPosition(unsigned index) const;
    // Submit a use by index within the active area. This still checks range,
    // visibility, action and the original compiled script. No travel by tag.
    bool use(unsigned index, unsigned slot = 0);

private:
    struct State {
        unsigned id = world::unknown;
        std::map<unsigned, unsigned> ids, states, interactive, active;
        std::map<unsigned, campaign::Locals> locals;
        std::map<unsigned, bool> plotGivers;
        campaign::Teams teams;
        bool registered=false;
    };
    struct Staging {
        world::Area target;
        world::Object entry;
        bool overrideEntry = false;
        std::map<unsigned,unsigned> savedIds;
        unsigned savedArea=world::unknown;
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
    struct Trigger {
        unsigned index;
        float minX, minY, maxX, maxY;
        bool inside;
    };
    // Equal deadlines keep the original script's insertion order.
    std::multimap<std::uint64_t,campaign::Signal> posted;
    std::vector<Trigger> zones;
    std::vector<campaign::PopupRequest> requests;
    std::map<unsigned,std::size_t> mapDefinitions;
    enum class Menu { none, pause, roster, picker, atlas, travel, message, answers, info,
                      inventoryIndex, inventoryList, inventoryDetail,
                      speech, responses, readResponse };
    ui::Panel panel;
    Menu menu=Menu::none;
    std::vector<unsigned> choices;
    std::optional<campaign::LoadHint> hint;
    struct Exchange {
        unsigned speaker, target;
        campaign::Conversation cursor;
    };
    std::optional<Exchange> talking;
    std::optional<campaign::DialogRequest> requestedDialog;
    std::set<unsigned> seen;
    unsigned selectedResponse=~0u;
    std::size_t bagPage{}, bagSelection{};
    std::map<unsigned,campaign::ScriptObject> persistent;
    std::set<unsigned> reserved;
    std::map<unsigned,unsigned> instances;
    unsigned companionIndex=world::unknown;
    std::map<unsigned,unsigned> residents;
    std::map<unsigned,campaign::ScriptObject> liveObjects;
    campaign::NamedObjects tags;
    campaign::TravelState map;
    campaign::Hostility hostility;
    campaign::Progression progression;
    std::optional<campaign::PropertyState> statistics;
    campaign::PlotState livePlots;
    unsigned floatSeed{};
    unsigned nextEffectId=1;
    std::vector<campaign::MinimapLink> minimapLinks;
    int pickerStatus{};
    bool picker=false;
    std::uint64_t ticks=0;
    unsigned nextId = 0;
    Progress totals;
    std::string failure;
    char notice[80]{};
    unsigned messageTicks = 0;

    unsigned allocate();
    void reserveSavedIds();
    const campaign::Actor *actor(unsigned id) const;
    std::vector<unsigned> effectOwners(unsigned creator) const;
    std::optional<bool> alive(const campaign::AreaContext &read, unsigned id) const;
    std::string name() const;
    unsigned live(unsigned index);
    void createMaps();
    void activate();
    const campaign::ScriptObject *lookup(unsigned id);
    void populate(campaign::AreaContext &c);
    std::vector<unsigned> search(const campaign::NearestQuery &query) const;
    void crossings();
    void deliver();
    void refreshMenu();
    bool talks(unsigned index) const;
    bool startConversation(unsigned index);
    campaign::DialogNearest dialogLookup() const;
    void converse(Exchange next,campaign::DialogTurn turn);
    void speech();
    void responses();
    void selectResponse(unsigned id);
    void partyMenu(bool picking);
    void inventoryMenu(std::size_t selected);
    void itemList(std::size_t page,std::size_t selected);
    void itemDetails(std::size_t selected);
    std::string itemName(const campaign::InventoryItem &item) const;
    void destinations(bool travel);
    void chooseDestination(unsigned id);
    void answer(unsigned slot);
    void reply(campaign::AreaEvent event);
    std::string label(unsigned id, std::string_view fallback) const;
    std::string displayName(unsigned id, std::string_view fallback) const;
    unsigned controlled() const;
    void validate(unsigned index, campaign::AreaEffects &effects);
    Scene::ResidentChanges actorsToChange(const campaign::AreaEffects &effects) const;
    Scene::PlaceableChanges objectsToChange(unsigned owner, const campaign::AreaEffects &effects) const;
    bool dispatch(unsigned index, campaign::AreaEffects effects);
    void say(const char *text);
    void stage(const std::string &key, const std::string &tag,
               campaign::AreaEffects effects, unsigned owner);
    campaign::AreaContext context(unsigned owner);
    Target measure(unsigned index) const;
    void apply(unsigned owner, campaign::AreaEffects effects);
    bool offered(const world::Object &object, unsigned slot) const;
};
} // namespace dao::vita::adventure
