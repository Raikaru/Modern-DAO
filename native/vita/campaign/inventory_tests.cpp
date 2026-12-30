#include "inventory_io.h"
#include "object_ids.h"
#include "catalog.h"
#include "party.h"
#include "test_program.h"
#include "worksheet_writer.h"
#include "Game/ScriptConstants.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace {
using namespace dao::vita::campaign;
using test::Program;
using namespace ScriptConst;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}
template<class F> void reject(F f)
{
    try { f(); } catch (const std::runtime_error &) { return; }
    throw std::runtime_error("Accepted malformed inventory");
}

Inventory fixture()
{
    Inventory data;
    data.module = 2;
    data.area = 3;
    data.party = 4;
    data.holders[4] = {OBJECT_TYPE_PARTY, ~0u, 0, {}, {20,21}, {22}};
    data.holders[4].capacity = 70;
    data.holders[5] = {OBJECT_TYPE_CREATURE, 4, 1, {{23,0,1},{24,0,0}}};
    data.holders[6] = {OBJECT_TYPE_CREATURE, 4, 0, {{25,0,0},{26,13,0}}};
    data.holders[7] = {OBJECT_TYPE_PLACEABLE, ~0u, 0, {}, {27}};
    data.holders[8] = {OBJECT_TYPE_STORE, ~0u, 0, {}, {28}};
    data.holders[9] = {OBJECT_TYPE_CREATURE, ~0u, 0, {}, {29}};
    for (unsigned i=20; i<30; ++i) {
        auto &item = data.items[i];
        item.id = i;
        item.base = i == 21 || i == 22 ? 2 : 1;
        item.tag = i == 20 || i == 23 ? "twins" : "other";
        item.resource = "resource";
        item.nameId = 200+i;
        if (i == 22) item.nameOverride = "caf\xc3\xa9";
        item.stack = 7;
        item.maximum = i == 20 ? 99 : 0;
        item.material = 4;
        item.ability = 12;
        item.damaged = i == 21;
        item.plot = i == 22;
        item.droppable = i == 20;
        if (i != 22) item.traits = ItemTraits{std::uint8_t(i == 20 ? 2 : 0),i == 21,36};
    }
    data.validate();
    return data;
}

