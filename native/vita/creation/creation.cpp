#include "detail.h"
#include "../campaign/area.h"
#include "../campaign/character.h"
#include "../campaign/utf.h"
#include "../world/area.h"
#include "Game/ScriptConstants.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace dao::vita::creation {
namespace {
using detail::check;
using campaign::Worksheets;
using campaign::worksheetHash;

struct Row {
    const Worksheets &tables;
    int table, id;
    int number(unsigned hash) const
    {
        const auto value = tables.number(table,id,hash);
        check(value.has_value(),"Missing character creation rule");
        return int(*value);
    }
    int number(std::string_view key) const { return number(worksheetHash(key)); }
    float real(std::string_view key) const
    {
        const auto raw = number(key);
        float result;
        std::memcpy(&result,&raw,4);
        check(std::isfinite(result) && std::abs(result) <= 100000.f,"Invalid creation coefficient");
        return result;
    }
    std::string text(std::string_view key) const { return tables.text(table,id,worksheetHash(key)); }
};

template<class Range,class T>
bool has(const Range &range, const T &value)
{
    return std::find(range.begin(),range.end(),value) != range.end();
}

void grant(std::vector<int> &list, int ability)
{
    if (ability && !has(list,ability)) list.push_back(ability);
}

int rowId(int classId) { return elf*1000 + classId*100 + dalish; }

detail::ClassRules readClass(const Worksheets &tables, const detail::Assets &assets, const Origin &origin)
{
    const Row race{tables,5,elf}, role{tables,3,origin.classId};
    detail::ClassRules result;
    result.names = {assets.names.at(origin.maleName),assets.names.at(origin.femaleName)};
    // sys_chargen initializes each base to ten. "IntAdjust" is the
    // original worksheet name for the displayed Cunning attribute.
    constexpr std::array<const char *,attributeCount> keys{
        "StrAdjust","DexAdjust","WillAdjust","MagAdjust","IntAdjust","ConAdjust"
    };
    for (unsigned i = 0; i < keys.size(); ++i) {
        const auto value = 10.f+race.real(keys[i])+role.real(keys[i]);
        check(value >= 1 && value <= 100 && std::floor(value) == value,"Invalid starting attribute");
        result.attributes[i] = int(value);
    }
    // The first row stores the exclusive upper bound of each ordered
    // recommendation list. The following six rows also carry AttInit.
    const int autoLevel = origin.classId == warrior ? 1002 : 1004;
    for (unsigned i = 0; i < attributeCount; ++i) {
        const int amount = Row{tables,autoLevel,int(i)+1}.number("AttInit");
        check(unsigned(amount) <= detail::attributeBudget,"Invalid initial allocation");
        result.initialSpend[i] = amount;
    }
    auto priority = [&](const char *column,std::vector<int> &list) {
        const int end = Row{tables,autoLevel,0}.number(column);
        check(end > 0 && end <= 256,"Invalid ability priority list");
        for (int i = 1; i < end; ++i) grant(list,Row{tables,autoLevel,i}.number(column));
    };
    priority("InitialSkillID",result.preferredSkills);
    priority("InitialTalentID",result.preferredTalents);
    auto &known = result.grants;
    grant(known,4001); // player
    grant(known,4002); // humanoid
    grant(known,race.number("Ability1"));
    grant(known,race.number("Ability2"));
    grant(known,role.number("StartingAbility1"));
    grant(known,role.number("StartingAbility2"));
    grant(known,origin.classId == warrior ? 100100 : 100071); // combat training or poison-making
    grant(known,100051); // Dalish survival
    grant(known,Row{tables,1001,rowId(origin.classId)}.number("Ability"));
    for (const auto id : known) check(has(tables.rowIds(1),id),"Missing automatic starting ability");
    for (int id : tables.rowIds(214)) {
        const Row preset{tables,214,id};
        if (preset.number("TacticsTable") > 0 && (preset.number("ValidForClass1") == origin.classId ||
            preset.number("ValidForClass2") == origin.classId || preset.number("ValidForClass3") == origin.classId))
            result.presets.push_back(id);
    }
    const auto &inventory = assets.gear.at("default_player");
    const auto rank = *inventory.holders.at(detail::localHero).rank;
    float scale = Row{tables,175,rank}.real("fHealthScale");
    if (!scale) scale = 1.f;
    result.baseHealth = role.real("BaseHealth")*scale;
    result.baseStamina = role.real("BaseManaStamina");
    result.attack = role.real("BaseAttack");
    result.defense = role.real("BaseDefense");
    result.damage = role.real("DamagePerLevel");
    return result;
}

// Like AbilityChains::Build, connect only rows with a valid parent
// in the same ability list. Hidden player, race and class traits gate
// branches but do not increase a descendant's Combat Training rank.
std::vector<detail::Entry> readAbilities(const Worksheets &tables)
{
    std::map<int,detail::Entry> nodes;
    std::multimap<int,int> children;
    for (int id : tables.rowIds(1)) {
        if (id <= 0) continue;
        const Row ability{tables,1,id};
        const int kind = ability.number("AbilityType");
        if ((kind != 1 && kind != 3) || !ability.number("UseType") ||
            !(ability.number("ShowInChargen") & 1)) continue;
        const Row group{tables,111,ability.number("GUIType")};
        if (group.number(0x6ccfcddc)) continue; // show only when already known
        auto &node = nodes[id];
        node.category = group.id;
        node.requiresGroup = group.number("Ability");
        node.training = group.number("CombatTraining") != 0;
        node.skill = kind == 3;
        node.passive = ability.number("UseType") == 3;
        node.prerequisite = ability.number("PrereqAbility");
        node.stat = ability.number("PrereqAttribute");
        node.minimum = ability.number(0x7cfe85d1); // prerequisite attribute value
        node.level = ability.number("PrereqLevel");
        node.display.id = id;
        node.display.label = ability.text("Label");
        node.display.icon = ability.text("Icon");
        node.display.nameId = ability.number("NameStrRef");
        node.display.descriptionId = ability.number("DescStrRef");
        children.emplace(node.prerequisite,id);
    }
    std::vector<detail::Entry> result;
    const auto walk = [&](auto &self, int parent, int rank, int hidden) -> void {
        check(rank <= 32,"Invalid ability depth");
        auto [start,end] = children.equal_range(parent);
        for (auto it = start; it != end; ++it) {
            auto &entry = nodes.at(it->second);
            if (parent && entry.skill != nodes.at(parent).skill) continue;
            if (entry.category == 12) {
                check(!hidden,"Invalid nested ability gate");
                self(self,it->second,rank,it->second);
            } else {
                entry.rank = rank;
                if (hidden) entry.requiresGroup = hidden;
                result.push_back(entry);
                self(self,it->second,rank+1,hidden);
            }
        }
    };
    walk(walk,0,1,0);
    return result;
}
} // namespace

