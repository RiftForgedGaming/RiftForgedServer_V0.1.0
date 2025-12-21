// File: RiftWorld/src/RiftWorld.cpp
#include "include/RiftWorld/RiftWorld.hpp"

#include <cmath>

namespace RF::World {

    bool RiftWorld::init(const Config& cfg,
        RF::RiftState& state,
        RiftPhys::IRiftPhysics& phys,
        rterrain_bullet::RiftTerrain& terrain) {
        cfg_ = cfg;
        state_ = &state;
        phys_ = &phys;
        terrain_ = &terrain;
        originW_ = RF::Vec3{ 0,0,0 };
        active_.clear();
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
        interestEnts_.clear();
        state_ = nullptr;
        phys_ = nullptr;
        terrain_ = nullptr;
        originW_ = RF::Vec3{ 0,0,0 };
    }

    void RiftWorld::set_interest_entities(const std::vector<RF::EntityID>& ents) {
        interestEnts_ = ents;
    }

    void RiftWorld::tick(float dt) {
        if (!state_ || !phys_ || !terrain_) return;

        std::vector<RF::Vec3> interestW;
        gather_interest_world_points_(interestW);

        stream_chunks_(interestW);
        maybe_rebase_(interestW);

        phys_->step(dt);
    }

    void RiftWorld::gather_interest_world_points_(std::vector<RF::Vec3>& outW) const {
        outW.clear();
        outW.reserve(interestEnts_.size());

        for (auto id : interestEnts_) {
            RF::Transform t{};
            if (!state_->get_transform(id, t)) continue;

            // Transform is yaw-only: px/py/pz
            const RF::Vec3 p{ t.px, t.py, t.pz };

            // v0 assumption: RiftState transform is physics-local.
            // Convert to absolute-world by adding originW_.
            outW.push_back(RF::VAdd(p, originW_));
        }
    }

    void RiftWorld::stream_chunks_(const std::vector<RF::Vec3>& interestW) {
        // Build needed set keyed by 64-bit chunk identity
        std::unordered_map<std::uint64_t, bool> needed;
        needed.reserve(active_.size() + 256);

        const auto& tc = terrain_->cfg();
        const float rActivate = cfg_.chunkActivateRadiusM;
        const float rDeactivate = cfg_.enableHysteresis ? cfg_.chunkDeactivateRadiusM : cfg_.chunkActivateRadiusM;

        for (const auto& w : interestW) {
            // Determine tile+chunk ranges by pure math from terrain config.
            // tile span is 4096m, chunk span 256m.
            const float tileSpan = float(tc.tileSpanMeters);
            const float chunkSpan = float(tc.chunkSpanMeters);

            // Compute tile indices for a radius-expanded AABB.
            const float minX = w.x - rActivate;
            const float maxX = w.x + rActivate;
            const float minY = w.y - rActivate;
            const float maxY = w.y + rActivate;

            const int tx0 = int(std::floor(minX / tileSpan));
            const int tx1 = int(std::floor(maxX / tileSpan));
            const int ty0 = int(std::floor(minY / tileSpan));
            const int ty1 = int(std::floor(maxY / tileSpan));

            const int cpa = terrain_->chunks_per_axis(); // 16 at 4096/256

            for (int ty = ty0; ty <= ty1; ++ty) {
                for (int tx = tx0; tx <= tx1; ++tx) {

                    // chunk range inside this tile, using local coords
                    float tileOx, tileOy;
                    terrain_->tile_origin_world(tx, ty, tileOx, tileOy);

                    const float localMinX = minX - tileOx;
                    const float localMaxX = maxX - tileOx;
                    const float localMinY = minY - tileOy;
                    const float localMaxY = maxY - tileOy;

                    int cx0 = int(std::floor(localMinX / chunkSpan));
                    int cx1 = int(std::floor(localMaxX / chunkSpan));
                    int cy0 = int(std::floor(localMinY / chunkSpan));
                    int cy1 = int(std::floor(localMaxY / chunkSpan));

                    // clamp to tile chunk bounds
                    if (cx0 < 0) cx0 = 0;
                    if (cy0 < 0) cy0 = 0;
                    if (cx1 >= cpa) cx1 = cpa - 1;
                    if (cy1 >= cpa) cy1 = cpa - 1;
                    if (cx0 > cx1 || cy0 > cy1) continue;

                    for (int cy = cy0; cy <= cy1; ++cy) {
                        for (int cx = cx0; cx <= cx1; ++cx) {
                            const std::uint64_t k64 = chunk_key64_(tx, ty, cx, cy);
                            needed[k64] = true;

                            if (active_.find(k64) == active_.end()) {
                                ensure_chunk_active_(tx, ty, cx, cy);
                            }
                        }
                    }
                }
            }
        }

        // retire anything not needed (use deactivate radius with hysteresis)
        // v0: simple retire if not in needed set (you can extend to timers later)
        retire_chunks_(needed);

        (void)rDeactivate; // reserved for hysteresis timers if you want (v0 doesn’t timer)
    }