void ownership()
{
    auto data = fixture();
    data.holders.at(5).eventScript = "attack";
    data.holders.at(5).disabledEvents = {7,9};
    data.holders.at(5).orientation = std::array<float,4>{0,0,1,0};
    data.holders.at(5).combatantType = 0;
    data.holders.at(5).itemsScaled = true;
    data.holders.at(5).statue = true;
    data.holders.at(5).treasureCategory = 7;
    data.holders.at(7).treasureCategory = 4;
    data.holders.at(7).rank = 3;
    data.holders.at(5).roam = {{1,2,3},17.5f};
    data.holders.at(5).rank = 2;
    data.holders.at(5).nameId = 23;
    data.holders.at(5).nameOverride = "h\xc3\xa9ro";
    data.holders.at(6).nameId = 24;
    data.holders.at(5).classRanks.emplace() = {{9,3},{10,1}};
    auto &orders = data.holders.at(5).orders.emplace();
    orders.current = ActorCommand::attack(AttackOrder::player(5,9));
    orders.pending.push_back(*orders.current);
    orders.pending.front().isStatic = true;
    orders.pending.front().signalComplete = false;
    orders.pending.front().floats = {1.5f};
    orders.pending.front().flags = {0,1};
    orders.pending.front().strings = {"order"};
    data.holders.at(5).plotObject = false;
    data.holders.at(6).plotObject = true;
    data.holders.at(5).packageAI = 0;
    data.holders.at(6).packageAI = 7;
    data.holders.at(5).gore = .5f;
    data.holders.at(5).templateWeaponsDrawn = false;
    data.holders.at(6).templateWeaponsDrawn = true;
    data.holders.at(6).noPermanentDeath = true;
    data.holders.at(6).controllable = false;
    data.holders.at(9).pooledCreature = true;
    data.holders.at(9).money = 117;
    data.holders.at(9).bodyBagId = 7;
    auto &tactics = data.holders.at(5).tactics.emplace();
    tactics.enabled = true;
    tactics.entries.push_back({true,2,300,-10,-14,6,~0u,"health"});
    data.holders.at(6).tactics.emplace();
    auto &step = orders.subactions.emplace().emplace_back();
    step.type = 51;
    step.uninterruptible = true;
    step.interruptable = 2;
    step.elapsedMs = 134;
    step.lastTimeIndex = 99;
    step.durationMs = -1;
    step.startDelayMs = 21;
    step.integers = {7,0,0};
    step.objects = {5,9};
    step.flags = {0,1};
    data.items.at(20).traits->hasRunes = true;
    data.items.at(21).traits->hasRunes = false;
    data.items.at(20).grouping = InventoryItem::Grouping{true,false,{{2,8},{7,-1}}};
    data.items.at(20).price = InventoryItem::Price{900,1820};
    data.items.at(28).grouping = InventoryItem::Grouping{false,true,{}};
    data.approvals[6] = {-11,310,{}};
    data.approvals[19] = {0,~0u,"friend"};
    binary::Writer rows;
    binary::putInventory(rows,data);
    binary::Reader source{rows.bytes};
    const auto restored = binary::getInventory(source,2,3);
    check(source.pos == rows.bytes.size(), "Trailing item data");
    binary::Writer again;
    binary::putInventory(again,restored);
    check(rows.bytes == again.bytes, "Item round trip");
    check(restored.approvals.at(6).level == -11 && restored.approvals.at(6).description == 310 &&
          !restored.approvals.at(19).level && restored.approvals.at(19).literal == "friend",
          "Approval entries are independent of loaded inventory holders");
    check(restored.items.at(20).price->base == 900 && restored.items.at(20).price->current == 1820 &&
          !restored.items.at(21).price,"Saved and template prices");
    check(restored.items.at(20).grouping->irremovable &&
          restored.items.at(20).grouping->properties.at(1).second == -1 &&
          restored.items.at(28).grouping->infinite && !restored.items.at(21).grouping,
          "Item grouping and stock flags");
    check(restored.holders.at(5).eventScript == "attack" && restored.holders.at(5).orientation->at(2) == 1 &&
          restored.holders.at(5).disabledEvents == std::vector<int>{7,9} &&
          restored.holders.at(5).combatantType == 0 && !restored.holders.at(6).combatantType &&
          !restored.holders.at(6).eventScript, "Actor event, combatant type and orientation records");
    const auto &actor = restored.holders.at(5);
    check(actor.itemsScaled && !restored.holders.at(6).itemsScaled,"Saved equipment scaling flag");
    check(actor.statue && !restored.holders.at(6).statue,"Saved statue state");
    check(actor.treasureCategory == 7 && !restored.holders.at(6).treasureCategory &&
          restored.holders.at(7).treasureCategory == 4 && restored.holders.at(7).rank==3,
          "Saved and default treasure categories and rank");
    check(actor.roam.center == ScriptVector{1,2,3} && actor.roam.radius == 17.5f &&
          !restored.holders.at(6).roam.radius,"Saved roaming center and distance");
    check(actor.nameId == 23 && actor.nameOverride == "h\xc3\xa9ro" &&
          restored.holders.at(6).nameId == 24 && restored.holders.at(6).nameOverride.empty() &&
          restored.holders.at(9).nameId == ~0u, "Creature display names");
    check(actor.rank == 2 && actor.classRanks->at(9) == 3 && actor.orders &&
          actor.orders->current == orders.current && actor.orders->current->playerIssued &&
          actor.orders->pending == orders.pending && !actor.orders->pending.front().signalComplete &&
          actor.orders->current->signalComplete && !restored.holders.at(6).orders,
          "Actor rank and current/pending commands");
    const auto &s = actor.orders->subactions.value().at(0);
    check(s.type == 51 && s.uninterruptible && s.interruptable == 2 &&
          s.elapsedMs == 134 && s.lastTimeIndex == 99 && s.durationMs == -1 &&
          s.startDelayMs == 21 && s.integers == step.integers && s.flags == step.flags &&
          s.objects == step.objects, "Saved subaction and stage arguments");
    check(actor.plotObject == false && restored.holders.at(6).plotObject == true &&
          !restored.holders.at(9).plotObject, "Creature plot status");
    check(actor.packageAI == 0 && restored.holders.at(6).packageAI == 7 &&
          !restored.holders.at(9).packageAI, "Creature AI package");
    check(actor.gore == .5f && !restored.holders.at(6).gore &&
          actor.templateWeaponsDrawn == false && restored.holders.at(6).templateWeaponsDrawn == true &&
          !restored.holders.at(9).templateWeaponsDrawn,"Creature appearance and posture");
    check(!actor.noPermanentDeath && restored.holders.at(6).noPermanentDeath,
          "Creature permanent death flag");
    check(actor.controllable && !restored.holders.at(6).controllable, "Creature selection flag");
    const auto &corpse = restored.holders.at(9);
    check(corpse.pooledCreature && corpse.money == 117 && corpse.bodyBagId == 7 &&
          !actor.pooledCreature && !actor.money && actor.bodyBagId == ~0u,
          "Creature loot source and saved body bag");
    const auto &tactic = actor.tactics.value().entries.at(0);
    check(actor.tactics->enabled && tactic.enabled && tactic.target == 2 && tactic.condition == 300 &&
          tactic.command == -10 && tactic.parameter == -14 && tactic.targetObject == 6 &&
          tactic.conditionObject == ~0u && tactic.itemTag == "health" &&
          !restored.holders.at(6).tactics.value().enabled && !restored.holders.at(9).tactics,
          "Saved tactics and item choice");
    check(restored.items.at(20).traits->hasRunes == true && restored.items.at(21).traits->hasRunes == false &&
          !restored.items.at(23).traits->hasRunes, "Socket state round trip");
    check(restored.items.at(22).nameOverride == "caf\xc3\xa9" &&
          restored.items.at(20).nameId == 220 && restored.holders.at(4).capacity == 70,
          "Item display fields");
    check(restored.items.at(20).traits->unique == 2 && restored.items.at(21).traits->stealable &&
          restored.items.at(21).traits->materialProgression == 36 &&
          !restored.items.at(22).traits, "Item trait round trip");
    Snapshot party;
    party.moduleId = 2;
    party.areaId = 3;
    party.partyId = 4;
    party.party.emplace_back().id = 5;
    party.reserve.emplace_back().id = 6;
    restored.validateParty(party);
    party.reserve.front().id = 20;
    reject([&] { restored.validateParty(party); });
    party.reserve.front().id = 6;
    party.partyId = 9;
    reject([&] { restored.validateParty(party); });
    check(restored.first(5,"twins") == 20 && restored.count(5,"twins") == 8 &&
          restored.count(6,"twins") == 7 && restored.count(4,"twins") == 7 &&
          restored.count(9,"twins") == 0 && restored.first(5,"Twins") == ~0u,
          "Shared party inventory and personal gear");
    using Ids = std::vector<unsigned>;
    check(restored.list(5,1,0,"",false) == Ids{23,24,20,21,22} &&
          restored.list(5,1,0,"twins",false) == Ids{23,20} &&
          restored.list(5,2,0,"",false) == Ids{23,24} &&
          restored.list(5,0,2,"",true) == Ids{21} &&
          restored.list(5,0,2,"",false) == Ids{21,22} &&
          restored.list(7,2,2,"",true) == Ids{27} &&
          restored.list(8,2,2,"other",false) == Ids{28} &&
          restored.list(9,0,0,"",false) == Ids{29} &&
          restored.list(4,1,0,"",false).empty(), "Inventory filters and order");
    check(restored.equipped(5,INVENTORY_SLOT_MAIN) == 23 &&
          restored.equipped(5,INVENTORY_SLOT_MAIN,0) == 24 &&
          restored.equipped(5,INVENTORY_SLOT_MAIN,7) == 23 &&
          restored.equipped(6,INVENTORY_SLOT_MAIN,1) == 26 &&
          restored.equipped(6,INVENTORY_SLOT_OFFHAND) == ~0u &&
          restored.equipped(8,INVENTORY_SLOT_MAIN) == ~0u,
          "Weapon set selection and bite precedence");
    rows.bytes.pop_back();
    reject([&] { binary::Reader r{rows.bytes}; binary::getInventory(r,2,3); });
    data.holders[5].shared = 6;
    reject([&] { data.validate(); });
    data.holders[5].shared = 4;
    data.holders[5].equipped.back().set = 1;
    reject([&] { data.validate(); });
    data.holders[5].equipped.back().set = 0;
    data.holders[7].backpack.push_back(20);
    reject([&] { data.validate(); });
    data.holders[7].backpack.clear();
    reject([&] { data.validate(); });
}

