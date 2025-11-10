#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>
#include <functional>

namespace RiftAbilitiesData {

    enum class Audience : uint8_t { Player, Monster, Boss };

    enum class DeliveryKind : uint8_t {
        None = 0, MeleeHit, Cone, Radial, Projectile, ProjectileGround, ProjectileBeacon,
        RayBox, Channel, PBAoE, GroundTarget, RadialOrGround, ExpandingRing, LineCleave,
        ProjectileLine, GroundLines, GroundTiles, ArenaWave, ProjectileChain,
        GroundPickErupt, SelfCast, SelfPBAoE, PBAoE_or_Ground
    };

    struct Bundle { float physical = 0, radiant = 0, shock = 0, nature = 0, frost = 0, voidd = 0; };
    struct Pierce { int count = 0; float scale = 1.f; };
    struct Burst { float radiusM = 0.f; float minPct = 1.f; };

    struct Variant {
        DeliveryKind kind{ DeliveryKind::None };
        float rangeM = 0, arcDeg = 0, radiusM = 0, minPct = 1;
        float speedMS = 0; bool sticky = false; bool instant = false;
        Pierce pierce{}; Burst burst{};
    };

    struct StatusApplyData { float durationS = 0.f; float data = 0.f; };

    struct Tuning {
        float scalarVsBase = 1.f;
        Bundle bundle{};
        std::unordered_map<std::string, float> consumeMuls; // statusName -> mul
    };

    // NEW: native + riftstep types
    struct Native { bool enabled = false; std::string handler; };
    struct RiftstepParams { float maxRangeM = 6.f, radiusM = 0.45f, heightM = 1.f, allowedPenM = 0.02f; };

    struct Ability {
        // identity
        std::string idPath; uint32_t idHash = 0; std::string name;
        Audience audience{ Audience::Player };
        std::string className; std::vector<int> phases; int level = 0;

        // core
        float willCost = 0.f, cooldownS = 0.f, critBonus = 0.f;
        Tuning tuning;

        // shapes
        struct Aoe { float radiusM = 0, falloffMinPct = 1; } aoe{};
        struct Chain { int maxJumps = 0; float rangeM = 0; std::vector<float> falloff; } chain{};
        struct ForkBase { int maxTargets = 0; float rangeM = 0; float scalarOfPrimary = 0; } forks{};
        struct Locus { float radiusM = 0, durationS = 0, pulseEveryS = 0, pulseScalarVsBase = 0; } locus{};

        std::unordered_map<std::string, Variant> variants;

        // statuses
        std::vector<std::string> applies, consumes;
        std::unordered_map<std::string, StatusApplyData> applyExtra;

        // boss/env
        bool detonateStrips = false; float detonateRadiusM = 0; float detonateScalarVsBase = 0;

        // special
        struct Special {
            bool isInevitableNull = false; float castTimeS = 0;
            bool interruptible = false, cinematicGuard = false, hasBossWillEqZeroRule = false;
            int  exactDamageIfBossWillZero = 250;
        } special;

        // NEW: these belong INSIDE Ability
        Native native{};
        std::optional<RiftstepParams> riftstep{};
    };

    struct Pack {
        std::string schema;
        Audience audience{ Audience::Player };
        std::unordered_map<uint32_t, Ability> byId;
    };

    struct StatusResolver {
        std::function<uint32_t(const std::string&)> toId;
        std::function<std::optional<StatusApplyData>(const std::string&)> defaults;
    };

} // namespace RiftAbilitiesData
