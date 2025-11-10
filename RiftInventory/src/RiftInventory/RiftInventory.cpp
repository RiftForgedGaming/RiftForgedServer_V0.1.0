// ======= DROP-IN FIX: RiftInventory.cpp =======
#include "pch.h"
#include "../../include/RiftInventory/RiftInventory.hpp"

#include <algorithm>
#include <atomic>
#include <sstream>
#include <cassert>
#include <shared_mutex>

#include <nlohmann/json.hpp>                 // remove if not using serialization yet
#include "include/RiftComponents/RiftComponents.hpp"
#include "include/RiftElements/RiftElements.hpp"      // for RiftElements::IMaterialBank
#include "include/RiftCrafting/RiftCrafting.hpp"      // for RiftCrafting::IMaterialBank

using nlohmann::json;

namespace RI = RiftInventory;
namespace RC = RiftComponents;
namespace REl = RiftElements;
namespace RCr = RiftCraft;

// --------- id counter ---------
static std::atomic<uint64_t> g_nextIid{ 1ull };
RI::ItemId RI::Inventory::NextIid() { return g_nextIid.fetch_add(1ull, std::memory_order_relaxed); }

// --------- ctor ---------
RI::Inventory::Inventory(const RC::ITriplets* trip,
    const RC::IPartsCatalog* partsCat,
    const RC::Engine* compEngine)
    : trip_(trip), partsCat_(partsCat), comp_(compEngine) {
}

// --------- queries ---------
uint32_t RI::Inventory::countMaterial(RI::MatId m) const {
    std::shared_lock lk(mtx_);
    auto it = matStacks_.find(m);
    return (it == matStacks_.end()) ? 0u : it->second;
}
uint32_t RI::Inventory::countPart(RI::PartId p) const {
    std::shared_lock lk(mtx_);
    auto it = partStacks_.find(p);
    return (it == partStacks_.end()) ? 0u : it->second;
}
bool RI::Inventory::hasEquipment(RI::ItemId iid) const {
    std::shared_lock lk(mtx_);
    return equips_.count(iid) != 0;
}

// --------- stacks ---------
void RI::Inventory::addMaterial(RI::MatId m, uint32_t qty, RI::Delta* d) {
    if (!qty) return;
    std::unique_lock lk(mtx_);
    uint32_t& cur = matStacks_[m];
    cur += qty;
    if (d) d->stacks.push_back({ 0, m, RI::Kind::Material, cur });
}
bool RI::Inventory::removeMaterial(RI::MatId m, uint32_t qty, RI::Delta* d) {
    if (!qty) return true;
    std::unique_lock lk(mtx_);
    auto it = matStacks_.find(m);
    if (it == matStacks_.end() || it->second < qty) return false;
    it->second -= qty;
    if (d) d->stacks.push_back({ 0, m, RI::Kind::Material, it->second });
    if (it->second == 0) matStacks_.erase(it);
    return true;
}

void RI::Inventory::addPart(RI::PartId p, RI::Delta* d) {
    std::unique_lock lk(mtx_);
    uint32_t& cur = partStacks_[p];
    cur += 1;
    if (d) d->stacks.push_back({ 0, (uint32_t)p, RI::Kind::Component, cur });
}
bool RI::Inventory::removePart(RI::PartId p, RI::Delta* d) {
    std::unique_lock lk(mtx_);
    auto it = partStacks_.find(p);
    if (it == std::end(partStacks_) || it->second == 0) return false;
    it->second -= 1;
    if (d) d->stacks.push_back({ 0, (uint32_t)p, RI::Kind::Component, it->second });
    if (it->second == 0) partStacks_.erase(it);
    return true;
}

