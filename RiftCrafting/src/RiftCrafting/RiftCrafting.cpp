#include "pch.h"
#include "../../include/RiftCrafting/RiftCrafting.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

#if defined(RIFTCRAFT_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>
using nlohmann::json;
#endif

namespace RiftCraft {

    static inline std::string normUpper(std::string s) {
        for (char& ch : s) ch = (char)std::toupper((unsigned char)ch);
        return s;
    }

    static inline std::string normCat(const std::string& c) {
        std::string r; r.reserve(c.size());
        for (char ch : c) r.push_back((char)std::toupper((unsigned char)ch));
        return r;
    }

    static inline std::uint64_t appendU64LE(std::uint64_t h, std::uint64_t v) noexcept {
        unsigned char b[8] = {
            (unsigned char)(v & 0xFFu),
            (unsigned char)((v >> 8) & 0xFFu),
            (unsigned char)((v >> 16) & 0xFFu),
            (unsigned char)((v >> 24) & 0xFFu),
            (unsigned char)((v >> 32) & 0xFFu),
            (unsigned char)((v >> 40) & 0xFFu),
            (unsigned char)((v >> 48) & 0xFFu),
            (unsigned char)((v >> 56) & 0xFFu),
        };
        return RF::Fnv1a64Append(h, std::string_view((const char*)b, 8));
    }

    static inline std::uint64_t appendU32LE(std::uint64_t h, std::uint32_t v) noexcept {
        unsigned char b[4] = {
            (unsigned char)(v & 0xFFu),
            (unsigned char)((v >> 8) & 0xFFu),
            (unsigned char)((v >> 16) & 0xFFu),
            (unsigned char)((v >> 24) & 0xFFu),
        };
        return RF::Fnv1a64Append(h, std::string_view((const char*)b, 4));
    }

    static inline std::uint64_t appendI32LE(std::uint64_t h, int v) noexcept {
        return appendU32LE(h, (std::uint32_t)v);
    }

    static inline std::uint64_t appendStr(std::uint64_t h, std::string_view s) noexcept {
        h = appendU32LE(h, (std::uint32_t)s.size());
        return RF::Fnv1a64Append(h, s);
    }

    static inline std::uint64_t KeyT3(const std::vector<std::string>& coreParticles, int voidPlusUnits) {
        std::vector<std::string> c = coreParticles;
        for (auto& s : c) s = normUpper(s);
        std::sort(c.begin(), c.end());

        std::uint64_t h = RF::Fnv1a64("RiftCraft:T3:");
        h = appendU32LE(h, (std::uint32_t)c.size());
        for (auto& s : c) h = appendStr(h, s);

        h = appendI32LE(h, std::max(0, voidPlusUnits));
        return h;
    }

    static inline std::uint64_t KeyMix(const std::vector<MaterialId>& ids, const std::string& catalyst) {
        std::vector<MaterialId> v = ids;
        std::sort(v.begin(), v.end());

        const std::string cat = normCat(catalyst);

        std::uint64_t h = RF::Fnv1a64("RiftCraft:MIX:");
        h = appendU32LE(h, (std::uint32_t)v.size());
        for (auto id : v) h = appendU32LE(h, id);

        h = appendStr(h, cat);
        return h;
    }

    static inline std::uint64_t KeyFuse(PartId a, PartId b) {
        const std::uint64_t lo = std::min<std::uint64_t>(a, b);
        const std::uint64_t hi = std::max<std::uint64_t>(a, b);

        std::uint64_t h = RF::Fnv1a64("RiftCraft:FUSE:");
        h = appendU64LE(h, lo);
        h = appendU64LE(h, hi);
        return h;
    }

    struct Registry::Impl {
        std::unordered_map<std::uint64_t, MaterialId> t3_map;
        std::unordered_map<std::uint64_t, MaterialId> t4_bonds; // (base<<32)|rfe
        std::unordered_map<std::uint64_t, MaterialId> mix_map;
        std::unordered_map<std::uint64_t, PartId>     fuse_map;

