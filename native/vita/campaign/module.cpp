#include "module.h"
#include "pack_io.h"
#include "Game/ScriptConstants.h"

#include <algorithm>

namespace dao::vita::campaign {
namespace {
using binary::require;
constexpr unsigned magic = 0x314d5644; // DVM1
constexpr unsigned hasPackages = 0x80000000u;
constexpr unsigned hasChunks = 0x40000000u;
constexpr unsigned hasCutsceneEnds = 0x20000000u;

std::string sceneName(std::string_view name)
{
    std::string lower(name);
    for (auto &c : lower) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    return lower;
}

template<class Map, class Write>
void writeMap(binary::Writer &output, const Map &map, Write write)
{
    output.count(map);
    for (auto &[key, value] : map) {
        output.write(key);
        write(value);
    }
}

template<class Map, class Read>
void readMap(binary::Reader &input, Map &map, Read read)
{
    for (unsigned n = input.count(16384); n; --n) {
        auto key = input.text();
        require(!key.empty() && key.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos);
        require(map.emplace(std::move(key), read()).second);
    }
}

void writeTravelMap(binary::Writer &out, const Map &map)
{
    auto position = [&](MapPoint p) {
        out.number(p.x);
        out.number(p.y);
    };
    out.write(map.resource);
    out.write(map.tag);
    out.number(map.type);
    out.count(map.pins);
    for (auto &pin : map.pins) {
        out.write(pin.tag);
        out.write(pin.area);
        out.write(pin.waypoint);
        position(pin.position);
        out.number(pin.state);
        out.number(pin.terrain);
        out.number(pin.type);
        out.number(pin.name);
        out.number(pin.tooltip);
    }
    out.count(map.trails);
    for (auto &trail : map.trails) {
        out.write(trail.first);
        out.write(trail.second);
        out.count(trail.path);
        for (auto p : trail.path) position(p);
    }
}

Map readTravelMap(binary::Reader &in)
{
    auto position = [&] { return MapPoint{int(in.number()), int(in.number())}; };
    Map map;
    map.resource = in.text();
    require(world::resourceName(map.resource));
    map.tag = in.text();
    map.type = in.count(255);
    for (unsigned n = in.count(4096); n; --n) {
        MapPin pin{in.text(), in.text(), in.text(), position(),
                   in.count(255), in.count(255), in.count(255), in.number(), in.number()};
        map.pins.push_back(std::move(pin));
    }
    for (unsigned n = in.count(65536); n; --n) {
        MapTrail trail{in.text(), in.text(), {}};
        for (unsigned k = in.count(65536); k; --k) trail.path.push_back(position());
        map.trails.push_back(std::move(trail));
    }
    return map;
}
} // namespace

void NamedObjects::add(std::string_view tag, unsigned id)
{
    if (id == ~0u) throw std::runtime_error("Invalid named object");
    slots_[std::string(tag.substr(0, 64))].push_back(id);
}

bool NamedObjects::remove(std::string_view tag, unsigned id)
{
    const auto it = slots_.find(tag.substr(0, 64));
    if (it == slots_.end()) return false;
    auto &ids = it->second;
    const auto slot = std::find(ids.rbegin(), ids.rend(), id);
    if (slot == ids.rend()) return false;
    ids.erase(slot.base() - 1);
    if (ids.empty()) slots_.erase(it);
    return true;
}

unsigned NamedObjects::find(std::string_view tag, int offset) const
{
    const auto it = slots_.find(tag.substr(0, 64));
    if (it == slots_.end() || std::size_t(offset) >= it->second.size()) return ~0u;
    return it->second[it->second.size() - 1 - std::size_t(offset)];
}

Signal Module::charStage(unsigned module)
{
    return {module, module, {ScriptConst::EVENT_TYPE_MODULE_GETCHARSTAGE, module, {}, module}};
}

std::vector<Signal> Module::initialEvents(unsigned module, bool restored)
{
    std::vector<Signal> pending;
    pending.push_back({module, module, {ScriptConst::EVENT_TYPE_MODULE_LOAD}});
    if (!restored) pending.push_back({module, module, {ScriptConst::EVENT_TYPE_MODULE_START}});
    return pending;
}

ScriptObject Module::instantiate(unsigned id) const
{
    if (id == ~0u) throw std::runtime_error("Invalid module ID");
    ScriptObject result;
    result.id = id;
    result.type = ScriptConst::OBJECT_TYPE_MODULE;
    result.active = true;
    result.locals = defaults;
    return result;
}

void Module::bindCutscenes(AreaContext &context) const
{
    if (!context.hasCutscene) context.hasCutscene = [this](std::string_view name) {
        return cutscenes.count(sceneName(name)) != 0;
    };
    if (!context.cutsceneEndScript) context.cutsceneEndScript = [this](std::string_view name) {
        const auto key = sceneName(name);
        if (!cutsceneEnds || !cutscenes.count(key)) throw UnsupportedScript("Missing cutscene metadata");
        auto it = cutsceneEnds->find(key);
        return it == cutsceneEnds->end() ? std::string{} : it->second;
    };
}

AreaEffects Module::finishCutscene(AreaContext context, std::string_view resource) const
{
    bindCutscenes(context);
    if (!context.packages && packages) context.packages = &*packages;
    auto end = context.cutsceneEndScript(resource);
    if (end.empty()) return {};
    return scripts.standalone(context,std::move(end));
}

AreaEffects Module::receive(AreaContext context, const Signal &signal) const
{
    if (signal.recipient != context.module.id || signal.recipient == ~0u ||
        context.module.id == context.area.id || context.module.type != ScriptConst::OBJECT_TYPE_MODULE)
        throw std::runtime_error("Wrong module event recipient");
    // CCModule::RunEventScript executes with the module as OBJECT_SELF.
    // The sender lives in event.creator and may already be unloaded.
    context.owner = context.module;
    if (!context.packages && packages) context.packages = &*packages;
    bindCutscenes(context);
    context.handler = signal.event.script.empty() ? handler : signal.event.script;
    const auto suffix = context.handler.find('.');
    if (suffix != std::string::npos && world::equal(context.handler.substr(suffix), ".ncs"))
        context.handler.resize(suffix);
    return scripts.dispatch(context, signal.event);
}

world::Bytes Module::encode() const
{
    binary::Writer out;
    out.number(magic);
    out.write(arrival.areaList);
    out.write(arrival.area);
    for (auto p : {arrival.position, arrival.facing}) {
        out.scalar(p.x);
        out.scalar(p.y);
        out.scalar(p.z);
    }
    out.write(handler);
    out.write(clientHandler);
    auto number = [&](unsigned v) { out.number(v); };
    auto text = [&](const auto &v) { out.write(v); };
    writeMap(out, defaults.integers, number);
    writeMap(out, defaults.reals, [&](float v) { out.scalar(v); });
    writeMap(out, defaults.strings, text);
    writeMap(out, defaults.resources, text);
    writeMap(out, defaults.objects, number);
    out.count(maps);
    for (auto &map : maps) writeTravelMap(out, map);
    out.count(cutscenes);
    for (auto &cut : cutscenes) out.write(cut);
    require(scripts.resources().size() <= 4096);
    out.number(unsigned(scripts.resources().size()) | (packages ? hasPackages : 0) |
               (chunkLayouts.empty() ? 0 : hasChunks) | (cutsceneEnds ? hasCutsceneEnds : 0));
    for (const auto &[name,code] : scripts.resources()) {
        out.write(name);
        out.write(code);
    }
    if (packages) {
        out.count(*packages);
        for (const auto &name : *packages) out.write(name);
    }
    if (!chunkLayouts.empty()) {
        out.count(chunkLayouts);
        for (const auto &layout : chunkLayouts) out.write(layout);
    }
    if (cutsceneEnds) writeMap(out,*cutsceneEnds,text);
    require(out.bytes.size() <= binary::maximumSize);
    return std::move(out.bytes);
}

Module Module::decode(const world::Bytes &bytes)
{
    binary::Reader in{bytes};
    require(bytes.size() <= binary::maximumSize && in.number() == magic);
    Module result;
    result.arrival.areaList = in.text();
    result.arrival.area = in.text();
    require(world::resourceName(result.arrival.areaList) && !result.arrival.area.empty());
    auto point = [&] { return world::Point{in.scalar(), in.scalar(), in.scalar()}; };
    result.arrival.position = point();
    result.arrival.facing = point();
    result.handler = in.text();
    result.clientHandler = in.text();
    auto text = [&] { return in.text(); };
    readMap(in, result.defaults.integers, [&] { return int(in.number()); });
    readMap(in, result.defaults.reals, [&] { return in.scalar(); });
    readMap(in, result.defaults.strings, text);
    readMap(in, result.defaults.resources, text);
    readMap(in, result.defaults.objects, [&] { return in.number(); });
    for (auto n = in.count(256); n; --n) result.maps.push_back(readTravelMap(in));
    for (auto n = in.count(8192); n; --n) {
        auto cut = in.text();
        require(cut.size() > 4 && cut.substr(cut.size()-4) == ".cut" &&
                world::resourceName(cut.substr(0, cut.size()-4)) && result.cutscenes.insert(cut).second);
    }
    const auto descriptor = in.number();
    const auto count = descriptor & ~(hasPackages | hasChunks | hasCutsceneEnds);
    require(count && count <= 4096);
    for (auto n = count; n; --n) {
        auto name = in.text();
        result.scripts.add(std::move(name), in.read<world::Bytes>(1u << 20));
    }
    if (descriptor & hasPackages) {
        auto &packages = result.packages.emplace();
        for (auto n = in.count(4096); n; --n) {
            auto name = in.text();
            require(!name.empty() && name.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == name.npos);
            packages.push_back(std::move(name));
        }
    }
    if (descriptor & hasChunks) {
        for (auto n = in.count(4096,1); n; --n) {
            auto layout = in.text();
            require(world::resourceName(layout) && result.chunkLayouts.insert(layout).second);
        }
    }
    if (descriptor & hasCutsceneEnds) {
        auto &ends = result.cutsceneEnds.emplace();
        readMap(in,ends,text);
        for (const auto &[name,script] : ends)
            require(result.cutscenes.count(name) && result.scripts.resources().count(script));
    }
    require(in.pos == bytes.size());
    result.scripts.find(result.handler);
    if (!result.clientHandler.empty()) result.scripts.find(result.clientHandler);
    return result;
}
} // namespace dao::vita::campaign
