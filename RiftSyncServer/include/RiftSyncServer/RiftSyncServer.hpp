// ============================================================================
// File: RiftSyncServer/include/RiftSyncServer/RiftSyncServer.hpp
// Canonical axis contract: Left-Handed, Y-up
//   - X/Z = ground plane, Y = up (height)
//   - yaw rotates about +Y
//   - movement normalized/rotated in X/Z only
//   - snap-to-ground casts along Y
//   - snapshots transmit (x,y,z) as-is (Y-up)
// ============================================================================

#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>
#include <string>
#include <optional>
#include <functional>
#include <memory>
#include <stop_token>

// IDs / math
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/StableId.hpp"
// Core sim
#include "include/RiftState/RiftState.hpp"
#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftGameSim/Gameplay.hpp"
#include "include/RiftGameSim/RiftGameSim.hpp"
#include "include/RiftSyncServer/RfhExtract.hpp"
#include "include/RiftCombat/RiftCombat.hpp"
#include "include/RiftDeltaSnapshot/RiftDeltaSnapshot.hpp"
#include "include/RiftSnapshot/RiftSnapshot.hpp"
#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
// C2S dispatch surface
#include "include/net/Wire_Dispatch_Server.hpp"

// Transport
#include "include/RiftSyncServer/RiftNetTransport.hpp"

// Forward decls for Bullet + Terrain backends (canonical names)
namespace RiftPhys { class IRiftPhysics; }         // riftphys-bullet contract
namespace rterrain_bullet { class RiftTerrain; }   // RiftTerrain-bullet

namespace RFK {
    static constexpr uint32_t DT_US = 5555;

    static constexpr uint32_t SNAPSHOT_HZ = 30;
    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    static constexpr double   PHYS_HZ = 60.0;
    static constexpr uint64_t PHYS_STEP_US = (uint64_t)(1'000'000.0 / PHYS_HZ + 0.5);
    static constexpr int      PHYS_MAX_CATCHUP = 4;

    static constexpr uint16_t LISTEN_PORT = 10101;

    static constexpr float    AOI_RADIUS_M = 80.0f;
    static constexpr uint32_t AOI_MAX_ENTS = 80;
}

namespace RF {

    class RiftSyncServer final : public RiftServerDispatch::IHandlers {
    public:
        struct Config {
            uint16_t listen_port = RFK::LISTEN_PORT;

            uint32_t outer_dt_us = RFK::DT_US;

            double   phys_hz = RFK::PHYS_HZ;
            uint64_t phys_step_us = RFK::PHYS_STEP_US;
            int      phys_max_catchup = RFK::PHYS_MAX_CATCHUP;

            uint32_t snapshot_hz = RFK::SNAPSHOT_HZ;
            size_t   snap_reserve_bytes = RFK::SNAP_RESERVE_BYTES;

            bool     broadcast_snapshots = true;

            float move_speed_mps = 6.0f;

            // Spawn / placement (LH, Y-up)
            float    spawn_x = 2048.0f;
            float    spawn_y = 0.0f;      // height (up)
            float    spawn_z = 2048.0f;
            float    spawn_yaw = 0.0f;

            bool     snap_spawn_to_ground = true;
            float    snap_ray_up = 2000.0f;     // along +Y
            float    snap_ray_down = 2000.0f;   // along -Y

            // If no movement packet arrives within this window, auto-stop.
            uint32_t input_timeout_ms = 250;
        };

    public:
        RiftSyncServer() = default;
        ~RiftSyncServer() override; // out-of-line (owns unique_ptr to fwd-declared types)

        RiftSyncServer(const RiftSyncServer&) = delete;
        RiftSyncServer& operator=(const RiftSyncServer&) = delete;

        bool init(const Config& cfg,
            const RF::GameSim::Content& sim_content,
            const RF::GameSim::Config& sim_cfg,
            std::function<bool(RF::World::RiftWorld&)> world_init = {});

        void run(std::stop_token st);

        // ------------- RiftHandler Dispatch Handlers -------------
        void On(const RiftHandler::C2S::C2S_PingMsg&) override;
        void On(const RiftHandler::C2S::C2S_JoinRequestMsg&) override;
        void On(const RiftHandler::C2S::C2S_QuitMsg&) override;

        void On(const RiftHandler::C2S::C2S_MovementInputMsg&) override;
        void On(const RiftHandler::C2S::C2S_TurnIntentMsg&) override;

        void On(const RiftHandler::C2S::C2S_RiftStepActivationMsg&) override;
        void On(const RiftHandler::C2S::C2S_BasicAttackIntentMsg&) override;
        void On(const RiftHandler::C2S::C2S_UseAbilityMsg&) override;

