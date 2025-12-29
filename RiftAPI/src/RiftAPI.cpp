// RiftAPI.cpp : Defines the functions for the static library.

#include "pch.h"
#include "../include/RiftAPI/Types.hpp"
#include "../include/RiftAPI/Adapter.hpp"
#include "../include/RiftAPI/RiftAPI.hpp"

#include <unordered_map>
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <type_traits>

// Canonical engine headers
#include "include/RiftState/RiftState.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Entity.hpp"              // StatsComponent
#include "include/RiftECS/RiftRegistry/Registry.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp" // Bullet Physics

// ======================= Externs you provide elsewhere =======================
extern RF::RiftState gState;
extern std::unique_ptr<RiftPhys::IRiftPhysics> gPhys;  // Access the physics bridge (not the IRiftPhysics directly)

// ======================= Local registry & tag index ==========================
namespace {
    std::vector<RF::EntityID> g_entities;  // entities spawned via this API
    std::unordered_map<std::string, std::vector<RF::EntityID>> g_tagIndex;

    inline void reg_add(RF::EntityID id) {
        g_entities.push_back(id);
    }

    inline void reg_remove(RF::EntityID id) {
        g_entities.erase(std::remove(g_entities.begin(), g_entities.end(), id), g_entities.end());
        for (auto it = g_tagIndex.begin(); it != g_tagIndex.end(); ) {
            auto& v = it->second;
            v.erase(std::remove(v.begin(), v.end(), id), v.end());
            if (v.empty()) it = g_tagIndex.erase(it); else ++it;
        }
    }
}

// Hook RiftState despawns so our indices stay clean.
static void OnDespawnCleanup(RF::EntityID id) { reg_remove(id); }

// If you want to wire this from your exe, call Bind_Init() once after gState is ready.
void Bind_Init() {
    gState.set_on_despawn([](RF::EntityID id) { OnDespawnCleanup(id); });
}

// ============================ RS shim namespace ==============================
namespace RS {

    namespace detail {

        static RF::ECS::StatsComponent* TryStatsMut(RF::EntityID id) {
            // Retrieve StatsComponent from the ECS registry
            return gState.ecs().get<RF::ECS::StatsComponent>(id);
        }

        static const RF::ECS::StatsComponent* TryStats(RF::EntityID id) {
            // Retrieve const StatsComponent from the ECS registry
            return gState.ecs().get<RF::ECS::StatsComponent>(id);
        }

        static bool FallbackIsAlive(RF::EntityID id) {
            // Implement a check for entity's "alive" state via StatsComponent
            if (const auto* stats = TryStats(id)) {
                return stats->health > 0;  // Adjust based on actual stats structure
            }
            return false;
        }

        static void FallbackApplyDamage(RF::EntityID t, RF::EntityID s, int amt) {
            // Apply damage fallback if stats not available
            gState.apply_damage(t, s, amt);
        }
    } // namespace detail

    // ---- READ ----
    const RF::Transform& GetXform(RF::EntityID id) {
        thread_local RF::Transform cache{};
        if (!gState.get_transform(id, cache)) {
            static RF::Transform zero{};
            return zero;
        }
        return cache;
    }

    uint16_t GetTeam(RF::EntityID /*id*/) {
        return 0;
    }

    // Correctly check if the entity is alive by passing EntityID
    bool IsAlive(RF::EntityID id) {
        if (const auto* st = detail::TryStats(id)) {
            return gState.ecs().alive(id);  // Use ECS instance to call alive on the registry
        }
        return detail::FallbackIsAlive(id);  // If StatsComponent isn't available, fall back
    }


