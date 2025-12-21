// RiftSyncServer/include/RiftSyncServer/RiftSyncServer.hpp
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>
#include <string>
#include <optional>
#include <functional>

#include "include/RiftShared/Ids.hpp"

// Core sim
#include "include/RiftState/RiftState.hpp"
#include "include/RiftWorld/RiftWorld.hpp"
#include "include/RiftGameSim/Gameplay.hpp"
#include "include/RiftGameSim/RiftGameSim.hpp"
#include "include/RiftSyncServer/RfhExtract.hpp"

// C2S dispatch surface (C2S unpack shims pulled in here)
#include "include/net/Wire_Dispatch_Server.hpp"

// Transport
#include "include/RiftSyncServer/RiftNetTransport.hpp"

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
        };

    public:
        RiftSyncServer() = default;
        ~RiftSyncServer() override = default;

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

        // Optional: tighten diagnostics deterministically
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

            bool      close_requested{ false };          // <- new: we want to close
            bool      transport_disconnected{ false };   // <- new: transport confirmed closed

            // Latched movement input (applied during physics step)
            RF::Vec3  move_dir{ 0,0,0 };
            float     move_mag{ 0.0f };
            float     yaw_delta{ 0.0f };
        };


    private:
        Config   cfg_{};
        uint64_t physTick_{ 0 };

        RiftNetTransport     transport_{};
        RF::RiftState        state_{};
        RF::World::RiftWorld world_{};

        std::optional<RF::GameSim::RiftGameSim> gamesim_{};

        std::unordered_map<ConnId, Session> sessions_;
        ClientID nextClient_{ 0 };

        ConnId active_conn_{ 0 };

    private:
        void process_conn_events_();
        void process_packets_();

        void physics_step_(float dt_fixed);
        void apply_session_lifecycle_(); // join/spawn + quit/disconnect cleanup happen here

        void maybe_send_snapshots_(uint64_t physTick);
        void build_and_send_snapshots_(uint64_t physTick);

        Session* find_session_(ConnId c);
        Session& ensure_session_(ConnId c);

        void handle_connect_(ConnId c);
        void handle_disconnect_(ConnId c);

        EntityID ensure_player_spawned_(Session& s, std::string_view desiredName);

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
    };

} // namespace RF