        void On(const RiftHandler::C2S::C2S_InteractMsg&) override;

        void On(const RiftHandler::C2S::C2S_RequestInventory&) override;
        void On(const RiftHandler::C2S::C2S_SwapActiveSet&) override;

        void On(const RiftHandler::C2S::C2S_LoginCredentialsMsg&) override;
        void On(const RiftHandler::C2S::C2S_RedeemKeyMsg&) override;
        void On(const RiftHandler::C2S::C2S_SessionResumeMsg&) override;

        void On(const RiftHandler::C2S::C2S_ChatSendMsg&) override;

        void On(const RiftHandler::C2S::C2S_MoveGridMsg&) override;
        void On(const RiftHandler::C2S::C2S_EquipArmorMsg&) override;
        void On(const RiftHandler::C2S::C2S_UnequipArmorMsg&) override;
        void On(const RiftHandler::C2S::C2S_EquipWeaponMsg&) override;
        void On(const RiftHandler::C2S::C2S_UnequipWeaponMsg&) override;
        void On(const RiftHandler::C2S::C2S_ResizeGridMsg&) override;
        void On(const RiftHandler::C2S::C2S_SetActiveSetMsg&) override;

        void OnUnhandled(std::uint16_t kind, std::uint16_t version, std::uint32_t length) override;
        void OnUnknown(std::uint16_t kind, std::uint16_t version, std::uint32_t length) override;
        void OnBadPacket(std::uint16_t kind) override;

    private:
        using ConnId = RiftNetTransport::ConnId;

        struct Session {
            ConnId    conn{ 0 };
            ClientID  client{ 0 };

            EntityID  player{};
            bool      joined{ false };

            bool      join_requested{ false };
            std::string join_name{};

            bool      quit_requested{ false };

            bool      close_requested{ false };
            bool      transport_disconnected{ false };

            // Y-up: movement is in X/Z only. Y is height (must be 0 for move dir).
            RF::Vec3  move_dir{ 0,0,0 };   // x/z used, y = 0
            float     move_mag{ 0.0f };
            float     yaw_delta{ 0.0f };

            bool      spawn_needs_snap{ false };

            uint64_t  last_move_rx_us{ 0 };
            uint64_t  last_turn_rx_us{ 0 };
        };

    private:
        Config   cfg_{};
        uint64_t physTick_{ 0 };

        RiftNetTransport     transport_{};
        RF::RiftState        state_{};

        RiftAbilitiesRuntime::NativeRegistry nativeRegistry_{};
        // RiftWorld does not own its backends; server owns them.
        std::unique_ptr<::RiftPhys::IRiftPhysics>       phys_{};
        std::unique_ptr<::rterrain_bullet::RiftTerrain> terrain_{};

        RF::World::RiftWorld world_{};

        std::optional<RF::GameSim::RiftGameSim> gamesim_{};

        std::unordered_map<ConnId, Session> sessions_{};
        ClientID nextClient_{ 0 };

        ConnId active_conn_{ 0 };

    private:
        bool boot_world_default_();
        static std::string resolve_terrain_folder_();
        RF::Combat::Config combatCfg_{};
        RFSnap::DeltaSnapshotBuilder snapshotBuilder_{};
        void setup_ability_hooks_(RiftAbilities::Hooks& hooks);
        // Orchestration methods for the physics handshake
        void sync_ecs_to_physics_();
        void sync_physics_to_ecs_(float dt);
    private:
        void process_conn_events_();
        void process_packets_();

        void physics_step_(float dt_fixed);
        void apply_session_lifecycle_();

        void maybe_send_snapshots_(uint64_t physTick);
        void build_and_send_snapshots_(uint64_t physTick);

        Session* find_session_(ConnId c);
        Session& ensure_session_(ConnId c);

        void handle_connect_(ConnId c);
        void handle_disconnect_(ConnId c);

        EntityID ensure_player_spawned_(Session& s, std::string_view desiredName);

        void post_physics_spawn_snap_();

        template <class M>
        static RF::AbilityID extract_ability_id_(const M& m);

        template <class M>
        static std::string extract_weapon_class_(const M& m);

        template <class M>
        static std::optional<RF::Vec3> extract_aim_dir_(const M& m);

        template <class M>
        static std::optional<RF::Vec3> extract_aim_point_(const M& m);

        template <class W>
        static void step_world_(W& world, float dt);

        void apply_movement_intents_(float dt_fixed);
    };

} // namespace RF
