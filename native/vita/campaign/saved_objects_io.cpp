#include "saved_objects.h"
#include "actor_io.h"
#include "indexed_pack.h"
#include "inventory_io.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <set>

namespace dao::vita::campaign {
namespace {
using binary::Writer;
using binary::Reader;
using binary::require;
constexpr unsigned magic = 0x314f5644; // DVO1
constexpr unsigned inventoryMagic = 0x31425644; // DVB1 optional per-slot extension
constexpr unsigned maxObjects = 32768;

void putLocals(Writer &out, const Locals &locals)
{
    auto put = [&](const auto &rows, auto emit) {
        out.count(rows);
        for (const auto &[name,value] : rows) {
            out.write(name);
            emit(value);
        }
    };
    auto integer = [&](unsigned v) { out.number(v); };
    auto text = [&](const auto &v) { out.write(v); };
    put(locals.integers, integer);
    put(locals.reals, [&](float v) { out.scalar(v); });
    put(locals.objects, integer);
    put(locals.strings, text);
    put(locals.resources, text);
}

Locals getLocals(Reader &in)
{
    Locals locals;
    auto get = [&](auto &rows, auto read) {
        for (auto n = in.count(65536); n; --n) {
            auto key = in.text();
            require(!key.empty() && key.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == key.npos);
            require(rows.emplace(std::move(key), read()).second);
        }
    };
    get(locals.integers, [&] { return int(in.number()); });
    get(locals.reals, [&] { return in.scalar(); });
    get(locals.objects, [&] { return in.number(); });
    get(locals.strings, [&] {
        auto value = in.read<std::string>(65536);
        require(value.find('\0') == value.npos);
        return value;
    });
    get(locals.resources, [&] { return in.text(); });
    return locals;
}

void putObject(Writer &out, const SavedObject &o)
{
    out.number(o.id);
    out.number(o.type);
    out.number(o.sourceIndex);
    out.write(o.tag);
    out.write(o.resource);
    out.write(o.script);
    unsigned mask = 0, bit = 1;
    auto mark = [&](const auto &field) {
        if (field) mask |= bit;
        bit <<= 1;
    };
    mark(o.position);
    mark(o.orientation);
    mark(o.active);
    mark(o.plot);
    mark(o.interactive);
    mark(o.plotGiver);
    mark(o.immortal);
    mark(o.ghost);
    mark(o.statue);
    mark(o.poolAvailable);
    mark(o.group);
    mark(o.team);
    mark(o.state);
    mark(o.stealth);
    mark(o.deathTime);
    mark(o.health);
    mark(o.areaEffectAbility);
    out.number(mask);
    if (o.position) {
        out.scalar(o.position->x);
        out.scalar(o.position->y);
        out.scalar(o.position->z);
    }
    if (o.orientation) for (auto v : *o.orientation) out.scalar(v);
    for (const auto &flag : {o.active,o.plot,o.interactive,o.plotGiver,o.immortal,o.ghost,o.statue,o.poolAvailable})
        if (flag) out.number(*flag);
    if (o.group) out.number(*o.group);
    for (const auto &word : {o.team,o.state,o.stealth,o.deathTime}) if (word) out.number(*word);
    if (o.health) out.scalar(*o.health);
    if (o.areaEffectAbility) out.number(*o.areaEffectAbility);
}

SavedObject getObject(Reader &in)
{
    SavedObject o;
    o.id = in.number();
    o.type = int(in.number());
    switch (o.type) {
    case ScriptConst::OBJECT_TYPE_PLACEABLE: case ScriptConst::OBJECT_TYPE_CREATURE:
    case ScriptConst::OBJECT_TYPE_TRIGGER: case ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT:
    case ScriptConst::OBJECT_TYPE_WAYPOINT: case ScriptConst::OBJECT_TYPE_STORE:
    case ScriptConst::OBJECT_TYPE_SOUND: break;
    default: require(false);
    }
    o.sourceIndex = in.count(maxObjects);
    o.tag = in.text();
    o.resource = in.text();
    o.script = in.text();
    unsigned fields = in.count(131071);
    auto present = [&] {
        bool value = fields & 1;
        fields >>= 1;
        return value;
    };
    if (present()) o.position = world::Point{in.scalar(), in.scalar(), in.scalar()};
    if (present()) for (auto &v : o.orientation.emplace()) v = in.scalar();
    for (auto flag : {&o.active,&o.plot,&o.interactive,&o.plotGiver,&o.immortal,&o.ghost,&o.statue,&o.poolAvailable})
        if (present()) *flag = bool(in.count(1));
    if (present()) o.group = in.number();
    for (auto word : {&o.team,&o.state,&o.stealth,&o.deathTime}) if (present()) *word = int(in.number());
    if (present()) o.health = in.scalar();
    if (present()) {
        require(o.type == ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT);
        o.areaEffectAbility = int(in.number());
    }
    return o;
}

void putActor(Writer &out, const Actor &actor)
{
    out.number(actor.race);
    out.number(actor.gender);
    binary::putTraits(out, actor);
    binary::putStats(out, actor.saved);
    out.count(actor.abilities);
    for (int ability : actor.abilities) out.number(ability);
    out.number(bool(actor.activeModals));
    if (actor.activeModals) {
        out.count(*actor.activeModals);
        for (auto id : *actor.activeModals) out.number(id);
    }
}

Actor getActor(Reader &in, const SavedObject &o)
{
    Actor actor;
    actor.id = o.id;
    actor.tag = o.tag.empty() ? o.resource : o.tag;
    actor.race = int(in.number());
    actor.gender = int(in.number());
    require(actor.race >= -1 && actor.race <= 255 && actor.gender >= -1 && actor.gender <= 255);
    if (o.position) actor.position = std::array<float,3>{o.position->x,o.position->y,o.position->z};
    actor.stealth = o.stealth;
    binary::getTraits(in, actor);
    require(actor.team == o.team && actor.immortal == o.immortal);
    binary::getStats(in, actor.saved);
    for (auto n = in.count(65536); n; --n) actor.abilities.push_back(int(in.number()));
    if (in.count(1)) {
        auto &modals = actor.activeModals.emplace();
        for (auto n = in.count(4096); n; --n) modals.push_back(int(in.number()));
    }
    return actor;
}

world::Bytes put(const SavedObjects &s)
{
    Writer out;
    out.number(s.module);
    out.number(s.area);
    out.write(s.areaTag);
    out.number(s.gui);
    out.number(s.lastPin);
    out.write(s.primary);
    out.write(s.secondary);
    out.count(s.maps);
    for (const auto &map : s.maps) {
        out.number(map.id);
        out.write(map.tag);
        out.write(map.playerArea);
        out.count(map.pins);
        for (const auto &pin : map.pins) {
            out.number(pin.id);
            out.write(pin.tag);
            out.number(pin.state);
            out.number(pin.lastState);
            out.number(pin.activatedOnce);
            out.number(pin.recent);
            out.number(pin.name);
        }
        for (auto path : {&map.before,&map.after}) {
            out.count(*path);
            for (auto p : *path) {
                out.scalar(p[0]);
                out.scalar(p[1]);
            }
        }
    }
    out.count(s.objects);
    unsigned serialized = 0;
    for (const auto &o : s.objects) {
        putObject(out, o);
        const auto *actor = s.findActor(o.id);
        out.number(bool(actor));
        if (actor) {
            require(actor->id == o.id);
            putActor(out, *actor);
            ++serialized;
        }
    }
    require(serialized == s.actors.size());
    out.count(s.locals);
    for (const auto &[id,state] : s.locals) {
        out.number(id);
        putLocals(out, state);
    }
    if (s.inventory) {
        require(s.inventory->area == s.area && s.inventory->module == s.module);
        Writer rows;
        binary::putInventory(rows,*s.inventory);
        out.number(inventoryMagic);
        out.write(rows.bytes);
    }
    require(out.bytes.size() <= binary::maximumSize);
    return std::move(out.bytes);
}

SavedObjects get(const world::Bytes &bytes)
{
    Reader in{bytes};
    SavedObjects s;
    std::set<unsigned> ids;
    auto unique = [&](unsigned id) {
        require(id != ~0u && ids.insert(id).second);
        return id;
    };
    s.module = unique(in.number());
    s.area = unique(in.number());
    s.areaTag = in.text();
    require(!s.areaTag.empty());
    s.gui = in.number();
    s.lastPin = in.number();
    s.primary = in.text();
    s.secondary = in.text();
    std::set<std::string> mapNames;
    for (auto n = in.count(1024); n; --n) {
        auto &map = s.maps.emplace_back();
        map.id = unique(in.number());
        map.tag = in.text();
        require(mapNames.insert(map.tag).second);
        map.playerArea = in.text();
        std::set<std::string> pins;
        for (auto k = in.count(16384); k; --k) {
            auto &pin = map.pins.emplace_back();
            pin.id = unique(in.number());
            pin.tag = in.text();
            require(pins.insert(pin.tag).second);
            pin.state = int(in.number());
            pin.lastState = int(in.number());
            require(pin.state >= -128 && pin.state <= 127 && pin.lastState >= -128 && pin.lastState <= 127);
            pin.activatedOnce = in.count(1);
            pin.recent = in.count(1);
            pin.name = in.number();
        }
        for (auto path : {&map.before,&map.after})
            for (auto k = in.count(65536); k; --k) path->push_back({in.scalar(),in.scalar()});
    }
    std::set<std::pair<int,unsigned>> provenance;
    for (auto n = in.count(maxObjects); n; --n) {
        auto &o = s.objects.emplace_back(getObject(in));
        unique(o.id);
        require(provenance.emplace(o.type,o.sourceIndex).second);
        if (in.count(1)) {
            require(o.type == ScriptConst::OBJECT_TYPE_CREATURE);
            s.actors.emplace(o.id, getActor(in, o));
        }
    }
    for (auto n = in.count(maxObjects+512); n; --n) {
        auto id = in.number();
        // A saved party actor can carry locals without being an ARE row.
        require(id != ~0u && s.locals.emplace(id, getLocals(in)).second);
    }
    if (in.pos != bytes.size()) {
        require(in.number() == inventoryMagic);
        auto rows = in.read<world::Bytes>(binary::maximumSize);
        Reader ext{rows};
        s.inventory = binary::getInventory(ext,s.module,s.area);
        require(ext.pos == rows.size());
        unique(s.inventory->party);
        for (const auto &[id,item] : s.inventory->items) unique(id);
        for (const auto &[id,holder] : s.inventory->holders)
            if (holder.shared != ~0u) unique(id);
        std::size_t matched = 1; // party
        for (const auto &o : s.objects) {
            const auto row = s.inventory->holders.find(o.id);
            if (o.type == ScriptConst::OBJECT_TYPE_CREATURE ||
                o.type == ScriptConst::OBJECT_TYPE_PLACEABLE ||
                o.type == ScriptConst::OBJECT_TYPE_STORE) {
                require(row != s.inventory->holders.end() && row->second.type == o.type);
                ++matched;
            } else require(row == s.inventory->holders.end());
        }
        for (const auto &[id,holder] : s.inventory->holders)
            if (holder.shared != ~0u) ++matched;
        require(matched == s.inventory->holders.size());
    }
    require(in.pos == bytes.size());
    return s;
}
} // namespace

world::Bytes SavedObjects::encode(const std::vector<SavedObjects> &saves)
{
    return binary::pack(magic, saves, put);
}

SavedObjects SavedObjects::read(const std::string &path, unsigned snapshot)
{
    return get(binary::unpack(magic, path, snapshot));
}
} // namespace dao::vita::campaign
