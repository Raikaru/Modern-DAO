#include "session.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
using Panel=ui::Panel;
using Choice=Panel::Choice;

campaign::AreaEvent event(int type,unsigned creator=~0u)
{
    campaign::AreaEvent result;
    result.type=type;
    result.creator=creator;
    return result;
}

std::string key(std::string name)
{
    for (char &c : name) if (c>='A' && c<='Z') c+='a'-'A';
    return name;
}
} // namespace

std::string Session::label(unsigned id,std::string_view fallback) const
{
    if (id && id!=~0u) {
        if (auto text=files.text.find(id); text && !text->empty()) return std::move(*text);
    }
    return std::string(fallback);
}

unsigned Session::controlled() const
{
    return files.party.controlled!=~0u ? files.party.controlled : files.party.party.front().id;
}

void Session::pause()
{
    if (paused() || busy() || !current || requestedDialog) return;
    menu=Menu::pause;
    std::vector<Choice> rows{
        {"Resume",true,slotsEnabled ? "R   Save game     R then Down   Load game" : "Return to the current area"},
        {"Party",true,"View the active party and available followers"},
        {"World map",map.primary!=~0u,map.primary!=~0u ?
            "Inspect known locations" : "No map selected by this campaign"},
        {"Controls",true,"Movement, interaction and display"},
        {"Inventory",inventory()!=nullptr,inventory() ?
            "Inspect the shared backpack and equipped items" : "No inventory snapshot available"},
        {"Attack",inventory() && files.tables && canSelectParty(controlled()),
            "Pick a target or use R + Cross during play"}
    };
    if (slotsEnabled) {
        rows.push_back({"Save game",true,"Save progress on this device"});
        rows.push_back({"Load game",true,"Return to an earlier save"});
    }
    // Last, so Save and Load keep their places. Content without quest
    // text keeps the old menu.
    if (hasJournal()) rows.push_back({"Journal",true,"Current and completed quests"});
    panel.openList("Campaign",std::move(rows));
}

bool Session::hasJournal() const
{
    for (const auto &[guid,plot] : files.plots.definitions)
        if (plot.hasQuestData()) return true;
    return false;
}

// Open quests first, newest first within each group.
void Session::journalMenu()
{
    menu=Menu::journal;
    choices.clear();
    std::vector<Choice> rows;
    const auto &entries=livePlots.quests.entries;
    for (bool completed : {false,true})
        for (auto i=entries.size();i--;) {
            const auto &entry=entries[i];
            const auto *plot=files.plots.find(entry.guid);
            if (!plot || entry.orphan || entry.completed!=completed) continue;
            choices.push_back(unsigned(i));
            rows.push_back({dialogueText(unsigned(plot->name),plot->resource),true,
                            completed ? "Completed" : "Open"});
        }
    if (rows.empty()) rows.push_back({"No quests yet",false,{}});
    panel.openList("Journal",std::move(rows));
}

void Session::journalText(unsigned index)
{
    const auto &entry=livePlots.quests.entries.at(index);
    const auto *plot=files.plots.find(entry.guid);
    if (!plot) return journalMenu();
    menu=Menu::journalEntry;
    panel.openText(dialogueText(unsigned(plot->name),plot->resource),
                   dialogueText(plot->flags.at(entry.flag).journal,"Journal text unavailable"));
}

void Session::partyMenu(bool picking)
{
    std::vector<Choice> rows;
    menu=picking ? Menu::picker : Menu::roster;
    choices.clear();
    if (picking) rows.push_back({"Continue with this party",true,"Confirm the active group"});
    const auto &actors=files.party;
    auto add=[&](const auto &member) {
        const bool leader=member.id==actors.leader;
        const bool player=member.id==actors.party.front().id;
        const bool focus=member.id==controlled();
        const bool active=std::any_of(actors.party.begin(),actors.party.end(),
            [&](const auto &a){ return a.id==member.id; });
        const auto name=displayName(member.id,player ? "Hero" : "Companion");
        std::string role=leader ? "Party leader" : active ? "In party" :
            member.followerState==ScriptConst::FOLLOWER_STATE_AVAILABLE ? "Available" : "Unavailable";
        if (focus) role+="  /  Controlled";
        if (member.followerState==ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE) role+="  /  Locked";
        if (const auto xp=experience(member.id); xp && *xp>=0 && *xp<2147483648.f)
            role+="  /  XP "+std::to_string(static_cast<int>(*xp));
        if (const auto *relation=approval(member.id))
            role+="  /  Approval "+std::to_string(relation->level);
        const bool selectable=!picking && active && canSelectParty(member.id);
        if (selectable && !focus) role="Take control  /  "+role;
        choices.push_back(member.id);
        rows.push_back({name,selectable,std::move(role)});
    };
    if (actors.pool) {
        for (const auto &member : *actors.pool) if (!member.summoned) add(member);
    } else for (const auto &member : actors.party) add(member);
    panel.openList("Party",std::move(rows));
}

