// File: RiftState/src/RiftState.cpp
#include "include/RiftState/RiftState.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

namespace RF {

    RiftState::RiftState() = default;
    RiftState::~RiftState() = default;

    // -------------------------------------------------------------------------
    // Lifecycle
    // -------------------------------------------------------------------------

    void RiftState::queue_entity_destroy(EntityID id) {
        if (!registry_.alive(id)) return;
        if (std::find(destroy_queue_.begin(), destroy_queue_.end(), id) != destroy_queue_.end()) return;

        destroy_queue_.push_back(id);
        registry_.destroy(id);
    }

    void RiftState::flush_destruction_queue() {
        if (!destroy_queue_.empty()) {
            if (on_despawn_) {
                for (EntityID id : destroy_queue_) {
                    if (registry_.alive(id)) on_despawn_(id);
                }
            }
            destroy_queue_.clear();
        }
        registry_.flush_destroy();
    }

    void RiftState::destroy_entity(EntityID id) {
        if (!registry_.alive(id)) return;
        if (on_despawn_) on_despawn_(id);

        registry_.destroy(id);
        registry_.flush_destroy();

        destroy_queue_.erase(std::remove(destroy_queue_.begin(), destroy_queue_.end(), id), destroy_queue_.end());
    }

    std::vector<std::tuple<EntityID, Transform, RF::ECS::StatsComponent>> RiftState::getUpdates() {
        std::vector<std::tuple<EntityID, Transform, RF::ECS::StatsComponent>> updates;
        registry_.for_each_entity([&](RF::EntityMeta& meta) {
            EntityID id = meta.id;
            auto* transform = registry_.get<RF::ECS::TransformComponent>(id);
            auto* stats = registry_.get<RF::ECS::StatsComponent>(id);
            if (transform && stats) {
                updates.emplace_back(id, transform->xform, *stats);
            }
            });
        return updates;
    }

    // -------------------------------------------------------------------------
    // Spawning (Refactored for Deterministic Physics)
    // -------------------------------------------------------------------------

