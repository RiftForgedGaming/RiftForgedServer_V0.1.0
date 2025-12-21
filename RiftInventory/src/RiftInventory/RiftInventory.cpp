// File: RiftInventory.cpp
#include "pch.h"
#include "../../include/RiftInventory/RiftInventory.hpp"

#include "include/RiftComponents/RiftComponents.hpp"

#include <sstream>
#include <algorithm>
#include <cstring>
#include <cctype>

namespace RiftInventory {

    static std::atomic<std::uint64_t> gNextIid{ 1 };

    static inline void PushStack(Delta* d, Kind k, std::uint64_t ref, std::uint32_t qty) {
        if (!d) return;
        d->stacks.push_back(DeltaRow{ 0, ref, k, qty });
    }

    static inline void PushAdded(Delta* d, ItemId iid, Kind k, std::uint64_t ref, std::uint32_t qty) {
        if (!d) return;
        d->added.push_back(DeltaRow{ iid, ref, k, qty });
    }

    static inline void PushRemoved(Delta* d, ItemId iid, Kind k, std::uint64_t ref, std::uint32_t qty) {
        if (!d) return;
        d->removed.push_back(DeltaRow{ iid, ref, k, qty });
    }

    static inline bool EqNoCase(const std::string& a, const char* b) {
        const size_t n = std::strlen(b);
        if (a.size() != n) return false;
        for (size_t i = 0; i < n; ++i) {
            const char x = (char)std::tolower((unsigned char)a[i]);
            const char y = (char)std::tolower((unsigned char)b[i]);
            if (x != y) return false;
        }
        return true;
    }

    static std::string EncodeEquipMeta(const RiftComponents::Assembled& a) {
        std::ostringstream ss;
        ss << "klass=" << a.klass
            << ";tier=" << int(a.tier)
            << ";core=" << a.core
            << ";handling=" << a.handling
            << ";mod=" << a.mod;
        return ss.str();
    }

    static bool DecodeEquipMeta(const std::string& meta,
        std::string& outKlass,
        std::uint8_t& outTier,
        PartId& outCore,
        PartId& outHandling,
        PartId& outMod)
    {
        outKlass.clear();
        outTier = 0;
        outCore = 0;
        outHandling = 0;
        outMod = 0;

        auto readKV = [&](const char* key, std::string& out) -> bool {
            const size_t klen = std::strlen(key);
            const size_t pos0 = meta.find(key);
            if (pos0 == std::string::npos) return false;
            const size_t pos = pos0 + klen;
            const size_t end = meta.find(';', pos);
            out = meta.substr(pos, (end == std::string::npos) ? std::string::npos : (end - pos));
            return true;
            };

        std::string tierS, coreS, handlingS, modS;
        if (!readKV("klass=", outKlass)) return false;
        if (!readKV("tier=", tierS)) return false;
        if (!readKV("core=", coreS)) return false;
        if (!readKV("handling=", handlingS)) return false;
        if (!readKV("mod=", modS)) return false;

        const int t = std::stoi(tierS);
        outTier = (std::uint8_t)((t < 0) ? 0 : (t > 255 ? 255 : t));
        outCore = (PartId)std::stoull(coreS);
        outHandling = (PartId)std::stoull(handlingS);
        outMod = (PartId)std::stoull(modS);
        return true;
    }

    static Status MapCompStatus(RiftComponents::Status s) {
        using CS = RiftComponents::Status;
        switch (s) {
        case CS::OK: return Status::OK;
        case CS::UNKNOWN_CLASS: return Status::BAD_INPUT;
        case CS::MISSING_PART: return Status::INSUFFICIENT;
        case CS::FAMILY_MISMATCH: return Status::FAMILY_MISMATCH;
        case CS::FORM_FACTOR_MISMATCH: return Status::FORM_FACTOR_MISMATCH;
        case CS::HANDEDNESS_MISMATCH: return Status::HANDEDNESS_MISMATCH;
        case CS::LEVEL_FORBIDDEN: return Status::LEVEL_FORBIDDEN;
        default: return Status::INTERNAL;
        }
    }

    Inventory::Inventory(const RiftComponents::ITriplets* trip,
        const RiftComponents::IPartsCatalog* partsCat,
        const RiftComponents::Engine* compEngine)
        : trip_(trip), partsCat_(partsCat), comp_(compEngine) {
    }

    ItemId Inventory::NextIid() {
        return gNextIid.fetch_add(1, std::memory_order_relaxed);
    }

