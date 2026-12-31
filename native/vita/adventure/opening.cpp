#include "session.h"
#include "area/avatar.h"

#include "campaign/startup.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
using namespace ScriptConst;

void account(Progress &p,const campaign::AreaEffects &e)
{
    ++p.openingEvents;
    ++p.moduleEvents;
    p.openingInstructions+=e.instructions;
    p.instructions+=e.instructions;
    p.skippedCutscenes+=unsigned(e.skippedCutscenes.size());
    p.plotChanges+=unsigned(e.plotChanges.size());
    p.randomWords+=e.randomConsumed;
    if (e.characterCreation) ++p.creationRequests;
}

void bindHero(campaign::AreaContext &ctx,const campaign::CreationState &state)
{
    const auto &hero=state.actor;
    ctx.hero=ctx.controlled=ctx.leader=hero.id;
    ctx.selected={hero.id};
    ctx.party={{hero.id,hero.tag}};
    state.bind(ctx);
}
} // namespace

Session::Opening::Opening(const Files &files)
    : rules(creation::load(*files.tables,files.templates->creation())),
      menu(rules,files.text,[&files](const std::string &resource) { return files.hasScene(resource); })
{}

campaign::AreaContext Session::openingContext()
{
    campaign::AreaContext c;
    c.module=module;
    c.pool=&opening->pool;
    c.gameMode=gameMode;
    c.previousGameMode=previousMode;
    c.milliseconds=0;
    c.worldSeconds=0;
    c.hostility=&hostility;
    c.livePlots=&livePlots;
    c.plots=&files.plots;
    c.bank=files.programs.get();
    c.worksheets=files.tables.get();
    c.statistics=&*statistics;
    c.effects=&*files.effects;
    c.combat=&combat;
    c.progression=&progression;
    if (files.definition.packages) c.packages=&*files.definition.packages;
    commands.bind(c);
    files.definition.bindCutscenes(c);
    // The original skip path still runs the installed CUT end script.
    c.skipCutscenes=true;
    c.readSetting=[](auto,auto) { return std::string{}; };
    c.lookupObject=[this](unsigned id) -> const campaign::ScriptObject * {
        if (id==module.id) return &module;
        const auto it=persistent.find(id);
        return it==persistent.end() ? nullptr : &it->second;
    };
    c.byTag=[this](std::string_view tag,int offset){ return tags.find(tag,offset); };
    c.localized=[this](unsigned id){ return label(id,{}); };
    c.canEnter=[this](const campaign::Transition &t) {
        const auto &areas=files.rules.areas;
        return std::any_of(areas.begin(),areas.end(),[&](const auto &s) { return world::equal(s,t.area); });
    };
    c.rowIds=[this](int table,std::string_view) -> const std::vector<int> & {
        if (files.tables->contains(table)) return files.tables->rowIds(table);
        const auto it=files.rules.rowIds.find(table);
        if (it==files.rules.rowIds.end()) throw campaign::UnsupportedScript("Missing creation table");
        return it->second;
    };
    auto stream=random;
    for (unsigned i=0; i<128; ++i) c.random.push_back(stream.next());
    return c;
}

