#pragma once
#include <cstdint>
#include <vector>
#include <unordered_map>

#include "include/riftstate/RiftState.hpp"                        // RF::RiftState
#include "RiftPhys/RiftPhysAPI.hpp"             // RFPhys::World
#include "src/core/common_types/common_types.hpp" // ::RiftHandler::Shared::Vec3

namespace RiftAbilities {

    // transport facade the server provides to this module
    struct IBus {
        virtual ~IBus() = default;
        virtual bool conn_to_player(uint32_t conn, RF::EntityID& out_eid) = 0;
        virtual void send_to(uint32_t conn, const std::vector<uint8_t>& bytes) = 0;
    };

    class Module {
    public:
        Module(RF::RiftState& state, RFPhys::World& phys, IBus& bus)
            : state_(state), phys_(phys), bus_(bus) {
        }

        // Riftstep controls (you already had these)
        void on_rift_dir_intent(uint32_t conn, const ::RiftHandler::Shared::Vec3& dir);
        void on_rift_activate(uint32_t conn);

        // NEW: Solar Burst (call this from server when ability pressed)
        void on_solar_burst(uint32_t conn);

        void on_basic_attack(uint32_t conn);

		void on_logout(uint32_t conn) { pending_.erase(conn); }

        void on_disconnect(uint32_t conn) { pending_.erase(conn); }

    private:
        struct Pending { ::RiftHandler::Shared::Vec3 dir{ 0,0,0 }; };

        RF::RiftState& state_;
        RFPhys::World& phys_;
        IBus& bus_;
        std::unordered_map<uint32_t, Pending> pending_;

        void do_riftstep(uint32_t conn, RF::EntityID eid, const ::RiftHandler::Shared::Vec3& dir);
    };

} // namespace RiftAbilities
