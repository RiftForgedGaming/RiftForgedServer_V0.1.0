// RiftSyncServer/src/RiftSyncServer.cpp
#include "include/RiftSyncServer/RiftSyncServer.hpp"

// IMPORTANT: bring in server S2C pack shims (ToKind<Msg> + PackBody(...) for S2C)
#include "include/net/server_shims.hpp"

#include <chrono>
#include <thread>
#include <iostream>
#include <utility>
#include <algorithm>
#include <cmath>
#include <limits>

namespace RF {

    // ---------------- time helpers ----------------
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

    // ---------------- tiny extraction/quantization helpers ----------------
    namespace {

        template<class T>
        static inline float f32_(const T& v) { return static_cast<float>(v); }

        struct F3 { float x{}, y{}, z{}; };
        struct F4 { float x{}, y{}, z{}, w{ 1.0f }; };

        template<class V>
        static F3 as_f3_(const V& v) {
            if constexpr (requires { v.x; v.y; v.z; }) {
                return { f32_(v.x), f32_(v.y), f32_(v.z) };
            }
            else if constexpr (requires { v[0]; v[1]; v[2]; }) {
                return { f32_(v[0]), f32_(v[1]), f32_(v[2]) };
            }
            else {
                return { 0,0,0 };
            }
        }

        template<class Q>
        static F4 as_f4_(const Q& q) {
            if constexpr (requires { q.x; q.y; q.z; q.w; }) {
                return { f32_(q.x), f32_(q.y), f32_(q.z), f32_(q.w) };
            }
            else if constexpr (requires { q[0]; q[1]; q[2]; q[3]; }) {
                return { f32_(q[0]), f32_(q[1]), f32_(q[2]), f32_(q[3]) };
            }
            else {
                return { 0,0,0,1 };
            }
        }

        template<class Tfm>
        static F3 pos_from_transform_(const Tfm& t) {
            if constexpr (requires { t.pos; }) return as_f3_(t.pos);
            else if constexpr (requires { t.position; }) return as_f3_(t.position);
            else if constexpr (requires { t.p; }) return as_f3_(t.p);
            else if constexpr (requires { t.translation; }) return as_f3_(t.translation);
            else return { 0,0,0 };
        }

        template<class Tfm>
        static F4 rot_from_transform_(const Tfm& t) {
            if constexpr (requires { t.rot; }) return as_f4_(t.rot);
            else if constexpr (requires { t.rotation; }) return as_f4_(t.rotation);
            else if constexpr (requires { t.q; }) return as_f4_(t.q);
            else return { 0,0,0,1 };
        }

        static inline int32_t qpos_mm_(float meters) {
            const double mm = (double)meters * 1000.0;
            const double r = std::floor(mm + 0.5);
            if (r > (double)std::numeric_limits<int32_t>::max()) return std::numeric_limits<int32_t>::max();
            if (r < (double)std::numeric_limits<int32_t>::min()) return std::numeric_limits<int32_t>::min();
            return (int32_t)r;
        }

        static inline int16_t qquat_s16_(float v) {
            const float c = std::clamp(v, -1.0f, 1.0f);
            const float s = c * 32767.0f;
            const float r = std::floor(s + (s >= 0.0f ? 0.5f : -0.5f));
            const float rr = std::clamp(r, -32767.0f, 32767.0f);
            return (int16_t)rr;
        }

        template<class ID>
        static inline uint64_t id_u64_(const ID& id) {
            if constexpr (requires { id.v; }) return (uint64_t)id.v;
            else return (uint64_t)id;
        }

        static inline uint16_t clamp_u16_(int64_t v) {
            if (v < 0) return 0;
            if (v > 65535) return 65535;
            return (uint16_t)v;
        }

        template<class Stats>
        static uint16_t cur_health_u16_(const Stats& s) {
            if constexpr (requires { s.current_health; }) return clamp_u16_((int64_t)s.current_health);
            else if constexpr (requires { s.health; }) return clamp_u16_((int64_t)s.health);
            else return 0;
        }

        template<class Stats>
        static uint16_t max_health_u16_(const Stats& s) {
            if constexpr (requires { s.max_health; }) return clamp_u16_((int64_t)s.max_health);
            else if constexpr (requires { s.health_max; }) return clamp_u16_((int64_t)s.health_max);
            else if constexpr (requires { s.maxHealth; }) return clamp_u16_((int64_t)s.maxHealth);
            else return cur_health_u16_(s);
        }

