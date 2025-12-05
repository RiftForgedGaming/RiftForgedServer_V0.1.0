// File: RiftState.cpp
#include "pch.h"
#include "../../include/RiftState/RiftState.hpp"

#include <cstring>
#include <functional>
#include <algorithm>

#include "include/RiftShared/RiftECS/ComponentManager.hpp"
#include "include/RiftShared/RiftECS/EntityManager.hpp"
#include "include/RiftShared/Entity.hpp"
#include "include/RiftShared/Statuses.hpp"      // <-- for StatusComponent

// Calc layer
#include "include/GlobalCalcs/GlobalFunctions.hpp"

namespace RF {

    struct RiftState::Impl {
        std::unique_ptr<EntityManager>                        entityManager;
        std::unique_ptr<ComponentManager<StatsComponent>>     statsManager;
        std::unique_ptr<ComponentManager<MovementComponent>>  movementManager;
        std::unique_ptr<ComponentManager<PlayerComponent>>    playerManager;
        std::unique_ptr<ComponentManager<MonsterComponent>>   monsterManager;
        std::unique_ptr<ComponentManager<Progression>>        progressionManager;
        std::unique_ptr<ComponentManager<AscensionComponent>> ascensionManager;
        std::unique_ptr<ComponentManager<StatusComponent>>    statusManager;   // <-- new

        ComponentManager<ShimmerWalletComponent> shimmerWallets;
        ComponentManager<ParticleWalletComponent> particleWallets;
        ComponentManager<EventWalletComponent>    eventWallets;

        std::vector<EntityID> alive;
        std::vector<EntityID> destroy_queue;

        std::function<void(EntityID)> owner_onDespawn;
    };

    RiftState::RiftState()
        : m_pimpl(std::make_unique<Impl>()) {

        m_pimpl->entityManager = std::make_unique<EntityManager>();
        m_pimpl->statsManager = std::make_unique<ComponentManager<StatsComponent>>();
        m_pimpl->movementManager = std::make_unique<ComponentManager<MovementComponent>>();
        m_pimpl->playerManager = std::make_unique<ComponentManager<PlayerComponent>>();
        m_pimpl->monsterManager = std::make_unique<ComponentManager<MonsterComponent>>();
        m_pimpl->progressionManager = std::make_unique<ComponentManager<Progression>>();
        m_pimpl->ascensionManager = std::make_unique<ComponentManager<AscensionComponent>>();
        m_pimpl->statusManager = std::make_unique<ComponentManager<StatusComponent>>(); // <-- new

        m_pimpl->entityManager->onDespawn = [this](EntityID id) {
            m_pimpl->statsManager->remove(id);
            m_pimpl->movementManager->remove(id);
            m_pimpl->playerManager->remove(id);
            m_pimpl->monsterManager->remove(id);
            m_pimpl->progressionManager->remove(id);
            m_pimpl->ascensionManager->remove(id);
            m_pimpl->statusManager->remove(id); // <-- new
            if (m_pimpl->owner_onDespawn) {
                m_pimpl->owner_onDespawn(id);
            }
            };
    }

    RiftState::~RiftState() = default;

    void RiftState::set_on_despawn(DespawnCallback cb) {
        m_pimpl->owner_onDespawn = std::move(cb);
    }

    bool RiftState::get_player_component(EntityID id, PlayerComponent& out) const {
        if (auto* pc = m_pimpl->playerManager->get(id)) {
            out = *pc;
            return true;
        }
        return false;
    }

    bool RiftState::get_progression(EntityID id, Progression& out) const {
        if (auto* pr = m_pimpl->progressionManager->get(id)) {
            out = *pr;
            return true;
        }
        return false;
    }

    bool RiftState::set_progression(EntityID id, const Progression& pr) {
        if (auto* dst = m_pimpl->progressionManager->get(id)) {
            *dst = pr;
            return true;
        }
        return false;
    }

