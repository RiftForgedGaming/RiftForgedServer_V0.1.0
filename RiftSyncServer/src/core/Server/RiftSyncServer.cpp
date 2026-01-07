// ============================================================================
// File: RiftSyncServer/src/RiftSyncServer.cpp
// ============================================================================

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include "include/RiftSyncServer/RiftSyncServer.hpp"
#include "include/net/server_shims.hpp"
#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp" 
#include "include/RiftTerrain-bullet/RiftTerrain-bullet.hpp"

#include <atomic>
#include <chrono>
#include <thread>
#include <iostream>
#include <utility>
#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdio>
#include <optional>
#include <type_traits>
#include <array>
#include <vector>
#include <string_view>
#include <filesystem>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static std::atomic<uint64_t> g_tx_frames{ 0 };
static std::atomic<uint64_t> g_tx_bytes{ 0 };
static std::atomic<uint64_t> g_tx_join_success{ 0 };
static std::atomic<uint64_t> g_tx_snapshot{ 0 };
static std::atomic<uint64_t> g_tx_nameplate{ 0 };

namespace RF {
    using RF::EntityID;

    static uint64_t NowMicros_()
    {
        using clock = std::chrono::steady_clock;
        const auto now = clock::now().time_since_epoch();
        return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(now).count();
    }

    static void SleepUntilMicros_(uint64_t target_us, std::stop_token st)
    {
        while (!st.stop_requested()) {
            const uint64_t now = NowMicros_();
            if (now >= target_us) break;
            const uint64_t remain = target_us - now;
            const uint64_t chunk = (remain > 2000) ? 1000 : remain;
            std::this_thread::sleep_for(std::chrono::microseconds(chunk));
        }
    }

    namespace {
        struct PerfRing {
            static constexpr size_t N = 4096;
            std::array<uint32_t, N> us{};
            size_t head = 0;
            size_t count = 0;
            void add(uint32_t v) {
                us[head] = v;
                head = (head + 1) % N;
                if (count < N) ++count;
            }
            struct Stats { uint32_t p50 = 0, p90 = 0, p99 = 0, mx = 0; size_t n = 0; };
            Stats stats() const {
                Stats s{}; s.n = count; if (count == 0) return s;
                std::vector<uint32_t> tmp; tmp.reserve(count);
                const size_t start = (head + N - count) % N;
                for (size_t i = 0; i < count; ++i) tmp.push_back(us[(start + i) % N]);
                std::sort(tmp.begin(), tmp.end()); s.mx = tmp.back();
                auto pick = [&](double q) -> uint32_t {
                    const double r = q * double(tmp.size() - 1);
                    return tmp[(size_t)std::clamp<long long>((long long)std::llround(r), 0LL, (long long)tmp.size() - 1)];
                    };
                s.p50 = pick(0.50); s.p90 = pick(0.90); s.p99 = pick(0.99);
                return s;
            }
        };
        struct ScopedPerf {
            PerfRing& r; uint64_t t0;
            explicit ScopedPerf(PerfRing& rr) : r(rr), t0(NowMicros_()) {}
            ~ScopedPerf() {
                const uint64_t t1 = NowMicros_();
                const uint64_t du = (t1 >= t0) ? (t1 - t0) : 0;
                r.add((uint32_t)std::min<uint64_t>(du, (uint64_t)std::numeric_limits<uint32_t>::max()));
            }
        };
        static void PrintPerfOncePerSec_(uint64_t now_us, uint64_t& last_us, const char* tag, const PerfRing& r) {
            if (now_us - last_us < 1'000'000) return;
            last_us = now_us;
            const auto s = r.stats();
            std::printf("[perf] %s_us n=%zu p50=%u p90=%u p99=%u max=%u\n", tag, s.n, s.p50, s.p90, s.p99, s.mx);
        }
        static PerfRing g_perf_outer_work, g_perf_packets, g_perf_phys_step, g_perf_snap_buildsend;
    }