bool detail::validName(const std::string &name)
{
    if (name.empty() || name.size() > 128 || name.front() == ' ' || name.back() == ' ') return false;
    for (unsigned char c : name) if (c < 32 || c == 127) return false;
    std::wstring units;
    try { campaign::detail::appendUtf8(units,name); }
    catch (const std::runtime_error &) { return false; }
    return units.size() <= 32;
}

std::vector<Origin> detail::origins(const Worksheets &tables)
{
    std::vector<Origin> result;
    const Row background{tables,97,dalish};
    check(background.number("elf") && !background.number("mage"),"Incompatible Dalish background rules");
    for (int classId : classes) {
        check(background.number(classId == warrior ? "warrior" : "rogue"),"Disabled Dalish class");
        const Row source{tables,1001,rowId(classId)};
        const auto file = source.text("Template");
        check(file.size() > 4 && file.substr(file.size()-4) == ".utc","Invalid Dalish UTC resource");
        Origin origin{classId,source.text("StartArea"),source.text("StartWP"),file.substr(0,file.size()-4),
                      unsigned(source.number(0x8f8131ca)),unsigned(source.number(0x04baf8c7)),
                      unsigned(source.number("LastName"))};
        check(world::resourceName(origin.resource) && world::resourceName(origin.area) &&
              world::resourceName(origin.waypoint),"Invalid Dalish starting location");
        result.push_back(std::move(origin));
    }
    return result;
}