    void RiftWorld::ensure_chunk_active_(int tx, int ty, int cx, int cy) {
        const std::uint64_t k64 = chunk_key64_(tx, ty, cx, cy);
        const auto* chunk = terrain_->get_chunk(tx, ty, cx, cy);
        if (!chunk) return;

        // Place chunk heightfield in physics space relative to originW_
        float oxW, oyW;
        terrain_->chunk_origin_world(tx, ty, cx, cy, oxW, oyW);

        const RF::Vec3 originP{
            oxW - originW_.x,
            oyW - originW_.y,
            0.0f - originW_.z
        };

        const RF::PhysicsBullet::EID eid = chunk_eid32_(k64);

        // IMPORTANT:
        // HeightfieldInfo::data points to chunk->owned storage (good).
        // This means the pointer remains valid as long as the chunk stays cached.
        //
        // Since RiftTerrain caches chunks_ until unload_tile, we're safe
        // as long as we don't unload tiles while physics bodies exist.
        //
        // v0 rule: RiftWorld controls tile/chunk lifetime implicitly by keeping chunks active.
        const bool ok = RF::PhysicsBullet::CreateStaticHeightfield(
            *phys_,
            eid,
            chunk->hf,
            originP,
            RiftPhys::PhysMaterial{}
        );

        if (!ok) return;

        ActiveChunk ac{};
        ac.key = rterrain_bullet::ChunkKey{ tx, ty, cx, cy };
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

        // Focus = first interest for v0
        const RF::Vec3 focusW = interestW[0];
        const RF::Vec3 focusP{
            focusW.x - originW_.x,
            focusW.y - originW_.y,
            focusW.z - originW_.z
        };

        const float d2 = focusP.x * focusP.x + focusP.y * focusP.y + focusP.z * focusP.z;
        const float thr2 = cfg_.rebaseThresholdM * cfg_.rebaseThresholdM;
        if (d2 < thr2) return;

        RF::Vec3 deltaP{
            quantize_(focusP.x, cfg_.rebaseQuantizeM),
            quantize_(focusP.y, cfg_.rebaseQuantizeM),
            quantize_(focusP.z, cfg_.rebaseQuantizeM),
        };

        // Avoid zero shifts due to quantization
        if (deltaP.x == 0.0f && deltaP.y == 0.0f && deltaP.z == 0.0f) return;

        // Shift physics origin (dx,dy,dz)
        phys_->shift_origin(deltaP.x, deltaP.y, deltaP.z);

        // Update absolute mapping (use your helper, no operator+ exists)
        originW_ = RF::VAdd(originW_, deltaP);

        // Terrain bodies are inside physics, so they shift automatically.
        // If you later have world-space caches (AOI grid, etc), adjust them here.
    }

    RF::PhysicsBullet::EID RiftWorld::chunk_eid32_(std::uint64_t k64) noexcept
    {
        std::uint32_t x = std::uint32_t(k64) ^ std::uint32_t(k64 >> 32);

        // avalanche (Murmur-ish finalizer)
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;

        // IMPORTANT: turn hash -> terrain EID using shared contract
        const std::uint32_t eid = RF::Physics::MakeTerrainEid(x);
        return RF::PhysicsBullet::EID{ eid };
    }

    float RiftWorld::quantize_(float v, float q) noexcept {
        if (q <= 0.0f) return v;
        return std::round(v / q) * q;
    }
    std::uint64_t RiftWorld::chunk_key64_(int tx, int ty, int cx, int cy) noexcept {
        auto u16 = [](int v) -> std::uint64_t { return std::uint64_t(std::uint16_t(std::int16_t(v))); };
        return (u16(tx) << 48) | (u16(ty) << 32) | (u16(cx) << 16) | (u16(cy) << 0);
    }

    void RiftWorld::BindPhysicsEntity(std::uint32_t physEid, RF::EntityID e) {
        if (physEid == 0) return;
        if (!RF::Physics::IsTerrainEid(physEid)) {
            physToEntity_[physEid] = e;
        }
    }

    void RiftWorld::UnbindPhysicsEntity(std::uint32_t physEid) {
        physToEntity_.erase(physEid);
    }

    std::optional<RF::EntityID> RiftWorld::TryResolveEntity(std::uint32_t physEid) const noexcept {
        if (physEid == 0) return std::nullopt;
        if (RF::Physics::IsTerrainEid(physEid)) return std::nullopt;
        auto it = physToEntity_.find(physEid);
        if (it == physToEntity_.end()) return std::nullopt;
        return it->second;
    }