// --------- equipment: assemble ---------
std::pair<RI::Status, std::optional<RI::ItemId>>
RI::Inventory::assemble(const std::string& klass,
    RI::PartId core, RI::PartId handling, RI::PartId mod,
    int playerLevel, RI::Delta* d)
{
    if (!trip_ || !partsCat_ || !comp_) return { RI::Status::INTERNAL, std::optional<RI::ItemId>() };

    {   // ensure ownership
        std::shared_lock lk(mtx_);
        if (partStacks_.count(core) == 0 || partStacks_.count(handling) == 0 || partStacks_.count(mod) == 0)
            return { RI::Status::INSUFFICIENT, std::optional<RI::ItemId>() };
    }

    RC::AssembleSpec spec{ klass, core, handling, mod };
    auto res = comp_->assemble(spec, playerLevel);
    if (res.first != RC::Status::OK || !res.second) {
        switch (res.first) {
        case RC::Status::LEVEL_FORBIDDEN:        return { RI::Status::LEVEL_FORBIDDEN,    std::optional<RI::ItemId>() };
        case RC::Status::FAMILY_MISMATCH:        return { RI::Status::FAMILY_MISMATCH,    std::optional<RI::ItemId>() };
        case RC::Status::FORM_FACTOR_MISMATCH:   return { RI::Status::FORM_FACTOR_MISMATCH,std::optional<RI::ItemId>() };
        case RC::Status::HANDEDNESS_MISMATCH:    return { RI::Status::HANDEDNESS_MISMATCH, std::optional<RI::ItemId>() };
        default:                                  return { RI::Status::BAD_INPUT,          std::optional<RI::ItemId>() };
        }
    }
    const RC::Assembled& built = *res.second;

    std::unique_lock lk(mtx_);
    auto dec = [&](RI::PartId p) -> bool {
        auto it = partStacks_.find(p);
        if (it == partStacks_.end() || it->second == 0) return false;
        if (--it->second == 0) partStacks_.erase(it);
        return true;
        };
    if (!dec(core) || !dec(handling) || !dec(mod))
        return { RI::Status::INSUFFICIENT, std::optional<RI::ItemId>() };

    RI::ItemId newIid = built.iid ? built.iid : NextIid();

    RI::ItemInstance inst;
    inst.iid = newIid;
    inst.kind = RI::Kind::Equipment;
    inst.ref_id = 0;
    inst.qty = 1;

    json meta = {
        {"class",    built.klass},
        {"core",     core},
        {"handling", handling},
        {"mod",      mod},
        {"tier",     built.tier}
    };
    inst.meta_json = meta.dump();

    equips_.emplace(inst.iid, std::move(inst));

    if (d) {
        d->removed.push_back({ 0, (uint32_t)core,     RI::Kind::Component, 0 });
        d->removed.push_back({ 0, (uint32_t)handling, RI::Kind::Component, 0 });
        d->removed.push_back({ 0, (uint32_t)mod,      RI::Kind::Component, 0 });
        d->added.push_back({ newIid, 0,             RI::Kind::Equipment, 1 });
    }
    return { RI::Status::OK, newIid };
}

// --------- equipment: swapPart ---------
std::pair<RI::Status, std::optional<RI::ItemId>>
RI::Inventory::swapPart(RI::ItemId equipIid, const std::string& slot, RI::PartId newPart,
    int playerLevel, RI::Delta* d)
{
    if (!trip_ || !partsCat_ || !comp_) return { RI::Status::INTERNAL, std::optional<RI::ItemId>() };

    std::unique_lock lk(mtx_);
    auto it = equips_.find(equipIid);
    if (it == equips_.end()) return { RI::Status::NOT_FOUND, std::optional<RI::ItemId>() };

    // own the new part?
    auto pIt = partStacks_.find(newPart);
    if (pIt == partStacks_.end() || pIt->second == 0) return { RI::Status::INSUFFICIENT, std::optional<RI::ItemId>() };

    json meta = json::parse(it->second.meta_json);
    std::string klass = meta.value("class", "");
    RI::PartId core = meta.value("core", (RI::PartId)0);
    RI::PartId handling = meta.value("handling", (RI::PartId)0);
    RI::PartId mod = meta.value("mod", (RI::PartId)0);
    uint8_t     tier = (uint8_t)meta.value("tier", 1);

    RC::Assembled cur;
    cur.iid = it->second.iid;
    cur.klass = klass;
    cur.core = core;
    cur.handling = handling;
    cur.mod = mod;
    cur.tier = tier;

    auto sw = comp_->swapPart(cur, slot, newPart, playerLevel);
    if (sw.first != RC::Status::OK || !sw.second) {
        switch (sw.first) {
        case RC::Status::LEVEL_FORBIDDEN:        return { RI::Status::LEVEL_FORBIDDEN,     std::optional<RI::ItemId>() };
        case RC::Status::FAMILY_MISMATCH:        return { RI::Status::FAMILY_MISMATCH,     std::optional<RI::ItemId>() };
        case RC::Status::FORM_FACTOR_MISMATCH:   return { RI::Status::FORM_FACTOR_MISMATCH, std::optional<RI::ItemId>() };
        case RC::Status::HANDEDNESS_MISMATCH:    return { RI::Status::HANDEDNESS_MISMATCH,  std::optional<RI::ItemId>() };
        default:                                  return { RI::Status::BAD_INPUT,          std::optional<RI::ItemId>() };
        }
    }
    const RC::Assembled& built = *sw.second;

    // consume new part, return old part
    pIt->second -= 1;
    if (pIt->second == 0) partStacks_.erase(pIt);

    RI::PartId old = (slot == "CORE" ? core : (slot == "HANDLING" ? handling : mod));
    partStacks_[old] += 1;

    // update meta
    if (slot == "CORE")           meta["core"] = newPart;
    else if (slot == "HANDLING")  meta["handling"] = newPart;
    else                          meta["mod"] = newPart;
    meta["tier"] = built.tier;
    it->second.meta_json = meta.dump();

    if (d) {
        d->removed.push_back({ 0, (uint32_t)newPart, RI::Kind::Component, 0 });
        d->added.push_back({ 0, (uint32_t)old,     RI::Kind::Component, 1 });
        d->stacks.push_back({ equipIid, 0,          RI::Kind::Equipment, 1 });
    }
    return { RI::Status::OK, equipIid };
}