    std::uint32_t Inventory::countMaterial(MatId m) const {
        std::shared_lock lk(mtx_);
        auto it = matStacks_.find(m);
        return (it == matStacks_.end()) ? 0u : it->second;
    }

    std::uint32_t Inventory::countPart(PartId p) const {
        std::shared_lock lk(mtx_);
        auto it = partStacks_.find(p);
        return (it == partStacks_.end()) ? 0u : it->second;
    }

    std::uint32_t Inventory::countConsumable(DefId d) const {
        std::shared_lock lk(mtx_);
        auto it = consStacks_.find(d);
        return (it == consStacks_.end()) ? 0u : it->second;
    }

    std::uint32_t Inventory::countBlueprint(DefId d) const {
        std::shared_lock lk(mtx_);
        auto it = blueprintStacks_.find(d);
        return (it == blueprintStacks_.end()) ? 0u : it->second;
    }

    bool Inventory::hasEquipment(ItemId iid) const {
        std::shared_lock lk(mtx_);
        return equips_.find(iid) != equips_.end();
    }

    std::optional<ItemInstance> Inventory::getEquipment(ItemId iid) const {
        std::shared_lock lk(mtx_);
        auto it = equips_.find(iid);
        if (it == equips_.end()) return std::nullopt;
        return it->second;
    }

    void Inventory::addMaterial(MatId m, std::uint32_t qty, Delta* d) {
        if (qty == 0) return;
        std::unique_lock lk(mtx_);
        auto& v = matStacks_[m];
        v += qty;
        PushStack(d, Kind::Material, (std::uint64_t)m, v);
    }

    bool Inventory::removeMaterial(MatId m, std::uint32_t qty, Delta* d) {
        if (qty == 0) return true;
        std::unique_lock lk(mtx_);
        auto it = matStacks_.find(m);
        if (it == matStacks_.end() || it->second < qty) return false;
        it->second -= qty;
        const std::uint32_t now = it->second;
        if (now == 0) matStacks_.erase(it);
        PushStack(d, Kind::Material, (std::uint64_t)m, now);
        return true;
    }

    void Inventory::addPart(PartId p, std::uint32_t qty, Delta* d) {
        if (qty == 0) return;
        std::unique_lock lk(mtx_);
        auto& v = partStacks_[p];
        v += qty;
        PushStack(d, Kind::Component, (std::uint64_t)p, v);
    }

    bool Inventory::removePart(PartId p, std::uint32_t qty, Delta* d) {
        if (qty == 0) return true;
        std::unique_lock lk(mtx_);
        auto it = partStacks_.find(p);
        if (it == partStacks_.end() || it->second < qty) return false;
        it->second -= qty;
        const std::uint32_t now = it->second;
        if (now == 0) partStacks_.erase(it);
        PushStack(d, Kind::Component, (std::uint64_t)p, now);
        return true;
    }

    void Inventory::addConsumable(DefId def, std::uint32_t qty, Delta* d) {
        if (qty == 0) return;
        std::unique_lock lk(mtx_);
        auto& v = consStacks_[def];
        v += qty;
        PushStack(d, Kind::Consumable, (std::uint64_t)def, v);
    }

    bool Inventory::useConsumable(DefId def, std::uint32_t qty, Delta* d) {
        if (qty == 0) return true;
        std::unique_lock lk(mtx_);
        auto it = consStacks_.find(def);
        if (it == consStacks_.end() || it->second < qty) return false;
        it->second -= qty;
        const std::uint32_t now = it->second;
        if (now == 0) consStacks_.erase(it);
        PushStack(d, Kind::Consumable, (std::uint64_t)def, now);
        return true;
    }

    void Inventory::addBlueprint(DefId def, std::uint32_t qty, Delta* d) {
        if (qty == 0) return;
        std::unique_lock lk(mtx_);
        auto& v = blueprintStacks_[def];
        v += qty;
        PushStack(d, Kind::Blueprint, (std::uint64_t)def, v);
    }

    bool Inventory::removeBlueprint(DefId def, std::uint32_t qty, Delta* d) {
        if (qty == 0) return true;
        std::unique_lock lk(mtx_);
        auto it = blueprintStacks_.find(def);
        if (it == blueprintStacks_.end() || it->second < qty) return false;
        it->second -= qty;
        const std::uint32_t now = it->second;
        if (now == 0) blueprintStacks_.erase(it);
        PushStack(d, Kind::Blueprint, (std::uint64_t)def, now);
        return true;
    }

