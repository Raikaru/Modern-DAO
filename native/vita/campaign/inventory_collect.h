#pragma once

#include "inventory.h"
#include "utf.h"
#include "worksheets.h"
#include "data/resources.h"
#include "convert/gff3.h"
#include "Gff4/FieldIds.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>

namespace dao::vita::campaign::saved {
class InventoryCollector {
    using Row = data::Gff::Record;
    const data::Installation &game;
    const Worksheets &tables;
    struct Template {
        int base{};
        data::Gff::Localized name;
        ItemTraits traits;
        bool droppable{}, damaged{};
    };
    std::map<std::string,Template> templates;

    static void require(bool ok, const char *message)
    {
        if (!ok) throw std::runtime_error(message);
    }

    static data::Gff::Localized templateName(const convert::Gff3 &source, data::View field)
    {
        // CResGFF::ReadFieldCExoLocString uses the first literal when
        // present and retains the template's talk-table reference.
        require(field.word(0) == 12, "Expected GFF 3.2 localized name");
        const std::size_t at = field.word(8);
        const auto span = source.values.sub(at+4,source.values.word(at));
        data::Gff::Localized name;
        name.id = span.word(0);
        if (span.word(4)) {
            const auto size = span.word(12);
            require(size <= 2048, "Template name exceeds limit");
            const auto literal = span.ascii(16,size);
            detail::Text text;
            for (unsigned char ch : literal) {
                if (!ch) break;
                text.push(ch);
            }
            name.literal = text.take();
            name.hasLiteral = true;
        }
        return name;
    }

    template<class T> static void displayName(T &entry, Row row, data::Gff::Localized name = {})
    {
        using namespace Gff4::FieldId;
        if (row.has(SavegameObjectName)) {
            if (row.kind(SavegameObjectName) == 14) {
                // CCObject::LoadFromSave replaces text only for nonempty
                // strings. A TlkString replaces the full name instead.
                auto text = row.text(SavegameObjectName);
                if (!text.empty()) name = {name.id,std::move(text),true};
            } else name = row.localized(SavegameObjectName,1024);
        }
        entry.nameId = name.hasLiteral && name.literal.empty() ? ~0u : name.id;
        entry.nameOverride = std::move(name.literal);
    }

    const Template &definition(const std::string &resource)
    {
        const auto name = data::lower(resource) + ".uti";
        if (auto cached = templates.find(name); cached != templates.end()) return cached->second;
        require(!resource.empty() && game.contains(name), "Missing saved item template");
        const auto bytes = game.read(name);
        const convert::Gff3 item(bytes,"UTI V3.2");
        const auto row = item.record();
        return templates.emplace(name,itemDefinition(item,row)).first->second;
    }

    static Template itemDefinition(const convert::Gff3 &item, const convert::Gff3::Record &row)
    {
        const auto field = row.at("BaseItem");
        require(field.word(0) == 5 || field.word(0) == 4, "Invalid item base type");
        Template entry;
        entry.base = int(field.word(8));
        auto byte = [&](const char *name) -> std::uint8_t {
            auto it = row.find(name);
            if (it == row.end()) return 0;
            require(it->second.word(0) == 0, "Expected item byte field");
            return it->second.get<std::uint8_t>(8);
        };
        entry.traits = {byte("Unique"),byte("Stealable") != 0};
        if (auto it = row.find("MaterialProgress"); it != row.end()) {
            require(it->second.word(0) == 5, "Expected material progression integer");
            entry.traits.materialProgression = int(it->second.word(8));
        }
        entry.droppable = byte("Droppable") != 0;
        entry.damaged = byte("Damaged") != 0;
        if (auto it = row.find("LocalizedName"); it != row.end())
            entry.name = templateName(item,it->second);
        return entry;
    }

