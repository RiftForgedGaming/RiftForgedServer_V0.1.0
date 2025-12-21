#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <iostream>
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Combat.hpp"
#include "include/RiftShared/Physics/PhysicsWorld.hpp"      // <- new alias header
#include "include/RiftShared/EntityState.hpp"      
#include "include/RiftAbilities/RiftAbilities.hpp"
#include "include/RiftAbilities/Hooks.hpp"
#include "include/RiftState/RiftState.hpp"

namespace RiftCombat {

    using EntityID = RF::EntityID;
    using Vec3 = RF::Vec3;

    struct NetBus {
        virtual ~NetBus() = default;
        virtual bool conn_to_player(uint32_t conn, EntityID& outPlayer) = 0;
        virtual void send_to(uint32_t conn, const std::vector<std::uint8_t>& bytes) = 0;
    };

    struct PendingRiftInput {
        Vec3 dir{ 0.f, 0.f, 0.f };
    };

    class Module {
    public:
        Module(RF::RiftState& state,
            RiftPhysRust::World& phys,   // <- now your Rust-backed world
            NetBus& bus,
            RiftAbilities::Hooks hooks);

        void on_rift_dir_intent(uint32_t conn, const Vec3& dir);
        void on_rift_activate(uint32_t conn);
        void on_solar_burst(uint32_t conn);
        void on_basic_attack(uint32_t conn);

        void npc_melee_swing(EntityID npc, float range, int dmg);
        void npc_hitscan(EntityID npc, Vec3 target, float range, int dmg);
        void npc_fire_bow(EntityID npc, Vec3 target, float range, int dmg);

    private:
        void do_riftstep(uint32_t conn, EntityID eid, const Vec3& dirIn);

        RF::RiftState& state_;
        RF::PhysicsWorld& phys_;    // <- backed by RiftPhysRust::World under the hood
        NetBus& bus_;
        RiftAbilities::Hooks hooks_;
        std::unordered_map<uint32_t, PendingRiftInput> pending_;
    };

} // namespace RiftCombat
