#include "scene.h"
#include "../world/area.h"
#include "simd/simd.h"
#include <algorithm>
#include <cmath>

namespace dao::vita {
namespace {
constexpr unsigned none = ~0u;
constexpr unsigned heroSlot = 0, companionSlot = 1, firstResident = PartyRoster::capacity;
}

const std::vector<unsigned> &Scene::motionParts(unsigned slot) const
{
    if (slot<firstResident) return partyParts[slot];
    return visitors[assets.rigFor(slot-firstResident)].parts;
}

void Scene::initMotions()
{
    // Even packs without optional motion tracks can hold a scripted pose.
    playback.resize(firstResident+visitors.size());
    for (unsigned slot=0; slot<playback.size(); ++slot) {
        if (slot<firstResident && slot>=partySize()) continue;
        unsigned offset = 0;
        for (auto part : motionParts(slot)) {
            const auto mesh = assets.instances[part].mesh;
            if (assets.meshes[mesh].flags&motionSet) playback[slot].firstMesh = mesh;
            if (assets.meshes[mesh].flags&alternateWeapon) playback[slot].hasAlternate = true;
            avatar[mesh].motionOffset = offset;
            offset += unsigned(avatar[mesh].result.size());
        }
        if (slot>=firstResident) {
            auto &state = playback[slot];
            state.walk = motionIndex(slot,Motion::named,"walkf");
            state.run = motionIndex(slot,Motion::named,"runf");
            if (state.walk==none) state.walk = state.run;
            if (state.run==none) state.run = state.walk;
            if (visitors[slot-firstResident].simulated)
                state.standingIdle = motionIndex(slot,Motion::named,"pause");
        }
    }
}

unsigned Scene::motionSlot(MotionActor actor) const
{
    switch (actor.role) {
    case MotionActor::Role::hero:
        return !actor.index ? heroSlot : none;
    case MotionActor::Role::companion:
        if (actor.index<followers.size()) {
            const auto index = partyResident(actor.index+1);
            return index==none ? companionSlot+actor.index : firstResident+index;
        }
        break;
    case MotionActor::Role::resident:
        if (actor.index<visitors.size() && (assets.rigFor(actor.index)<actorLimit ||
                                            visitors[actor.index].supported()))
            return firstResident+actor.index;
        break;
    }
    return none;
}

unsigned Scene::modelLod(MotionActor actor) const
{
    const auto slot=motionSlot(actor);
    if (slot==none) return 3;
    for (const auto part : motionParts(slot)) {
        const auto flags=assets.meshes[assets.instances[part].mesh].flags;
        if (flags&bodyLod3) return 3;
        if (flags&bodyLod2) return 2;
    }
    // A legacy pack has a single, unmarked detail level.
    return 0;
}

bool Scene::moving(MotionActor actor) const
{
    const auto slot = motionSlot(actor);
    if (slot>=playback.size() || playback[slot].heldTrack || playback[slot].released) return false;
    if (slot<firstResident) return partyMoved[slot];
    const auto &v = visitors[slot-firstResident];
    return v.active && v.moved;
}

bool Scene::controllerReleased(MotionActor actor) const
{
    const auto slot=motionSlot(actor);
    return slot<playback.size() && playback[slot].released;
}

bool Scene::setControllerReleased(MotionActor actor, bool released)
{
    // This slot follows a promoted resident across party changes. Meshes
    // and clips can be shared, but the obstacle belongs to one placement.
    const auto slot=motionSlot(actor);
    if (slot>=playback.size()) return false;
    auto &state=playback[slot];
    if (state.released==released) return true;
    if (slot>=firstResident) {
        auto &v=visitors[slot-firstResident];
        if (!v.supported()) return false;
        if (!v.partySlot && !v.prone && v.active)
            world->setPlacementActive(v.body,!released);
        v.pendingMove=v.moved=false;
    }
    paths[slot].reset();
    state.released=released;
    return true;
}

bool Scene::isStatue(MotionActor actor) const
{
    const auto slot = motionSlot(actor);
    return slot<playback.size() && (playback[slot].holds & std::uint8_t(Hold::statue));
}

bool Scene::setStatue(MotionActor actor, bool enabled)
{
    return holdPose(actor,Hold::statue,enabled);
}

bool Scene::pauseMotion(MotionActor actor, bool paused)
{
    return holdPose(actor,Hold::effect,paused);
}

bool Scene::motionPaused(MotionActor actor) const
{
    const auto slot = motionSlot(actor);
    return slot<playback.size() && (playback[slot].holds & std::uint8_t(Hold::effect));
}

bool Scene::poseHeld(MotionActor actor) const
{
    const auto slot = motionSlot(actor);
    return slot<playback.size() && playback[slot].heldTrack.has_value();
}

bool Scene::holdPose(MotionActor actor, Hold reason, bool enabled)
{
    const auto slot = motionSlot(actor);
    if (slot>=playback.size()) return false;
    auto &state = playback[slot];
    const auto bit = std::uint8_t(reason);
    if (!enabled) {
        state.holds &= ~bit;
        if (!state.holds) state.heldTrack.reset();
        return true;
    }
    if (state.heldTrack) {
        state.holds |= bit;
        return true;
    }

    // Store a separate copy per placement. Another actor can keep
    // sampling the same rig, including its shared idle animation.
    prepareMotion(slot);
    const auto track = motionSample(slot,1.f).first;
    if (track!=none) {
        const auto &parts = motionParts(slot);
        if (!parts.empty()) motionVertices(slot,assets.instances[parts.front()].mesh,1.f);
    } else {
        for (auto part : motionParts(slot)) {
            const auto &a = avatar[assets.instances[part].mesh];
            std::copy(a.result.begin(),a.result.end(),state.vertices.begin()+a.motionOffset);
        }
        state.sampled = -1;
    }
    state.holds = bit;
    state.heldTrack = track;
    unsigned party = slot;
    if (slot>=firstResident) {
        auto &v = visitors[slot-firstResident];
        v.moved = v.pendingMove = false;
        if (!v.partySlot) return true;
        party = v.partySlot;
    }
    partyMoved[party] = false;
    partyTurn[party].reset();
    if (party) followers[party-1].command.reset();
    return true;
}

bool Scene::animationActive(MotionActor actor, unsigned animationRow) const
{
    const auto slot = motionSlot(actor);
    if (slot>=playback.size() || animationRow==none) return false;
    const auto track = motionSample(slot,1.f).first;
    return track!=none && assets.placeables.motions.tracks[track].animationRow==animationRow;
}

bool Scene::motionEnding(MotionActor actor, unsigned animationRow) const
{
    const auto slot = motionSlot(actor);
    if (slot>=playback.size() || animationRow==none) return false;
    const auto &state = playback[slot];
    if (state.heldTrack || state.loop || state.track==none ||
        assets.placeables.motions.tracks[state.track].animationRow!=animationRow) return false;
    const float elapsed = float(ticks-state.started);
    const float length = state.seconds*30.f;
    return elapsed<length && elapsed+1.f>=length;
}

bool Scene::setWeaponSet(MotionActor actor, unsigned set)
{
    const auto slot = motionSlot(actor);
    if (slot>=playback.size() || set>1 || (set && !playback[slot].hasAlternate)) return false;
    playback[slot].alternate = set!=0;
    return true;
}

unsigned Scene::weaponSet(MotionActor actor) const
{
    const auto slot = motionSlot(actor);
    return slot<playback.size() && playback[slot].alternate ? 1u : 0u;
}

unsigned Scene::motionIndex(unsigned slot, Motion action, std::string_view name, unsigned row,
                            unsigned partnerAppearance) const
{
    if (slot>=playback.size() || (action==Motion::named && name.empty() && row==none)) return none;
    const auto &tracks = assets.placeables.motions.tracks;
    const auto selected = playback[slot].alternate ? WeaponTrack::alternate : WeaponTrack::primary;
    unsigned best = none, priority = 0;
    for (unsigned i=0; i<tracks.size(); ++i) {
        const auto &track = tracks[i];
        if (track.firstMesh!=playback[slot].firstMesh) continue;
        if (row!=none) {
            if (track.animationRow!=row) continue;
        } else if (action!=Motion::named) {
            if (action!=track.kind()) continue;
        } else if (!world::equal(name,track.node) && !world::equal(name,track.resource)) continue;
        if (track.weapon()!=WeaponTrack::common && track.weapon()!=selected) continue;
        if (track.partner()!=none && track.partner()!=partnerAppearance) continue;
        // A matching sync tree overrides a generic track. Within either
        // tree prefer the current weapon set to the shared body clip.
        const unsigned rank = 1 + unsigned(track.weapon()==selected) + 2*unsigned(track.partner()!=none);
        if (rank>priority) {
            best = i;
            priority = rank;
        }
    }
    return best;
}

float Scene::motionDuration(MotionActor actor, Motion action) const
{
    const auto track = motionIndex(motionSlot(actor),action,{});
    return track==none ? 0 : assets.placeables.motions.tracks[track].seconds;
}

float Scene::motionDuration(MotionActor actor, std::string_view name) const
{
    const auto track = motionIndex(motionSlot(actor),Motion::named,name);
    return track==none ? 0 : assets.placeables.motions.tracks[track].seconds;
}

float Scene::motionDuration(MotionActor actor, unsigned animationRow, unsigned partnerAppearance) const
{
    const auto track = motionIndex(motionSlot(actor),Motion::named,{},animationRow,partnerAppearance);
    return track==none ? 0 : assets.placeables.motions.tracks[track].seconds;
}

MotionEvents Scene::motionEvents(MotionActor actor, Motion action) const
{
    return assets.placeables.motions.cues(motionIndex(motionSlot(actor),action,{}));
}

MotionEvents Scene::motionEvents(MotionActor actor, std::string_view name) const
{
    return assets.placeables.motions.cues(motionIndex(motionSlot(actor),Motion::named,name));
}

MotionEvents Scene::motionEvents(MotionActor actor, unsigned animationRow, unsigned partnerAppearance) const
{
    return assets.placeables.motions.cues(motionIndex(motionSlot(actor),Motion::named,{},animationRow,partnerAppearance));
}

bool Scene::playMotion(MotionActor actor, Motion action, float seconds)
{
    const auto slot = motionSlot(actor);
    return startMotion(slot,motionIndex(slot,action,{}),seconds);
}

bool Scene::playMotion(MotionActor actor, std::string_view name, float seconds)
{
    const auto slot = motionSlot(actor);
    return startMotion(slot,motionIndex(slot,Motion::named,name),seconds);
}

bool Scene::playMotion(MotionActor actor, unsigned animationRow, float seconds, bool loop, unsigned partnerAppearance)
{
    const auto slot = motionSlot(actor);
    return startMotion(slot,motionIndex(slot,Motion::named,{},animationRow,partnerAppearance),seconds,loop);
}

void Scene::stopMotion(MotionActor actor)
{
    const auto slot = motionSlot(actor);
    if (slot<playback.size()) playback[slot].track = none;
}

void Scene::prepareMotion(unsigned slot)
{
    auto &state = playback[slot];
    if (state.vertices.empty()) {
        // Keep immutable vertex attributes after upload discards the
        // original buffer. Only actors that play an action pay for a copy.
        unsigned size = 0;
        for (auto part : motionParts(slot))
            size += unsigned(avatar[assets.instances[part].mesh].result.size());
        state.vertices.reserve(size);
        for (auto part : motionParts(slot)) {
            const auto &source = avatar[assets.instances[part].mesh].result;
            state.vertices.insert(state.vertices.end(),source.begin(),source.end());
        }
    }
}

bool Scene::startMotion(unsigned slot, unsigned track, float seconds, bool loop)
{
    if (track==none || !(seconds>=0) || !std::isfinite(seconds)) return false;
    if (playback[slot].heldTrack) return false;
    if (slot>=firstResident && !visitors[slot-firstResident].active) return false;
    prepareMotion(slot);
    auto &state = playback[slot];
    state.track = track;
    state.loop = loop;
    state.started = ticks;
    state.seconds = seconds ? seconds : assets.placeables.motions.tracks[track].seconds;
    state.sampled = -1;
    return true;
}

std::pair<unsigned,float> Scene::motionSample(unsigned slot, float fraction) const
{
    const auto &state = playback[slot];
    if (state.heldTrack) return {*state.heldTrack,0.f};
    // Draw clocks read the same two tick endpoints as camera interpolation.
    // Preparing a view twice never advances an action or a controller.
    const auto phase = [&](unsigned started, float seconds) {
        const float elapsed = float(ticks-started)-1.f+std::clamp(fraction,0.f,1.f);
        return std::max(0.f,elapsed)/(30.f*seconds);
    };
    if (state.track!=none) {
        const auto t = phase(state.started,state.seconds);
        if (state.loop && std::isfinite(t)) return {state.track,t-std::floor(t)};
        if (t<1.f) return {state.track,t};
    }
    if (slot>=firstResident) {
        const auto &v = visitors[slot-firstResident];
        if (v.moved && state.walk!=none) {
            const auto track = v.running ? state.run : state.walk;
            const auto t = phase(v.movementStart,assets.placeables.motions.tracks[track].seconds);
            return {track,t-std::floor(t)};
        }
        if (state.standingIdle!=none && v.active && !v.prone) {
            const auto track = state.standingIdle;
            const auto t = phase(state.stood,assets.placeables.motions.tracks[track].seconds);
            return {track,t-std::floor(t)};
        }
    }
    return {none,0.f};
}

const Vertex *Scene::motionVertices(unsigned slot, unsigned mesh, float fraction)
{
    if (slot>=playback.size()) return nullptr;
    auto &state = playback[slot];
    if (state.heldTrack) return state.vertices.data()+avatar[mesh].motionOffset;
    const auto [index,progress] = motionSample(slot,fraction);
    if (index==none) return nullptr;
    const auto &motions = assets.placeables.motions;
    const auto &track = motions.tracks[index];
    const float phase = progress*(track.frames-1);
    if (state.sampled!=phase || state.sampledTrack!=index) {
        const unsigned frame = std::min(unsigned(phase),track.frames-2);
        const float t = phase-frame;
        // The first companion shares the hero palette. All other actors
        // index from zero. Ordinary pose work has finished for this view.
        const unsigned base = slot==companionSlot ? assets.member.firstBone : 0;
        const auto *a = motions.samples.data()+track.firstSample+frame*track.bones;
        const auto *b = a+track.bones;
        for (unsigned bone=0; bone<track.bones; ++bone) {
            for (int i=0; i<12; ++i) {
                const auto scale = i%4==3 ? track.translationScale : track.linearScale;
                const float lo = a[bone].m[i], hi = b[bone].m[i];
                pose[base+bone].m[i] = (lo+t*(hi-lo))*scale;
            }
        }
        for (auto part : motionParts(slot)) {
            const auto &model = avatar[assets.instances[part].mesh];
            if (!model.bind.empty())
                model.bind.update(state.vertices.data()+model.motionOffset,pose.data(),base+track.bones,usingNeon());
        }
        state.sampled = phase;
        state.sampledTrack = index;
    }
    return state.vertices.data()+avatar[mesh].motionOffset;
}
} // namespace dao::vita