        template<class Stats>
        static uint16_t cur_will_u16_(const Stats& s) {
            if constexpr (requires { s.current_will; }) return clamp_u16_((int64_t)s.current_will);
            else if constexpr (requires { s.will; }) return clamp_u16_((int64_t)s.will);
            else return 0;
        }

        template<class Stats>
        static uint16_t max_will_u16_(const Stats& s) {
            if constexpr (requires { s.max_will; }) return clamp_u16_((int64_t)s.max_will);
            else if constexpr (requires { s.will_max; }) return clamp_u16_((int64_t)s.will_max);
            else if constexpr (requires { s.maxWill; }) return clamp_u16_((int64_t)s.maxWill);
            else return cur_will_u16_(s);
        }

        // Transport send adapter: pick whatever send signature you actually implemented.
        static bool TransportSend_(RiftNetTransport& t,
            RiftNetTransport::ConnId c,
            const std::vector<std::uint8_t>& bytes)
        {
            return t.send_to(c, bytes.data(), bytes.size());
        }


        static void TransportBroadcast_(RiftNetTransport& t, const std::vector<std::uint8_t>& bytes) {
            if constexpr (requires { t.broadcast(bytes.data(), bytes.size()); }) {
                t.broadcast(bytes.data(), bytes.size());
            }
            else if constexpr (requires { t.broadcast(bytes); }) {
                t.broadcast(bytes);
            }
            else {
                // No broadcast API: caller must per-conn send.
            }
        }

        template<class Msg>
        static bool SendMsg_(RiftNetTransport& t, RiftNetTransport::ConnId c, const Msg& m) {
            auto bytes = RiftHandler::Pack(m);
            return TransportSend_(t, c, bytes);
        }
    }

    // ---------------- SFINAE world stepping ----------------
    template <class W>
    void RiftSyncServer::step_world_(W& world, float dt)
    {
        if constexpr (requires(W & w, float d) { w.tick(d); }) {
            world.tick(dt);
        }
        else if constexpr (requires(W & w, float d) { w.Tick(d); }) {
            world.Tick(dt);
        }
        else if constexpr (requires(W & w, float d) { w.step(d); }) {
            world.step(dt);
        }
        else if constexpr (requires(W & w, float d) { w.Step(d); }) {
            world.Step(dt);
        }
        else {
            (void)world; (void)dt;
        }
    }

    // ---------------- extraction helpers ----------------
    template <class M>
    RF::AbilityID RiftSyncServer::extract_ability_id_(const M& m)
    {
        if constexpr (requires { m.ability; })         return (RF::AbilityID)m.ability;
        else if constexpr (requires { m.abilityId; })  return (RF::AbilityID)m.abilityId;
        else if constexpr (requires { m.ability_id; }) return (RF::AbilityID)m.ability_id;
        else if constexpr (requires { m.id; })         return (RF::AbilityID)m.id;
        else                                           return 0;
    }

    template <class M>
    std::string RiftSyncServer::extract_weapon_class_(const M& m)
    {
        if constexpr (requires { m.weaponClass; })       return std::string(m.weaponClass);
        else if constexpr (requires { m.weapon_class; }) return std::string(m.weapon_class);
        else                                             return "All";
    }

    template <class M>
    std::optional<RF::Vec3> RiftSyncServer::extract_aim_dir_(const M& m)
    {
        if constexpr (requires { m.aimDir.has_value(); m.aimDir.value(); }) {
            if (!m.aimDir.has_value()) return std::nullopt;
            return (RF::Vec3)m.aimDir.value();
        }
        else if constexpr (requires { m.aim_dir.has_value(); m.aim_dir.value(); }) {
            if (!m.aim_dir.has_value()) return std::nullopt;
            return (RF::Vec3)m.aim_dir.value();
        }
        else if constexpr (requires { m.aim_direction; }) {
            return (RF::Vec3)m.aim_direction;
        }
        else {
            return std::nullopt;
        }
    }

