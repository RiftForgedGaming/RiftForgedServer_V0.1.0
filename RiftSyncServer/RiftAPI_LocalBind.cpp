// RiftAPI_LocalBind.cpp
// Builds a RiftAPI bound to a specific RiftState + RFPhys::World (no private access).

#include "include/RiftAPI/Types.hpp"
#include "include/RiftAPI/Adapter.hpp"
#include "include/RiftAPI/RiftAPI.hpp"

#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

// Helper: pack/unpack RF::EntityID <-> uint32 handle used by physics.
static inline uint32_t eid_u32(RF::EntityID id) noexcept { return id.v; }

namespace RiftLocal {

    // sphere query via RiftState (no private internals)
    static void querySphere_viaState(RF::RiftState& state,
        const RiftAPI::Vec3& c, float r,
        std::vector<RiftAPI::Nearby>& out)
    {
        out.clear();
        const float r2 = r * r;
        state.for_each_entity([&](RF::EntityID id) {
            RF::Transform t{};
            if (!state.get_transform(id, t)) return;
            const float dx = t.px - c.x, dy = t.py - c.y, dz = t.pz - c.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= r2) out.push_back({ id, d2 });
            });
        std::sort(out.begin(), out.end(),
            [](const RiftAPI::Nearby& a, const RiftAPI::Nearby& b) { return a.distSq < b.distSq; });
    }

} // namespace RiftLocal

// Public factory you can call from your server TU.
RiftAPI::API MakeLocalAPI(RF::RiftState& state, RFPhys::World& phys)
{
    using namespace RiftAPI;

    // Optional tags registry for commands/tests (clean up on your despawn path as needed).
    static std::unordered_map<std::string, std::vector<RF::EntityID>> tagIndex;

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
    A.getTeam = [](RF::EntityID) { return uint16_t(0); };
    A.isAlive = [&state](RF::EntityID id) { return state.is_alive(id); };
    A.querySphere = [&state](const Vec3& c, float r, uint16_t /*mask*/, std::vector<Nearby>& out) {
        RiftLocal::querySphere_viaState(state, c, r, out);
        };

    // ---- Write / lifecycle ----
    A.spawn = [&state, &phys](const SpawnParams& p)->RF::EntityID {
        // Use your public MonsterCreateParams path.
        RF::MonsterCreateParams mp{};
        mp.archetype_id = p.archetype;
        mp.initial_transform = p.xform;
        mp.level = 1;
        RF::EntityID id = state.create_monster(mp);
        if (id.valid()) {
            // Add a dynamic capsule so the thing exists in physics immediately.
            RFPhys::float3 pos{ p.xform.px, p.xform.py, p.xform.pz };
            RFPhys::quat   rot{}; rot.w = 1.f;
            phys.addCapsule(eid_u32(id), /*radius*/0.75f, /*height*/1.5f,
                pos, rot, /*mass*/1.0f,
                /*group*/0x0001, /*mask*/0xFFFF,
                /*isKinematic*/false);
        }
        return id;
        };

    A.despawn = [&state](RF::EntityID id) {
        if (!state.is_alive(id)) return false;
        state.destroy_entity(id);
        return true;
        };

    A.teleport = [&state, &phys](RF::EntityID id, const Vec3& p, float yaw) {
        // For kinematic teleports we set Bullet pose and mirror it in state.
        RFPhys::float3 pos{ p.x, p.y, p.z };
        phys.setKinematicPose(eid_u32(id), pos, yaw);
        state.set_transform(id, RF::Transform{ p.x, p.y, p.z, yaw });
        };

    A.setDesiredVelocity = [&phys](RF::EntityID id, const Vec3& v) {
        // Use public velocity setter only; avoid private getBody().
        (void)phys.setLinearVelocity(eid_u32(id), v.x, v.y, v.z);
        // If your dynamics go to sleep, consider adding a public wake(id) later.
        };

    A.faceYaw = [&state, &phys](RF::EntityID id, float yaw) {
        // Use public pose getter (World::getPose) and kinematic pose setter.
        RFPhys::float3 pos{}; float cur{};
        if (phys.getPose(eid_u32(id), pos, cur)) {
            phys.setKinematicPose(eid_u32(id), pos, yaw);
            state.set_transform(id, RF::Transform{ pos.x, pos.y, pos.z, yaw });
        }
        };

    A.applyDamage = [&state](RF::EntityID tgt, RF::EntityID src, int amt) {
        state.apply_damage(tgt, src, amt);
        };

    // ---- Tags (optional helpers for waves/commands) ----
    A.tagAdd = [](const char* tag, RF::EntityID id) {
        if (!tag || !*tag) return;
        tagIndex[std::string(tag)].push_back(id);
        };
    A.tagRemove = [](const char* tag, RF::EntityID id) {
        if (!tag || !*tag) return;
        auto it = tagIndex.find(tag);
        if (it == tagIndex.end()) return;
        auto& v = it->second;
        v.erase(std::remove(v.begin(), v.end(), id), v.end());
        if (v.empty()) tagIndex.erase(it);
        };
    A.tagCollect = [](const char* tag, std::vector<RF::EntityID>& out) {
        out.clear();
        if (!tag || !*tag) return;
        auto it = tagIndex.find(tag);
        if (it != tagIndex.end()) out = it->second;
        };

    // ---- Physics / Nav passthroughs ----
    A.losRay = [&phys](const Vec3& a, const Vec3& b) {
        RFPhys::RaycastQuery q{};
        q.origin = { a.x, a.y, a.z };
        q.dir = { b.x - a.x, b.y - a.y, b.z - a.z };
        q.maxDist = std::sqrt(q.dir.x * q.dir.x + q.dir.y * q.dir.y + q.dir.z * q.dir.z);
        if (q.maxDist <= 1e-5f) return true;
        return !phys.raycast(q).hit;
        };

    A.findPath = [](const Vec3& a, const Vec3& b, std::vector<Vec3>& out) {
        out.clear(); out.push_back(a); out.push_back(b); return true; // straight line for now
        };

    A.projectToNav = [](const Vec3& p) { return p; };

    return RiftAPI::API(std::move(A));
}
