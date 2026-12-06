#pragma once

#include "skse/NiTypes.h"

class Actor;

namespace TraversalPhysics
{
    struct Hit
    {
        Hit() : position(0.0f, 0.0f, 0.0f), normal(0.0f, 0.0f, 0.0f),
            fraction(1.0f), layer(0), queryValid(false) {}

        NiPoint3 position;
        NiPoint3 normal;
        float fraction;
        UInt32 layer;
        bool queryValid;
    };

    bool RayCast(Actor* caster, const NiPoint3& start, const NiPoint3& end, Hit& hit);
    bool CanStartJump(Actor* actor);
    bool IsAirborne(Actor* actor);
    bool SetJumpVelocity(Actor* actor, const NiPoint3& velocityWorldUnitsPerSecond);
    bool NotifyJumpGraph(Actor* actor, const char* eventName);
}
