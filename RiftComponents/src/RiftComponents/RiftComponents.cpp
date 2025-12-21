#include "pch.h"
#include "../../include/RiftComponents/RiftComponents.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <iostream>
#include <memory>
#include <unordered_map>

#if defined(RIFTCOMPONENTS_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>
#endif

namespace RiftComponents {

    static std::uint8_t clampTier(int t) {
        if (t < 0) t = 0;
        if (t > 7) t = 7;
        return static_cast<std::uint8_t>(t);
    }

    static std::uint8_t computeTier(std::uint8_t coreT, std::uint8_t handT, std::uint8_t modT,
        float wC, float wH, float wM) {
        const double s = double(coreT) * wC + double(handT) * wH + double(modT) * wM;
        return clampTier(int(std::ceil(s)));
    }

    static bool equalNoCase(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            const char x = (char)std::tolower((unsigned char)a[i]);
            const char y = (char)std::tolower((unsigned char)b[i]);
            if (x != y) return false;
        }
        return true;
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
        return RF::Fnv1a64Append(h, std::string_view(reinterpret_cast<const char*>(b), 8));
    }

    static inline std::uint64_t appendU32LE(std::uint64_t h, std::uint32_t v) noexcept {
        unsigned char b[4] = {
            (unsigned char)(v & 0xFFu),
            (unsigned char)((v >> 8) & 0xFFu),
            (unsigned char)((v >> 16) & 0xFFu),
            (unsigned char)((v >> 24) & 0xFFu),
        };
        return RF::Fnv1a64Append(h, std::string_view(reinterpret_cast<const char*>(b), 4));
    }

    static inline std::uint64_t appendU8(std::uint64_t h, std::uint8_t v) noexcept {
        const unsigned char b = (unsigned char)v;
        return RF::Fnv1a64Append(h, std::string_view(reinterpret_cast<const char*>(&b), 1));
    }

    static inline ItemId MakeItemIdV1(std::string_view klass, PartId core, PartId handling, PartId mod, std::uint8_t tier) noexcept {
        std::uint64_t h = RF::Fnv1a64("ITEMV1:");
        h = appendU32LE(h, (std::uint32_t)klass.size());
        h = RF::Fnv1a64Append(h, klass);
        h = appendU64LE(h, core);
        h = appendU64LE(h, handling);
        h = appendU64LE(h, mod);
        h = appendU8(h, tier);
        return h;
    }

#if defined(RIFTCOMPONENTS_ENABLE_JSON)
    using nlohmann::json;

    class JsonTriplets final : public ITriplets {
    public:
        bool load(const std::string& tripletsPath) {
            std::ifstream f(tripletsPath);
            if (!f) { std::cerr << "[RiftComponents] open failed: " << tripletsPath << "\n"; return false; }
            json j; try { f >> j; }
            catch (const std::exception& e) { std::cerr << "[RiftComponents] parse error " << e.what() << "\n"; return false; }

            if (!j.contains("classes") || !j["classes"].is_array()) {
                std::cerr << "[RiftComponents] missing classes[]\n"; return false;
            }

            for (auto& cj : j["classes"]) {
                TripletSpec ts{};
                ts.klass = cj.at("class").get<std::string>();
                auto parts = cj.at("parts");
                if (!parts.is_array() || parts.size() != 3) {
                    std::cerr << "[RiftComponents] class " << ts.klass << " bad parts size\n"; return false;
                }
                ts.parts[0] = TripletSlot{ parts[0].at("slot").get<std::string>(), parts[0].at("family").get<std::string>() };
                ts.parts[1] = TripletSlot{ parts[1].at("slot").get<std::string>(), parts[1].at("family").get<std::string>() };
                ts.parts[2] = TripletSlot{ parts[2].at("slot").get<std::string>(), parts[2].at("family").get<std::string>() };

                if (cj.contains("tier_weighting")) {
                    const auto& tw = cj["tier_weighting"];
                    ts.wCore = tw.value("CORE", 0.5f);
                    ts.wHandling = tw.value("HANDLING", 0.3f);
                    ts.wMod = tw.value("MODIFIER", 0.2f);
                }
                map_[ts.klass] = ts;
            }
            return true;
        }

        std::optional<TripletSpec> get(const std::string& klass) const override {
            auto it = map_.find(klass);
            if (it == map_.end()) return std::nullopt;
            return it->second;
        }

    private:
        std::unordered_map<std::string, TripletSpec> map_;
    };

    class JsonPartsCatalog final : public IPartsCatalog {
    public:
        bool load(const std::string& partsPath) {
            std::ifstream f(partsPath);
            if (!f) { std::cerr << "[RiftComponents] open failed: " << partsPath << "\n"; return false; }
            json j; try { f >> j; }
            catch (const std::exception& e) { std::cerr << "[RiftComponents] parse error " << e.what() << "\n"; return false; }

            if (!j.contains("parts") || !j["parts"].is_array()) {
                std::cerr << "[RiftComponents] missing parts[]\n"; return false;
            }

            for (auto& pj : j["parts"]) {
                PartInfo p{};

                if (!pj.contains("id")) continue;

                if (pj["id"].is_string()) {
                    const std::string sid = pj["id"].get<std::string>();
                    if (sid.rfind("PART:", 0) == 0) p.id = PartIdFromQualified(sid);
                    else                            p.id = PartIdFromUnqualified(sid);
                }
                else {
                    p.id = pj["id"].get<std::uint64_t>();
                }

                p.family = pj.value("family", "");
                p.name = pj.value("name", "");
                p.form_factor = pj.value("form_factor", "");
                p.handed = pj.value("handed", "");
                p.tier = static_cast<std::uint8_t>(pj.value("tier", 0));
                p.req_level = pj.value("req_level", 1);

                if (pj.contains("type_tags"))
                    for (auto& t : pj["type_tags"]) p.type_tags.push_back(t.get<std::string>());
                if (pj.contains("resonance_tags"))
                    for (auto& r : pj["resonance_tags"]) p.resonance_tags.push_back(r.get<std::string>());

                map_[p.id] = std::move(p);
            }
            return true;
        }

        std::optional<PartInfo> get(PartId id) const override {
            auto it = map_.find(id);
            if (it == map_.end()) return std::nullopt;
            return it->second;
        }

    private:
        std::unordered_map<PartId, PartInfo> map_;
    };
