#include "include/RiftWorld/RiftWorld.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

// Bridge wraps IRiftPhysics usage.
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"

namespace RF::World {

    static inline RF::EntityID EidFromBits_(std::uint32_t bits) noexcept {
        RF::EntityID e = RF::kInvalidEID;
        e.v = bits;
        return e;
    }

    bool RiftWorld::init(const Config& cfg,
        RiftPhys::IRiftPhysics& phys,
        rterrain_bullet::RiftTerrain& terrain)
    {
        cfg_ = cfg;
        phys_ = &phys;
        terrain_ = &terrain;

        originW_ = RF::Vec3{ 0,0,0 };
        interestW_.clear();
        active_.clear();
        physToEntity_.clear();
        return true;
    }

    void RiftWorld::shutdown() {
        if (phys_) {
            for (auto& it : active_) {
                if (it.second.spawned) {
                    RF::PhysicsBullet::DestroyEntity(*phys_, it.second.eid);
                }
            }
        }

        active_.clear();
        physToEntity_.clear();
        interestW_.clear();

        phys_ = nullptr;
        terrain_ = nullptr;
        originW_ = RF::Vec3{ 0,0,0 };
    }

    void RiftWorld::set_interest_world_points(const std::vector<RF::Vec3>& pointsW) {
        interestW_ = pointsW;
    }

    void RiftWorld::tick(float dt) {
        if (!phys_ || !terrain_) return;

        stream_chunks_(interestW_);
        maybe_rebase_(interestW_);

        RF::PhysicsBullet::Step(*phys_, dt);
    }

    void RiftWorld::stream_chunks_(const std::vector<RF::Vec3>& interestW) {
        std::unordered_map<std::uint64_t, bool> needed;
        needed.reserve(active_.size() + 256);

        const auto& tc = terrain_->cfg();
        const float rActivate = cfg_.chunkActivateRadiusM;
        const float rDeactivate = cfg_.enableHysteresis ? cfg_.chunkDeactivateRadiusM : cfg_.chunkActivateRadiusM;

        for (const auto& w : interestW) {
            const float tileSpan = float(tc.tileSpanMeters);
            const float chunkSpan = float(tc.chunkSpanMeters);

            const float minX = w.x - rActivate;
            const float maxX = w.x + rActivate;
            const float minZ = w.z - rActivate;
            const float maxZ = w.z + rActivate;

            const int tx0 = int(std::floor(minX / tileSpan));
            const int tx1 = int(std::floor(maxX / tileSpan));
            const int tz0 = int(std::floor(minZ / tileSpan));
            const int tz1 = int(std::floor(maxZ / tileSpan));

            const int cpa = terrain_->chunks_per_axis();

            for (int tz = tz0; tz <= tz1; ++tz) {
                for (int tx = tx0; tx <= tx1; ++tx) {

                    float tileOx, tileOz;
                    terrain_->tile_origin_world(tx, tz, tileOx, tileOz);

                    const float localMinX = minX - tileOx;
                    const float localMaxX = maxX - tileOx;
                    const float localMinZ = minZ - tileOz;
                    const float localMaxZ = maxZ - tileOz;

                    int cx0 = int(std::floor(localMinX / chunkSpan));
                    int cx1 = int(std::floor(localMaxX / chunkSpan));
                    int cz0 = int(std::floor(localMinZ / chunkSpan));
                    int cz1 = int(std::floor(localMaxZ / chunkSpan));

                    if (cx0 < 0) cx0 = 0;
                    if (cz0 < 0) cz0 = 0;
                    if (cx1 >= cpa) cx1 = cpa - 1;
                    if (cz1 >= cpa) cz1 = cpa - 1;
                    if (cx0 > cx1 || cz0 > cz1) continue;

                    for (int cz = cz0; cz <= cz1; ++cz) {
                        for (int cx = cx0; cx <= cx1; ++cx) {
                            const std::uint64_t k64 = chunk_key64_(tx, tz, cx, cz);
                            needed[k64] = true;

                            if (active_.find(k64) == active_.end()) {
                                ensure_chunk_active_(tx, tz, cx, cz);
                            }
                        }
                    }
                }
            }
        }

        retire_chunks_(needed);
        (void)rDeactivate;
    }

