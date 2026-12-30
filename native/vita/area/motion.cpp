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
    if (assets.placeables.motions.empty()) return;
    playback.resize(firstResident+visitors.size());
    for (unsigned slot=0; slot<playback.size(); ++slot) {
        if (slot<firstResident && slot>=partySize()) continue;
        unsigned offset = 0;
        for (auto part : motionParts(slot)) {
            const auto mesh = assets.instances[part].mesh;
            if (assets.meshes[mesh].flags&motionSet) playback[slot].firstMesh = mesh;
            avatar[mesh].motionOffset = offset;
            offset += unsigned(avatar[mesh].result.size());
        }
    }
}

unsigned Scene::motionSlot(MotionActor actor) const
{
    switch (actor.role) {
    case MotionActor::Role::hero:
        return !actor.index ? heroSlot : none;
    case MotionActor::Role::companion:
        return actor.index<followers.size() ? companionSlot+actor.index : none;
    case MotionActor::Role::resident:
        if (actor.index<visitors.size() && assets.rigFor(actor.index)<actorLimit)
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

unsigned Scene::motionIndex(unsigned slot, Motion action, std::string_view name, unsigned row) const
{
    if (slot>=playback.size() || (action==Motion::named && name.empty() && row==none)) return none;
    const auto &tracks = assets.placeables.motions.tracks;
    for (unsigned i=0; i<tracks.size(); ++i) {
        const auto &track = tracks[i];
        if (track.firstMesh!=playback[slot].firstMesh) continue;
        if (row!=none) {
            if (track.animationRow==row) return i;
        } else if (action!=Motion::named) {
            if (action==track.action) return i;
        } else if (world::equal(name,track.node) || world::equal(name,track.resource)) return i;
    }
    return none;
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

float Scene::motionDuration(MotionActor actor, unsigned animationRow) const
{
    const auto track = motionIndex(motionSlot(actor),Motion::named,{},animationRow);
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

MotionEvents Scene::motionEvents(MotionActor actor, unsigned animationRow) const
{
    return assets.placeables.motions.cues(motionIndex(motionSlot(actor),Motion::named,{},animationRow));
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

bool Scene::playMotion(MotionActor actor, unsigned animationRow, float seconds)
{
    const auto slot = motionSlot(actor);
    return startMotion(slot,motionIndex(slot,Motion::named,{},animationRow),seconds);
}

void Scene::stopMotion(MotionActor actor)
{
    const auto slot = motionSlot(actor);
    if (slot<playback.size()) playback[slot].track = none;
}

bool Scene::startMotion(unsigned slot, unsigned track, float seconds)
{
    if (track==none || !(seconds>=0) || !std::isfinite(seconds)) return false;
    if (slot>=firstResident && !visitors[slot-firstResident].active) return false;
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
    state.track = track;
    state.started = ticks;
    state.seconds = seconds ? seconds : assets.placeables.motions.tracks[track].seconds;
    state.sampled = -1;
    return true;
}

const Vertex *Scene::motionVertices(unsigned slot, unsigned mesh, float fraction)
{
    if (slot>=playback.size()) return nullptr;
    auto &state = playback[slot];
    if (state.track==none) return nullptr;
    // Draw clocks read the same two tick endpoints as camera interpolation.
    // Preparing a view twice never advances an action or a controller.
    const float elapsed = float(ticks-state.started)-1.f+std::clamp(fraction,0.f,1.f);
    const float progress = std::max(0.f,elapsed)/(30.f*state.seconds);
    if (!(progress<1)) return nullptr;
    const auto &motions = assets.placeables.motions;
    const auto &track = motions.tracks[state.track];
    const float phase = progress*(track.frames-1);
    if (state.sampled!=phase) {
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
    }
    return state.vertices.data()+avatar[mesh].motionOffset;
}
} // namespace dao::vita
