#pragma once

class Actor;

#include "skse/GameTypes.h"

namespace Traversal
{
    void Initialize();
    void Reset();
    void TryStart(Actor* actor, Actor* target, bool follower, bool hostileInCombat,
        bool weaponStateKnown, bool rangedWeaponEquipped, DWORD notMovingSince, DWORD now);
}