    template <class M>
    std::optional<RF::Vec3> RiftSyncServer::extract_aim_point_(const M& m)
    {
        if constexpr (requires { m.aimPoint.has_value(); m.aimPoint.value(); }) {
            if (!m.aimPoint.has_value()) return std::nullopt;
            return (RF::Vec3)m.aimPoint.value();
        }
        else if constexpr (requires { m.aim_point.has_value(); m.aim_point.value(); }) {
            if (!m.aim_point.has_value()) return std::nullopt;
            return (RF::Vec3)m.aim_point.value();
        }
        else if constexpr (requires { m.target_position; }) {
            return (RF::Vec3)m.target_position;
        }
        else if constexpr (requires { m.flags; m.client_hint_target; }) {

            // Only compile this branch if the message type defines the bit constant.
            if constexpr (requires { M::RSF_HAS_HINT_TARGET; }) {
                const auto mask = static_cast<decltype(m.flags)>(M::RSF_HAS_HINT_TARGET);
                if ((m.flags & mask) != 0)
                    return (RF::Vec3)m.client_hint_target;
            }

            return std::nullopt;
        }
        else {
            return std::nullopt;
        }
    }



    // ---------------- init ----------------
    bool RiftSyncServer::init(
        const Config& cfg,
        const RF::GameSim::Content& sim_content,
        const RF::GameSim::Config& sim_cfg,
        std::function<bool(RF::World::RiftWorld&)> world_init)
    {
        cfg_ = cfg;

        if (!state_.init()) {
            std::cerr << "[sync] state.init failed\n";
            return false;
        }

        if (world_init) {
            if (!world_init(world_)) {
                std::cerr << "[sync] world_init failed\n";
                return false;
            }
        }
        else {
            std::cerr << "[sync] warning: no world_init provided; world may be uninitialized\n";
        }

        if (!transport_.init(cfg_.listen_port)) {
            std::cerr << "[sync] transport.init failed\n";
            return false;
        }

        gamesim_.emplace(state_, world_, sim_content, sim_cfg);

        std::cout << "[sync] init OK (listen=" << cfg_.listen_port
            << ", phys=" << cfg_.phys_hz
            << "Hz, snap=" << cfg_.snapshot_hz
            << "Hz)\n";

        return true;
    }

    // ---------------- run loop ----------------
    void RiftSyncServer::run(std::stop_token st)
    {
        const float dt_fixed = (float)(1.0 / cfg_.phys_hz);

        uint64_t last_us = NowMicros_();
        uint64_t phys_accum_us = 0;

        uint64_t next_outer_us = last_us;

        while (!st.stop_requested()) {

            next_outer_us += cfg_.outer_dt_us;
            SleepUntilMicros_(next_outer_us, st);

            const uint64_t now_us = NowMicros_();
            const uint64_t delta_us = now_us - last_us;
            last_us = now_us;

            process_conn_events_();
            process_packets_();

            phys_accum_us += delta_us;

            int steps = 0;
            while (phys_accum_us >= cfg_.phys_step_us && steps < cfg_.phys_max_catchup) {
                phys_accum_us -= cfg_.phys_step_us;
                ++steps;

                ++physTick_;
                physics_step_(dt_fixed);
                maybe_send_snapshots_(physTick_);
            }

            if (steps == cfg_.phys_max_catchup) {
                phys_accum_us = 0;
            }
        }
    }

    // ---------------- phases ----------------
    void RiftSyncServer::process_conn_events_()
    {
        std::vector<RiftNetTransport::ConnEvent> evs;
        transport_.drain_conn_events(evs);

        for (const auto& e : evs) {
            if (e.type == RiftNetTransport::ConnEvent::Connect) {
                handle_connect_(e.conn);
            }
            else {
                handle_disconnect_(e.conn);
            }
        }
    }

    static void DumpHexPrefix_(const uint8_t* d, size_t n, size_t maxBytes = 32)
    {
        const size_t m = (n < maxBytes) ? n : maxBytes;
        std::cout << "    bytes[0.." << (m ? (m - 1) : 0) << "] = ";
        for (size_t i = 0; i < m; ++i) {
            static const char* hexd = "0123456789ABCDEF";
            const uint8_t b = d[i];
            std::cout << hexd[b >> 4] << hexd[b & 0xF] << ' ';
        }
        std::cout << "\n";
    }