    namespace {
        template<class T> static inline float f32_(const T& v) { return static_cast<float>(v); }
        struct F3 { float x{}, y{}, z{}; };
        struct F4 { float x{}, y{}, z{}, w{ 1.0f }; };
        template<class V> static F3 as_f3_(const V& v) {
            if constexpr (requires { v.x; v.y; v.z; }) return { f32_(v.x), f32_(v.y), f32_(v.z) };
            else if constexpr (requires { v[0]; v[1]; v[2]; }) return { f32_(v[0]), f32_(v[1]), f32_(v[2]) };
            else return { 0,0,0 };
        }
        template<class Q> static F4 as_f4_(const Q& q) {
            if constexpr (requires { q.x; q.y; q.z; q.w; }) return { f32_(q.x), f32_(q.y), f32_(q.z), f32_(q.w) };
            else if constexpr (requires { q[0]; q[1]; q[2]; q[3]; }) return { f32_(q[0]), f32_(q[1]), f32_(q[2]), f32_(q[3]) };
            else return { 0,0,0,1 };
        }
        static inline F4 quat_from_yaw_y_up_(float yawRad) {
            const float h = 0.5f * yawRad; return { 0.0f, std::sinf(h), 0.0f, std::cosf(h) };
        }
        template<class Tfm> static F4 rot_from_transform_(const Tfm& t) {
            if constexpr (requires { t.yaw; }) return quat_from_yaw_y_up_(f32_(t.yaw));
            else if constexpr (requires { t.rot; }) return as_f4_(t.rot);
            else return { 0,0,0,1 };
        }
        static inline int32_t qpos_mm_(float meters) {
            const double mm = (double)meters * 1000.0;
            const double r = std::floor(mm + 0.5);
            return (int32_t)std::clamp(r, (double)std::numeric_limits<int32_t>::min(), (double)std::numeric_limits<int32_t>::max());
        }
        static inline int16_t qquat_s16_(float v) {
            const float s = std::clamp(v, -1.0f, 1.0f) * 32767.0f;
            return (int16_t)std::clamp(std::floor(s + (s >= 0.0f ? 0.5f : -0.5f)), -32767.0f, 32767.0f);
        }
        template<class ID> static inline uint64_t id_u64_(const ID& id) { return (uint64_t)id.v; }
        template<class DstId, class SrcId> static inline void assign_wire_id_(DstId& dst, const SrcId& src) {
            const uint64_t v = id_u64_(src);
            if constexpr (requires { dst.v; }) dst.v = static_cast<std::decay_t<decltype(dst.v)>>(v);
            else dst = static_cast<DstId>(v);
        }
        static inline uint16_t clamp_u16_(int64_t v) { return (uint16_t)std::clamp<int64_t>(v, 0, 65535); }
        template<class Stats> static uint16_t cur_health_u16_(const Stats& s) { return clamp_u16_((int64_t)s.health); }
        template<class Stats> static uint16_t max_health_u16_(const Stats& s) {
            if constexpr (requires { s.maxHealth; }) return clamp_u16_((int64_t)s.maxHealth);
            else return cur_health_u16_(s);
        }
        template<class Stats> static uint16_t cur_will_u16_(const Stats& s) { return clamp_u16_((int64_t)s.will); }
        template<class Stats> static uint16_t max_will_u16_(const Stats& s) {
            if constexpr (requires { s.maxWill; }) return clamp_u16_((int64_t)s.maxWill);
            else return cur_will_u16_(s);
        }
     