void treasure()
{
    auto saved = fixture();
    saved.holders.at(7).treasureCategory = 2;
    saved.holders.at(7).rank = 0;
    Inventory placed;
    auto &wolf = placed.holders[10];
    wolf.type = OBJECT_TYPE_CREATURE;
    wolf.treasureCategory = 5;
    AreaContext ctx;
    ctx.handler = "treasure";
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.owner.id = 10;
    ctx.hero = 5;
    ctx.inventory = &saved;
    ctx.templateInventory = &placed;
    AreaEvent event{1019,5};
    event.objects = {7};
    ctx.lookupPlaceable=[](unsigned id) -> std::optional<Placeable> {
        if (id!=7) return {};
        Placeable entry;
        entry.treasure={3,1};
        return entry;
    };
    const auto rows = Program()
        .self().call(315,1).record("creature")
        .self().call(817,1).record("nonplaceable")
        .eventArg(0).call(817,1).record("placeable")
        .eventArg(0).call(315,1).record("noncreature")
        .self(false).call(315,1).record("absent").run(ctx,event);
    check(rows.locals.at(0).value == 5 && rows.locals.at(1).value == 0 &&
          rows.locals.at(2).value == 2 && rows.locals.at(3).value == 0 &&
          rows.locals.at(4).value == 0,"Creature and placeable treasure lookup");
    auto readRank=[&] { return Program().eventArg(0).call(818,1).record("rank").run(ctx,event).locals.at(0).value; };
    check(readRank()==0,"Explicit saved rank zero must override a placed rank");
    saved.holders.at(7).rank=5;
    check(readRank()==5,"Saved placeable rank");
    saved.holders.at(7).rank.reset();
    check(readRank()==3,"Older save falls back to the area rank");
}

void statue()
{
    auto data = fixture();
    Inventory placed;
    placed.holders[10].type = OBJECT_TYPE_CREATURE;
    Snapshot snapshot;
    AreaContext ctx;
    ctx.handler = "statue";
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.owner.id = 10;
    ctx.hero = 5;
    ctx.inventory = &data;
    ctx.templateInventory = &placed;
    auto frozen = Program{}.integer(1).self().call(538,2).record("cleared")
                           .integer(-1).self().call(642,2).run(ctx);
    check(frozen.actorUpdates.at(10).statue == true && !placed.holders.at(10).statue &&
          frozen.commandEdits == std::vector<std::pair<bool,unsigned>>{{false,0},{false,1}} &&
          frozen.clearCommands == std::vector<std::pair<unsigned,bool>>{{10,true},{10,true}} &&
          frozen.clearIncludingStatic == std::vector<unsigned>{1},"Ordered statue command clear");
    applyParty(frozen,snapshot,data,&placed);
    check(placed.holders.at(10).statue,"Frozen placement");
    auto wake = Program{}.integer(0).self().call(642,2).run(ctx);
    check(wake.actorUpdates.at(10).statue == false && wake.clearCommands.empty(),"Wake keeps commands");
    applyParty(wake,snapshot,data,&placed);
    check(!placed.holders.at(10).statue,"Woken placement");
    ctx.owner.id = 5;
    auto both = Program{}.integer(1).self().call(642,2).self().call(642,1)
                         .integer(1).self(false).call(642,2).run(ctx);
    check(both.actorUpdates.size() == 1 && both.actorUpdates.at(5).statue == false &&
          both.clearIncludingStatic == std::vector<unsigned>{0},"Wake does not undo a clear");
}