    // Scan for an RFH envelope starting within the first 64 bytes.
    // This is a *debug-only* tool to prove “transport header offset”.
    static std::optional<size_t> FindRfhEnvelopeOffset_(const uint8_t* d, size_t n)
    {
        using namespace RiftHandler::Wire;
        if (n < kHeaderBytes) return std::nullopt;

        for (size_t o = 0; o + kHeaderBytes <= n && o < 64; ++o) {
            size_t off = 0;
            Header h{};
            if (!UnpackHeader(d + o, off, n - o, h)) continue;
            if (!IsSupportedVersion(h.version)) continue;
            if (!IsKnownKind(h.kind)) continue;
            if (h.length > kMaxBodyBytes) continue;
            if (h.length > (n - o - off)) continue;
            return o;
        }
        return std::nullopt;
    }

    void RiftSyncServer::process_packets_()
    {
        std::vector<RiftNetTransport::Packet> pkts;
        transport_.drain_packets(pkts);

        for (auto& p : pkts) {
            if (p.conn == 0 || p.bytes.empty()) continue;

            if (p.bytes.size() < ::RiftHandler::Wire::kHeaderBytes) {
                // Not an RFH envelope (RiftNet control frame / keepalive / etc.)
                continue;
            }

            active_conn_ = p.conn;
            Session& s = ensure_session_(active_conn_);
            if (s.close_requested) continue;

            using namespace RiftHandler::Wire;

            Header h{};
            const uint8_t* body = nullptr;
            size_t bodyLen = 0;
            size_t consumed = 0;



            if (!ReadEnvelope(p.bytes.data(), p.bytes.size(), h, body, bodyLen, consumed)) {
                std::cout << "[sync] RFH ReadEnvelope FAIL (conn=" << p.conn
                    << ", bytes=" << p.bytes.size() << ")\n";
                DumpHexPrefix_(p.bytes.data(), p.bytes.size());

                if (auto off = FindRfhEnvelopeOffset_(p.bytes.data(), p.bytes.size())) {
                    std::cout << "    NOTE: found plausible RFH envelope at offset=" << *off << "\n";
                }
                else {
                    std::cout << "    NOTE: no plausible RFH envelope found in first 64 bytes\n";
                }

                // Drop it. This is not app-level RFH at offset 0.
                continue;
            }
            if (!RiftHandler::Wire::IsSupportedVersion(h.version) ||
                !RiftHandler::Wire::IsKnownKind(h.kind)) {
                // Not an app RFH envelope. Drop silently.
                continue;
            }

            // After ReadEnvelope(...)

            constexpr size_t kJoinExpected = 8u + 36u + 32u;

            if (h.kind == (uint16_t)RiftHandler::Wire::Kind::C2S_JoinRequest) {
                std::cout << "[sync] JOIN len=" << (size_t)h.length
                    << " expected=" << kJoinExpected
                    << " pktBytes=" << p.bytes.size()
                    << "\n";
            }


            // If you get here, the buffer *is* an RFH envelope at offset 0.
            // Print it once so you know what you're actually receiving.
            // (Temporarily leave this on.)
            std::cout << "[sync] RFH hdr ok: kind=" << h.kind
                << " ver=" << h.version
                << " bodyLen=" << h.length
                << " pktBytes=" << p.bytes.size()
                << " consumed=" << consumed << "\n";

            const bool ok = RiftServerDispatch::DispatchAll(*this, p.bytes.data(), p.bytes.size());
            (void)ok;
        }

        active_conn_ = 0;
    }


    void RiftSyncServer::physics_step_(float dt_fixed)
    {
        // Lifecycle rails: ALL RiftState mutations (spawn/cleanup) happen here.
        apply_session_lifecycle_();

        // Interest entities for streaming/rebase
        {
            std::vector<RF::EntityID> interest;
            interest.reserve(sessions_.size());
            for (auto& [c, s] : sessions_) {
                (void)c;
                if (s.joined && s.player.valid()) interest.push_back(s.player);
            }
            world_.set_interest_entities(interest);
        }

        // TODO: apply latched inputs to whatever movement/char-control system you’re using.
        // Keep that state mutation inside this physics_step_ phase.

        if (gamesim_) {
            gamesim_->tick((RF::Tick)physTick_, dt_fixed);
        }

        step_world_(world_, dt_fixed);

        state_.tick(dt_fixed);
        state_.flush_destruction_queue();

        if (gamesim_) {
            auto ev = gamesim_->drain_events();
            (void)ev;
        }
    }