Rules load(const Worksheets &tables, const Bytes &templates)
{
    Rules result;
    auto data = std::make_shared<RuleData>();
    result.origins = detail::origins(tables);
    data->assets = detail::decode(templates,result.origins);
    result.presets = data->assets.presets;
    for (auto id : tables.rowIds(212)) {
        const Row row{tables,212,id};
        if (row.number("Race") != elf) continue;
        Voice voice{id,row.number("Gender"),unsigned(row.number(0xfe5b22c8)),row.text("Soundset")};
        check((voice.gender == male || voice.gender == female) && world::resourceName(voice.resource),
              "Invalid elf soundset");
        result.voices.push_back(std::move(voice));
    }
    for (int gender : {male,female})
        check(std::any_of(result.voices.begin(),result.voices.end(),[&](const auto &voice) {
            return voice.gender == gender;
        }),"No elf soundsets for gender");
    for (const auto &origin : result.origins)
        data->classes.emplace(origin.classId,readClass(tables,data->assets,origin));
    data->appearance = Row{tables,5,elf}.number("Appearance");
    data->tactics = Row{tables,164,1}.number("Tactics");
    check(unsigned(data->tactics) <= 64,"Invalid starting tactics count");
    data->entries = readAbilities(tables);
    data->properties.emplace(tables);
    result.data = std::move(data);
    return result;
}

Draft defaults(const Rules &rules, int gender, int classId)
{
    check(rules.data && rules.data->classes.count(classId) && (gender == male || gender == female),
          "Unsupported Dalish identity");
    Draft result;
    auto &identity = result.identity;
    identity.classId = classId;
    identity.gender = gender;
    identity.name = rules.data->classes.at(classId).names.at(gender-1);
    identity.preset = rules.presets.at(gender-1).at(0);
    for (const auto &voice : rules.voices)
        if (voice.gender == gender) { identity.soundset = voice.id; break; }
    return result;
}

namespace {
using Known = std::set<int>;

bool visible(const detail::Entry &entry, const Known &known)
{
    return !entry.requiresGroup || known.count(entry.requiresGroup);
}

bool eligible(const detail::Entry &entry, const Known &known, const Attributes &attributes)
{
    if (!visible(entry,known) || known.count(entry.display.id) || entry.level > 1 ||
        (entry.prerequisite && !known.count(entry.prerequisite))) return false;
    if (entry.stat && (unsigned(entry.stat) > attributeCount ||
                       attributes[entry.stat-1] < entry.minimum)) return false;
    if (!entry.training || entry.skill) return true;
    // CCCreatureStats::IsAbilityAvailable uses the highest acquired rank.
    for (int rank = 4; rank >= entry.rank; --rank)
        if (known.count(100100+rank-1)) return true;
    return false;
}

void validateIdentity(const Rules &rules, const Identity &id, Preview &view)
{
    if (id.race != elf || id.background != dalish || !rules.data->classes.count(id.classId))
        view.errors.emplace_back("Select a Dalish elf warrior or rogue.");
    if (id.gender != male && id.gender != female) {
        view.errors.emplace_back("Select a gender.");
        return;
    }
    if (!has(rules.presets.at(id.gender-1),id.preset)) view.errors.emplace_back("Select a head preset.");
    if (!detail::validName(id.name)) view.errors.emplace_back("Enter a valid first name.");
    if (std::none_of(rules.voices.begin(),rules.voices.end(),[&](const auto &voice) {
        return voice.id == id.soundset && voice.gender == id.gender;
    })) view.errors.emplace_back("Select a matching voice.");
}
} // namespace