void equip()
{
    worksheet::Book book;
    book[6] = {"Base",{{worksheetHash("id"),false},{0xd5b0ae22,false},{0x66f63962,false}},
               {{8,{8u,1u << INVENTORY_SLOT_BITE,1u}}}};
    book[0x6b] = {"Properties",{{worksheetHash("id"),false},{0x4fe5e973,false},
                                 {0x9512145e,false},{0x3ba07a8a,false},{0xa3630beb,false},
                                 {0xba783aaa,false},{0x861984a9,false},{0x9f02b5e8,false},
                                 {0x36001b03,true}},
                  {{11,{11u,2u,0u,910u,0u,0u,0u,0u,""}},
                   {12,{12u,1u,0u,1012u,14u,9u,0x3f000000u,0x3f800000u,"Float0"}},
                   {13,{13u,1u,0u,1012u,18u,7u,0x3f000000u,0x3f800000u,"FLOAT1"}}}};
    book[0x72] = {"Handlers",{{worksheetHash("id"),false},{0xf333fe09,true}},
                  {{EVENT_TYPE_APPLY_EFFECT,{unsigned(EVENT_TYPE_APPLY_EFFECT),"on_apply"}},
                   {EVENT_TYPE_REMOVE_EFFECT,{unsigned(EVENT_TYPE_REMOVE_EFFECT),"on_remove"}}}};
    book[0xc7] = {"Materials",{{worksheetHash("id"),false},{0xee7d8e65,false},{0xc550dda6,false}},
                  {{7,{7u,11u,12u}}}};
    book[0xe1] = {"Areas",{{worksheetHash("id"),false},{0x39e0446f,false}},{{9,{9u,1u}}}};
    const auto bytes = worksheet::encode(book);
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto path = std::filesystem::temp_directory_path()/("dao-equipment-"+suffix+".dvg");
    struct Clean {
        std::filesystem::path name;
        ~Clean() { std::error_code ec; std::filesystem::remove(name,ec); }
    } clean{path};
    {
        std::ofstream file(path,std::ios::binary);
        check(bool(file.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()))),
              "Equipment worksheet fixture");
    }
    Worksheets tables(path.string());
    auto data = fixture();
    auto &holder = data.holders[10];
    holder.type = OBJECT_TYPE_CREATURE;
    holder.eventScript = "on_equip";
    holder.combatantType = CREATURE_TYPE_COMBATANT;
    std::map<std::string,InventoryItem> records;
    auto &piece = records["teeth"];
    piece.base = 8;
    piece.resource = piece.tag = "teeth";
    piece.traits = ItemTraits{0,false,7,false};
    piece.price = InventoryItem::Price{4,4};
    // A visual-only property ignores the gameplay effect column.
    piece.grouping.emplace().properties = {{11,1},{12,3},{13,2}};
    AreaContext ctx;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.owner.id = 10;
    ctx.area.id = 3;
    ctx.area.locals.integers["area_id"] = 9;
    ctx.templateInventory = &data;
    ctx.itemTemplates = &records;
    ctx.worksheets = &tables;
    ctx.allocateItem = [](unsigned i){ return 90+i; };
    ActiveEffects active;
    ctx.effects = &active;
    ctx.nextEffectId = 56;
    ctx.scriptEffects = true;
    ctx.handler = "start";
    Scripts scripts;
    scripts.add("start",Program{}.integer(-1).integer(INVENTORY_SLOT_BITE)
        .integer(0).text("").integer(1).self().text("teeth",true).call(212,5)
        .self().call(392,4).record("equipped")
        .integer(0).self().call(386,2)
        .self().integer(INVENTORY_SLOT_MAIN).call(401,2).call(136,1).record("material").bytes());
    scripts.add("on_apply",Program{}.integer(0).integer(1012).self().call(177,3).record("seen")
        .call(681,0).call(612,1).call(358,1).record("source_slot").bytes());
    scripts.add("on_equip",Program{}.eventArg(0).call(358,1).record("nested_slot")
        .integer(0).integer(1012).self().call(177,3).record("active").bytes());
    auto effects = scripts.dispatch(ctx,{EVENT_TYPE_SPAWN,~0u});
    Locals locals;
    effects.applyLocals(10,locals);
    check(effects.locals.at(0).value == 0 && effects.locals.at(2).value == 1 &&
          locals.integers.at("source_slot") == INVENTORY_SLOT_BITE && locals.integers.at("active") == 1,
          "Equipment properties run in order before EQUIP and see the newly worn item");
    active.applyChanges(effects.applications,{});
    active.discardFinished(5000);
    const auto &bonuses = active.byOwner.at(10);
    check(bonuses.size() == 2 && bonuses[0].creator == 90 && bonuses[0].id == 56 &&
          bonuses[1].id == 57 && bonuses[0].durationType == 4 && effects.nextEffectId == 58 &&
          bonuses[0].integers == std::vector<int>{14,9} &&
          bonuses[0].floats == std::vector<float>{1.5f,1.f} &&
          bonuses[1].floats == std::vector<float>{.5f,2.f},"Equipment property power, source and duration");
    auto clear = Program{}.self(false).integer(0).integer(1012).self().call(593,4).run(ctx);
    check(clear.removals.empty(),"Ordinary script removal cannot strip synchronized equipment effects");
    check(locals.integers.at("nested_slot") == INVENTORY_SLOT_BITE && locals.integers.at("equipped") == 1
          && locals.integers.at("material") == 11,"Nested equipment delivery and area scaling");
    const auto &pending = effects.templateInventoryChanges;
    check(holder.equipped.empty() && !data.find(90) && data.equipped(10,0,~0u,&pending) == 90
          && data.hasDroppable(10,&pending) && data.list(10,0,0,"",false,&pending).empty()
          && data.list(10,2,0,"",false,&pending) == std::vector<unsigned>{90},"Staged ownership");
    auto stale = data;
    stale.holders.at(10).activeSet = 1;
    reject([&] { stale.apply({},{},pending); });
    data.apply({},{},pending);
    data.validate();
    check(data.equipped(10,0) == 90 && holder.itemsScaled && data.find(90)->material == 11,
          "Committed equipment");
    InventoryChanges next;
    data.scaleEquipment(10,4,0,ctx,effects,next);
    data.scaleEquipment(10,0,9,ctx,effects,next);
    check(data.find(90,&next)->material == 12,"Explicit rescale and automatic scaling only once");

    Scripts strip;
    strip.add("start",Program{}.self().integer(INVENTORY_SLOT_BITE).call(401,2)
        .self().call(393,2).record("success")
        .self().integer(INVENTORY_SLOT_BITE).call(401,2).self().call(393,2).record("repeat").bytes());
    strip.add("on_remove",Program{}.integer(0).integer(1012).self().call(177,3).record("remaining").bytes());
    strip.add("on_equip",Program{}.eventArg(0).call(358,1).record("slot_now")
        .integer(0).call(108,0).call(113,2).record("slot_before")
        .call(108,0).call(111,1).record("event").bytes());
    holder.capacity=0;
    auto full=strip.dispatch(ctx,{EVENT_TYPE_SPAWN,~0u});
    check(!full.locals.at(0).value && full.removals.empty() && full.templateInventoryChanges.empty(),
          "A full backpack leaves the equipment and modifiers in place");
    holder.capacity=1;
    auto empty=strip.dispatch(ctx,{EVENT_TYPE_SPAWN,~0u});
    check(empty.removals.size()==2 && empty.removals[0].equipment && empty.removals[1].equipment &&
          empty.locals.at(0).value==1 && empty.locals.at(1).value==0,
          "Unequip removes owned item effects in order");
    Locals delivered;
    empty.applyLocals(10,delivered);
    check(delivered.integers.at("success")==1 && !delivered.integers.at("repeat") &&
          delivered.integers.at("slot_before")==INVENTORY_SLOT_BITE &&
          delivered.integers.at("slot_now")==INVENTORY_SLOT_INVALID &&
          delivered.integers.at("event")==EVENT_TYPE_UNEQUIP && empty.queued.empty(),
          "Unequip callback sees the previous slot, cleared equipment and no inventory grant event");
    auto denied=empty.removals;
    denied.front().equipment=false;
    reject([&] { active.validateRemovals(denied); });
    check(data.equipped(10,0)==90 && holder.backpack.empty(),"No mutation before unequip commit");
    active.applyChanges({},empty.removals);
    data.apply({},{},empty.templateInventoryChanges);
    data.validate();
    check(data.equipped(10,0)==~0u && holder.backpack==std::vector<unsigned>{90} &&
          data.find(90)->material==11 && bonuses[0].invalid && bonuses[1].invalid,
          "Unequip retires the item effects and returns the same item to the backpack");
}