    EntityID RiftState::create_player(const PlayerCreateParams& params) {
        const uint32_t flags = params.flags ? params.flags : (RF::EntFlag_Player);
        EntityID id = registry_.create(params.archetype_id, params.owner_id, flags, params.team);
        if (!registry_.alive(id)) return {};

        // 1. Spatial
        registry_.emplace<RF::ECS::TransformComponent>(id, RF::ECS::TransformComponent{ params.initial_transform });

        // 2. Physics & Intent
        registry_.emplace<RF::ECS::PhysicsComponent>(id, RF::ECS::PhysicsComponent{ 0, false });
        registry_.emplace<RF::ECS::VelocityComponent>(id, RF::ECS::VelocityComponent{ {0,0,0}, 0.0f, false });
        RF::ECS::PhysicsBodyComponent pbc{ RF::ECS::BodyKind::Kinematic, 1.0f };
        pbc.linearDamping = 0.0f;
        pbc.angularDamping = 0.0f;
        pbc.enableCCD = true;
        registry_.emplace<RF::ECS::PhysicsBodyComponent>(id, pbc);
        registry_.emplace<RF::ECS::ColliderComponent>(id, RF::ECS::ColliderComponent{ RF::ECS::ColliderKind::Capsule, 0.35f, 0.75f, 0.0f });

        // 3. Metadata
        RF::ECS::PlayerComponent pc{};
        if (!params.name.empty()) {
            strncpy_s(pc.name, sizeof(pc.name), params.name.c_str(), _TRUNCATE);
        }
        registry_.emplace<RF::ECS::PlayerComponent>(id, pc);

        // 4. Combat / Stats
        registry_.emplace<RF::ECS::StatsComponent>(id, RF::ECS::StatsComponent{});
        registry_.emplace<RF::ECS::CombatComponent>(id, RF::ECS::CombatComponent{});
        registry_.emplace<RF::ECS::StatusComponent>(id, RF::ECS::StatusComponent{});

        // 5. Progression
        RF::ECS::ProgressionComponent prog{};
        prog.pr.resonanceLevel = 1;
        registry_.emplace<RF::ECS::ProgressionComponent>(id, prog);
        registry_.emplace<RF::ECS::AscensionComponent>(id, RF::ECS::AscensionComponent{ 1 });

        // --- NEW: INVENTORY ---
        RF::ECS::InventoryComponent inv{};
        // Enable all Alpha slots by default
        inv.equipEnabledMask = ~0ULL;
        registry_.emplace<RF::ECS::InventoryComponent>(id, inv);

        // 6. Wallets & Networking
        registry_.emplace<RF::ECS::ShimmerWalletComponent>(id, RF::ECS::ShimmerWalletComponent{});
        registry_.emplace<RF::ECS::ParticleWalletComponent>(id, RF::ECS::ParticleWalletComponent{});
        registry_.emplace<RF::ECS::EventWalletComponent>(id, RF::ECS::EventWalletComponent{});
        registry_.emplace<RF::ECS::ReplicationComponent>(id, RF::ECS::ReplicationComponent{});
        registry_.emplace<RF::ECS::DirtyComponent>(id, RF::ECS::DirtyComponent{ 0xFFFFFFFFu });

        return id;
    }
    EntityID RiftState::create_monster(const MonsterCreateParams& params) {
        const uint32_t flags = params.flags ? params.flags : (RF::EntFlag_Monster);
        EntityID id = registry_.create(params.archetype_id, 0, flags, params.team);
        if (!registry_.alive(id)) return {};

        registry_.emplace<RF::ECS::TransformComponent>(id, RF::ECS::TransformComponent{ params.initial_transform });

        registry_.emplace<RF::ECS::PhysicsComponent>(id, RF::ECS::PhysicsComponent{ 0, false });
        registry_.emplace<RF::ECS::VelocityComponent>(id, RF::ECS::VelocityComponent{ {0,0,0}, 0.0f, false });
        registry_.emplace<RF::ECS::PhysicsBodyComponent>(id, RF::ECS::PhysicsBodyComponent{ RF::ECS::BodyKind::Dynamic, 50.0f });
        registry_.emplace<RF::ECS::ColliderComponent>(id, RF::ECS::ColliderKind::Capsule, 0.35f, 0.75f, 0.0f);

        RF::ECS::MonsterComponent mc{};
        mc.level = static_cast<uint32_t>(std::max(1, params.level));
        registry_.emplace<RF::ECS::MonsterComponent>(id, mc);

        RF::ECS::StatsComponent st{};
        st.level = std::max(0, params.level);
        st.isAlive = true;
        registry_.emplace<RF::ECS::StatsComponent>(id, st);

        registry_.emplace<RF::ECS::ReplicationComponent>(id, RF::ECS::ReplicationComponent{});
        registry_.emplace<RF::ECS::DirtyComponent>(id, RF::ECS::DirtyComponent{ 0xFFFFFFFFu });
        registry_.emplace<RF::ECS::StatusComponent>(id, RF::ECS::StatusComponent{});

        return id;
    }

    // -------------------------------------------------------------------------
    // Transform Accessors
    // -------------------------------------------------------------------------

    bool RiftState::get_transform(EntityID id, Transform& out) const {
        const auto* t = registry_.get<RF::ECS::TransformComponent>(id);
        if (!t) return false;
        out = t->xform;
        return true;
    }

    bool RiftState::set_transform(EntityID id, const Transform& xf) {
        auto* t = registry_.get<RF::ECS::TransformComponent>(id);
        if (!t) return false;
        t->xform = xf;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Transform;
        return true;
    }

    // -------------------------------------------------------------------------
    // Stats & Combat Logic
    // -------------------------------------------------------------------------

    bool RiftState::get_stats(EntityID id, RF::ECS::StatsComponent& out) const {
        const auto* st = registry_.get<RF::ECS::StatsComponent>(id);
        if (!st) return false;
        out = *st;
        return true;
    }

