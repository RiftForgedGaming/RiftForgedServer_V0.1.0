// RiftAbilities module - handles player abilities (riftstep, solar burst, basic attack)
#pragma once
#include <cstdint>
#include <vector>
#include <unordered_map>
#include <functional>

#include "include/riftstate/RiftState.hpp"                        // RF::RiftState
#include "include/riftPhys/RiftPhysAPI.hpp"             // RFPhys::World
#include "src/core/common_types/common_types.hpp" // ::RiftHandler::Shared::Vec3

namespace RiftAbilities {

    // transport facade the server provides to this module
    struct IBus {
        virtual ~IBus() = default;
        virtual bool conn_to_player(uint32_t conn, RF::EntityID& out_eid) = 0;
        virtual void send_to(uint32_t conn, const std::vector<uint8_t>& bytes) = 0;
    };
    // New optional hooks you pass into Module's ctor
    struct AbilHooks {
        std::function<bool(RF::EntityID, const ::RiftHandler::Shared::Vec3& from,
            const ::RiftHandler::Shared::Vec3& to,
            uint32_t ignore, uint32_t& outHitEid,
            ::RiftHandler::Shared::Vec3& outHitPoint)> ray_local;
        std::function<uint32_t(RF::EntityID /*npc*/, float /*range*/)> melee_sweep_local;
    };

    class Module {
    public:
        Module(RF::RiftState& state, RFPhys::World& phys, IBus& bus)
            : state_(state), phys_(phys), bus_(bus) {
        }
        void set_hooks(AbilHooks h) { hooks_ = std::move(h); }
        // Riftstep controls (you already had these)
        void on_rift_dir_intent(uint32_t conn, const ::RiftHandler::Shared::Vec3& dir);
        void on_rift_activate(uint32_t conn);

        // NEW: Solar Burst (call this from server when ability pressed)
        void on_solar_burst(uint32_t conn);

        void on_basic_attack(uint32_t conn);

		void on_logout(uint32_t conn) { pending_.erase(conn); }

        void on_disconnect(uint32_t conn) { pending_.erase(conn); }
        // In RiftAbilities::Module (public)
        void npc_melee_swing(RF::EntityID npc, float range = 2.6f, int dmg = 35);
        void npc_hitscan(RF::EntityID npc, ::RiftHandler::Shared::Vec3 target, float range = 18.f, int dmg = 25);
		void npc_fire_bow(RF::EntityID npc, ::RiftHandler::Shared::Vec3 target, float range = 18.f, int dmg = 45);
    private:
        struct Pending { ::RiftHandler::Shared::Vec3 dir{ 0,0,0 }; };

        RF::RiftState& state_;
        RFPhys::World& phys_;
        IBus& bus_;
        std::unordered_map<uint32_t, Pending> pending_;
        AbilHooks hooks_;

        void do_riftstep(uint32_t conn, RF::EntityID eid, const ::RiftHandler::Shared::Vec3& dir);
    };

} // namespace RiftAbilities