        mutable std::shared_mutex mtx;
        std::uint64_t ver{ 0 };
    };

    Registry::Registry() : impl_(new Impl()) {}
    Registry::~Registry() { delete impl_; impl_ = nullptr; }

    Registry::Registry(Registry&& o) noexcept : impl_(o.impl_) { o.impl_ = nullptr; }

    Registry& Registry::operator=(Registry&& o) noexcept {
        if (this == &o) return *this;
        delete impl_;
        impl_ = o.impl_;
        o.impl_ = nullptr;
        return *this;
    }

    void Registry::clear() {
        if (!impl_) impl_ = new Impl();
        std::unique_lock lk(impl_->mtx);
        impl_->t3_map.clear();
        impl_->t4_bonds.clear();
        impl_->mix_map.clear();
        impl_->fuse_map.clear();
        impl_->ver++;
    }

    template <class MapT, class KeyT>
    static void takeSmallestKeys(const MapT& m, std::array<KeyT, 8>& out, size_t& outN) {
        outN = 0;
        for (auto& kv : m) {
            const KeyT k = (KeyT)kv.first;
            if (outN < out.size()) {
                out[outN++] = k;
                if (outN == out.size()) std::sort(out.begin(), out.end());
                continue;
            }
            if (k >= out.back()) continue;
            out.back() = k;
            for (int i = (int)out.size() - 1; i > 0; --i) {
                if (out[i] < out[i - 1]) std::swap(out[i], out[i - 1]);
                else break;
            }
        }
        if (outN < out.size()) std::sort(out.begin(), out.begin() + (int)outN);
    }

    std::uint64_t Registry::versionHash() const {
        if (!impl_) return 0;
        std::shared_lock lk(impl_->mtx);

        std::uint64_t h = RF::Fnv1a64("RiftCraft:RegistryV1:");
        h = appendU64LE(h, (std::uint64_t)impl_->t3_map.size());
        h = appendU64LE(h, (std::uint64_t)impl_->t4_bonds.size());
        h = appendU64LE(h, (std::uint64_t)impl_->mix_map.size());
        h = appendU64LE(h, (std::uint64_t)impl_->fuse_map.size());

        std::array<std::uint64_t, 8> keys{};
        size_t n = 0;

        takeSmallestKeys(impl_->t4_bonds, keys, n);
        for (size_t i = 0; i < n; ++i) {
            const auto it = impl_->t4_bonds.find(keys[i]);
            h = appendU64LE(h, keys[i]);
            h = appendU32LE(h, it->second);
        }

        takeSmallestKeys(impl_->fuse_map, keys, n);
        for (size_t i = 0; i < n; ++i) {
            const auto it = impl_->fuse_map.find(keys[i]);
            h = appendU64LE(h, keys[i]);
            h = appendU64LE(h, it->second);
        }

        takeSmallestKeys(impl_->t3_map, keys, n);
        for (size_t i = 0; i < n; ++i) {
            const auto it = impl_->t3_map.find(keys[i]);
            h = appendU64LE(h, keys[i]);
            h = appendU32LE(h, it->second);
        }

        takeSmallestKeys(impl_->mix_map, keys, n);
        for (size_t i = 0; i < n; ++i) {
            const auto it = impl_->mix_map.find(keys[i]);
            h = appendU64LE(h, keys[i]);
            h = appendU32LE(h, it->second);
        }

        return h;
    }

    void Registry::swapIn(Registry&& other) {
        if (this == &other) return;
        if (!impl_) impl_ = new Impl();
        if (!other.impl_) other.impl_ = new Impl();

        std::unique_lock lk(impl_->mtx);
        impl_->t3_map = std::move(other.impl_->t3_map);
        impl_->t4_bonds = std::move(other.impl_->t4_bonds);
        impl_->mix_map = std::move(other.impl_->mix_map);
        impl_->fuse_map = std::move(other.impl_->fuse_map);
        impl_->ver++;
    }