void grants()
{
    auto data = fixture();
    auto &party = data.holders.at(data.party);
    party.capacity = 2;
    auto &stack = data.items.at(20);
    stack.ability = 200000;
    stack.grouping.emplace();
    auto quest = stack;
    quest.id = 0;
    quest.plot = true;
    quest.resource = quest.tag = "quest";
    quest.maximum = 0;
    quest.stack = 1;
    auto edible = stack;
    edible.id = 0;
    edible.resource = "food";
    edible.stack = 1;
    const std::map<std::string,InventoryItem> records{{"quest",quest},{"food",edible}};
    AreaContext ctx;
    ctx.handler = "test";
    ctx.owner.id = ctx.hero = ctx.controlled = 5;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.party = {{5,"hero"}};
    ctx.itemTemplates = &records;
    ctx.inventory = &data;
    ctx.lookupObject = [](unsigned) -> const ScriptObject * { return nullptr; };
    ctx.allocateItem = [](unsigned index){ return 80+index; };
    auto grant = Program{}.integer(0).integer(1).text("reward").integer(1).self()
        .text("QUEST.uti",true).call(212,6).call(207,1).record("type");
    auto effects = grant.run(ctx);
    Locals locals;
    effects.applyLocals(5,locals);
    auto &pending = effects.inventoryChanges;
    check(locals.integers.at("type") == OBJECT_TYPE_ITEM && data.count(5,"reward",&pending) == 1 &&
          !data.find(80) && data.find(80,&pending) && !data.find(80,&pending)->droppable,
          "Read pending quest item");
    check(effects.issuedIds == std::vector<unsigned>{80} &&
          pending.addedItems() == std::vector<unsigned>{80} && effects.queued.size() == 1 &&
          effects.queued[0].event.type == EVENT_TYPE_INVENTORY_ADDED && effects.queued[0].recipient == 5 &&
          effects.queued[0].event.objects.at(0) == 80,"Quest item notification");
    auto duplicate = data;
    duplicate.items[80] = quest;
    reject([&]{duplicate.apply({},{},pending);});
    auto stale = data;
    stale.holders.at(4).plot.clear();
    reject([&]{stale.apply({},{},pending);});
    data.apply({},{},pending);
    data.validate();
    check(party.plot.back() == 80 && data.count(5,"reward") == 1,"Commit plot reward");
    reject([&]{grant.run(ctx);});
    ctx.allocateItem = [](unsigned index){ return 81+index; };
    // A script can grant items above capacity. The first stack fills
    // a partial stack and the second merges with the staged one.
    effects = Program{}.integer(0).text("").integer(105).self().text("food",true)
        .call(212,5).call(206,1).record("merged").run(ctx);
    check(effects.issuedIds == std::vector<unsigned>({81,82}) &&
          pending.addedItems() == std::vector<unsigned>{81} &&
          data.find(20,&pending)->stack == 99 && data.find(81,&pending)->stack == 13 &&
          data.find(20)->stack == 7 && !data.find(82,&pending),"Stacked reward");
    unsigned next=80;
    const std::set<unsigned> reserved{80,83};
    check(previewObjectId(next,reserved,2)==84,"Preview ignored reserved IDs");
    reject([&]{validateIssuedIds(effects,next,{});});
    reject([&]{validateIssuedIds(effects,next,{80,82});});
    validateIssuedIds(effects,next,reserved);
    check(next==80,"Validation advanced the allocator");
    commitIssuedIds(effects,next);
    check(next==83 && previewObjectId(next,reserved)==84,"Reused merged grant");
    next=90;
    commitIssuedIds(effects,next);
    check(next==90,"Transition rewound allocation");
    reject([&]{previewObjectId(~0u-1,{~0u-1});});
    data.apply({},{},pending);
    data.validate();
    check(party.backpack.size() == 3 && data.find(81)->stack == 13,"Over-capacity script grant");
    InventoryChanges replacement;
    auto extra = quest;
    extra.id = 83;
    extra.tag = "reward";
    data.insert(5,extra,replacement);
    check(data.first(5,"reward",&replacement) == 83,"Group insertion order");
    data.removeByTag(5,"reward",1,replacement);
    check(replacement.addedItems().empty() && replacement.removedItems().empty(),"Reclaimed pending grant");
    data.apply({},{},replacement);
    data.validate();
    check(data.first(5,"reward") == 80,"Remove staged grant");
    InventoryChanges removal;
    data.removeByTag(5,"reward",1,removal);
    check(removal.removedItems() == std::vector<unsigned>{80} && removal.addedItems().empty(),
          "Remove a previously committed grant");
}

