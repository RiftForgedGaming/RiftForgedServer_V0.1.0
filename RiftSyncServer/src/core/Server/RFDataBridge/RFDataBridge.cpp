#include "../../../../include/RFDataBridge/RFDataBridge.hpp"
#include <fstream>
#include <sstream>
#include <random>
#include <cctype>

#include <nlohmann/json.hpp>
using nlohmann::json;

namespace RF {
    namespace Inv {
        enum class ItemCategory : uint8_t { Weapon, Armor, Material, Consumable, Accessory, Unknown };
        enum class Rarity : uint8_t { Common, Uncommon, Rare, Epic, Legendary, Mythic };

        struct ItemDef {
            uint32_t    id = 0;           // ItemDefId
            std::string name;
            ItemCategory category = ItemCategory::Unknown;
            Rarity      rarity = Rarity::Common;
            // Weapon/meta hints (unused for particles/materials)
            bool        twoHanded = false;
            // Optional static stat block or tags you already use
            struct Flat { int armor = 0; int life = 0; int phys = 0; float rad = 0.f; float speed = 0.f; } flat{};
            // Optional: semantic class (melee/bow/gun) etc. (unused here)
        };

        class ItemDefRegistry {
        public:
            void upsert(const ItemDef& d); // already implemented in your codebase
        };
    }
}

namespace {
    inline std::string slurp(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return {};
        std::ostringstream ss; ss << f.rdbuf();
        return ss.str();
    }
    inline std::string join(const std::string& a, const std::string& b) {
        if (a.empty()) return b;
        if (!a.empty() && (a.back() == '/' || a.back() == '\\')) return a + b;
        return a + "/" + b;
    }
    inline bool ieq(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
        return true;
    }
}

// ----------------- public API -----------------
namespace RFDataBridge {

    uint32_t StableIdFromStr(const std::string& s) {
        // FNV-1a 32-bit
        uint32_t h = 2166136261u;
        for (unsigned char c : s) { h ^= c; h *= 16777619u; }
        // Reserve 0 for "invalid"; if hash hits 0, bump.
        if (h == 0u) h = 0x9E3779B9u;
        return h;
    }

    std::string RandomCoreParticleTag() {
        static thread_local std::mt19937 rng{ std::random_device{}() };
        static const char* kCore[] = { "SOL", "VER", "GLA", "RIF" };
        std::uniform_int_distribution<int> d(0, 3);
        return kCore[d(rng)];
    }

    std::optional<uint32_t> ParticleDefId(const Handle& h, const std::string& particleId) {
        auto it = h.particleToDef.find(particleId);
        if (it == h.particleToDef.end()) return std::nullopt;
        return it->second;
    }

    static RF::Inv::Rarity rarity_from_role(const std::string& role) {
        // Simple mapping: core → Common, entropy/divine/chaos → Uncommon/Epic/Legendary
        if (ieq(role, "core"))    return RF::Inv::Rarity::Common;
        if (ieq(role, "entropy")) return RF::Inv::Rarity::Uncommon;  // VOI
        if (ieq(role, "chaos"))   return RF::Inv::Rarity::Epic;       // UMB
        if (ieq(role, "divine"))  return RF::Inv::Rarity::Legendary;  // VAE
        return RF::Inv::Rarity::Common;
    }

    static bool load_particles_json(const std::string& path, RF::Inv::ItemDefRegistry& defs, Handle& out) {
        const std::string txt = slurp(path);
        if (txt.empty()) return false;

        json j = json::parse(txt, nullptr, /*allow_exceptions*/false);
        if (!j.is_object()) return false;
        if (!j.contains("particles") || !j["particles"].is_array()) return false;

        for (const auto& p : j["particles"]) {
            if (!p.contains("id") || !p.contains("name")) continue;
            const std::string id = p.value("id", "");
            const std::string name = p.value("name", "");
            const std::string role = p.value("role", "core");

            if (id.empty() || name.empty()) continue;

            const uint32_t defId = StableIdFromStr(std::string("PARTICLE:") + id);

            RF::Inv::ItemDef d{};
            d.id = defId;
            d.name = name + " Particle";
            d.category = RF::Inv::ItemCategory::Material;  // treat particles as stackable materials
            d.rarity = rarity_from_role(role);
            d.twoHanded = false;
            d.flat = {}; // no stats; gameplay uses them in recipes/forging

            defs.upsert(d);
            out.particleToDef[id] = defId;
        }
        return true;
    }

    bool InitFromData(const Config& cfg, RF::Inv::ItemDefRegistry& defs, Handle& out) {
        out.particleToDef.clear();

        // 1) Particles (required for kill drops & bars pipeline gating)
        const std::string pfile = join(join(cfg.root, "particles"), "particles_v1.json");
        if (!load_particles_json(pfile, defs, out)) {
            // It's okay to fail gracefully; server can still run with hardcoded fallbacks if you choose.
            return false;
        }

        // 2) (Optional) You can extend here to register bars/elements/parts as ItemDefs if you want them
        //    to be bag items directly. For now, parts/bars remain crafting-data-only and become
        //    physical items when created by the crafting service.

        return true;
    }

} // namespace RFDataBridge