    bool RiftState::set_stats(EntityID id, const RF::ECS::StatsComponent& stats) {
        auto* target = registry_.get<RF::ECS::StatsComponent>(id);
        if (!target) return false;
        *target = stats;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::apply_damage(EntityID target, EntityID instigator, int32_t damage) {
        if (damage <= 0) return false;
        auto* st = registry_.get<RF::ECS::StatsComponent>(target);
        if (!st || !st->isAlive) return false;

        st->health = std::max(0, st->health - damage);
        if (st->health == 0) st->isAlive = false;

        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(target)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::heal(EntityID target, int32_t amount) {
        if (amount <= 0) return false;
        auto* st = registry_.get<RF::ECS::StatsComponent>(target);
        if (!st) return false;

        st->health = std::min(st->maxHealth, st->health + amount);
        if (st->health > 0) st->isAlive = true;

        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(target)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::spend_will(EntityID id, int32_t amount) {
        auto* st = registry_.get<RF::ECS::StatsComponent>(id);
        if (!st || st->will < amount) return false;

        st->will -= amount;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::add_will(EntityID id, int32_t amount) {
        auto* st = registry_.get<RF::ECS::StatsComponent>(id);
        if (!st) return false;

        st->will = std::min(st->maxWill, st->will + amount);
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::set_health_will(EntityID id, int32_t h, int32_t w) {
        auto* st = registry_.get<RF::ECS::StatsComponent>(id);
        if (!st) return false;

        st->health = std::clamp(h, 0, st->maxHealth);
        st->will = std::clamp(w, 0, st->maxWill);
        st->isAlive = (st->health > 0);

        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    // -------------------------------------------------------------------------
    // Wallets & Economy
    // -------------------------------------------------------------------------

    bool RiftState::grant_shimmer(EntityID id, uint64_t amount) {
        auto* wallet = registry_.get<RF::ECS::ShimmerWalletComponent>(id);
        if (!wallet) return false;

        wallet->shimmer += amount;
        wallet->lifetimeEarned += amount;

        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::spend_shimmer(EntityID id, uint64_t amount) {
        auto* wallet = registry_.get<RF::ECS::ShimmerWalletComponent>(id);
        if (!wallet || wallet->shimmer < amount) return false;

        wallet->shimmer -= amount;
        wallet->lifetimeSpent += amount;

        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    bool RiftState::modify_particles(EntityID id, int32_t delta_shards[RF::kParticleKindCount]) {
        auto* wallet = registry_.get<RF::ECS::ParticleWalletComponent>(id);
        if (!wallet) return false;

        for (int i = 0; i < RF::kParticleKindCount; ++i) {
            int64_t current = static_cast<int64_t>(wallet->shards[i]);
            int64_t next = current + delta_shards[i];
            wallet->shards[i] = static_cast<uint32_t>(std::max<int64_t>(0, next));
        }

        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

    // -------------------------------------------------------------------------
    // Progression & Ascension
    // -------------------------------------------------------------------------

    bool RiftState::get_progression(EntityID id, Progression& out) const {
        const auto* pc = registry_.get<RF::ECS::ProgressionComponent>(id);
        if (!pc) return false;
        out = pc->pr;
        return true;
    }

    bool RiftState::set_progression(EntityID id, const Progression& pr) {
        auto* pc = registry_.get<RF::ECS::ProgressionComponent>(id);
        if (!pc) return false;
        pc->pr = pr;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Progression;
        return true;
    }

    bool RiftState::get_player_component(EntityID id, RF::ECS::PlayerComponent& out) const {
        const auto* pc = registry_.get<RF::ECS::PlayerComponent>(id);
        if (!pc) return false;
        out = *pc;
        return true;
    }

    bool RiftState::get_ascension(EntityID id, RF::ECS::AscensionComponent& out) const {
        const auto* a = registry_.get<RF::ECS::AscensionComponent>(id);
        if (!a) return false;
        out = *a;
        return true;
    }

    bool RiftState::set_ascension(EntityID id, const RF::ECS::AscensionComponent& asc) {
        auto* a = registry_.get<RF::ECS::AscensionComponent>(id);
        if (!a) return false;
        *a = asc;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Progression;
        return true;
    }

    RF::ECS::AscensionComponent* RiftState::get_ascension_mut(EntityID id) {
        return registry_.get<RF::ECS::AscensionComponent>(id);
    }

    static void ApplyXpInternal(uint32_t& xp, uint16_t& level, uint32_t amount, uint32_t(*NeedFn)(uint16_t), bool& leveledOut) {
        leveledOut = false;
        xp += amount;
        for (int i = 0; i < 64; ++i) {
            const uint32_t need = NeedFn(static_cast<uint16_t>(level + 1));
            if (xp < need) break;
            xp -= need;
            level++;
            leveledOut = true;
        }
    }

    bool RiftState::grant_class_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut) {
        auto* pc = registry_.get<RF::ECS::ProgressionComponent>(id);
        if (!pc) return false;
        bool leveled = false;
        ApplyXpInternal(pc->pr.classXP, pc->pr.classLevel, amount, &RF::Progression::ClassNeed, leveled);
        if (resultOut) { resultOut->classLeveled = leveled; resultOut->after = pc->pr; }
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Progression;
        return true;
    }

    bool RiftState::grant_resonance_xp(EntityID id, uint32_t amount, LevelUpResult* resultOut) {
        auto* pc = registry_.get<RF::ECS::ProgressionComponent>(id);
        if (!pc) return false;
        bool leveled = false;
        ApplyXpInternal(pc->pr.resonanceXP, pc->pr.resonanceLevel, amount, &RF::Progression::ResonanceNeed, leveled);
        if (resultOut) { resultOut->resonanceLeveled = leveled; resultOut->after = pc->pr; }
        if (auto* asc = registry_.get<RF::ECS::AscensionComponent>(id)) asc->resonanceLevel = pc->pr.resonanceLevel;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Progression;
        return true;
    }

    // -------------------------------------------------------------------------
    // Combat, Inventory, & Status
    // -------------------------------------------------------------------------

    bool RiftState::get_ability_loadout(EntityID id, uint32_t& out_loadout_id) const {
        const auto* lc = registry_.get<RF::ECS::AbilityLoadoutComponent>(id);
        if (!lc) return false;
        out_loadout_id = lc->loadout_id;
        return true;
    }

    bool RiftState::get_inventory(EntityID id, RF::ECS::InventoryComponent& out) const {
        const auto* ic = registry_.get<RF::ECS::InventoryComponent>(id);
        if (!ic) return false;
        out = *ic;
        return true;
    }

    RF::ECS::InventoryComponent* RiftState::get_inventory_mut(EntityID id) {
        return registry_.get<RF::ECS::InventoryComponent>(id);
    }

    bool RiftState::get_status_component(EntityID id, RF::ECS::StatusComponent& out) const {
        const auto* sc = registry_.get<RF::ECS::StatusComponent>(id);
        if (!sc) return false;
        out = *sc;
        return true;
    }

    bool RiftState::set_status_component(EntityID id, const RF::ECS::StatusComponent& sc) {
        auto* dst = registry_.get<RF::ECS::StatusComponent>(id);
        if (!dst) registry_.emplace<RF::ECS::StatusComponent>(id, sc);
        else *dst = sc;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Status;
        return true;
    }

    bool RiftState::get_combat_component(EntityID id, RF::ECS::CombatComponent& out) const {
        const auto* cc = registry_.get<RF::ECS::CombatComponent>(id);
        if (!cc) return false;
        out = *cc;
        return true;
    }

    RF::ECS::CombatComponent* RiftState::get_combat_mut(EntityID id) {
        return registry_.get<RF::ECS::CombatComponent>(id);
    }

    bool RiftState::set_safezone(EntityID id, bool inSafezone) {
        auto* cc = registry_.get<RF::ECS::CombatComponent>(id);
        if (!cc) return false;
        cc->inSafezone = inSafezone;
        return true;
    }

    bool RiftState::add_modifiers(EntityID id, const RF::ECS::ModifierComponent& mods) {
        auto* m = registry_.get<RF::ECS::ModifierComponent>(id);
        if (!m) registry_.emplace<RF::ECS::ModifierComponent>(id, mods);
        else *m = mods;
        if (auto* d = registry_.get<RF::ECS::DirtyComponent>(id)) d->bits |= RF::ECS::Rep_Stats;
        return true;
    }

} // namespace RF