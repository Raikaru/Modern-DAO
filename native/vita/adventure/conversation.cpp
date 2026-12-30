#include "session.h"
#include "caption.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
std::string caption(std::string_view input, std::string_view firstName)
{
    std::string text;
    text.reserve(input.size());
    while (!input.empty()) {
        if (input.front()=='<') {
            const auto end=input.substr(0,12).find('>');
            if (end!=std::string_view::npos) {
                auto tag=input.substr(1,end-1);
                const auto same=[tag](std::string_view key) { return world::equal(tag,key); };
                if (same("FirstName/") && !firstName.empty()) text+=firstName;
                else if (same("br") || same("br/") || same("br /")) text+='\n';
                else if (!(same("emp") || same("/emp") || same("i") || same("/i") ||
                           same("b") || same("/b") || same("u") || same("/u")))
                    text.append(input.data(),end+1);
                input.remove_prefix(end+1);
                continue;
            }
        }
        text+=input.front();
        input.remove_prefix(1);
    }
    return text;
}

std::string Session::dialogueText(unsigned ref, std::string_view fallback) const
{
    const auto line=label(ref,fallback);
    if (profile) return caption(line,profile->identity.name);
    // Imported saves can carry the hero's name in the inventory owner.
    // Switching party control must never change the person being addressed.
    if (line.find('<')!=std::string::npos) return caption(line,displayName(leaderId(),"Hero"));
    return line;
}

std::string Session::displayName(unsigned id,std::string_view fallback) const
{
    if (const auto *pack=inventory()) {
        const auto entry=pack->holders.find(id);
        if (entry!=pack->holders.end()) {
            const auto &actor=entry->second;
            if (!actor.nameOverride.empty()) return actor.nameOverride;
            if (auto text=label(actor.nameId,{}); !text.empty()) return text;
        }
    }
    if (auto it=instances.find(id); it!=instances.end()) {
        const auto &object=active.objects.at(it->second);
        if (const auto *value=files.rules.displayName(name(),object.record)) {
            if (!value->literal.empty()) return value->literal;
            if (auto text=label(value->ref,{}); !text.empty()) return text;
        }
    }
    if (id==leaderId()) return "Hero";
    return std::string(fallback);
}

std::optional<Vec3> Session::speakerPosition(unsigned index) const
{
    if (index>=active.objects.size() || !active.objects[index].active) return {};
    if (auto it=partyPlacements.find(index);it!=partyPlacements.end()) return scene().partyFeet(it->second);
    const auto slot=residents.find(index);
    if (slot!=residents.end()) return scene().residentFeet(slot->second);
    return {};
}

bool Session::talks(unsigned index) const
{
    if (!files.dialogs || index>=active.objects.size()) return false;
    const auto &o=active.objects[index];
    if (!o.active || o.type!=world::Type::creature || !speakerPosition(index)) return false;
    const auto *b=active.behavior(index);
    if (!b || !b->conversation || world::equal(active.text(b->conversation),"none")) return false;
    const auto &ids=states.at(name()).ids;
    auto it=ids.find(o.record);
    return it==ids.end() || !incapacitated(it->second);
}

campaign::DialogNearest Session::dialogLookup() const
{
    // FindNearestByTag uses the caller as the origin, exact identifiers
    // and a later entry on a tie. This differs from a script area search.
    return [this](unsigned id,std::string_view tag,bool inactive) {
        if (tag.empty()) return ~0u;
        world::Point origin;
        if (auto it=instances.find(id); it!=instances.end()) {
            if (const auto p=speakerPosition(it->second)) origin={p->x,p->y,p->z};
            else origin=active.objects.at(it->second).feet;
        } else if (auto slot=partySlot(id)) {
            const auto p=scene().partyFeet(*slot);
            origin={p.x,p.y,p.z};
        } else return ~0u;
        unsigned best=~0u;
        float distance=0;
        auto consider=[&](unsigned other,std::string_view name,bool available,auto p) {
            if (name!=tag || (!available && !inactive)) return;
            const float dx=p.x-origin.x, dy=p.y-origin.y, dz=p.z-origin.z;
            const float length=std::sqrt(dx*dx+dy*dy+dz*dz);
            if (best==~0u || length<=distance) {
                best=other;
                distance=length;
            }
        };
        const auto &actors=files.party.party;
        for (unsigned slot=0;slot<renderedPartySize();++slot)
            consider(actors[slot].id,actors[slot].tag,actors[slot].active,scene().partyFeet(slot));
        for (const auto &[other,index] : instances) {
            if (!index || partyPlacements.count(index)) continue;
            const auto &obj=active.objects.at(index);
            if (const auto p=speakerPosition(index))
                consider(other,active.text(obj.tag),true,*p);
            else consider(other,active.text(obj.tag),obj.active!=0,obj.feet);
        }
        return best;
    };
}