    std::pair<Status, std::optional<ItemId>>
        Inventory::assemble(const std::string& klass, PartId core, PartId handling, PartId mod,
            int playerLevel, Delta* d)
    {
        if (!comp_) return { Status::INTERNAL, std::nullopt };

        {
            std::unique_lock lk(mtx_);

            auto itC = partStacks_.find(core);
            auto itH = partStacks_.find(handling);
            auto itM = partStacks_.find(mod);

            const std::uint32_t haveC = (itC == partStacks_.end()) ? 0u : itC->second;
            const std::uint32_t haveH = (itH == partStacks_.end()) ? 0u : itH->second;
            const std::uint32_t haveM = (itM == partStacks_.end()) ? 0u : itM->second;

            if (haveC == 0 || haveH == 0 || haveM == 0) return { Status::INSUFFICIENT, std::nullopt };

            itC->second -= 1;
            itH->second -= 1;
            itM->second -= 1;

            if (itC->second == 0) partStacks_.erase(itC);
            if (itH->second == 0) partStacks_.erase(itH);
            if (itM->second == 0) partStacks_.erase(itM);

            PushStack(d, Kind::Component, (std::uint64_t)core, countPart(core));
            PushStack(d, Kind::Component, (std::uint64_t)handling, countPart(handling));
            PushStack(d, Kind::Component, (std::uint64_t)mod, countPart(mod));
        }

        RiftComponents::AssembleSpec spec{};
        spec.klass = klass;
        spec.core = core;
        spec.handling = handling;
        spec.mod = mod;

        auto [cs, assembled] = comp_->assemble(spec, playerLevel);
        if (cs != RiftComponents::Status::OK || !assembled) {
            std::unique_lock lk(mtx_);
            partStacks_[core] += 1;
            partStacks_[handling] += 1;
            partStacks_[mod] += 1;
            PushStack(d, Kind::Component, (std::uint64_t)core, partStacks_[core]);
            PushStack(d, Kind::Component, (std::uint64_t)handling, partStacks_[handling]);
            PushStack(d, Kind::Component, (std::uint64_t)mod, partStacks_[mod]);
            return { MapCompStatus(cs), std::nullopt };
        }

        const ItemId iid = NextIid();

        ItemInstance inst{};
        inst.iid = iid;
        inst.kind = Kind::Equipment;
        inst.ref_id = 0;
        inst.qty = 1;
        inst.meta = EncodeEquipMeta(*assembled);

        {
            std::unique_lock lk(mtx_);
            equips_[iid] = std::move(inst);
        }

        PushAdded(d, iid, Kind::Equipment, 0, 1);
        return { Status::OK, iid };
    }

    std::pair<Status, std::optional<ItemId>>
        Inventory::swapPart(ItemId equipIid, const std::string& slot, PartId newPart,
            int playerLevel, Delta* d)
    {
        if (!comp_) return { Status::INTERNAL, std::nullopt };

        ItemInstance inst;
        {
            std::shared_lock lk(mtx_);
            auto it = equips_.find(equipIid);
            if (it == equips_.end()) return { Status::NOT_FOUND, std::nullopt };
            inst = it->second;
            if (inst.kind != Kind::Equipment) return { Status::BAD_KIND, std::nullopt };
        }

        std::string klass;
        std::uint8_t tier = 0;
        PartId core = 0, handling = 0, mod = 0;
        if (!DecodeEquipMeta(inst.meta, klass, tier, core, handling, mod))
            return { Status::INTERNAL, std::nullopt };

        {
            std::unique_lock lk(mtx_);
            auto itN = partStacks_.find(newPart);
            if (itN == partStacks_.end() || itN->second == 0) return { Status::INSUFFICIENT, std::nullopt };
            itN->second -= 1;
            if (itN->second == 0) partStacks_.erase(itN);
            PushStack(d, Kind::Component, (std::uint64_t)newPart, countPart(newPart));
        }

        RiftComponents::Assembled cur{};
        cur.iid = equipIid;
        cur.tier = tier;
        cur.klass = klass;
        cur.core = core;
        cur.handling = handling;
        cur.mod = mod;

        auto [cs, outAsm] = comp_->swapPart(cur, slot, newPart, playerLevel);
        if (cs != RiftComponents::Status::OK || !outAsm) {
            std::unique_lock lk(mtx_);
            partStacks_[newPart] += 1;
            PushStack(d, Kind::Component, (std::uint64_t)newPart, partStacks_[newPart]);
            return { MapCompStatus(cs), std::nullopt };
        }

        PartId oldPart = 0;
        if (EqNoCase(slot, "CORE")) oldPart = core;
        else if (EqNoCase(slot, "HANDLING")) oldPart = handling;
        else if (EqNoCase(slot, "MOD") || EqNoCase(slot, "MODIFIER")) oldPart = mod;
        else {
            std::unique_lock lk(mtx_);
            partStacks_[newPart] += 1;
            PushStack(d, Kind::Component, (std::uint64_t)newPart, partStacks_[newPart]);
            return { Status::BAD_INPUT, std::nullopt };
        }

        {
            std::unique_lock lk(mtx_);
            partStacks_[oldPart] += 1;
            PushStack(d, Kind::Component, (std::uint64_t)oldPart, partStacks_[oldPart]);

            auto it = equips_.find(equipIid);
            if (it == equips_.end()) return { Status::NOT_FOUND, std::nullopt };
            it->second.meta = EncodeEquipMeta(*outAsm);
        }

        return { Status::OK, equipIid };
    }

