#pragma once

#include "skse/NiTypes.h"

class Actor;

namespace TraversalPhysics
{
    struct Hit
    {
        NiPoint3 position;
        NiPoint3 normal;
        float fraction;
        UInt32 layer;
        bool queryValid;
    };

    bool RayCast(Actor* caster, const NiPoint3& start, const NiPoint3& end, Hit& hit);
    bool CanStartJump(Actor* actor);
    bool SetJumpVelocity(Actor* actor, const NiPoint3& velocityWorldUnitsPerSecond);
    bool NotifyJumpGraph(Actor* actor);
}
