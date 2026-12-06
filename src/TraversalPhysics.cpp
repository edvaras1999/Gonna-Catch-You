#include "TraversalPhysics.h"

#include <math.h>
#include <string.h>

#include "skse/GameFormComponents.h"
#include "skse/GameReferences.h"
#include "skse/GameTypes.h"

namespace
{
    const UInt32 kHavokScaleAddress = 0x01B11570;
    const UInt32 kBhkWorldFromCellAddress = 0x004C5430;
    const UInt32 kRayCollectorCtorAddress = 0x0045E010;
    const UInt32 kRayCollectorDtorAddress = 0x0045E140;
    const UInt32 kTransparentProbeLayer = 3;
    const UInt32 kPickObjectVtableSlot = 0x2F;
    const UInt32 kControllerGetCollisionFilterSlot = 8;
    const UInt32 kControllerSetVelocitySlot = 7;
    const UInt32 kControllerOffsetInMiddleProcess = 0x15C;
    const UInt32 kControllerCurrentStateOffset = 0x1A0;
    const UInt32 kControllerFallTimeOffset = 0x1E4;

    typedef void* (__fastcall* BhkWorldFromCell)(TESObjectCELL* cell);
    typedef void (__fastcall* RayCollectorLifecycle)(void* collector);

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

    bool IsWritableRange(const void* address, SIZE_T bytes)
    {
        MEMORY_BASIC_INFORMATION info{};
        if (!address || bytes == 0 || !VirtualQuery(address, &info, sizeof(info)) ||
            info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const DWORD protection = info.Protect & 0xFF;
        if (protection != PAGE_READWRITE && protection != PAGE_WRITECOPY &&
            protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY) return false;
        const BYTE* start = static_cast<const BYTE*>(address);
        const BYTE* end = start + bytes;
        const BYTE* regionEnd = static_cast<const BYTE*>(info.BaseAddress) + info.RegionSize;
        return end >= start && end <= regionEnd;
    }

    bool IsExecutableAddress(UInt32 address)
    {
        MEMORY_BASIC_INFORMATION info{};
        if (!address || !VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) ||
            info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const DWORD protection = info.Protect & 0xFF;
        return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
            protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
    }

    float HavokScale()
    {
        const float* scale = reinterpret_cast<const float*>(kHavokScaleAddress);
        if (!IsReadableRange(scale, sizeof(float))) return 0.0f;
        const float value = *scale;
        return value > 0.001f && value < 0.1f ? value : 0.0f;
    }

    void* CharacterController(Actor* actor)
    {
        if (!actor || !IsReadableRange(actor, sizeof(Actor)) || !actor->processManager ||
            !IsReadableRange(actor->processManager, sizeof(ActorProcessManager))) return nullptr;

        MiddleProcess* middle = actor->processManager->middleProcess;
        if (!middle || !IsReadableRange(middle, kControllerOffsetInMiddleProcess + sizeof(void*))) return nullptr;
        void* controller = *reinterpret_cast<void**>(reinterpret_cast<UInt8*>(middle) + kControllerOffsetInMiddleProcess);
        return IsReadableRange(controller, kControllerFallTimeOffset + sizeof(float)) ? controller : nullptr;
    }

    struct RayCollectorStorage
    {
        UInt8 bytes[0x320];
    };

    bool InvokeRayCollector(RayCollectorStorage& storage, RayCollectorLifecycle& destroy)
    {
        const auto construct = reinterpret_cast<RayCollectorLifecycle>(kRayCollectorCtorAddress);
        destroy = reinterpret_cast<RayCollectorLifecycle>(kRayCollectorDtorAddress);
        if (!IsExecutableAddress(kRayCollectorCtorAddress) || !IsExecutableAddress(kRayCollectorDtorAddress)) return false;
        construct(&storage);
        return true;
    }
}

namespace TraversalPhysics
{
    bool RayCast(Actor* caster, const NiPoint3& start, const NiPoint3& end, Hit& hit)
    {
        hit = Hit();
        if (!caster || !IsReadableRange(caster, sizeof(Actor)) || !caster->parentCell) return false;
        const float scale = HavokScale();
        if (scale == 0.0f) return false;

        const NiPoint3 delta(end.x - start.x, end.y - start.y, end.z - start.z);
        const float length = sqrtf(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (length < 1.0f) return false;

        const auto getWorld = reinterpret_cast<BhkWorldFromCell>(kBhkWorldFromCellAddress);
        if (!IsExecutableAddress(kBhkWorldFromCellAddress)) return false;
        void* world = getWorld(caster->parentCell);
        if (!IsReadableRange(world, sizeof(void*))) return false;

        void** worldVtable = *reinterpret_cast<void***>(world);
        if (!IsReadableRange(worldVtable, sizeof(void*) * (kPickObjectVtableSlot + 1))) return false;
        const UInt32 pickAddress = reinterpret_cast<UInt32>(worldVtable[kPickObjectVtableSlot]);
        if (!IsExecutableAddress(pickAddress)) return false;

        void* controller = CharacterController(caster);
        if (!controller) return false;
        void** controllerVtable = *reinterpret_cast<void***>(controller);
        if (!IsReadableRange(controllerVtable, sizeof(void*) * (kControllerGetCollisionFilterSlot + 1))) return false;
        const UInt32 filterAddress = reinterpret_cast<UInt32>(controllerVtable[kControllerGetCollisionFilterSlot]);
        if (!IsExecutableAddress(filterAddress)) return false;
        UInt32 collisionFilter = 0;
        typedef UInt32* (__thiscall* GetCollisionFilter)(void*, UInt32*);
        if (!reinterpret_cast<GetCollisionFilter>(filterAddress)(controller, &collisionFilter)) return false;

        __declspec(align(16)) UInt8 pickData[0xC0]{};
        RayCollectorStorage collector{};
        RayCollectorLifecycle destroyCollector = nullptr;
        if (!InvokeRayCollector(collector, destroyCollector)) return false;

        float* from = reinterpret_cast<float*>(pickData + 0x00);
        float* to = reinterpret_cast<float*>(pickData + 0x10);
        from[0] = start.x * scale; from[1] = start.y * scale; from[2] = start.z * scale; from[3] = 0.0f;
        to[0] = end.x * scale; to[1] = end.y * scale; to[2] = end.z * scale; to[3] = 0.0f;
        *reinterpret_cast<UInt32*>(pickData + 0x20) = 0;
        *reinterpret_cast<UInt32*>(pickData + 0x24) =
            (collisionFilter & ~0x7Fu) | (kTransparentProbeLayer & 0x7Fu);
        *reinterpret_cast<float*>(pickData + 0x40) = 1.0f;
        *reinterpret_cast<UInt32*>(pickData + 0x44) = 0xFFFFFFFF;
        *reinterpret_cast<UInt32*>(pickData + 0x48) = 0xFFFFFFFF;
        *reinterpret_cast<UInt32*>(pickData + 0x50) = 0xFFFFFFFF;
        *reinterpret_cast<UInt32*>(pickData + 0x70) = 0;
        *reinterpret_cast<UInt32*>(pickData + 0x80) = 0;
        *reinterpret_cast<void**>(pickData + 0xAC) = &collector;
        pickData[0xB0] = 0;

        typedef bool (__thiscall* PickObject)(void*, void*);
        const bool picked = reinterpret_cast<PickObject>(pickAddress)(world, pickData) &&
            *reinterpret_cast<float*>(pickData + 0x40) < 1.0f;
        hit.queryValid = true;
        if (picked) {
            const float fraction = *reinterpret_cast<float*>(pickData + 0x40);
            const float* normal = reinterpret_cast<const float*>(pickData + 0x30);
            if (fraction != fraction || fraction < 0.0f || fraction > 1.0f ||
                normal[0] != normal[0] || normal[1] != normal[1] || normal[2] != normal[2]) {
                hit.queryValid = false;
                destroyCollector(&collector);
                return false;
            }
            hit.fraction = fraction;
            hit.position = NiPoint3(start.x + delta.x * fraction,
                start.y + delta.y * fraction, start.z + delta.z * fraction);
            hit.normal = NiPoint3(normal[0], normal[1], normal[2]);
            const void* root = *reinterpret_cast<void* const*>(pickData + 0x80);
            if (root && IsReadableRange(root, 0x20)) {
                hit.layer = *reinterpret_cast<const UInt32*>(static_cast<const UInt8*>(root) + 0x1C) & 0x7F;
            }
        }

        // PickObject can reject its primary result after filtering while the
        // all-hit collector still contains collision data. Treat that as a
        // hit too; otherwise a blocked landing/path could be mistaken as clear.
        const UInt8* collectorBytes = collector.bytes;
        void* hitData = *reinterpret_cast<void* const*>(collectorBytes + 0x10);
        const UInt32 hitCount = *reinterpret_cast<const UInt32*>(collectorBytes + 0x14);
        if (hitCount > 4096 || (hitCount > 0 && (!hitData ||
            !IsReadableRange(hitData, static_cast<SIZE_T>(hitCount) * 0x60)))) {
            hit.queryValid = false;
            destroyCollector(&collector);
            return false;
        }
        bool collectorHitFound = false;
        if (hitCount > 0) {
            float closestFraction = picked ? hit.fraction : 1.0f;
            for (UInt32 i = 0; i < hitCount; ++i) {
                const UInt8* entry = static_cast<const UInt8*>(hitData) + i * 0x60;
                const float fraction = *reinterpret_cast<const float*>(entry + 0x10);
                const void* collidable = *reinterpret_cast<void* const*>(entry + 0x50);
                if (!collidable || !IsReadableRange(collidable, 0x20) ||
                    fraction != fraction || fraction < 0.0f || fraction > 1.0f) {
                    hit.queryValid = false;
                    destroyCollector(&collector);
                    return false;
                }
                if (fraction >= closestFraction) continue;
                const float* normal = reinterpret_cast<const float*>(entry);
                if (normal[0] != normal[0] || normal[1] != normal[1] || normal[2] != normal[2]) {
                    hit.queryValid = false;
                    destroyCollector(&collector);
                    return false;
                }
                hit.fraction = fraction;
                hit.position = NiPoint3(start.x + delta.x * fraction,
                    start.y + delta.y * fraction, start.z + delta.z * fraction);
                hit.normal = NiPoint3(normal[0], normal[1], normal[2]);
                hit.layer = *reinterpret_cast<const UInt32*>(static_cast<const UInt8*>(collidable) + 0x1C) & 0x7F;
                closestFraction = fraction;
                collectorHitFound = true;
            }
        }

        destroyCollector(&collector);
        return picked || collectorHitFound;
    }

    bool SetJumpVelocity(Actor* actor, const NiPoint3& velocityWorldUnitsPerSecond)
    {
        void* controller = CharacterController(actor);
        const float scale = HavokScale();
        if (!controller || scale == 0.0f) return false;
        if (!IsReadableRange(controller, kControllerFallTimeOffset + sizeof(float))) return false;
        UInt8* stateAddress = reinterpret_cast<UInt8*>(controller) + kControllerCurrentStateOffset;
        if (!IsWritableRange(stateAddress, sizeof(UInt32))) return false;
        const UInt32 currentState = *reinterpret_cast<const UInt32*>(stateAddress);
        if (currentState > 1) return false; // ground or the immediate jump transition only

        void** vtable = *reinterpret_cast<void***>(controller);
        if (!IsReadableRange(vtable, sizeof(void*) * (kControllerSetVelocitySlot + 1))) return false;
        const UInt32 functionAddress = reinterpret_cast<UInt32>(vtable[kControllerSetVelocitySlot]);
        if (!IsExecutableAddress(functionAddress)) return false;

        typedef void (__thiscall* SetLinearVelocity)(void*, const float*);
        __declspec(align(16)) float velocity[4] = {
            velocityWorldUnitsPerSecond.x * scale,
            velocityWorldUnitsPerSecond.y * scale,
            velocityWorldUnitsPerSecond.z * scale,
            0.0f
        };
        reinterpret_cast<SetLinearVelocity>(functionAddress)(controller, velocity);
        // LE hkpCharacterContext state 2 is kInAir. A velocity write alone leaves
        // the grounded controller free to cancel the impulse on its next update.
        *reinterpret_cast<UInt32*>(stateAddress) = 2;
        if (*reinterpret_cast<const UInt32*>(stateAddress) != 2) return false;
        return true;
    }

    bool CanStartJump(Actor* actor)
    {
        void* controller = CharacterController(actor);
        if (!controller || !IsReadableRange(controller, kControllerFallTimeOffset + sizeof(float))) return false;
        return *reinterpret_cast<const UInt32*>(
            reinterpret_cast<const UInt8*>(controller) + kControllerCurrentStateOffset) == 0;
    }

    bool IsAirborne(Actor* actor)
    {
        void* controller = CharacterController(actor);
        if (!controller || !IsReadableRange(controller, kControllerCurrentStateOffset + sizeof(UInt32))) return false;
        return *reinterpret_cast<const UInt32*>(
            reinterpret_cast<const UInt8*>(controller) + kControllerCurrentStateOffset) == 2;
    }

    bool NotifyJumpGraph(Actor* actor, const char* eventName)
    {
        if (!actor || !eventName || !*eventName || !IsReadableRange(actor, sizeof(Actor))) return false;
        IAnimationGraphManagerHolder* graph = reinterpret_cast<IAnimationGraphManagerHolder*>(
            reinterpret_cast<UInt8*>(actor) + 0x20);
        if (!IsReadableRange(graph, sizeof(void*))) return false;
        void** vtable = *reinterpret_cast<void***>(graph);
        if (!IsReadableRange(vtable, sizeof(void*) * 2)) return false;
        const UInt32 functionAddress = reinterpret_cast<UInt32>(vtable[1]);
        if (!IsExecutableAddress(functionAddress)) return false;
        typedef bool (__thiscall* NotifyAnimationGraph)(IAnimationGraphManagerHolder*, const BSFixedString&);
        BSFixedString event;
        CALL_MEMBER_FN(&event, Set)(eventName);
        if (!event.data) return false;
        const bool accepted = reinterpret_cast<NotifyAnimationGraph>(functionAddress)(graph, event);
        CALL_MEMBER_FN(&event, Release)();
        return accepted;
    }
}
