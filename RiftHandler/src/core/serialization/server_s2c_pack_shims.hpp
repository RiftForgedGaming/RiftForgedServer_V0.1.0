#pragma once
#include <vector>
#include <cstdint>
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

#include "../s2c_messages/s2c_messages.hpp"
#include "rfh_wire_endian_and_serializers.hpp"
#include "rfh_wire_core.hpp"

// Only ToKind + FREE PackBody in this file.
// Do NOT define Wire::Pack here.

namespace RiftHandler::Wire {

    template<class Msg> struct ToKind;

    // ---- S2C kind mapping (update to your actual Kind enum names) ----
    template<> struct ToKind<::RiftHandler::S2C::S2C_Pong> { static constexpr Kind value = Kind::S2C_Pong; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_JoinSuccess> { static constexpr Kind value = Kind::S2C_JoinSuccess; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_JoinFailed> { static constexpr Kind value = Kind::S2C_JoinFailed; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_ResourceUpdate> { static constexpr Kind value = Kind::S2C_ResourceUpdate; };

    template<> struct ToKind<::RiftHandler::S2C::S2C_ActionAccepted> { static constexpr Kind value = Kind::S2C_ActionAccepted; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_ActionFailed> { static constexpr Kind value = Kind::S2C_ActionFailed; };

    template<> struct ToKind<::RiftHandler::S2C::SnapshotMsg> { static constexpr Kind value = Kind::S2C_Snapshot; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_RiftStep> { static constexpr Kind value = Kind::S2C_RiftStep; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_SpawnEffect> { static constexpr Kind value = Kind::S2C_SpawnEffect; };

    // Optional/UI lane kinds — include only if you send them over realtime channel
    template<> struct ToKind<::RiftHandler::S2C::S2C_NPCQuestGiver> { static constexpr Kind value = Kind::S2C_NPCQuestGiver; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_NPCInteract> { static constexpr Kind value = Kind::S2C_NPCInteract; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_EnvironmentInteract> { static constexpr Kind value = Kind::S2C_EnvironmentInteract; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_LootUpdate> { static constexpr Kind value = Kind::S2C_LootUpdate; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_TradeUpdate> { static constexpr Kind value = Kind::S2C_TradeUpdate; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_QuestUpdate> { static constexpr Kind value = Kind::S2C_QuestUpdate; };

    template<> struct ToKind<::RiftHandler::S2C::S2C_InventorySummary> {
        static constexpr Kind value = Kind::S2C_InventorySummary;
    };
    template<> struct ToKind<::RiftHandler::S2C::S2C_ActiveSetChanged> {
        static constexpr Kind value = Kind::S2C_ActiveSetChanged;
    };
    template<> struct ToKind<::RiftHandler::S2C::S2C_NameplateUpdate> {
        static constexpr Kind value = Kind::S2C_NameplateUpdate;
    };
    template<> struct ToKind<::RiftHandler::S2C::S2C_InventoryGridResized> { static constexpr Kind value = Kind::S2C_InventoryGridResized; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_InventoryDelta> { static constexpr Kind value = Kind::S2C_InventoryDelta; };
    // ...existing ToKind specializations...
    template<> struct ToKind<::RiftHandler::S2C::S2C_ChatMessage> {
        static constexpr Kind value = Kind::S2C_ChatMessage;
    };

    // ---- Tiny helpers for quantized net types ----
    inline void PackQPos3(std::vector<uint8_t>& out, const ::RiftHandler::S2C::QPos3& p) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, p.x);
        PackScalarLE(out, p.y);
        PackScalarLE(out, p.z);
    }

    inline void PackQQuat(std::vector<uint8_t>& out, const ::RiftHandler::S2C::QQuat& q) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, q.x);
        PackScalarLE(out, q.y);
        PackScalarLE(out, q.z);
        PackScalarLE(out, q.w);
    }

    template <class T>
    inline void PackCountLE(std::vector<uint8_t>& out, const T& vec) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, static_cast<uint32_t>(vec.size()));
    }
} // namespace RiftHandler::Wire


namespace RiftHandler::S2C {

    using ::RiftHandler::Wire::PackScalarLE;
    using ::RiftHandler::Wire::PackEnumLE;
    using ::RiftHandler::Wire::PackQPos3;
    using ::RiftHandler::Wire::PackQQuat;
    using ::RiftHandler::Wire::PackCountLE;

    // ---------------- Core / handshake ----------------
    inline void PackBody(std::vector<uint8_t>& out, const S2C_Pong& m) {
        PackScalarLE(out, m.server_tick);       // u32
        PackScalarLE(out, m.echo_client_seq);   // u32
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_JoinSuccess& m) {
        PackScalarLE(out, m.player_id);         // u64
        PackScalarLE(out, m.tick_hz);           // u16
        PackScalarLE(out, m.proto_version);     // u16
        PackScalarLE(out, m.motd_tag);          // u32 (string tag)
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_JoinFailed& m) {
        PackScalarLE(out, m.reason_code);       // i16
        PackScalarLE(out, m.reason_tag);        // u32 (string tag)
    }

    // ---------------- Resources ----------------
    inline void PackBody(std::vector<uint8_t>& out, const S2C_ResourceUpdate& m) {
        PackEnumLE(out, m.type);                // u8
        PackScalarLE(out, m.current_value);     // u32
        PackScalarLE(out, m.max_value);         // u32
    }

    // ---------------- Actions (accept/fail) ----------------
    inline void PackBody(std::vector<uint8_t>& out, const S2C_ActionAccepted& m) {
        PackScalarLE(out, m.server_tick);       // u32
        PackScalarLE(out, m.client_seq);        // u32
        PackEnumLE(out, m.kind);                // u8
        PackScalarLE(out, m.action_id);         // u32
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_ActionFailed& m) {
        PackScalarLE(out, m.server_tick);       // u32
        PackScalarLE(out, m.client_seq);        // u32
        PackEnumLE(out, m.kind);                // u8
        PackScalarLE(out, m.action_id);         // u32
        PackEnumLE(out, m.reason);              // u8
    }

    // ---------------- Snapshot ----------------
    inline void PackBody(std::vector<uint8_t>& out, const EntityState& e) {
        PackScalarLE(out, e.id);                // u64
        PackQPos3(out, e.pos);                  // i32 * 3
        PackQQuat(out, e.rot);                  // i16 * 4
        PackScalarLE(out, e.current_health);    // u16
        PackScalarLE(out, e.max_health);        // u16
        PackScalarLE(out, e.current_will);      // u16
        PackScalarLE(out, e.max_will);          // u16
        PackEnumLE(out, e.anim);                // u16 (backed by your enum)
        PackScalarLE(out, e.status_bits);       // u64
        PackScalarLE(out, e.flags);             // u8
    }

    inline void PackBody(std::vector<uint8_t>& out, const SnapshotMsg& m) {
        PackScalarLE(out, m.server_tick);       // u32
        PackCountLE(out, m.entity_states);      // u32 count
        for (const auto& e : m.entity_states) {
            PackBody(out, e);
        }
    }

    // ---------------- Effects ----------------
    inline void PackBody(std::vector<uint8_t>& out, const EffectParam& p) {
        PackScalarLE(out, p.key);               // u16
        PackScalarLE(out, p.value);             // f32
    }

    inline void PackBody(std::vector<uint8_t>& out, const RiftStepEffectPayload& e) {
        PackEnumLE(out, e.kind);                // u8
        PackScalarLE(out, e.effect_tag);        // u32
        PackScalarLE(out, e.lod);               // u8
        PackCountLE(out, e.params);             // u32
        for (const auto& param : e.params) {
            PackBody(out, param);
        }
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_RiftStep& m) {
        PackScalarLE(out, m.server_tick);           // u32
        PackScalarLE(out, m.instigator_entity_id);  // u64
        PackQPos3(out, m.actual_start_position);
        PackQPos3(out, m.calculated_target_position);
        PackQPos3(out, m.actual_final_position);
        PackScalarLE(out, m.cosmetic_travel_ms);    // u16

        PackScalarLE(out, m.vfx_start_tag);         // u32
        PackScalarLE(out, m.vfx_travel_tag);        // u32
        PackScalarLE(out, m.vfx_end_tag);           // u32

        PackCountLE(out, m.entry_effects);          // u32
        for (const auto& e : m.entry_effects) PackBody(out, e);

        PackCountLE(out, m.exit_effects);           // u32
        for (const auto& e : m.exit_effects)  PackBody(out, e);
    }

    inline void PackBody(std::vector<uint8_t>& out, const EffectData& e) {
        PackScalarLE(out, e.effect_tag);            // u32
        PackScalarLE(out, e.variant);               // u8
        PackScalarLE(out, e.lod);                   // u8
        PackCountLE(out, e.params);                 // u32
        for (const auto& p : e.params) PackBody(out, p);
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_SpawnEffect& m) {
        PackScalarLE(out, m.server_tick);           // u32
        PackScalarLE(out, m.source_entity_id);      // u64
        PackScalarLE(out, m.target_entity_id);      // u64
        PackQPos3(out, m.position);                 // i32 * 3
        PackScalarLE(out, m.dir_x);                 // i16
        PackScalarLE(out, m.dir_y);                 // i16
        PackScalarLE(out, m.dir_z);                 // i16
        PackScalarLE(out, m.lifespan_ms);           // u16
        PackScalarLE(out, m.flags);                 // u16

        PackCountLE(out, m.effects);                // u32
        for (const auto& e : m.effects) PackBody(out, e);
    }

    // ---------------- UI / low-rate messages (no strings) ----------------
    inline void PackBody(std::vector<uint8_t>& out, const S2C_NPCQuestGiver& m) {
        PackScalarLE(out, m.player_id);             // u64
        PackScalarLE(out, m.character_level);       // u32
        PackScalarLE(out, m.npc_id);                // u64
        PackScalarLE(out, m.prerequisites_met);     // bool->u8/u32 based on PackScalarLE
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_NPCInteract& m) {
        PackScalarLE(out, m.player_id);             // u64
        PackScalarLE(out, m.npc_id);                // u64
        PackScalarLE(out, m.interact_failed);       // bool
        PackScalarLE(out, m.dialog_tag);            // u32
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_EnvironmentInteract& m) {
        PackScalarLE(out, m.player_id);             // u64
        PackScalarLE(out, m.object_id);             // u64
        PackScalarLE(out, m.interact_failed);       // bool
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_LootUpdate& m) {
        PackScalarLE(out, m.player_id);             // u64
        PackScalarLE(out, m.loot_id);               // u64
        PackScalarLE(out, m.is_rare);               // bool
        PackScalarLE(out, m.is_vaelith_drop);       // bool
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_TradeUpdate& m) {
        PackScalarLE(out, m.player_id);             // u64
        PackScalarLE(out, m.trade_partner_id);      // u64
        PackScalarLE(out, m.trade_successful);      // bool
        PackScalarLE(out, m.trade_update_tag);      // u32
    }

    inline void PackBody(std::vector<uint8_t>& out, const S2C_QuestUpdate& m) {
        PackScalarLE(out, m.player_id);             // u64
        PackScalarLE(out, m.quest_id);              // u32
        PackScalarLE(out, m.quest_completed);       // bool
        PackScalarLE(out, m.quest_update_tag);      // u32
    }
    // InventoryRow
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::S2C::InventoryRow& r) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;
        PackScalarLE(out, r.iid);             // u64
        PackScalarLE(out, r.defId);           // u32
        PackEnumLE(out, r.where);           // u8
        PackScalarLE(out, r.loadoutOrSlot);   // u8  (slotIdx OR loadoutIdx)
        PackScalarLE(out, r.setAB);           // u8  (0=A,1=B) or 0 for armor/bag
        PackScalarLE(out, r.hand);            // u8  (0=main,1=off) or 0 for armor/bag
    }

    // S2C_InventorySummary
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_InventorySummary& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackBoolLE;
        using ::RiftHandler::Wire::PackCountLE;

        PackScalarLE(out, m.activeLoadout);   // u32
        PackBoolLE(out, m.activeSetB);      // u8/bool

        PackCountLE(out, m.rows);             // u32
        for (const auto& r : m.rows) {
            PackBody(out, r);
        }
    }

    // S2C_ActiveSetChanged
    inline void PackBody(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_ActiveSetChanged& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackBoolLE;

        PackScalarLE(out, m.activeLoadout);   // u32
        PackBoolLE(out, m.activeSetB);      // u8/bool
    }

    static inline void PackStr16(std::vector<uint8_t>& out, const std::string& s) {
        using ::RiftHandler::Wire::PackScalarLE;
        const auto n = static_cast<uint16_t>(std::min<size_t>(s.size(), 0xFFFF));
        PackScalarLE(out, n);
        out.insert(out.end(), s.data(), s.data() + n);
    }


    inline void PackBody(std::vector<uint8_t>& out, const S2C_NameplateUpdate& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        const size_t kMax = 64; // hard cap on wire
        const std::string bounded = (m.name.size() > kMax) ? m.name.substr(0, kMax) : m.name;

        PackScalarLE(out, m.entity_id);   // u64
        PackStr16(out, bounded);          // u16 + bytes
        PackScalarLE(out, m.flags);       // u8
    }
    // --- Inventory Grid resized (tiny UI hint)
    inline void PackBody(std::vector<uint8_t>& out, const S2C_InventoryGridResized& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, m.newCapacity);   // u8
    }

    // --- Inventory delta (one-or-more rows)
    inline void PackBody(std::vector<uint8_t>& out, const S2C_InventoryDelta& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        // count
        PackScalarLE(out, static_cast<uint32_t>(m.rows.size()));
        // rows
        for (const auto& r : m.rows) {
            PackBody(out, r); // reuses PackBody(InventoryRow)
        }
    }
    inline void PackBody(std::vector<uint8_t>& out, const S2C_ChatMessage& m) {
        using ::RiftHandler::Wire::PackScalarLE;
        using ::RiftHandler::Wire::PackEnumLE;

        // Bound text length (just in case we didn't already)
        const size_t kMaxText = 256;
        const std::string text = (m.text.size() > kMaxText) ? m.text.substr(0, kMaxText) : m.text;

        PackScalarLE(out, m.server_tick);     // u32
        PackEnumLE(out, m.channel);           // u8 (Shared::Channel)
        PackScalarLE(out, m.from_user);       // u64
        PackScalarLE(out, m.from_char);       // u64
        PackScalarLE(out, m.from_entity);     // u64
        PackScalarLE(out, m.to_user);         // u64
        PackScalarLE(out, m.to_char);         // u64

        // str16 helper (already present in this file)
        PackStr16(out, text);

        PackScalarLE(out, m.flags);           // u8
    }

} // namespace RiftHandler::S2C
