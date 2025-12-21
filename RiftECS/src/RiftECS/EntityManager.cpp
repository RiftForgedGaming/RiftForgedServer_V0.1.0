// File: RiftECS/src/RiftECS/EntityManager.cpp

#include "include/RiftECS/RiftEntity/EntityManager.hpp"

namespace RF::ECS {

    EntityManager::EntityManager() {
        slots_.resize(1); // slot 0 reserved
        denseToSlot_.reserve(1024);
        entities_.reserve(1024);
    }

    uint32_t EntityManager::allocSlot_() {
        if (freeHead_) {
            uint32_t idx = freeHead_;
            freeHead_ = slots_[idx].nextFree;
            slots_[idx].nextFree = 0;
            return idx;
        }
        uint32_t idx = uint32_t(slots_.size());
        assert(idx < (1u << 24));
        slots_.push_back(Slot{});
        return idx;
    }

    void EntityManager::freeSlot_(uint32_t slotIdx) {
        auto& s = slots_[slotIdx];
        s.alive = false;
        s.gen = uint8_t(s.gen + 1);   // gen wrap ok
        s.entityIndex = UINT32_MAX;
        s.nextFree = freeHead_;
        freeHead_ = slotIdx;
    }

    RF::EntityID EntityManager::create(RF::ArchetypeID arche, RF::ClientID owner, uint32_t flags, uint16_t team) {
        const uint32_t slotIdx = allocSlot_();
        auto& s = slots_[slotIdx];
        s.alive = true;

        const uint32_t denseIdx = uint32_t(entities_.size());
        s.entityIndex = denseIdx;
        denseToSlot_.push_back(slotIdx);

        RF::EntityMeta e{};
        e.id = RF::EntityID::make(slotIdx, s.gen);
        e.archetype = arche;
        e.owner = owner;
        e.flags = flags;
        e.team = team;

        // netId policy: projectiles flagged -> projectile netid
        if (flags & RF::EntFlag_Projectile) e.netId = netIds_.makeProjectile();
        else                               e.netId = netIds_.makeActor();

        entities_.push_back(e);
        if (owner) owned_[owner].push_back(e.id);

        if (onSpawn) onSpawn(entities_[denseIdx]);
        return e.id;
    }

    void EntityManager::destroyNow_(RF::EntityID id) {
        if (!id.valid()) return;
        const uint32_t slotIdx = id.index();
        if (slotIdx >= slots_.size()) return;

        auto& s = slots_[slotIdx];
        if (!s.alive || s.gen != id.gen()) return;

        const RF::EntityMeta& e = entities_[s.entityIndex];

        if (e.owner) {
            auto it = owned_.find(e.owner);
            if (it != owned_.end()) {
                auto& vec = it->second;
                for (size_t i = 0; i < vec.size(); ++i) {
                    if (vec[i] == id) { vec[i] = vec.back(); vec.pop_back(); break; }
                }
                if (vec.empty()) owned_.erase(it);
            }
        }

        const uint32_t deadDense = s.entityIndex;
        const uint32_t backDense = uint32_t(entities_.size() - 1);

        if (onDespawn) onDespawn(id);

        if (deadDense != backDense) {
            std::swap(entities_[deadDense], entities_[backDense]);
            const uint32_t backSlot = denseToSlot_[backDense];
            denseToSlot_[deadDense] = backSlot;
            slots_[backSlot].entityIndex = deadDense;
        }

        entities_.pop_back();
        denseToSlot_.pop_back();

        freeSlot_(slotIdx);
    }

    void EntityManager::queueDestroy(RF::EntityID id) {
        if (id.valid()) destroyQ_.push_back(id);
    }

    void EntityManager::flushDestroy() {
        for (auto id : destroyQ_) destroyNow_(id);
        destroyQ_.clear();
    }

    void EntityManager::cleanupOwner(RF::ClientID owner) {
        auto it = owned_.find(owner);
        if (it == owned_.end()) return;
        for (auto id : it->second) queueDestroy(id);
        owned_.erase(it);
    }

    RF::EntityMeta* EntityManager::get(RF::EntityID id) {
        if (!id.valid()) return nullptr;
        const uint32_t slotIdx = id.index();
        if (slotIdx >= slots_.size()) return nullptr;
        auto& s = slots_[slotIdx];
        if (!s.alive || s.gen != id.gen()) return nullptr;
        return &entities_[s.entityIndex];
    }

    const RF::EntityMeta* EntityManager::get(RF::EntityID id) const {
        return const_cast<EntityManager*>(this)->get(id);
    }

} // namespace RF::ECS