#endif

    std::pair<Status, std::optional<std::uint8_t>>
        Engine::previewTier(const AssembleSpec& spec) const {
        if (!trip_ || !cat_) return { Status::UNKNOWN_CLASS, std::nullopt };

        const auto tOpt = trip_->get(spec.klass);
        if (!tOpt) return { Status::UNKNOWN_CLASS, std::nullopt };
        const auto& t = *tOpt;

        const auto iCore = cat_->get(spec.core);     if (!iCore) return { Status::MISSING_PART, std::nullopt };
        const auto iHand = cat_->get(spec.handling); if (!iHand) return { Status::MISSING_PART, std::nullopt };
        const auto iMod = cat_->get(spec.mod);      if (!iMod)  return { Status::MISSING_PART, std::nullopt };

        if (!equalNoCase(iCore->family, t.parts[0].family)) return { Status::FAMILY_MISMATCH, std::nullopt };
        if (!equalNoCase(iHand->family, t.parts[1].family)) return { Status::FAMILY_MISMATCH, std::nullopt };
        if (!equalNoCase(iMod->family, t.parts[2].family)) return { Status::FAMILY_MISMATCH, std::nullopt };

        const std::string ff = iCore->form_factor;
        if (!ff.empty()) {
            if (!iHand->form_factor.empty() && !equalNoCase(iHand->form_factor, ff))
                return { Status::FORM_FACTOR_MISMATCH, std::nullopt };
            if (!iMod->form_factor.empty() && !equalNoCase(iMod->form_factor, ff))
                return { Status::FORM_FACTOR_MISMATCH, std::nullopt };
        }

        if (!iCore->handed.empty()) {
            if (!iHand->handed.empty() && !equalNoCase(iHand->handed, iCore->handed))
                return { Status::HANDEDNESS_MISMATCH, std::nullopt };
            if (!iMod->handed.empty() && !equalNoCase(iMod->handed, iCore->handed))
                return { Status::HANDEDNESS_MISMATCH, std::nullopt };
        }

        const std::uint8_t tier = computeTier(iCore->tier, iHand->tier, iMod->tier, t.wCore, t.wHandling, t.wMod);
        return { Status::OK, tier };
    }

    std::pair<Status, std::optional<Assembled>>
        Engine::assemble(const AssembleSpec& spec, int playerLevel) const {
        const auto tRes = previewTier(spec);
        if (tRes.first != Status::OK) return { tRes.first, std::nullopt };

        const auto iCore = cat_->get(spec.core);
        const auto iHand = cat_->get(spec.handling);
        const auto iMod = cat_->get(spec.mod);
        if (!iCore || !iHand || !iMod) return { Status::MISSING_PART, std::nullopt };

        if (playerLevel < iCore->req_level || playerLevel < iHand->req_level || playerLevel < iMod->req_level)
            return { Status::LEVEL_FORBIDDEN, std::nullopt };

        Assembled a{};
        a.tier = *tRes.second;
        a.iid = MakeItemIdV1(spec.klass, spec.core, spec.handling, spec.mod, a.tier);
        a.klass = spec.klass;
        a.core = spec.core;
        a.handling = spec.handling;
        a.mod = spec.mod;
        return { Status::OK, a };
    }

    std::pair<Status, std::optional<Assembled>>
        Engine::swapPart(const Assembled& current, const std::string& slot, PartId newPart, int playerLevel) const {
        AssembleSpec s{ current.klass, current.core, current.handling, current.mod };

        if (equalNoCase(slot, "CORE")) s.core = newPart;
        else if (equalNoCase(slot, "HANDLING")) s.handling = newPart;
        else if (equalNoCase(slot, "MOD") || equalNoCase(slot, "MODIFIER")) s.mod = newPart;
        else return { Status::MISSING_PART, std::nullopt };

        return assemble(s, playerLevel);
    }

} // namespace RiftComponents