    void RiftSyncServer::apply_session_lifecycle_()
    {
        std::vector<ConnId> toErase;
        toErase.reserve(8);

        for (auto& [c, s] : sessions_) {
            (void)c;

            if (s.close_requested || s.quit_requested) {

                // Clean up owned state inside the physics rail
                if (s.client) state_.cleanup_owner(s.client);
                s.player = RF::kInvalidEID;
                s.joined = false;

                // IMPORTANT: do NOT erase unless transport is actually down
                if (s.transport_disconnected) {
                    toErase.push_back(s.conn);
                }

                continue;
            }

            if (s.join_requested && !s.joined) {
                // Spawn player now (inside rail)
                const std::string_view nm = s.join_name.empty() ? std::string_view("Player") : std::string_view(s.join_name);
                ensure_player_spawned_(s, nm);

                // Reply JoinSuccess via RFH wire
                RiftHandler::S2C::S2C_JoinSuccess out{};
                out.player_entity_id = (uint64_t)(s.player.valid() ? s.player.v : 0ull);
                out.tick_hz = (uint16_t)std::clamp((int)std::lround(cfg_.phys_hz), 1, 65535);
                out.proto_version = RiftHandler::Wire::kVersion;
                out.motd_tag = 0;

                (void)SendMsg_(transport_, s.conn, out);

                // Optional: initial nameplate for self
                RiftHandler::S2C::S2C_NameplateUpdate np{};
                np.entity_id = out.player_entity_id;
                np.name = s.join_name.empty() ? std::string("Player") : s.join_name;
                np.flags = 0;
                (void)SendMsg_(transport_, s.conn, np);

                s.join_requested = false;
            }
        }

        for (ConnId c : toErase) {
            sessions_.erase(c);
        }
    }

    void RiftSyncServer::maybe_send_snapshots_(uint64_t physTick)
    {
        if (cfg_.snapshot_hz == 0) return;

        const double div_f = cfg_.phys_hz / (double)cfg_.snapshot_hz;
        const uint64_t div = (uint64_t)(div_f + 0.5);
        if (div == 0) return;

        const double err = std::abs(div_f - (double)div);
        if (err > 0.001) return;

        if ((physTick % div) != 0) return;
        build_and_send_snapshots_(physTick);
    }

