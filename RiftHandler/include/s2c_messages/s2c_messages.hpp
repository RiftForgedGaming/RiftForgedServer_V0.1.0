// RiftHandler/include/s2c_messages/s2c_messages.hpp
#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <array>   // REQUIRED (S2C_UpdateDirective uses std::array)

#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/common_types/common_types.hpp"

namespace RiftHandler::S2C {

    using EntityID = RF::EntityID;
    using RF::CharID;
    using RF::UserID;
    using Shared::AnimState;

    // ---------- Quantized net types (boundary only) ----------
    struct QPos3 { std::int32_t x{}, y{}, z{}; };        // world centimeters
    struct QQuat { std::int16_t x{}, y{}, z{}, w{}; };   // normalized quaternion * 32767

    // ---------- Enums ----------
    enum class ResourceType : std::uint8_t {
        Will = 0,
        Health = 1,
        Shimmer_Notification = 2,
        ResonancePoints = 4,
        CraftingResource = 5,
        ClassExperience = 6
    };

    enum class ActionKind : std::uint8_t {
        BasicAttack = 0,
        Ability = 1,
        RiftStep = 2,
        Inventory = 3,
        AscensionTree = 4,
        Crafting = 5,
    };

    enum class FailReason : std::uint8_t {
        UNKNOWN = 0,
        ON_COOLDOWN = 1,
        OUT_OF_RANGE = 2,
        INVALID_TARGET = 3,
        NOT_ENOUGH_RESOURCES = 4,
        OBSTRUCTED = 5,
        INTERRUPTED = 6,
        CHANNELING_FAILED = 7,
        MISSING_REQUIREMENTS = 8,
        INVALID_DESTINATION = 9,
        IN_COMBAT = 10,
        KNOCKED_DOWN = 11,
        FROZEN = 12,
        AIRBORNE = 13
    };

    enum class RiftStepEffectKind : std::uint8_t {
        ApplyStatus = 0,
        DamagePulse = 1,
        Knockback = 2,
        SpawnVFX = 3,
        PlaySFX = 4,
        Custom = 255
    };

    // ---------- Core ----------
    struct S2C_Pong {
        std::uint32_t server_tick{ 0 };
        std::uint32_t echo_client_seq{ 0 };
    };

    struct S2C_JoinSuccess {
        EntityID player_entity_id{ 0 }; // this is the only one you truly need
        std::uint16_t tick_hz{ 0 };
        std::uint16_t proto_version{ 0 };
        std::uint32_t motd_tag{ 0 };
    };

    struct S2C_JoinFailed {
        std::int16_t  reason_code{ 0 };
        std::uint32_t reason_tag{ 0 };
    };

    // ---------- Resources ----------
    struct S2C_ResourceUpdate {
        ResourceType type{ ResourceType::Will };
        std::uint32_t current_value{ 0 };
        std::uint32_t max_value{ 0 };
    };

    // ---------- Actions ----------
    struct S2C_ActionAccepted {
        std::uint32_t server_tick{ 0 };
        std::uint32_t client_seq{ 0 };
        ActionKind kind{ ActionKind::BasicAttack };
        std::uint32_t action_id{ 0 };
        EntityID projectile_entity_id{ 0 };
    };

    struct S2C_ActionFailed {
        std::uint32_t server_tick{ 0 };
        std::uint32_t client_seq{ 0 };
        ActionKind kind{ ActionKind::BasicAttack };
        std::uint32_t action_id{ 0 };
        FailReason reason{ FailReason::UNKNOWN };
    };

    // ---------- Effects ----------
    struct EffectParam {
        std::uint16_t key{ 0 };
        float value{ 0.f };
    };

    struct RiftStepEffectPayload {
        RiftStepEffectKind kind{ RiftStepEffectKind::Custom };
        std::uint32_t effect_tag{ 0 }; // semantic id / stable id
        std::uint8_t lod{ 0 };
        std::vector<EffectParam> params;
    };