    std::optional<MaterialId>
        Registry::t3_riftforged_out(const std::vector<std::string>& coreParticles, int voidPlusUnits) const {
        if (!impl_) return std::nullopt;
        const std::uint64_t key = KeyT3(coreParticles, voidPlusUnits);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->t3_map.find(key);
        if (it == impl_->t3_map.end()) return std::nullopt;
        return it->second;
    }

    std::optional<MaterialId>
        Registry::t4_bond_out(MaterialId base, MaterialId rfe) const {
        if (!impl_) return std::nullopt;
        const std::uint64_t key = (std::uint64_t(base) << 32) | std::uint64_t(rfe);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->t4_bonds.find(key);
        if (it == impl_->t4_bonds.end()) return std::nullopt;
        return it->second;
    }

    std::optional<MaterialId>
        Registry::mix_out(const std::vector<MaterialId>& inBars, const std::string& catalyst) const {
        if (!impl_) return std::nullopt;
        const std::uint64_t key = KeyMix(inBars, catalyst);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->mix_map.find(key);
        if (it == impl_->mix_map.end()) return std::nullopt;
        return it->second;
    }

    std::optional<PartId>
        Registry::fuse_part_out(PartId a, PartId b) const {
        if (!impl_) return std::nullopt;
        const std::uint64_t key = KeyFuse(a, b);
        std::shared_lock lk(impl_->mtx);
        auto it = impl_->fuse_map.find(key);
        if (it == impl_->fuse_map.end()) return std::nullopt;
        return it->second;
    }

#if defined(RIFTCRAFT_ENABLE_JSON)

    static MaterialId MatIdFromJsonStr(const std::string& s) {
        if (s.rfind("MAT:", 0) == 0) return MaterialIdFromQualified(s);
        return MaterialIdFromUnqualified(s);
    }

    static PartId PartIdFromJsonStr(const std::string& s) {
        if (s.rfind("PART:", 0) == 0) return PartIdFromQualified(s);
        return PartIdFromUnqualified(s);
    }

    static bool readPartId(const json& v, PartId& out) {
        if (v.is_string()) { out = PartIdFromJsonStr(v.get<std::string>()); return true; }
        if (v.is_number_unsigned()) { out = v.get<std::uint64_t>(); return true; }
        return false;
    }

