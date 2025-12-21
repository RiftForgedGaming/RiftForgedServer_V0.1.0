// RiftAPI_LocalBind.cpp
// Bullet/RFPhys version: RiftAPI bound to RiftState + RFPhys::World using public RFPhys APIs.

#include "include/RiftAPI/Types.hpp"
#include "include/RiftAPI/Adapter.hpp"
#include "include/RiftAPI/RiftAPI.hpp"

#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

static inline std::uint32_t eid_u32(RF::EntityID id) noexcept { return id.v; }

namespace {

    static inline float Len3(float x, float y, float z) noexcept {
        return std::sqrt(x * x + y * y + z * z);
    }

    static void QuerySphereViaState(
        RF::RiftState& state,
        const RiftAPI::Vec3& c,
        float r,
        std::vector<RiftAPI::Nearby>& out)
    {
        out.clear();
        if (r <= 0.0f) return;

        const float r2 = r * r;

        state.for_each_entity([&](RF::EntityID id) {
            RF::Transform t{};
            if (!state.get_transform(id, t)) return;

            const float dx = t.px - c.x;
            const float dy = t.py - c.y;
            const float dz = t.pz - c.z;
            const float d2 = dx * dx + dy * dy + dz * dz;

            if (d2 <= r2) out.push_back({ id, d2 });
            });

        std::sort(out.begin(), out.end(),
            [](const RiftAPI::Nearby& a, const RiftAPI::Nearby& b) {
                return a.distSq < b.distSq;
            });
    }

    struct TagIndex {
        std::mutex m;
        std::unordered_map<std::string, std::vector<RF::EntityID>> tags;
    };

    static bool Contains(const std::vector<RF::EntityID>& v, RF::EntityID id) {
        return std::find(v.begin(), v.end(), id) != v.end();
    }

} // anon

RiftAPI::API MakeLocalAPI(RF::RiftState& state, RFPhys::World& phys)
{
    using namespace RiftAPI;

    auto tags = std::make_shared<TagIndex>();

    Adapter A{};

    // ---- Read ----
    A.getTransform = [&state](RF::EntityID id) -> const RF::Transform& {
        thread_local RF::Transform cache{};
        if (!state.get_transform(id, cache)) {
            static RF::Transform zero{};
            return zero;
        }
        return cache;
        };

    A.getTeam = [](RF::EntityID) -> std::uint16_t {
        return 0;
        };

    // If your new RiftState no longer has is_alive(), keep this conservative.
    A.isAlive = [](RF::EntityID) -> bool {
        return true;
        };

    A.querySphere = [&state](const Vec3& c, float r, std::uint16_t /*mask*/, std::vector<Nearby>& out) {
        QuerySphereViaState(state, c, r, out);
        };

    // ---- Write / lifecycle ----
    A.spawn = [&state, &phys](const SpawnParams& p) -> RF::EntityID {
        RF::MonsterCreateParams mp{};
        mp.archetype_id = p.archetype;
        mp.initial_transform = p.xform;
        mp.level = 1;

        RF::EntityID id = state.create_monster(mp);
        if (id.valid()) {
            RFPhys::float3 pos{ p.xform.px, p.xform.py, p.xform.pz };
            RFPhys::quat rot{}; rot.w = 1.0f;

            phys.addCapsule(
                eid_u32(id),
                0.75f,
                1.5f,
                pos,
                rot,
                1.0f,
                0x0001,
                0xFFFF,
                false
            );
        }
        return id;
        };

    A.despawn = [&state](RF::EntityID id) -> bool {
        state.destroy_entity(id);
        return true;
        };

    A.teleport = [&state, &phys](RF::EntityID id, const Vec3& p, float yaw) {
        RFPhys::float3 pos{ p.x, p.y, p.z };
        phys.setKinematicPose(eid_u32(id), pos, yaw);

        RF::Transform xf{};
        xf.px = p.x;
        xf.py = p.y;
        xf.pz = p.z;
        xf.yaw = yaw;
        state.set_transform(id, xf);
        };

    A.setDesiredVelocity = [&phys](RF::EntityID id, const Vec3& v) {
        (void)phys.setLinearVelocity(eid_u32(id), v.x, v.y, v.z);
        };

    A.faceYaw = [&state, &phys](RF::EntityID id, float yaw) {
        RFPhys::float3 pos{}; float curYaw{};
        if (!phys.getPose(eid_u32(id), pos, curYaw)) return;

        phys.setKinematicPose(eid_u32(id), pos, yaw);

        RF::Transform xf{};
        xf.px = pos.x;
        xf.py = pos.y;
        xf.pz = pos.z;
        xf.yaw = yaw;
        state.set_transform(id, xf);
        };

    A.applyDamage = [&state](RF::EntityID tgt, RF::EntityID src, int amt) {
        state.apply_damage(tgt, src, amt);
        };

    // ---- Tags ----
    A.tagAdd = [tags](const char* tag, RF::EntityID id) {
        if (!tag || !*tag) return;
        std::lock_guard<std::mutex> g(tags->m);
        auto& v = tags->tags[std::string(tag)];
        if (!Contains(v, id)) v.push_back(id);
        };

    A.tagRemove = [tags](const char* tag, RF::EntityID id) {
        if (!tag || !*tag) return;
        std::lock_guard<std::mutex> g(tags->m);

        auto it = tags->tags.find(tag);
        if (it == tags->tags.end()) return;

        auto& v = it->second;
        v.erase(std::remove(v.begin(), v.end(), id), v.end());
        if (v.empty()) tags->tags.erase(it);
        };

    A.tagCollect = [tags](const char* tag, std::vector<RF::EntityID>& out) {
        out.clear();
        if (!tag || !*tag) return;
        std::lock_guard<std::mutex> g(tags->m);

        auto it = tags->tags.find(tag);
        if (it != tags->tags.end()) out = it->second;
        };

    // ---- Physics / Nav ----
    A.losRay = [&phys](const Vec3& a, const Vec3& b) -> bool {
        RFPhys::RaycastQuery q{};
        q.origin = { a.x, a.y, a.z };
        q.dir = { b.x - a.x, b.y - a.y, b.z - a.z };

        q.maxDist = Len3(q.dir.x, q.dir.y, q.dir.z);
        if (q.maxDist <= 1e-6f) return true;

        return !phys.raycast(q).hit;
        };

    A.findPath = [](const Vec3& a, const Vec3& b, std::vector<Vec3>& out) -> bool {
        out.clear();
        out.push_back(a);
        out.push_back(b);
        return true;
        };

    A.projectToNav = [](const Vec3& p) -> Vec3 {
        return p;
        };

    return RiftAPI::API(std::move(A));
}
