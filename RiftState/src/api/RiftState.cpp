#include "pch.h"
#include "../../include/RiftState/RiftState.hpp"

// C / C++
#include <cstring>    // strncpy_s
#include <functional>
#include <algorithm>

// Your low-level systems
#include "../../src/entities/EntityManager/EntityManager.hpp"
#include "../../src/entities/ComponentManager/ComponentManager.hpp"
#include "../../src/entities/Entity/Entity.hpp"

// Your component types (existing headers in your tree)
#include "../entities/EntityID/EntityID.hpp"


namespace RF {

    struct RiftState::Impl {
        std::unique_ptr<EntityManager> entityManager;
        ComponentManager<Transform> transforms;
        std::vector<EntityID> alive;
        std::vector<EntityID> destroy_queue;
        std::unique_ptr<ComponentManager<StatsComponent>>    statsManager;
        std::unique_ptr<ComponentManager<MovementComponent>> movementManager;
        std::unique_ptr<ComponentManager<PlayerComponent>>   playerManager;
        std::unique_ptr<ComponentManager<MonsterComponent>>  monsterManager;

        // NEW: surface on-despawn to the owner (server)
        std::function<void(EntityID)> owner_onDespawn;

        ComponentManager<PlayerComponent>  players;
        ComponentManager<StatsComponent>   stats;
        ComponentManager<Progression>      progression;

    };

    // ctor: extend onDespawn hook
    RiftState::RiftState() : m_pimpl(std::make_unique<Impl>()) {
        m_pimpl->entityManager = std::make_unique<EntityManager>();
        m_pimpl->statsManager = std::make_unique<ComponentManager<StatsComponent>>();
        m_pimpl->movementManager = std::make_unique<ComponentManager<MovementComponent>>();
        m_pimpl->playerManager = std::make_unique<ComponentManager<PlayerComponent>>();
        m_pimpl->monsterManager = std::make_unique<ComponentManager<MonsterComponent>>();

        m_pimpl->entityManager->onDespawn = [this](EntityID id) {
            m_pimpl->statsManager->remove(id);
            m_pimpl->movementManager->remove(id);
            m_pimpl->playerManager->remove(id);
            m_pimpl->monsterManager->remove(id);
            if (m_pimpl->owner_onDespawn) m_pimpl->owner_onDespawn(id);   // NEW
            };
    }
    bool RiftState::get_player_component(EntityID id, PlayerComponent& out) const {
        if (auto* pc = m_pimpl->players.get(id)) { out = *pc; return true; }
        return false;
    }
    bool RiftState::get_progression(EntityID id, Progression& out) const {
        if (auto* pr = m_pimpl->progression.get(id)) { out = *pr; return true; }
        return false;
    }
    bool RiftState::set_progression(EntityID id, const Progression& pr) {
        if (auto* dst = m_pimpl->progression.get(id)) { *dst = pr; return true; }
        return false;
    }


    bool RiftState::grant_class_xp(EntityID id, uint32_t amount, LevelUpResult* out) {
        auto* pr = m_pimpl->progression.get(id);
        if (!pr) return false;

        pr->classXP += amount;
        bool leveled = false;
        while (pr->classXP >= Progression::ClassNeed((uint16_t)(pr->classLevel + 1))) {
            pr->classXP -= Progression::ClassNeed((uint16_t)(pr->classLevel + 1));
            ++pr->classLevel;
            leveled = true;
        }
        if (out) { out->classLeveled = leveled; out->after = *pr; }
        return true;
    }

    bool RiftState::grant_resonance_xp(EntityID id, uint32_t amount, LevelUpResult* out) {
        auto* pr = m_pimpl->progression.get(id);
        if (!pr) return false;

        pr->resonanceXP += amount;
        bool leveled = false;
        while (pr->resonanceXP >= Progression::ResonanceNeed((uint16_t)(pr->resonanceLevel + 1))) {
            pr->resonanceXP -= Progression::ResonanceNeed((uint16_t)(pr->resonanceLevel + 1));
            ++pr->resonanceLevel;
            leveled = true;
        }
        if (out) { out->resonanceLeveled = leveled; out->after = *pr; }
        return true;
    }