    unsigned item(Inventory &state, Row row)
    {
        using namespace Gff4::FieldId;
        const auto id = row.number(ObjectID);
        auto [it,added] = state.items.try_emplace(id);
        require(added,"Repeated inventory object");
        auto &entry = it->second;
        entry.id = id;
        entry.resource = row.text(TemplateResRef);
        if (row.has(SavegameObjectTag)) entry.tag = row.text(SavegameObjectTag);
        if (entry.tag.empty()) entry.tag = entry.resource;
        const auto &source = definition(entry.resource);
        entry.base = source.base;
        entry.traits = source.traits;
        entry.traits->hasRunes = false;
        if (row.has(ItemSubitemsResRefs)) {
            for (const auto &rune : row.strings(ItemSubitemsResRefs,256,8192)) {
                if (rune.empty()) continue;
                require(game.contains(data::lower(rune) + ".uti"), "Missing rune template");
                entry.traits->hasRunes = true;
            }
        }
        entry.droppable = source.droppable;
        entry.damaged = source.damaged;
        if (row.has(SavegameItemStealable))
            entry.traits->stealable = row.number(SavegameItemStealable) != 0;
        displayName(entry,row,source.name);
        entry.stack = int(row.number(ItemStackSize));
        entry.maximum = int(tables.number(6,entry.base,0x39974122).value_or(0));
        entry.ability = int(row.number(ItemAbilityID));
        if (row.has(ItemBaseCost) && row.has(ItemCost))
            entry.price = InventoryItem::Price{int(row.number(ItemBaseCost)),int(row.number(ItemCost))};
        if (row.has(ItemProperties) && row.has(ItemPropertyPowers) && row.has(SavegameItemInfinite) &&
            row.has(SavegameItemIrremovable)) {
            auto &group = entry.grouping.emplace();
            group.irremovable = row.number(SavegameItemIrremovable) != 0;
            group.infinite = row.number(SavegameItemInfinite) != 0;
            const auto ids = row.integers(ItemProperties);
            const auto powers = row.integers(ItemPropertyPowers);
            require(ids.size == powers.size && ids.size <= 4096,"Invalid saved item powers");
            // CCItem::AddProperty retains the first power for each property.
            std::map<int,int> values;
            for (size_t i=0; i<ids.size; i+=4)
                values.emplace(ids.get<std::int32_t>(i),powers.get<std::int32_t>(i));
            group.properties.assign(values.begin(),values.end());
        }
        if (row.has(SavegameItemMaterialType)) entry.material = int(row.number(SavegameItemMaterialType));
        if (row.has(SavegameObjectPlot)) entry.plot = row.number(SavegameObjectPlot) != 0;
        if (row.has(SavegameItemDamaged)) entry.damaged = row.number(SavegameItemDamaged) != 0;
        if (row.has(SavegameItemDroppable)) entry.droppable = row.number(SavegameItemDroppable) != 0;
        if (row.has(SavegameItemIndestructible)) entry.indestructible = row.number(SavegameItemIndestructible) != 0;
        return id;
    }

    static bool present(Row row, unsigned key)
    {
        return row.has(key) && (!(row.kind(key) & 0x20000000u) || row.get<unsigned>(key) != ~0u);
    }

    static void loadActionData(ActionData &result, Row data)
    {
        using namespace Gff4::FieldId;
        auto values = data.integers(SavegameDataarrayInt);
        for (std::size_t i=0; i<values.size; i+=4) result.integers.push_back(values.get<std::int32_t>(i));
        values = data.floats(SavegameDataarrayFloat);
        for (std::size_t i=0; i<values.size; i+=4) result.floats.push_back(values.get<float>(i));
        values = data.blob(SavegameDataarrayBool);
        for (std::size_t i=0; i<values.size; ++i) result.flags.push_back(values.get<std::uint8_t>(i));
        values = data.words(SavegameDataarrayOID);
        for (std::size_t i=0; i<values.size; i+=4) result.objects.push_back(values.word(i));
        result.strings = data.strings(SavegameDataarrayString,4096,65536);
        for (const auto key : {SavegameDataarrayVector,SavegameDataarrayQuaternion})
            require(!data.has(key) || data.get<unsigned>(key) == ~0u, "Unsupported saved command transform");
    }
    static ActorCommand command(Row row)
    {
        using namespace Gff4::FieldId;
        ActorCommand result;
        result.type = int(row.number(SavegameCommandCommandid));
        result.isStatic = row.number(SavegameCommandStatic) != 0;
        result.playerIssued = row.has(SavegameCommandPlayerIssued) && row.number(SavegameCommandPlayerIssued);
        // Command::Read leaves SavegameCommandID alone. The host assigns
        // a fresh sequence on insertion into the live command pool.
        if (present(row,SavegameCommandData)) loadActionData(result,row.child(SavegameCommandData));
        return result;
    }
    static SavedSubAction subAction(Row row)
    {
        using namespace Gff4::FieldId;
        SavedSubAction result;
        result.type = int(row.number(SavegameSubactionID));
        result.uninterruptible = row.number(SavegameSubactionCoreSubaction) != 0;
        result.interruptable = row.number(SavegameSubactionCoreInterruptable);
        result.elapsedMs = int(row.number(SavegameSubactionTimeIndex));
        result.lastTimeIndex = int(row.number(SavegameSubactionLastTimeIndex));
        result.durationMs = int(row.number(SavegameSubactionLength));
        if (row.has(SaveNameSubactionStartTime)) result.startDelayMs = int(row.number(SaveNameSubactionStartTime));
        if (present(row,SavegameSubactionData)) loadActionData(result,row.child(SavegameSubactionData));
        return result;
    }