void Session::destinations(bool travel)
{
    menu=travel ? Menu::travel : Menu::atlas;
    choices.clear();
    std::vector<Choice> rows;
    if (auto it=mapDefinitions.find(map.primary); it!=mapDefinitions.end()) {
        const auto &source=files.definition.maps.at(it->second);
        const auto &currentMap=map.maps.at(map.primary);
        for (std::size_t index=0; index<source.pins.size(); ++index) {
            const auto &pin=source.pins[index];
            const auto id=currentMap.pins.at(index);
            const auto &status=map.locations.at(id);
            if (status.state<=0) continue;
            const auto title=label(pin.name,pin.tag);
            auto caption=label(pin.tooltip,pin.area);
            const bool here=currentMap.player==id;
            bool enabled=travel && !here && status.state==2;
            if (here) caption="Current location";
            else if (status.state!=2) caption="Travel unavailable";
            else if (travel && (pin.area.empty() || !world::resourceName(key(pin.area)))) {
                enabled=false;
                caption="Missing destination";
            } else if (travel && currentMap.player==~0u) {
                enabled=false;
                caption="No departure point for this area";
            }
            choices.push_back(id);
            rows.push_back({title,enabled,std::move(caption)});
        }
    }
    panel.openList(travel ? "Travel" : "World map",std::move(rows));
}

void Session::refreshMenu()
{
    if (paused() || busy() || !current) return;
    if (gameMode==ScriptConst::GM_DEAD && !nextMode && modeRequests.empty()) {
        menu=Menu::defeat;
        std::vector<Choice> rows;
        rows.push_back({"Load game",slotsEnabled,
                        label(deathHint(),"Choose an earlier save or the latest autosave.")});
        if (capturedOnDeath())
            rows.push_back({"Continue",true,"Continue the campaign after capture."});
        panel.openList(capturedOnDeath() ? "Party captured" : "Party defeated",std::move(rows));
    } else if (!requests.empty()) {
        const auto &request=requests.front();
        menu=Menu::message;
        panel.openText("Message",label(request.message,"Message unavailable"));
    } else if (picker) partyMenu(true);
    else if (map.visible) destinations(true);
    else if (talking) speech();
}

void Session::reply(campaign::AreaEvent e)
{
    campaign::Signal signal{module.id,module.id,std::move(e)};
    auto effects=files.definition.receive(context(module.id),signal);
    dispatch(world::unknown,std::move(effects));
    ++totals.moduleEvents;
}

void Session::answer(unsigned slot)
{
    const auto &request=requests.front();
    if (request.showInputBox || !request.hasCallbacks ||
        slot>=request.buttons.size() || !request.buttons[slot])
        throw campaign::UnsupportedScript("Unsupported dialog selection");
    auto result=event(ScriptConst::EVENT_TYPE_POPUP_RESULT,controlled());
    result.integers={request.row,int(slot+1)};
    result.objects={request.object};
    result.strings.emplace_back();
    // Remove the old popup before the handler can present its successor.
    auto previous=std::move(requests.front());
    requests.erase(requests.begin());
    try {
        reply(std::move(result));
    } catch (...) {
        requests.insert(requests.begin(),std::move(previous));
        throw;
    }
}

void Session::chooseDestination(unsigned id)
{
    // WorldMap::RaiseBeginTravelEvent passes terrain, map type, pin and
    // tags to the installed handler. A UI selection alone never moves us.
    const auto &record=map.maps.at(map.primary);
    const auto &definition=files.definition.maps.at(mapDefinitions.at(map.primary));
    const auto pin=[&](unsigned object) -> const campaign::MapPin & {
        auto pos=std::find(record.pins.begin(),record.pins.end(),object);
        if (pos==record.pins.end()) throw std::runtime_error("Missing map marker");
        return definition.pins.at(std::size_t(pos-record.pins.begin()));
    };
    const auto &from=pin(record.player), &to=pin(id);
    if (!map.visible || record.player==id || map.locations.at(id).state!=2)
        throw std::runtime_error("Inactive travel choice");
    auto begin=event(ScriptConst::EVENT_TYPE_BEGIN_TRAVEL);
    begin.target=module.id;
    begin.strings={from.area,to.area,to.waypoint};
    begin.integers={int(from.terrain),int(to.terrain),int(definition.type)};
    begin.objects={record.player};
    auto result=files.definition.receive(context(module.id),{module.id,module.id,std::move(begin)});
    if (result.journey) {
        // The PC advances to the next handler at the end of the map
        // animation. Keep the real encounter request and staging separate.
        if (result.transition) throw campaign::UnsupportedScript("Conflicting travel requests");
        const auto &journey=*result.journey;
        if (journey.hasEncounter()) {
            result.transition=campaign::Transition{journey.encounter,journey.waypoint,module.id};
        } else {
            auto pre=event(ScriptConst::EVENT_TYPE_WORLDMAP_PRETRANSITION);
            pre.target=module.id;
            result.queued.push_back({module.id,module.id,std::move(pre)});
        }
        result.map.push_back({campaign::MapChange::Kind::close});
    }
    dispatch(world::unknown,std::move(result));
    ++totals.moduleEvents;
}