void Session::beginGame()
{
    if (!files.templates || !files.tables || !statistics || files.saved || files.effects ||
        !files.party.party.empty() || !files.plots.saves.empty())
        throw std::logic_error("INVALID NEW CAMPAIGN");
    opening=std::make_unique<Opening>(files);
    auto &o=*opening;
    gameMode=GM_LOADING;
    previousMode=GM_PREGAME;
    for (const auto &[id,entry] : persistent) tags.add(entry.tag,id);
    playerId=allocate();
    o.ids={module.id,allocate(),allocate(),allocate(),[this] { return allocate(); }};
    auto &effects=files.effects.emplace();
    effects.module=module.id;
    effects.area=o.ids.area;
    auto context=openingContext();
    // GETCHARSTAGE precedes creation of the first creature. LOAD, START
    // and ENTER must observe the same default player and party objects.
    auto startup=campaign::startNewGame(files.definition,context,playerId,[&](campaign::AreaContext &c) {
        auto result=creation::begin(o.rules,o.ids);
        auto &state=o.actor.emplace(std::move(result.actor),std::move(result.inventory));
        state.package=result.package;
        auto &party=persistent[o.ids.party];
        party.id=o.ids.party;
        party.type=OBJECT_TYPE_PARTY;
        party.active=true;
        auto &actor=persistent[o.ids.hero];
        actor.id=o.ids.hero;
        actor.type=OBJECT_TYPE_CREATURE;
        actor.active=true;
        actor.tag=state.actor.tag;
        tags.add(actor.tag,actor.id);
        statistics->useTemplate(actor.id);
        bindHero(c,state);
    });
    if (!o.actor || startup.events.size()!=4) throw std::runtime_error("INCOMPLETE CAMPAIGN START");
    module=std::move(startup.module);
    hostility=std::move(startup.hostility);
    livePlots=std::move(startup.plots);
    minimapLinks=std::move(startup.minimapLinks);
    for (auto &event : startup.events) {
        auto &e=event.effects;
        if (e.characterCreation && (e.characterCreation->actor!=o.ids.hero || e.characterCreation->mode!=0))
            throw std::runtime_error("UNEXPECTED CHARACTER REQUEST");
        if (e.cutscene || e.transition || e.beginDialog)
            throw std::runtime_error("UNFINISHED OPENING ACTION");
        map.apply(e.map,{});
        account(totals,e);
        for (auto &signal : e.queued) {
            const auto delay=std::uint64_t(std::ceil(30.0*signal.delay));
            posted.emplace(std::max<std::uint64_t>(1,delay),std::move(signal));
        }
    }
    for (unsigned n=0;n<startup.randomConsumed;++n) random.next();
    if (totals.creationRequests!=1) throw std::runtime_error("CAMPAIGN DID NOT REQUEST CREATION");
    previousMode=gameMode;
    gameMode=GM_CHARGEN;
}

void Session::creationFrame(Renderer &renderer,Frame &frame,unsigned width,unsigned height,const Input &look)
{
    if (!opening) throw std::logic_error("NO CHARACTER SCREEN");
    auto &o=*opening;
    if (o.menu.page()==Creator::Page::model) {
        const auto key=o.menu.avatar();
        if (!o.model || o.preview!=key) {
            o.model.reset();
            auto pack=AssetPack::loadResource(files.scenes(key),key,true,files.budget);
            o.model=std::make_unique<Scene>(std::move(pack),renderer);
            o.preview=key;
            Input front;
            front.face=o.model->heading()+3.14159265f;
            front.zoom=-1;
            for (unsigned n=0;n<10;++n) o.model->tick(front);
        }
        Input view;
        view.lookX=look.lookX;
        view.lookY=look.lookY;
        o.model->tick(view);
        o.model->prepare(frame,width,height);
    } else {
        frame=Frame{};
        o.model.reset();
    }
    o.menu.draw(frame);
}

void Session::creationKey(ui::Panel::Key key)
{
    if (!opening) throw std::logic_error("NO CHARACTER SCREEN");
    auto &menu=opening->menu;
    menu.press(key);
    if (menu.accepted()) {
        try {
            confirmHero(menu.draft());
        } catch (const std::runtime_error &e) {
            failure=e.what();
            menu.error(failure);
        }
    }
}