    void RiftSyncServer::build_and_send_snapshots_(uint64_t physTick)
    {
        // Gather update tuples once
        const auto updates = state_.getUpdates();
        if (updates.empty()) return;

        // Count joined sessions
        uint32_t joinedCount = 0;
        ConnId onlyConn = 0;
        for (auto& [c, s] : sessions_) {
            (void)c;
            if (s.joined && s.player.valid()) { joinedCount++; onlyConn = s.conn; }
        }
        if (joinedCount == 0) return;

        auto build_snapshot_for_ids = [&](const std::vector<size_t>& idxs) {
            RiftHandler::S2C::SnapshotMsg sm{};
            sm.server_tick = (uint32_t)physTick;
            sm.entity_states.clear();
            sm.entity_states.reserve(std::min<size_t>(idxs.size(), RFK::AOI_MAX_ENTS));

            for (size_t k = 0; k < idxs.size() && k < RFK::AOI_MAX_ENTS; ++k) {
                const auto& tup = updates[idxs[k]];

                const auto& id = std::get<0>(tup);
                const auto& tfm = std::get<1>(tup);
                const auto& st = std::get<2>(tup);

                RiftHandler::S2C::EntityState e{};
                e.id = id_u64_(id);

                const F3 p = pos_from_transform_(tfm);
                e.pos.x = qpos_mm_(p.x);
                e.pos.y = qpos_mm_(p.y);
                e.pos.z = qpos_mm_(p.z);

                const F4 q = rot_from_transform_(tfm);
                e.rot.x = qquat_s16_(q.x);
                e.rot.y = qquat_s16_(q.y);
                e.rot.z = qquat_s16_(q.z);
                e.rot.w = qquat_s16_(q.w);

                e.current_health = cur_health_u16_(st);
                e.max_health = max_health_u16_(st);
                e.current_will = cur_will_u16_(st);
                e.max_will = max_will_u16_(st);

                // Levels from progression when available
                RF::Progression pr{};
                if (state_.get_progression(id, pr)) {
                    if constexpr (requires { pr.resonanceLevel; }) e.resonance_level = (uint16_t)pr.resonanceLevel;
                    else e.resonance_level = 0;
                    if constexpr (requires { pr.classLevel; }) e.class_level = (uint16_t)pr.classLevel;
                    else e.class_level = 0;
                }
                else {
                    e.resonance_level = 0;
                    e.class_level = 0;
                }

                e.anim = {};
                e.status_bits = 0;
                e.flags = 0;

                sm.entity_states.push_back(e);
            }
            return sm;
            };

        // Broadcast is only “correct enough” for bring-up when there’s one joined client.
        if (cfg_.broadcast_snapshots && joinedCount == 1) {
            std::vector<size_t> idxs;
            idxs.reserve(std::min<size_t>(updates.size(), RFK::AOI_MAX_ENTS));
            for (size_t i = 0; i < updates.size() && i < RFK::AOI_MAX_ENTS; ++i) idxs.push_back(i);

            auto sm = build_snapshot_for_ids(idxs);
            auto bytes = RiftHandler::Pack(sm);

            // If you have transport_.broadcast, use it; else per-conn.
            transport_.send_snapshot_broadcast(bytes);  // coalesced
            return;
        }

        // Per-client AOI filtering
        for (auto& [c, s] : sessions_) {
            (void)c;
            if (!s.joined || !s.player.valid()) continue;

            RF::Transform pt{};
            if (!state_.get_transform(s.player, pt)) continue;

            const F3 center = pos_from_transform_(pt);
            const float r2 = RFK::AOI_RADIUS_M * RFK::AOI_RADIUS_M;

            struct Cand { float d2; uint64_t id; size_t idx; };
            std::vector<Cand> cands;
            cands.reserve(std::min<size_t>(updates.size(), RFK::AOI_MAX_ENTS * 4));

            for (size_t i = 0; i < updates.size(); ++i) {
                const auto& tfm = std::get<1>(updates[i]);
                const auto& id = std::get<0>(updates[i]);

                const F3 p = pos_from_transform_(tfm);
                const float dx = p.x - center.x;
                const float dy = p.y - center.y;
                const float dz = p.z - center.z;
                const float d2 = dx * dx + dy * dy + dz * dz;

                if (d2 <= r2) {
                    cands.push_back({ d2, id_u64_(id), i });
                }
            }

            std::sort(cands.begin(), cands.end(),
                [](const Cand& a, const Cand& b) {
                    if (a.d2 < b.d2) return true;
                    if (a.d2 > b.d2) return false;
                    return a.id < b.id;
                });

            std::vector<size_t> idxs;
            idxs.reserve(std::min<size_t>(cands.size(), RFK::AOI_MAX_ENTS));
            for (size_t k = 0; k < cands.size() && k < RFK::AOI_MAX_ENTS; ++k) idxs.push_back(cands[k].idx);

            auto sm = build_snapshot_for_ids(idxs);
            auto bytes = RiftHandler::Pack(sm);
            transport_.send_snapshot_to(s.conn, bytes);
        }
    }

    // ---------------- sessions ----------------
    RiftSyncServer::Session* RiftSyncServer::find_session_(ConnId c)
    {
        auto it = sessions_.find(c);
        if (it == sessions_.end()) return nullptr;
        return &it->second;
    }

    RiftSyncServer::Session& RiftSyncServer::ensure_session_(ConnId c)
    {
        if (auto* s = find_session_(c)) return *s;
        handle_connect_(c);
        return sessions_.at(c);
    }

    void RiftSyncServer::handle_connect_(ConnId c)
    {
        if (c == 0) return;
        if (sessions_.find(c) != sessions_.end()) return;

        Session s{};
        s.conn = c;
        s.client = ++nextClient_;
        sessions_.emplace(c, s);

        std::cout << "[sync] session+ (conn=" << c << ", client=" << s.client << ")\n";
    }

    void RiftSyncServer::handle_disconnect_(ConnId c)
    {
        if (c == 0) return;
        auto it = sessions_.find(c);
        if (it == sessions_.end()) return;

        it->second.transport_disconnected = true;
        it->second.close_requested = true; // ensure cleanup rail triggers
        std::cout << "[sync] transport disconnect (conn=" << c << ")\n";
    }


    EntityID RiftSyncServer::ensure_player_spawned_(Session& s, std::string_view desiredName)
    {
        if (s.player.valid()) return s.player;

        RF::PlayerCreateParams p{};
        p.owner_id = s.client;
        p.name = desiredName.empty() ? std::string("Player") : std::string(desiredName);
        p.initial_transform = RF::Transform{};
        p.archetype_id = 0;
        p.flags = 0;
        p.team = 0;

        s.player = state_.create_player(p);
        s.joined = s.player.valid();

        std::cout << "[sync] player spawn (client=" << s.client << ", eid=" << s.player.v << ")\n";
        return s.player;
    }