Preview preview(const Rules &rules, const Draft &draft)
{
    check(bool(rules.data),"Creation rules are unavailable");
    Preview view;
    validateIdentity(rules,draft.identity,view);
    const auto role = rules.data->classes.find(draft.identity.classId);
    if (role == rules.data->classes.end()) return view;
    const auto &defaults = role->second;
    view.attributes = defaults.attributes;
    view.attributePoints = detail::attributeBudget;
    for (unsigned i = 0; i < attributeCount; ++i) {
        const int amount = draft.spent[i];
        if (amount < 0 || amount > view.attributePoints) {
            view.errors.emplace_back("Invalid attribute allocation.");
            return view;
        }
        view.attributes[i] += amount;
        view.attributePoints -= amount;
    }
    Known known(defaults.grants.begin(),defaults.grants.end());
    auto spend = [&](bool skill, const std::vector<int> &ids, int budget) {
        if (ids.size() > std::size_t(budget)) {
            view.errors.emplace_back(skill ? "Too many skills." : "Too many talents.");
            return 0;
        }
        for (const auto id : ids) {
            const auto &entries = rules.data->entries;
            const auto found = std::find_if(entries.begin(),entries.end(),[&](const auto &e) {
                return e.display.id == id && e.skill == skill;
            });
            if (found == entries.end() || !eligible(*found,known,view.attributes)) {
                view.errors.emplace_back(skill ? "Unavailable skill." : "Unavailable talent.");
                break;
            }
            known.insert(id);
            --budget;
        }
        return budget;
    };
    view.skillPoints = spend(true,draft.skills,detail::skillBudget);
    view.talentPoints = spend(false,draft.talents,detail::talentBudget);
    for (const auto &entry : rules.data->entries) {
        if (!visible(entry,known)) continue;
        auto ability = entry.display;
        ability.granted = has(defaults.grants,ability.id);
        ability.selected = !ability.granted && known.count(ability.id);
        const int remaining = entry.skill ? view.skillPoints : view.talentPoints;
        ability.available = remaining > 0 && eligible(entry,known,view.attributes);
        (entry.skill ? view.skills : view.talents).push_back(std::move(ability));
    }
    return view;
}

Draft autofill(const Rules &rules, const Draft &draft)
{
    auto view = preview(rules,draft);
    check(view.errors.empty(),"Cannot fill an invalid creation draft");
    Draft result = draft;
    const auto &role = rules.data->classes.at(result.identity.classId);
    for (unsigned i = 0; i < attributeCount && view.attributePoints; ++i) {
        const int wanted = std::max(0,role.initialSpend[i]-result.spent[i]);
        const int amount = std::min(view.attributePoints,wanted);
        result.spent[i] += amount;
        view.attributePoints -= amount;
    }
    view = preview(rules,result);
    auto choose = [&](const std::vector<Ability> &options, const std::vector<int> &priority) {
        for (int id : priority)
            for (const auto &entry : options)
                if (entry.id == id && entry.available) return id;
        // User-chosen earlier points can block the preferred chain.
        for (const auto &entry : options) if (entry.available) return entry.id;
        throw std::runtime_error("No legal starting ability");
    };
    for (int n = view.skillPoints; n; --n) {
        result.skills.push_back(choose(view.skills,role.preferredSkills));
        view = preview(rules,result);
    }
    for (int n = view.talentPoints; n; --n) {
        result.talents.push_back(choose(view.talents,role.preferredTalents));
        view = preview(rules,result);
    }
    check(view.ready(),"Starting allocation is incomplete");
    return result;
}

Draft undo(const Rules &rules, const Draft &draft, int ability)
{
    if (!has(draft.skills,ability) && !has(draft.talents,ability)) return draft;
    Draft next = draft;
    next.skills.clear();
    next.talents.clear();
    check(preview(rules,next).errors.empty(),"Invalid creation draft");
    auto retain = [&](const auto &source,auto &target) {
        for (int id : source) if (id != ability) {
            target.push_back(id);
            if (!preview(rules,next).errors.empty()) target.pop_back();
        }
    };
    retain(draft.skills,next.skills);
    retain(draft.talents,next.talents);
    return next;
}

namespace {
// Independent reference state for a completed manual creation. Apply
// ordinary stat writes through the shared property rules so that derived
// values and caps agree with the campaign VM.
void stats(const RuleData &rules, const detail::ClassRules &role, const Draft &draft,
           const Preview &view, campaign::Actor &hero)
{
    using namespace ScriptConst;
    auto state = rules.properties.value();
    state.useTemplate(hero.id);
    campaign::AreaContext context;
    context.hero = hero.id;
    std::vector<campaign::PropertyChange> pending;
    auto base = [&](int id,float value) {
        state.write(context,pending,hero.id,id,PROPERTY_VALUE_BASE,value,false,hero.immortal);
    };
    for (unsigned i = 0; i < attributeCount; ++i) base(i+1,float(role.attributes[i]));
    base(PROPERTY_SIMPLE_LEVEL,1);
    base(PROPERTY_ATTRIBUTE_ATTACK,role.attack);
    base(PROPERTY_ATTRIBUTE_DEFENSE,role.defense);
    base(PROPERTY_DEPLETABLE_HEALTH,role.baseHealth);
    base(PROPERTY_DEPLETABLE_MANA_STAMINA,role.baseStamina);
    base(27,float(draft.identity.classId));
    base(37,float(draft.identity.background));
    base(39,role.damage);
    // Remaining nonzero defaults written by sys_chargen at reset.
    base(12,1); base(31,1); base(51,1); // Damage, attack speed, healing
    base(14,10); base(29,17.5f); base(30,1); // Regeneration
    base(20,60); // Flanking angle
    // The game fills depletables after the race and class adjustments,
    // before manual point allocation. Additional Constitution/Willpower
    // raises the cap without granting a second heal.
    for (const auto id : {PROPERTY_DEPLETABLE_HEALTH,PROPERTY_DEPLETABLE_MANA_STAMINA}) {
        const auto total = state.get(context,pending,hero.id,id,PROPERTY_VALUE_TOTAL);
        state.write(context,pending,hero.id,id,PROPERTY_VALUE_CURRENT,total,false,hero.immortal);
    }
    for (unsigned i = 0; i < attributeCount; ++i)
        if (draft.spent[i]) base(i+1,float(view.attributes[i]));
    state.apply(pending);
    detail::captureStats(hero,state);
}
} // namespace