    bool Registry::loadFromJson(const std::string& bars_v1_path,
        const std::string& comp_fusion_path)
    {
        Registry tmp;
        tmp.clear();

        {
            std::ifstream f(bars_v1_path);
            if (!f) { std::cerr << "[RiftCraft] open failed: " << bars_v1_path << "\n"; return false; }
            json j; try { f >> j; }
            catch (const std::exception& e) { std::cerr << "[RiftCraft] parse error: " << e.what() << "\n"; return false; }

            if (j.contains("t3_riftforged_elements") && j["t3_riftforged_elements"].is_array()) {
                for (auto& x : j["t3_riftforged_elements"]) {
                    const auto& in = x.at("in");
                    std::vector<std::string> core = in.at("core").get<std::vector<std::string>>();
                    const int voi = in.value("void_plus", 1);
                    const std::string outStr = x.at("out").get<std::string>();
                    const MaterialId outId = MatIdFromJsonStr(outStr);
                    const std::uint64_t key = KeyT3(core, voi);
                    tmp.impl_->t3_map[key] = outId;
                }
            }

            if (j.contains("t4_alloy_bonds") && j["t4_alloy_bonds"].is_array()) {
                for (auto& x : j["t4_alloy_bonds"]) {
                    MaterialId base = 0, rfe = 0, out = 0;

                    if (x.contains("in")) {
                        const auto& in = x["in"];
                        if (in.contains("ore"))   base = MatIdFromJsonStr(in["ore"].get<std::string>());
                        if (in.contains("plank")) base = MatIdFromJsonStr(in["plank"].get<std::string>());
                        if (in.contains("rfe"))   rfe = MatIdFromJsonStr(in["rfe"].get<std::string>());
                        if (in.contains("rfr"))   rfe = MatIdFromJsonStr(in["rfr"].get<std::string>());
                    }
                    out = MatIdFromJsonStr(x.at("out").get<std::string>());

                    const std::uint64_t key = (std::uint64_t(base) << 32) | std::uint64_t(rfe);
                    tmp.impl_->t4_bonds[key] = out;
                }
            }

            auto ingestMix = [&](const char* keyName, const char* defaultCat) {
                if (!j.contains(keyName) || !j[keyName].is_array()) return;
                for (auto& x : j[keyName]) {
                    std::vector<MaterialId> inputs;

                    if (x.contains("in") && x["in"].is_object()) {
                        const auto& in = x["in"];
                        if (in.contains("bars")) {
                            for (auto& s : in["bars"]) inputs.push_back(MatIdFromJsonStr(s.get<std::string>()));
                        }
                        if (in.contains("composites")) {
                            for (auto& s : in["composites"]) inputs.push_back(MatIdFromJsonStr(s.get<std::string>()));
                        }
                        if (in.contains("hyper")) {
                            inputs.push_back(MatIdFromJsonStr(in["hyper"].get<std::string>()));
                        }
                    }

                    const std::string cat = x.contains("catalyst")
                        ? x["catalyst"].get<std::string>()
                        : std::string(defaultCat);

                    const MaterialId outId = MatIdFromJsonStr(x.at("out").get<std::string>());
                    const std::uint64_t key = KeyMix(inputs, cat);
                    tmp.impl_->mix_map[key] = outId;
                }
                };

            ingestMix("t5_superalloy", "RIF");
            ingestMix("t6_hyperalloy", "VOI");
            ingestMix("t7_divine", "VAE+UMB");
        }

        {
            std::ifstream f(comp_fusion_path);
            if (!f) { std::cerr << "[RiftCraft] open failed: " << comp_fusion_path << "\n"; return false; }
            json j; try { f >> j; }
            catch (const std::exception& e) { std::cerr << "[RiftCraft] parse error: " << e.what() << "\n"; return false; }

            if (j.contains("recipes") && j["recipes"].is_array()) {
                for (auto& r : j["recipes"]) {
                    if (!r.contains("out") || !r.contains("in")) continue;

                    PartId outId = 0;
                    {
                        const auto& o = r["out"];
                        if (o.is_object() && o.contains("id")) {
                            if (!readPartId(o["id"], outId)) continue;
                        }
                        else if (o.is_string()) {
                            outId = PartIdFromJsonStr(o.get<std::string>());
                        }
                        else if (o.is_number_unsigned()) {
                            outId = o.get<std::uint64_t>();
                        }
                        else continue;
                    }

                    PartId a = 0, b = 0;
                    const auto& in = r["in"];

                    bool ok = false;
                    if (in.is_array() && in.size() == 2) {
                        ok = readPartId(in[0], a) && readPartId(in[1], b);
                    }
                    else if (in.is_object()) {
                        if (in.contains("parts") && in["parts"].is_array() && in["parts"].size() == 2) {
                            ok = readPartId(in["parts"][0], a) && readPartId(in["parts"][1], b);
                        }
                        else if (in.contains("a") && in.contains("b")) {
                            ok = readPartId(in["a"], a) && readPartId(in["b"], b);
                        }
                    }

                    if (!ok) continue;

                    const std::uint64_t key = KeyFuse(a, b);
                    tmp.impl_->fuse_map[key] = outId;
                }
            }
        }

        swapIn(std::move(tmp));
        return true;
    }

#else

    bool Registry::loadFromJson(const std::string&, const std::string&) {
        std::cerr << "[RiftCraft] loader disabled; build with RIFTCRAFT_ENABLE_JSON\n";
        return false;
    }

#endif

    static bool stationAllowed(const std::string& need, const std::string& st) {
        const auto N = normCat(need), S = normCat(st);
        return N == S;
    }

