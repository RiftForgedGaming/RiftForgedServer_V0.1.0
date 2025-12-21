#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <array>
#include <unordered_map>
#include <shared_mutex>
#include <optional>

#include "include/RiftShared/StableId.hpp"

namespace RiftParticles {

    enum class Particle : uint8_t {
        SOL = 0,
        VER = 1,
        GLA = 2,
        RIF = 3,
        VOI = 4,
        VAE = 5,
        UMB = 6,
        COUNT
    };

    inline constexpr bool IsCore(Particle p) {
        return p == Particle::SOL || p == Particle::VER || p == Particle::GLA || p == Particle::RIF;
    }

    using ElementId = std::uint32_t;

    // Convention: pass fully-qualified stable tags like "ELEM:ELM_IRON".
    inline constexpr ElementId ElementIdFromTag(std::string_view qualifiedTag) noexcept {
        return static_cast<ElementId>(RF::Fnv1a32(qualifiedTag));
    }

    struct ElementDef {
        ElementId                id{ 0 };
        std::string              name;
        std::vector<std::string> types;
    };

    struct Triad {
        Particle a, b, c;

        static Triad Canonical(Particle x, Particle y, Particle z);
        uint32_t packed() const;
    };

    using TriadKey = uint32_t;

    class Registry {
    public:
        Registry() = default;

        void clear();

        void addTriadMapping(Triad triad, ElementId eid);
        void addElementDef(const ElementDef& def);

        std::optional<ElementId> elementForTriad(Triad triad) const;
        const ElementDef* getElement(ElementId id) const;

        uint64_t versionHash() const;
        void swapIn(Registry&& other);

    private:
        std::unordered_map<TriadKey, ElementId> triadToElement_;
        std::unordered_map<ElementId, ElementDef> elements_;
        uint64_t ver_{ 0 };
        mutable std::shared_mutex mtx_;
    };

    struct IParticleBank {
        virtual ~IParticleBank() = default;
        virtual int  count(Particle p) const = 0;
        virtual bool consume(Particle p, int qty) = 0;
    };

    enum class SynthesizeStatus : uint8_t {
        OK = 0,
        INVALID_PARTICLE,
        UNKNOWN_TRIAD,
        INSUFFICIENT_PARTICLES,
        BANK_ERROR
    };

    struct PreviewResult {
        SynthesizeStatus status{ SynthesizeStatus::OK };
        std::optional<ElementId> element;
    };

    class Engine {
    public:
        explicit Engine(const Registry* reg) : reg_(reg) {}

        PreviewResult preview(Triad triad) const;

        SynthesizeStatus synthesize(IParticleBank& bank,
            Triad triad,
            ElementId& outElement,
            int costPerUnit = 1,
            bool consume = true) const;

    private:
        const Registry* reg_{ nullptr };
    };

    bool LoadParticlesTriadsFromJsonFiles(Registry& reg,
        const std::string& elements_v1_json_path);

} // namespace RiftParticles