void recruitment()
{
    Inventory global, placed;
    for (auto *inventory : {&global,&placed}) {
        inventory->module = 2;
        inventory->area = 3;
        inventory->party = 4;
        inventory->holders[4].type = OBJECT_TYPE_PARTY;
    }
    global.holders[5] = {OBJECT_TYPE_CREATURE,4};
    placed.holders[9] = {OBJECT_TYPE_CREATURE,~0u,0,{{22,0,0}},{20},{21}};
    placed.holders.at(9).money = 12;
    for (unsigned id : {20u,21u,22u}) {
        auto &item = placed.items[id];
        item.id = id;
        item.tag = std::to_string(id);
        item.plot = id == 21;
        item.stack = 1;
    }
    auto &npc = placed.templateActors[9];
    npc.id = 9;
    npc.tag = "recruit";
    npc.immortal = false;
    npc.autoLevel = 1;
    Snapshot snapshot;
    snapshot.money = 40;
    snapshot.moduleId = 2;
    snapshot.areaId = 3;
    snapshot.partyId = 4;
    snapshot.party.push_back({{5,"hero"}});
    snapshot.pool.emplace();
    snapshot.pool->push_back({{5,"hero"},FOLLOWER_STATE_ACTIVE,true});
    snapshot.pool->front().charType = 0;
    snapshot.autoLevelDefault = 0;
    AreaContext ctx;
    ctx.handler = "recruit";
    ctx.owner.id = 9;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.inventory = &global;
    ctx.templateInventory = &placed;
    ctx.charType = [](unsigned) { return 0u; };
    ctx.package = [](unsigned) { return 7; };
    auto bind = [&] { bindParty(ctx,snapshot,[](unsigned) { return GroupMember{15}; }); };
    bind();
    snapshot.hostility.set(0,15,1);
    PerceptionState perception;
    ctx.perception = &perception;
    perception.perceived[5].insert(9);
    placed.holders.at(9).noPermanentDeath = true;
    check(!Program{}.self().call(184,1).record("can_die").run(ctx).locals.at(0).value,
          "Protected non-party creature");
    placed.holders.at(9).noPermanentDeath = false;
    auto effects = Program{}.text("diagnostic").call(674,1).text("profile").call(174,1)
        .text("background").call(361,1).scalar(15.f).integer(12).text("debug").call(81,3)
        .self().call(184,1).record("can_die")
        .self().call(400,1).record("before")
        .self().call(165,1).record("hostile")
        .integer(1).self().call(706,2)
        .integer(2).self().call(144,2)
        .integer(1).self().call(147,2)
        .integer(0).self().call(769,2)
        .text("party.ncs",true).self().call(122,2)
        .integer(1).self().call(220,2)
        .integer(1).self().call(218,2)
        .scalar(2.5f).self().call(342,2)
        .integer(3).self().call(766,2)
        .integer(-1).self().call(222,2)
        .call(513,0)
        .self().call(165,1).record("joined")
        .self().call(400,1).record("after")
        .self().call(398,1).record("size")
        .self().call(146,1).record("locked")
        .self().call(768,1).record("follow")
        .self().call(219,1).record("immortal")
        .self().call(217,1).record("plot")
        .self().call(183,1).record("rank")
        .self().call(317,1).record("package")
        .self().call(384,1).record("auto")
        .self().call(184,1).record("recruited")
        .run(ctx);
    std::vector<int> values;
    for (auto &entry : effects.locals) values.push_back(entry.value);
    check(values == std::vector<int>{1,0,1,0,2,2,1,0,1,1,3,7,0,0},"Staged follower queries");
    check(effects.requestAutoSave && effects.actorUpdates.at(9).heartbeat == 2.5f &&
          effects.actorUpdates.at(9).aiLevel == -1,"Follower notifications");
    auto stale = placed;
    stale.items.erase(22);
    reject([&] { validatePartyUpdate(effects,snapshot,global,&stale); });
    validatePartyUpdate(effects,snapshot,global,&placed);
    check(snapshot.party.size() == 1 && placed.items.size() == 3 &&
          snapshot.money == 40 && placed.holders.at(9).money == 12 &&
          !global.holders.count(9),"Party preflight mutated history");
    applyParty(effects,snapshot,global,&placed);
    check(snapshot.party.size() == 2 && snapshot.party.back().id == 9 &&
          snapshot.money == 52 && !global.holders.at(9).money &&
          snapshot.party.back().immortal == true && snapshot.pool->back().membership.group == 0 &&
          global.holders.at(9).eventScript == "party" && global.holders.at(9).rank == 3 &&
          global.holders.at(9).shared == 4 && global.holders.at(9).equipped.front().id == 22 &&
          global.holders.at(4).backpack == std::vector<unsigned>{20} &&
          global.holders.at(4).plot == std::vector<unsigned>{21} && placed.templateActors.empty() &&
          placed.items.empty(),"Companion and backpack transfer");
    bind();
    for (auto &member : snapshot.party)
        member.properties.push_back({PROPERTY_DEPLETABLE_HEALTH,25,0,25,25});
    auto switched = Program{}.self().call(815,1).self().call(714,1).record("active")
        .integer(0).self().call(814,2).self().call(714,1).record("disabled")
        .call(168,0).call(714,1).record("next").run(ctx);
    check(switched.locals.at(0).value && !switched.locals.at(1).value && switched.locals.at(2).value &&
          switched.partyUpdate && switched.partyUpdate->controlled == 5 &&
          switched.partyUpdate->selected == std::vector<unsigned>{5},"Staged control handover");
    applyParty(switched,snapshot,global,&placed);
    bind();
    check(!global.holders.at(9).controllable && ctx.controlled == 5 && ctx.leader == 5,
          "Control disabled without roster change");
    auto primary = Program{}.self().call(815,1).run(ctx);
    applyParty(primary,snapshot,global,&placed);
    bind();
    check(global.holders.at(9).controllable && ctx.controlled == 9 && ctx.leader == 5 &&
          ctx.hero == 5 && ctx.selected == std::vector<unsigned>{9},"Scripted primary selection");
    for (auto &member : snapshot.party) member.properties.front().current = 0;
    auto wipe = Program{}.integer(0).self().call(814,2).run(ctx);
    check(!wipe.partyUpdate && wipe.actorUpdates.at(9).controllable == false,
          "No living replacement during wipe");
    for (auto &member : snapshot.party) member.properties.front().current = 25;
    const auto &tactics = global.holders.at(9).tactics;
    check(tactics && tactics->enabled && tactics->entries.size() == 4 && tactics->preset == 0,
          "Default party tactics");
    Scripts presets;
    presets.add("recruit",Program{}.integer(3).self().call(367,2)
        .integer(3).self().call(367,2).integer(11).self().call(366,2)
        .integer(3).self().call(366,2).self().call(365,1).record("current")
        .self().call(772,1).record("rows").bytes());
    presets.add("party",Program{}.self().call(365,1).record("previous")
        .integer(6).self().call(773,2).bytes());
    auto load = presets.dispatch(ctx,{EVENT_TYPE_LOAD_TACTICS_PRESET,9});
    check(load.locals.size() == 3 && load.locals.at(0).value == 0 && load.locals.at(1).value == 3 &&
          load.locals.at(2).value == 6 && tactics->presetIds.empty(),"Nested tactics preset delivery");
    applyParty(load,snapshot,global,&placed);
    check(tactics->entries.size() == 6 && tactics->preset == 3 &&
          tactics->presetIds == std::vector<int>{3},"Commit companion tactics");
    ctx.autoSaveEnabled = false;
    auto pause = Program{}.integer(5).self().call(706,2).self().call(343,1).call(513,0).run(ctx);
    validatePartyUpdate(pause,snapshot,global,&placed);
    applyParty(pause,snapshot,global,&placed);
    check(snapshot.reserve.size() == 1 && snapshot.party.size() == 1 &&
          snapshot.reserve.front().followerState == 5 && !pause.requestAutoSave &&
          pause.actorUpdates.at(9).heartbeat == 0.f,"Inactive follower remains in pool");
    bind();
    auto leave = Program{}.integer(0).self().call(706,2).run(ctx);
    validatePartyUpdate(leave,snapshot,global,&placed);
    applyParty(leave,snapshot,global,&placed);
    check(snapshot.reserve.empty() && snapshot.pool->size() == 1 &&
          snapshot.money == 52 && !placed.holders.at(9).money &&
          !global.holders.count(9) && global.items.size() == 2 &&
          placed.holders.at(9).shared == ~0u && placed.items.count(22) &&
          placed.templateActors.at(9).immortal == true,"Departure preserves gear and shared rewards");
}

