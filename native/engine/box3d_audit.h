#pragma once
#include <cstddef>

class NxActor;
class NxScene;
class NxRay;

namespace dao::collision::audit {
// A successful static scene load starts an observation period. Never retain
// the input bytes or pass a Box3D result back to game code.
void attach(NxScene *scene, const void *bytes, std::size_t size, NxActor *const *actors, unsigned count) noexcept;
void release(NxScene *scene, const NxActor *removed = nullptr) noexcept;
void observe(NxScene *scene, const NxRay &ray, float distance, unsigned include,
             unsigned exclude = 0, unsigned groups = ~0u) noexcept;
} // namespace dao::collision::audit