    void QuerySphere(const RF::Transform& cXf, float r, uint16_t /*teamMask*/,
        std::vector<RiftAPI::Nearby>& out) {
        out.clear();
        const float r2 = r * r;
        for (auto id : g_entities) {
            RF::Transform t{};
            if (!gState.get_transform(id, t)) continue;
            const float dx = t.px - cXf.px;
            const float dy = t.py - cXf.py;
            const float dz = t.pz - cXf.pz;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= r2) out.push_back(RiftAPI::Nearby{ id, d2 });
        }
        std::sort(out.begin(), out.end(),
            [](const RiftAPI::Nearby& a, const RiftAPI::Nearby& b) { return a.distSq < b.distSq; });
    }

    // ---- WRITE / LIFECYCLE ----
    RF::EntityID SpawnEntity(const RiftAPI::SpawnParams& p) {
        RF::MonsterCreateParams mp{};
        mp.archetype_id = p.archetype;
        mp.initial_transform = p.xform;
        mp.level = 1;

        RF::EntityID id = gState.create_monster(mp);
        if (!id.valid()) { // Explicitly check validity
            std::printf("[RiftAPI] create_monster failed.\n");
            return id;
        }

        reg_add(id);
        if (p.tag && *p.tag) g_tagIndex[p.tag].push_back(id);
        return id;
    }

    bool DespawnEntity(RF::EntityID id) {
        if (!IsAlive(id)) return false;
        gState.destroy_entity(id);
        return true;
    }

    void Teleport(RF::EntityID id, const RF::Transform& xf) {
        // Use Bridge: SetPoseKinematic(phys, eid, pose)
        RF::PhysicsBullet::Pose pose = RF::PhysicsBullet::ToBulletPoseYawOnly(xf);
        RF::PhysicsBullet::SetPoseKinematic(*gPhys, id, pose);
        gState.set_transform(id, xf);
    }

    void SetDesiredVel(RF::EntityID id, const RiftAPI::Vec3& v) {
        // Use Bridge: SetVelocity(phys, eid, vec3)
        RF::Vec3 velocity{ v.x, v.y, v.z };
        RF::PhysicsBullet::SetVelocity(*gPhys, id, velocity);
    }

    void FaceYaw(RF::EntityID id, float yaw) {
        RF::PhysicsBullet::Pose pose;
        // Use Bridge: GetPose(phys, eid, out)
        if (RF::PhysicsBullet::GetPose(*gPhys, id, pose)) {
            pose.yaw = yaw;
            RF::PhysicsBullet::SetPoseKinematic(*gPhys, id, pose);
            RF::Transform xf = RF::PhysicsBullet::FromBulletPoseYawOnly(pose);
            gState.set_transform(id, xf);
        }
    }
    // Correctly apply damage using EntityID, not StatsComponent
    void ApplyDamage(RF::EntityID target, RF::EntityID src, int amount) {
        if (auto* st = detail::TryStatsMut(target)) {
            // Now correctly apply damage
            gState.apply_damage(target, src, static_cast<int32_t>(amount));  // Pass EntityIDs, not StatsComponent
            return;
        }
        detail::FallbackApplyDamage(target, src, amount);  // Fallback if StatsComponent isn't available
    }

    bool CheckIntersection(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b,
        const RF::Transform& transform, RF::ECS::PhysicsBodyComponent* body) {
        // Perform actual intersection logic, possibly using physics query APIs
        // Return true if intersection occurs
        return false; // Placeholder for actual implementation
    }


    // ---- PHYS / NAV ----
    bool LOS_BulletRay(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) {
        // Query for nearby entities
        std::vector<RF::EntityID> nearbyEntities;
        gState.ecs().for_each_entity([&](RF::EntityMeta& meta) {
            RF::Transform transform;
            if (auto* physBody = gState.ecs().get<RF::ECS::PhysicsBodyComponent>(meta.id)) {
                // Check if this entity is within ray range or intersecting
                if (CheckIntersection(a, b, transform, physBody)) {
                    nearbyEntities.push_back(meta.id);
                }
            }
            });

        // Process nearby entities and determine if hit occurred
        for (auto& entity : nearbyEntities) {
            // Further processing, like applying damage or triggering effects
        }

        return !nearbyEntities.empty();
    }

    bool Nav_FindPath(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b, std::vector<RiftAPI::Vec3>& out) {
        out.clear();
        out.push_back(a);
        out.push_back(b);
        return true;
    }

    RiftAPI::Vec3 Nav_Project(const RiftAPI::Vec3& p) {
        return p;  // Modify this to project to a nav mesh if applicable
    }
} // namespace RS

// ============================= Public factory ================================
RiftAPI::API MakeRiftAPI() {
    RiftAPI::Adapter A{};

    // READ
    A.getTransform = RS::GetXform;
    A.getTeam = RS::GetTeam;
    A.isAlive = RS::IsAlive;

    A.querySphere = [](const RiftAPI::Vec3& c, float r, uint16_t mask,
        std::vector<RiftAPI::Nearby>& out) {
            (void)mask;
            RF::Transform cx{ c.x, c.y, c.z, 0.f };
            RS::QuerySphere(cx, r, 0, out);
        };

    // WRITE
    A.spawn = RS::SpawnEntity;
    A.despawn = RS::DespawnEntity;
    A.teleport = [](RF::EntityID id, const RiftAPI::Vec3& p, float yaw) {
        RF::Transform xf{ p.x, p.y, p.z, yaw };
        RS::Teleport(id, xf);
        };
    A.setDesiredVelocity = RS::SetDesiredVel;
    A.faceYaw = RS::FaceYaw;
    A.applyDamage = RS::ApplyDamage;

    // TAGS (remove if not used)
    // If TagAdd, TagRemove, TagCollect are not necessary, remove or fix their namespaces.
    // A.tagAdd = RS::TagAdd;
    // A.tagRemove = RS::TagRemove;
    // A.tagCollect = RS::TagCollect;

    // PHYS / NAV
    A.losRay = RS::LOS_BulletRay;
    A.findPath = RS::Nav_FindPath;
    A.projectToNav = RS::Nav_Project;

    return RiftAPI::API(std::move(A));
}