void edits()
{
    auto data = fixture();
    for (auto &[id,item] : data.items) {
        item.grouping.emplace();
        if (item.traits) item.traits->hasRunes = false;
        if (!item.maximum) item.stack = 1;
    }
    data.items.at(21).traits->hasRunes = true;
    data.items.at(20).ability = 200000;
    data.items.at(21).price = InventoryItem::Price{100,150};
    AreaContext ctx;
    ctx.handler = "inventory";
    ctx.owner.id = ctx.hero = ctx.controlled = 5;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.party = {{5,"hero"}};
    ctx.inventory = &data;
    AreaEvent event{1,2};
    event.objects = {20,21,22,23};
    auto storeEvent = event;
    storeEvent.objects = {8,7,~0u};
    check(Program().eventArg(0).call(447,1).eventArg(1).call(447,1).eventArg(2).call(447,1)
          .run(ctx,storeEvent).openStores == std::vector<unsigned>{8},"Only stores open the merchant UI");
    check(Program().eventArg(1).call(291,1).record("price").run(ctx,event).locals[0].value == 150,
          "Script item value");
    auto changes = Program()
        .integer(9).eventArg(0).call(137,2)
        .integer(9).eventArg(1).call(137,2)
        .eventArg(0).call(136,1).record("changed")
        .eventArg(1).call(136,1).record("socketed")
        .run(ctx,event);
    check(changes.locals[0].value == 9 && changes.locals[1].value == 4 &&
          data.items.at(20).material == 4 && data.holders.at(4).backpack.front() == 20,
          "Staged material and socket guard");
    check(data.list(5,0,0,{},true,&changes.inventoryChanges) == std::vector<unsigned>{21,20},
          "Reinserted backpack item order");
    data.apply({},{},changes.inventoryChanges);
    check(data.items.at(20).material == 9 && data.holders.at(4).backpack.back() == 20,
          "Material commit");
    reject([&]{ data.apply({{20,true}},{},changes.inventoryChanges); });
    check(!data.items.at(20).indestructible,"Stale inventory edit was not atomic");
    reject([&]{ Program().integer(9).eventArg(3).call(137,2).run(ctx,event); });
    reject([&]{ Program().integer(1).text("twins").self().call(379,3).run(ctx); });
    InventoryChanges partial;
    auto ops = data.removeByTag(5,"twins",3,partial);
    check(ops.size() == 1 && ops.front().split && ops.front().count == 3 &&
          data.count(5,"twins",&partial) == 5 && data.count(5,"twins") == 8,
          "Split stack visible to pending queries");
    data.apply({},{},partial);
    auto remove = Program()
        .text("twins").self().call(379,2)
        .text("twins").self().call(380,2).record("equipped")
        .eventArg(0).call(300,1).record("removed")
        .run(ctx,event);
    check(remove.locals[0].value == 1 && !remove.locals[1].value &&
          remove.queued.size() == 1 && remove.queued[0].recipient == 5 &&
          remove.queued[0].event.type == EVENT_TYPE_INVENTORY_REMOVED &&
          remove.queued[0].event.objects.at(0) == 20 && data.items.at(20).stack == 4,
          "Unlimited removal keeps gear and notifies controlled actor");
    data.apply({},{},remove.inventoryChanges);
    data.validate();
    check(!data.find(20) && data.first(5,"twins") == 23,"Destruction and equipment fallback");
    data.items.at(21).tag = data.items.at(22).tag = "quest";
    data.items.at(22).stack = 4;
    data.items.at(22).maximum = 20;
    InventoryChanges quest;
    ops = data.removeByTag(5,"quest",2,quest);
    check(ops.size() == 2 && ops[0].count == 1 && ops[1].count == 2 &&
          data.count(5,"quest",&quest) == 2,"Plot removal uses full original count");
    data.apply({},{},quest);
    data.validate();
    auto stack = fixture();
    auto &a = stack.items.at(20);
    auto &b = stack.items.at(21);
    a.traits->hasRunes = false;
    a.grouping.emplace();
    b = a;
    b.id = 21;
    b.material = 5;
    b.stack = 95;
    InventoryChanges merge;
    stack.setMaterial(20,5,merge);
    check(stack.find(20,&merge)->stack == 3 && stack.find(21,&merge)->stack == 99,
          "Material re-add fills existing stack");
    stack.apply({},{},merge);
    stack.validate();
    b.stack = 50;
    InventoryChanges complete;
    stack.setMaterial(20,5,complete);
    stack.apply({},{},complete);
    stack.validate();
    check(!stack.find(20) && b.stack == 53 && stack.holders.at(4).backpack.size() == 1,
          "Successful merge consumes source");
}

