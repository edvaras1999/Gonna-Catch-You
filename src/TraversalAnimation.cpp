// NPC jump-pose playback adapted from FluidMotionNPC (GPL-3.0).
// See LICENSE and NOTICE-FluidMotionNPC.md.
#include "TraversalAnimation.h"

#include <algorithm>
#include <math.h>
#include <fstream>
#include <map>
#include <string>
#include <string.h>
#include <utility>
#include <vector>

#include "skse/GameReferences.h"
#include "skse/NiNodes.h"
#include "skse/NiObjects.h"

namespace
{
    struct Frame
    {
        float comZ;
    };

    struct Clip
    {
        std::vector<std::string> bones;
        std::vector<Frame> frames;
        std::vector<float> rotations;
        float frameSeconds;

        float Duration() const
        {
            return frames.size() > 1 ? static_cast<float>(frames.size() - 1) * frameSeconds : 0.0f;
        }

        void Sample(float seconds, std::size_t& first, std::size_t& second, float& blend) const
        {
            const float frame = (std::min)((std::max)(seconds / frameSeconds, 0.0f),
                static_cast<float>(frames.size() - 1));
            first = static_cast<std::size_t>(frame);
            second = (std::min)(first + 1, frames.size() - 1);
            blend = frame - static_cast<float>(first);
        }

        void Rotation(float seconds, std::size_t bone, float (&result)[4]) const
        {
            std::size_t first = 0, second = 0;
            float blend = 0.0f;
            Sample(seconds, first, second, blend);
            const std::size_t stride = bones.size() * 4;
            const float* a = &rotations[first * stride + bone * 4];
            const float* b = &rotations[second * stride + bone * 4];
            const float sign = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -1.0f : 1.0f;
            float length = 0.0f;
            for (int i = 0; i < 4; ++i) {
                result[i] = a[i] + (b[i] * sign - a[i]) * blend;
                length += result[i] * result[i];
            }
            if (length > 1.0e-8f) {
                const float inverseLength = 1.0f / sqrtf(length);
                for (int i = 0; i < 4; ++i) result[i] *= inverseLength;
            }
        }
    };

    struct ActorPose
    {
        ActorPose() : root(nullptr), clipKind(-1) {}
        NiNode* root;
        int clipKind;
        std::map<std::string, NiAVObject*> bones;
    };

    Clip g_clips[3];
    bool g_clipLoaded[3] = {};
    std::map<UInt32, ActorPose> g_actorPoses;
    std::string g_pluginDirectory;

    const char* ClipFile(TraversalAnimation::ClipKind kind)
    {
        switch (kind) {
        case TraversalAnimation::kJumpStart: return "GonnaCatchYou_jump_start.bin";
        case TraversalAnimation::kJumpFall: return "GonnaCatchYou_jump_fall.bin";
        case TraversalAnimation::kJumpLand: return "GonnaCatchYou_jump_land.bin";
        default: return "";
        }
    }

    bool LoadClip(TraversalAnimation::ClipKind kind)
    {
        const int index = static_cast<int>(kind);
        if (index < 0 || index >= 3) return false;
        if (g_clipLoaded[index]) return !g_clips[index].frames.empty();
        g_clipLoaded[index] = true;
        if (g_pluginDirectory.empty()) return false;

        std::ifstream file(g_pluginDirectory + "\\" + ClipFile(kind), std::ios::binary);
        auto read = [&](void* data, std::size_t size) {
            file.read(static_cast<char*>(data), static_cast<std::streamsize>(size));
            return static_cast<bool>(file);
        };

        char magic[4] = {};
        UInt32 version = 0, boneCount = 0, frameCount = 0;
        if (!read(magic, sizeof(magic)) || !read(&version, sizeof(version)) ||
            !read(&boneCount, sizeof(boneCount)) || std::string(magic, 4) != "FMCL" ||
            version != 1 || boneCount == 0 || boneCount > 256) return false;

        Clip clip{};
        for (UInt32 i = 0; i < boneCount; ++i) {
            UInt8 length = 0;
            if (!read(&length, sizeof(length)) || length == 0) return false;
            std::string name(length, '\0');
            if (!read(&name[0], length)) return false;
            clip.bones.push_back(name);
        }

        float releaseTime = 0.0f;
        UInt8 center[12] = {};
        if (!read(&clip.frameSeconds, sizeof(float)) || !read(&frameCount, sizeof(frameCount)) ||
            !read(&releaseTime, sizeof(releaseTime)) || !read(&center, sizeof(center)) ||
            frameCount < 2 || frameCount > 20000 || !(clip.frameSeconds > 0.0f)) return false;

        clip.frames.resize(frameCount);
        clip.rotations.resize(static_cast<std::size_t>(frameCount) * boneCount * 4);
        for (UInt32 frame = 0; frame < frameCount; ++frame) {
            float values[10] = {};
            if (!read(values, sizeof(values))) return false;
            Frame& output = clip.frames[frame];
            output.comZ = values[3];
            if (!read(&clip.rotations[static_cast<std::size_t>(frame) * boneCount * 4],
                static_cast<std::size_t>(boneCount) * 4 * sizeof(float))) return false;
        }

        g_clips[index] = std::move(clip);
        return true;
    }

