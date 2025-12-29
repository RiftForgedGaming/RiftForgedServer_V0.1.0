#pragma once
#include <functional>
#include <vector>
#include "Types.hpp"

namespace RiftAPI {
    using Vec3 = RF::Vec3;
    using EntityID = RF::EntityID;

    // The server binds these to RiftState/RFPhys; AI/gameplay calls API -> Adapter.
    struct Adapter {
        // -------- Read-only world view --------
        std::function<const RF::Transform& (RF::EntityID)> getTransform;
        std::function<uint16_t(RF::EntityID)>             getTeam;     // 0 if unused
        std::function<bool(RF::EntityID)>                 isAlive;

        // center, radius, optional team mask (can ignore), fill 'out' with (id, distSq).
        std::function<void(const Vec3&, float, uint16_t, std::vector<Nearby>&)> querySphere;

        // -------- Lifecycle --------
        std::function<RF::EntityID(const SpawnParams&)>   spawn;
        std::function<bool(RF::EntityID)>                 despawn;

        // -------- Movement / Pose --------
        std::function<void(RF::EntityID, const Vec3&, float)> teleport;          // hard set pose
        std::function<void(RF::EntityID, const Vec3&)>       setDesiredVelocity; // planar vel
        std::function<void(RF::EntityID, float)>             faceYaw;

        // -------- Combat --------
        std::function<void(RF::EntityID, RF::EntityID, int)> applyDamage;
        std::function<void(RF::EntityID shooter, const RiftAPI::Vec3& target)> fireRay;
        std::function<void(RF::EntityID /*npc*/, float /*range*/, int /*dmg*/)> meleeSwing;
        std::function<void(RF::EntityID /*npc*/, const RiftAPI::Vec3& /*tgt*/, float /*range*/, int /*dmg*/)> fireBow;

        // -------- Tagging (for AI groups / queries) --------
        std::function<void(const char*, RF::EntityID)>               tagAdd;
        std::function<void(const char*, RF::EntityID)>               tagRemove;
        std::function<void(const char*, std::vector<RF::EntityID>&)> tagCollect;

        // -------- Physics / Nav helpers --------
        std::function<bool(const Vec3&, const Vec3&)>                          losRay;
        std::function<bool(const Vec3&, const Vec3&, std::vector<Vec3>&)>      findPath;
        std::function<Vec3(const Vec3&)>                                       projectToNav;
    };

} // namespace RiftAPI
