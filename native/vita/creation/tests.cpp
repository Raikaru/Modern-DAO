#include "detail.h"
#include "../campaign/area.h"
#include "../campaign/party.h"
#include "Game/ScriptConstants.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>

namespace dao::vita::creation {
namespace {
using detail::check;
template<class Try> void rejected(Try attempt)
{
    try { attempt(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Unexpected acceptance of invalid creator input");
}
Bytes read(const char *path)
{
    std::ifstream input(path,std::ios::binary);
    check(bool(input),"Cannot open private fixture");
    return Bytes(std::istreambuf_iterator<char>(input),{});
}

void noInstallation()
{
    // Independent fixtures exercise point and dependency accounting.
    auto data = std::make_shared<RuleData>();
    auto &role = data->classes[warrior];
    role.attributes.fill(10);
    role.initialSpend = {2,1,0,0,0,2};
    role.names = {"A","B"};
    role.grants = {9};
    role.preferredSkills = {100100};
    role.preferredTalents = {15,20};
    auto node = [&](int id) -> detail::Entry & {
        auto &entry = data->entries.emplace_back();
        entry.display.id = id;
        entry.rank = 1;
        return entry;
    };
    node(100100).skill = true;
    node(9);
    node(15).training = true;
    auto &child = node(20);
    child.prerequisite = 15;
    child.stat = 1;
    child.minimum = 12;
    node(30).level = 2;
    node(31).requiresGroup = 4000;
    Rules rules;
    rules.data = std::move(data);
    rules.presets[0] = {"em_test"};
    rules.presets[1] = {"ef_test"};
    rules.voices = {{1,male,1,"a"},{2,female,2,"b"}};
    auto draft = defaults(rules);
    check(!preview(rules,draft).ready(),"Empty draft finished");
    draft.talents = {15};
    check(!preview(rules,draft).errors.empty(),"Missing combat training was ignored");
    draft.skills = {100100};
    draft.talents = {15,20};
    check(!preview(rules,draft).errors.empty(),"Missing base attribute was ignored");
    draft.spent[0] = 2;
    auto complete = autofill(rules,draft);
    check(complete.spent == role.initialSpend && preview(rules,complete).ready(),"Autofill lost choices");
    auto less = undo(rules,complete,15);
    check(less.talents.empty() && !less.skills.empty() && complete.talents.size() == 2,"Dependent undo failed");
    check(undo(rules,complete,9).talents == complete.talents,"Automatic grant removed");
    for (const auto id : {9,15,30,31,100100,-1,1000}) {
        auto bad = complete;
        bad.talents.back() = id;
        check(!preview(rules,bad).errors.empty(),"Invalid talent accepted");
    }
    draft = complete;
    std::reverse(draft.talents.begin(),draft.talents.end());
    check(!preview(rules,draft).errors.empty(),"Prerequisite ordering ignored");
    for (int value : {-1,6,std::numeric_limits<int>::max()}) {
        auto bad = complete;
        bad.spent[0] = value;
        check(!preview(rules,bad).errors.empty(),"Overspent attributes accepted");
    }
    for (const auto name : {"","\t","\xc0\x80"," a","a ","\xf4\x90\x80\x80"}) {
        auto bad = complete;
        bad.identity.name = name;
        check(!preview(rules,bad).errors.empty(),"Invalid name accepted");
    }
    auto bad = complete;
    bad.identity.gender = female;
    check(!preview(rules,bad).errors.empty(),"Mismatched preset or voice accepted");
    bad = complete;
    bad.identity.classId = 2;
    check(!preview(rules,bad).errors.empty(),"Unsupported class accepted");
    bad = complete;
    bad.identity.race = 1;
    check(!preview(rules,bad).errors.empty(),"Unsupported race accepted");
    unsigned count = 0;
    rejected([&]{ finish(rules,bad,{1,2,3,4,[&]{ return ++count; }}); });
    check(!count,"Invalid draft allocated item IDs");
    Profile profile;
    profile.identity = complete.identity;
    profile.identity.name = "A\xc3\xab";
    profile.soundSet = "a";
    profile.quickslots.emplace(4,campaign::CreationState::Quickslot{15,"",""});
    auto bytes = encodeProfile(profile);
    check(encodeProfile(decodeProfile(rules,bytes)) == bytes,"Profile round trip failed");
    for (std::size_t i = 0; i < bytes.size(); ++i)
        rejected([&]{ decodeProfile(rules,Bytes(bytes.begin(),bytes.begin()+i)); });
    bytes.push_back(0);
    rejected([&]{ decodeProfile(rules,bytes); });
    profile.quickslots.emplace(50,campaign::CreationState::Quickslot{20,"",""});
    rejected([&]{ decodeProfile(rules,encodeProfile(profile)); });
}

std::size_t availability(const campaign::Worksheets &tables,const Rules &rules,
                         const Draft &draft,const Preview &view)
{
    campaign::Actor actor;
    actor.abilities = rules.data->classes.at(draft.identity.classId).grants;
    actor.abilities.insert(actor.abilities.end(),draft.skills.begin(),draft.skills.end());
    actor.abilities.insert(actor.abilities.end(),draft.talents.begin(),draft.talents.end());
    std::size_t count = 0;
    const auto verify = [&](const auto &list,int budget) {
        for (const auto &option : list) {
            if (option.granted || option.selected || !budget) continue;
            const bool actual = campaign::abilityAvailable(tables,actor,option.id,
                [&](int id,int) {
                    if (id == ScriptConst::PROPERTY_SIMPLE_LEVEL) return 1.f;
                    return float(view.attributes.at(id-1));
                });
            check(actual == option.available,"Ability eligibility disagrees with campaign VM");
            ++count;
        }
    };
    verify(view.skills,view.skillPoints);
    verify(view.talents,view.talentPoints);
    return count;
}

void roundTrip(const Rules &rules, const Draft &draft, const Result &result,
               const campaign::Worksheets &tables, campaign::Replay *replay)
{
    auto saved = snapshot(result);
    unsigned regenerating = 0;
    for (const auto &value : saved.party.front().saved) {
        if (value.list != campaign::SavedStat::List::ordinary || !value.current) continue;
        const auto id = int(value.id);
        check(value.regen == int(tables.number(0x62,id,0x7a3df160).value_or(0)) &&
              value.combatRegen == int(tables.number(0x62,id,0xe24b074d).value_or(0)),
              "New hero lost regeneration property links");
        if (value.regen || value.combatRegen) ++regenerating;
    }
    check(regenerating >= 2,"New hero cannot restore health and stamina");
    saved.party.front().position.emplace(std::array<float,3>{1,2,3});
    check(saved.party.front().id == saved.controlled && saved.leader == saved.controlled &&
          saved.area == result.origin.area && saved.money == 0 &&
          saved.pool && saved.pool->size() == 1 && saved.pool->front().active,"Incomplete fresh party");
    auto bytes = encodeProfile(result);
    const auto copy = decodeProfile(rules,bytes);
    check(encodeProfile(copy) == bytes && copy.identity.preset == draft.identity.preset &&
          copy.identity.name == draft.identity.name && !copy.quickslots.empty(),"Incomplete hero profile");
    if (replay) {
        replay->saves = {saved};
        auto encoded = replay->encode();
        auto decoded = campaign::Replay::decode(encoded);
        check(decoded.encode() == encoded && decoded.saves.size() == 1,"DVI5 round trip failed");
        saved = std::move(decoded.saves.front());
    }
    const auto &hero = saved.party.at(0);
    check(hero.saved.size() > 50 && hero.abilities == result.actor.abilities &&
          hero.position && hero.position->at(2) == 3 && hero.activeModals,"Lost DVI5 hero fields");
    result.inventory.validateParty(saved);
    campaign::AreaContext context;
    campaign::bindParty(context,saved);
    campaign::PropertyState properties(tables);
    for (const auto &p : hero.properties)
        check(properties.get(context,{},hero.id,p.id,ScriptConst::PROPERTY_VALUE_TOTAL) == p.total,
              "Reconstructed hero property total changed");
    for (auto id : result.actor.abilities) check(context.hasAbility(hero.id,id),"Missing live ability");
    campaign::CreationState state(hero,result.inventory);
    state.package = result.package;
    state.soundSet = copy.soundSet;
    state.tacticPreset = copy.tacticPreset;
    state.presetIds = copy.presetIds;
    state.quickslots = copy.quickslots;
    std::vector<campaign::PropertyChange> pending;
    properties.write(context,pending,hero.id,7,ScriptConst::PROPERTY_VALUE_CURRENT,17,false,false);
    properties.write(context,pending,hero.id,1001,ScriptConst::PROPERTY_VALUE_BASE,2,false);
    properties.write(context,pending,hero.id,2001,ScriptConst::PROPERTY_VALUE_BASE,3,false);
    properties.apply(pending);
    auto live = fromCampaign(rules,draft,state,properties);
    auto latest = snapshot(live);
    check(encodeProfile(live) == bytes,"Campaign profile drifted");
    campaign::bindParty(context,latest);
    check(context.property(hero.id,7,ScriptConst::PROPERTY_VALUE_CURRENT) == 17 &&
          context.property(hero.id,1001,ScriptConst::PROPERTY_VALUE_BASE) == 2 &&
          context.property(hero.id,2001,ScriptConst::PROPERTY_VALUE_BASE) == 3,
          "Committed campaign change lost");
}

void installed(const char *dvg, const char *dvh, const char *dvi)
{
    campaign::Worksheets tables(dvg);
    const auto bytes = read(dvh);
    const auto rules = load(tables,bytes);
    std::optional<campaign::Replay> replay;
    if (dvi) replay = campaign::Replay::decode(read(dvi));
    check(rules.origins.size() == 2 && rules.voices.size() == 12 && rules.presets[0].size() == 9 &&
          rules.presets[1].size() == 9 && detail::encode(rules.data->assets) == bytes,
          "Incomplete installed Dalish catalog");
    unsigned current = 1000;
    ObjectIds ids{11,24,29,37,[&]{ return current++; }};
    auto empty = begin(rules,ids);
    check(empty.actor.resource == "default_player" && empty.actor.race == 3 &&
          empty.inventory.items.size() == 1 && empty.inventory.holders.at(ids.party).capacity == 96 &&
          empty.inventory.holders.at(ids.hero).eventScript == "player_core" &&
          empty.identity.classId == 0,"Pre-creation hero differs from template");
    for (auto resource : detail::temporary) materialize(rules,resource,ids).inventory.validate();
    rejected([&]{ materialize(rules,"invalid",ids); });
    rejected([&]{ item(rules,"invalid",ids.hero); });
    rejected([&]{ begin(rules,{1,2,3,4,[]{return 4u;}}); });
    rejected([&]{ begin(rules,{1,2,3,3,[]{return 5u;}}); });
    auto corrupt = bytes;
    corrupt.front() ^= 1;
    rejected([&]{ load(tables,corrupt); });
    corrupt = bytes;
    corrupt.push_back(0);
    rejected([&]{ load(tables,corrupt); });
    corrupt.resize(bytes.size()/2);
    rejected([&]{ load(tables,corrupt); });
    unsigned identities = 0, allocations = 0;
    std::size_t checked = 0;
    for (int role : detail::classes) {
        auto initial = defaults(rules,male,role);
        const auto stats = preview(rules,initial);
        const Attributes expected = role == warrior ? Attributes{14,13,12,12,10,13} :
                                                       Attributes{10,14,14,12,14,10};
        check(stats.attributes == expected && stats.attributePoints == 5 && stats.skillPoints == 1 &&
              stats.talentPoints == 2 && stats.errors.empty(),"Incorrect starting points");
        const auto distribute = [&](auto &self, unsigned i, int left) -> void {
            if (i+1 == attributeCount) {
                initial.spent[i] = left;
                auto view = preview(rules,initial);
                check(!view.attributePoints && view.errors.empty(),"Legal point buy rejected");
                checked += availability(tables,rules,initial,view);
                check(preview(rules,autofill(rules,initial)).ready(),"Point buy cannot finish");
                ++allocations;
                return;
            }
            for (int n = 0; n <= left; ++n) {
                initial.spent[i] = n;
                self(self,i+1,left-n);
            }
        };
        distribute(distribute,0,5);
        for (int gender : {male,female}) {
            auto full = autofill(rules,defaults(rules,gender,role));
            check(full.skills == (role == warrior ? std::vector<int>{100101} : std::vector<int>{100100}) &&
                  full.talents == (role == warrior ? std::vector<int>{617,19} : std::vector<int>{100075,6}),
                  "Original class recommendations changed");
            auto baseline = finish(rules,full,ids);
            const auto &slots = baseline.quickslots;
            check(slots.size() == 3 && slots.at(0).ability == (role == warrior ? 617 : 100075) &&
                  slots.at(1).ability == (role == warrior ? 803 : 603) &&
                  slots.at(role == warrior ? 2 : 9).ability == (role == warrior ? 19 : 100071),
                  "Initial quickslots differ from sys_chargen");
            roundTrip(rules,full,baseline,tables,replay ? &*replay : nullptr);
            for (const auto &preset : rules.presets.at(gender-1))
                for (const auto &voice : rules.voices) if (voice.gender == gender) {
                    full.identity.preset = preset;
                    full.identity.soundset = voice.id;
                    const auto result = finish(rules,full,ids);
                    const auto &inventory = result.inventory;
                    const auto &owner = inventory.holders.at(ids.hero);
                    const auto &bag = inventory.holders.at(ids.party);
                    check(owner.equipped.size() == 6 && owner.activeSet == 0 && bag.capacity == 70 &&
                          bag.backpack.size() == 10 && owner.shared == ids.party &&
                          inventory.items.at(bag.backpack.front()).stack == 3,
                          "Equipment sets, recipes or potion grouping differ");
                    check(result.actor.id == ids.hero && result.actor.race == elf &&
                          result.actor.gender == gender && result.actor.appearance == 2u &&
                          result.identity.preset == preset && result.soundSet == voice.resource,
                          "Identity or voice was not preserved");
                    check(result.origin.area == "bed100ar_forest_clearing" &&
                          result.origin.waypoint == "bed100wp_start","Incorrect starting location");
                    inventory.validateParty(snapshot(result));
                    ++identities;
                }
        }
    }
    check(identities == 216 && allocations == 504,"Missing combinations");
    std::printf("identities=%u allocations=%u ability_checks=%zu snapshot_round_trips=%u\n",
                identities,allocations,checked,replay ? 4 : 0);
}
} // namespace
} // namespace dao::vita::creation

int main(int argc,char **argv) try
{
    using namespace dao::vita::creation;
    noInstallation();
    if (argc == 3 || argc == 4) installed(argv[1],argv[2],argc == 4 ? argv[3] : nullptr);
    else if (argc != 1) return 2;
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
