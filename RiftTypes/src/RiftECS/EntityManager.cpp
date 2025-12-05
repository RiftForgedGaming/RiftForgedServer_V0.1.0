// EntityManager.cpp
#include "pch.h"
#include "../../include/RiftShared/RiftECS/EntityManager.hpp"    

using namespace RF;

EntityManager::EntityManager() {
    m_slots.resize(1);            // index 0 reserved
    m_denseToSlot.reserve(1024);
    m_entities.reserve(1024);
}

uint32_t EntityManager::allocSlot() {
    if (m_freeHead) {
        uint32_t idx = m_freeHead;
        m_freeHead = m_slots[idx].nextFree;
        m_slots[idx].nextFree = 0;
        return idx;
    }
    uint32_t idx = uint32_t(m_slots.size());
    assert(idx < (1u << 24)); // fits 24-bit index
    m_slots.push_back(Slot{});
    return idx;
}

void EntityManager::freeSlot(uint32_t slotIdx) {
    auto& s = m_slots[slotIdx];
    s.alive = false;
    s.gen = uint8_t(s.gen + 1); // wrap ok
    s.entityIndex = UINT32_MAX;
    s.nextFree = m_freeHead;
    m_freeHead = slotIdx;
}

EntityID EntityManager::create(ArchetypeID arche, const Transform& t, ClientID owner, uint32_t flags) {
    uint32_t slotIdx = allocSlot();
    auto& s = m_slots[slotIdx];
    s.alive = true;

    uint32_t denseIdx = uint32_t(m_entities.size());
    s.entityIndex = denseIdx;
    m_denseToSlot.push_back(slotIdx);

    Entity e{};
    e.id = EntityID::make(slotIdx, s.gen);    // ECS handle
    e.archetype = arche;
    e.owner = owner;
    e.xform = t;
    e.flags = flags;
    e.team = 0;

    // NEW: assign network-visible ID (bit 31 marks projectiles)
    if (flags & EntFlag_Projectile) e.netId = m_netIds.makeProjectile();
    else                            e.netId = m_netIds.makeActor();

    m_entities.push_back(e);
    if (owner) m_owned[owner].push_back(e.id);

    if (onSpawn) onSpawn(m_entities[denseIdx]);
    return e.id;
}

void EntityManager::destroyNow(EntityID id) {
    if (!id.valid()) return;
    uint32_t slotIdx = id.index();
    if (slotIdx >= m_slots.size()) return;
    auto& s = m_slots[slotIdx];
    if (!s.alive || s.gen != id.gen()) return;

    const Entity& e = m_entities[s.entityIndex];

    if (e.owner) {
        auto it = m_owned.find(e.owner);
        if (it != m_owned.end()) {
            auto& vec = it->second;
            for (size_t i = 0; i < vec.size(); ++i) if (vec[i] == id) { vec[i] = vec.back(); vec.pop_back(); break; }
            if (vec.empty()) m_owned.erase(it);
        }
    }

    uint32_t deadDense = s.entityIndex;
    uint32_t backDense = uint32_t(m_entities.size() - 1);

    if (onDespawn) onDespawn(id);

    if (deadDense != backDense) {
        std::swap(m_entities[deadDense], m_entities[backDense]);
        uint32_t backSlot = m_denseToSlot[backDense];
        m_denseToSlot[deadDense] = backSlot;
        m_slots[backSlot].entityIndex = deadDense;
    }
    m_entities.pop_back();
    m_denseToSlot.pop_back();

    freeSlot(slotIdx);
}

void EntityManager::queueDestroy(EntityID id) {
    if (id.valid()) m_destroyQ.push_back(id);
}

void EntityManager::flushDestroy() {
    for (auto id : m_destroyQ) destroyNow(id);
    m_destroyQ.clear();
}

void EntityManager::cleanupOwner(ClientID owner) {
    auto it = m_owned.find(owner);
    if (it == m_owned.end()) return;
    for (auto id : it->second) queueDestroy(id);
    m_owned.erase(it);
}

Entity* EntityManager::get(EntityID id) {
    if (!id.valid()) return nullptr;
    uint32_t slotIdx = id.index();
    if (slotIdx >= m_slots.size()) return nullptr;
    auto& s = m_slots[slotIdx];
    if (!s.alive || s.gen != id.gen()) return nullptr;
    return &m_entities[s.entityIndex];
}

const Entity* EntityManager::get(EntityID id) const {
    if (!id.valid()) return nullptr;
    uint32_t slotIdx = id.index();
    if (slotIdx >= m_slots.size()) return nullptr;
    auto const& s = m_slots[slotIdx];
    if (!s.alive || s.gen != id.gen()) return nullptr;
    return &m_entities[s.entityIndex];
}
