#pragma once
#include <cstdint>
#include <vector>
#include <optional>
#include <string>
#include "include/RiftShared/Ids.hpp"
#include "../common_types/common_types.hpp"
#include "../serialization/rfh_wire_endian_and_serializers.hpp"
#include "include/RiftShared/Math.hpp"

namespace RiftHandler::S2C {

    using Shared::DamageInstance;
    using Shared::StunInstance;
    using Shared::AnimState;

    // ---------- Quantized net types (boundary only) ----------
    struct QPos3 { int32_t x, y, z; };       // world centimeters
    struct QQuat { int16_t x, y, z, w; };    // normalized quaternion * 32767
    using EntityId = uint64_t;

    // ---------- Enums ----------
    enum class ResourceType : uint8_t {
        Will = 0, Health = 1, Shimmer_Notification = 2, CraftingResource = 5, ResonancePoints = 4, ClassExperience = 6
    };

    enum class CombatEventType : uint8_t {
        None = 0, DamageDealt = 1, HealReceived = 2, Miss = 3, Dodge = 4, Block = 5, Parry = 6,
        CriticalHit = 7, AbilityInterrupt = 8,
    };

    enum class ActionKind : uint8_t {
        BasicAttack = 0, Ability = 1, RiftStep = 2, Inventory = 3, AscensionTree = 4, Crafting = 5,
    };

    enum class FailReason : uint8_t {
        UNKNOWN = 0, ON_COOLDOWN = 1, OUT_OF_RANGE = 2, INVALID_TARGET = 3, NOT_ENOUGH_RESOURCES = 4,
        OBSTRUCTED = 5, INTERRUPTED = 6, CHANNELING_FAILED = 7, MISSING_REQUIREMENTS = 8, INVALID_DESTINATION = 9,
        IN_COMBAT = 10, KNOCKED_DOWN = 11, FROZEN = 12, AIRBORNE = 13
    };

    enum class RiftStepEffectKind : uint8_t {
        ApplyStatus = 0, DamagePulse = 1, Knockback = 2, SpawnVFX = 3, PlaySFX = 4, Custom = 255
    };

    // ----------------------------
    // Optional message type IDs
    // ----------------------------
    enum : uint16_t {
        MT_Pong = 0x2001,
        MT_JoinSuccess = 0x2010,
        MT_JoinFailed = 0x2011,
        MT_ResourceUpdate = 0x2100,
        MT_ActionAccepted = 0x2120,
        MT_ActionFailed = 0x2121,
        MT_Snapshot = 0x2200,
        MT_RiftStep = 0x2210,
        MT_SpawnEffect = 0x2220,

        // Ascension Tree (NEW)
        MT_AscensionTreeVM = 0x2301,
        MT_RankResult = 0x2302,

        MT_InventorySummary = 0x2401,
        MT_ActiveSetChanged = 0x2402,
    };

