#pragma once
#include "phys_common.h"
#include <Port/PhysicsSettings.h>
#include <Math/MathEpsilon.h>

namespace dao::test {
using physics_test::check;
namespace settings = dao::port::physics;

class Reference {
    NxControllerManager *manager{};
    NxController *controller{};
    NxGroupsMask mask{};

public:
    const settings::Capsule capsule;

    explicit Reference(NxScene &scene, float height = 0, float radius = 0)
        : capsule(settings::creatureCapsule(height, radius, true))
    {
        mask.bits0 = settings::movementMask;
        mask.bits1 = mask.bits2 = mask.bits3 = 0;
        scene.setFilterBool(true);
        scene.setFilterOps(NX_FILTEROP_AND, NX_FILTEROP_AND, NX_FILTEROP_AND);
        scene.setFilterConstant0(mask);
        scene.setFilterConstant1(mask);
        manager = NxCreateControllerManager(&NxGetFoundationSDK()->getAllocator());
        check(manager, "controller manager");
        NxCapsuleControllerDesc desc;
        desc.position = NxExtendedVec3(0, 0, 2000);
        desc.upDirection = NX_Z;
        desc.radius = capsule.radius;
        desc.height = capsule.height;
        desc.slopeLimit = float(std::cos(settings::slopeAngle)) + Math::EPSILON;
        desc.skinWidth = settings::controllerSkin;
        desc.stepOffset = settings::stepOffset;
        controller = manager->createController(&scene, desc);
        check(controller, "capsule controller");
        auto *actor = controller->getActor();
        actor->setGroup(4);
        NxGroupsMask creature = mask;
        creature.bits0 = 0x10;
        for (NxU32 i = 0; i < actor->getNbShapes(); ++i) {
            auto *shape = actor->getShapes()[i];
            shape->setGroup(4);
            shape->setGroupsMask(creature);
        }
    }

    Reference(const Reference &) = delete;
    Reference &operator=(const Reference &) = delete;

    ~Reference()
    {
        manager->releaseController(*controller);
        NxReleaseControllerManager(manager);
    }

    void reset(const NxVec3 &start)
    {
        check(controller->setPosition(NxExtendedVec3(start.x, start.y, start.z)), "teleport controller");
    }

    NxVec3 walk(float dx, float dy, NxU32 &flags, bool &retry)
    {
        const auto original = controller->getDebugPosition();
        const NxVec3 displacement(dx, dy, settings::downMove);
        auto move = [&] {
            flags = 0;
            controller->move(displacement, settings::movementMask, settings::minMove, flags, 1.0f, &mask);
        };
        move();
        retry = (flags & NXCC_COLLISION_UP) != 0;
        if (retry) {
            check(controller->setPosition(original), "retry controller");
            controller->setStepOffset(0);
            move();
            controller->setStepOffset(settings::stepOffset);
        }
        const auto p = controller->getDebugPosition();
        check(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z), "invalid reference position");
        return NxVec3(float(p.x), float(p.y), float(p.z));
    }

    void sample(FILE *out, const NxVec3 &start, float dx, float dy)
    {
        reset(start);
        NxU32 flags;
        bool retry;
        auto p = walk(dx, dy, flags, retry);
        std::fprintf(out, "%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%u,%d\n",
                     start.x, start.y, start.z, dx, dy, p.x, p.y, p.z, flags, int(retry));
    }
};
} // namespace dao::test