Result finish(const Rules &rules, const Draft &draft, const ObjectIds &ids)
{
    const auto view = preview(rules,draft);
    check(view.ready(),"Incomplete or invalid creation draft");
    const auto &role = rules.data->classes.at(draft.identity.classId);
    const auto origin = std::find_if(rules.origins.begin(),rules.origins.end(),[&](const auto &value) {
        return value.classId == draft.identity.classId;
    });
    check(origin != rules.origins.end(),"Missing starting origin");
    Result result = materialize(rules,origin->resource,ids);
    result.identity = draft.identity;
    result.origin = *origin;
    result.presetIds = role.presets;
    result.tacticPreset = draft.identity.classId == warrior ? 1 : 2;
    for (const auto &voice : rules.voices)
        if (voice.id == draft.identity.soundset) result.soundSet = voice.resource;
    // LoadItemsFromTemplate replaces gear only. The live actor keeps
    // default_player's object identity and behavior script.
    auto &hero = result.actor = initialHero(rules,ids.hero);
    hero.race = draft.identity.race;
    hero.gender = draft.identity.gender;
    hero.appearance = rules.data->appearance;
    hero.active = true;
    hero.followerState = ScriptConst::FOLLOWER_STATE_ACTIVE;
    hero.canLevelUp = false;
    hero.abilities = role.grants;
    hero.abilities.insert(hero.abilities.end(),draft.skills.begin(),draft.skills.end());
    hero.abilities.insert(hero.abilities.end(),draft.talents.begin(),draft.talents.end());
    stats(*rules.data,role,draft,view,hero);

    auto &inventory = result.inventory;
    auto &owner = inventory.holders.at(ids.hero);
    auto gear = std::move(owner.equipped);
    owner = rules.data->assets.gear.at("default_player").holders.at(detail::localHero);
    owner.shared = ids.party;
    owner.equipped = std::move(gear);
    owner.nameId = ~0u;
    owner.nameOverride = draft.identity.name;
    auto &party = inventory.holders.at(ids.party);
    party.capacity = 70;
    for (const auto recipe : detail::recipes) {
        const auto id = ids.allocate();
        auto value = item(rules,recipe,id);
        value.droppable = true;
        (value.plot ? party.plot : party.backpack).push_back(id);
        check(inventory.items.emplace(id,std::move(value)).second,"Duplicate recipe ID");
    }
    campaign::CreationState state(std::move(hero),std::move(inventory));
    for (int id : state.actor.abilities) {
        const auto &entries = rules.data->entries;
        auto found = std::find_if(entries.begin(),entries.end(),[&](const auto &entry) {
            return entry.display.id == id;
        });
        if (found == entries.end() || found->passive) continue;
        const int slot = state.nextFreeQuickslot(found->skill ? 9 : 0);
        if (slot < 50) state.quickslots.emplace(slot,campaign::CreationState::Quickslot{id,{},{}});
    }
    result.quickslots = std::move(state.quickslots);
    state.tacticCount(rules.data->tactics+(has(state.actor.abilities,100110) ? 1 : 0));
    result.actor = std::move(state.actor);
    result.inventory = std::move(state.inventory);
    return result;
}
} // namespace dao::vita::creation
