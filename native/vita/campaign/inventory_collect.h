#pragma once

#include "inventory.h"
#include "utf.h"
#include "worksheets.h"
#include "data/resources.h"
#include "convert/gff3.h"
#include "Gff4/FieldIds.h"
#include "Game/ScriptConstants.h"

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

    const Template &definition(const std::string &resource)
    {
        const auto name = data::lower(resource) + ".uti";
        if (auto cached = templates.find(name); cached != templates.end()) return cached->second;
        require(!resource.empty() && game.contains(name), "Missing saved item template");
        const auto bytes = game.read(name);
        const convert::Gff3 item(bytes,"UTI V3.2");
        const auto row = item.record();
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
        if (auto it = row.find("LocalizedName"); it != row.end()) {
            // CResGFF::ReadFieldCExoLocString uses the first literal
            // when present, otherwise the talk-table string reference.
            require(it->second.word(0) == 12, "Expected GFF 3.2 localized item name");
            const size_t at = it->second.word(8);
            const auto span = item.values.sub(at+4,item.values.word(at));
            entry.name.id = span.word(0);
            if (span.word(4)) {
                const auto size = span.word(12);
                require(size <= 2048, "Item name exceeds limit");
                const auto literal = span.ascii(16,size);
                detail::Text text;
                for (unsigned char ch : literal) {
                    if (!ch) break;
                    text.push(ch);
                }
                entry.name.literal = text.take();
                entry.name.hasLiteral = true;
            }
        }
        return templates.emplace(name,std::move(entry)).first->second;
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
        entry.droppable = source.droppable;
        entry.damaged = source.damaged;
        if (row.has(SavegameItemStealable))
            entry.traits->stealable = row.number(SavegameItemStealable) != 0;
        auto name = source.name;
        if (row.has(SavegameObjectName)) {
            if (row.kind(SavegameObjectName) == 14) {
                auto text = row.text(SavegameObjectName);
                if (!text.empty()) name = {name.id,std::move(text),true};
            } else name = row.localized(SavegameObjectName,1024);
        }
        entry.nameId = name.hasLiteral && name.literal.empty() ? ~0u : name.id;
        entry.nameOverride = std::move(name.literal);
        entry.stack = int(row.number(ItemStackSize));
        entry.maximum = int(tables.number(6,entry.base,0x39974122).value_or(0));
        entry.ability = int(row.number(ItemAbilityID));
        if (row.has(SavegameItemMaterialType)) entry.material = int(row.number(SavegameItemMaterialType));
        if (row.has(SavegameObjectPlot)) entry.plot = row.number(SavegameObjectPlot) != 0;
        if (row.has(SavegameItemDamaged)) entry.damaged = row.number(SavegameItemDamaged) != 0;
        if (row.has(SavegameItemDroppable)) entry.droppable = row.number(SavegameItemDroppable) != 0;
        if (row.has(SavegameItemIndestructible)) entry.indestructible = row.number(SavegameItemIndestructible) != 0;
        return id;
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

    Inventory collect(Row root, Row area)
    {
        using namespace Gff4::FieldId;
        Inventory result;
        const auto party = root.child(SavegamePartyList);
        result.party = party.number(ObjectID);
        result.module = root.child(SavegameCampaign).number(ObjectID);
        result.area = area.number(ObjectID);
        holder(result,party,ScriptConst::OBJECT_TYPE_PARTY);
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