    void RiftWorld::ensure_chunk_active_(int tx, int tz, int cx, int cz) {
        const std::uint64_t k64 = chunk_key64_(tx, tz, cx, cz);
        const auto* chunk = terrain_->get_chunk(tx, tz, cx, cz);
        if (!chunk) return;

        float cornerXW, cornerZW;
        terrain_->chunk_origin_world(tx, tz, cx, cz, cornerXW, cornerZW);

        // Bullet heightfields are centered on their transform origin (X/Z span is [-span/2, +span/2]).
        // Your chunk origin is a CORNER. Convert corner -> center so chunk covers [corner, corner+chunkSpan].
        const float halfChunk = 0.5f * float(terrain_->cfg().chunkSpanMeters);

        const RF::Vec3 centerP{
            (cornerXW - originW_.x) + halfChunk,
            0.0f,
            (cornerZW - originW_.z) + halfChunk
        };

        RF::EntityID eid = RF::kInvalidEID;

        for (std::uint32_t salt = 0; salt < 1024; ++salt) {
            const RF::EntityID cand = chunk_eid32_(k64, salt);

            bool clash = false;
            for (const auto& kv : active_) {
                if (kv.second.spawned && kv.second.eid.v == cand.v) { clash = true; break; }
            }

            if (!clash) { eid = cand; break; }
        }

        if (!eid.valid()) std::abort();

        std::printf("[TRACE] Spawn chunk tx=%d tz=%d cx=%d cz=%d k64=0x%016llx eid=0x%08x payload=%u centerP=(%.2f,%.2f,%.2f)\n",
            tx, tz, cx, cz,
            (unsigned long long)k64,
            (unsigned)eid.v,
            (unsigned)RF::Physics::TerrainPayload(eid.v),
            centerP.x, centerP.y, centerP.z
        );

        const bool ok = RF::PhysicsBullet::CreateStaticHeightfield(*phys_, eid, chunk->hf, centerP, RiftPhys::PhysMaterial{});
        std::printf("[TRACE]   -> CreateStaticHeightfield ok=%d\n", ok ? 1 : 0);

        if (!ok) return;

        ActiveChunk ac{};
        ac.key = rterrain_bullet::ChunkKey{ tx, tz, cx, cz };
        ac.eid = eid;
        ac.spawned = true;
        active_.emplace(k64, ac);
    }

    void RiftWorld::retire_chunks_(const std::unordered_map<std::uint64_t, bool>& neededKeys) {
        for (auto it = active_.begin(); it != active_.end(); ) {
            if (neededKeys.find(it->first) == neededKeys.end()) {
                if (it->second.spawned) {
                    RF::PhysicsBullet::DestroyEntity(*phys_, it->second.eid);
                }
                it = active_.erase(it);
            }
            else {
                ++it;
            }
        }
    }

    void RiftWorld::maybe_rebase_(const std::vector<RF::Vec3>& interestW) {
        if (interestW.empty()) return;

        const RF::Vec3 focusW = interestW[0];
        const RF::Vec3 focusP{
            focusW.x - originW_.x,
            focusW.y - originW_.y,
            focusW.z - originW_.z
        };

        // Y-up: rebase only in X/Z (ground plane). Never shift Y.
        const float d2 = focusP.x * focusP.x + focusP.z * focusP.z;
        const float thr2 = cfg_.rebaseThresholdM * cfg_.rebaseThresholdM;
        if (d2 < thr2) return;

        RF::Vec3 deltaP{
            quantize_(focusP.x, cfg_.rebaseQuantizeM),
            0.0f,
            quantize_(focusP.z, cfg_.rebaseQuantizeM)
        };

        if (deltaP.x == 0.0f && deltaP.z == 0.0f) return;

        RF::PhysicsBullet::ShiftOrigin(*phys_, deltaP.x, 0.0f, deltaP.z);
        originW_ = RF::VAdd(originW_, deltaP);
    }

    RF::EntityID RiftWorld::chunk_eid32_(std::uint64_t k64, std::uint32_t salt) noexcept {
        std::uint64_t v = k64 ^ (std::uint64_t(salt) << 32);
        std::uint32_t x = (std::uint32_t)v ^ (std::uint32_t)(v >> 32);

        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;

        return EidFromBits_(RF::Physics::MakeTerrainEidFromHash(x));
    }

    float RiftWorld::quantize_(float v, float q) noexcept {
        if (q <= 0.0f) return v;
        return std::round(v / q) * q;
    }

