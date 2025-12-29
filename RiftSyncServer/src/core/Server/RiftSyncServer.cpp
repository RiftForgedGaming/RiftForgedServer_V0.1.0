
// ============================================================================
// File: RiftSyncServer/src/RiftSyncServer.cpp
// Canonical axis contract: Left-Handed, Y-up
//   - X/Z = ground plane, Y = up (height)
//   - yaw rotates about +Y
//   - movement normalized/rotated in X/Z only
//   - snap-to-ground casts along Y
//   - snapshots transmit (x,y,z) as-is (Y-up)
// ============================================================================

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include "include/RiftSyncServer/RiftSyncServer.hpp"

// IMPORTANT: bring in server S2C pack shims (ToKind<Msg> + PackBody(...) for S2C)
#include "include/net/server_shims.hpp"

// Default world boot (Bullet + terrain)
#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp" // MakeBulletPhysics()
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

			void add(uint32_t v)
			{
				us[head] = v;
				head = (head + 1) % N;
				if (count < N) ++count;
			}

			struct Stats {
				uint32_t p50 = 0, p90 = 0, p99 = 0, mx = 0;
				size_t n = 0;
			};

			Stats stats() const
			{
				Stats s{};
				s.n = count;
				if (count == 0) return s;

				std::vector<uint32_t> tmp;
				tmp.reserve(count);

				const size_t start = (head + N - count) % N;
				for (size_t i = 0; i < count; ++i) {
					tmp.push_back(us[(start + i) % N]);
				}

				std::sort(tmp.begin(), tmp.end());
				s.mx = tmp.back();

				auto pick = [&](double q) -> uint32_t {
					const double r = q * double(tmp.size() - 1);
					const long long k = (long long)std::llround(r);
					const long long kk = std::clamp<long long>(k, 0LL, (long long)tmp.size() - 1);
					return tmp[(size_t)kk];
					};

				s.p50 = pick(0.50);
				s.p90 = pick(0.90);
				s.p99 = pick(0.99);
				return s;
			}
		};

		struct ScopedPerf {
			PerfRing& r;
			uint64_t t0;
			explicit ScopedPerf(PerfRing& rr) : r(rr), t0(NowMicros_()) {}
			~ScopedPerf()
			{
				const uint64_t t1 = NowMicros_();
				const uint64_t du = (t1 >= t0) ? (t1 - t0) : 0;
				r.add((uint32_t)std::min<uint64_t>(du, (uint64_t)std::numeric_limits<uint32_t>::max()));
			}
		};

		static void PrintPerfOncePerSec_(uint64_t now_us, uint64_t& last_us,
			const char* tag, const PerfRing& r)
		{
			if (now_us - last_us < 1'000'000) return;
			last_us = now_us;
			const auto s = r.stats();
			std::printf("[perf] %s_us n=%zu p50=%u p90=%u p99=%u max=%u\n",
				tag, s.n, s.p50, s.p90, s.p99, s.mx);
		}

		static PerfRing g_perf_outer_work;
		static PerfRing g_perf_packets;
		static PerfRing g_perf_phys_step;
		static PerfRing g_perf_snap_buildsend;
	}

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
			if constexpr (requires { t.px; t.py; t.pz; }) {
				return { f32_(t.px), f32_(t.py), f32_(t.pz) };
			}
			else if constexpr (requires { t.pos; }) return as_f3_(t.pos);
			else if constexpr (requires { t.position; }) return as_f3_(t.position);
			else if constexpr (requires { t.p; }) return as_f3_(t.p);
			else if constexpr (requires { t.translation; }) return as_f3_(t.translation);
			else return { 0,0,0 };
		}

		// Y-up yaw quaternion (axis = +Y). LH/CM usage is external; this is a canonical math identity.
		static inline F4 quat_from_yaw_y_up_(float yawRad) {
			const float h = 0.5f * yawRad;
			return { 0.0f, std::sinf(h), 0.0f, std::cosf(h) };
		}

		template<class Tfm>
		static F4 rot_from_transform_(const Tfm& t) {
			if constexpr (requires { t.yaw; }) {
				return quat_from_yaw_y_up_(f32_(t.yaw));
			}
			else if constexpr (requires { t.rot; }) return as_f4_(t.rot);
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

		template<class DstId, class SrcId>
		static inline void assign_wire_id_(DstId& dst, const SrcId& src) {
			const uint64_t v = id_u64_(src);
			if constexpr (requires { dst.v; }) {
				using V = std::decay_t<decltype(dst.v)>;
				dst.v = static_cast<V>(v);
			}
			else {
				dst = static_cast<DstId>(v);
			}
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

		static bool TransportSend_(RiftNetTransport& t,
			RiftNetTransport::ConnId c,
			const std::vector<std::uint8_t>& bytes)
		{
			return t.send(c, bytes);
		}

		static bool TransportSendFast_(RiftNetTransport& t,
			RiftNetTransport::ConnId c,
			const std::vector<std::uint8_t>& bytes)
		{
			return t.send_fast(c, bytes);
		}

		static bool TransportBroadcastFast_(RiftNetTransport& t,
			const std::vector<std::uint8_t>& bytes)
		{
			return t.broadcast_fast(bytes);
		}

		static void WireProbe_S2C(const uint8_t* data, size_t pktLen, const char* tag) {
			RiftHandler::Wire::Header hdr{};
			const uint8_t* body = nullptr;
			size_t bodyLen = 0;
			size_t consumed = 0;

			const bool ok = RiftHandler::Wire::ReadEnvelope(data, pktLen, hdr, body, bodyLen, consumed);
			if (!ok) {
				std::printf("[WIRE][%s] NOT ENVELOPE pktLen=%zu\n", tag, pktLen);
				return;
			}

			const size_t headerBytes = (pktLen >= bodyLen) ? (pktLen - bodyLen) : 0;

			std::printf("[WIRE][%s] kind=%u ver=%u bodyLen=%zu headerBytes=%zu consumed=%zu pktLen=%zu\n",
				tag, (unsigned)hdr.kind, (unsigned)hdr.version, bodyLen, headerBytes, consumed, pktLen);

			if ((size_t)hdr.length != bodyLen) {
				std::printf("[WIRE][%s] WARNING: hdr.length=%u != bodyLen=%zu\n",
					tag, (unsigned)hdr.length, bodyLen);
			}
			if (consumed != pktLen) {
				std::printf("[WIRE][%s] WARNING: ReadEnvelope consumed=%zu but pktLen=%zu\n", tag, consumed, pktLen);
			}
		}

		static inline void CountTx_(bool ok, size_t bytes)
		{
			if (!ok) return;
			g_tx_frames.fetch_add(1, std::memory_order_relaxed);
			g_tx_bytes.fetch_add(bytes, std::memory_order_relaxed);
		}

		template<class Msg>
		static bool SendMsg_(RiftNetTransport& t, RiftNetTransport::ConnId c, const Msg& m) {
			const auto bytes = RiftHandler::Pack(m);

			static std::atomic<int> once_join{ 1 };
			static std::atomic<int> once_np{ 1 };
			static std::atomic<int> once_pong{ 1 };
			static std::atomic<int> once_other{ 1 };

			if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_JoinSuccess>) {
				if (once_join.exchange(0, std::memory_order_relaxed) == 1) {
					WireProbe_S2C(bytes.data(), bytes.size(), "s2c_join_success");
				}
			}
			else if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_NameplateUpdate>) {
				if (once_np.exchange(0, std::memory_order_relaxed) == 1) {
					WireProbe_S2C(bytes.data(), bytes.size(), "s2c_nameplate");
				}
			}
			else if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_Pong>) {
				if (once_pong.exchange(0, std::memory_order_relaxed) == 1) {
					WireProbe_S2C(bytes.data(), bytes.size(), "s2c_pong");
				}
			}
			else {
				if (once_other.exchange(0, std::memory_order_relaxed) == 1) {
					WireProbe_S2C(bytes.data(), bytes.size(), "s2c_other");
				}
			}

			const bool ok = TransportSend_(t, c, bytes);
			CountTx_(ok, bytes.size());

			if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_JoinSuccess>) g_tx_join_success.fetch_add(ok ? 1 : 0, std::memory_order_relaxed);
			if constexpr (std::is_same_v<Msg, RiftHandler::S2C::S2C_NameplateUpdate>) g_tx_nameplate.fetch_add(ok ? 1 : 0, std::memory_order_relaxed);

			if (!ok) {
				std::cout << "[tx] FAIL conn=" << c << " bytes=" << bytes.size() << "\n";
			}
			return ok;
		}

		static void DebugDumpRfhHeaderOncePerSec_(const char* tag, const std::vector<uint8_t>& bytes)
		{
			static uint64_t last_us = 0;
			const uint64_t now_us = NowMicros_();
			if (now_us - last_us < 1'000'000) return;
			last_us = now_us;

			if (bytes.size() < RiftHandler::Wire::kHeaderBytes) {
				std::cout << "[" << tag << "] too small: " << bytes.size() << "\n";
				return;
			}

			RiftHandler::Wire::Header h{};
			size_t off = 0;
			if (!RiftHandler::Wire::UnpackHeader(bytes.data(), off, bytes.size(), h)) {
				std::cout << "[" << tag << "] UnpackHeader FAIL bytes=" << bytes.size() << "\n";
				return;
			}

			std::cout << "[" << tag << "] kind=" << h.kind
				<< " ver=" << h.version
				<< " len=" << h.length
				<< " total=" << bytes.size()
				<< "\n";
		}
	}

	// -----------------------------
	// Default world boot helpers
	// -----------------------------

	static void PrintFolderListing_(const char* label, const std::string& folder)
	{
		namespace fs = std::filesystem;
		std::error_code ec;

		std::printf("[world] %s: %s\n", label, folder.c_str());
		std::printf("        exists=%d is_dir=%d\n",
			fs::exists(folder, ec) ? 1 : 0,
			fs::is_directory(folder, ec) ? 1 : 0);

		if (!fs::is_directory(folder, ec)) return;

		int shown = 0;
		for (auto& e : fs::directory_iterator(folder, ec)) {
			if (ec) break;
			if (!e.is_regular_file(ec)) continue;
			const auto p = e.path();
			const auto name = p.filename().string();

			if (name.rfind("hm_", 0) == 0 && p.extension().string() == ".raw") {
				std::printf("        file: %s (%lld bytes)\n",
					name.c_str(),
					(long long)fs::file_size(p, ec));
				if (++shown >= 16) break;
			}
		}
		if (shown == 0) std::printf("        (no hm_*.raw files found)\n");
	}

	std::string RiftSyncServer::resolve_terrain_folder_()
	{
		namespace fs = std::filesystem;
		std::error_code ec;

		const fs::path cwd = fs::current_path();
		fs::path p0 = cwd / "data" / "terrain";
		if (fs::is_directory(p0, ec)) return p0.string();

#ifdef _WIN32
		char buf[MAX_PATH]{};
		const DWORD n = ::GetModuleFileNameA(nullptr, buf, (DWORD)sizeof(buf));
		if (n > 0 && n < sizeof(buf)) {
			fs::path exePath(buf);
			fs::path exeDir = exePath.parent_path();

			fs::path p1 = exeDir / "data" / "terrain";
			if (fs::is_directory(p1, ec)) return p1.string();

			fs::path p2 = exeDir / ".." / "data" / "terrain";
			if (fs::is_directory(p2, ec)) return fs::weakly_canonical(p2, ec).string();

			fs::path p3 = exeDir / ".." / ".." / "data" / "terrain";
			if (fs::is_directory(p3, ec)) return fs::weakly_canonical(p3, ec).string();
		}
#endif
		return std::string(".\\data\\terrain");
	}

	static std::unique_ptr<RiftPhys::IRiftPhysics> CreateBulletPhysics_()
	{
		return RiftPhys::MakeBulletPhysics();
	}

	static void ShutdownWorld_(RF::World::RiftWorld& w)
	{
		w.shutdown();
	}

	bool RiftSyncServer::boot_world_default_()
	{
		phys_ = CreateBulletPhysics_();
		if (!phys_) {
			std::cerr << "[world] MakeBulletPhysics returned null\n";
			return false;
		}
		phys_->init();

		terrain_ = std::make_unique<::rterrain_bullet::RiftTerrain>();

		::rterrain_bullet::TerrainConfig tcfg{};
		const std::string folder = resolve_terrain_folder_();
		tcfg.folder = folder;

		std::printf("[world] cwd=%s\n", std::filesystem::current_path().string().c_str());
		PrintFolderListing_("terrain folder (chosen)", folder);

		if (!terrain_->init(tcfg)) {
			std::cerr << "[world] terrain init FAILED (folder=" << folder << ")\n";
			return false;
		}

		{
			std::vector<::rterrain_bullet::TileKey> tiles;
			const bool ok = terrain_->discover_tiles(tiles);
			std::printf("[world] discover_tiles ok=%d tiles=%zu\n", ok ? 1 : 0, tiles.size());
			if (!ok || tiles.empty()) {
				std::cerr << "[world] No terrain tiles discovered.\n";
				return false;
			}
		}

		RF::World::Config wcfg{};
		wcfg.chunkActivateRadiusM = 256.0f;
		wcfg.chunkDeactivateRadiusM = 320.0f;
		wcfg.enableHysteresis = true;

		if (!world_.init(wcfg, *phys_, *terrain_)) {
			std::cerr << "[world] world init FAILED\n";
			return false;
		}

		// Pre-warm: activate around spawn (Y-up)
		world_.set_interest_world_points({ RF::Vec3{ cfg_.spawn_x, cfg_.spawn_y, cfg_.spawn_z } });
		step_world_(world_, 0.0f);

		std::cout << "[world] boot OK (default Bullet + terrain)\n";
		return true;
	}

	RiftSyncServer::~RiftSyncServer()
	{
		ShutdownWorld_(world_);

		if (terrain_) {
			terrain_->shutdown();
			terrain_.reset();
		}

		if (phys_) {
			phys_->shutdown();
			phys_.reset();
		}
	}

	// -----------------------------
	// Generic helpers
	// -----------------------------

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

	template <class M>
	RF::AbilityID RiftSyncServer::extract_ability_id_(const M& m)
	{	
		if constexpr (requires { m.ability; }) return (RF::AbilityID)m.ability;
		else if constexpr (requires { m.abilityId; }) return (RF::AbilityID)m.abilityId;
		else if constexpr (requires { m.ability_id; }) return (RF::AbilityID)m.ability_id;
		else if constexpr (requires { m.id; }) return (RF::AbilityID)m.id;
		else if constexpr (requires { m.intent; }) return (RF::AbilityID)m.intent;
		else return 0;
	}


	template <class M>
	std::string RiftSyncServer::extract_weapon_class_(const M& m)
	{
		if constexpr (requires { m.weaponClass; }) return std::string(m.weaponClass);
		else if constexpr (requires { m.weapon_class; }) return std::string(m.weapon_class);
		else return "All";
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
	
	void RiftSyncServer::setup_ability_hooks_(RiftAbilities::Hooks& hooks) {
		hooks.get_actor_pos = [&](EntityID eid) {
			RF::Transform tf;
			// Cast double to float for the Vec3 return
			return state_.get_transform(eid, tf) ? RF::Vec3{ (float)tf.px, (float)tf.py, (float)tf.pz } : RF::Vec3{ 0,0,0 };
			};

		hooks.get_actor_forward = [&](EntityID eid) {
			RF::Transform tf;
			if (!state_.get_transform(eid, tf)) return RF::Vec3{ 0,0,1 };
			return RF::Vec3{ -std::sinf((float)tf.yaw), 0.0f, std::cosf((float)tf.yaw) };
			};

		hooks.capsule_sweep = [&](EntityID self, const RF::Vec3& from, const RF::Vec3& to, float r, float hh, uint32_t mask) {
			RF::World::CapsuleSweepDesc ds{ from, to, r, hh, 0.02f, self, mask };
			RF::World::Hit out;
			RiftAbilities::CapsuleSweepHit result{};
			if (world_.CapsuleSweepWorld(ds, out)) {
				result.hit = true;
				result.fraction = out.fraction;
				result.hitPoint = out.pointW;
				// Resolve backend physics ID to ECS EntityID
				auto resolved = world_.TryResolveEntity(out.phys);
				result.hitEid = resolved.value_or(RF::kInvalidEID);
			}
			return result;
			};

		hooks.raycast = [&](EntityID self, const RF::Vec3& from, const RF::Vec3& to, uint32_t mask) {
			RF::World::RayDesc rd{ from, to, self, mask };
			RF::World::Hit out;
			RiftAbilities::RaycastHit result{};
			if (world_.RaycastWorld(rd, out)) {
				result.hit = true;
				result.hitPoint = out.pointW;
				auto resolved = world_.TryResolveEntity(out.phys);
				result.hitEid = resolved.value_or(RF::kInvalidEID);
			}
			return result;
			};

		hooks.set_entity_transform = [&](EntityID eid, const RF::Transform& newTf) {
			state_.set_transform(eid, newTf);
			RF::PhysicsBullet::Pose bPose;
			bPose.px = (float)(newTf.px - world_.originW().x);
			bPose.py = (float)newTf.py;
			bPose.pz = (float)(newTf.pz - world_.originW().z);
			bPose.yaw = (float)newTf.yaw;
			RF::PhysicsBullet::SetPoseKinematic(*phys_, eid, bPose);
			};
	}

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
			if (!boot_world_default_()) {
				std::cerr << "[sync] default world boot FAILED\n";
				return false;
			}
		}

		if (!transport_.init(cfg_.listen_port)) {
			std::cerr << "[sync] transport.init failed\n";
			return false;
		}

		// --- AUTHORITATIVE SETUP ---
		// 1. Register Native Handlers (Riftstep)
		RiftAbilitiesRuntime::NativeRegistry	(nativeRegistry_);

		// 2. Prepare content with Authoritative Hooks
		RF::GameSim::Content authoritative_content = sim_content;
		setup_ability_hooks_(authoritative_content.hooks);
		authoritative_content.natives = &nativeRegistry_;

		// 3. Emplace Sim
		gamesim_.emplace(state_, world_, authoritative_content, sim_cfg);

		std::cout << "[sync] init OK (Native Handlers Registered)\n";
		return true;
	}

	void RiftSyncServer::sync_ecs_to_physics_() {
		const RF::Vec3 origin = world_.originW();
		state_.for_each_entity([&](RF::EntityID id) {
			// Only sync if the ECS state has changed (movement intents/teleports)
			// or if the entity is managed kinematically.
			RF::Transform tf;
			if (state_.get_transform(id, tf)) {
				RF::PhysicsBullet::Pose bPose;
				bPose.px = (float)(tf.px - origin.x);
				bPose.py = (float)(tf.py - origin.y);
				bPose.pz = (float)(tf.pz - origin.z);
				bPose.yaw = (float)tf.yaw;

				// This is the critical authoritative injection point
				RF::PhysicsBullet::SetPoseKinematic(*phys_, id, bPose);
			}
			});
	}
	// ---------------------------------------
	// Snap-to-ground: Y-up (casts along Y)
	// ---------------------------------------
	static bool SnapToGroundY_World_(RF::World::RiftWorld& world,
		RF::Transform& tfLocal,
		float up, float down,
		std::uint32_t mask = 0u)
	{
		const RF::Vec3 originW = world.originW();
		const RF::Vec3 pW = RF::VAdd(RF::Vec3{ (float)tfLocal.px, (float)tfLocal.py, (float)tfLocal.pz }, originW);

		RF::World::RayDesc rd{};
		rd.fromW = RF::Vec3{ pW.x, pW.y + up, pW.z };
		rd.toW = RF::Vec3{ pW.x, pW.y - down, pW.z };
		rd.ignore = RF::kInvalidEID;
		rd.mask = mask;

		RF::World::Hit hit{};
		if (!world.RaycastWorld(rd, hit)) return false;
		if (hit.kind != RF::World::HitKind::Terrain) return false;

		tfLocal.py = (float)(hit.pointW.y - originW.y);
		return true;
	}

	void RiftSyncServer::run(std::stop_token st)
	{
		const float dt_fixed = (float)(1.0 / cfg_.phys_hz);

		uint64_t last_us = NowMicros_();
		uint64_t phys_accum_us = 0;

		uint64_t next_outer_us = last_us;

		uint64_t last_tx_dump_us = 0;
		uint64_t lp0 = 0, lp1 = 0, lp2 = 0, lp3 = 0;

		while (!st.stop_requested()) {

			next_outer_us += cfg_.outer_dt_us;
			SleepUntilMicros_(next_outer_us, st);

			ScopedPerf outer_work(g_perf_outer_work);

			const uint64_t now_us = NowMicros_();
			const uint64_t delta_us = now_us - last_us;
			last_us = now_us;

			if (now_us - last_tx_dump_us >= 1'000'000) {
				last_tx_dump_us = now_us;
				std::cout << "[tx] frames=" << g_tx_frames.load(std::memory_order_relaxed)
					<< " bytes=" << g_tx_bytes.load(std::memory_order_relaxed)
					<< " join_ok=" << g_tx_join_success.load(std::memory_order_relaxed)
					<< " nameplate=" << g_tx_nameplate.load(std::memory_order_relaxed)
					<< " snaps=" << g_tx_snapshot.load(std::memory_order_relaxed)
					<< " transport_frames=" << transport_.frames_sent()
					<< " transport_bytes=" << transport_.bytes_sent()
					<< "\n";
			}

			{
				ScopedPerf sp(g_perf_packets);
				process_conn_events_();
				process_packets_();
			}

			phys_accum_us += delta_us;

			int steps = 0;
			while (phys_accum_us >= cfg_.phys_step_us && steps < cfg_.phys_max_catchup) {
				phys_accum_us -= cfg_.phys_step_us;
				++steps;

				++physTick_;

				{
					ScopedPerf sp(g_perf_phys_step);
					physics_step_(dt_fixed);
				}

				maybe_send_snapshots_(physTick_);
			}

			if (steps == cfg_.phys_max_catchup) {
				phys_accum_us = 0;
			}

			PrintPerfOncePerSec_(now_us, lp0, "outer_work", g_perf_outer_work);
			PrintPerfOncePerSec_(now_us, lp1, "packets", g_perf_packets);
			PrintPerfOncePerSec_(now_us, lp2, "phys", g_perf_phys_step);
			PrintPerfOncePerSec_(now_us, lp3, "snap_buildsend", g_perf_snap_buildsend);
		}
	}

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
		std::cout << "    bytes[0.." << (m ? (m - 1) : 0) << "] = ";
		for (size_t i = 0; i < m; ++i) {
			static const char* hexd = "0123456789ABCDEF";
			const uint8_t b = d[i];
			std::cout << hexd[b >> 4] << hexd[b & 0xF] << ' ';
		}
		std::cout << "\n";
	}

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
					std::cout << "    NOTE: found plausible RFH envelope at offset=" << *off << "\n";
				}
				else {
					std::cout << "    NOTE: no plausible RFH envelope found in first 64 bytes\n";
				}
				continue;
			}

			if (!RiftHandler::Wire::IsSupportedVersion(h.version) ||
				!RiftHandler::Wire::IsKnownKind(h.kind)) {
				continue;
			}

			const bool ok = RiftServerDispatch::DispatchAll(*this, p.bytes.data(), p.bytes.size());
			(void)ok;
		}

		active_conn_ = 0;
	}

	void RiftSyncServer::sync_physics_to_ecs_(float dt) {
		const RF::Vec3 origin = world_.originW();

		state_.for_each_entity([&](RF::EntityID id) {
			RF::PhysicsBullet::Pose bPose;
			// Use the bridge to query the Bullet backend owned by the server
			if (RF::PhysicsBullet::GetPose(*phys_, id, bPose)) {
				RF::Transform tf;
				state_.get_transform(id, tf);

				// Re-center from physics local space back to world coords
				tf.px = (float)(bPose.px + origin.x);
				tf.py = (float)(bPose.py + origin.y);
				tf.pz = (float)(bPose.pz + origin.z);
				tf.yaw = bPose.yaw;

				state_.set_transform(id, tf); // This flags 'Dirty' for the snapshot
			}
			});
	}

	void RiftSyncServer::physics_step_(float dt_fixed)
	{
		// 1. UPDATE SPATIAL INTEREST (Terrain Streaming)
		{
			std::vector<RF::Vec3> interestW;
			const RF::Vec3 originW = world_.originW();
			for (auto& [c, s] : sessions_) {
				if (s.join_requested && !s.joined) {
					interestW.push_back({ cfg_.spawn_x, cfg_.spawn_y, cfg_.spawn_z });
					continue;
				}
				if (!s.joined || !s.player.valid()) continue;
				RF::Transform t{};
				if (state_.get_transform(s.player, t)) {
					interestW.push_back(RF::VAdd(RF::Vec3{ (float)t.px, (float)t.py, (float)t.pz }, originW));
				}
			}
			world_.set_interest_world_points(interestW);
		}

		// 2. FORCE BARRIER & LIFECYCLE
		world_.tick(0.0f); // Ensure terrain collision is active
		apply_session_lifecycle_();
		post_physics_spawn_snap_();

		// 3. AUTHORITATIVE LOGIC
		state_.for_each_entity([&](RF::EntityID id) {
			auto* stats = state_.ecs().get<RF::ECS::StatsComponent>(id);
			auto* combat = state_.get_combat_mut(id);
			if (stats && combat && stats->isAlive) {
				RF::Combat::CombatLogic::Tick(dt_fixed, combatCfg_, *stats, *combat);
			}
			});

		if (gamesim_) {
			gamesim_->tick((RF::Tick)physTick_, dt_fixed);
		}

		// 4. INTENTS & RESOLUTION
		apply_movement_intents_(dt_fixed);
		step_world_(world_, dt_fixed);

		// 5. HANDSHAKE: Bullet -> ECS
		sync_physics_to_ecs_(dt_fixed);

		state_.tick(dt_fixed);
		state_.flush_destruction_queue();
	}

	// ------------------------------------------------------------
	// Movement (LH, Y-up):
	//   - movement dir uses x/z, y must remain 0
	//   - yaw rotates about +Y
	//   - apply translation in X/Z only
	// ------------------------------------------------------------
	void RiftSyncServer::apply_movement_intents_(float dt_fixed)
	{
		const float speed = cfg_.move_speed_mps;
		const uint64_t now_us = NowMicros_();
		const uint64_t timeout_us = (uint64_t)cfg_.input_timeout_ms * 1000ull;

		for (auto& [c, s] : sessions_) {
			(void)c;
			if (!s.joined || !s.player.valid()) continue;

			if (timeout_us > 0 && s.last_move_rx_us != 0) {
				if (now_us - s.last_move_rx_us > timeout_us) {
					s.move_mag = 0.0f;
					s.move_dir = RF::Vec3{ 0,0,0 };
				}
			}

			RF::Transform tf{};
			if (!state_.get_transform(s.player, tf)) continue;

			// Apply yaw delta (about +Y)
			tf.yaw += s.yaw_delta;
			s.yaw_delta = 0.0f;

			RF::Vec3 d = s.move_dir;
			const float mag = std::clamp(s.move_mag, 0.0f, 1.0f);

			// Normalize in X/Z only
			const float len2 = d.x * d.x + d.z * d.z;
			if (len2 > 1e-6f && mag > 1e-6f) {
				const float invLen = 1.0f / std::sqrt(len2);
				d.x *= invLen;
				d.z *= invLen;

				// Rotate around +Y in X/Z plane.
				const float sy = std::sinf((float)tf.yaw);
				const float cy = std::cosf((float)tf.yaw);

				// Standard Y-axis rotation on (x,z):
				// x' =  x*cos - z*sin
				// z' =  x*sin + z*cos
				const float rx = d.x * cy - d.z * sy;
				const float rz = d.x * sy + d.z * cy;

				tf.px += (float)(rx * (speed * mag) * dt_fixed);
				tf.pz += (float)(rz * (speed * mag) * dt_fixed);

				state_.set_transform(s.player, tf);
			}
		}
	}

	void RiftSyncServer::post_physics_spawn_snap_()
	{
		if (!cfg_.snap_spawn_to_ground) return;

		for (auto& [c, s] : sessions_) {
			(void)c;
			if (!s.joined || !s.player.valid() || !s.spawn_needs_snap) continue;

			RF::Transform tf{};
			if (!state_.get_transform(s.player, tf)) {
				s.spawn_needs_snap = false;
				continue;
			}

			if (SnapToGroundY_World_(world_, tf, cfg_.snap_ray_up, cfg_.snap_ray_down, 0u)) {
				state_.set_transform(s.player, tf);
			}
			else {
				static std::atomic<int> once{ 1 };
				if (once.exchange(0, std::memory_order_relaxed) == 1) {
					const RF::Vec3 originW = world_.originW();
					const RF::Vec3 pW = RF::VAdd(RF::Vec3{ (float)tf.px, (float)tf.py, (float)tf.pz }, originW);
					std::printf("[spawn_snap] MISS pLocal=(%.3f,%.3f,%.3f) pW=(%.3f,%.3f,%.3f) up=%.3f down=%.3f\n",
						(double)tf.px, (double)tf.py, (double)tf.pz,
						(double)pW.x, (double)pW.y, (double)pW.z,
						(double)cfg_.snap_ray_up, (double)cfg_.snap_ray_down);
				}
			}

			s.spawn_needs_snap = false;
		}
	}

	void RiftSyncServer::apply_session_lifecycle_() {
		std::vector<ConnId> toErase;
		for (auto& [c, s] : sessions_) {
			if (s.close_requested || s.quit_requested) {
				if (s.client) state_.cleanup_owner(s.client);
				s.player = RF::kInvalidEID; // Use the constant
				s.joined = false;
				if (s.transport_disconnected) toErase.push_back(s.conn);
				continue;
			}

			if (s.join_requested && !s.joined) {
				const std::string_view nm = s.join_name.empty() ? "Player" : s.join_name;
				ensure_player_spawned_(s, nm);

				RiftHandler::S2C::S2C_JoinSuccess out{};
				s.joined = s.player.valid();
				// Use assign_wire_id_ or explicit .v
				assign_wire_id_(out.player_entity_id, s.player);

				out.tick_hz = (uint16_t)std::clamp((int)std::lround(cfg_.phys_hz), 1, 65535);
				out.proto_version = RiftHandler::Wire::kVersion;
				SendMsg_(transport_, s.conn, out);

				RiftHandler::S2C::S2C_NameplateUpdate np{};
				assign_wire_id_(np.entity_id, s.player);
				np.name = s.join_name.empty() ? std::string("Player") : s.join_name;
				np.flags = 0;
				SendMsg_(transport_, s.conn, np);

				s.join_requested = false;
			}
		}
		for (ConnId c2 : toErase) sessions_.erase(c2);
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

		ScopedPerf sp(g_perf_snap_buildsend);
		build_and_send_snapshots_(physTick);
	}

	void RiftSyncServer::build_and_send_snapshots_(uint64_t physTick) {
		RiftHandler::S2C::S2C_Snapshot sm{};
		sm.server_tick = (uint32_t)physTick;

		state_.for_each_entity([&](RF::EntityID id) {
			RF::Transform tf{};
			if (!state_.get_transform(id, tf)) return;

			RiftHandler::S2C::EntityState e{};

			// FIX C2679: Assign struct-to-struct or use the internal .v member
			// Both are RF::EntityID in your provided headers.
			e.id = id;

			// Quantize position to millimeters
			e.pos.x = qpos_mm_((float)tf.px);
			e.pos.y = qpos_mm_((float)tf.py);
			e.pos.z = qpos_mm_((float)tf.pz);

			// Quantize rotation
			const F4 q = rot_from_transform_(tf);
			e.rot.x = qquat_s16_(q.x);
			e.rot.y = qquat_s16_(q.y);
			e.rot.z = qquat_s16_(q.z);
			e.rot.w = qquat_s16_(q.w);

			auto* stats = state_.ecs().get<RF::ECS::StatsComponent>(id);
			if (stats) {
				e.current_health = cur_health_u16_(*stats);
				e.max_health = max_health_u16_(*stats);
				e.current_will = cur_will_u16_(*stats);
				e.max_will = max_will_u16_(*stats);
			}

			sm.entity_states.push_back(e);
			});

		if (sm.entity_states.empty()) return;

		auto bytes = RiftHandler::Pack(sm);
		transport_.broadcast_fast(bytes);
	}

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
		it->second.close_requested = true;
		std::cout << "[sync] transport disconnect (conn=" << c << ")\n";
	}

	EntityID RiftSyncServer::ensure_player_spawned_(Session& s, std::string_view desiredName)
	{
		if (s.player.valid()) return s.player;

		RF::PlayerCreateParams p{};
		p.owner_id = s.client;
		p.name = desiredName.empty() ? std::string("Player") : std::string(desiredName);

		RF::Transform t{};
		t.px = cfg_.spawn_x;
		t.py = cfg_.spawn_y; // height
		t.pz = cfg_.spawn_z;
		t.yaw = cfg_.spawn_yaw;
		p.initial_transform = t;

		p.archetype_id = 0;
		p.flags = 0;
		p.team = 0;

		s.player = state_.create_player(p);
		s.joined = s.player.valid();

		s.spawn_needs_snap = s.joined && cfg_.snap_spawn_to_ground;

		std::cout << "[sync] player spawn (client=" << s.client
			<< ", eid=" << s.player.v
			<< ", pos=(" << (double)t.px << "," << (double)t.py << "," << (double)t.pz << "))\n";

		return s.player;
	}

	void RiftSyncServer::On(const RiftHandler::C2S::C2S_PingMsg& m)
	{
		RiftHandler::S2C::S2C_Pong out{};
		out.server_tick = (uint32_t)physTick_;
		out.echo_client_seq = (uint32_t)m.client_timestamp_ms;
		(void)SendMsg_(transport_, active_conn_, out);
	}

	void RiftSyncServer::On(const RiftHandler::C2S::C2S_JoinRequestMsg& m)
	{
		Session& s = ensure_session_(active_conn_);
		s.join_requested = true;
		s.join_name = std::string(RF::RfhExtract::join_name(m));
	}

	void RiftSyncServer::On(const RiftHandler::C2S::C2S_QuitMsg&)
	{
		Session* s = find_session_(active_conn_);
		if (!s) return;
		s->quit_requested = true;
	}

	void RiftSyncServer::On(const RiftHandler::C2S::C2S_MovementInputMsg& m)
	{
		Session& s = ensure_session_(active_conn_);
		if (!s.joined) return;

		float x = 0.0f, y = 0.0f, mag = 0.0f;
		RF::RfhExtract::movement_xy_mag(m, x, y, mag);

		const float derived = std::sqrt(x * x + y * y);
		if (mag <= 1e-6f && derived > 1e-6f)
			mag = std::clamp(derived, 0.0f, 1.0f);

		// IMPORTANT: legacy extractor returns "xy" intent.
		// In Y-up server canonical, we interpret that as X/Z planar input.
		// That keeps the wire stable while the sim is Y-up.
		s.move_dir = RF::Vec3{ x, 0.0f, y }; // x->x, y->z, height=0
		s.move_mag = std::clamp(mag, 0.0f, 1.0f);

		s.last_move_rx_us = NowMicros_();
	}

	void RiftSyncServer::On(const RiftHandler::C2S::C2S_TurnIntentMsg& m)
	{
		Session& s = ensure_session_(active_conn_);
		if (!s.joined) return;

		s.yaw_delta = RF::RfhExtract::yaw_delta(m);
		s.last_turn_rx_us = NowMicros_();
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
		if (auto* s = find_session_(active_conn_)) s->close_requested = true;
	}

} // namespace RF