    // ---------- Snapshots ----------
    struct EntityState {
        EntityID id{ 0 };
        QPos3 pos{};
        QQuat rot{};

        std::uint16_t current_health{ 0 };
        std::uint16_t max_health{ 0 };

        std::uint16_t current_will{ 0 };
        std::uint16_t max_will{ 0 };

        std::uint16_t resonance_level{ 0 };
        std::uint16_t class_level{ 0 };

        AnimState anim{};
        std::uint64_t status_bits{ 0 };
        std::uint8_t flags{ 0 };
    };

    struct S2C_Snapshot {
        std::uint32_t server_tick{ 0 };
        std::vector<EntityState> entity_states;
    };

    // ---------- RiftStep ----------
    struct S2C_RiftStep {
        std::uint32_t server_tick{ 0 };
        EntityID instigator_entity_id{ 0 };

        QPos3 actual_start_position{};
        QPos3 calculated_target_position{};
        QPos3 actual_final_position{};

        std::uint16_t cosmetic_travel_ms{ 250 };

        std::uint32_t vfx_start_tag{ 0 };
        std::uint32_t vfx_travel_tag{ 0 };
        std::uint32_t vfx_end_tag{ 0 };

        std::vector<RiftStepEffectPayload> entry_effects;
        std::vector<RiftStepEffectPayload> exit_effects;
    };

    // ---------- Generic effect spawn ----------
    struct EffectData {
        std::uint32_t effect_tag{ 0 };
        std::uint8_t variant{ 0 };
        std::uint8_t lod{ 0 };
        std::vector<EffectParam> params;
    };

    struct S2C_SpawnEffect {
        std::uint32_t server_tick{ 0 };
        EntityID source_entity_id{ 0 };
        EntityID target_entity_id{ 0 };
        QPos3 position{};

        std::int16_t dir_x{ 0 }, dir_y{ 0 }, dir_z{ 0 };
        std::uint16_t lifespan_ms{ 0 };
        std::uint16_t flags{ 0 };

        std::vector<EffectData> effects;
    };

    // ---------- Inventory ----------
    enum class InvWhere : std::uint8_t { Bag = 0, Armor = 1, Weapon = 2 };

    struct InventoryRow {
        std::uint64_t iid{ 0 };
        std::uint32_t defId{ 0 };
        InvWhere where{ InvWhere::Bag };
        std::uint8_t loadoutOrSlot{ 0 };
        std::uint8_t setAB{ 0 };
        std::uint8_t hand{ 0 };
    };

    struct S2C_InventorySummary {
        std::uint32_t activeLoadout{ 0 };
        std::uint8_t  activeSetB{ 0 };
        std::vector<InventoryRow> rows;
    };

    struct S2C_ActiveSetChanged {
        std::uint32_t activeLoadout{ 0 };
        std::uint8_t  activeSetB{ 0 };
    };

    struct S2C_InventoryGridResized {
        std::uint8_t newCapacity{ 32 };
    };

    struct S2C_InventoryDelta {
        std::vector<InventoryRow> rows;
    };

    // ---------- Ascension Tree VM (meta lane) ----------
    struct ReqVM {
        std::string text;
        std::uint8_t met{ 0 };
    };

    struct NodeVM {
        std::uint32_t id{ 0 };
        std::string name;
        std::uint8_t kind{ 0 };
        std::uint16_t rank{ 0 };
        std::uint16_t maxRank{ 0 };
        std::uint8_t canIncrease{ 0 };
        std::uint16_t nextCostRP{ 0 };
        std::vector<ReqVM> reqs;
        std::vector<std::string> tags;
    };

    struct ClusterVM {
        std::string title;
        std::vector<NodeVM> nodes;
    };

    struct BranchVM {
        std::string name;
        std::uint8_t unlocked{ 1 };
        std::vector<ClusterVM> clusters;
        std::vector<NodeVM> sideNodes;
    };