    static SavedTactics loadTactics(Row row)
    {
        using namespace Gff4::FieldId;
        SavedTactics tactics;
        if (!row.has(SavegameTacticsHasTable) || !row.number(SavegameTacticsHasTable)) return tactics;
        require(present(row,SavegameTacticsTable),"Missing saved party tactics");
        const auto table = row.child(SavegameTacticsTable);
        tactics.enabled = table.has(SavegameTacticsEnabled) && table.number(SavegameTacticsEnabled);
        if (table.has(SavegameTacticsList)) for (auto entry : table.children(SavegameTacticsList)) {
            auto get = [&](unsigned key,unsigned missing = 0u) {
                return entry.has(key) ? entry.number(key) : missing;
            };
            tactics.entries.push_back({
                get(SavegameTacticEntryEnabled) != 0,
                int(get(SavegameTacticEntryTarget)), int(get(SavegameTacticEntryCondition)),
                int(get(SavegameTacticEntryCommand)), int(get(SavegameTacticEntryCommandParam)),
                get(SavegameTacticEntryTargetObjectID,~0u), get(SavegameTacticEntryConditionObjectID,~0u),
                entry.has(SavegameTacticEntryCommandItemTag) ? entry.text(SavegameTacticEntryCommandItemTag) : ""
            });
        }
        return tactics;
    }

    void loadCreature(ItemHolder &actor, Row row)
    {
        using namespace Gff4::FieldId;
        actor.tactics = loadTactics(row);
        actor.pooledCreature = row.has(SavegameCreaturePoolName) &&
                               !row.text(SavegameCreaturePoolName).empty();
        if (row.has(SavegameBodybagID)) actor.bodyBagId = row.number(SavegameBodybagID);
        if (row.has(SavegameCreatureItemsScaled)) actor.itemsScaled = row.number(SavegameCreatureItemsScaled) != 0;
        if (row.has(SavegameCreatureIsStatue)) actor.statue = row.number(SavegameCreatureIsStatue) != 0;
        if (row.has(SavegameCreatureRoamCenter)) {
            const auto v = row.get<std::array<float,3>>(SavegameCreatureRoamCenter);
            actor.roam.center = {v[0],v[1],v[2]};
        }
        if (row.has(SavegameCreatureRoamRadius))
            actor.roam.radius = row.get<float>(SavegameCreatureRoamRadius);
        if (row.has(SavegameMoney)) actor.money = int(row.number(SavegameMoney));
        if (present(row,SavegameAppearance)) {
            const auto appearance = row.child(SavegameAppearance);
            const float value = appearance.has(SavegameAppearanceGore)
                ? appearance.get<float>(SavegameAppearanceGore) : 0.f;
            require(std::isfinite(value),"Invalid creature appearance");
            actor.gore = std::clamp(value,0.f,1.f);
        }
        if (row.has(SavegameObjectPlot)) actor.plotObject = row.number(SavegameObjectPlot) != 0;
        if (row.has(SavegameCreatureRank)) actor.rank = int(row.number(SavegameCreatureRank));
        if (row.has(SavegameCreatureClassRankList)) {
            auto &classes = actor.classRanks.emplace();
            for (auto r : row.children(SavegameCreatureClassRankList))
                classes[int(r.number(SavegameCreatureClassID))] = int(r.number(SavegameCreatureClassRank));
        }
        if (present(row,SavegameCurrentActionQueue) && row.has(SavegameCommandList)) {
            auto &orders = actor.orders.emplace();
            auto active = row.child(SavegameCurrentActionQueue);
            if (present(active,SavegameCurrentCommand)) orders.current = command(active.child(SavegameCurrentCommand));
            if (active.has(SavegameSubactionList)) {
                auto &steps = orders.subactions.emplace();
                for (auto step : active.children(SavegameSubactionList)) steps.push_back(subAction(step));
            }
            for (auto entry : row.children(SavegameCommandList)) orders.pending.push_back(command(entry));
        }
        if (row.has(Orientation)) {
            require(row.kind(Orientation) == 13, "Invalid creature orientation");
            actor.orientation = row.get<std::array<float,4>>(Orientation);
        }
        if (row.has(SavegameObjectEventScript)) {
            auto script = data::lower(row.text(SavegameObjectEventScript));
            if (!script.empty()) actor.eventScript = std::move(script);
        }
        const auto name = row.has(TemplateResRef) ? data::lower(row.text(TemplateResRef)) + ".utc" : "";
        if (name.empty() || !game.contains(name)) {
            displayName(actor,row);
        } else {
            const auto bytes = game.read(name);
            const convert::Gff3 source(bytes,"UTC V3.2");
            const auto root = source.record();
            auto label = root.find("LocName");
            if (label != root.end()) displayName(actor,row,templateName(source,label->second));
            else displayName(actor,row);
            readCreature(actor,source,root);
        }
        if (row.has(SavegameCreatureNoPermDeath))
            actor.noPermanentDeath = row.number(SavegameCreatureNoPermDeath) != 0;
        if (row.has(SavegameCreatureControllable))
            actor.controllable = row.number(SavegameCreatureControllable) != 0;
    }