    std::uint64_t RiftWorld::chunk_key64_(int tx, int tz, int cx, int cz) noexcept {
        auto u16 = [](int v) -> std::uint64_t { return std::uint64_t(std::uint16_t(std::int16_t(v))); };
        return (u16(tx) << 48) | (u16(tz) << 32) | (u16(cx) << 16) | (u16(cz) << 0);
    }

    void RiftWorld::BindPhysicsEntity(RF::EntityID physEid, RF::EntityID e) {
        if (!physEid.valid()) return;
        if (RF::Physics::IsTerrainEid(physEid.v)) return;
        physToEntity_[physEid.v] = e;
    }

    void RiftWorld::UnbindPhysicsEntity(RF::EntityID physEid) {
        if (!physEid.valid()) return;
        physToEntity_.erase(physEid.v);
    }

    std::optional<RF::EntityID> RiftWorld::TryResolveEntity(RF::EntityID physEid) const noexcept {
        if (!physEid.valid()) return std::nullopt;
        if (RF::Physics::IsTerrainEid(physEid.v)) return std::nullopt;

        auto it = physToEntity_.find(physEid.v);
        if (it != physToEntity_.end()) return it->second;

        return physEid;
    }

    bool RiftWorld::RaycastWorld(const RayDesc& desc, Hit& out) const noexcept {
        out = {};
        if (!phys_) return false;

        const RF::Vec3 fromP{ desc.fromW.x - originW_.x, desc.fromW.y - originW_.y, desc.fromW.z - originW_.z };
        const RF::Vec3 toP{ desc.toW.x - originW_.x, desc.toW.y - originW_.y, desc.toW.z - originW_.z };

        RF::Vec3 dP{ toP.x - fromP.x, toP.y - fromP.y, toP.z - fromP.z };
        const float len = std::sqrt(dP.x * dP.x + dP.y * dP.y + dP.z * dP.z);
        if (len <= 1e-6f) return false;

        dP.x /= len; dP.y /= len; dP.z /= len;

        RF::PhysicsBullet::RaycastHit h{};
        if (!RF::PhysicsBullet::RaycastClosest(*phys_, fromP, dP, len, h, desc.ignore)) return false;

        out.phys = h.eid;
        out.fraction = h.fraction;
        out.pointW = RF::Vec3{ h.point.x + originW_.x, h.point.y + originW_.y, h.point.z + originW_.z };
        out.normalW = h.normal;

        if (RF::Physics::IsTerrainEid(out.phys.v)) {
            out.kind = HitKind::Terrain;
            out.entity = RF::kInvalidEID;
            return true;
        }

        out.kind = HitKind::Entity;
        if (auto e = TryResolveEntity(out.phys)) out.entity = *e;
        else out.entity = RF::kInvalidEID;
        return true;
    }

    bool RiftWorld::CapsuleSweepWorld(const CapsuleSweepDesc& desc, Hit& out) const noexcept {
        out = {};
        if (!phys_) return false;

        const RF::Vec3 fromP{ desc.fromW.x - originW_.x, desc.fromW.y - originW_.y, desc.fromW.z - originW_.z };
        const RF::Vec3 toP{ desc.toW.x - originW_.x, desc.toW.y - originW_.y, desc.toW.z - originW_.z };

        const float radius = (desc.radius > 0.0f) ? desc.radius : 0.0f;
        const float fullHeight = (desc.halfHeight > 0.0f) ? (2.0f * desc.halfHeight) : 0.0f;

        float cylinderHeight = fullHeight - (2.0f * radius);
        if (cylinderHeight < 0.0f) cylinderHeight = 0.0f;

        RF::PhysicsBullet::CapsuleSweepHit h{};
        if (!RF::PhysicsBullet::CapsuleSweepClosest(*phys_, fromP, toP, radius, cylinderHeight, h, desc.ignore)) return false;

        out.phys = h.eid;
        out.fraction = h.fraction;
        out.pointW = RF::Vec3{ h.point.x + originW_.x, h.point.y + originW_.y, h.point.z + originW_.z };
        out.normalW = h.normal;

        if (RF::Physics::IsTerrainEid(out.phys.v)) {
            out.kind = HitKind::Terrain;
            out.entity = RF::kInvalidEID;
            return true;
        }

        out.kind = HitKind::Entity;
        if (auto e = TryResolveEntity(out.phys)) out.entity = *e;
        else out.entity = RF::kInvalidEID;
        return true;
    }

} // namespace RF::World