    bool RiftState::add_modifiers(EntityID id, const ModifierComponent& m) {
        auto* s = m_pimpl->statsManager->get(id);
        if (!s) return false;

        s->maxHealth += m.deltaMaxHealth;
        s->maxWill += m.deltaMaxWill;
        s->strength += m.deltaStrength;
        s->dexterity += m.deltaDexterity;
        s->willpower += m.deltaWillpower;

        s->power.solar += m.deltaSolar;
        s->power.glacial += m.deltaGlacial;
        s->power.verdant += m.deltaVerdant;
        s->power.rift += m.deltaRift;
        s->power.void_ += m.deltaVoid;
        s->power.umbral += m.deltaUmbral;

        s->resists.physical += m.deltaResPhysical;
        s->resists.solar += m.deltaResSolar;
        s->resists.glacial += m.deltaResGlacial;
        s->resists.verdant += m.deltaResVerdant;
        s->resists.rift += m.deltaResRift;
        s->resists.void_ += m.deltaResVoid;
        s->resists.umbral += m.deltaResUmbral;

        s->damageDealtMul += m.deltaDamageDealtMul;
        s->damageTakenMul += m.deltaDamageTakenMul;

        for (size_t i = 0; i < kScalarSlotCount; ++i) {
            s->augs.values[i] += m.scalarDeltas[i];
        }

        if (s->maxHealth < 1) s->maxHealth = 1;
        if (s->maxWill < 0)   s->maxWill = 0;

        if (s->health > s->maxHealth) s->health = s->maxHealth;
        if (s->health < 0)            s->health = 0;

        if (s->will > s->maxWill)     s->will = s->maxWill;
        if (s->will < 0)              s->will = 0;

        s->isAlive = (s->health > 0);
        return true;
    }

    bool RiftState::set_health_will(EntityID id, int32_t newHealth, int32_t newWill) {
        auto* s = m_pimpl->statsManager->get(id);
        if (!s) return false;

        if (newHealth < 0)            newHealth = 0;
        if (newHealth > s->maxHealth) newHealth = s->maxHealth;

        if (newWill < 0)              newWill = 0;
        if (newWill > s->maxWill)     newWill = s->maxWill;

        s->health = newHealth;
        s->will = newWill;
        s->isAlive = (s->health > 0);
        return true;
    }

    EntityID RiftState::create_player(const PlayerCreateParams& params) {
        EntityID id = m_pimpl->entityManager->create(
            0,
            params.initial_transform,
            params.owner_id,
            EntFlag_Player
        );

        StatsComponent sc{};
        sc.maxHealth = 250;
        sc.health = sc.maxHealth;
        sc.maxWill = 100;
        sc.will = sc.maxWill;
        sc.strength = 10;
        sc.dexterity = 10;
        sc.willpower = 10;
        sc.level = 1;
        sc.isAlive = true;
        m_pimpl->statsManager->add(id, sc);

        MovementComponent mv{};
        mv.moveSpeed = 5.0f;
        m_pimpl->movementManager->add(id, mv);

        PlayerComponent pc{};

#if defined(_MSC_VER)
        strncpy_s(pc.name, params.name.c_str(), sizeof(pc.name) - 1);
#else
        std::strncpy(pc.name, params.name.c_str(), sizeof(pc.name) - 1);
#endif
        pc.name[sizeof(pc.name) - 1] = '\0';

        pc.account_id = 0;
        pc.permissions = 0;
        pc.unlocks = 0;
        pc.currentWeaponType = WeaponType::Fists;
        pc.currentWeaponTier = GearTier::None;
        pc.currentOffhandType = OffhandType::None;
        pc.currentOffhandTier = GearTier::None;
        pc.currentArmorTier = GearTier::Common;

        for (int i = 0; i < 4; ++i) {
            pc.class_ids[i] = 0;
            pc.class_level[i] = 0;
            pc.class_experience[i] = 0;
        }

        m_pimpl->playerManager->add(id, pc);

        Progression pr{};
        pr.classLevel = 1;
        pr.classXP = 0;
        pr.resonanceLevel = 1;
        pr.resonanceXP = 0;
        m_pimpl->progressionManager->add(id, pr);

        AscensionComponent asc{};
        asc.primaryClass = 1;   // temp: Solar for testing
        asc.resonanceLevel = 1;
        asc.resonanceAvailable = 0;
        asc.resonanceSpent = 0;
        m_pimpl->ascensionManager->add(id, asc);

        // default empty status component
        StatusComponent status{};
        m_pimpl->statusManager->add(id, status);

        return id;
    }

