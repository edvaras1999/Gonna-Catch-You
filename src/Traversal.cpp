#include "Traversal.h"

#include <algorithm>
#include <math.h>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "TraversalPhysics.h"
#include "TraversalAnimation.h"
#include "skse/GameFormComponents.h"
#include "skse/GameForms.h"
#include "skse/GameReferences.h"
#include "skse/NiTypes.h"

void LogMessage(const char* message);

namespace
{
    typedef TESForm* (__cdecl* LookupFormByIDFn)(UInt32);
    const UInt32 kLookupFormByIDAddress = 0x00451A30;
    struct Settings
    {
        bool enabled;
        UInt32 maxStartsPerWindow;
        float scanRadius;
        float minDistance;
        float maxDistance;
        float maxSafeDrop;
        float maxRise;
        DWORD stillMilliseconds;
        DWORD actorCooldownMilliseconds;
    } g_settings{ true, 2, 2500.0f, 300.0f, 1000.0f, 210.0f, 250.0f, 2500, 6000 };

    std::map<UInt32, DWORD> g_actorCooldowns;
    struct ActiveJump
    {
        DWORD started;
        DWORD flightMilliseconds;
        DWORD startWindowMilliseconds;
        DWORD landedAt;
        float startClipSeconds;
        float startX;
        float startY;
        bool descending;
        bool fallEventSent;
        bool landingStarted;
    };
    std::map<UInt32, ActiveJump> g_activeJumps;
    DWORD g_windowStart = 0;
    UInt32 g_windowStarts = 0;

    bool IsReadableRange(const void* address, SIZE_T bytes)
    {
        if (!address || bytes == 0) return false;
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(address, &info, sizeof(info)) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const BYTE* start = static_cast<const BYTE*>(address);
        const BYTE* end = start + bytes;
        const BYTE* regionEnd = static_cast<const BYTE*>(info.BaseAddress) + info.RegionSize;
        return end >= start && end <= regionEnd;
    }

    float Distance2D(float ax, float ay, float bx, float by)
    {
        const float dx = bx - ax;
        const float dy = by - ay;
        return sqrtf(dx * dx + dy * dy);
    }

    void LoadSettings()
    {
        char iniPath[MAX_PATH] = {};
        HMODULE module = GetModuleHandleA("GonnaCatchYou.dll");
        if (!module || !GetModuleFileNameA(module, iniPath, _countof(iniPath))) {
            LogMessage("TRAV settings: plugin path unavailable; using conservative defaults.");
            return;
        }
        char* slash = strrchr(iniPath, '\\');
        if (!slash) {
            LogMessage("TRAV settings: plugin directory unavailable; using conservative defaults.");
            return;
        }
        *slash = '\0';
        strcat_s(iniPath, "\\GonnaCatchYou.ini");

        g_settings.enabled = GetPrivateProfileIntA("GonnaCatchYou", "bEnableHumanoidTraversal", 1, iniPath) != 0;
        g_settings.maxStartsPerWindow = std::min<UInt32>(
            std::max<UInt32>(1, GetPrivateProfileIntA("GonnaCatchYou", "iMaxTraversalStartsPerWindow", 2, iniPath)), 2);
        g_settings.scanRadius = static_cast<float>(GetPrivateProfileIntA("GonnaCatchYou", "iTraversalScanRadius", 2500, iniPath));
        g_settings.minDistance = static_cast<float>(GetPrivateProfileIntA("GonnaCatchYou", "iTraversalMinDistance", 300, iniPath));
        g_settings.maxDistance = static_cast<float>(GetPrivateProfileIntA("GonnaCatchYou", "iTraversalMaxDistance", 1000, iniPath));
        g_settings.maxSafeDrop = static_cast<float>(GetPrivateProfileIntA("GonnaCatchYou", "iMaxSafeDropUnits", 210, iniPath));
        g_settings.maxRise = static_cast<float>(GetPrivateProfileIntA("GonnaCatchYou", "iMaxRiseUnits", 250, iniPath));
        g_settings.stillMilliseconds = std::min<DWORD>(
            std::max<DWORD>(1000, GetPrivateProfileIntA("GonnaCatchYou", "iTraversalStillMs", 2500, iniPath)), 10000);

        g_settings.scanRadius = (std::min)((std::max)(g_settings.scanRadius, 500.0f), 6000.0f);
        g_settings.minDistance = (std::min)((std::max)(g_settings.minDistance, 100.0f), 1500.0f);
        g_settings.maxDistance = (std::min)((std::max)(g_settings.maxDistance, g_settings.minDistance), 1600.0f);
        g_settings.maxSafeDrop = (std::min)((std::max)(g_settings.maxSafeDrop, 0.0f), 210.0f);
        g_settings.maxRise = (std::min)((std::max)(g_settings.maxRise, 50.0f), 350.0f);
        LogMessage(g_settings.enabled
            ? "TRAV settings loaded: humanoid jump and forced drop are enabled."
            : "TRAV settings loaded: humanoid traversal is disabled.");
    }