void Session::press(Panel::Key button)
{
    if (!paused()) return;
    auto result=panel.press(button);
    if (result.action==Panel::Action::none) return;
    const bool cancel=result.action==Panel::Action::cancelled;
    const auto selected=result.index;
    const auto previous=std::exchange(menu,Menu::none);
    try {
        switch (previous) {
        case Menu::defeat:
            if (!cancel && selected==1 && capturedOnDeath()) {
                if (posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
                auto revive=event(ScriptConst::EVENT_TYPE_DEATH_RES_PARTY,module.id);
                revive.objects={controlled()};
                posted.emplace(ticks+1,campaign::Signal{module.id,module.id,std::move(revive)});
                return;
            }
            break;
        case Menu::pause:
            if (cancel || !selected) return;
            if (selected==1) partyMenu(false);
            else if (selected==2) destinations(false);
            else if (selected==4) inventoryMenu(0);
            else if (selected==5) targetMenu();
            else if (hasJournal() && selected==(slotsEnabled ? 8u : 6u)) journalMenu();
            else {
                menu=Menu::info;
                panel.openText("Controls","Left stick   Walk\nRight stick   Look\nL / R   Zoom\n"
                    "Cross   Interact\nR + Cross   Attack\nStart   Pause\nCircle   Back\nSquare   Change display\n"
                    "Left / Right   Internal resolution\nL + Square   Toggle display rate");
            }
            return;
        case Menu::attackTargets:
            if (cancel) pause();
            else attack(choices.at(selected));
            return;
        case Menu::roster:
            if (cancel) pause();
            else if (choices.at(selected)!=controlled() && !selectParty(choices.at(selected)))
                partyMenu(false);
            return;
        case Menu::journal:
            if (cancel) pause();
            else journalText(choices.at(selected));
            return;
        case Menu::journalEntry: journalMenu(); return;
        case Menu::atlas: case Menu::info: pause(); return;
        case Menu::inventoryIndex:
            if (cancel) pause();
            else itemList(selected,0);
            return;
        case Menu::inventoryList:
            if (cancel) inventoryMenu(bagPage);
            else itemDetails(selected);
            return;
        case Menu::inventoryDetail:
            itemList(bagPage,bagSelection);
            return;
        case Menu::picker:
            picker=false;
            if (!cancel) reply(event(ScriptConst::EVENT_TYPE_PARTYPICKER_CLOSED,module.id));
            break;
        case Menu::travel:
            if (cancel) {
                map.visible=false;
                map.travelStatus=0;
                auto closed=event(ScriptConst::EVENT_TYPE_WORLD_MAP_CLOSED,module.id);
                closed.integers={0};
                reply(std::move(closed));
            } else chooseDestination(choices.at(selected));
            break;
        case Menu::message: {
            const auto &request=requests.front();
            if (!cancel && request.hasCallbacks && !request.showInputBox) {
                std::vector<Choice> rows;
                choices.clear();
                for (unsigned i=0; i<request.buttons.size(); ++i) {
                    const auto id=request.buttons[i];
                    if (!id || id==-1) continue;
                    choices.push_back(i);
                    rows.push_back({label(id,"Option "+std::to_string(i+1)),true,{}});
                }
                if (!rows.empty()) {
                    menu=Menu::answers;
                    panel.openList("Choose",std::move(rows));
                    return;
                }
            }
            if (request.showInputBox) say("TEXT ENTRY UNAVAILABLE");
            requests.erase(requests.begin());
            break;
        }
        case Menu::answers:
            if (!cancel) answer(choices.at(selected));
            break;
        case Menu::speech:
            // Closing an in-progress origin scene would drop its remaining
            // script actions and allow POSTLOADEXIT to run prematurely.
            if (cancel && profile && talking) speech();
            else if (cancel) talking.reset();
            else if (talking) responses();
            break;
        case Menu::responses:
            if (cancel) speech();
            else if (talking) {
                selectedResponse=choices.at(selected);
                auto line=dialogueText(talking->cursor.line(selectedResponse).text,{});
                if (line.size()>44) {
                    menu=Menu::readResponse;
                    panel.openText("Your reply",line);
                } else selectResponse(selectedResponse);
            }
            break;
        case Menu::readResponse:
            if (cancel) responses();
            else selectResponse(selectedResponse);
            break;
        case Menu::none: return;
        }
    } catch (const std::runtime_error &error) {
        failure=error.what();
        ++totals.eventErrors;
        say("CAMPAIGN RESPONSE UNAVAILABLE");
    }
    refreshMenu();
}
} // namespace dao::vita::adventure
