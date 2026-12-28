#pragma once
#include "phys_common.h"
#include "../source/include/Physics/StaticPhysicsStream.h"
#include <NXU_helper.h>

namespace physics_test {
namespace Format = Physics::StaticStream;

struct ActorRecord { int objectId; NxActor *owner; int roomId, soundMaterial; };
struct ShapeRecord { NxActor *owner; float volume; unsigned char allowEmitterSpawn; };

class Observer : public NXU_userNotify, public NXU_errorReport
{
public:
    unsigned actors = 0, shapes = 0, actorRecords = 0, shapeRecords = 0;
    unsigned meshes = 0, failures = 0, warnings = 0, links = 0;
    unsigned types[16]{};
    Format::Bindings bindings;
    NxBounds3 box;
    std::vector<ActorRecord> actorData;
    std::vector<ShapeRecord> shapeData;
    Observer() { box.setEmpty(); }
    void NXU_errorMessage(bool fatal, const char *s) override
    {
        if (fatal) ++failures; else ++warnings;
        if (failures + warnings <= 8) fprintf(stderr, "NXU %s\n", s);
    }
    void NXU_notifyActorFailed(NxActorDesc &, const char *) override { ++failures; }
    void NXU_notifyTriangleMeshFailed(NxTriangleMeshDesc &, const char *) override { ++failures; }
    void NXU_notifyTriangleMesh(NxTriangleMesh *, const char *) override { ++meshes; }
    void NXU_notifyActor(NxActor *actor, const char *properties) override
    {
        ++actors;
        if (!bindings.Attach(actor, properties, actorData.data(), shapeData.data(), actorRecords, shapeRecords))
            ++links;
        for (unsigned i = 0; i < actor->getNbShapes(); ++i) {
            NxShape *shape = actor->getShapes()[i];
            ++shapes;
            if (unsigned(shape->getType()) < 16) ++types[shape->getType()];
            NxBounds3 b;
            shape->getWorldBounds(b);
            if (b.min.isFinite() && b.max.isFinite()) box.combine(b);
        }
    }
    void decode(const Format::Data &data)
    {
        bindings.actors = data.actorCount;
        bindings.shapes = data.shapeCount;
        actorData.resize(data.actorCount);
        shapeData.resize(data.shapeCount);
        unsigned char back[16];
        for (size_t i = 0; i < actorData.size(); ++i) {
            const auto *p = data.actors + i * Format::ActorStride;
            Format::DecodeActor(actorData[i], p);
            Format::EncodeActor(back, actorData[i]);
            check(!memcmp(back, p, 16), "actor metadata changed");
        }
        for (size_t i = 0; i < shapeData.size(); ++i) {
            const auto *p = data.shapes + i * Format::ShapeStride;
            Format::DecodeShape(shapeData[i], p);
            Format::EncodeShape(back, shapeData[i]);
            check(!memcmp(back, p, 9) && back[9] == 0 && back[10] == 0 && back[11] == 0,
                  "shape metadata changed");
        }
    }
};

} // namespace physics_test