    Status Inventory::dismantle(ItemId equipIid, Delta* d) {
        ItemInstance inst;
        {
            std::unique_lock lk(mtx_);
            auto it = equips_.find(equipIid);
            if (it == equips_.end()) return Status::NOT_FOUND;
            inst = std::move(it->second);
            equips_.erase(it);
        }

        std::string klass;
        std::uint8_t tier = 0;
        PartId core = 0, handling = 0, mod = 0;
        if (!DecodeEquipMeta(inst.meta, klass, tier, core, handling, mod))
            return Status::INTERNAL;

        {
            std::unique_lock lk(mtx_);
            partStacks_[core] += 1;
            partStacks_[handling] += 1;
            partStacks_[mod] += 1;

            PushStack(d, Kind::Component, (std::uint64_t)core, partStacks_[core]);
            PushStack(d, Kind::Component, (std::uint64_t)handling, partStacks_[handling]);
            PushStack(d, Kind::Component, (std::uint64_t)mod, partStacks_[mod]);
        }

        PushRemoved(d, equipIid, Kind::Equipment, 0, 1);
        return Status::OK;
    }

    std::string Inventory::toJson() const {
        std::shared_lock lk(mtx_);
        std::ostringstream ss;
        ss << "{";

        auto dumpMapU32 = [&](const char* key, const auto& mp) {
            ss << "\"" << key << "\":[";
            bool first = true;
            for (const auto& kv : mp) {
                if (!first) ss << ",";
                first = false;
                ss << "[" << (std::uint64_t)kv.first << "," << kv.second << "]";
            }
            ss << "]";
            };

        auto dumpMapU64 = [&](const char* key, const auto& mp) {
            ss << "\"" << key << "\":[";
            bool first = true;
            for (const auto& kv : mp) {
                if (!first) ss << ",";
                first = false;
                ss << "[" << (std::uint64_t)kv.first << "," << kv.second << "]";
            }
            ss << "]";
            };

        dumpMapU32("mats", matStacks_); ss << ",";
        dumpMapU64("parts", partStacks_); ss << ",";
        dumpMapU32("cons", consStacks_); ss << ",";
        dumpMapU32("blueprints", blueprintStacks_);

        ss << ",\"equips\":[";
        {
            bool first = true;
            for (const auto& kv : equips_) {
                if (!first) ss << ",";
                first = false;
                const auto& e = kv.second;
                ss << "[" << e.iid << "," << (int)e.kind << "," << e.ref_id << "," << e.qty << ",\"";
                for (char ch : e.meta) {
                    if (ch == '\\' || ch == '\"') ss << '\\';
                    ss << ch;
                }
                ss << "\"," << e.flags << "]";
            }
        }
        ss << "]";

        ss << "}";
        return ss.str();
    }

    bool Inventory::fromJson(const std::string&) {
        return false;
    }

    struct BankAdapter final : MaterialBankAdapter {
        Inventory* inv{};
        explicit BankAdapter(Inventory* i) : inv(i) {}
        std::uint32_t count(MatId m) const override { return inv->countMaterial(m); }
        bool consume(MatId m, std::uint32_t qty) override { return inv->removeMaterial(m, qty, nullptr); }
        bool grant(MatId m, std::uint32_t qty) override { inv->addMaterial(m, qty, nullptr); return true; }
    };

    std::unique_ptr<MaterialBankAdapter> Inventory::makeMaterialBank() {
        return std::make_unique<BankAdapter>(this);
    }

} // namespace RiftInventory