    bool IsFollowingPlayer(Actor* actor)
    {
        if (!actor || !actor->processManager ||
            !IsReadableRange(actor->processManager, sizeof(ActorProcessManager))) return false;
        TESPackage* package = actor->processManager->package;
        if (!package || !IsReadableRange(package, sizeof(TESPackage)) || package->formType != TESPackage::kTypeID) {
            return false;
        }
        return package->type == TESPackage::kPackageType_Follow ||
            package->type == TESPackage::kPackageType_Escort ||
            package->type == TESPackage::kPackageType_Accompany;
    }

    bool HasBlockingObstacle(Actor* actor, const NiPoint3& start, const NiPoint3& end,
        bool& queryValid, TraversalPhysics::Hit& hit)
    {
        const bool collided = TraversalPhysics::RayCast(actor,
            NiPoint3(start.x, start.y, start.z + 80.0f),
            NiPoint3(end.x, end.y, end.z + 80.0f), hit);
        queryValid = hit.queryValid;
        return collided;
    }

    void LogSkip(UInt32 formId, const char* reason)
    {
        char line[192]{};
        sprintf_s(line, "TRAV skip ref=%08X reason=%s", formId, reason);
        LogMessage(line);
    }

}

namespace Traversal
{
    void Initialize()
    {
        TraversalAnimation::Initialize();
        LoadSettings();
    }

    void Reset()
    {
        g_actorCooldowns.clear();
        g_activeJumps.clear();
        TraversalAnimation::Reset();
        g_windowStart = 0;
        g_windowStarts = 0;
    }

    void UpdateFrame(DWORD now)
    {
        for (auto it = g_activeJumps.begin(); it != g_activeJumps.end();) {
            const auto lookup = reinterpret_cast<LookupFormByIDFn>(kLookupFormByIDAddress);
            Actor* actor = static_cast<Actor*>(lookup(it->first));
            if (!actor || !actor->GetNiNode() || actor->IsDead(1)) {
                it = g_activeJumps.erase(it);
                continue;
            }

            ActiveJump& jump = it->second;
            const DWORD elapsed = now - jump.started;
            const float elapsedSeconds = static_cast<float>(elapsed) / 1000.0f;

            const bool stillAirborne = TraversalPhysics::IsAirborne(actor);
            const DWORD landingGrace = 900;
            if (stillAirborne && elapsed < jump.flightMilliseconds + landingGrace) {
                if (jump.descending) {
                    if (!jump.fallEventSent && elapsed >= 150) {
                        TraversalPhysics::NotifyJumpGraph(actor, "JumpFall");
                        jump.fallEventSent = true;
                    }
                    TraversalAnimation::Apply(actor, TraversalAnimation::kJumpFall, elapsedSeconds);
                } else if (elapsed < jump.startWindowMilliseconds) {
                    const float windowSeconds = (std::max)(0.001f,
                        static_cast<float>(jump.startWindowMilliseconds) / 1000.0f);
                    const float clipTime = elapsedSeconds / windowSeconds * jump.startClipSeconds;
                    TraversalAnimation::Apply(actor, TraversalAnimation::kJumpStart, clipTime);
                } else {
                    if (!jump.fallEventSent) {
                        TraversalPhysics::NotifyJumpGraph(actor, "JumpFall");
                        jump.fallEventSent = true;
                    }
                    TraversalAnimation::Apply(actor, TraversalAnimation::kJumpFall,
                        elapsedSeconds - jump.startClipSeconds);
                }
                ++it;
                continue;
            }

            if (!jump.landingStarted) {
                TraversalPhysics::NotifyJumpGraph(actor, "JumpLand");
                jump.landingStarted = true;
                jump.landedAt = now;
            }
            const float landSeconds = static_cast<float>(now - jump.landedAt) / 1000.0f;
            const float landDuration = TraversalAnimation::Duration(TraversalAnimation::kJumpLand);
            if (landSeconds <= landDuration) {
                TraversalAnimation::Apply(actor, TraversalAnimation::kJumpLand, landSeconds);
                ++it;
            } else {
                char line[192]{};
                const float moved = Distance2D(jump.startX, jump.startY, actor->pos.x, actor->pos.y);
                sprintf_s(line, "TRAV jump_end ref=%08X movedXY=%.0f stateInAir=%u",
                    actor->formID, moved, TraversalPhysics::IsAirborne(actor) ? 1 : 0);
                LogMessage(line);
                it = g_activeJumps.erase(it);
            }
        }
    }

