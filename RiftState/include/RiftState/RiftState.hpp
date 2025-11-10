#pragma once

#include "../../src/entities/entity/Entity.hpp"
#include "../../src/entities/entityID/EntityID.hpp"
#include <string>
#include <memory>
#include <functional>

namespace RF {
    template <typename T> class ComponentManager;
    class EntityManager;
}

namespace RF {

    struct PlayerCreateParams {
        ClientID   owner_id;
        std::string name;
        Transform  initial_transform;
    };

    struct MonsterCreateParams {
        ArchetypeID archetype_id;
        Transform   initial_transform;
        int32_t     level;
    };

    // Forward-declare components you already have in your tree:
    struct StatsComponent;     // must have at least: int32_t health; int32_t will;
    struct MovementComponent;
    struct PlayerComponent;
    struct MonsterComponent;
    struct ProjectileBallistic;
	struct ProjectileHitscan;

    // PROGRESSION
    struct Progression {
        uint32_t classId{ 0 };
        uint16_t classLevel{ 0 };
        uint32_t classXP{ 0 };

        uint16_t resonanceLevel{ 1 };
        uint32_t resonanceXP{ 0 };

        static uint32_t ClassNeed(uint16_t nextLv) { return 250u + (nextLv - 1) * 150u; }
        static uint32_t ResonanceNeed(uint16_t nextLv) { return 400u + (nextLv - 1) * 250u; }
    };

    class RiftState {
    public:
        RiftState();
        ~RiftState();
        // ---- Progression accessors (you already added) ----
        bool get_player_component(EntityID id, PlayerComponent& out) const;
        bool get_progression(EntityID id, Progression& out) const;
        bool set_progression(EntityID id, const Progression& pr);

        // ---- XP helpers ----
        struct LevelUpResult {
            bool classLeveled{ false };
            bool resonanceLeveled{ false };
            Progression after{};
        };

        bool grant_class_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut = nullptr);
        bool grant_resonance_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut = nullptr);

        EntityID create_player(const PlayerCreateParams& params);
        EntityID create_monster(const MonsterCreateParams& params);
        void     destroy_entity(EntityID id);
        void     flush_destruction_queue();

        bool is_alive(EntityID id) const;

        bool get_transform(EntityID id, Transform& out_transform) const;
        bool set_transform(EntityID id, const Transform& transform);

        bool get_stats(EntityID id, StatsComponent& out_stats) const;
        bool apply_damage(EntityID target, EntityID instigator, int32_t damage);

        // NEW: simple Will spend hook for abilities
        bool spend_will(EntityID id, int32_t amount);

        // --- ITERATION (header-only template) ---
        template <class Fn>
        void for_each_entity(Fn&& fn) {
            enumerate_entities(std::forward<Fn>(fn));
        }
        using DespawnCallback = std::function<void(EntityID)>;
        void set_on_despawn(DespawnCallback cb);
        bool set_health_will(EntityID id, int32_t newHealth, int32_t newWill);

    private:
        void enumerate_entities(const std::function<void(EntityID)>& fn);

        struct Impl;
        std::unique_ptr<Impl> m_pimpl;
    };

} // namespace RF
