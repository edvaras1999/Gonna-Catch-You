#pragma once

#include "skse/GameTypes.h"

class Actor;

namespace TraversalAnimation
{
    enum ClipKind
    {
        kJumpStart = 0,
        kJumpFall = 1,
        kJumpLand = 2
    };

    void Initialize();
    void Reset();
    float Duration(ClipKind kind);
    void Apply(Actor* actor, ClipKind kind, float seconds);
}
