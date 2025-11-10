#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <array>
#include <unordered_map>
#include <shared_mutex>
#include <optional>

namespace RiftParticles {

    /**
     * Particle ids — fixed, compact, and sortable.
     * Keep order stable; triad key encoding depends on these ordinals.
     */
    enum class Particle : uint8_t {
        SOL = 0,  // Solar
        VER = 1,  // Verdant
        GLA = 2,  // Glacial
        RIF = 3,  // Rift
        VOI = 4,  // Void+ (entropy)  -- not valid for T1 triads
        VAE = 5,  // Vaelith (divine) -- not valid for T1 triads
        UMB = 6,  // Umbral (chaos)   -- not valid for T1 triads
        COUNT
    };

    inline constexpr bool IsCore(Particle p) {
        return p == Particle::SOL || p == Particle::VER || p == Particle::GLA || p == Particle::RIF;
    }

    /** Strong id for elements (assigned in data). */
    using ElementId = uint32_t;

    /** Metadata for an Element produced by a triad. */
    struct ElementDef {
        ElementId       id{ 0 };
        std::string     name;              // "Iron", "Biomass", etc.
        std::vector<std::string> types;    // ["Weapon","Armor",...], for routing clarity
    };

    /**
     * Unordered triad of particles. Sorts itself canonically so
     * (SOL,GLA,SOL) and (GLA,SOL,SOL) hash to the same key.
     */
    struct Triad {
        Particle a, b, c;

        static Triad Canonical(Particle x, Particle y, Particle z);
        /** 12-bit packed sorted code (4 bits per particle) → fits in 32-bit keyspace */
        uint32_t packed() const;
    };

    /** Deterministic hash → key type for triads. */
    using TriadKey = uint32_t;

    /** Runtime registry holding:
     *  - known particles (names/roles optional),
     *  - triad → element mapping,
     *  - element metadata table.
     */
    class Registry {
    public:
        Registry() = default;

        /** Clear all tables. */
        void clear();

        /** Register a triad→element mapping. Overwrites if exists. */
        void addTriadMapping(Triad triad, ElementId eid);

        /** Add/overwrite an element definition. */
        void addElementDef(const ElementDef& def);

        /** Lookup the element id for an unordered triad. nullptr/0 if unknown. */
        std::optional<ElementId> elementForTriad(Triad triad) const;

        /** Fetch metadata for an element id, nullptr if unknown. */
        const ElementDef* getElement(ElementId id) const;

        /** Stable version/hash you can log for hot-reload sanity. */
        uint64_t versionHash() const;

        /** Thread-safe swap-in of prebuilt tables (for hot reload). */
        void swapIn(Registry&& other);

    private:
        // key: packed triad → element id
        std::unordered_map<TriadKey, ElementId> triadToElement_;
        // element id → def
        std::unordered_map<ElementId, ElementDef> elements_;
        uint64_t ver_{ 0 };
        mutable std::shared_mutex mtx_;
    };

    /**
     * Inventory-agnostic particle bank interface.
     * Implemented by your Inventory layer; RiftParticles only *asks*.
     */
    struct IParticleBank {
        virtual ~IParticleBank() = default;
        virtual int  count(Particle p) const = 0;               // how many units the player has
        virtual bool consume(Particle p, int qty) = 0;          // atomically consume qty
    };

    /** Result codes for synthesis attempts. */
    enum class SynthesizeStatus : uint8_t {
        OK = 0,
        INVALID_PARTICLE,     // non-core in triad
        UNKNOWN_TRIAD,        // no mapping for this triad
        INSUFFICIENT_PARTICLES,
        BANK_ERROR
    };

    struct PreviewResult {
        SynthesizeStatus status{ SynthesizeStatus::OK };
        std::optional<ElementId> element;
    };

    /** Core engine: pure Particles→Element gate. */
    class Engine {
    public:
        explicit Engine(const Registry* reg) : reg_(reg) {}

        /** Validate triad is composed of core particles and mapped. */
        PreviewResult preview(Triad triad) const;

        /** Check + (optionally) consume particles and return element id.
         *  costPerUnit = how many units of each particle the triad requires (default 1).
         *  If consume=true, this will attempt to consume from bank atomically (all-or-nothing).
         */
        SynthesizeStatus synthesize(IParticleBank& bank,
            Triad triad,
            ElementId& outElement,
            int costPerUnit = 1,
            bool consume = true) const;

    private:
        const Registry* reg_{ nullptr };
    };

    /* -------- Optional JSON convenience API (compile-time opt-in) --------
     * Define RIFTPARTICLES_ENABLE_JSON and link nlohmann_json to enable these.
     */
    bool LoadParticlesTriadsFromJsonFiles(Registry& reg,
        const std::string& elements_v1_json_path);

} // namespace RiftParticles
