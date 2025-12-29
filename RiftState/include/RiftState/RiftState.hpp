// File: RiftState/include/RiftState.hpp
#pragma once

#include <string>
#include <vector>
#include <functional>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"                  // RF::Transform
#include "include/RiftShared/Entity.hpp"                // RF::Progression, enums, wallets, etc
#include "include/RiftShared/EntityMeta.hpp"            // flags + archetype id type
#include "include/RiftECS/RiftRegistry/Registry.hpp"    // RF::ECS::Registry + components

namespace RF {

    struct PlayerCreateParams {
        ClientID     owner_id{};
        std::string  name;
        Transform    initial_transform{};
        ArchetypeID  archetype_id{ 0 };
        uint32_t     flags{ 0 };
        uint16_t     team{ 0 };
    };

    struct MonsterCreateParams {
        ArchetypeID  archetype_id{ 0 };
        Transform    initial_transform{};
        int32_t      level{ 1 };
        uint32_t     flags{ 0 };
        uint16_t     team{ 0 };
    };

    class RiftState final {
    public:
        RiftState();
        ~RiftState();

        RiftState(const RiftState&) = delete;
        RiftState& operator=(const RiftState&) = delete;

        // ---------------- Initialization ----------------
        bool init() {
            return true;  // Assuming initialization is done elsewhere
        }

        void shutdown() {
            // Cleanup resources here if necessary
        }

        // ---------------- Tick ----------------
        void tick(float dt) {
            // Perform any world updates, entity progression, etc.
        }

        // ---------------- Get Updates ----------------
        std::vector<std::tuple<EntityID, Transform, RF::ECS::StatsComponent>> getUpdates() {
            std::vector<std::tuple<EntityID, Transform, RF::ECS::StatsComponent>> updates;

            // Iterate through each entity in the ECS registry
            registry_.for_each_entity([&](RF::EntityMeta& meta) {
                // Extract the EntityID from EntityMeta
                EntityID id = meta.id;

                // Retrieve components using the Registry get method
                RF::ECS::TransformComponent* transform = registry_.get<RF::ECS::TransformComponent>(id);
                RF::ECS::StatsComponent* stats = registry_.get<RF::ECS::StatsComponent>(id);

                // Only add the entity to the updates if it has the relevant components
                if (transform && stats) {
                    updates.emplace_back(id, transform->xform, *stats);
                }
                });

            return updates;
        }


        // ---------------- Validity / lifecycle ----------------
        bool     is_entity_valid(EntityID id) const { return registry_.alive(id); }

        void     queue_entity_destroy(EntityID id); // queued destroy (preferred)
        void     flush_destruction_queue();         // executes queued destroy

        void     destroy_entity(EntityID id);       // immediate destroy (dangerous mid-iteration)

        EntityID create_player(const PlayerCreateParams& params);
        EntityID create_monster(const MonsterCreateParams& params);

        void     cleanup_owner(ClientID owner) { registry_.cleanup_owner(owner); }

        // ---------------- Despawn callback ----------------
        using DespawnCallback = std::function<void(EntityID)>;
        void set_on_despawn(DespawnCallback cb) { on_despawn_ = std::move(cb); }

        // ---------------- Iteration ----------------
        template <class Fn>
        void for_each_entity(Fn&& fn) {
            registry_.for_each_entity([&](RF::EntityMeta& m) { fn(m.id); });
        }

        // ---------------- Progression / ascension ----------------
        struct LevelUpResult {
            bool classLeveled{ false };
            bool resonanceLeveled{ false };
            Progression after{};
        };

        bool get_progression(EntityID id, Progression& out) const;
        bool set_progression(EntityID id, const Progression& pr);

        bool get_player_component(EntityID id, RF::ECS::PlayerComponent& out) const;

        bool get_ascension(EntityID id, RF::ECS::AscensionComponent& out) const;
        bool set_ascension(EntityID id, const RF::ECS::AscensionComponent& asc);
        RF::ECS::AscensionComponent* get_ascension_mut(EntityID id);

        bool grant_class_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut = nullptr);
        bool grant_resonance_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut = nullptr);

        // ---------------- Transform ----------------
        bool get_transform(EntityID id, Transform& out_transform) const;
        bool set_transform(EntityID id, const Transform& transform);

        RF::ECS::TransformComponent* transform_mut(EntityID id) { return registry_.get<RF::ECS::TransformComponent>(id); }
        const RF::ECS::TransformComponent* transform(EntityID id) const { return registry_.get<RF::ECS::TransformComponent>(id); }

        // ---------------- Stats / modifiers ----------------
        bool get_stats(EntityID id, RF::ECS::StatsComponent& out_stats) const;
        bool set_stats(EntityID id, const RF::ECS::StatsComponent& stats);

        bool apply_damage(EntityID target, EntityID instigator, int32_t damage);
        bool heal(EntityID target, int32_t amount);

        bool spend_will(EntityID id, int32_t amount);
        bool add_will(EntityID id, int32_t amount);

        bool set_health_will(EntityID id, int32_t newHealth, int32_t newWill);

        bool add_modifiers(EntityID id, const RF::ECS::ModifierComponent& mods);

        // Economy
        bool grant_shimmer(EntityID id, uint64_t amount);
        bool spend_shimmer(EntityID id, uint64_t amount);
        bool modify_particles(EntityID id, int32_t delta_shards[RF::kParticleKindCount]);

        // -------------- Loadout ---------------
        bool get_ability_loadout(EntityID id, uint32_t& out_loadout_id) const;
        
        // --------------- Inventory -------------
        bool get_inventory(EntityID id, RF::ECS::InventoryComponent& out) const;
        RF::ECS::InventoryComponent* get_inventory_mut(EntityID id);
        // ---------------- Status ----------------
        bool get_status_component(EntityID id, RF::ECS::StatusComponent& out) const;
        bool set_status_component(EntityID id, const RF::ECS::StatusComponent& sc);
        bool get_combat_component(EntityID id, RF::ECS::CombatComponent& out) const;
        RF::ECS::CombatComponent* get_combat_mut(EntityID id);
        bool set_safezone(EntityID id, bool inSafezone);
        // ---------------- Registry escape hatch ----------------
        RF::ECS::Registry& ecs() { return registry_; }
        const RF::ECS::Registry& ecs() const { return registry_; }

    private:
        RF::ECS::Registry registry_;
        DespawnCallback   on_despawn_{};

        std::vector<EntityID> destroy_queue_; // we own this so we can fire callbacks deterministically
    };

} // namespace RF