    static void readCreature(ItemHolder &actor, const convert::Gff3 &source, const convert::Gff3::Record &root)
    {
        actor.packageAI = 0;
        actor.templateWeaponsDrawn = false;
        if (auto it = root.find("TreasureCategory"); it != root.end()) {
            require(it->second.word(0) == 5,"Invalid creature treasure category");
            actor.treasureCategory = int(it->second.word(8));
        }
        if (auto it = root.find("NoPermDeath"); it != root.end()) {
            require(it->second.word(0) == 0,"Invalid creature permanent death flag");
            actor.noPermanentDeath = (it->second.word(8) & 255u) != 0;
        }
        if (auto it = root.find("WeaponsDrawn"); it != root.end()) {
            require(it->second.word(0) == 0,"Invalid creature weapon posture");
            actor.templateWeaponsDrawn = (it->second.word(8) & 255u) != 0;
        }
        if (auto it = root.find("PackageAI"); it != root.end()) {
            require(it->second.word(0) == 5,"Invalid creature AI package");
            actor.packageAI = int(it->second.word(8));
        }
        if (!actor.rank) {
            actor.rank = 0;
            if (auto it = root.find("Rank"); it != root.end()) {
                require(it->second.word(0) == 5, "Invalid creature rank");
                actor.rank = int(it->second.word(8));
            }
        }
        actor.combatantType = ScriptConst::CREATURE_TYPE_COMBATANT;
        if (auto it = root.find("Combatant"); it != root.end()) {
            require(it->second.word(0) == 5, "Invalid creature combatant type");
            actor.combatantType = int(it->second.word(8));
        }
        if (!actor.eventScript) {
            actor.eventScript.emplace();
            if (auto it = root.find("EventScript"); it != root.end()) {
                const auto &field = it->second;
                require(field.word(0) == 11, "Expected a creature event resource");
                const auto at = std::size_t(field.word(8));
                actor.eventScript = data::lower(source.values.ascii(at+1,source.values.get<std::uint8_t>(at)));
            }
        }
        // CCObject::LoadFromStruct inserts entries in the template's
        // 'EnabledEvents' list into its disabledEvents set.
        auto table = root.find("EventScripts");
        if (table == root.end()) return;
        require(table->second.word(0) == 14, "Invalid creature event table");
        const auto events = source.record(table->second.word(8));
        auto list = events.find("EnabledEvents");
        if (list == events.end()) return;
        require(list->second.word(0) == 15, "Invalid creature event list");
        const auto first = std::size_t(list->second.word(8));
        const auto count = source.lists.word(first);
        require(count <= 4096, "Too many creature events");
        auto entries = source.lists.sub(first+4,4*count);
        for (unsigned i=0; i<count; ++i) {
            auto entry = source.record(entries.word(4*i));
            auto id = entry.find("EventId");
            if (id != entry.end()) {
                require(id->second.word(0) == 5, "Invalid creature event type");
                actor.disabledEvents.push_back(int(id->second.word(8)));
            }
        }
    }