void commands()
{
    auto data = fixture();
    AreaContext ctx;
    ctx.handler = "query";
    ctx.owner.id = ctx.hero = ctx.controlled = 5;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.party = {{5,"hero"}};
    ctx.inventory = &data;
    AreaEvent event{1,2};
    event.objects = {20,21,22,23,24,26};
    auto slots = Program().eventArg(0).call(358,1).record("bag")
                    .eventArg(3).call(358,1).record("active")
                    .eventArg(4).call(358,1).record("inactive")
                    .eventArg(5).call(358,1).record("bite")
                    .self(false).call(358,1).record("absent").run(ctx,event);
    check(slots.locals.at(0).value == INVENTORY_SLOT_INVALID && slots.locals.at(1).value == INVENTORY_SLOT_MAIN &&
          slots.locals.at(2).value == INVENTORY_SLOT_INVALID && slots.locals.at(3).value == INVENTORY_SLOT_BITE &&
          slots.locals.at(4).value == INVENTORY_SLOT_INVALID, "Active wearer lookup");
    auto traits = Program().eventArg(0).call(368,1).record("unique")
                    .eventArg(1).call(641,1).record("stealable")
                    .eventArg(1).call(368,1).record("ordinary")
                    .eventArg(1).call(369,1).record("progression").run(ctx,event);
    check(traits.locals.at(0).value == 2 && traits.locals.at(1).value == 1 &&
          traits.locals.at(2).value == 0 && traits.locals.at(3).value == 36, "Item template and saved flags");
    reject([&] { Program().eventArg(2).call(368,1).run(ctx,event); });
    auto sizes = Program().self(false).call(404,1).record("before")
                     .self().integer(140).call(405,2)
                     .self(false).call(404,1).record("after")
                     .self(false).integer(-1).call(405,2)
                     .self().call(404,1).record("minimum").run(ctx,event);
    check(sizes.locals.at(0).value == 70 && sizes.locals.at(1).value == 125 &&
          sizes.locals.at(2).value == 1 && data.holders.at(4).capacity == 70,
          "Controlled actor inventory size bounds");
    data.apply({},sizes.capacities);
    check(data.holders.at(4).capacity == 1 &&
          Program().self().call(404,1).record("live").run(ctx).locals.at(0).value == 1,
          "Shared party bag limit");
    auto queries = Program().text("twins").self().call(380,2).record("count")
                    .text("twins").self().call(675,2).call(300,1).record("stack")
                    .eventArg(0).call(299,1).record("max")
                    .eventArg(1).call(300,1).record("single")
                    .eventArg(1).call(646,1).record("damaged")
                    .eventArg(2).call(217,1).record("plot")
                    .eventArg(0).call(295,1).record("drop")
                    .eventArg(0).call(136,1).record("material")
                    .eventArg(0).call(190,1).record("ability")
                    .eventArg(0).call(208,1).call(104,1).record("blank")
                    .eventArg(0).call(206,1).record("valid")
                    .eventArg(0).call(207,1).record("type")
                    .text("twins").integer(0).integer(1).self().call(180,4).call(708,1).record("all")
                    .integer(1).text("").integer(0).integer(0).self().call(180,5).call(708,1).record("bag")
                    .self().integer(INVENTORY_SLOT_MAIN).call(401,2).call(135,1).record("equipped")
                    .self().integer(INVENTORY_SLOT_RING1).call(401,2).call(206,1).record("missing")
                    .self(false).call(135,1).record("invalid")
                    .run(ctx,event);
    std::vector<int> values;
    for (auto &v : queries.locals) values.push_back(v.value);
    check(values == std::vector<int>{8,7,99,1,1,1,1,4,12,0,1,OBJECT_TYPE_ITEM,2,2,1,0,0},
          "Inventory VM results");
    auto writes = Program().integer(1).eventArg(0).call(377,2)
                    .eventArg(0).call(378,1).record("during")
                    .integer(0).eventArg(0).call(377,2)
                    .eventArg(0).call(378,1).record("after").run(ctx,event);
    check(!data.items.at(20).indestructible && writes.locals.at(0).value == 1 &&
          writes.locals.at(1).value == 0 &&
          writes.indestructible == std::vector<std::pair<unsigned,bool>>{{20,true},{20,false}},
          "Transactional item changes");
    data.validateChanges({{20,true}},{{4,70}});
    reject([&] { data.validateChanges({{20,true}},{{5,70}}); });
    reject([&] { data.validateChanges({{20,true}},{{4,126}}); });
    reject([&] { data.apply({{20,true}},{{4,70},{4,0}}); });
    check(data.holders.at(4).capacity == 1 && !data.items.at(20).indestructible,
          "Inventory preflight or rejected capacity change altered live data");
    reject([&] { data.apply({{20,true},{~0u,false}}); });
    check(!data.items.at(20).indestructible, "Failed item update leaked");
    data.apply({{20,true}});
    check(Program().eventArg(0).call(378,1).record("live").run(ctx,event).locals.at(0).value == 1,
          "Committed item update was lost");
    ctx.lookupObject = [&](unsigned id) -> const ScriptObject * {
        return id == ctx.owner.id ? &ctx.owner : nullptr;
    };
    ctx.owner.id = 101; // streamed creature without gear records
    reject([&] { Program().text("twins").self().call(380,2).run(ctx); });
    Inventory placed;
    placed.module = data.module;
    placed.area = data.area;
    placed.party = data.party;
    placed.holders[4].type = OBJECT_TYPE_PARTY;
    auto &holder = placed.holders[101];
    holder.type = OBJECT_TYPE_CREATURE;
    holder.backpack = {102};
    holder.capacity = 8;
    holder.eventScript = "placement";
    holder.combatantType = CREATURE_TYPE_COMBATANT;
    auto &actor = placed.templateActors[101];
    actor.id = 101;
    actor.abilities = {1234};
    actor.activeModals.emplace();
    actor.immortal = true;
    actor.race = 3;
    auto &extra = placed.items[102];
    extra = data.items.at(21);
    extra.id = 102;
    extra.grouping.emplace();
    placed.validate();
    ctx.templateInventory = &placed;
    ctx.actorMetadata = [&](unsigned id) -> const ItemHolder * {
        return id == 103 || id == 5 ? &holder : nullptr;
    };
    check(ctx.holder(5) == &data.holders.at(5) && ctx.holder(103) == &holder &&
          ctx.inventoryOf(20) == &data && ctx.inventoryOf(102) == &placed &&
          eventHandler(ctx,event) == "placement","Saved and template ownership");
    event.objects = {20,102};
    const auto drops = Program()
        .eventArg(0).call(296,1)
        .integer(-1).eventArg(1).call(296,2)
        .self().call(296,1)
        .eventArg(0).call(295,1).record("saved_drop")
        .eventArg(1).call(295,1).record("placed_drop").run(ctx,event);
    check(!drops.locals.at(0).value && drops.locals.at(1).value &&
          data.items.at(20).droppable && !placed.items.at(102).droppable,"Staged item drop flags");
    data.apply({},{},drops.inventoryChanges);
    placed.apply({},{},drops.templateInventoryChanges);
    check(!data.items.at(20).droppable && placed.items.at(102).droppable,"Committed item drop flags");
    reject([&] { data.apply({},{},drops.inventoryChanges); });
    auto mixed = Program().self().call(763,1).record("combatant")
        .self().call(219,1).record("immortal")
        .self().call(269,1).record("race")
        .integer(1234).self().call(252,2).record("known")
        .integer(1234).self().call(726,2).record("active")
        .integer(0).eventArg(0).call(377,2)
        .integer(1).eventArg(1).call(377,2)
        .eventArg(0).call(378,1).record("saved")
        .eventArg(1).call(378,1).record("placed")
        .self().integer(25).call(405,2)
        .self().call(404,1).record("capacity")
        .text("other").self().call(379,2)
        .text("other").self().call(380,2).record("remaining").run(ctx,event);
    values.clear();
    for (auto &v : mixed.locals) values.push_back(v.value);
    check(values == std::vector<int>{CREATURE_TYPE_COMBATANT,1,3,1,0,0,1,25,0} &&
          mixed.inventoryChanges.empty() && mixed.capacities.empty() &&
          !mixed.templateInventoryChanges.empty() && mixed.indestructible.size() == 1 &&
          mixed.templateIndestructible.size() == 1 && placed.find(102) && data.items.at(20).indestructible,
          "Mixed source reads and isolated writes");
    placed.apply(mixed.templateIndestructible,mixed.templateCapacities,mixed.templateInventoryChanges);
    check(!placed.find(102) && holder.capacity == 25 && data.items.at(20).indestructible,
          "Committing template edits changed the primary inventory");
    ctx.templateInventory = nullptr;
    ctx.owner.id = 5;
    ctx.inventory = nullptr;
    reject([&] { Program().self().integer(INVENTORY_SLOT_MAIN).call(401,2).run(ctx); });
}
} // namespace

int main() try
{
    ownership();
    treasure();
    statue();
    equip();
    grants();
    recruitment();
    edits();
    commands();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
