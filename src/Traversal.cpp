#include "Traversal.h"

#include <algorithm>
#include <math.h>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "TraversalPhysics.h"
#include "skse/GameFormComponents.h"
#include "skse/GameForms.h"
#include "skse/GameReferences.h"
#include "skse/NiTypes.h"

void LogMessage(const char* message);

namespace
{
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
            ? "TRAV settings loaded: humanoid jump/vault is enabled; drop limit is clamped to 210 world units."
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

    bool IsWalkableLanding(const TraversalPhysics::Hit& hit)
    {
        // Do not reject a solid LE surface just because its collision layer is
        // outside the small set seen in the reference mod. The ray must still
        // hit a plane whose normal points substantially upward.
        return hit.normal.z >= 0.65f;
    }

    struct PathBlock
    {
        PathBlock() : rayType("none"), step(0), height(0.0f),
            from(0.0f, 0.0f, 0.0f), to(0.0f, 0.0f, 0.0f), hit(), queryValid(true) {}
        const char* rayType;
        UInt32 step;
        float height;
        NiPoint3 from;
        NiPoint3 to;
        TraversalPhysics::Hit hit;
        bool queryValid;
    };

    bool CheckPathRay(Actor* actor, const NiPoint3& from, const NiPoint3& to,
        const char* rayType, UInt32 step, float height, PathBlock& block)
    {
        TraversalPhysics::Hit hit{};
        const bool collided = TraversalPhysics::RayCast(actor, from, to, hit);
        if (!hit.queryValid || collided) {
            block.rayType = rayType;
            block.step = step;
            block.height = height;
            block.from = from;
            block.to = to;
            block.hit = hit;
            block.queryValid = hit.queryValid;
            return false;
        }
        return true;
    }

    bool IsPathClear(Actor* actor, const NiPoint3& start, const NiPoint3& end,
        float duration, float initialVerticalSpeed, PathBlock& block)
    {
        const float gravity = 686.0f; // LE world units/s^2, about 9.8 m/s^2 at the verified Havok scale.
        const NiPoint3 horizontal(end.x - start.x, end.y - start.y, 0.0f);
        const float radius = 32.0f;
        const float heights[] = { 35.0f, 80.0f, 125.0f };
        NiPoint3 previous = start;
        for (UInt32 step = 1; step <= 8; ++step) {
            const float u = static_cast<float>(step) / 8.0f;
            const float time = duration * u;
            NiPoint3 current(start.x + horizontal.x * u, start.y + horizontal.y * u,
                start.z + initialVerticalSpeed * time - 0.5f * gravity * time * time);
            if (step == 8) current.z = end.z;

            for (float height : heights) {
                const NiPoint3 from(previous.x, previous.y, previous.z + height);
                const NiPoint3 to(current.x, current.y, current.z + height);
                if (!CheckPathRay(actor, from, to, "body", step, height, block)) return false;
            }

            const float dx = horizontal.x / 8.0f;
            const float dy = horizontal.y / 8.0f;
            const float length = sqrtf(dx * dx + dy * dy);
            if (length > 1.0f) {
                const float sideX = -dy / length * radius;
                const float sideY = dx / length * radius;
                if (!CheckPathRay(actor,
                    NiPoint3(previous.x + sideX, previous.y + sideY, previous.z + 80.0f),
                    NiPoint3(current.x + sideX, current.y + sideY, current.z + 80.0f),
                    "left", step, 80.0f, block)) return false;
                if (!CheckPathRay(actor,
                    NiPoint3(previous.x - sideX, previous.y - sideY, previous.z + 80.0f),
                    NiPoint3(current.x - sideX, current.y - sideY, current.z + 80.0f),
                    "right", step, 80.0f, block)) return false;
            }
            previous = current;
        }
        return true;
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

    void LogPathSkip(UInt32 formId, const PathBlock& block, float duration, float peakRise)
    {
        char line[448]{};
        if (!block.queryValid) {
            sprintf_s(line,
                "TRAV skip ref=%08X reason=path_query_invalid ray=%s step=%u height=%.0f segment=(%.0f,%.0f,%.0f)->(%.0f,%.0f,%.0f) duration=%.2f peakRise=%.0f",
                formId, block.rayType, block.step, block.height,
                block.from.x, block.from.y, block.from.z, block.to.x, block.to.y, block.to.z,
                duration, peakRise);
        } else {
            sprintf_s(line,
                "TRAV skip ref=%08X reason=jump_path_blocked ray=%s step=%u height=%.0f segment=(%.0f,%.0f,%.0f)->(%.0f,%.0f,%.0f) layer=%u fraction=%.3f normal=(%.2f,%.2f,%.2f) hit=(%.0f,%.0f,%.0f) duration=%.2f peakRise=%.0f",
                formId, block.rayType, block.step, block.height,
                block.from.x, block.from.y, block.from.z, block.to.x, block.to.y, block.to.z,
                block.hit.layer, block.hit.fraction, block.hit.normal.x, block.hit.normal.y, block.hit.normal.z,
                block.hit.position.x, block.hit.position.y, block.hit.position.z, duration, peakRise);
        }
        LogMessage(line);
    }

    void LogLandingSkip(UInt32 formId, const char* reason, const TraversalPhysics::Hit& hit)
    {
        char line[448]{};
        sprintf_s(line,
            "TRAV skip ref=%08X reason=%s layer=%u fraction=%.3f normal=(%.2f,%.2f,%.2f) point=(%.0f,%.0f,%.0f)",
            formId, reason, hit.layer, hit.fraction, hit.normal.x, hit.normal.y, hit.normal.z,
            hit.position.x, hit.position.y, hit.position.z);
        LogMessage(line);
    }
}

namespace Traversal
{
    void Initialize()
    {
        LoadSettings();
    }