    void holder(Inventory &state, Row row, int type, bool shares = false)
    {
        using namespace Gff4::FieldId;
        const auto id = row.number(ObjectID);
        auto [it,added] = state.holders.try_emplace(id);
        require(added,"Repeated inventory owner");
        auto &owner = it->second;
        owner.type = type;
        if (row.has(SavegameMaxItems)) owner.capacity = int(row.number(SavegameMaxItems));
        auto list = [&](unsigned field, auto &dest) {
            if (row.has(field)) for (auto current : row.children(field)) dest.push_back(item(state,current));
        };
        if (shares) owner.shared = state.party;
        else if (type == ScriptConst::OBJECT_TYPE_PLACEABLE) list(SavegameItems,owner.backpack);
        else if (type == ScriptConst::OBJECT_TYPE_STORE) list(SavegameStoreItemList,owner.backpack);
        else {
            list(SavegameBackpack,owner.backpack);
            list(SavegamePlotItems,owner.plot);
        }
        if (type == ScriptConst::OBJECT_TYPE_CREATURE) loadCreature(owner,row);
        if (row.has(SavegameObjectTreasureGroup))
            owner.treasureCategory = int(row.number(SavegameObjectTreasureGroup));
        if (type==ScriptConst::OBJECT_TYPE_PLACEABLE && row.has(SavegameObjectRank))
            owner.rank = int(row.number(SavegameObjectRank));
        if (type != ScriptConst::OBJECT_TYPE_CREATURE) return;
        if (row.has(SavegameEquipmentActiveSet)) owner.activeSet = row.number(SavegameEquipmentActiveSet);
        if (row.has(SavegameEquipmentItems))
            for (auto current : row.children(SavegameEquipmentItems)) {
                require(current.kind(Position) == 10, "Missing saved slot");
                const auto pos = current.get<std::array<float,3>>(Position);
                // ItemLocation::SaveItemList serializes Equipment's slot
                // and weapon-set pair as the first two vector coordinates.
                require(pos[0] >= 0 && pos[0] < 255 && std::trunc(pos[0]) == pos[0] &&
                        (pos[1] == 0 || pos[1] == 1), "Invalid saved slot");
                owner.equipped.push_back({item(state,current), unsigned(pos[0]), unsigned(pos[1])});
            }
    }

public:
    InventoryCollector(const data::Installation &sources, const Worksheets &sheets)
        : game(sources), tables(sheets) {}

    static ItemHolder templateHolder(const convert::Gff3 &source, const convert::Gff3::Record &row)
    {
        ItemHolder actor;
        actor.type = ScriptConst::OBJECT_TYPE_CREATURE;
        if (auto it = row.find("LocName"); it != row.end()) {
            auto name = templateName(source,it->second);
            actor.nameId = name.hasLiteral && name.literal.empty() ? ~0u : name.id;
            actor.nameOverride = std::move(name.literal);
        }
        readCreature(actor,source,row);
        return actor;
    }

    static InventoryItem templateItem(const convert::Gff3 &source, const convert::Gff3::Record &row)
    {
        auto base = itemDefinition(source,row);
        InventoryItem item;
        item.nameId = base.name.hasLiteral && base.name.literal.empty() ? ~0u : base.name.id;
        item.nameOverride = std::move(base.name.literal);
        item.base = base.base;
        item.traits = base.traits;
        item.droppable = base.droppable;
        item.damaged = base.damaged;
        return item;
    }

    Inventory collect(Row root, Row area)
    {
        using namespace Gff4::FieldId;
        Inventory result;
        const auto party = root.child(SavegamePartyList);
        result.party = party.number(ObjectID);
        result.module = root.child(SavegameCampaign).number(ObjectID);
        result.area = area.number(ObjectID);
        holder(result,party,ScriptConst::OBJECT_TYPE_PARTY);
        if (party.has(SavegamePartyApprovalList)) {
            for (const auto &entry : party.children(SavegamePartyApprovalList)) {
                const auto id = entry.number(SavegamePartyApprovalID);
                auto &value = result.approvals[id];
                // CCParty enables the record then applies the saved delta.
                value.adjust(int(entry.number(SavegamePartyApprovalLevel)));
                if (entry.has(SavegamePartyApprovalDesc)) {
                    auto text = entry.localized(SavegamePartyApprovalDesc,1024);
                    value.description = text.id;
                    value.literal = std::move(text.literal);
                }
            }
        }
        holder(result,root.child(SavegamePlayerchar).child(SavegamePlayerCharChar),
               ScriptConst::OBJECT_TYPE_CREATURE,true);
        for (auto actor : party.children(SavegamePartyPoolMembers))
            holder(result,actor,ScriptConst::OBJECT_TYPE_CREATURE,true);
        for (auto actor : area.children(SavegameAreaCreatures))
            holder(result,actor,ScriptConst::OBJECT_TYPE_CREATURE);
        for (auto target : area.children(SavegameAreaPlaceables))
            holder(result,target,ScriptConst::OBJECT_TYPE_PLACEABLE);
        if (area.has(SavegameAreaStores)) for (auto store : area.children(SavegameAreaStores))
            holder(result,store,ScriptConst::OBJECT_TYPE_STORE);
        result.validate();
        return result;
    }
};
} // namespace dao::vita::campaign::saved