    bool RiftWorld::RaycastWorld(const RayDesc& desc, Hit& out) const noexcept {
        out = {};
        if (!phys_) return false;

        // W -> P via originW_
        const RF::Vec3 fromP{ desc.fromW.x - originW_.x, desc.fromW.y - originW_.y, desc.fromW.z - originW_.z };
        const RF::Vec3 toP{ desc.toW.x - originW_.x, desc.toW.y - originW_.y, desc.toW.z - originW_.z };

        RF::Vec3 dP{ toP.x - fromP.x, toP.y - fromP.y, toP.z - fromP.z };
        const float len = std::sqrt(dP.x * dP.x + dP.y * dP.y + dP.z * dP.z);
        if (len <= 1e-6f) return false;

        dP.x /= len; dP.y /= len; dP.z /= len;

        float o3[3] = { fromP.x, fromP.y, fromP.z };
        float d3[3] = { dP.x, dP.y, dP.z };

        // Resolve ignore entity -> physics eid if you can.
        // v0: if you haven't bound dynamic bodies yet, this will just be 0.
        std::uint32_t ignorePhys = 0;
        if (desc.ignore.v != 0 && desc.ignore.v != RF::kInvalidEID.v) {
            // If you later store Entity->Phys mapping, use it here.
            // For now, you can’t derive phys eid from EntityID, so ignorePhys stays 0.
        }

        RiftPhys::RayHit hit{};
        const bool ok = phys_->raycast(o3, d3, len, ignorePhys, hit);
        if (!ok) return false;

        const RF::Vec3 hitW{ hit.px + originW_.x, hit.py + originW_.y, hit.pz + originW_.z };

        out.physEid = hit.eid;
        out.fraction = hit.t;
        out.pointW = hitW;
        out.normalW = RF::Vec3{ hit.nx, hit.ny, hit.nz };

        if (RF::Physics::IsTerrainEid(hit.eid)) {
            out.kind = HitKind::Terrain;
            out.entity = RF::kInvalidEID;
            return true;
        }

        if (auto e = TryResolveEntity(hit.eid)) {
            out.kind = HitKind::Entity;
            out.entity = *e;
            return true;
        }

        out.kind = HitKind::Entity;
        out.entity = RF::kInvalidEID;
        return true;
    }


    bool RiftWorld::CapsuleSweepWorld(const CapsuleSweepDesc& desc, Hit& out) const noexcept {
        out = {};
        if (!phys_) return false;

        // W -> P via originW_
        const RF::Vec3 fromP{ desc.fromW.x - originW_.x, desc.fromW.y - originW_.y, desc.fromW.z - originW_.z };
        const RF::Vec3 toP{ desc.toW.x - originW_.x, desc.toW.y - originW_.y, desc.toW.z - originW_.z };

        // IRiftPhysics capsule uses: radius + cylinderHeight (no hemispheres included in height).
        const float radius = (desc.radius > 0.0f) ? desc.radius : 0.0f;
        const float fullHeight = (desc.halfHeight > 0.0f) ? (2.0f * desc.halfHeight) : 0.0f;

        float cylinderHeight = fullHeight - (2.0f * radius);
        if (cylinderHeight < 0.0f) cylinderHeight = 0.0f;

        RiftPhys::Pose from{};
        from.px = fromP.x; from.py = fromP.y; from.pz = fromP.z;
        from.yaw = 0.0f; // queries are yaw-only in your API; set 0 unless you need oriented capsule later

        RiftPhys::Pose to{};
        to.px = toP.x; to.py = toP.y; to.pz = toP.z;
        to.yaw = 0.0f;

        // Resolve ignore entity -> physics eid if/when you have it.
        std::uint32_t ignorePhys = 0;
        if (desc.ignore.v != 0 && desc.ignore.v != RF::kInvalidEID.v) {
            // Same note as RaycastWorld: you need an Entity->PhysEid map to support this.
            // For now: ignorePhys stays 0.
        }

        RiftPhys::SweepHit hit{};
        const bool ok = phys_->sweep_capsule(radius, cylinderHeight, from, to, ignorePhys, hit);
        if (!ok) return false;

        const RF::Vec3 hitW{ hit.px + originW_.x, hit.py + originW_.y, hit.pz + originW_.z };

        out.physEid = hit.eid;
        out.fraction = hit.t;
        out.pointW = hitW;
        out.normalW = RF::Vec3{ hit.nx, hit.ny, hit.nz };

        if (RF::Physics::IsTerrainEid(hit.eid)) {
            out.kind = HitKind::Terrain;
            out.entity = RF::kInvalidEID;
            return true;
        }

        if (auto e = TryResolveEntity(hit.eid)) {
            out.kind = HitKind::Entity;
            out.entity = *e;
            return true;
        }

        out.kind = HitKind::Entity;
        out.entity = RF::kInvalidEID;
        return true;
    }

} // namespace RF::World