    void Reset()
    {
        g_actorCooldowns.clear();
        g_windowStart = 0;
        g_windowStarts = 0;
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

        const float invDistance = 1.0f / horizontalDistance;
        const float awayX = (actor->pos.x - target->pos.x) * invDistance;
        const float awayY = (actor->pos.y - target->pos.y) * invDistance;
        const NiPoint3 landingProbe(target->pos.x + awayX * 210.0f,
            target->pos.y + awayY * 210.0f, target->pos.z);

        bool obstacleQueryValid = false;
        TraversalPhysics::Hit obstacleHit{};
        const bool obstacle = HasBlockingObstacle(actor, actor->pos, landingProbe,
            obstacleQueryValid, obstacleHit);
        if (!obstacleQueryValid) {
            LogSkip(actor->formID, "obstacle_query_invalid");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }
        const float verticalGap = target->pos.z - actor->pos.z;
        if (!obstacle && fabsf(verticalGap) < 65.0f) return;

        const NiPoint3 floorStart(landingProbe.x, landingProbe.y, landingProbe.z + 100.0f);
        const NiPoint3 floorEnd(landingProbe.x, landingProbe.y,
            landingProbe.z - g_settings.maxSafeDrop - 25.0f);
        TraversalPhysics::Hit floor{};
        const bool hasLandingSurface = TraversalPhysics::RayCast(actor, floorStart, floorEnd, floor);
        if (!floor.queryValid || !hasLandingSurface) {
            LogSkip(actor->formID, "landing_floor_not_found");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }
        if (!IsWalkableLanding(floor)) {
            LogLandingSkip(actor->formID, "landing_surface_too_steep", floor);
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }

        const float landingDrop = actor->pos.z - floor.position.z;
        if (landingDrop > g_settings.maxSafeDrop || floor.position.z - actor->pos.z > g_settings.maxRise) {
            LogSkip(actor->formID, "height_outside_safe_limits");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }

        const NiPoint3 landing(landingProbe.x, landingProbe.y, floor.position.z);
        const float dz = landing.z - actor->pos.z;
        const float gravity = 686.0f;
        const float travelDistance = Distance2D(actor->pos.x, actor->pos.y, landing.x, landing.y);
        const float baseDuration = (std::min)((std::max)(travelDistance / 520.0f, 0.65f), 1.25f);
        float duration = baseDuration;
        float verticalSpeed = 0.0f;
        float peakRise = 0.0f;
        PathBlock lastBlock{};
        bool clearArcFound = false;
        bool arcWithinLimits = false;
        float lastValidDuration = 0.0f;
        float lastValidPeakRise = 0.0f;
        UInt32 arcAttempt = 0;
        // A blocked low arc triggers progressively higher, slower arcs. Each
        // candidate still has to clear every ray and remain under maxRise.
        for (arcAttempt = 0; arcAttempt < 5; ++arcAttempt) {
            duration = baseDuration + static_cast<float>(arcAttempt) * 0.15f;
            verticalSpeed = (dz + 0.5f * gravity * duration * duration) / duration;
            peakRise = verticalSpeed > 0.0f
                ? verticalSpeed * verticalSpeed / (2.0f * gravity) : 0.0f;
            if (peakRise > g_settings.maxRise || verticalSpeed > 700.0f) break;
            arcWithinLimits = true;
            lastValidDuration = duration;
            lastValidPeakRise = peakRise;
            PathBlock candidateBlock{};
            if (IsPathClear(actor, actor->pos, landing, duration, verticalSpeed, candidateBlock)) {
                clearArcFound = true;
                break;
            }
            lastBlock = candidateBlock;
        }
        if (!arcWithinLimits) {
            char line[224]{};
            sprintf_s(line,
                "TRAV skip ref=%08X reason=jump_arc_exceeds_limit duration=%.2f peakRise=%.0f limitRise=%.0f attempts=%u",
                actor->formID, duration, peakRise, g_settings.maxRise, arcAttempt);
            LogMessage(line);
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }
        if (!clearArcFound) {
            LogPathSkip(actor->formID, lastBlock, lastValidDuration, lastValidPeakRise);
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }

        if (!TraversalPhysics::CanStartJump(actor)) {
            LogSkip(actor->formID, "controller_not_grounded");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }
        if (!TraversalPhysics::NotifyJumpGraph(actor)) {
            LogSkip(actor->formID, "jump_animation_event_rejected");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }

        const NiPoint3 velocity((landing.x - actor->pos.x) / duration,
            (landing.y - actor->pos.y) / duration, verticalSpeed);
        if (!TraversalPhysics::SetJumpVelocity(actor, velocity)) {
            LogSkip(actor->formID, "character_controller_unavailable");
            g_actorCooldowns[actor->formID] = now + 2000;
            return;
        }

        g_actorCooldowns[actor->formID] = now + g_settings.actorCooldownMilliseconds;
        ++g_windowStarts;
        char line[448]{};
        sprintf_s(line,
            "TRAV jump_start kind=%s ref=%08X distance=%.0f landingDrop=%.0f peakRise=%.0f duration=%.2f obstacle=%u obstacleLayer=%u obstacleFraction=%.3f obstaclePoint=(%.0f,%.0f,%.0f) landingLayer=%u landingNormalZ=%.2f arcAttempt=%u",
            follower ? "follow" : "melee_pursuit", actor->formID, horizontalDistance,
            landingDrop, peakRise, duration, obstacle ? 1 : 0, obstacleHit.layer,
            obstacleHit.fraction, obstacleHit.position.x, obstacleHit.position.y,
            obstacleHit.position.z, floor.layer, floor.normal.z, arcAttempt);
        LogMessage(line);
    }
}
