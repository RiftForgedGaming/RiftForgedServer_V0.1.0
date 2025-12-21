#include "pch.h"
#include "../../include/RiftParticles/RiftParticles.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <mutex>
#include <shared_mutex>

#if defined(RIFTPARTICLES_ENABLE_JSON)
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#endif

namespace RiftParticles {

    static inline uint8_t toNibble(Particle p) { return static_cast<uint8_t>(p) & 0x0F; }

    Triad Triad::Canonical(Particle x, Particle y, Particle z) {
        std::array<Particle, 3> v{ x, y, z };
        std::sort(v.begin(), v.end(), [](Particle a, Particle b) { return toNibble(a) < toNibble(b); });
        return Triad{ v[0], v[1], v[2] };
    }

    uint32_t Triad::packed() const {
        return (uint32_t(toNibble(a)) << 8) | (uint32_t(toNibble(b)) << 4) | (uint32_t(toNibble(c)) << 0);
    }

    void Registry::clear() {
        std::unique_lock lk(mtx_);
        triadToElement_.clear();
        elements_.clear();
        ver_++;
    }

    void Registry::addTriadMapping(Triad triad, ElementId eid) {
        const auto key = Triad::Canonical(triad.a, triad.b, triad.c).packed();
        std::unique_lock lk(mtx_);
        triadToElement_[key] = eid;
        ver_++;
    }

    void Registry::addElementDef(const ElementDef& def) {
        std::unique_lock lk(mtx_);
        elements_[def.id] = def;
        ver_++;
    }

    std::optional<ElementId> Registry::elementForTriad(Triad triad) const {
        const auto key = Triad::Canonical(triad.a, triad.b, triad.c).packed();
        std::shared_lock lk(mtx_);
        auto it = triadToElement_.find(key);
        if (it == triadToElement_.end()) return std::nullopt;
        return it->second;
    }

    const ElementDef* Registry::getElement(ElementId id) const {
        std::shared_lock lk(mtx_);
        auto it = elements_.find(id);
        if (it == elements_.end()) return nullptr;
        return &it->second;
    }

    static inline void append_u64_le(std::array<char, 256>& buf, size_t& n, std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            if (n >= buf.size()) return;
            buf[n++] = char((v >> (i * 8)) & 0xFF);
        }
    }

    static inline void append_u32_le(std::array<char, 256>& buf, size_t& n, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            if (n >= buf.size()) return;
            buf[n++] = char((v >> (i * 8)) & 0xFF);
        }
    }

    uint64_t Registry::versionHash() const {
        std::shared_lock lk(mtx_);

        std::array<char, 256> bytes{};
        size_t n = 0;

        append_u64_le(bytes, n, (std::uint64_t)triadToElement_.size());
        append_u64_le(bytes, n, (std::uint64_t)elements_.size());

        size_t c = 0;
        for (const auto& kv : triadToElement_) {
            append_u32_le(bytes, n, kv.first);
            append_u32_le(bytes, n, kv.second);
            if (++c >= 8) break;
        }

        c = 0;
        for (const auto& kv : elements_) {
            append_u32_le(bytes, n, kv.first);
            if (++c >= 8) break;
        }

        return RF::Fnv1a64(std::string_view(bytes.data(), n));
    }

    void Registry::swapIn(Registry&& other) {
        if (this == &other) return;
        std::unique_lock lk(mtx_);
        triadToElement_.swap(other.triadToElement_);
        elements_.swap(other.elements_);
        ver_++;
    }

    PreviewResult Engine::preview(Triad triad) const {
        PreviewResult pr{};
        if (!reg_) { pr.status = SynthesizeStatus::UNKNOWN_TRIAD; return pr; }
        if (!IsCore(triad.a) || !IsCore(triad.b) || !IsCore(triad.c)) {
            pr.status = SynthesizeStatus::INVALID_PARTICLE;
            return pr;
        }
        auto e = reg_->elementForTriad(triad);
        if (!e) { pr.status = SynthesizeStatus::UNKNOWN_TRIAD; return pr; }
        pr.element = *e;
        return pr;
    }

    SynthesizeStatus Engine::synthesize(IParticleBank& bank,
        Triad triad,
        ElementId& outElement,
        int costPerUnit,
        bool consume) const
    {
        if (!reg_) return SynthesizeStatus::UNKNOWN_TRIAD;

        if (!IsCore(triad.a) || !IsCore(triad.b) || !IsCore(triad.c))
            return SynthesizeStatus::INVALID_PARTICLE;

        auto e = reg_->elementForTriad(triad);
        if (!e) return SynthesizeStatus::UNKNOWN_TRIAD;

        const Triad canon = Triad::Canonical(triad.a, triad.b, triad.c);
        std::array<Particle, 3> kinds{ canon.a, canon.b, canon.c };

        struct Need { Particle p; int qty; };
        std::array<Need, 3> needs{};
        int n = 0;

        const int unit = std::max(1, costPerUnit);
        for (int i = 0; i < 3; i++) {
            if (i == 0 || kinds[i] != kinds[i - 1]) needs[n++] = Need{ kinds[i], unit };
            else needs[n - 1].qty += unit;
        }

        for (int i = 0; i < n; i++) {
            if (bank.count(needs[i].p) < needs[i].qty)
                return SynthesizeStatus::INSUFFICIENT_PARTICLES;
        }

        if (consume) {
            for (int i = 0; i < n; i++) {
                if (!bank.consume(needs[i].p, needs[i].qty))
                    return SynthesizeStatus::BANK_ERROR;
            }
        }

        outElement = *e;
        return SynthesizeStatus::OK;
    }