    // ---------- Core / handshake ----------
    struct S2C_Pong {
        uint32_t server_tick{ 0 };
        uint32_t echo_client_seq{ 0 };
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, server_tick);
            Wire::PackScalarLE(out, echo_client_seq);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, server_tick)
                && Wire::UnpackScalarLE(d, off, max, echo_client_seq);
        }
    };

    struct S2C_JoinSuccess {
        uint64_t player_id{ 0 };
        uint16_t tick_hz{ 0 };
        uint16_t proto_version{ 0 };
        uint32_t motd_tag{ 0 };
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, tick_hz);
            Wire::PackScalarLE(out, proto_version);
            Wire::PackScalarLE(out, motd_tag);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, tick_hz)
                && Wire::UnpackScalarLE(d, off, max, proto_version)
                && Wire::UnpackScalarLE(d, off, max, motd_tag);
        }
    };

    struct S2C_JoinFailed {
        int16_t  reason_code{ 0 };
        uint32_t reason_tag{ 0 };
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, reason_code);
            Wire::PackScalarLE(out, reason_tag);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, reason_code)
                && Wire::UnpackScalarLE(d, off, max, reason_tag);
        }
    };

    // ---------- Resources ----------
    struct S2C_ResourceUpdate {
        ResourceType type{ ResourceType::Will };
        uint32_t current_value{ 0 };
        uint32_t max_value{ 0 };
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackEnumLE(out, type);
            Wire::PackScalarLE(out, current_value);
            Wire::PackScalarLE(out, max_value);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackEnumLE(d, off, max, type)
                && Wire::UnpackScalarLE(d, off, max, current_value)
                && Wire::UnpackScalarLE(d, off, max, max_value);
        }
    };

    // ---------- Actions: accept / fail ----------
    struct S2C_ActionAccepted {
        uint32_t   server_tick{ 0 };
        uint32_t   client_seq{ 0 };
        ActionKind kind{ ActionKind::BasicAttack };
        uint32_t   action_id{ 0 };
        uint64_t   projectile_entity_id{ 0 }; // if applicable

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, server_tick);
            Wire::PackScalarLE(out, client_seq);
            Wire::PackEnumLE(out, kind);
            Wire::PackScalarLE(out, action_id);
            Wire::PackScalarLE(out, projectile_entity_id);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, server_tick)
                && Wire::UnpackScalarLE(d, off, max, client_seq)
                && Wire::UnpackEnumLE(d, off, max, kind)
                && Wire::UnpackScalarLE(d, off, max, action_id)
                && Wire::UnpackScalarLE(d, off, max, projectile_entity_id);
        }
    };

    struct S2C_ActionFailed {
        uint32_t   server_tick{ 0 };
        uint32_t   client_seq{ 0 };
        ActionKind kind{ ActionKind::BasicAttack };
        uint32_t   action_id{ 0 };
        FailReason reason{ FailReason::UNKNOWN };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, server_tick);
            Wire::PackScalarLE(out, client_seq);
            Wire::PackEnumLE(out, kind);
            Wire::PackScalarLE(out, action_id);
            Wire::PackEnumLE(out, reason);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, server_tick)
                && Wire::UnpackScalarLE(d, off, max, client_seq)
                && Wire::UnpackEnumLE(d, off, max, kind)
                && Wire::UnpackScalarLE(d, off, max, action_id)
                && Wire::UnpackEnumLE(d, off, max, reason);
        }
    };

    // ---------- Effects (params are generic k/v, no strings) ----------
    struct EffectParam {
        uint16_t key{ 0 };
        float    value{ 0.f };
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, key);
            Wire::PackScalarLE(out, value);
        }
        bool Unpack(const uint8_t* data, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(data, off, max, key)
                && Wire::UnpackScalarLE(data, off, max, value);
        }
    };

    struct RiftStepEffectPayload {
        RiftStepEffectKind       kind{ RiftStepEffectKind::Custom };
        uint32_t                 effect_tag{ 0 };   // table-driven semantic ID
        uint8_t                  lod{ 0 };          // 0..3 presentation LOD hint
        std::vector<EffectParam> params;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackEnumLE(out, kind);
            Wire::PackScalarLE(out, effect_tag);
            Wire::PackScalarLE(out, lod);
            Wire::PackVectorLE(out, params);
        }
        bool Unpack(const uint8_t* data, size_t& off, size_t max) {
            return Wire::UnpackEnumLE(data, off, max, kind)
                && Wire::UnpackScalarLE(data, off, max, effect_tag)
                && Wire::UnpackScalarLE(data, off, max, lod)
                && Wire::UnpackVectorLE(data, off, max, params);
        }
    };

    // ---------- Snapshots ----------
    struct EntityState {
        EntityId id{ 0 };
        QPos3    pos{};
        QQuat    rot{};
        uint16_t current_health{ 0 };
        uint16_t max_health{ 0 };
        uint16_t current_will{ 0 };
        uint16_t max_will{ 0 };
        uint16_t current_resonance_level{ 0 };
        uint16_t current_class_level{ 0 };
        AnimState anim{};
        uint64_t status_bits{ 0 };      // replaces vector<StatusEffectCategory>
        uint8_t  flags{ 0 };            // bits: active/alive/hidden/etc.

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, id);
            Wire::PackScalarLE(out, pos.x); Wire::PackScalarLE(out, pos.y); Wire::PackScalarLE(out, pos.z);
            Wire::PackScalarLE(out, rot.x); Wire::PackScalarLE(out, rot.y);
            Wire::PackScalarLE(out, rot.z); Wire::PackScalarLE(out, rot.w);
            Wire::PackScalarLE(out, current_health);
            Wire::PackScalarLE(out, max_health);
            Wire::PackScalarLE(out, current_will);
            Wire::PackScalarLE(out, max_will);
            Wire::PackScalarLE(out, current_resonance_level);
            Wire::PackScalarLE(out, current_class_level);
            Wire::PackEnumLE(out, anim);
            Wire::PackScalarLE(out, status_bits);
            Wire::PackScalarLE(out, flags);
        }
        bool Unpack(const uint8_t* data, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(data, off, max, id)
                && Wire::UnpackScalarLE(data, off, max, pos.x)
                && Wire::UnpackScalarLE(data, off, max, pos.y)
                && Wire::UnpackScalarLE(data, off, max, pos.z)
                && Wire::UnpackScalarLE(data, off, max, rot.x)
                && Wire::UnpackScalarLE(data, off, max, rot.y)
                && Wire::UnpackScalarLE(data, off, max, rot.z)
                && Wire::UnpackScalarLE(data, off, max, rot.w)
                && Wire::UnpackScalarLE(data, off, max, current_health)
                && Wire::UnpackScalarLE(data, off, max, max_health)
                && Wire::UnpackScalarLE(data, off, max, current_will)
                && Wire::UnpackScalarLE(data, off, max, max_will)
                && Wire::UnpackScalarLE(data, off, max, current_resonance_level)
                && Wire::UnpackScalarLE(data, off, max, current_class_level)
                && Wire::UnpackEnumLE(data, off, max, anim)
                && Wire::UnpackScalarLE(data, off, max, status_bits)
                && Wire::UnpackScalarLE(data, off, max, flags);
        }
    };

    struct SnapshotMsg {
        uint32_t server_tick{ 0 };
        std::vector<EntityState> entity_states;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, server_tick);
            Wire::PackVectorLE(out, entity_states);
        }
        bool Unpack(const uint8_t* data, size_t max_len) {
            size_t off = 0;
            if (!Wire::UnpackScalarLE(data, off, max_len, server_tick)) return false;
            return Wire::UnpackVectorLE(data, off, max_len, entity_states);
        }
    };

    // ---------- RiftStep (authoritative + tiny presentation hints) ----------
    struct S2C_RiftStep {
        uint32_t server_tick{ 0 };
        EntityId instigator_entity_id{ 0 };
        QPos3    actual_start_position{};
        QPos3    calculated_target_position{};
        QPos3    actual_final_position{};
        uint16_t cosmetic_travel_ms{ 250 };

        uint32_t vfx_start_tag{ 0 };
        uint32_t vfx_travel_tag{ 0 };
        uint32_t vfx_end_tag{ 0 };

        std::vector<RiftStepEffectPayload> entry_effects;
        std::vector<RiftStepEffectPayload> exit_effects;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, server_tick);
            Wire::PackScalarLE(out, instigator_entity_id);
            Wire::PackScalarLE(out, actual_start_position.x);
            Wire::PackScalarLE(out, actual_start_position.y);
            Wire::PackScalarLE(out, actual_start_position.z);
            Wire::PackScalarLE(out, calculated_target_position.x);
            Wire::PackScalarLE(out, calculated_target_position.y);
            Wire::PackScalarLE(out, calculated_target_position.z);
            Wire::PackScalarLE(out, actual_final_position.x);
            Wire::PackScalarLE(out, actual_final_position.y);
            Wire::PackScalarLE(out, actual_final_position.z);
            Wire::PackScalarLE(out, cosmetic_travel_ms);
            Wire::PackScalarLE(out, vfx_start_tag);
            Wire::PackScalarLE(out, vfx_travel_tag);
            Wire::PackScalarLE(out, vfx_end_tag);
            Wire::PackVectorLE(out, entry_effects);
            Wire::PackVectorLE(out, exit_effects);
        }
        bool Unpack(const uint8_t* data, size_t max_len) {
            size_t off = 0;
            return Wire::UnpackScalarLE(data, off, max_len, server_tick)
                && Wire::UnpackScalarLE(data, off, max_len, instigator_entity_id)
                && Wire::UnpackScalarLE(data, off, max_len, actual_start_position.x)
                && Wire::UnpackScalarLE(data, off, max_len, actual_start_position.y)
                && Wire::UnpackScalarLE(data, off, max_len, actual_start_position.z)
                && Wire::UnpackScalarLE(data, off, max_len, calculated_target_position.x)
                && Wire::UnpackScalarLE(data, off, max_len, calculated_target_position.y)
                && Wire::UnpackScalarLE(data, off, max_len, calculated_target_position.z)
                && Wire::UnpackScalarLE(data, off, max_len, actual_final_position.x)
                && Wire::UnpackScalarLE(data, off, max_len, actual_final_position.y)
                && Wire::UnpackScalarLE(data, off, max_len, actual_final_position.z)
                && Wire::UnpackScalarLE(data, off, max_len, cosmetic_travel_ms)
                && Wire::UnpackScalarLE(data, off, max_len, vfx_start_tag)
                && Wire::UnpackScalarLE(data, off, max_len, vfx_travel_tag)
                && Wire::UnpackScalarLE(data, off, max_len, vfx_end_tag)
                && Wire::UnpackVectorLE(data, off, max_len, entry_effects)
                && Wire::UnpackVectorLE(data, off, max_len, exit_effects);
        }
    };

    // ---------- Generic effect/audio spawn ----------
    struct EffectData {
        uint32_t effect_tag{ 0 };   // semantic (e.g., SOLAR_SLASH)
        uint8_t  variant{ 0 };      // cosmetic variant index
        uint8_t  lod{ 0 };          // 0..3
        std::vector<EffectParam> params;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, effect_tag);
            Wire::PackScalarLE(out, variant);
            Wire::PackScalarLE(out, lod);
            Wire::PackVectorLE(out, params);
        }
        bool Unpack(const uint8_t* data, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(data, off, max, effect_tag)
                && Wire::UnpackScalarLE(data, off, max, variant)
                && Wire::UnpackScalarLE(data, off, max, lod)
                && Wire::UnpackVectorLE(data, off, max, params);
        }
    };

    struct S2C_SpawnEffect {
        uint32_t server_tick{ 0 };
        EntityId source_entity_id{ 0 };   // 0 if none
        EntityId target_entity_id{ 0 };   // 0 if AoE
        QPos3    position{};
        int16_t  dir_x{ 0 }, dir_y{ 0 }, dir_z{ 0 }; // optional; 0 means absent if masked
        uint16_t lifespan_ms{ 0 };
        uint16_t flags{ 0 };              // bits: play_sfx | decal | camera_shake | ...
        std::vector<EffectData> effects;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, server_tick);
            Wire::PackScalarLE(out, source_entity_id);
            Wire::PackScalarLE(out, target_entity_id);
            Wire::PackScalarLE(out, position.x);
            Wire::PackScalarLE(out, position.y);
            Wire::PackScalarLE(out, position.z);
            Wire::PackScalarLE(out, dir_x);
            Wire::PackScalarLE(out, dir_y);
            Wire::PackScalarLE(out, dir_z);
            Wire::PackScalarLE(out, lifespan_ms);
            Wire::PackScalarLE(out, flags);
            Wire::PackVectorLE(out, effects);
        }
        bool Unpack(const uint8_t* data, size_t max) {
            size_t off = 0;
            return Wire::UnpackScalarLE(data, off, max, server_tick)
                && Wire::UnpackScalarLE(data, off, max, source_entity_id)
                && Wire::UnpackScalarLE(data, off, max, target_entity_id)
                && Wire::UnpackScalarLE(data, off, max, position.x)
                && Wire::UnpackScalarLE(data, off, max, position.y)
                && Wire::UnpackScalarLE(data, off, max, position.z)
                && Wire::UnpackScalarLE(data, off, max, dir_x)
                && Wire::UnpackScalarLE(data, off, max, dir_y)
                && Wire::UnpackScalarLE(data, off, max, dir_z)
                && Wire::UnpackScalarLE(data, off, max, lifespan_ms)
                && Wire::UnpackScalarLE(data, off, max, flags)
                && Wire::UnpackVectorLE(data, off, max, effects);
        }
    };

    // ---------- NPC / Interact / Quest / Trade (kept minimal) ----------

    // Where the item lives
    enum class InvWhere : uint8_t { Bag = 0, Armor = 1, Weapon = 2 };

    // Weapon hand and set tags to keep it compact
    enum class InvHand : uint8_t { Main = 0, Off = 1 };

    struct InventoryRow {
        uint64_t iid{ 0 };
        uint32_t defId{ 0 };
        InvWhere where{ InvWhere::Bag };

        // Overloaded fields depending on `where`
        // Armor:          slotIdx = Slot enum value, rest 0
        // Weapon:         loadoutIdx(0..2), setAB(0=A,1=B), hand(0=Main,1=Off)
        uint8_t  loadoutOrSlot{ 0 };
        uint8_t  setAB{ 0 };
        uint8_t  hand{ 0 };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, iid);
            Wire::PackScalarLE(out, defId);
            Wire::PackEnumLE(out, where);
            Wire::PackScalarLE(out, loadoutOrSlot);
            Wire::PackScalarLE(out, setAB);
            Wire::PackScalarLE(out, hand);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, iid)
                && Wire::UnpackScalarLE(d, off, max, defId)
                && Wire::UnpackEnumLE(d, off, max, where)
                && Wire::UnpackScalarLE(d, off, max, loadoutOrSlot)
                && Wire::UnpackScalarLE(d, off, max, setAB)
                && Wire::UnpackScalarLE(d, off, max, hand);
        }
    };

    struct S2C_InventorySummary {
        uint32_t               activeLoadout{ 0 };
        bool                   activeSetB{ false };     // false=A, true=B
        std::vector<InventoryRow> rows;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, activeLoadout);
            Wire::PackBoolLE(out, activeSetB);
            Wire::PackVectorLE(out, rows);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, activeLoadout)
                && Wire::UnpackBoolLE(d, off, max, activeSetB)
                && Wire::UnpackVectorLE(d, off, max, rows);
        }
    };

    struct S2C_ActiveSetChanged {
        uint32_t activeLoadout{ 0 };
        bool     activeSetB{ false };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, activeLoadout);
            Wire::PackBoolLE(out, activeSetB);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, activeLoadout)
                && Wire::UnpackBoolLE(d, off, max, activeSetB);
        }
    };

    struct S2C_NPCQuestGiver {
        uint64_t player_id{ 0 };
        uint32_t character_level{ 0 };
        uint64_t npc_id{ 0 };
        bool     prerequisites_met{ false };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, character_level);
            Wire::PackScalarLE(out, npc_id);
            Wire::PackBoolLE(out, prerequisites_met);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, character_level)
                && Wire::UnpackScalarLE(d, off, max, npc_id)
                && Wire::UnpackBoolLE(d, off, max, prerequisites_met);
        }
    };

    struct S2C_NPCInteract {
        uint64_t player_id{ 0 };
        uint64_t npc_id{ 0 };
        bool     interact_failed{ false };
        uint32_t dialog_tag{ 0 };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, npc_id);
            Wire::PackBoolLE(out, interact_failed);
            Wire::PackScalarLE(out, dialog_tag);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, npc_id)
                && Wire::UnpackBoolLE(d, off, max, interact_failed)
                && Wire::UnpackScalarLE(d, off, max, dialog_tag);
        }
    };

    struct S2C_EnvironmentInteract {
        uint64_t player_id{ 0 };
        uint64_t object_id{ 0 };
        bool     interact_failed{ false };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, object_id);
            Wire::PackBoolLE(out, interact_failed);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, object_id)
                && Wire::UnpackBoolLE(d, off, max, interact_failed);
        }
    };

    struct S2C_LootUpdate {
        uint64_t player_id{ 0 };
        uint64_t loot_id{ 0 };
        bool     is_rare{ false };
        bool     is_vaelith_drop{ false };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, loot_id);
            Wire::PackBoolLE(out, is_rare);
            Wire::PackBoolLE(out, is_vaelith_drop);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, loot_id)
                && Wire::UnpackBoolLE(d, off, max, is_rare)
                && Wire::UnpackBoolLE(d, off, max, is_vaelith_drop);
        }
    };

    struct S2C_TradeUpdate {
        uint64_t player_id{ 0 };
        uint64_t trade_partner_id{ 0 };
        bool     trade_successful{ false };
        uint32_t trade_update_tag{ 0 };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, trade_partner_id);
            Wire::PackBoolLE(out, trade_successful);
            Wire::PackScalarLE(out, trade_update_tag);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, trade_partner_id)
                && Wire::UnpackBoolLE(d, off, max, trade_successful)
                && Wire::UnpackScalarLE(d, off, max, trade_update_tag);
        }
    };

    struct S2C_QuestUpdate {
        uint64_t player_id{ 0 };
        uint32_t quest_id{ 0 };
        bool     quest_completed{ false };
        uint32_t quest_update_tag{ 0 };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, player_id);
            Wire::PackScalarLE(out, quest_id);
            Wire::PackBoolLE(out, quest_completed);
            Wire::PackScalarLE(out, quest_update_tag);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, player_id)
                && Wire::UnpackScalarLE(d, off, max, quest_id)
                && Wire::UnpackBoolLE(d, off, max, quest_completed)
                && Wire::UnpackScalarLE(d, off, max, quest_update_tag);
        }
    };

    // ============================================================
    //                    ASCENSION TREE (NEW)
    // ============================================================

    struct ReqVM {
        std::string text;
        bool        met{ false };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackStringLE(out, text);
            Wire::PackBoolLE(out, met);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackStringLE(d, off, max, text)
                && Wire::UnpackBoolLE(d, off, max, met);
        }
    };

    struct NodeVM {
        uint32_t               id{ 0 };
        std::string            name;
        uint8_t                kind{ 0 };      // mirrors NodeKind underlying type
        uint16_t               rank{ 0 };
        uint16_t               maxRank{ 0 };
        bool                   canIncrease{ false };
        uint16_t               nextCostRP{ 0 };
        std::vector<ReqVM>     reqs;
        std::vector<std::string> tags;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, id);
            Wire::PackStringLE(out, name);
            Wire::PackScalarLE(out, kind);
            Wire::PackScalarLE(out, rank);
            Wire::PackScalarLE(out, maxRank);
            Wire::PackBoolLE(out, canIncrease);
            Wire::PackScalarLE(out, nextCostRP);
            Wire::PackVectorLE(out, reqs);
            Wire::PackVectorLE(out, tags);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, id)
                && Wire::UnpackStringLE(d, off, max, name)
                && Wire::UnpackScalarLE(d, off, max, kind)
                && Wire::UnpackScalarLE(d, off, max, rank)
                && Wire::UnpackScalarLE(d, off, max, maxRank)
                && Wire::UnpackBoolLE(d, off, max, canIncrease)
                && Wire::UnpackScalarLE(d, off, max, nextCostRP)
                && Wire::UnpackVectorLE(d, off, max, reqs)
                && Wire::UnpackVectorLE(d, off, max, tags);
        }
    };

    struct ClusterVM {
        std::string         title;
        std::vector<NodeVM> nodes;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackStringLE(out, title);
            Wire::PackVectorLE(out, nodes);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackStringLE(d, off, max, title)
                && Wire::UnpackVectorLE(d, off, max, nodes);
        }
    };

    struct BranchVM {
        std::string           name;
        bool                  unlocked{ true };
        std::vector<ClusterVM> clusters;
        std::vector<NodeVM>     sideNodes;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackStringLE(out, name);
            Wire::PackBoolLE(out, unlocked);
            Wire::PackVectorLE(out, clusters);
            Wire::PackVectorLE(out, sideNodes);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackStringLE(d, off, max, name)
                && Wire::UnpackBoolLE(d, off, max, unlocked)
                && Wire::UnpackVectorLE(d, off, max, clusters)
                && Wire::UnpackVectorLE(d, off, max, sideNodes);
        }
    };

    struct TreeVM {
        int32_t               resonanceAvailable{ 0 };
        int32_t               resonanceSpent{ 0 };
        std::vector<BranchVM> branches;

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, resonanceAvailable);
            Wire::PackScalarLE(out, resonanceSpent);
            Wire::PackVectorLE(out, branches);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, resonanceAvailable)
                && Wire::UnpackScalarLE(d, off, max, resonanceSpent)
                && Wire::UnpackVectorLE(d, off, max, branches);
        }
    };

    struct RankResult {
        bool      ok{ false };
        std::string reason;
        NodeVM    updatedNode;
        int32_t   resonanceAvailable{ 0 };
        int32_t   resonanceSpent{ 0 };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackBoolLE(out, ok);
            Wire::PackStringLE(out, reason);
            updatedNode.Pack(out);
            Wire::PackScalarLE(out, resonanceAvailable);
            Wire::PackScalarLE(out, resonanceSpent);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackBoolLE(d, off, max, ok)
                && Wire::UnpackStringLE(d, off, max, reason)
                && updatedNode.Unpack(d, off, max)
                && Wire::UnpackScalarLE(d, off, max, resonanceAvailable)
                && Wire::UnpackScalarLE(d, off, max, resonanceSpent);
        }
    };
    // =================== Auth / Versioning (S2C) ===================

    enum class LoginFailReason : uint16_t {
        OK = 0,
        BadCredentials = 100,
        NoAccess = 101,
        RedeemNeeded = 102,
        UpdateRequired = 199,
        ServerBusy = 200
    };

    // Server → client: login result (and identity on success)
    struct S2C_LoginResult {
        uint8_t            ok{ 0 };               // 1=success, 0=fail
        LoginFailReason    reason{ LoginFailReason::OK };
        uint8_t            sessionGuid[16]{};     // valid if ok=1
        uint64_t           userId{ 0 };           // valid if ok=1
        uint64_t           charId{ 0 };           // valid if ok=1
        std::string        username;              // utf-8 (optional on fail)
        uint8_t            hasAlpha{ 0 };         // entitlement bit (valid if ok=1)

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, ok);
            Wire::PackEnumLE(out, reason);
            // sessionGuid raw
            out.insert(out.end(), sessionGuid, sessionGuid + 16);
            Wire::PackScalarLE(out, userId);
            Wire::PackScalarLE(out, charId);
            Wire::PackStringLE(out, username);
            Wire::PackScalarLE(out, hasAlpha);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            if (!Wire::UnpackScalarLE(d, off, max, ok)) return false;
            if (!Wire::UnpackEnumLE(d, off, max, reason)) return false;
            if (off + 16 > max) return false;
            std::memcpy(sessionGuid, d + off, 16); off += 16;
            if (!Wire::UnpackScalarLE(d, off, max, userId)) return false;
            if (!Wire::UnpackScalarLE(d, off, max, charId)) return false;
            if (!Wire::UnpackStringLE(d, off, max, username)) return false;
            if (!Wire::UnpackScalarLE(d, off, max, hasAlpha)) return false;
            return true;
        }
    };

    // Server → client: version/update directive (then disconnect)
    struct S2C_UpdateDirective {
        std::string targetVersion; // "0.0.1"
        std::string zipUrl;        // CDN url
        uint8_t     sha256[32]{};  // binary SHA-256 of zip
        uint64_t    bytes{ 0 };

        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackStringLE(out, targetVersion);
            Wire::PackStringLE(out, zipUrl);
            // sha256 raw
            out.insert(out.end(), sha256, sha256 + 32);
            Wire::PackScalarLE(out, bytes);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            if (!Wire::UnpackStringLE(d, off, max, targetVersion)) return false;
            if (!Wire::UnpackStringLE(d, off, max, zipUrl)) return false;
            if (off + 32 > max) return false;
            std::memcpy(sha256, d + off, 32); off += 32;
            if (!Wire::UnpackScalarLE(d, off, max, bytes)) return false;
            return true;
        }
    };
    struct S2C_ChatMessage {
        uint32_t                server_tick{ 0 };
        Shared::ChatChannel           channel{ Shared::ChatChannel::Local };
        // Sender (ids only; display names can be looked up client-side)
        uint64_t                from_user{ 0 };
        uint64_t                from_char{ 0 };
        uint64_t                from_entity{ 0 };
        // Optional recipient (for Whisper)
        uint64_t                to_user{ 0 };
        uint64_t                to_char{ 0 };
        // Payload
        std::string             text;        // utf-8 (bounded)
        uint8_t                 flags{ 0 };    // bitfield: 1=moderated, 2=system, etc.
    };
    struct S2C_NameplateUpdate {
        uint64_t entity_id{ 0 };   // world entity this name belongs to
        std::string name;        // utf-8, reasonable length (<64)
        uint8_t flags{ 0 };        // bit0=remove (when set, ignore `name`)
    };
    // after InventoryRow/S2C_InventorySummary

// Notify client to rebuild bag grid to new capacity
    struct S2C_InventoryGridResized {
        uint8_t newCapacity{ 32 };
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackScalarLE(out, newCapacity);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackScalarLE(d, off, max, newCapacity);
        }
    };

    // A small “delta of rows” packet (bag/armor/weapon changes)
    struct S2C_InventoryDelta {
        std::vector<InventoryRow> rows;
        void Pack(std::vector<uint8_t>& out) const {
            Wire::PackVectorLE(out, rows);
        }
        bool Unpack(const uint8_t* d, size_t& off, size_t max) {
            return Wire::UnpackVectorLE(d, off, max, rows);
        }
    };

} // namespace RiftHandler::S2C
