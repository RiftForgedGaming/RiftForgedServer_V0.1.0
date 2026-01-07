#include "include/RiftWorld/RiftWorld.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

// Include Physics Interfaces
#include "include/RiftPhysBullet/api/IRiftPhysics.hpp" 
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
#include "include/RiftShared/Physics/RiftMaterials.hpp"

namespace RF::World {

    static inline RF::EntityID EidFromBits_(std::uint32_t bits) noexcept {
        RF::EntityID e = RF::kInvalidEID;
        e.v = bits;
        return e;
    }

    bool RiftWorld::init(const Config& cfg,
        RF::Physics::IRiftPhysics& phys,
        rterrain_bullet::RiftTerrain& terrain)
    {
        cfg_ = cfg;
        phys_ = &phys;
        terrain_ = &terrain;

        originW_ = RF::Vec3{ 0.0f, 0.0f, 0.0f };
        active_.clear();
        physToEntity_.clear();
        return true;
    }

    void RiftWorld::shutdown() {
        if (phys_) {
            for (auto& pair : active_) {
                if (pair.second.spawned) {
                    phys_->destroy(pair.second.eid);
                }
            }
        }

        active_.clear();
        physToEntity_.clear();
        phys_ = nullptr;
        terrain_ = nullptr;
        originW_ = RF::Vec3{ 0.0f, 0.0f, 0.0f };
    }

    void RiftWorld::tick(float dt, const std::vector<RF::Vec3>& interestW) {
        if (!phys_ || !terrain_) return;

        maybe_rebase_(interestW);
        stream_chunks_(interestW);

        phys_->step_fixed();
    }

    void RiftWorld::stream_chunks_(const std::vector<RF::Vec3>& interestW) {
        std::unordered_map<std::uint64_t, bool> needed;
        needed.reserve(active_.size() + 64);

        const auto& tc = terrain_->cfg();
        const float rActivate = cfg_.chunkActivateRadiusM;

        for (const auto& w : interestW) {
            const float tileSpan = static_cast<float>(tc.tileSpanMeters);
            const float chunkSpan = static_cast<float>(tc.chunkSpanMeters);

            const float minX = w.x - rActivate;
            const float maxX = w.x + rActivate;
            const float minZ = w.z - rActivate;
            const float maxZ = w.z + rActivate;

            const int tx0 = static_cast<int>(std::floor(minX / tileSpan));
            const int tx1 = static_cast<int>(std::floor(maxX / tileSpan));
            const int tz0 = static_cast<int>(std::floor(minZ / tileSpan));
            const int tz1 = static_cast<int>(std::floor(maxZ / tileSpan));

            const int cpa = terrain_->chunks_per_axis();

            for (int tz = tz0; tz <= tz1; ++tz) {
                for (int tx = tx0; tx <= tx1; ++tx) {
                    float tileOx, tileOz;
                    terrain_->tile_origin_world(tx, tz, tileOx, tileOz);

                    const float localMinX = minX - tileOx;
                    const float localMaxX = maxX - tileOx;
                    const float localMinZ = minZ - tileOz;
                    const float localMaxZ = maxZ - tileOz;

                    int cx0 = std::max(0, static_cast<int>(std::floor(localMinX / chunkSpan)));
                    int cx1 = std::min(cpa - 1, static_cast<int>(std::floor(localMaxX / chunkSpan)));
                    int cz0 = std::max(0, static_cast<int>(std::floor(localMinZ / chunkSpan)));
                    int cz1 = std::min(cpa - 1, static_cast<int>(std::floor(localMaxZ / chunkSpan)));

                    if (cx0 > cx1 || cz0 > cz1) continue;

                    for (int cz = cz0; cz <= cz1; ++cz) {
                        for (int cx = cx0; cx <= cx1; ++cx) {
                            rterrain_bullet::ChunkKey key{ tx, tz, cx, cz };
                            const std::uint64_t k64 = hash_chunk_(key);
                            needed[k64] = true;

                            if (active_.find(k64) == active_.end()) {
                                ensure_chunk_active_(key);
                            }
                        }
                    }
                }
            }
        }

        retire_chunks_(needed);
    }

    void RiftWorld::ensure_chunk_active_(const rterrain_bullet::ChunkKey& key) {
        const std::uint64_t k64 = hash_chunk_(key);
        const auto* chunk = terrain_->get_chunk(key.tx, key.ty, key.cx, key.cy);
        if (!chunk) return;

        float cornerXW, cornerZW;
        terrain_->chunk_origin_world(key.tx, key.ty, key.cx, key.cy, cornerXW, cornerZW);

        const float halfChunk = 0.5f * static_cast<float>(terrain_->cfg().chunkSpanMeters);

        const RF::Vec3 centerP{
            (cornerXW - originW_.x) + halfChunk,
            0.0f,
            (cornerZW - originW_.z) + halfChunk
        };

        RF::EntityID eid = RF::kInvalidEID;
        for (std::uint32_t salt = 0; salt < 1024; ++salt) {
            std::uint64_t v = k64 ^ (static_cast<std::uint64_t>(salt) << 32);
            std::uint32_t x = static_cast<std::uint32_t>(v) ^ static_cast<std::uint32_t>(v >> 32);
            x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
            const RF::EntityID cand = EidFromBits_(RF::Physics::MakeTerrainEidFromHash(x));

            bool clash = false;
            for (const auto& kv : active_) {
                if (kv.second.eid.v == cand.v) { clash = true; break; }
            }
            if (!clash) { eid = cand; break; }
        }

        if (!eid.valid()) std::abort();

        const bool ok = RF::PhysicsBullet::CreateStaticHeightfield(
            *phys_,
            eid,
            chunk->hf,
            centerP,
            RF::Physics::MaterialId::Terrain
        );

        if (!ok) return;

        ActiveChunk ac{};
        ac.key = key;
        ac.eid = eid;
        ac.spawned = true;
        active_.emplace(k64, ac);
    }

