#include "character.h"
#include "gff3.h"
#include "headgear.h"
#include "party.h"
#include "preset.h"
#include "data/save_area.h"
#include "scene/internal.h"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <set>

namespace dao::vita::convert {
namespace {
using namespace Gff4::FieldId;
using data::Gff;
using data::Installation;
using data::View;
using scene::require;
using glm::vec3;
using glm::vec4;

std::string resource(std::string name, const char *suffix)
{
    require(!name.empty() && name.size()<=64,"Missing or invalid character resource");
    name = data::lower(name);
    if (name.find('.') == std::string::npos) name += suffix;
    return name;
}

// Column hashes are the game's identifiers in CRules. Column order varies
// across the appearance, equipment, weapon and material tables.
struct Table {
    Gff file;
    std::map<Word,Word> columns;
    std::map<Word,Gff::Record> rows;

    Table(const Installation &game, std::string name)
        : file(game.read(resource(name,".gda")),"G2DA")
    {
        Word k = G2DAColumn1;
        for (auto c : file.root().children(G2DAColumnList)) columns[c.number(G2DAColumnHash)] = k++;
        for (auto r : file.root().children(G2DARowList)) rows.emplace(r.number(G2DAColumn1),r);
    }

    Gff::Record row(Word id) const
    {
        const auto it = rows.find(id);
        require(it!=rows.end(),"Missing companion appearance or equipment table entry");
        return it->second;
    }
    Word number(Word id, Word hash) const { return row(id).number(columns.at(hash)); }
    std::string text(Word id, Word hash) const { return data::lower(row(id).text(columns.at(hash))); }
    float dimension(Word id, Word hash) const
    {
        const auto key = columns.at(hash);
        const auto record = row(id);
        require(record.kind(key)==8,"Invalid appearance dimension");
        const float value = record.get<float>(key);
        require(value>0 && value<100,"Missing character dimension");
        return value;
    }
    float offset(Word id) const
    {
        const auto key = columns.at(0x15a045b8);
        const auto record = row(id);
        require(record.kind(key)==8 && std::abs(record.get<float>(key))<1,"Invalid weapon offset");
        return record.get<float>(key);
    }
};

struct Appearance {
    Word type, gender;
    std::string head;
};

Appearance resolveAppearance(const Installation &game, Gff::Record member, bool embedded = false)
{
    const auto visual = member.child(SavegameAppearance);
    Appearance result{};
    if (visual.has(SavegameAppearanceType)) result.type = visual.number(SavegameAppearanceType);
    if (visual.has(SavegameAppearanceGender)) result.gender = visual.number(SavegameAppearanceGender);
    if (visual.has(SavegameAppearanceMorphName)) result.head = visual.text(SavegameAppearanceMorphName);
    // Area creatures usually inherit all three fields from their template.
    if (!result.type || !result.gender || (!embedded && result.head.empty())) {
        const auto bytes = game.read(resource(member.text(TemplateResRef),".utc"));
        const Gff3 file(bytes,"UTC V3.2");
        const auto appearance = file.record().at("Appearance Data");
        require(appearance.word(0)==14,"Missing template appearance");
        const auto fields = file.record(appearance.word(8));
        if (!result.type) result.type = fields.at("Appearance_Type").word(8);
        if (!result.gender) result.gender = fields.at("Gender").word(8);
        if (!embedded && result.head.empty()) result.head = file.text(fields.at("HeadMorph"));
    }
    return result;
}

View list(Gff::Record node, View body, Word key, Word type, size_t stride)
{
    require(node.kind(key)==(0x80000000u|type),"Unexpected morph list type");
    const size_t at = node.get<Word>(key);
    if (at == data::nullRef) return {};
    return body.sub(at+4,size_t(body.word(at))*stride);
}

std::vector<std::string> strings(Gff::Record node, View body, Word key)
{
    const auto data = list(node,body,key,14,4);
    require(data.size <= 64*4,"Oversized morph string table");
    std::vector<std::string> result;
    for (size_t i = 0; i < data.size; i+=4) {
        const size_t at = data.word(i);
        if (at == data::nullRef) result.emplace_back();
        else result.push_back(data::lower(body.utf16(at+4,body.word(at))));
    }
    return result;
}

Tint loadTint(const Installation &game, const std::string &name)
{
    Gff file(game.read(resource(name,".tnt")),"GFF ");
    const auto tint = file.root();
    Tint result;
    result.opacity = tint.get<vec4>(TintMaskDiffuseOpacity);
    int i = 0;
    for (auto channel : {TintMaskDiffuseR,TintMaskDiffuseG,TintMaskDiffuseB,TintMaskDiffuseA}) {
        require(tint.kind(channel)==12 && std::isfinite(result.opacity[i]),"Invalid diffuse tint");
        result.rgb[i] = tint.get<vec3>(channel);
        require(scene::finite(result.rgb[i]),"Invalid tint color");
        ++i;
    }
    return result;
}

// Record only the surfaces hidden by the helmet. A missing position stream
// on any part still being drawn remains a conversion error.
void hiddenSurfaces(Gff::Record row, std::set<std::string> &names, unsigned depth = 0)
{
    require(depth<64,"Invalid head hierarchy");
    if (row.tag()=="mshh") names.insert(data::lower(row.text(MMHName)));
    if (row.has(MMHChildren))
        for (auto child : row.children(MMHChildren)) hiddenSurfaces(child,names,depth+1);
}

Tint headParts(const Installation &game, const std::vector<std::string> &models,
               const std::vector<std::string> &tints, Outfit &outfit,
               HeadCover cover, std::set<std::string> &omitted)
{
    require(models.size() == 6 && !models.front().empty() && !tints.empty(),
            "Expected a humanoid head");
    auto skin = loadTint(game,tints.front());
    for (size_t i = 0; i < models.size(); ++i) {
        if (models[i].empty()) continue;
        Part part;
        const auto source = resource(models[i],".mmh");
        part.model = headPartModel(source,unsigned(i),cover);
        if (part.model.empty()) {
            const Gff hierarchy(game.read(source),"MMH ");
            hiddenSurfaces(hierarchy.root(),omitted);
            continue;
        }
        part.head = true;
        part.lashes = i == 5;
        part.tint = skin;
        outfit.parts.push_back(part);
    }
    return skin;
}

// A compiled MORP stores the final absolute model-space float4 positions.
// Preserve the exported vertex order and pair each replacement stream with
// its original full-resolution MMH node. The body can use a lower LOD.
Tint head(const Installation &game, Bytes bytes, Outfit &outfit, HeadCover cover)
{
    const View file{bytes.data(),bytes.size()};
    const auto start = file.word(24);
    const auto body = file.sub(start,file.size-start);
    Gff morph(std::move(bytes),"MORP");
    auto root = morph.root();
    std::set<std::string> omitted;
    auto skin = headParts(game,strings(root,body,MorphParts),strings(root,body,MorphTintFileNames),
                          outfit,cover,omitted);
    for (auto node : root.children(MorphNodes)) {
        const auto key = data::lower(node.text(Name));
        if (omitted.count(key)) continue;
        const Word count = node.number(MeshStreamVertexCount);
        auto &surface = outfit.morph[key];
        if (count) {
            const auto vertices = list(node,body,MeshStreamVertexData,8,4);
            require(count <= maxMeshVertices && vertices.size==size_t(count)*16 &&
                    surface.positions.empty(),"Invalid morph position stream");
            for (Word j = 0; j < count; ++j) {
                auto p = vertices.get<vec3>(16*j);
                require(scene::finite(p),"Invalid morph position");
                surface.positions.push_back(p);
            }
        }
        for (auto map : node.children(MorphTextureParam))
            surface.textures[data::lower(map.text(Name))] = data::lower(map.text(MorphTextureName));
        for (auto param : node.children(MorphVector4fParam)) {
            const auto data = list(param,body,Vector4fList,12,16);
            require(data.size <= 16*64,"Oversized morph value list");
            auto &values = surface.parameters[data::lower(param.text(Name))];
            for (size_t j = 0; j < data.size; j+=16) {
                const auto v = data.get<vec4>(j);
                require(scene::finite(vec3(v)) && std::isfinite(v.w),"Invalid morph parameter");
                values.push_back(v);
            }
        }
    }
    require(!outfit.morph.empty(),"Missing compiled face geometry");
    return skin;
}

struct Item {
    Word base, variation, material;
    bool operator==(const Item &other) const {
        return base==other.base && variation==other.variation && material==other.material;
    }
};

// PC save slot numbers from ScriptConst::INVENTORY_SLOT_*.
enum Slot : Word { mainHand = 0, offHand = 1, chest = 4, helmet = 5, boots = 6, gloves = 7 };

using Equipment = std::map<Word,Item>;

HeadCover headCover(const Installation &game, const Equipment &items)
{
    const auto it = items.find(helmet);
    if (it==items.end()) return HeadCover::none;
    const auto &item = it->second;
    const Table rules(game,"m2da_base"), base(game,"bitm_base");
    const Table table(game,rules.text(base.number(item.base,0x43b54707),0xabd5a48d));
    return table.number(item.variation,0xea1105a5) ? HeadCover::full : HeadCover::open;
}

bool visibleSlot(Word slot)
{
    return slot<=offHand || slot==chest || slot==helmet || slot==boots || slot==gloves;
}

Equipment clothing(Equipment items)
{
    // An unarmored creature can still have a complete appearance. Empty
    // body slots carry the same base/variation sentinels in saves and UTCs.
    items.try_emplace(chest,Item{0xffff,0xff,0});
    if (const auto it = items.find(helmet); it!=items.end() &&
        (it->second.base==0xffff || it->second.variation==0xff))
        items.erase(it); // Empty appearance slot in CAppearance::HeadModels.
    if (items.at(chest).base==38) {
        // CAppearance::IsChestClothing selects one full body model.
        items.erase(boots);
        items.erase(gloves);
    } else {
        // Missing hand or foot equipment selects the normal uncovered
        // part through CAppearance::EquipmentVariationTable.
        items.try_emplace(gloves,Item{0xffff,0xff,0});
        if (items.at(chest).base==22) items.erase(boots); // IsChestMassiveNoBoots
        else items.try_emplace(boots,Item{0xffff,0xff,0});
    }
    return items;
}

Equipment inventory(const Installation &game, Gff::Record member, PartyIdentity *identity = nullptr)
{
    const auto activeSet = member.number(SavegameEquipmentActiveSet);
    if (identity) {
        *identity = {};
        identity->id = member.number(ObjectID);
        identity->activeSet = activeSet;
    }
    Equipment items;
    for (auto item : member.children(SavegameEquipmentItems)) {
        // ItemLocation stores slot and weapon set in the position vector.
        require(item.kind(Position)==10,"Missing equipment slot");
        const auto pos = item.get<vec3>(Position);
        require(pos.x>=0 && pos.x<20 && std::floor(pos.x)==pos.x,"Invalid equipment slot");
        const auto slot = Word(pos.x);
        if (identity) {
            // Capture both sets before filtering down to visible items.
            require((pos.y==0 || pos.y==1) && identity->add(item.number(ObjectID),slot,Word(pos.y)),
                    "Invalid or repeated equipment identity");
        }
        if (slot<=offHand && pos.y!=float(activeSet)) continue;
        if (!visibleSlot(slot)) continue;
        const auto bytes = game.read(resource(item.text(TemplateResRef),".uti"));
        const Gff3 file(bytes,"UTI V3.2");
        const auto root = file.record();
        const auto base = root.at("BaseItem"), style = root.at("ModelVariation");
        require(base.word(0)==5 && style.word(0)==0,"Invalid item template");
        const Item value{item.has(ItemBaseID) ? item.number(ItemBaseID) : base.word(8),
                         item.has(ItemModelVariation) ? item.number(ItemModelVariation) : style.get<std::uint8_t>(8),
                         item.number(SavegameItemMaterialType)};
        require(items.emplace(slot,value).second,"Duplicate active equipment slot");
    }
    return clothing(std::move(items));
}

// Equip_ItemList stores the slot as the GFF3 struct type. SetNumber only
// selects among weapon sets. Read the original UTI material and variation
// for an initial appearance, before level-dependent item progression.
Equipment templateInventory(const Installation &game, const Gff3 &file, const Gff3::Record &fields,
                            bool weaponsOnly = false, bool alternate = false)
{
    Equipment items;
    if (!fields.count("Equip_ItemList")) return weaponsOnly ? items : clothing({});
    const auto list = fields.at("Equip_ItemList");
    require(list.word(0)==15,"Missing template equipment list");
    const std::size_t offset = list.word(8);
    const auto count = file.lists.word(offset);
    require(count<=file.records.size/12,"Invalid equipment count");
    const auto refs = file.lists.sub(offset+4,std::size_t(count)*4);
    for (Word i=0; i<count; ++i) {
        const auto id = refs.word(i*4);
        const auto row = file.record(id);
        const auto slot = file.records.word(std::size_t(id)*12);
        if (weaponsOnly && slot>offHand) continue;
        if (!visibleSlot(slot)) continue;
        const auto set = row.find("SetNumber");
        if (slot<=offHand && (set!=row.end() && set->second.word(8)==1)!=alternate) continue;
        const auto ref = row.at("TemplateResRef");
        require(ref.word(0)==11,"Malformed equipped item resource");
        const std::size_t start = ref.word(8);
        const auto name = file.values.ascii(start+1,file.values.get<std::uint8_t>(start));
        const auto bytes = game.read(resource(name,".uti"));
        const Gff3 item(bytes,"UTI V3.2");
        const auto values = item.record();
        const auto base = values.at("BaseItem"), style = values.at("ModelVariation");
        require(base.word(0)==5 && style.word(0)==0,"Invalid item template");
        const auto material = values.count("Material") ? values.at("Material").word(8) : 0;
        const Item value{base.word(8),style.get<std::uint8_t>(8),material};
        require(items.emplace(slot,value).second,"Duplicate template equipment slot");
    }
    if (weaponsOnly) return items;
    return clothing(std::move(items));
}

std::string variationName(const Table &table, Word variation)
{
    auto result = table.text(variation,0x5d092182);
    const auto name = table.text(variation,0xab6204fb);
    if (!name.empty()) result += "_"+name;
    return result+table.text(variation,0x1cc6f842);
}

// CCCombatData::ChooseWeaponSetRecord selects melee trees by category
// and equippable-slot mask. UpdateWeaponTrees falls back to the item's
// tree, including bows, crossbows and staves.
std::string weaponTree(const Table &items, const Equipment &equipped)
{
    if (!equipped.count(mainHand)) return {};
    const auto primary = equipped.at(mainHand).base;
    if (items.number(primary,0x12a02374)==2) {
        if (items.number(primary,0xd5b0ae22)==(1u<<mainHand)) return "tw.anb";
        if (!equipped.count(offHand)) return "ow.anb";
        const auto secondary = items.number(equipped.at(offHand).base,0x12a02374);
        if (secondary==3) return "ws.anb";
        if (secondary==2) return "dw.anb";
    }
    return items.text(primary,0x8bf8fc78);
}

Outfit dressed(const Installation &game, const Equipment &equipped, Word lod, const Appearance &visual,
               Outfit result, const Tint &skin, const Equipment &second = {})
{
    const Table rules(game,"m2da_base"), items(game,"bitm_base");
    const Table appearance(game,"apr_base"), materials(game,"materialtypes");
    const Word type = visual.type, gender = visual.gender;
    result.appearance = type;
    result.gender = gender;
    result.weaponTree = weaponTree(items,equipped);
    if (equipped.count(mainHand) && second.count(mainHand))
        result.alternateWeaponTree = weaponTree(items,second);
    const bool paired = !result.alternateWeaponTree.empty();
    if (appearance.text(visual.type,0x5d092182)=="p") result.bodyLod=lod;
    const auto race = appearance.text(type,0x364f5082);
    auto sex = appearance.text(type,0x7b02eb1a);
    require(!race.empty() && (gender==1 || gender==2),"Missing character model prefix");
    if (sex.empty()) sex = gender==2 ? "f" : "m";
    const auto prefix = race.substr(0,1)+sex.substr(0,1)+"_";
    std::vector<Part> body;
    const auto append = [&](Slot slot, const Equipment &gear, Word flags) {
        if (!gear.count(slot)) return;
        const auto &item = gear.at(slot);
        // CAppearance::EquipmentVariationTable uses table 80 for an empty
        // part. PartModelName substitutes the body part index only when
        // the variation itself is unset. These indices differ from slots.
        const bool uncovered = (slot==chest || slot==gloves || slot==boots) &&
                               (item.base==0xffff || item.variation==0xff);
        const auto table = uncovered ? 0x50u : items.number(item.base,0x43b54707);
        const Table variation(game,rules.text(table,0xabd5a48d));
        const auto bodyPart = slot==chest ? 0u : slot==gloves ? 1u : 2u;
        const auto model = variationName(variation,uncovered && item.variation==0xff ? bodyPart : item.variation);
        // A boot integrated into a robe may have an equipped item but
        // an intentionally empty variation. BodyModels omits this part.
        if (model.empty() && (slot==boots || slot==gloves)) return;
        require(!model.empty(),"Empty equipment model");
        Part part;
        if (item.material) part.tint = loadTint(game,materials.text(item.material,0xaba37ea1));
        if (slot>=chest) {
            part.model = prefix+model+"_"+std::to_string(lod)+".mmh";
            part.tint.opacity.w = skin.opacity.w;
            part.tint.rgb[3] = skin.rgb[3];
            body.push_back(part);
        } else {
            part.weaponFlags = flags;
            // EquipWeaponModel and AnimBaseWield::AttachWeaponToNode use
            // table 91 to select a sheathed socket and optional Y offset.
            const Table sockets(game,rules.text(91,0xabd5a48d));
            const Word id = items.number(item.base,slot==mainHand ? 0x7083f7d4 : 0xa4c2c80b);
            part.socket = sockets.text(id,0x90028895);
            require(!part.socket.empty(),"Missing sheathed weapon attachment");
            const auto offset = [&](Word row) {
                if (!sockets.number(row,0x15a045b8)) return 0.f;
                return (equipped.count(chest) && equipped.at(chest).base!=0xffff ?
                        items.offset(equipped.at(chest).base) : 0.f)+
                       items.offset(item.base)+appearance.offset(type)*(gender==2 ? .2f : 1.f);
            };
            part.displacement = offset(id);
            // HandleEquipAnimationEvent picks distinct drawn sockets for
            // the main hand, off hand and shield.
            const Word drawn = items.number(item.base,slot==mainHand ? 0x48859b70 : 0x9cc4a4af);
            if (sockets.rows.count(drawn)) {
                part.drawnSocket = sockets.text(drawn,0x90028895);
                part.drawnDisplacement = offset(drawn);
            }
            part.model = "w_"+model+"_0.mmh";
            result.parts.push_back(part);
        }
    };
    for (Slot slot : {chest,gloves,boots,helmet}) append(slot,equipped,0);
    for (Slot slot : {mainHand,offHand}) append(slot,equipped,paired ? Word(primaryWeapon) : 0u);
    if (paired) for (Slot slot : {mainHand,offHand}) append(slot,second,alternateWeapon);
    // The armor must be first. Its rig supplies the body and prop bones.
    result.parts.insert(result.parts.begin(),body.begin(),body.end());
    return result;
}

Outfit outfitFor(const Installation &game, const Equipment &equipped, Word lod, const Appearance &visual,
                 View morph = {}, const Equipment &second = {})
{
    const Table appearance(game,"apr_base");
    require(appearance.text(visual.type,0x5d092182)=="p","Expected a humanoid character");
    Outfit result;
    const auto skin = head(game,morph.size ? Bytes(morph.p,morph.p+morph.size) :
                                             game.read(resource(visual.head,".mor")),
                           result,headCover(game,equipped));
    return dressed(game,equipped,lod,visual,std::move(result),skin,second);
}

// CAppearance::PartModelName resolves fixed body models through APR.
// Modular heads use PartList struct types as slots and a per-race GDA.
Outfit templateParts(const Installation &game, const Table &appearance, const Appearance &visual,
                     const Gff3 &source, const Gff3::Record &fields, Word lod,
                     HeadCover cover = HeadCover::none)
{
    const auto type = visual.type;
    const auto kind = appearance.text(type,0x5d092182);
    require(kind=="h" || kind=="w" || kind=="s" || kind=="p","Unsupported appearance family");
    Outfit result;
    result.appearance = type;
    result.gender = visual.gender;
    const auto append = [&](const std::string &base, bool headPart, bool required, Word slot=0) {
        require(!base.empty(),"Missing creature model");
        Part part;
        part.head = headPart;
        for (const auto level : {lod,0u}) {
            part.model = base+"_"+std::to_string(level)+".mmh";
            if (headPart) {
                part.model = headPartModel(part.model,slot,cover);
                if (part.model.empty()) return;
            }
            if (game.contains(part.model)) {
                if (!headPart) result.bodyLod=level;
                break;
            }
        }
        if (!game.contains(part.model) && cover!=HeadCover::full) part.model = resource(base,".mmh");
        if (!game.contains(part.model)) {
            require(!required,"Missing required creature model");
            return;
        }
        result.parts.push_back(std::move(part));
    };
    // For modular humanoids the body comes from armor below. An empty
    // HeadMorph still selects head models using the template's PartList.
    if (kind!="p") append(appearance.text(type,0xfd8403d5),false,true);
    if (kind!="h" && kind!="p") return result;
    const Table rules(game,"m2da_base");
    const auto race = appearance.text(type,0x364f5082);
    auto sex = appearance.text(type,0x7b02eb1a);
    if (sex.empty()) sex = visual.gender==2 ? "f" : "m";
    require(!race.empty(),"Missing creature model prefix");
    const auto prefix = race.substr(0,1)+sex.substr(0,1)+"_";
    const auto list = fields.at("PartList");
    require(list.word(0)==15,"Missing creature head slots");
    const std::size_t offset = list.word(8);
    const auto count = source.lists.word(offset);
    require(count<=6,"Invalid creature head slot count");
    const auto refs = source.lists.sub(offset+4,std::size_t(count)*4);
    constexpr Word hash[] = {0x72a9cf04,0x08a324c1,0x513675a5,0x74296f4f};
    for (Word i=0; i<count; ++i) {
        const auto id = refs.word(i*4);
        const auto row = source.record(id);
        const auto slot = source.records.word(std::size_t(id)*12);
        if (slot>=4) continue;
        const auto variation = row.at("PartVariation").get<std::uint8_t>(8);
        const auto table = appearance.number(type,hash[slot]);
        if (!table || variation==255) continue;
        const Table parts(game,rules.text(table,0xabd5a48d));
        const auto model = variationName(parts,variation);
        if (!model.empty()) append(prefix+model,true,slot==0 || kind=="p",slot);
    }
    require(kind!="p" || !result.parts.empty(),"Missing modular humanoid head");
    return result;
}

std::string idleAnimation(const Installation &game, const Table &appearance, Word type,
                          bool prone = false)
{
    const auto treeName = appearance.text(type,0x500976ec);
    const Gff tree(game.read(resource(treeName,".anb")),"ANBT");
    for (auto track : tree.root().children(AnimationTree))
        if (data::lower(track.text(AnimationTreeNodeName))==(prone ? "dieloop" : "pause"))
            return resource(track.text(AnimationTreeNodeFile),".ani");
    throw std::runtime_error("Missing idle animation");
}
} // namespace

void resolveMotionRows(const Installation &game, MotionRequest &request)
{
    if (request.empty()) return;
    // CCCreature::GetSyncTreeName selects the partner's appearance row.
    // Loading these only for requested partners avoids copying every
    // possible creature reaction into each party member's model.
    if (!request.syncTrees.empty()) {
        const Table appearance(game,"apr_base");
        for (auto &[row,tree] : request.syncTrees) {
            tree = appearance.text(row,0xd56e6e09);
            require(row<dpl::MotionTrack::partnerLimit && !tree.empty() &&
                    game.contains(resource(tree,".anb")),"Missing partner animation tree");
        }
    }
    // Both tables use the same animation IDs in script arguments. Each
    // appearance's ANB resolves those names to its own clip resources.
    std::map<Word,std::string> nodes;
    for (const auto *name : {"anim_base.gda","anim_combat.gda"}) {
        if (!game.contains(name)) continue;
        const Table table(game,name);
        for (const auto &entry : table.rows) {
            const auto id = entry.first;
            const auto node = table.text(id,0x7a398af9);
            if (node.empty() || id==data::nullRef) continue;
            require(nodes.emplace(id,node).second && request.animationRows.emplace(node,id).second,
                    "Ambiguous animation row");
        }
    }
    for (auto &name : request.names) {
        if (name.find_first_not_of("0123456789")!=std::string::npos) continue;
        Word id = 0;
        const auto result = std::from_chars(name.data(),name.data()+name.size(),id);
        require(result.ec==std::errc{} && nodes.count(id),"Unknown animation row");
        name = nodes.at(id);
    }
}

void dalishCharacter(Pack &pack, const Installation &game, const HeadPreset &preset,
                     const std::string &tattoo, Word lod, Word maxSize, int classId)
{
    const auto equipped = [&](const char *name, bool alternate = false) {
        const auto bytes = game.read(name);
        const Gff3 file(bytes,"UTC V3.2");
        return templateInventory(game,file,file.record(),alternate,alternate);
    };
    const char *player = classId==3 ? "default_elf_dal_r.utc" : "default_elf_dal_w.utc";
    const auto gear = equipped(player);
    Equipment second;
    if (pack.motionRequest.alternateWeapons) {
        second = equipped(player,true);
        require(second.count(mainHand),"Missing alternate Dalish weapon");
    } else require(gear==equipped("default_elf_dal_r.utc"),"Dalish starting sets require separate visuals");
    const Table appearance(game,"apr_base");
    const Appearance visual{2,preset.gender,preset.resource};
    require(appearance.text(visual.type,0x5d092182)=="p" &&
            (visual.gender==1 || visual.gender==2),"Invalid Dalish appearance");
    Outfit result;
    const Gff file(game.read(resource(preset.resource,".mop")),"MOP ");
    const auto root = file.root();
    std::set<std::string> omitted;
    const auto skin = headParts(game,root.strings(MorphParts,6,1024),
                                root.strings(MorphTintFileNames,12,1024),
                                result,headCover(game,gear),omitted);
    applyPreset(game,root,result,loadTint(game,tattoo));
    const auto outfit = dressed(game,gear,lod,visual,std::move(result),skin,second);
    auto &h = pack.header;
    h.height = appearance.dimension(visual.type,visual.gender==2 ? 0x1b23d645 : 0x0dd1f4c1);
    h.radius = appearance.dimension(visual.type,0xb04db298);
    MotionRequest movement;
    movement.names.emplace_back("walkf");
    const auto clips = motionSources(game,outfit,movement);
    require(clips.size()==1 && clips.front().node=="walkf","Missing Dalish walk cycle");
    skinAvatar(pack,game,outfit,maxSize,idleAnimation(game,appearance,visual.type),clips.front().file);
}

std::vector<MotionSource> motionSources(const Installation &game, const Outfit &outfit,
                                        const MotionRequest &request)
{
    if (request.empty()) return {};
    std::vector<MotionSource> sources;
    auto read = [&](std::string tree, bool drawn, bool body, bool movement = false, bool alternate = false,
                    Word partner = data::nullRef) {
        if (tree.empty()) return;
        tree = resource(tree,".anb");
        if (body && outfit.gender==2) {
            const auto female = tree.substr(0,tree.find('.'))+"_fem.anb";
            if (game.contains(female)) tree = female;
        }
        if (!game.contains(tree)) return;
        const Gff file(game.read(tree),"ANBT");
        std::map<std::string,std::string> files;
        for (auto entry : file.root().children(AnimationTree)) {
            const auto name = data::lower(entry.text(AnimationTreeNodeName));
            const auto clip = data::lower(entry.text(AnimationTreeNodeFile));
            if (dpl::motionName(name) && name.size()<sizeof(dpl::MotionTrack::node) &&
                dpl::motionName(clip) && game.contains(clip)) files.emplace(name,clip);
        }
        if (partner!=data::nullRef) {
            // A sync tree replaces existing animation nodes for an
            // interaction. Keep the actor's weapon selection and ordinary
            // fallback clip. Unchanged nodes need no duplicate samples.
            const auto count = sources.size();
            for (std::size_t i=0; i<count; ++i) {
                auto track = sources[i];
                if (track.partner!=data::nullRef || track.action!=Motion::named) continue;
                const auto row = request.animationRows.find(track.node);
                if (row==request.animationRows.end() || !pairedAnimation(row->second)) continue;
                const auto clip = files.find(track.node);
                if (clip==files.end() || clip->second==track.file) continue;
                track.partner = partner;
                track.file = clip->second;
                sources.push_back(std::move(track));
            }
            return;
        }
        const auto add = [&](Motion action, const std::string &name) {
            if (!files.count(name)) return;
            for (const auto &s : sources)
                if ((s.weapon==WeaponTrack::alternate)==alternate &&
                    (s.node==name || (action!=Motion::named && action==s.action))) return;
            const auto weapon = body || outfit.alternateWeaponTree.empty() ? WeaponTrack::common :
                                alternate ? WeaponTrack::alternate : WeaponTrack::primary;
            sources.push_back({action,name,files.at(name),drawn || action!=Motion::named,weapon});
        };
        if (request.combat && !movement) {
            // A launcher draws from the weapon tree. Load, release and
            // recovery can have separate tracks and event timelines.
            const bool separateAim = files.count("fire") && files.count("aim");
            const bool melee = files.count("attk_v1") && !separateAim;
            if (melee) add(Motion::attack,"attk_v1");
            if (files.count("fire")) {
                // A staff retains a melee strike and loads and releases
                // the projectile inside fire. Expose that row even when
                // attk_v1 already holds the generic attack binding.
                add(melee ? Motion::named : Motion::attack,"fire");
                for (const auto name : {"aim","aimloop","withdraw"}) add(Motion::named,name);
            }
            add(Motion::hit,"hvydam");
        }
        if (request.paired && !movement)
            for (const auto &[node,clip] : files) {
                const auto row = request.animationRows.find(node);
                if (row!=request.animationRows.end() && pairedAnimation(row->second)) add(Motion::named,node);
            }
        for (const auto &requested : request.names) {
            if (files.count(requested)) add(Motion::named,requested);
            else for (const auto &[node,clip] : files) if (clip==requested) {
                add(Motion::named,node);
                break;
            }
        }
    };
    auto moves = [&](const std::string &combat, const std::string &exploration) {
        // Movement trees are separate from the weapon and full-body trees.
        // Match requested nodes in the active stance first, then try the
        // other stance if this appearance lacks that node.
        if (request.names.empty()) return;
        if (request.combat) read(combat,true,true,true);
        read(exploration,false,true,true);
        if (!request.combat) read(combat,true,true,true);
    };
    read(outfit.weaponTree,true,false);
    if (request.alternateWeapons) read(outfit.alternateWeaponTree,true,false,false,true);
    if (outfit.appearance==data::nullRef) {
        // The preset male elf has no saved appearance record.
        read("combat_humanoid.anb",true,true);
        read("humanoid.anb",false,true);
        moves("combat_movement.anb","movement.anb");
    } else {
        const Table appearance(game,"apr_base");
        read(appearance.text(outfit.appearance,0xde80b418),true,true);
        read(appearance.text(outfit.appearance,0x500976ec),false,true);
        if (!request.names.empty())
            moves(appearance.text(outfit.appearance,0x75f492ec),appearance.text(outfit.appearance,0xeb48d02a));
    }
    if (request.paired)
        for (const auto &[row,tree] : request.syncTrees) read(tree,true,true,false,false,row);
    return sources;
}

float templateCharacter(Pack &pack, const Installation &game, const Gff3 &area,
                        Word record, const std::string &name, Word lod, Word maxSize,
                        Word totalFrames, bool prone)
{
    const auto bytes = game.read(resource(name,".utc"));
    const Gff3 file(bytes,"UTC V3.2");
    const auto defaults = file.record(), placement = area.record(record);
    const bool placed = placement.count("Appearance Data") != 0;
    const auto &source = placed ? area : file;
    const auto ref = (placed ? placement : defaults).at("Appearance Data");
    require(ref.word(0)==14,"Invalid actor appearance");
    const auto fields = source.record(ref.word(8));
    const auto type = fields.at("Appearance_Type").word(8);
    const auto gender = fields.at("Gender").get<std::uint8_t>(8);
    const auto head = fields.count("HeadMorph") ? source.text(fields.at("HeadMorph")) : std::string{};
    const Table appearance(game,"apr_base");
    const Appearance visual{type,gender,head};
    const auto kind = appearance.text(type,0x5d092182);
    const auto equipment = [&](bool weaponsOnly, bool alternate = false) {
        return placement.count("Equip_ItemList") ?
            templateInventory(game,area,placement,weaponsOnly,alternate) :
            templateInventory(game,file,defaults,weaponsOnly,alternate);
    };
    const auto second = pack.motionRequest.alternateWeapons && (kind=="p" || kind=="h") ?
                        equipment(true,true) : Equipment{};
    Outfit outfit;
    if (kind=="p") {
        const auto items = equipment(false);
        if (!visual.head.empty()) outfit = outfitFor(game,items,lod,visual,{},second);
        else {
            outfit = templateParts(game,appearance,visual,source,fields,lod,headCover(game,items));
            outfit = dressed(game,items,lod,visual,std::move(outfit),{},second);
        }
    } else {
        outfit = templateParts(game,appearance,visual,source,fields,lod);
        if (kind=="h") outfit = dressed(game,equipment(true),lod,visual,std::move(outfit),{},second);
    }
    auto &h = pack.header;
    h.height = appearance.dimension(type,gender==2 ? 0x1b23d645 : 0x0dd1f4c1);
    h.radius = appearance.dimension(type,0xb04db298);
    const auto seconds = skinIdle(pack,game,outfit,maxSize,idleAnimation(game,appearance,type,prone),totalFrames);
    if (!prone) return seconds;
    // The scripted prone state holds the first authored frame until wake.
    // Store that sample at every phase of the shared one-second idle cycle.
    for (Word f=1; f<h.frames; ++f)
        std::copy_n(pack.palettes.begin(),h.bones,pack.palettes.begin()+f*h.bones);
    h.fps = float(h.frames-1);
    return 1.f;
}

void savedCharacter(Pack &pack, const Installation &game, const data::fs::path &save,
                    Word lod, Word maxSize, PartyIdentity *identity)
{
    const Gff file(data::readFile(save),"SAVE");
    const auto actor = file.root().child(SavegamePlayerchar).child(SavegamePlayerCharChar);
    // The player creator embeds a complete compiled MORP in the save.
    // Character templates can instead reference an installed morph.
    const auto morph = actor.has(SavegamePlayerMorph) ? actor.blob(SavegamePlayerMorph) : View{};
    const auto visual = resolveAppearance(game,actor,morph.size != 0);
    skinCharacter(pack,game,outfitFor(game,inventory(game,actor,identity),lod,visual,morph),maxSize);
}

std::string companion(Pack &pack, const Installation &game, const data::fs::path &save,
                      const data::Party &party, Word lod, Word maxSize, Word partySlot,
                      PartyIdentity *identity)
{
    require(partySlot && partySlot<party.characters.size(),"The save has no active companion in that slot");
    const auto &actor = party.characters[partySlot];
    const Gff file(data::readFile(save),"SAVE");
    for (auto member : file.root().child(SavegamePartyList).children(SavegamePartyPoolMembers)) {
        if (member.number(ObjectID)!=actor.id ||
            !data::activeFollower(member.number(SavegamePartyMembers))) continue;
        auto &h = pack.header;
        h.spawn[0] = actor.feet.x;
        h.spawn[1] = actor.feet.y;
        h.spawn[2] = actor.feet.z;
        h.yaw = -actor.yaw;
        h.height = actor.height;
        h.radius = actor.radius;
        const auto visual = resolveAppearance(game,member);
        skinCharacter(pack,game,outfitFor(game,inventory(game,member,identity),lod,visual),maxSize);
        const auto tag = member.has(SavegameObjectTag) ? member.text(SavegameObjectTag) : std::string{};
        return tag.empty() ? member.text(TemplateResRef) : tag;
    }
    throw std::runtime_error("Missing active companion record");
}

void residents(Pack &pack, const Installation &game, const data::fs::path &save,
               const data::Party &party, Word count, Word lod, Word maxSize, bool optional)
{
    require(count && count<=Population::capacity,"Invalid resident count");
    const Gff file(data::readFile(save),"SAVE");
    const auto tag = data::activeArea(file.root());
    const Table appearance(game,"apr_base"), animations(game,"anim_base");
    const vec3 origin(pack.header.spawn[0],pack.header.spawn[1],pack.header.spawn[2]);
    for (auto level : file.root().children(SavegameAreaList)) {
        if (data::lower(level.text(Tag))!=tag) continue;
        const auto actors = level.children(SavegameAreaCreatures);
        std::vector<std::pair<float,size_t>> ordered;
        for (size_t i = 0; i < actors.size(); ++i) {
            const auto actor = actors[i];
            const auto flag = [&](Word key){ return actor.has(key) && actor.number(key); };
            if (!flag(SavegameObjectActive) || flag(SavegameCreatureStealth) || flag(SavegameCreatureIsGhost) ||
                flag(SavegameCreaturePoolAvailable) || flag(SavegameCreatureIsStatue) ||
                !actor.has(SavegameObjectLoopingAnimation) || actor.kind(Position)!=10 ||
                actor.kind(Orientation)!=13) continue;
            if (std::any_of(party.characters.begin(),party.characters.end(),[&](const data::Character &p){
                    return p.id==actor.number(ObjectID);
                })) continue;
            const auto visual = actor.child(SavegameAppearance);
            if (visual.has(SavegameAppearanceDecapitated) && visual.number(SavegameAppearanceDecapitated)) continue;
            if (actor.has(SavegameCreatureTimeSinceDeath) &&
                actor.get<std::int32_t>(SavegameCreatureTimeSinceDeath)>0) continue;
            const auto delta = actor.get<vec3>(Position)-origin;
            const float distance = glm::dot(delta,delta);
            if (std::isfinite(distance)) ordered.emplace_back(distance,i);
        }
        // Break equal-distance ties by the original record order. Unsupported
        // appearance families, props or animation trees never get substitutes.
        std::sort(ordered.begin(),ordered.end());
        Word skipped = 0;
        for (const auto &candidate : ordered) {
            if (pack.population.count==count) break;
            const auto actor = actors[candidate.second];
            Pack guest;
            guest.compressed = true;
            guest.motionRequest = pack.motionRequest;
            float seconds = 0;
            try {
                const auto loop = animations.text(actor.number(SavegameObjectLoopingAnimation),0x7a398af9);
                if (loop!="pause") { ++skipped; continue; }
                const auto visual = resolveAppearance(game,actor);
                const auto type = visual.type;
                if (appearance.text(type,0x5d092182)!="p") { ++skipped; continue; }
                const auto animation = idleAnimation(game,appearance,type);
                const auto position = actor.get<vec3>(Position);
                const auto q = actor.get<glm::quat>(Orientation);
                require(glm::dot(q,q)>.5f && glm::dot(q,q)<1.5f,"Invalid resident orientation");
                auto &h = guest.header;
                std::copy_n(glm::value_ptr(position),3,h.spawn);
                h.yaw = -2*std::atan2(q.z,q.w);
                h.height = appearance.dimension(type,visual.gender==2 ? 0x1b23d645 : 0x0dd1f4c1);
                h.radius = appearance.dimension(type,0xb04db298);
                seconds = skinIdle(guest,game,outfitFor(game,inventory(game,actor),lod,visual),maxSize,
                                   animation,pack.header.frames);
            } catch (const std::runtime_error &) { ++skipped; continue; }
            catch (const std::out_of_range &) { ++skipped; continue; }
            attachResident(pack,guest,seconds);
        }
        require(optional || pack.population.count>0,"No supported active residents with idle clips in the saved area");
        std::printf("residents=%u requested=%u skipped=%u\n",pack.population.count,count,skipped);
        return;
    }
    throw std::runtime_error("Missing area resident list");
}
} // namespace dao::vita::convert