    Status Engine::craftT3(IMaterialBank& mb, IParticleBank& pb,
        const std::vector<std::string>& coreParticles,
        int voidPlusUnits, const Gate& g,
        MaterialId& out)
    {
        if (!R_) return Status::BANK_ERROR;
        if (!stationAllowed("RIFTFORGE", g.station)) return Status::FORBIDDEN_STATION;
        if (g.RL < 30) return Status::RL_FORBIDDEN;

        auto outOpt = R_->t3_riftforged_out(coreParticles, voidPlusUnits);
        if (!outOpt) return Status::UNKNOWN_RECIPE;

        std::unordered_map<std::string, int> need;
        for (auto& p : coreParticles) need[normCat(p)]++;
        need["VOI"] += std::max(0, voidPlusUnits);

        for (auto& kv : need) if (pb.count(kv.first) < kv.second) return Status::INSUFFICIENT_INPUT;
        for (auto& kv : need) if (!pb.consume(kv.first, kv.second)) return Status::BANK_ERROR;
        if (!mb.grant(*outOpt, 1)) return Status::BANK_ERROR;

        out = *outOpt;
        return Status::OK;
    }

    Status Engine::craftT4(IMaterialBank& mb,
        MaterialId base, MaterialId rfe, const Gate& g,
        MaterialId& out)
    {
        if (!R_) return Status::BANK_ERROR;
        if (!stationAllowed("FORGE", g.station)) return Status::FORBIDDEN_STATION;
        if (g.RL < 40) return Status::RL_FORBIDDEN;

        auto o = R_->t4_bond_out(base, rfe);
        if (!o) return Status::UNKNOWN_RECIPE;

        if (mb.count(base) < 1 || mb.count(rfe) < 1) return Status::INSUFFICIENT_INPUT;
        if (!mb.consume(base, 1)) return Status::BANK_ERROR;
        if (!mb.consume(rfe, 1)) { mb.consume(base, -1); return Status::BANK_ERROR; }
        if (!mb.grant(*o, 1)) { mb.consume(base, -1); mb.consume(rfe, -1); return Status::BANK_ERROR; }

        out = *o;
        return Status::OK;
    }

    Status Engine::craftMix(IMaterialBank& mb,
        const std::vector<MaterialId>& inBars,
        const std::string& catalyst, const Gate& g,
        MaterialId& out)
    {
        if (!R_) return Status::BANK_ERROR;

        const auto CAT = normCat(catalyst);
        if (CAT == "RIF" || CAT == "UMB") {
            if (!stationAllowed("RIFTFORGE", g.station)) return Status::FORBIDDEN_STATION;
            if (g.RL < 60) return Status::RL_FORBIDDEN;
        }
        else if (CAT == "VOI") {
            if (!stationAllowed("P_FORGE", g.station)) return Status::FORBIDDEN_STATION;
            if (g.RL < 80) return Status::RL_FORBIDDEN;
        }
        else if (CAT == "VAE" || CAT == "VAE+UMB") {
            if (!stationAllowed("GODFORGE", g.station)) return Status::FORBIDDEN_STATION;
            if (g.RL < 100) return Status::RL_FORBIDDEN;
        }

        auto o = R_->mix_out(inBars, catalyst);
        if (!o) return Status::UNKNOWN_RECIPE;

        for (auto m : inBars) if (mb.count(m) < 1) return Status::INSUFFICIENT_INPUT;

        size_t consumed = 0;
        for (auto m : inBars) {
            if (!mb.consume(m, 1)) {
                for (size_t i = 0; i < consumed; ++i) mb.consume(inBars[i], -1);
                return Status::BANK_ERROR;
            }
            consumed++;
        }

        if (!mb.grant(*o, 1)) {
            for (auto m : inBars) mb.consume(m, -1);
            return Status::BANK_ERROR;
        }

        out = *o;
        return Status::OK;
    }

    Status Engine::fusePart(PartId a, PartId b, const Gate& g, PartId& out) {
        (void)g;
        if (!R_) return Status::BANK_ERROR;
        auto o = R_->fuse_part_out(a, b);
        if (!o) return Status::UNKNOWN_RECIPE;
        out = *o;
        return Status::OK;
    }

} // namespace RiftCraft