void Session::confirmHero(const creation::Draft &draft,bool deferScene)
{
    // Character editing stays local until the player confirms. Execute the
    // complete sequence against staged state. Invalid input or missing
    // assets leave the draft and the original module available for retry.
    auto &o=*opening;
    const auto &identity=draft.identity;
    if (!creation::preview(o.rules,draft).ready()) throw std::runtime_error("INCOMPLETE CHARACTER");
    const auto voice=std::find_if(o.rules.voices.begin(),o.rules.voices.end(),[&](const auto &entry) {
        return entry.id==identity.soundset && entry.gender==identity.gender;
    });
    if (voice==o.rules.voices.end()) throw std::runtime_error("MISSING VOICE SET");
    auto context=openingContext();
    auto state=*o.actor;
    auto stats=*statistics;
    auto effects=*files.effects;
    auto plots=livePlots;
    auto groups=hostility;
    auto regions=map;
    auto actors=persistent;
    auto stream=random;
    auto progress=totals;
    auto schedule=posted;
    auto firstFree=nextId;
    auto ids=o.ids;
    ids.allocate=[&] {
        while (firstFree!=world::unknown && reserved.count(firstFree)) ++firstFree;
        if (firstFree==world::unknown) throw std::overflow_error("OUT OF CREATION IDS");
        return firstFree++;
    };
    const auto hero=ids.hero;
    bindHero(context,state);
    context.statistics=&stats;
    context.effects=&effects;
    context.hostility=&groups;
    context.livePlots=&plots;
    context.lookupObject=[&](unsigned id) -> const campaign::ScriptObject * {
        if (id==module.id) return &context.module;
        const auto it=actors.find(id);
        return it==actors.end() ? nullptr : &it->second;
    };
    context.creationTemplate=[&](const auto &key) {
        return creation::materialize(o.rules,key,ids).inventory;
    };
    context.creationItem=[&](const auto &key) { return creation::item(o.rules,key,ids.allocate()); };
    std::optional<campaign::Transition> transition;
    std::deque<campaign::Signal> immediate;
    auto dispatch=[&](const campaign::Signal &signal) {
        campaign::AreaEffects e;
        try {
            e=files.definition.receive(context,signal);
        } catch (const std::exception &ex) {
            throw std::runtime_error("Creation event "+std::to_string(signal.event.type)+"  "+ex.what());
        }
        if (e.cutscene || e.beginDialog || e.characterCreation || (e.transition && transition))
            throw std::runtime_error("UNHANDLED CHARACTER ACTION");
        if (e.transition) transition=e.transition;
        if (e.randomConsumed>context.random.size()) throw std::runtime_error("MISSING RANDOM INPUT");
        context.random.erase(context.random.begin(),context.random.begin()+e.randomConsumed);
        for (unsigned n=0;n<e.randomConsumed;++n) stream.next();
        e.applyLocals(module.id,context.module.locals);
        for (auto &[id,obj] : actors) e.applyLocals(id,obj.locals);
        state.apply(e);
        effects.applyChanges(e.applications,e.removals);
        if (e.nextEffectId) context.nextEffectId=effects.nextId=*e.nextEffectId;
        stats.apply(e.propertyChanges);
        groups.apply(e.groupChanges);
        plots.apply(e.plotChanges,&files.plots);
        regions.apply(e.map,{});
        account(progress,e);
        for (auto &event : e.queued) {
            if (!std::isfinite(event.delay) || event.delay<0 || event.delay>86400 ||
                schedule.size()+immediate.size()>=4096) throw std::runtime_error("BAD CREATION DELAY");
            if (event.recipient==module.id && !event.delay) immediate.push_back(std::move(event));
            else {
                const auto delay=std::uint64_t(std::ceil(double(event.delay)*30.0));
                schedule.emplace(std::max<std::uint64_t>(1,delay),std::move(event));
            }
        }
    };
    auto select=[&](int type,std::vector<int> integers={},std::vector<std::string> strings={}) {
        dispatch(campaign::creationEvent(module.id,hero,type,std::move(integers),std::move(strings)));
    };
    dispatch({module.id,module.id,modeEvent(GM_CHARGEN,GM_LOADING)});
    select(EVENT_TYPE_CHARGEN_START,{0});
    select(EVENT_TYPE_CHARGEN_SELECT_GENDER,{identity.gender});
    select(EVENT_TYPE_CHARGEN_SELECT_RACE,{identity.race,1});
    select(EVENT_TYPE_CHARGEN_SELECT_CLASS,{identity.classId,1});
    select(EVENT_TYPE_CHARGEN_SELECT_BACKGROUND,{identity.background,1});
    select(EVENT_TYPE_CHARGEN_SELECT_SOUNDSET,{},{voice->resource});
    select(EVENT_TYPE_CHARGEN_SELECT_NAME,{},{identity.name});
    constexpr int attributes[]={PROPERTY_ATTRIBUTE_STRENGTH,PROPERTY_ATTRIBUTE_DEXTERITY,
        PROPERTY_ATTRIBUTE_WILLPOWER,PROPERTY_ATTRIBUTE_MAGIC,PROPERTY_ATTRIBUTE_INTELLIGENCE,
        PROPERTY_ATTRIBUTE_CONSTITUTION};
    static_assert(std::size(attributes)==creation::attributeCount);
    for (std::size_t i=0;i<draft.spent.size();++i)
        if (draft.spent[i]) select(EVENT_TYPE_CHARGEN_ASSIGN_ATTRIBUTES,{attributes[i],draft.spent[i]});
    for (const auto *list : {&draft.skills,&draft.talents})
        for (int choice : *list) select(EVENT_TYPE_CHARGEN_ASSIGN_ABILITIES,{choice,0});
    // All purchases have already been delivered, including recommended
    // ones. Manual confirmation prevents a second auto-level allocation.
    constexpr int confirmedManual=2;
    select(EVENT_TYPE_CHARGEN_END,{0,confirmedManual});
    for (unsigned n=0;!immediate.empty();++n) {
        if (n>=256) throw std::runtime_error("RECURSIVE CREATION EVENT");
        auto signal=std::move(immediate.front());
        immediate.pop_front();
        dispatch(signal);
    }
    if (!transition) throw std::runtime_error("CAMPAIGN DID NOT START ORIGIN");
    auto result=creation::fromCampaign(o.rules,draft,state,stats);
    if (!world::equal(result.origin.area,transition->area) ||
        !world::equal(result.origin.waypoint,transition->waypoint) ||
        !files.hasScene(result.origin.area) || !files.templates->hasArea(result.origin.area))
        throw std::runtime_error("MISSING OR MISMATCHED ORIGIN");
    auto party=creation::snapshot(result);
    party.hostility=groups;
    const auto key=avatarResource(identity.classId,identity.preset,
                                  [this](const auto &id) { return files.hasScene(id); });
    AvatarSelection selected;
    selected.resource=key;
    selected.directory=files.scenes(key);
    if (!files.hasScene(key)) throw std::runtime_error("MISSING PLAYER APPEARANCE");
    avatar=std::move(selected);
    if (!deferScene) {
        stage(result.origin.area,result.origin.waypoint,{},world::unknown);
        const auto &spawn=pending->entry.feet;
        party.party.front().position={spawn.x,spawn.y,spawn.z};
    }
    files.party=std::move(party);
    files.createdInventory=std::move(result.inventory);
    packages[hero]=result.package;
    profile=std::move(static_cast<creation::Profile &>(result));
    progression.quickslots[hero]=profile->quickslots;
    nextId=firstFree;
    random=stream;
    totals=progress;
    ++totals.createdHeroes;
    module=std::move(context.module);
    persistent=std::move(actors);
    hostility=std::move(groups);
    livePlots=std::move(plots);
    map=std::move(regions);
    posted=std::move(schedule);
    files.effects=std::move(effects);
    nextEffectId=files.effects->nextId;
    statistics=std::move(stats);
    registerParty();
    commands.restore(*inventory(),ticks);
    acceptedDraft=draft;
    opening.reset();
    failure.clear();
}
} // namespace dao::vita::adventure
