// File: RiftState/include/RiftState.hpp
#pragma once

#include <string>
#include <vector>
#include <functional>
#include <tuple>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Entity.hpp"
#include "include/RiftShared/EntityMeta.hpp"
#include "include/RiftECS/RiftRegistry/Registry.hpp"

namespace RF {

    struct PlayerCreateParams {
        ClientID      owner_id{};
        std::string   name;
        Transform     initial_transform{};
        ArchetypeID   archetype_id{ 0 };
        uint32_t      flags{ 0 };
        uint16_t      team{ 0 };
    };

    struct MonsterCreateParams {
        ArchetypeID   archetype_id{ 0 };
        Transform     initial_transform{};
        int32_t       level{ 1 };
        uint32_t      flags{ 0 };
        uint16_t      team{ 0 };
    };

    class RiftState final {
    public:
        RiftState();
        ~RiftState();

        RiftState(const RiftState&) = delete;
        RiftState& operator=(const RiftState&) = delete;

        bool init() { return true; }
        void shutdown() {}
        void tick(float dt) {}

        // --- Core Queries ---
        std::vector<std::tuple<EntityID, Transform, RF::ECS::StatsComponent>> getUpdates();
        bool is_entity_valid(EntityID id) const { return registry_.alive(id); }

        // --- Lifecycle ---
        void queue_entity_destroy(EntityID id);
        void flush_destruction_queue();
        void destroy_entity(EntityID id);
        EntityID create_player(const PlayerCreateParams& params);
        EntityID create_monster(const MonsterCreateParams& params);
        void cleanup_owner(ClientID owner) { registry_.cleanup_owner(owner); }

        using DespawnCallback = std::function<void(EntityID)>;
        void set_on_despawn(DespawnCallback cb) { on_despawn_ = std::move(cb); }

        template <class Fn>
        void for_each_entity(Fn&& fn) {
            registry_.for_each_entity([&](RF::EntityMeta& m) { fn(m.id); });
        }

        // --- Components & Stats ---
        bool get_progression(EntityID id, Progression& out) const;
        bool set_progression(EntityID id, const Progression& pr);
        bool get_player_component(EntityID id, RF::ECS::PlayerComponent& out) const;
        bool get_ascension(EntityID id, RF::ECS::AscensionComponent& out) const;
        bool set_ascension(EntityID id, const RF::ECS::AscensionComponent& asc);
        RF::ECS::AscensionComponent* get_ascension_mut(EntityID id);
        bool grant_class_xp(EntityID id, uint32_t amount, struct LevelUpResult* resultOut = nullptr);
        bool grant_resonance_xp(EntityID id, uint32_t amount, struct LevelUpResult* resultOut = nullptr);

        // --- Transform ---
        bool get_transform(EntityID id, Transform& out_transform) const;
        bool set_transform(EntityID id, const Transform& transform);
        RF::ECS::TransformComponent* transform_mut(EntityID id) { return registry_.get<RF::ECS::TransformComponent>(id); }

        // --- Physics & Velocity (Deterministic Pass) ---
        RF::ECS::PhysicsComponent* get_physics_mut(EntityID id) { return registry_.get<RF::ECS::PhysicsComponent>(id); }
        RF::ECS::VelocityComponent* get_velocity_mut(EntityID id) { return registry_.get<RF::ECS::VelocityComponent>(id); }

        // --- Combat & Status ---
        bool get_stats(EntityID id, RF::ECS::StatsComponent& out_stats) const;
        bool set_stats(EntityID id, const RF::ECS::StatsComponent& stats);
        bool apply_damage(EntityID target, EntityID instigator, int32_t damage);
        bool heal(EntityID target, int32_t amount);
        bool spend_will(EntityID id, int32_t amount);
        bool add_will(EntityID id, int32_t amount);
        bool set_health_will(EntityID id, int32_t newHealth, int32_t newWill);
        bool add_modifiers(EntityID id, const RF::ECS::ModifierComponent& mods);

        bool grant_shimmer(EntityID id, uint64_t amount);
        bool spend_shimmer(EntityID id, uint64_t amount);
        bool modify_particles(EntityID id, int32_t delta_shards[RF::kParticleKindCount]);

        bool get_ability_loadout(EntityID id, uint32_t& out_loadout_id) const;
        bool get_inventory(EntityID id, RF::ECS::InventoryComponent& out) const;
        RF::ECS::InventoryComponent* get_inventory_mut(EntityID id);
        bool get_status_component(EntityID id, RF::ECS::StatusComponent& out) const;
        bool set_status_component(EntityID id, const RF::ECS::StatusComponent& sc);
        bool get_combat_component(EntityID id, RF::ECS::CombatComponent& out) const;
        RF::ECS::CombatComponent* get_combat_mut(EntityID id);
        bool set_safezone(EntityID id, bool inSafezone);

        RF::ECS::Registry& ecs() { return registry_; }
        const RF::ECS::Registry& ecs() const { return registry_; }

    private:
        RF::ECS::Registry registry_;
        DespawnCallback   on_despawn_{};
        std::vector<EntityID> destroy_queue_;
    };

    struct LevelUpResult {
        bool classLeveled{ false };
        bool resonanceLeveled{ false };
        Progression after{};
    };

} // namespace RF