bool Session::startConversation(unsigned index)
{
    // Orders::Talk only queues a conversation for a non-hostile creature.
    const auto id=live(index);
    auto ctx=context(id);
    if (hostility.hostile(membership(ctx,id),membership(ctx,ctx.controlled))) {
        say("HOSTILE TARGET");
        return false;
    }
    auto ref=active.behavior(index)->conversation;
    auto graph=files.dialogs->load(std::string(active.text(ref)));
    if (!graph) throw campaign::UnsupportedScript("Missing conversation");
    ++totals.orders;
    converse({id,ctx.controlled,campaign::Conversation(std::move(graph))},{});
    ++totals.conversations;
    if (!talking && !busy() && !paused()) say("NO DIALOGUE AVAILABLE");
    return true;
}

void Session::converse(Exchange next,campaign::DialogTurn turn)
{
    commitTurn(std::move(next),std::move(turn));
    // A camera-only cut has no subtitle for the text player. Advance it
    // through the original empty-reply link so that its end switches,
    // script actions and conditions run in their ordinary order. A line
    // with a choice, an actual caption or a modal request must stop.
    for (unsigned count=0;talking && !busy() && !paused() && !picker &&
                            !map.visible && requests.empty();++count) {
        const auto &cursor=talking->cursor;
        const auto &line=cursor.line(cursor.current());
        if (!line.cut || !caption(label(line.text,{})).empty()) break;
        const auto &options=cursor.choices();
        if (options.size()!=1 || options.front()!=campaign::Conversation::proceed) {
            responses();
            return;
        }
        if (count>=128) throw campaign::UnsupportedScript("Silent scene cycle");
        campaign::DialogTurn step;
        step.kind=campaign::DialogTurn::Kind::choose;
        step.reply=campaign::Conversation::proceed;
        commitTurn(*talking,std::move(step));
        ++totals.silentCuts;
    }
    refreshMenu();
}

void Session::commitTurn(Exchange next,campaign::DialogTurn turn)
{
    const auto id=next.speaker;
    auto ctx=context(id);
    const auto *source=lookup(id);
    if (!source) throw campaign::UnsupportedScript("Missing conversation owner");
    ctx.owner=*source;
    ctx.gameMode=ScriptConst::GM_DIALOG;
    turn.history=&seen;
    turn.hasText=[this](unsigned ref) { return !label(ref,{}).empty(); };
    auto effects=files.rules.scripts.converse(ctx,next.cursor,turn);
    // Keep a turn private until both its VM calls and the host validation
    // succeed. A failed reply can be retried without advancing the graph.
    if ((effects.transition || effects.beginDialog) && !next.cursor.ended())
        throw campaign::UnsupportedScript("Travel during an unfinished conversation");
    auto previous=std::exchange(talking,std::nullopt);
    try {
        const auto object=instances.find(id);
        dispatch(object==instances.end() ? world::unknown : object->second,std::move(effects),id);
    } catch (...) {
        talking=std::move(previous);
        throw;
    }
    if (busy()) {
        // The old line remains available if staging fails.
        talking=std::move(previous);
    } else if (!next.cursor.ended()) {
        talking=std::move(next);
        ++totals.lines;
    }
}

void Session::speech()
{
    const auto &row=talking->cursor.line(talking->cursor.current());
    // OWNER, PLAYER and HENCH selectors describe actors. Even an
    // ordinary tag is an object lookup key, never a display name.
    auto ctx=context(talking->speaker);
    if (auto *owner=lookup(talking->speaker)) ctx.owner=*owner;
    const auto id=campaign::dialogSpeaker(ctx,row,dialogLookup());
    menu=Menu::speech;
    auto text=dialogueText(row.text,{});
    if (text.empty() && !talking->cursor.choices().empty() &&
        talking->cursor.choices().front()!=campaign::Conversation::proceed) {
        responses();
        return;
    }
    panel.openText(displayName(id,"Conversation"),text.empty() ? "Continue" : text);
}

void Session::responses()
{
    const auto &cursor=talking->cursor;
    const auto &options=cursor.choices();
    if (options.size()==1 && options.front()==campaign::Conversation::proceed) {
        selectResponse(options.front());
        return;
    }
    std::vector<ui::Panel::Choice> rows;
    choices.clear();
    for (auto reply : options) {
        auto text=dialogueText(cursor.line(reply).text,"Unavailable response");
        const bool longLine=text.size()>44;
        rows.push_back({std::move(text),true,longLine ? "Read the full reply" : ""});
        choices.push_back(reply);
    }
    menu=Menu::responses;
    panel.openList("Your reply",std::move(rows));
}

void Session::selectResponse(unsigned id)
{
    if (!talking) return;
    campaign::DialogTurn step;
    step.kind=campaign::DialogTurn::Kind::choose;
    step.reply=id;
    converse(*talking,std::move(step));
    if (id!=campaign::Conversation::proceed) ++totals.replies;
}
} // namespace dao::vita::adventure