// --------- equipment: dismantle ---------
RI::Status RI::Inventory::dismantle(RI::ItemId equipIid, RI::Delta* d) {
    std::unique_lock lk(mtx_);
    auto it = equips_.find(equipIid);
    if (it == equips_.end()) return RI::Status::NOT_FOUND;

    json meta = json::parse(it->second.meta_json);
    RI::PartId core = meta.value("core", (RI::PartId)0);
    RI::PartId handling = meta.value("handling", (RI::PartId)0);
    RI::PartId mod = meta.value("mod", (RI::PartId)0);

    partStacks_[core] += 1;
    partStacks_[handling] += 1;
    partStacks_[mod] += 1;

    if (d) {
        d->added.push_back({ 0, (uint32_t)core,     RI::Kind::Component, 1 });
        d->added.push_back({ 0, (uint32_t)handling, RI::Kind::Component, 1 });
        d->added.push_back({ 0, (uint32_t)mod,      RI::Kind::Component, 1 });
        d->removed.push_back({ equipIid, 0,           RI::Kind::Equipment, 0 });
    }
    equips_.erase(it);
    return RI::Status::OK;
}

// ---- Consumables / Blueprints ----
void RI::Inventory::addConsumable(RI::DefId dId, uint32_t qty, RI::Delta* d) {
    if (!qty) return;
    std::unique_lock lk(mtx_);
    uint32_t& cur = consStacks_[dId];
    cur += qty;
    if (d) d->stacks.push_back({ 0, dId, RI::Kind::Consumable, cur });
}
bool RI::Inventory::useConsumable(RI::DefId dId, uint32_t qty, RI::Delta* d) {
    if (!qty) return true;
    std::unique_lock lk(mtx_);
    auto it = consStacks_.find(dId);
    if (it == consStacks_.end() || it->second < qty) return false;
    it->second -= qty;
    if (d) d->stacks.push_back({ 0, dId, RI::Kind::Consumable, it->second });
    if (it->second == 0) consStacks_.erase(it);
    return true;
}
void RI::Inventory::addBlueprint(RI::DefId dId, uint32_t qty, RI::Delta* d) {
    if (!qty) return;
    std::unique_lock lk(mtx_);
    uint32_t& cur = blueprintStacks_[dId];
    cur += qty;
    if (d) d->stacks.push_back({ 0, dId, RI::Kind::Blueprint, cur });
}
bool RI::Inventory::removeBlueprint(RI::DefId dId, uint32_t qty, RI::Delta* d) {
    if (!qty) return true;
    std::unique_lock lk(mtx_);
    auto it = blueprintStacks_.find(dId);
    if (it == blueprintStacks_.end() || it->second < qty) return false;
    it->second -= qty;
    if (d) d->stacks.push_back({ 0, dId, RI::Kind::Blueprint, it->second });
    if (it->second == 0) blueprintStacks_.erase(it);
    return true;
}