    void RiftState::set_on_despawn(DespawnCallback cb) {
        m_pimpl->owner_onDespawn = std::move(cb);
    }
    RiftState::~RiftState() = default;

    EntityID RiftState::create_player(const PlayerCreateParams& params) {
        EntityID id = m_pimpl->entityManager->create(
            /*archetype_id*/ 0,
            params.initial_transform,
            params.owner_id,
            EntFlag_Player
        );

        // Basic starter stats & movement (adjust to your real StatsComponent layout)
        // Expecting StatsComponent{ health, will } minimum. If you have max fields, set them too.
        m_pimpl->statsManager->add(id, StatsComponent{ 150, 50 });
        m_pimpl->movementManager->add(id, MovementComponent{ 5.0f });
        m_pimpl->players.add(id, PlayerComponent{});         // default-initted
        m_pimpl->stats.add(id, StatsComponent{});            // default vitals
        m_pimpl->progression.add(id, Progression{});         // L1/L1, 0 XP
        return id;
        PlayerComponent pc{};
#if defined(_MSC_VER)
        strncpy_s(pc.name, params.name.c_str(), 31);
#else
        std::strncpy(pc.name, params.name.c_str(), 31);
#endif
        pc.name[31] = '\0';
        m_pimpl->playerManager->add(id, pc);

        return id;
    }

    EntityID RiftState::create_monster(const MonsterCreateParams& params) {
        EntityID id = m_pimpl->entityManager->create(
            params.archetype_id,
            params.initial_transform,
            /*owner_id*/ 0,
            EntFlag_Monster
        );

        const int32_t hp = 60 + (params.level * 10);
        const int32_t will = 0;

        m_pimpl->statsManager->add(id, StatsComponent{ hp, will });
        m_pimpl->movementManager->add(id, MovementComponent{ 3.25f });

        MonsterComponent mc{};
        mc.archetype_id = params.archetype_id;
        mc.level = params.level;
        m_pimpl->monsterManager->add(id, mc);

        return id;
    }

    void RiftState::destroy_entity(EntityID id) {
        m_pimpl->entityManager->queueDestroy(id);
    }

    void RiftState::flush_destruction_queue() {
        m_pimpl->entityManager->flushDestroy();
    }

    bool RiftState::get_transform(EntityID id, Transform& out_transform) const {
        if (auto* e = m_pimpl->entityManager->get(id)) {
            out_transform = e->xform;
            return true;
        }
        return false;
    }

    bool RiftState::set_transform(EntityID id, const Transform& transform) {
        if (auto* e = m_pimpl->entityManager->get(id)) {
            e->xform = transform;
            return true;
        }
        return false;
    }

    bool RiftState::get_stats(EntityID id, StatsComponent& out_stats) const {
        if (auto* s = m_pimpl->statsManager->get(id)) {
            out_stats = *s;
            return true;
        }
        return false;
    }

    bool RiftState::apply_damage(EntityID target, EntityID /*instigator*/, int32_t damage) {
        if (damage <= 0) return false;
        auto* stats = m_pimpl->statsManager->get(target);
        if (!stats) return false;

        const int64_t cur = static_cast<int64_t>(stats->health);
        const int64_t nxt = cur - static_cast<int64_t>(damage);
        stats->health = static_cast<int32_t>(nxt < 0 ? 0 : nxt);

        if (stats->health <= 0) {
            m_pimpl->entityManager->queueDestroy(target);
        }
        return true;
    }

    bool RiftState::spend_will(EntityID id, int32_t amount) {
        if (amount <= 0) return true;
        auto* stats = m_pimpl->statsManager->get(id);
        if (!stats) return false;
        if (stats->will < amount) return false;
        stats->will -= amount;
        return true;
    }

    bool RiftState::is_alive(EntityID id) const {
        if (!id.valid()) return false;
        return m_pimpl->entityManager->get(id) != nullptr;
    }

    void RiftState::enumerate_entities(const std::function<void(EntityID)>& fn) {
        m_pimpl->entityManager->forEach([&fn](const Entity& e) { fn(e.id); });
    }

} // namespace RF