    struct TreeVM {
        std::int32_t resonanceAvailable{ 0 };
        std::int32_t resonanceSpent{ 0 };
        std::vector<BranchVM> branches;
    };

    struct RankResult {
        std::uint8_t ok{ 0 };
        std::string reason;
        NodeVM updatedNode;
        std::int32_t resonanceAvailable{ 0 };
        std::int32_t resonanceSpent{ 0 };
    };

    // -------------------------------------------------------------------------
    // MISSING TOP-LEVEL S2C WRAPPERS (required by server_s2c_pack_shims.hpp + Kind enum)
    // -------------------------------------------------------------------------
    struct S2C_AscensionTreeVM {
        TreeVM tree;
    };

    struct S2C_RankResult {
        RankResult result;
    };

    // ---------- Auth / Versioning (meta lane) ----------
    enum class LoginFailReason : std::uint16_t {
        OK = 0,
        BadCredentials = 100,
        NoAccess = 101,
        RedeemNeeded = 102,
        UpdateRequired = 199,
        ServerBusy = 200
    };

    struct S2C_LoginResult {
        std::uint8_t ok{ 0 };
        LoginFailReason reason{ LoginFailReason::OK };
        Shared::SessionGuid16 sessionGuid{};
        UserID userId{ 0 };
        CharID charId{ 0 };
        std::string username;
        std::uint8_t hasAlpha{ 0 };
    };

    struct S2C_UpdateDirective {
        std::string targetVersion;
        std::string zipUrl;
        std::array<std::uint8_t, 32> sha256{};
        std::uint64_t bytes{ 0 };
    };

    // ---------- Chat ----------
    struct S2C_ChatMessage {
        std::uint32_t server_tick{ 0 };
        Shared::ChatChannel channel{ Shared::ChatChannel::Local };

        Shared::UserID from_user{ 0 };
        Shared::CharID from_char{ 0 };
        Shared::EntityID from_entity{ 0 };

        Shared::UserID to_user{ 0 };
        Shared::CharID to_char{ 0 };

        std::string text;
        std::uint8_t flags{ 0 };
    };

    struct S2C_NameplateUpdate {
        EntityID entity_id{ 0 };
        std::string name;
        std::uint8_t flags{ 0 };
    };

    // ---------- World interactions (meta lane) ----------
    struct S2C_NPCQuestGiver {
        Shared::EntityID player_entity_id{ 0 };
        std::uint32_t character_level{ 0 };
        Shared::EntityID npc_entity_id{ 0 };
        std::uint8_t prerequisites_met{ 0 };
    };

    struct S2C_NPCInteract {
        Shared::EntityID player_entity_id{ 0 };
        Shared::EntityID npc_entity_id{ 0 };
        std::uint8_t interact_failed{ 0 };
        std::uint32_t dialog_tag{ 0 };
    };

    struct S2C_EnvironmentInteract {
        Shared::EntityID player_entity_id{ 0 };
        Shared::EntityID object_entity_id{ 0 };
        std::uint8_t interact_failed{ 0 };
    };

    struct S2C_LootUpdate {
        Shared::EntityID player_entity_id{ 0 };
        Shared::EntityID loot_entity_id{ 0 };
        std::uint8_t is_rare{ 0 };
        std::uint8_t is_vaelith_drop{ 0 };
    };

    struct S2C_TradeUpdate {
        Shared::EntityID player_entity_id{ 0 };
        Shared::EntityID trade_partner_entity_id{ 0 };
        std::uint8_t trade_successful{ 0 };
        std::uint32_t trade_update_tag{ 0 };
    };

    struct S2C_QuestUpdate {
        Shared::EntityID player_entity_id{ 0 };
        std::uint32_t quest_id{ 0 };
        std::uint8_t quest_completed{ 0 };
        std::uint32_t quest_update_tag{ 0 };
    };

} // namespace RiftHandler::S2C