#if defined(RIFTPARTICLES_ENABLE_JSON)
    using nlohmann::json;

    static inline void TrimInPlace(std::string& s) {
        auto issp = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        while (!s.empty() && issp((unsigned char)s.front())) s.erase(s.begin());
        while (!s.empty() && issp((unsigned char)s.back()))  s.pop_back();
    }

    static Particle ParseParticleToken(std::string tok) {
        TrimInPlace(tok);
        if (tok == "SOL") return Particle::SOL;
        if (tok == "VER") return Particle::VER;
        if (tok == "GLA") return Particle::GLA;
        if (tok == "RIF") return Particle::RIF;
        if (tok == "VOI") return Particle::VOI;
        if (tok == "VAE") return Particle::VAE;
        if (tok == "UMB") return Particle::UMB;
        return Particle::COUNT;
    }

    static bool SplitTriad(const std::string& triadStr, std::array<std::string, 3>& outTok) {
        size_t p0 = 0;
        int k = 0;
        for (size_t i = 0; i <= triadStr.size(); i++) {
            if (i == triadStr.size() || triadStr[i] == '+') {
                if (k >= 3) return false;
                outTok[k++] = triadStr.substr(p0, i - p0);
                p0 = i + 1;
            }
        }
        return k == 3;
    }

    static ElementId ElementIdFromUnqualifiedJson(const std::string& idStr) {
        // Hash "ELEM:" + idStr without heap allocations for normal tag sizes.
        std::array<char, 256> buf{};
        const char* prefix = "ELEM:";
        size_t n = 0;

        for (const char* p = prefix; *p && n < buf.size(); ++p) buf[n++] = *p;
        for (size_t i = 0; i < idStr.size() && n < buf.size(); ++i) buf[n++] = idStr[i];

        return static_cast<ElementId>(RF::Fnv1a32(std::string_view(buf.data(), n)));
    }

    bool LoadParticlesTriadsFromJsonFiles(Registry& reg,
        const std::string& elements_v1_json_path)
    {
        std::ifstream f(elements_v1_json_path);
        if (!f) { std::cerr << "[particles] open failed: " << elements_v1_json_path << "\n"; return false; }

        json j;
        try { f >> j; }
        catch (const std::exception& e) { std::cerr << "[particles] parse error: " << e.what() << "\n"; return false; }

        if (!j.contains("triads") || !j["triads"].is_array()) {
            std::cerr << "[particles] expected { triads:[...] }\n";
            return false;
        }

        Registry tmp;
        std::unordered_map<ElementId, std::string> collisionGuard;

        for (auto& e : j["triads"]) {
            if (!e.contains("triad") || !e.contains("id")) continue;

            const std::string tri = e["triad"].get<std::string>();
            const std::string idStr = e["id"].get<std::string>();

            const ElementId eid = ElementIdFromUnqualifiedJson(idStr);

            auto it = collisionGuard.find(eid);
            if (it != collisionGuard.end() && it->second != idStr) {
                std::cerr << "[particles] ID COLLISION: " << it->second << " vs " << idStr
                    << " -> " << eid << "\n";
                return false;
            }
            collisionGuard.emplace(eid, idStr);

            ElementDef def{};
            def.id = eid;
            def.name = e.value("name", idStr);
            if (e.contains("types") && e["types"].is_array()) {
                for (auto& t : e["types"]) def.types.push_back(t.get<std::string>());
            }
            tmp.addElementDef(def);

            std::array<std::string, 3> tok{};
            if (!SplitTriad(tri, tok)) {
                std::cerr << "[particles] bad triad format: " << tri << "\n";
                return false;
            }

            const Particle a = ParseParticleToken(tok[0]);
            const Particle b = ParseParticleToken(tok[1]);
            const Particle c = ParseParticleToken(tok[2]);
            if (a == Particle::COUNT || b == Particle::COUNT || c == Particle::COUNT) {
                std::cerr << "[particles] bad triad token: " << tri << "\n";
                return false;
            }

            tmp.addTriadMapping(Triad::Canonical(a, b, c), eid);
        }

        reg.swapIn(std::move(tmp));
        return true;
    }

#else
    bool LoadParticlesTriadsFromJsonFiles(Registry&, const std::string&) { return false; }
#endif

} // namespace RiftParticles
