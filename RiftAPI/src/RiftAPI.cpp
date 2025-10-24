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

// Canonical engine headers (brought in via Types.hpp but include again for clarity)
#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"

// ======================= Externs you provide elsewhere =======================
// The live instances owned by your server/exe.
extern RF::RiftState gState;
extern RFPhys::World gPhys;

static inline uint32_t EIDtoU32(RF::EntityID id) { return id.v; }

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
        // Not wired; AI will use internal faction for now.
        return 0;
    }

    bool IsAlive(RF::EntityID id) {
        return gState.is_alive(id);
    }

    // Center given as an RF::Transform to reuse your canonical type internally.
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
        // Use the real create_monster path; no extra helper needed.
        RF::MonsterCreateParams mp{};
        mp.archetype_id = p.archetype;
        mp.initial_transform = p.xform;
        mp.level = 1;

        RF::EntityID id = gState.create_monster(mp);
        if (!gState.is_alive(id)) {
            std::printf("[RiftAPI] create_monster failed for archetype.\n");
            return id;
        }
        reg_add(id);
        if (p.tag && *p.tag) g_tagIndex[p.tag].push_back(id);
        return id;
    }

    bool DespawnEntity(RF::EntityID id) {
        if (!gState.is_alive(id)) return false;
        gState.destroy_entity   (id);
        // actual cleanup happens in OnDespawnCleanup after state flush
        return true;
    }

    void Teleport(RF::EntityID id, const RF::Transform& xf) {
        RFPhys::float3 pos{ xf.px, xf.py, xf.pz };
        gPhys.setKinematicPose(EIDtoU32(id), pos, xf.yaw);
        gState.set_transform(id, xf);
    }

    void SetDesiredVel(RF::EntityID id, const RiftAPI::Vec3& v) {
        gPhys.setLinearVelocity(EIDtoU32(id), v.x, v.y, v.z);
    }

    void FaceYaw(RF::EntityID id, float yaw) {
        RFPhys::float3 pos{}; float cur{};
        if (gPhys.getPose(EIDtoU32(id), pos, cur)) {
            RF::Transform xf{ pos.x, pos.y, pos.z, yaw };
            gPhys.setKinematicPose(EIDtoU32(id), pos, yaw);
            gState.set_transform(id, xf);
        }
    }

    void ApplyDamage(RF::EntityID target, RF::EntityID src, int amount) {
        gState.apply_damage(target, src, amount);
    }

    // ---- TAGS ----
    void TagAdd(const char* tag, RF::EntityID id) {
        if (tag && *tag) g_tagIndex[tag].push_back(id);
    }
    void TagRemove(const char* tag, RF::EntityID id) {
        if (!tag || !*tag) return;
        auto it = g_tagIndex.find(tag);
        if (it == g_tagIndex.end()) return;
        auto& v = it->second;
        v.erase(std::remove(v.begin(), v.end(), id), v.end());
        if (v.empty()) g_tagIndex.erase(it);
    }
    void TagCollect(const char* tag, std::vector<RF::EntityID>& out) {
        out.clear();
        if (!tag || !*tag) return;
        auto it = g_tagIndex.find(tag);
        if (it != g_tagIndex.end()) out = it->second;
    }

    // ---- PHYS / NAV ----
    bool LOS_BulletRay(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) {
        RFPhys::RaycastQuery q{};
        q.origin = { a.x, a.y, a.z };
        q.dir = { b.x - a.x, b.y - a.y, b.z - a.z };
        q.maxDist = std::sqrt(q.dir.x * q.dir.x + q.dir.y * q.dir.y + q.dir.z * q.dir.z);
        if (q.maxDist <= 1e-5f) return true;
        auto hit = gPhys.raycast(q);
        return !hit.hit; // LOS if no obstruction
    }

    bool Nav_FindPath(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b,
        std::vector<RiftAPI::Vec3>& out) {
        out.clear();
        out.push_back(a);
        out.push_back(b);
        return true; // stub straight line
    }

    RiftAPI::Vec3 Nav_Project(const RiftAPI::Vec3& p) {
        return p; // no projection yet
    }
} // namespace RS


// ============================= Public factory ================================
RiftAPI::API MakeRiftAPI() {
    RiftAPI::Adapter A{};

    // READ
    A.getTransform = RS::GetXform;
    A.getTeam = RS::GetTeam;
    A.isAlive = RS::IsAlive;

    // We expose querySphere on RiftAPI::Vec3. Internally we reuse Transform.
    A.querySphere = [](const RiftAPI::Vec3& c, float r, uint16_t mask,
        std::vector<RiftAPI::Nearby>& out) {
            (void)mask;
            RF::Transform cx{ c.x, c.y, c.z, 0.f };
            RS::QuerySphere(cx, r, /*teamMask*/0, out);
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

    // TAGS
    A.tagAdd = RS::TagAdd;
    A.tagRemove = RS::TagRemove;
    A.tagCollect = RS::TagCollect;

    // PHYS / NAV
    A.losRay = RS::LOS_BulletRay;
    A.findPath = RS::Nav_FindPath;
    A.projectToNav = RS::Nav_Project;

    return RiftAPI::API(std::move(A));
}