    // ---------------- handlers (C2S) ----------------
    void RiftSyncServer::On(const RiftHandler::C2S::C2S_PingMsg& m)
    {
        RiftHandler::S2C::S2C_Pong out{};
        out.server_tick = (uint32_t)physTick_;
        out.echo_client_seq = (uint32_t)m.client_timestamp_ms; // deterministic echo
        (void)SendMsg_(transport_, active_conn_, out);
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_JoinRequestMsg& m)
    {
        Session& s = ensure_session_(active_conn_);

        // Do not spawn here. Latch join request; physics_step_ will create entity + send JoinSuccess.
        s.join_requested = true;
        s.join_name = std::string(RF::RfhExtract::join_name(m));
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_QuitMsg&)
    {
        Session* s = find_session_(active_conn_);
        if (!s) return;

        // Do not cleanup here. Mark; physics_step_ owns RiftState mutation.
        s->quit_requested = true;
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_MovementInputMsg& m)
    {
        Session& s = ensure_session_(active_conn_);
        if (!s.joined) return;

        float x = 0.0f, y = 0.0f, mag = 0.0f;
        RF::RfhExtract::movement_xy_mag(m, x, y, mag);

        s.move_dir = RF::Vec3{ x, 0.0f, y };
        s.move_mag = mag;
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_TurnIntentMsg& m)
    {
        Session& s = ensure_session_(active_conn_);
        if (!s.joined) return;

        s.yaw_delta = RF::RfhExtract::yaw_delta(m);
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_RiftStepActivationMsg& m)
    {
        Session& s = ensure_session_(active_conn_);
        if (!s.joined || !s.player.valid() || !gamesim_) return;

        GameSim::UseAbilityIntent in{};
        in.caster = s.player;
        in.ability = extract_ability_id_(m);
        in.weaponClass = extract_weapon_class_(m);
        in.aimDir = extract_aim_dir_(m);
        in.aimPoint = extract_aim_point_(m);

        gamesim_->enqueue(s.client, GameSim::Intent{ in });
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_BasicAttackIntentMsg& m)
    {
        Session& s = ensure_session_(active_conn_);
        if (!s.joined || !s.player.valid() || !gamesim_) return;

        GameSim::UseAbilityIntent in{};
        in.caster = s.player;
        in.ability = extract_ability_id_(m);
        in.weaponClass = extract_weapon_class_(m);
        in.aimDir = extract_aim_dir_(m);
        in.aimPoint = extract_aim_point_(m);

        gamesim_->enqueue(s.client, GameSim::Intent{ in });
    }

    void RiftSyncServer::On(const RiftHandler::C2S::C2S_UseAbilityMsg& m)
    {
        Session& s = ensure_session_(active_conn_);
        if (!s.joined || !s.player.valid() || !gamesim_) return;

        GameSim::UseAbilityIntent in{};
        in.caster = s.player;
        in.ability = extract_ability_id_(m);
        in.weaponClass = extract_weapon_class_(m);
        in.aimDir = extract_aim_dir_(m);
        in.aimPoint = extract_aim_point_(m);

        gamesim_->enqueue(s.client, GameSim::Intent{ in });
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

    // ---------------- diagnostics (optional hard rails) ----------------
    void RiftSyncServer::OnUnhandled(std::uint16_t kind, std::uint16_t version, std::uint32_t length)
    {
        std::cout << "[sync] unhandled kind=" << kind << " ver=" << version << " len=" << length << "\n";
    }

    void RiftSyncServer::OnUnknown(std::uint16_t kind, std::uint16_t version, std::uint32_t length)
    {
        std::cout << "[sync] unknown kind=" << kind << " ver=" << version << " len=" << length << "\n";
    }

    void RiftSyncServer::OnBadPacket(std::uint16_t kind)
    {
        std::cout << "[sync] bad packet kind=" << kind << " (conn=" << active_conn_ << ")\n";
        // Deterministic option: mark disconnect_requested and let physics_step_ cleanup.
        if (auto* s = find_session_(active_conn_)) s->close_requested = true;
    }

} // namespace RF