    void QuaternionToMatrix(const float q[4], NiMatrix33& matrix)
    {
        const float w = q[0], x = q[1], y = q[2], z = q[3];
        matrix.data[0][0] = 1.0f - 2.0f * (y * y + z * z);
        matrix.data[0][1] = 2.0f * (x * y - z * w);
        matrix.data[0][2] = 2.0f * (x * z + y * w);
        matrix.data[1][0] = 2.0f * (x * y + z * w);
        matrix.data[1][1] = 1.0f - 2.0f * (x * x + z * z);
        matrix.data[1][2] = 2.0f * (y * z - x * w);
        matrix.data[2][0] = 2.0f * (x * z - y * w);
        matrix.data[2][1] = 2.0f * (y * z + x * w);
        matrix.data[2][2] = 1.0f - 2.0f * (x * x + y * y);
    }

    NiAVObject* FindBone(NiNode* root, const std::string& name)
    {
        if (!root || name.empty()) return nullptr;
        const char* query = name.c_str();
        NiAVObject* found = root->GetObjectByName(&query);
        if (found) return found;

        // Some LE skeletons omit the trailing Havok bone tag from this name.
        const std::size_t tag = name.find(" [");
        if (tag != std::string::npos) {
            std::string base = name.substr(0, tag);
            query = base.c_str();
            return root->GetObjectByName(&query);
        }
        return nullptr;
    }
}

namespace TraversalAnimation
{
    void Initialize()
    {
        char path[MAX_PATH] = {};
        HMODULE module = GetModuleHandleA("GonnaCatchYou.dll");
        if (!module || !GetModuleFileNameA(module, path, _countof(path))) return;
        char* slash = strrchr(path, '\\');
        if (!slash) return;
        *slash = '\0';
        g_pluginDirectory = path;
    }

    void Reset()
    {
        g_actorPoses.clear();
    }

    float Duration(ClipKind kind)
    {
        if (!LoadClip(kind)) return 0.0f;
        return g_clips[static_cast<int>(kind)].Duration();
    }

    void Apply(Actor* actor, ClipKind kind, float seconds)
    {
        if (!actor || !LoadClip(kind)) return;
        NiNode* root = actor->GetNiNode();
        if (!root) return;

        ActorPose& pose = g_actorPoses[actor->formID];
        if (pose.root != root || pose.clipKind != static_cast<int>(kind)) {
            pose.root = root;
            pose.clipKind = static_cast<int>(kind);
            pose.bones.clear();
            for (const std::string& name : g_clips[static_cast<int>(kind)].bones) {
                pose.bones[name] = FindBone(root, name);
            }
        }

        const Clip& clip = g_clips[static_cast<int>(kind)];
        for (std::size_t i = 0; i < clip.bones.size(); ++i) {
            const auto found = pose.bones.find(clip.bones[i]);
            if (found == pose.bones.end() || !found->second) continue;
            float rotation[4] = {};
            clip.Rotation(seconds, i, rotation);
            QuaternionToMatrix(rotation, found->second->m_localTransform.rot);
        }

        std::size_t first = 0, second = 0;
        float blend = 0.0f;
        clip.Sample(seconds, first, second, blend);
        const float comZ = clip.frames[first].comZ +
            (clip.frames[second].comZ - clip.frames[first].comZ) * blend;
        const std::string comName("NPC COM [COM ]");
        const auto com = pose.bones.find(comName);
        if (com != pose.bones.end() && com->second) {
            com->second->m_localTransform.pos.z = comZ;
        }

        NiAVObject::ControllerUpdateContext context{};
        root->UpdateDownwardPass(&context, 0);
    }
}
