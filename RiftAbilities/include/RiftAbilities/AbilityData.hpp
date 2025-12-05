#pragma once
#include "AbilityTypes.hpp"
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>

namespace RiftAbilities {

    struct AbilityTuning {
        float scalar_vs_class_base = 1.f;
        DamageBundle bundle{};
        std::unordered_map<std::string, float> consume_muls; // status_name -> mul
        float scalarVsBase = 1.0f;
    };

    struct AoeDef {
        float radius_m = 0.f;
        float falloff_min_pct = 1.f;
    };

    struct ChainDef {
        int   max_jumps = 0;
        float range_m = 0.f;
        std::vector<float> falloff; // [0] primary, [1] jump1, ...
    };

    struct LocusDef {
        float radius_m = 0.f;
        float duration_s = 0.f;
        float pulse_every_s = 0.f;
        float pulse_scalar_vs_class = 0.f;
    };

    struct StatusApplyDef {
        std::string name;
        std::optional<float> duration_override_s; // usually null; use status base
    };

    struct AbilityDef {
        // identity
        std::string id_path;
        uint32_t    id_hash = 0;     // hash(id_path) or separate numeric ID table
        std::string name;
        std::string class_name;      // "Solar", "Rift", etc.
        int         level = 0;
        AbilityKind kind = AbilityKind::Kinetic;
        Audience    audience = Audience::Player;
        std::string className;
        // core costs/gating
        float will_cost = 0.f;
        float cooldown_s = 0.f;
        float crit_bonus = 0.f; // additive crit chance

        AbilityTuning tuning{};

        // shapes
        AoeDef   aoe{};
        ChainDef chain{};
        LocusDef locus{};

        std::unordered_map<std::string, VariantDef> variants; // "Melee", "Gun", "Bow", "Implement", "All"

        // statuses
        std::vector<StatusApplyDef> applies;
        // consumes are in tuning.consume_muls

        // native extensions
        NativeBinding                     native{};
        std::optional<RiftstepParams>     riftstep;

        std::vector<std::string> tags;
    };

    struct AbilityPack {
        std::string schema;
        Audience    audience = Audience::Player;

        // canonical lookup by numeric id and by path
        std::unordered_map<uint32_t, AbilityDef>     by_id;
        std::unordered_map<std::string, uint32_t>    id_by_path;
    };

} // namespace RiftAbilities