    void RiftWorld::retire_chunks_(const std::unordered_map<std::uint64_t, bool>& neededKeys) {
        for (auto it = active_.begin(); it != active_.end(); ) {
            if (neededKeys.find(it->first) == neededKeys.end()) {
                if (it->second.spawned) {
                    phys_->destroy(it->second.eid);
                }
                it = active_.erase(it);
            }
            else {
                ++it;
            }
        }
    }

    void RiftWorld::maybe_rebase_(const std::vector<RF::Vec3>& interestW) {
        if (interestW.empty() || !phys_) return;

        const RF::Vec3 focusW = interestW[0];
        const RF::Vec3 focusP = ToLocal(focusW);

        const float d2 = focusP.x * focusP.x + focusP.z * focusP.z;
        const float thr2 = cfg_.rebaseThresholdM * cfg_.rebaseThresholdM;
        if (d2 < thr2) return;

        RF::Vec3 deltaP{
            quantize_(focusP.x, cfg_.rebaseQuantizeM),
            0.0f,
            quantize_(focusP.z, cfg_.rebaseQuantizeM)
        };

        if (deltaP.x == 0.0f && deltaP.z == 0.0f) return;

        phys_->rebase_world(deltaP);
        originW_ = RF::VAdd(originW_, deltaP);
    }

    std::uint64_t RiftWorld::hash_chunk_(const rterrain_bullet::ChunkKey& key) noexcept {
        auto u16 = [](int v) -> std::uint64_t { return static_cast<std::uint64_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(v))); };
        return (u16(key.tx) << 48) | (u16(key.ty) << 32) | (u16(key.cx) << 16) | (u16(key.cy) << 0);
    }

    float RiftWorld::quantize_(float v, float q) noexcept {
        if (q <= 0.0f) return v;
        return std::round(v / q) * q;
    }

    void RiftWorld::BindPhysicsEntity(RF::EntityID physId, RF::EntityID gameId) {
        if (!physId.valid() || RF::Physics::IsTerrainEid(physId.v)) return;
        physToEntity_[physId.v] = gameId;
    }

    void RiftWorld::UnbindPhysicsEntity(RF::EntityID physId) {
        if (physId.valid()) physToEntity_.erase(physId.v);
    }

    std::optional<RF::EntityID> RiftWorld::ResolveEntity(RF::EntityID physId) const noexcept {
        if (!physId.valid() || RF::Physics::IsTerrainEid(physId.v)) return std::nullopt;
        auto it = physToEntity_.find(physId.v);
        if (it != physToEntity_.end()) return it->second;
        return physId;
    }

    bool RiftWorld::Raycast(const RayDesc& desc, Hit& out) const noexcept {
        out = {};
        if (!phys_) return false;

        const RF::Vec3 fromP = ToLocal(desc.fromW);
        const RF::Vec3 toP = ToLocal(desc.toW);

        RF::Vec3 dir = toP - fromP;
        const float len = RF::VLen(dir);
        if (len <= 1e-6f) return false;

        const RF::Vec3 dirNorm = dir * (1.0f / len);

        // [FIX] Use the CORE type: RF::Physics::RaycastHit
        RF::Physics::RaycastHit h{};

        // Call virtual method on interface
        if (!phys_->raycast(fromP.x, fromP.y, fromP.z, dirNorm.x, dirNorm.y, dirNorm.z, len, h, desc.ignore, desc.mask))
            return false;

        out.physId = h.hit;

        // [FIX] Map CORE fields (t, hx, hy, hz)
        out.fraction = h.t;
        out.pointW = ToWorld(RF::Vec3{ h.hx, h.hy, h.hz });
        out.normalW = RF::Vec3{ h.nx, h.ny, h.nz }; // Normal vectors should not be translated by originW_

        if (RF::Physics::IsTerrainEid(out.physId.v)) {
            out.kind = HitKind::Terrain;
        }
        else {
            out.kind = HitKind::Entity;
            if (auto e = ResolveEntity(out.physId)) out.entity = *e;
            else out.entity = out.physId;
        }
        return true;
    }

    bool RiftWorld::CapsuleSweepWorld(const CapsuleSweepDesc& desc, Hit& out) const noexcept {
        out = {};
        if (!phys_) return false;

        const RF::Vec3 fromP = ToLocal(desc.fromW);
        const RF::Vec3 toP = ToLocal(desc.toW);

        RF::Vec3 diff = toP - fromP;
        const float dist = RF::VLen(diff);
        if (dist < 1e-6f) return false;
        const RF::Vec3 dir = diff * (1.0f / dist);

        // [FIX] Use the BRIDGE type: RF::PhysicsBullet::RaycastHit
        RF::PhysicsBullet::RaycastHit h{};

        // Call static bridge helper
        if (!RF::PhysicsBullet::CapsuleSweep(*phys_, fromP, dir, dist,
            desc.radius, desc.halfHeight,
            h, desc.ignore, desc.mask)) {
            return false;
        }

        out.kind = RF::Physics::IsTerrainEid(h.eid.v) ? HitKind::Terrain : HitKind::Entity;
        out.entity = ResolveEntity(h.eid).value_or(h.eid);
        out.physId = h.eid;

        // [FIX] Map BRIDGE fields (fraction, point)
        out.fraction = h.fraction;
        out.pointW = ToWorld(h.point);
        out.normalW = h.normal;

        return true;
    }
} // namespace RF::World