        static inline void CountTx_(bool ok, size_t bytes) {
            if (!ok) return;
            g_tx_frames.fetch_add(1, std::memory_order_relaxed);
            g_tx_bytes.fetch_add(bytes, std::memory_order_relaxed);
        }
        template<class Msg> static bool SendMsg_(RiftNetTransport& t, RiftNetTransport::ConnId c, const Msg& m) {
            const auto bytes = RiftHandler::Pack(m);
            const bool ok = t.send(c, bytes);
            CountTx_(ok, bytes.size());
            if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_JoinSuccess>) g_tx_join_success.fetch_add(ok ? 1 : 0, std::memory_order_relaxed);
            if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_NameplateUpdate>) g_tx_nameplate.fetch_add(ok ? 1 : 0, std::memory_order_relaxed);
            return ok;
        }
        // Restored helper overloads for Ability IDs
        static AbilityID ExtractAbilityId(const RiftHandler::C2S::C2S_UseAbilityMsg& m) {
            return (AbilityID)m.ability_id;
        }
        static AbilityID ExtractAbilityId(const RiftHandler::C2S::C2S_BasicAttackIntentMsg&) {
            return RiftAbilities::AID_BasicAttack;
        }
        static AbilityID ExtractAbilityId(const RiftHandler::C2S::C2S_RiftStepActivationMsg&) {
            return RiftAbilities::AID_Riftstep;
        }
    }

    std::string RiftSyncServer::resolve_terrain_folder_()
    {
        namespace fs = std::filesystem; std::error_code ec;
        const fs::path cwd = fs::current_path();
        if (fs::is_directory(cwd / "data" / "terrain", ec)) return (cwd / "data" / "terrain").string();
        return std::string(".\\data\\terrain");
    }

    bool RiftSyncServer::boot_world_default_()
    {
        phys_ = RF::Physics::MakeBulletPhysics();
        if (!phys_) return false;

        terrain_ = std::make_unique<::rterrain_bullet::RiftTerrain>();
        const std::string folder = resolve_terrain_folder_();
        ::rterrain_bullet::TerrainConfig tcfg{};
        tcfg.folder = folder;
        tcfg.sampleType = RF::Physics::HeightSampleType::F32;

        if (!terrain_->init(tcfg)) return false;

        RF::World::Config wcfg{};
        wcfg.chunkActivateRadiusM = 256.0f;
        if (!world_.init(wcfg, *phys_, *terrain_)) return false;

        return true;
    }

    RiftSyncServer::~RiftSyncServer()
    {
        world_.shutdown();
        if (terrain_ && phys_) terrain_->shutdown(phys_.get());
    }

    void RiftSyncServer::setup_ability_hooks_(RiftAbilities::Hooks& hooks) {
        hooks.get_actor_pos = [&](EntityID eid) {
            RF::Transform tf;
            return state_.get_transform(eid, tf) ? world_.ToWorld(tf.GetPosition()) : RF::Vec3{ 0,0,0 };
            };
        hooks.get_actor_forward = [&](EntityID eid) {
            RF::Transform tf;
            if (!state_.get_transform(eid, tf)) return RF::Vec3{ 1,0,0 };
            return RF::Vec3{ std::cosf((float)tf.yaw), 0.0f, std::sinf((float)tf.yaw) };
            };
        hooks.capsule_sweep = [&](EntityID self, const RF::Vec3& from, const RF::Vec3& to, float r, float hh, uint32_t mask) {
            RF::World::CapsuleSweepDesc ds{ from, to, r, hh, self, mask };
            RF::World::Hit out; RiftAbilities::CapsuleSweepHit result{};
            if (world_.CapsuleSweepWorld(ds, out)) {
                result.hit = true; result.fraction = out.fraction; result.hitPoint = out.pointW; result.hitNormal = out.normalW;
                result.hitEid = out.entity;
            }
            return result;
            };
        hooks.raycast = [&](EntityID self, const RF::Vec3& from, const RF::Vec3& to, uint32_t mask) {
            RF::World::RayDesc rd{ from, to, self, mask };
            RF::World::Hit out; RiftAbilities::RaycastHit result{};
            if (world_.RaycastWorld(rd, out)) {
                result.hit = true; result.hitPoint = out.pointW; result.hitEid = out.entity;
            }
            return result;
            };
        hooks.set_entity_transform = [&](EntityID eid, const RF::Transform& newTf) {
            state_.set_transform(eid, newTf);
            RF::Physics::Pose bPose;
            bPose.x = (float)(newTf.px - world_.originW().x);
            bPose.y = (float)(newTf.py - world_.originW().y);
            bPose.z = (float)(newTf.pz - world_.originW().z);
            bPose.yaw = (float)newTf.yaw;
            };
    }

    bool RiftSyncServer::init(const Config& cfg, const RF::GameSim::Content& sim_content, const RF::GameSim::Config& sim_cfg, std::function<bool(RF::World::RiftWorld&)> world_init)
    {
        cfg_ = cfg;
        if (!state_.init()) return false;
        if (world_init) { if (!world_init(world_)) return false; }
        else { if (!boot_world_default_()) return false; }
        if (!transport_.init(cfg_.listen_port)) return false;

        RiftAbilitiesRuntime::NativeRegistry(nativeRegistry_);
        RF::GameSim::Content authoritative_content = sim_content;
        setup_ability_hooks_(authoritative_content.hooks);
        authoritative_content.natives = &nativeRegistry_;

        gamesim_.emplace(state_, world_, authoritative_content, sim_cfg);
        return true;
    }

    void RiftSyncServer::sync_ecs_to_physics_() {
        const RF::Vec3 origin = world_.originW();
        state_.for_each_entity([&](RF::EntityID id) {
            RF::Transform tf;
            if (state_.get_transform(id, tf)) {}
            });
    }

    static bool SnapToGroundY_World_(RF::World::RiftWorld& world, RF::Transform& tfLocal, float up, float down, std::uint32_t mask = 0u)
    {
        const RF::Vec3 originW = world.originW();
        const RF::Vec3 pW = world.ToWorld(tfLocal.GetPosition());
        RF::World::RayDesc rd{ { pW.x, pW.y + up, pW.z }, { pW.x, pW.y - down, pW.z }, RF::kInvalidEID, mask };
        RF::World::Hit hit{};
        if (!world.RaycastWorld(rd, hit)) return false;
        tfLocal.py = (float)(hit.pointW.y - originW.y);
        return true;
    }

    void RiftSyncServer::run(std::stop_token st)
    {
        const float dt_fixed = (float)(1.0 / cfg_.phys_hz);
        uint64_t last_us = NowMicros_(), phys_accum_us = 0, next_outer_us = last_us, last_tx_dump_us = 0, lp0 = 0, lp1 = 0, lp2 = 0, lp3 = 0;
        while (!st.stop_requested()) {
            next_outer_us += cfg_.outer_dt_us; SleepUntilMicros_(next_outer_us, st);
            ScopedPerf outer_work(g_perf_outer_work);
            const uint64_t now_us = NowMicros_(), delta_us = now_us - last_us; last_us = now_us;
            if (now_us - last_tx_dump_us >= 1'000'000) {
                last_tx_dump_us = now_us;
                std::cout << "[tx] frames=" << g_tx_frames.load() << " bytes=" << g_tx_bytes.load() << "\n";
            }
            { ScopedPerf sp(g_perf_packets); process_conn_events_(); process_packets_(); }
            phys_accum_us += delta_us; int steps = 0;
            while (phys_accum_us >= cfg_.phys_step_us && steps < cfg_.phys_max_catchup) {
                phys_accum_us -= cfg_.phys_step_us; ++steps; ++physTick_;
                { ScopedPerf sp(g_perf_phys_step); physics_step_(dt_fixed); }
                maybe_send_snapshots_(physTick_);
            }
            if (steps == cfg_.phys_max_catchup) phys_accum_us = 0;
            PrintPerfOncePerSec_(now_us, lp0, "outer_work", g_perf_outer_work);
        }
    }

    void RiftSyncServer::process_conn_events_() {
        std::vector<RiftNetTransport::ConnEvent> evs; transport_.drain_conn_events(evs);
        for (const auto& e : evs) {
            // Fixed enum scoping
            if (e.type == RiftNetTransport::ConnEvent::Connect) handle_connect_(e.conn);
            else handle_disconnect_(e.conn);
        }
    }

    void RiftSyncServer::process_packets_() {
        std::vector<RiftNetTransport::Packet> pkts;
        transport_.drain_packets(pkts);

        for (auto& p : pkts) {
            if (p.conn == 0 || p.bytes.empty()) continue;

            const uint8_t* d = p.bytes.data();
            size_t sz = p.bytes.size();

            // 1. Filter out Transport Control Frames
            if (sz >= 4 && std::memcmp(d, "RFNT", 4) == 0) {
                // This is an internal RiftNet command (ACK/Heartbeat).
                // The transport layer should have handled this. Skip it.
                continue;
            }

            // 2. Identify Data Frames
            // Based on your Hex, the 84-byte packet is encrypted.
            // You MUST find the session and decrypt it here if the transport 
            // isn't doing it automatically.
            active_conn_ = p.conn;
            Session* s = find_session_(p.conn);

            if (s) {
                // If p.bytes is still encrypted, you need a way to call:
                // std::vector<uint8_t> decrypted;
                // if (s->connection.Decrypt(p.bytes, decrypted)) { ... }

                // For now, let's assume p.bytes IS decrypted but malformed:
                if (sz >= 4) {
                    if (!RiftServerDispatch::DispatchAll(*this, d, (uint32_t)sz)) {
                        // Fail silently for noise, log only valid attempts
                    }
                }
            }
        }
        active_conn_ = 0;
    }
    void RiftSyncServer::sync_physics_to_ecs_(float dt) {
        const RF::Vec3 origin = world_.originW();
        state_.for_each_entity([&](RF::EntityID id) {
            RF::Physics::Pose bPose;
            if (RF::PhysicsBullet::GetPose(*phys_, id, bPose)) {
                RF::Transform tf; state_.get_transform(id, tf);
                tf.px = bPose.x + origin.x; tf.py = bPose.y + origin.y; tf.pz = bPose.z + origin.z; tf.yaw = bPose.yaw;
                state_.set_transform(id, tf);
            }
            });
    }

    void RiftSyncServer::physics_step_(float dt_fixed)
    {
        std::vector<RF::Vec3> interestW;
        for (auto& [c, s] : sessions_) {
            if (s.joined && s.player.valid()) {
                RF::Transform t{}; if (state_.get_transform(s.player, t)) interestW.push_back(world_.ToWorld(t.GetPosition()));
            }
        }

        apply_session_lifecycle_();
        post_physics_spawn_snap_();

        state_.for_each_entity([&](RF::EntityID id) {
            auto* stats = state_.ecs().get<RF::ECS::StatsComponent>(id);
            auto* combat = state_.get_combat_mut(id);
            if (stats && combat && stats->isAlive) RF::Combat::CombatLogic::Tick(dt_fixed, combatCfg_, *stats, *combat);
            });

        if (gamesim_) gamesim_->tick((RF::Tick)physTick_, dt_fixed);

        apply_movement_intents_(dt_fixed);
        world_.tick(dt_fixed, interestW);
        sync_physics_to_ecs_(dt_fixed);

        state_.tick(dt_fixed);
        state_.flush_destruction_queue();
    }

    void RiftSyncServer::apply_movement_intents_(float dt_fixed)
    {
        const float speed = cfg_.move_speed_mps;
        const uint64_t now_us = NowMicros_();
        const uint64_t timeout_us = (uint64_t)cfg_.input_timeout_ms * 1000ull;

        const float kCapRadius = 0.35f;
        const float kCapCylHeight = 0.75f;
        // Total distance from Center to bottom of feet
        const float kCapTotalHalfHeight = 0.725f; // (0.75/2) + 0.35

        const float kGroundCheckDist = 0.20f; // Increased slightly for robustness
        const float kGravity = 9.81f;

        for (auto& [c, s] : sessions_) {
            if (!s.joined || !s.player.valid()) continue;

            if (timeout_us > 0 && s.last_move_rx_us != 0 && (now_us - s.last_move_rx_us > timeout_us)) {
                s.move_mag = 0.0f; s.move_dir = { 0,0,0 };
            }

            RF::Transform tf{};
            if (!state_.get_transform(s.player, tf)) continue;

            tf.yaw += s.yaw_delta;
            s.yaw_delta = 0.0f;

            // --- GROUND CHECK ---
            bool isGrounded = false;
            RF::Vec3 pPos = world_.ToWorld(tf.GetPosition());
            float floorY = -99999.0f;

            RF::World::CapsuleSweepDesc ds;
            ds.fromW = pPos;
            ds.toW = { pPos.x, pPos.y - (kCapTotalHalfHeight + kGroundCheckDist), pPos.z };
            ds.radius = kCapRadius;
            ds.halfHeight = kCapTotalHalfHeight;
            ds.ignore = s.player;
            ds.mask = 0xFFFFFFFF;

            RF::World::Hit hit;
            if (world_.CapsuleSweepWorld(ds, hit)) {
                isGrounded = true;
                floorY = hit.pointW.y;
            }

            // --- VELOCITY & POSITION LOGIC ---
            RF::Vec3 currentVel{ 0,0,0 };
            RF::PhysicsBullet::GetLinearVelocity(*phys_, s.player, currentVel);

            float finalY = currentVel.y;

            if (isGrounded) {
                // 1. Stop Gravity
                finalY = -0.1f; // Tiny downward force just to keep contact constraints active

                // 2. HARD STOP (Position Snapping)
                // Calculate where the feet *should* be: Floor Y + Half Height
                float idealY = floorY + kCapTotalHalfHeight;

                // If we are sinking below the floor (with a small tolerance), snap up.
                // But allows a tiny bit of "sink" (0.02) to let physics friction work.
                if (pPos.y < idealY - 0.005f) {
                    // Smooth snap or hard snap? For jitter-free standing, hard snap is often better.
                    // We update the transform that will be written back to ECS/Physics.
                    tf.py = (idealY - world_.originW().y);

                    // Also hard-zero the velocity to stop momentum
                    finalY = 0.0f;
                }
            }
            else {
                // Airborne gravity
                finalY -= (kGravity * dt_fixed);
                if (finalY < -50.0f) finalY = -50.0f;
            }

            // --- HORIZONTAL MOVE ---
            RF::Vec3 d = s.move_dir;
            const float mag = std::clamp(s.move_mag, 0.0f, 1.0f);

            float finalX = 0.0f;
            float finalZ = 0.0f;

            if ((d.x * d.x + d.z * d.z) > 1e-6f && mag > 1e-6f) {
                const float invLen = 1.0f / std::sqrt(d.x * d.x + d.z * d.z);
                d.x *= invLen; d.z *= invLen;
                const float sy = std::sinf((float)tf.yaw);
                const float cy = std::cosf((float)tf.yaw);

                finalX = (d.x * cy - d.z * sy) * speed * mag;
                finalZ = (d.x * sy + d.z * cy) * speed * mag;
            }

            // --- APPLY ---
            RF::PhysicsBullet::SetLinearVelocity(*phys_, s.player, { finalX, finalY, finalZ });

            // This commits the "Hard Snap" if we modified tf.py above
            state_.set_transform(s.player, tf);

            // [CRITICAL] If we snapped the position in ECS, we must sync it back to Physics 
            // immediately, otherwise the physics engine will overwrite it next frame.
            if (isGrounded) {
                // Re-use your helper or call the bridge directly
                RF::Physics::Pose snapPose;
                snapPose.x = tf.px; snapPose.y = tf.py; snapPose.z = tf.pz; snapPose.yaw = (float)tf.yaw;
                RF::PhysicsBullet::SetPoseKinematic(*phys_, s.player, snapPose);
            }
        }
    }

    void RiftSyncServer::post_physics_spawn_snap_()
    {
        if (!cfg_.snap_spawn_to_ground) return;

        for (auto& [c, s] : sessions_) {
            if (!s.joined || !s.player.valid() || !s.spawn_needs_snap) continue;

            RF::Transform tf{};
            if (state_.get_transform(s.player, tf)) {
                // Check if the ray actually hits the terrain heightmap
                if (SnapToGroundY_World_(world_, tf, cfg_.snap_ray_up, cfg_.snap_ray_down, 0u)) {
                    state_.set_transform(s.player, tf);
                }
                else {
                    // This will now correctly log if the raycast missed the terrain mesh
                    std::printf("[phys-warn] Ground snap FAILED for EID %u at pos(%.2f, %.2f, %.2f). Terrain not loaded?\n",
                        s.player.v, (float)tf.px, (float)tf.py, (float)tf.pz);
                }
            }

            // Only attempt the snap once per spawn
            s.spawn_needs_snap = false;
        }
    }

    void RiftSyncServer::apply_session_lifecycle_() {
        std::vector<ConnId> toErase;
        for (auto& [c, s] : sessions_) {
            if (s.close_requested || s.quit_requested) {
                if (s.client) state_.cleanup_owner(s.client);
                s.player = RF::kInvalidEID; s.joined = false;
                if (s.transport_disconnected) toErase.push_back(s.conn); continue;
            }
            if (s.join_requested && !s.joined) {
                ensure_player_spawned_(s, s.join_name);
                RiftHandler::S2C::S2C_JoinSuccess out{};
                assign_wire_id_(out.player_entity_id, s.player);
                out.tick_hz = (uint16_t)std::clamp((int)std::lround(cfg_.phys_hz), 1, 65535);
                out.proto_version = RiftHandler::Wire::kVersion;
                SendMsg_(transport_, s.conn, out);
                RiftHandler::S2C::S2C_NameplateUpdate np{};
                assign_wire_id_(np.entity_id, s.player);
                np.name = s.join_name.empty() ? "Player" : s.join_name;
                SendMsg_(transport_, s.conn, np);
                s.join_requested = false;
                s.joined = true;
            }
        }
        for (ConnId c2 : toErase) sessions_.erase(c2);
    }

    void RiftSyncServer::maybe_send_snapshots_(uint64_t physTick)
    {
        if (cfg_.snapshot_hz == 0) return;
        const double div_f = cfg_.phys_hz / (double)cfg_.snapshot_hz;
        const uint64_t div = (uint64_t)(div_f + 0.5);
        if (div != 0 && (physTick % div) == 0) {
            ScopedPerf sp(g_perf_snap_buildsend); build_and_send_snapshots_(physTick);
        }
    }

    void RiftSyncServer::build_and_send_snapshots_(uint64_t physTick) {
        // 1. Pre-collect all potential entity states to avoid redundant 
        // transformation logic inside the nested session loop.
        struct CachedEntity {
            EntityID id;
            RF::Transform tf;
            RiftHandler::S2C::EntityState wireState;
        };

        std::vector<CachedEntity> allEntities;
        allEntities.reserve(sessions_.size() + 100); // Small buffer for NPCs

        state_.for_each_entity([&](RF::EntityID id) {
            RF::Transform tf{};
            if (!state_.get_transform(id, tf)) return;

            CachedEntity ce;
            ce.id = id;
            ce.tf = tf;

            // Populate wire state (Position/Rotation/Stats)
            ce.wireState.id = id;
            ce.wireState.pos.x = qpos_mm_((float)tf.px);
            ce.wireState.pos.y = qpos_mm_((float)tf.py);
            ce.wireState.pos.z = qpos_mm_((float)tf.pz);

            const F4 q = rot_from_transform_(tf);
            ce.wireState.rot.x = qquat_s16_(q.x);
            ce.wireState.rot.y = qquat_s16_(q.y);
            ce.wireState.rot.z = qquat_s16_(q.z);
            ce.wireState.rot.w = qquat_s16_(q.w);

            auto* stats = state_.ecs().get<RF::ECS::StatsComponent>(id);
            if (stats) {
                ce.wireState.current_health = cur_health_u16_(*stats);
                ce.wireState.max_health = max_health_u16_(*stats);
                ce.wireState.current_will = cur_will_u16_(*stats);
                ce.wireState.max_will = max_will_u16_(*stats);
            }
            allEntities.push_back(std::move(ce));
            });

        // 2. Iterate Per Session to build custom, culled snapshots
        const float aoiRadiusSq = RFK::AOI_RADIUS_M * RFK::AOI_RADIUS_M;

        for (auto& [conn, s] : sessions_) {
            if (!s.joined || !s.player.valid() || s.close_requested) continue;

            RF::Transform playerTf{};
            if (!state_.get_transform(s.player, playerTf)) continue;

            RiftHandler::S2C::S2C_Snapshot sm{};
            sm.server_tick = (uint32_t)physTick;

            // Filter allEntities based on distance to this specific player
            for (const auto& ce : allEntities) {
                // Optimization: Always include yourself in your own snapshot
                if (ce.id == s.player) {
                    sm.entity_states.push_back(ce.wireState);
                    continue;
                }

                float dx = (float)(playerTf.px - ce.tf.px);
                float dz = (float)(playerTf.pz - ce.tf.pz);
                float distSq = dx * dx + dz * dz;

                if (distSq <= aoiRadiusSq) {
                    sm.entity_states.push_back(ce.wireState);
                }

                // Hard cap to prevent MTU-busting packets
                if (sm.entity_states.size() >= RFK::AOI_MAX_ENTS) break;
            }

            // 3. Unicast the culled packet
            if (!sm.entity_states.empty()) {
                const auto bytes = RiftHandler::Pack(sm);
                bool ok = transport_.send_fast(conn, bytes);
                CountTx_(ok, bytes.size());
                g_tx_snapshot.fetch_add(ok ? 1 : 0, std::memory_order_relaxed);
            }
        }
    }

    RiftSyncServer::Session* RiftSyncServer::find_session_(ConnId c) {
        auto it = sessions_.find(c); return (it == sessions_.end()) ? nullptr : &it->second;
    }

    RiftSyncServer::Session& RiftSyncServer::ensure_session_(ConnId c) {
        if (auto* s = find_session_(c)) return *s;
        handle_connect_(c); return sessions_.at(c);
    }

    void RiftSyncServer::handle_connect_(ConnId c) {
        if (c != 0 && sessions_.find(c) == sessions_.end()) sessions_.emplace(c, Session{ c, ++nextClient_ });
    }

    void RiftSyncServer::handle_disconnect_(ConnId c) {
        if (auto* s = find_session_(c)) { s->transport_disconnected = true; s->close_requested = true; }
    }

    EntityID RiftSyncServer::ensure_player_spawned_(Session& s, std::string_view desiredName)
    {
        if (s.player.valid()) return s.player;
        RF::PlayerCreateParams p{}; p.owner_id = s.client; p.name = desiredName.empty() ? "Player" : std::string(desiredName);
        p.initial_transform = RF::Transform(RF::Vec3{ cfg_.spawn_x, cfg_.spawn_y, cfg_.spawn_z }, RF::Quaternion{ 0,0,0,1 });
        s.player = state_.create_player(p); s.spawn_needs_snap = s.player.valid() && cfg_.snap_spawn_to_ground;

        if (s.player.valid()) {
            RF::PhysicsBullet::PhysicsSpawnDesc pspawn{ {cfg_.spawn_x, cfg_.spawn_y, cfg_.spawn_z}, 0.0f, {0, 0.75f, 0} };
            RF::PhysicsBullet::CreateCapsuleBody(*phys_, s.player, pspawn, 0.35f, 0.75f, 1.0f);
            world_.BindPhysicsEntity(s.player, s.player);
        }
        return s.player;
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_PingMsg& m) {
        RiftHandler::S2C::S2C_Pong out{ (uint32_t)physTick_, (uint32_t)m.client_timestamp_ms }; SendMsg_(transport_, active_conn_, out);
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_JoinRequestMsg& m) {
        Session& s = ensure_session_(active_conn_); s.join_requested = true; s.join_name = std::string(RF::RfhExtract::join_name(m));
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_QuitMsg&) { if (auto* s = find_session_(active_conn_)) s->quit_requested = true; }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_MovementInputMsg& m) {
        Session& s = ensure_session_(active_conn_); if (!s.joined) return;
        float x = 0.0f, y = 0.0f, mag = 0.0f; RF::RfhExtract::movement_xy_mag(m, x, y, mag);
        s.move_dir = RF::Vec3{ x, 0.0f, y }; s.move_mag = std::clamp(mag, 0.0f, 1.0f); s.last_move_rx_us = NowMicros_();
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_TurnIntentMsg& m) {
        Session& s = ensure_session_(active_conn_); if (!s.joined) return;
        s.yaw_delta = RF::RfhExtract::yaw_delta(m); s.last_turn_rx_us = NowMicros_();
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_RiftStepActivationMsg& m) {
        Session& s = ensure_session_(active_conn_); if (!s.joined || !gamesim_) return;
        // Restored helper call
        gamesim_->enqueue(s.client, GameSim::Intent{ GameSim::UseAbilityIntent{ s.player, ExtractAbilityId(m) } });
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_BasicAttackIntentMsg& m) {
        Session& s = ensure_session_(active_conn_); if (!s.joined || !gamesim_) return;
        // Restored helper call
        gamesim_->enqueue(s.client, GameSim::Intent{ GameSim::UseAbilityIntent{ s.player, ExtractAbilityId(m) } });
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_UseAbilityMsg& m) {
        Session& s = ensure_session_(active_conn_); if (!s.joined || !gamesim_) return;
        // Restored helper call
        gamesim_->enqueue(s.client, GameSim::Intent{ GameSim::UseAbilityIntent{ s.player, ExtractAbilityId(m) } });
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_InteractMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_RequestInventory&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_SwapActiveSet&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_LoginCredentialsMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_RedeemKeyMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_SessionResumeMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_ChatSendMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_MoveGridMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_EquipArmorMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_UnequipArmorMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_EquipWeaponMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_UnequipWeaponMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_ResizeGridMsg&) {}
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_SetActiveSetMsg&) {}
    void RiftSyncServer::OnUnhandled(std::uint16_t k, std::uint16_t v, std::uint32_t l) { std::cout << "[sync] unhandled " << k << "\n"; }
    void RiftSyncServer::OnUnknown(std::uint16_t k, std::uint16_t v, std::uint32_t l) { std::cout << "[sync] unknown " << k << "\n"; }
    void RiftSyncServer::OnBadPacket(std::uint16_t k) { if (auto* s = find_session_(active_conn_)) s->close_requested = true; }

} // namespace RF