// ---- Serialization helpers ----
std::string RI::Inventory::toJson() const {
    std::shared_lock lk(mtx_);
    json j;
    j["mats"] = json::object();
    j["cons"] = json::object();
    j["blue"] = json::object();
    j["equips"] = json::array();

    for (auto& kv : matStacks_)       j["mats"][std::to_string(kv.first)] = kv.second;
    for (auto& kv : consStacks_)      j["cons"][std::to_string(kv.first)] = kv.second;
    for (auto& kv : blueprintStacks_) j["blue"][std::to_string(kv.first)] = kv.second;

    for (auto& kv : equips_) {
        json e;
        e["iid"] = kv.first;
        e["meta"] = json::parse(kv.second.meta_json);
        j["equips"].push_back(e);
    }
    return j.dump();
}
bool RI::Inventory::fromJson(const std::string& s) {
    json j = json::parse(s);
    std::unique_lock lk(mtx_);
    matStacks_.clear();
    consStacks_.clear();
    blueprintStacks_.clear();
    equips_.clear();

    if (j.contains("mats"))
        for (auto it = j["mats"].begin(); it != j["mats"].end(); ++it)
            matStacks_[(RI::MatId)std::stoul(it.key())] = it.value().get<uint32_t>();
    if (j.contains("cons"))
        for (auto it = j["cons"].begin(); it != j["cons"].end(); ++it)
            consStacks_[(RI::DefId)std::stoul(it.key())] = it.value().get<uint32_t>();
    if (j.contains("blue"))
        for (auto it = j["blue"].begin(); it != j["blue"].end(); ++it)
            blueprintStacks_[(RI::DefId)std::stoul(it.key())] = it.value().get<uint32_t>();
    if (j.contains("equips") && j["equips"].is_array()) {
        for (auto& e : j["equips"]) {
            RI::ItemInstance inst;
            inst.iid = e.value("iid", (uint64_t)NextIid());
            inst.kind = RI::Kind::Equipment;
            inst.ref_id = 0;
            inst.qty = 1;
            inst.meta_json = e["meta"].dump();
            equips_.emplace(inst.iid, std::move(inst));
        }
    }
    return true;
}

// --------- MaterialBankAdapter (keep impl here to see full base interfaces) ---------
class MaterialBankAdapterImpl final
    : public REl::IMaterialBank           // RiftElements
    , public RCr::IMaterialBank           // RiftCrafting
{
public:
    explicit MaterialBankAdapterImpl(RI::Inventory& inv) : inv_(inv) {}

    // ----- Elements-style API -----
    int  countElement(uint32_t e) const override {
        return (int)inv_.countMaterial((RI::MatId)e);
    }
    bool consumeElement(uint32_t e, int qty) override {
        if (qty >= 0) return inv_.removeMaterial((RI::MatId)e, (uint32_t)qty, nullptr);
        inv_.addMaterial((RI::MatId)e, (uint32_t)(-qty), nullptr);
        return true;
    }

    // ----- Materials API (Elements) -----
    int  countMaterial(uint32_t m) const override {
        return (int)inv_.countMaterial((RI::MatId)m);
    }
    bool consumeMaterial(uint32_t m, int qty) override {
        if (qty >= 0) return inv_.removeMaterial((RI::MatId)m, (uint32_t)qty, nullptr);
        inv_.addMaterial((RI::MatId)m, (uint32_t)(-qty), nullptr);
        return true;
    }
    bool grantMaterial(uint32_t m, int qty) override {
        inv_.addMaterial((RI::MatId)m, (uint32_t)qty, nullptr);
        return true;
    }

    // ----- Crafting-style API (RCr::IMaterialBank requires these) -----
    int  count(RCr::MaterialId m) const override {
        return (int)inv_.countMaterial((RI::MatId)m);
    }
    bool consume(RCr::MaterialId m, int qty) override {
        if (qty >= 0) return inv_.removeMaterial((RI::MatId)m, (uint32_t)qty, nullptr);
        inv_.addMaterial((RI::MatId)m, (uint32_t)(-qty), nullptr);
        return true;
    }
    bool grant(RCr::MaterialId m, int qty) override {
        if (qty >= 0) {
            inv_.addMaterial((RI::MatId)m, (uint32_t)qty, nullptr);
            return true;
        }
        // if a negative grant shows up, treat as consume
        return inv_.removeMaterial((RI::MatId)m, (uint32_t)(-qty), nullptr);
    }

private:
    RI::Inventory& inv_;
};


// Small wrapper that can be returned by value from Inventory::makeMaterialBank()
class RI::MaterialBankAdapter {
public:
    explicit MaterialBankAdapter(RI::Inventory& inv)
        : impl_(std::make_shared<MaterialBankAdapterImpl>(inv)) {
    }

    operator REl::IMaterialBank& () { return *impl_; }
    operator RCr::IMaterialBank& () { return *impl_; }

private:
    std::shared_ptr<MaterialBankAdapterImpl> impl_;
};

RI::MaterialBankAdapter RI::Inventory::makeMaterialBank() {
    return MaterialBankAdapter(*this);
}