    void TryStart(Actor* actor, Actor* target, bool follower, bool hostileInCombat,
        bool weaponStateKnown, bool rangedWeaponEquipped, DWORD notMovingSince, DWORD now)
    {
        if (!g_settings.enabled || !actor || !target || !actor->formID ||
            !IsReadableRange(actor, sizeof(Actor)) || !IsReadableRange(target, sizeof(Actor))) return;

        if (actor->IsDead(1)) return;
        const bool inCombat = actor->IsInCombat();
        if (inCombat && follower) return; // LE combat target is not yet verified; do not guess a follower's enemy.
        if (follower && !inCombat && !IsFollowingPlayer(actor)) return;
        if (!follower && (!hostileInCombat || !weaponStateKnown || rangedWeaponEquipped)) return;

        if (static_cast<DWORD>(now - notMovingSince) < g_settings.stillMilliseconds) return;
        auto cooldown = g_actorCooldowns.find(actor->formID);
        if (cooldown != g_actorCooldowns.end() && static_cast<LONG>(now - cooldown->second) < 0) return;

        if (!actor->parentCell || actor->parentCell != target->parentCell) return;
        const float horizontalDistance = Distance2D(actor->pos.x, actor->pos.y, target->pos.x, target->pos.y);
        if (horizontalDistance < g_settings.minDistance || horizontalDistance > g_settings.maxDistance ||
            horizontalDistance > g_settings.scanRadius) return;
        if (fabsf(actor->pos.z - target->pos.z) > g_settings.maxSafeDrop + g_settings.maxRise) return;

        if (g_windowStart == 0 || static_cast<DWORD>(now - g_windowStart) >= 2000) {
            g_windowStart = now;
            g_windowStarts = 0;
        }
        if (g_windowStarts >= g_settings.maxStartsPerWindow) return;

        const float verticalGap = target->pos.z - actor->pos.z;
        const float invDistance = 1.0f / horizontalDistance;
        const float awayX = (actor->pos.x - target->pos.x) * invDistance;
        const float awayY = (actor->pos.y - target->pos.y) * invDistance;
        const NiPoint3 landing(target->pos.x + awayX * 70.0f,
            target->pos.y + awayY * 70.0f, target->pos.z);

        bool obstacle = false;
        if (fabsf(verticalGap) < 65.0f) {
            bool obstacleQueryValid = false;
            TraversalPhysics::Hit obstacleHit{};
            obstacle = HasBlockingObstacle(actor, actor->pos, landing,
                obstacleQueryValid, obstacleHit);
            if (!obstacleQueryValid) obstacle = true;
        }
        if (!obstacle && fabsf(verticalGap) < 65.0f) return;
        const float landingDrop = actor->pos.z - landing.z;
        const float dz = landing.z - actor->pos.z;
        const float gravity = 686.0f;
        const float travelDistance = Distance2D(actor->pos.x, actor->pos.y, landing.x, landing.y);
        const float minimumDuration = dz < -20.0f ? 0.35f : (dz > 20.0f ? 0.65f : 1.05f);
        const float duration = (std::min)((std::max)(travelDistance / 520.0f, minimumDuration), 1.25f);
        const float verticalSpeed = (dz + 0.5f * gravity * duration * duration) / duration;
        const float peakRise = verticalSpeed > 0.0f
            ? verticalSpeed * verticalSpeed / (2.0f * gravity) : 0.0f;

        if (!TraversalPhysics::CanStartJump(actor)) {
            LogSkip(actor->formID, "controller_not_grounded");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }
        const bool descending = dz < -45.0f;
        const bool graphEventAccepted = TraversalPhysics::NotifyJumpGraph(actor,
            descending ? "JumpDown" : "JumpDirectionalStart");

        const NiPoint3 velocity((landing.x - actor->pos.x) / duration,
            (landing.y - actor->pos.y) / duration, verticalSpeed);
        if (!TraversalPhysics::SetJumpVelocity(actor, velocity)) {
            LogSkip(actor->formID, "character_controller_unavailable");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }

        g_actorCooldowns[actor->formID] = now + g_settings.actorCooldownMilliseconds;
        ++g_windowStarts;
        ActiveJump active{};
        active.started = now;
        active.flightMilliseconds = static_cast<DWORD>(duration * 1000.0f);
        active.startClipSeconds = TraversalAnimation::Duration(TraversalAnimation::kJumpStart);
        active.startX = actor->pos.x;
        active.startY = actor->pos.y;
        active.startWindowMilliseconds = (std::min<DWORD>)(
            static_cast<DWORD>(active.startClipSeconds * 1000.0f), 220);
        active.descending = descending;
        active.fallEventSent = false;
        active.landingStarted = false;
        g_activeJumps[actor->formID] = active;
        char line[448]{};
        sprintf_s(line,
            "TRAV jump_start kind=%s ref=%08X distance=%.0f landingDrop=%.0f peakRise=%.0f duration=%.2f obstacle=%u graphEvent=%u controllerInAir=%u",
            follower ? "follow" : "melee_pursuit", actor->formID, horizontalDistance,
            landingDrop, peakRise, duration, obstacle ? 1 : 0,
            graphEventAccepted ? 1 : 0, TraversalPhysics::IsAirborne(actor) ? 1 : 0);
        LogMessage(line);
    }
}