    EntityID RiftState::create_monster(const MonsterCreateParams& params) {
        EntityID id = m_pimpl->entityManager->create(
            params.archetype_id,
            params.initial_transform,
            0,
            EntFlag_Monster
        );

        const int32_t hp = 60 + (params.level * 10);
        const int32_t will = 0;

        StatsComponent sc{};
        sc.maxHealth = hp;
        sc.health = hp;
        sc.maxWill = will;
        sc.will = will;
        sc.level = params.level;
        sc.isAlive = true;
        m_pimpl->statsManager->add(id, sc);

        MovementComponent mv{};
        mv.moveSpeed = 3.25f;
        m_pimpl->movementManager->add(id, mv);

        MonsterComponent mc{};
        mc.archetype_id = params.archetype_id;
        mc.level = params.level;
        m_pimpl->monsterManager->add(id, mc);

        StatusComponent status{};
        m_pimpl->statusManager->add(id, status);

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

    bool RiftState::set_stats(EntityID id, const StatsComponent& stats) {
        if (auto* dst = m_pimpl->statsManager->get(id)) {
            *dst = stats;
            return true;
        }
        return false;
    }

    bool RiftState::apply_damage(EntityID target, EntityID instigator, int32_t damage) {
        (void)instigator; // unused for now

        StatsComponent stats{};
        if (!get_stats(target, stats)) {
            return false;
        }

        const bool died = RF::apply_damage(stats, damage);
        set_stats(target, stats);

        if (died) {
            queue_entity_destroy(target);
        }

        return true;
    }

    bool RiftState::spend_will(EntityID id, int32_t amount) {
        StatsComponent stats{};
        if (!get_stats(id, stats)) {
            return false;
        }

        if (!RF::spend_will(stats, amount)) {
            return false;
        }

        set_stats(id, stats);
        return true;
    }

    bool RiftState::heal(EntityID target, int32_t amount) {
        StatsComponent stats{};
        if (!get_stats(target, stats)) {
            return false;
        }

        bool changed = RF::heal(stats, amount);
        if (!changed) {
            return false;
        }

        set_stats(target, stats);
        return true;
    }

    bool RiftState::add_will(EntityID id, int32_t amount) {
        StatsComponent stats{};
        if (!get_stats(id, stats)) {
            return false;
        }

        bool changed = RF::add_will(stats, amount);
        if (!changed) {
            return false;
        }

        set_stats(id, stats);
        return true;
    }

    bool RiftState::grant_class_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut) {
        Progression pr{};
        if (!get_progression(id, pr)) {
            return false;
        }

        bool leveled = RF::apply_class_xp(pr, amount);
        set_progression(id, pr);

        if (resultOut) {
            resultOut->classLeveled = leveled;
            resultOut->after = pr;
        }
        return true;
    }

    bool RiftState::grant_resonance_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut) {
        Progression pr{};
        if (!get_progression(id, pr)) return false;

        const uint16_t beforeLevel = pr.resonanceLevel;
        bool leveled = RF::apply_resonance_xp(pr, amount);
        set_progression(id, pr);

        if (leveled) {
            AscensionComponent ac{};
            if (get_ascension(id, ac)) {
                const uint16_t afterLevel = pr.resonanceLevel;
                if (afterLevel > beforeLevel) {
                    const uint16_t delta = static_cast<uint16_t>(afterLevel - beforeLevel);
                    ac.resonanceAvailable =
                        static_cast<uint16_t>(ac.resonanceAvailable + delta);
                    set_ascension(id, ac);
                }
            }
        }

        if (resultOut) {
            resultOut->resonanceLeveled = leveled;
            resultOut->after = pr;
        }
        return true;
    }

    void RiftState::enumerate_entities(const std::function<void(EntityID)>& fn) {
        m_pimpl->entityManager->forEach([&fn](const Entity& e) { fn(e.id); });
    }

    bool RiftState::is_entity_valid(EntityID id) const {
        if (!id.valid()) return false;
        return (m_pimpl->entityManager->get(id) != nullptr);
    }

    void RiftState::queue_entity_destroy(EntityID id) {
        m_pimpl->entityManager->queueDestroy(id);
    }

    bool RiftState::get_ascension(EntityID id, AscensionComponent& out) const {
        if (auto* a = m_pimpl->ascensionManager->get(id)) {
            out = *a;
            return true;
        }
        return false;
    }

    bool RiftState::set_ascension(EntityID id, const AscensionComponent& asc) {
        if (auto* dst = m_pimpl->ascensionManager->get(id)) {
            *dst = asc;
            return true;
        }
        return false;
    }

    AscensionComponent* RiftState::get_ascension_mut(EntityID id) {
        return m_pimpl->ascensionManager->get(id);
    }

    // ---- Status accessors ----
    bool RiftState::get_status_component(EntityID id, StatusComponent& out) const {
        if (auto* s = m_pimpl->statusManager->get(id)) {
            out = *s;
            return true;
        }
        return false;
    }

    bool RiftState::set_status_component(EntityID id, const StatusComponent& sc) {
        if (auto* dst = m_pimpl->statusManager->get(id)) {
            *dst = sc;
            return true;
        }
        m_pimpl->statusManager->add(id, sc);
        return true;
    }

} // namespace RF
