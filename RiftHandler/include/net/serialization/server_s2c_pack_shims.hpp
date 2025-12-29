// RiftHandler/include/net/serialization/server_s2c_pack_shims.hpp
#pragma once

#include <vector>
#include <cstdint>
#include <string>
#include <algorithm>
#include <array>
#include <cassert>
#include <type_traits>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

#include "include/s2c_messages/s2c_messages.hpp"
#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp"
#include "include/net/rfh_wire_pack.hpp"

namespace RiftHandler::Wire {

    // Declared in rfh_wire_core.hpp; specialize here.
    template<class Msg> struct ToKind;

    // ==========================================================
    // Realtime S2C (10..99)
    // ==========================================================
    template<> struct ToKind<::RiftHandler::S2C::S2C_Pong> { static constexpr Kind value = Kind::S2C_Pong; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_JoinSuccess> { static constexpr Kind value = Kind::S2C_JoinSuccess; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_JoinFailed> { static constexpr Kind value = Kind::S2C_JoinFailed; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_ResourceUpdate> { static constexpr Kind value = Kind::S2C_ResourceUpdate; };

    template<> struct ToKind<::RiftHandler::S2C::S2C_ActionAccepted> { static constexpr Kind value = Kind::S2C_ActionAccepted; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_ActionFailed> { static constexpr Kind value = Kind::S2C_ActionFailed; };

    template<> struct ToKind<::RiftHandler::S2C::S2C_Snapshot> { static constexpr Kind value = Kind::S2C_Snapshot; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_RiftStep> { static constexpr Kind value = Kind::S2C_RiftStep; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_SpawnEffect> { static constexpr Kind value = Kind::S2C_SpawnEffect; };

    template<> struct ToKind<::RiftHandler::S2C::S2C_NPCQuestGiver> { static constexpr Kind value = Kind::S2C_NPCQuestGiver; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_NPCInteract> { static constexpr Kind value = Kind::S2C_NPCInteract; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_EnvironmentInteract> { static constexpr Kind value = Kind::S2C_EnvironmentInteract; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_LootUpdate> { static constexpr Kind value = Kind::S2C_LootUpdate; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_TradeUpdate> { static constexpr Kind value = Kind::S2C_TradeUpdate; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_QuestUpdate> { static constexpr Kind value = Kind::S2C_QuestUpdate; };

    // ==========================================================
    // Auth / Patch S2C (2100..2199)
    // ==========================================================
    template<> struct ToKind<::RiftHandler::S2C::S2C_LoginResult> { static constexpr Kind value = Kind::S2C_LoginResult; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_UpdateDirective> { static constexpr Kind value = Kind::S2C_UpdateDirective; };

    // ==========================================================
    // Inventory S2C (0x2800..)
    // ==========================================================
    template<> struct ToKind<::RiftHandler::S2C::S2C_InventorySummary> { static constexpr Kind value = Kind::S2C_InventorySummary; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_ActiveSetChanged> { static constexpr Kind value = Kind::S2C_ActiveSetChanged; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_InventoryGridResized> { static constexpr Kind value = Kind::S2C_InventoryGridResized; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_InventoryDelta> { static constexpr Kind value = Kind::S2C_InventoryDelta; };

    // ==========================================================
    // Ascension Tree S2C (0x2A00..)
    // ==========================================================
    template<> struct ToKind<::RiftHandler::S2C::S2C_AscensionTreeVM> { static constexpr Kind value = Kind::S2C_AscensionTreeVM; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_RankResult> { static constexpr Kind value = Kind::S2C_RankResult; };

    // ==========================================================
    // Chat / UI S2C (0x2900..)
    // ==========================================================
    template<> struct ToKind<::RiftHandler::S2C::S2C_ChatMessage> { static constexpr Kind value = Kind::S2C_ChatMessage; };
    template<> struct ToKind<::RiftHandler::S2C::S2C_NameplateUpdate> { static constexpr Kind value = Kind::S2C_NameplateUpdate; };

    // -------------------- helpers --------------------
    inline void PackQPos3(std::vector<std::uint8_t>& out, const ::RiftHandler::S2C::QPos3& p) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, p.x); PackScalarLE(out, p.y); PackScalarLE(out, p.z);
    }

    inline void PackQQuat(std::vector<std::uint8_t>& out, const ::RiftHandler::S2C::QQuat& q) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, q.x); PackScalarLE(out, q.y); PackScalarLE(out, q.z); PackScalarLE(out, q.w);
    }

    template<class T>
    inline void PackCountLE(std::vector<std::uint8_t>& out, const T& vec) {
        using ::RiftHandler::Wire::PackScalarLE;
        PackScalarLE(out, static_cast<std::uint32_t>(vec.size()));
    }

    template <std::size_t N>
    inline void PackU8Array(std::vector<std::uint8_t>& out, const std::array<std::uint8_t, N>& a) {
        using ::RiftHandler::Wire::PackScalarLE;
        for (std::size_t i = 0; i < N; ++i) PackScalarLE(out, a[i]);
    }

} // namespace RiftHandler::Wire

namespace RiftHandler::S2C {

    using ::RiftHandler::Wire::PackScalarLE;
    using ::RiftHandler::Wire::PackEnumLE;
    using ::RiftHandler::Wire::PackQPos3;
    using ::RiftHandler::Wire::PackQQuat;
    using ::RiftHandler::Wire::PackCountLE;
    using ::RiftHandler::Wire::PackU8Array;

    // -------------------------------------------------------------------------
    // Limits (must match client_s2c_unpack_shims.hpp)
    // -------------------------------------------------------------------------
    static constexpr std::uint32_t kMaxSnapshotEntities = 8192;
    static constexpr std::uint32_t kMaxEffectParams = 64;
    static constexpr std::uint32_t kMaxRiftStepEffects = 256;
    static constexpr std::uint32_t kMaxSpawnEffects = 256;
    static constexpr std::uint32_t kMaxInventoryRows = 4096;

    static constexpr std::uint32_t kMaxTreeBranches = 16;
    static constexpr std::uint32_t kMaxTreeClustersPerBr = 128;
    static constexpr std::uint32_t kMaxTreeNodesPerCluster = 512;
    static constexpr std::uint32_t kMaxTreeSideNodes = 512;
    static constexpr std::uint32_t kMaxTreeReqsPerNode = 128;
    static constexpr std::uint32_t kMaxTreeTagsPerNode = 128;

    static constexpr std::size_t   kMaxNameChars = 64;
    static constexpr std::size_t   kMaxChatTextChars = 256;
    static constexpr std::size_t   kMaxVMTextChars = 256;
    static constexpr std::size_t   kMaxVMReasonChars = 256;
    static constexpr std::size_t   kMaxVersionChars = 64;
    static constexpr std::size_t   kMaxUrlChars = 512;
    static constexpr std::size_t   kMaxUsernameChars = 64;

    static inline void PackStringBounded(std::vector<std::uint8_t>& out, const std::string& s, std::size_t maxChars) {
        using ::RiftHandler::Wire::PackStringLE;
        if (s.size() <= maxChars) { PackStringLE(out, s); return; }
        PackStringLE(out, std::string(s.data(), s.data() + maxChars));
    }

    // =========================================================================
    // Core / handshake
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_Pong& m) {
        PackScalarLE(out, m.server_tick);
        PackScalarLE(out, m.echo_client_seq);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_JoinSuccess& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.tick_hz);
        PackScalarLE(out, m.proto_version);
        PackScalarLE(out, m.motd_tag);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_JoinFailed& m) {
        PackScalarLE(out, m.reason_code);
        PackScalarLE(out, m.reason_tag);
    }

    // =========================================================================
    // Resources
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_ResourceUpdate& m) {
        PackEnumLE(out, m.type);
        PackScalarLE(out, m.current_value);
        PackScalarLE(out, m.max_value);
    }

    // =========================================================================
    // Actions
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_ActionAccepted& m) {
        PackScalarLE(out, m.server_tick);
        PackScalarLE(out, m.client_seq);
        PackEnumLE(out, m.kind);
        PackScalarLE(out, m.action_id);
        PackScalarLE(out, m.projectile_entity_id);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_ActionFailed& m) {
        PackScalarLE(out, m.server_tick);
        PackScalarLE(out, m.client_seq);
        PackEnumLE(out, m.kind);
        PackScalarLE(out, m.action_id);
        PackEnumLE(out, m.reason);
    }

    // =========================================================================
    // Snapshot
    // =========================================================================
    using ::RiftHandler::Wire::PackAnimStateLE;

    inline void PackBody(std::vector<std::uint8_t>& out, const EntityState& e) {
        PackScalarLE(out, e.id);
        PackQPos3(out, e.pos);
        PackQQuat(out, e.rot);

        PackScalarLE(out, e.current_health);
        PackScalarLE(out, e.max_health);
        PackScalarLE(out, e.current_will);
        PackScalarLE(out, e.max_will);

        PackScalarLE(out, e.resonance_level);
        PackScalarLE(out, e.class_level);

        PackAnimStateLE(out, e.anim);
        PackScalarLE(out, e.status_bits);
        PackScalarLE(out, e.flags);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_Snapshot& m) {
        assert(m.entity_states.size() <= kMaxSnapshotEntities);
        PackScalarLE(out, m.server_tick);
        PackCountLE(out, m.entity_states);
        for (const auto& e : m.entity_states) PackBody(out, e);
    }

    // =========================================================================
    // Effects
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const EffectParam& p) {
        PackScalarLE(out, p.key);
        PackScalarLE(out, p.value);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const RiftStepEffectPayload& e) {
        assert(e.params.size() <= kMaxEffectParams);
        PackEnumLE(out, e.kind);
        PackScalarLE(out, e.effect_tag);
        PackScalarLE(out, e.lod);
        PackCountLE(out, e.params);
        for (const auto& param : e.params) PackBody(out, param);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_RiftStep& m) {
        assert(m.entry_effects.size() <= kMaxRiftStepEffects);
        assert(m.exit_effects.size() <= kMaxRiftStepEffects);

        PackScalarLE(out, m.server_tick);
        PackScalarLE(out, m.instigator_entity_id);

        PackQPos3(out, m.actual_start_position);
        PackQPos3(out, m.calculated_target_position);
        PackQPos3(out, m.actual_final_position);

        PackScalarLE(out, m.cosmetic_travel_ms);

        PackScalarLE(out, m.vfx_start_tag);
        PackScalarLE(out, m.vfx_travel_tag);
        PackScalarLE(out, m.vfx_end_tag);

        PackCountLE(out, m.entry_effects);
        for (const auto& e : m.entry_effects) PackBody(out, e);

        PackCountLE(out, m.exit_effects);
        for (const auto& e : m.exit_effects) PackBody(out, e);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const EffectData& e) {
        assert(e.params.size() <= kMaxEffectParams);
        PackScalarLE(out, e.effect_tag);
        PackScalarLE(out, e.variant);
        PackScalarLE(out, e.lod);
        PackCountLE(out, e.params);
        for (const auto& p : e.params) PackBody(out, p);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_SpawnEffect& m) {
        assert(m.effects.size() <= kMaxSpawnEffects);

        PackScalarLE(out, m.server_tick);
        PackScalarLE(out, m.source_entity_id);
        PackScalarLE(out, m.target_entity_id);
        PackQPos3(out, m.position);

        PackScalarLE(out, m.dir_x);
        PackScalarLE(out, m.dir_y);
        PackScalarLE(out, m.dir_z);

        PackScalarLE(out, m.lifespan_ms);
        PackScalarLE(out, m.flags);

        PackCountLE(out, m.effects);
        for (const auto& e : m.effects) PackBody(out, e);
    }

    // =========================================================================
    // Inventory
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const InventoryRow& r) {
        PackScalarLE(out, r.iid);
        PackScalarLE(out, r.defId);
        PackEnumLE(out, r.where);
        PackScalarLE(out, r.loadoutOrSlot);
        PackScalarLE(out, r.setAB);
        PackScalarLE(out, r.hand);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_InventorySummary& m) {
        assert(m.rows.size() <= kMaxInventoryRows);
        PackScalarLE(out, m.activeLoadout);
        PackScalarLE(out, m.activeSetB);
        PackCountLE(out, m.rows);
        for (const auto& r : m.rows) PackBody(out, r);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_ActiveSetChanged& m) {
        PackScalarLE(out, m.activeLoadout);
        PackScalarLE(out, m.activeSetB);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_InventoryGridResized& m) {
        PackScalarLE(out, m.newCapacity);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_InventoryDelta& m) {
        assert(m.rows.size() <= kMaxInventoryRows);
        PackCountLE(out, m.rows);
        for (const auto& r : m.rows) PackBody(out, r);
    }

    // =========================================================================
    // Chat / nameplate
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_NameplateUpdate& m) {
        PackScalarLE(out, m.entity_id);
        PackStringBounded(out, m.name, kMaxNameChars);
        PackScalarLE(out, m.flags);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_ChatMessage& m) {
        PackScalarLE(out, m.server_tick);
        PackEnumLE(out, m.channel);

        PackScalarLE(out, m.from_user);
        PackScalarLE(out, m.from_char);
        PackScalarLE(out, m.from_entity);

        PackScalarLE(out, m.to_user);
        PackScalarLE(out, m.to_char);

        PackStringBounded(out, m.text, kMaxChatTextChars);
        PackScalarLE(out, m.flags);
    }

    // =========================================================================
    // World interactions
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_NPCQuestGiver& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.character_level);
        PackScalarLE(out, m.npc_entity_id);
        PackScalarLE(out, m.prerequisites_met);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_NPCInteract& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.npc_entity_id);
        PackScalarLE(out, m.interact_failed);
        PackScalarLE(out, m.dialog_tag);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_EnvironmentInteract& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.object_entity_id);
        PackScalarLE(out, m.interact_failed);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_LootUpdate& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.loot_entity_id);
        PackScalarLE(out, m.is_rare);
        PackScalarLE(out, m.is_vaelith_drop);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_TradeUpdate& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.trade_partner_entity_id);
        PackScalarLE(out, m.trade_successful);
        PackScalarLE(out, m.trade_update_tag);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_QuestUpdate& m) {
        PackScalarLE(out, m.player_entity_id);
        PackScalarLE(out, m.quest_id);
        PackScalarLE(out, m.quest_completed);
        PackScalarLE(out, m.quest_update_tag);
    }

    // =========================================================================
    // Ascension Tree VM (struct packers to match client Unpack)
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const ReqVM& m) {
        PackStringBounded(out, m.text, kMaxVMTextChars);
        PackScalarLE(out, m.met);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const NodeVM& m) {
        assert(m.reqs.size() <= kMaxTreeReqsPerNode);
        assert(m.tags.size() <= kMaxTreeTagsPerNode);

        PackScalarLE(out, m.id);
        PackStringBounded(out, m.name, kMaxNameChars);
        PackScalarLE(out, m.kind);
        PackScalarLE(out, m.rank);
        PackScalarLE(out, m.maxRank);
        PackScalarLE(out, m.canIncrease);
        PackScalarLE(out, m.nextCostRP);

        PackCountLE(out, m.reqs);
        for (const auto& r : m.reqs) PackBody(out, r);

        PackCountLE(out, m.tags);
        for (const auto& t : m.tags) PackStringBounded(out, t, kMaxNameChars);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const ClusterVM& m) {
        assert(m.nodes.size() <= kMaxTreeNodesPerCluster);
        PackStringBounded(out, m.title, kMaxNameChars);
        PackCountLE(out, m.nodes);
        for (const auto& n : m.nodes) PackBody(out, n);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const BranchVM& m) {
        assert(m.clusters.size() <= kMaxTreeClustersPerBr);
        assert(m.sideNodes.size() <= kMaxTreeSideNodes);

        PackStringBounded(out, m.name, kMaxNameChars);
        PackScalarLE(out, m.unlocked);

        PackCountLE(out, m.clusters);
        for (const auto& c : m.clusters) PackBody(out, c);

        PackCountLE(out, m.sideNodes);
        for (const auto& n : m.sideNodes) PackBody(out, n);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const TreeVM& m) {
        assert(m.branches.size() <= kMaxTreeBranches);

        PackScalarLE(out, m.resonanceAvailable);
        PackScalarLE(out, m.resonanceSpent);

        PackCountLE(out, m.branches);
        for (const auto& b : m.branches) PackBody(out, b);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const RankResult& m) {
        PackScalarLE(out, m.ok);
        PackStringBounded(out, m.reason, kMaxVMReasonChars);
        PackBody(out, m.updatedNode);
        PackScalarLE(out, m.resonanceAvailable);
        PackScalarLE(out, m.resonanceSpent);
    }

    // -------------------------------------------------------------------------
    // TOP-LEVEL Ascension messages (these were the missing pieces in your file)
    //
    // IMPORTANT: These assume wrapper member names:
    //   S2C_AscensionTreeVM { TreeVM tree; }
    //   S2C_RankResult      { RankResult result; }
    //
    // If your member names differ, change ONLY the member access line.
    // -------------------------------------------------------------------------
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_AscensionTreeVM& m) {
        PackBody(out, m.tree);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_RankResult& m) {
        PackBody(out, m.result);
    }

    // =========================================================================
    // Auth / Versioning (packers to match client Unpack)
    // =========================================================================
    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_LoginResult& m) {
        PackScalarLE(out, m.ok);
        PackEnumLE(out, m.reason);

        static_assert(std::tuple_size_v<decltype(m.sessionGuid)> == 16, "sessionGuid must be 16 bytes.");
        for (std::size_t i = 0; i < m.sessionGuid.size(); ++i) {
            PackScalarLE(out, static_cast<std::uint8_t>(m.sessionGuid[i]));
        }

        PackScalarLE(out, m.userId);
        PackScalarLE(out, m.charId);

        PackStringBounded(out, m.username, kMaxUsernameChars);

        PackScalarLE(out, m.hasAlpha);
    }

    inline void PackBody(std::vector<std::uint8_t>& out, const S2C_UpdateDirective& m) {
        PackStringBounded(out, m.targetVersion, kMaxVersionChars);
        PackStringBounded(out, m.zipUrl, kMaxUrlChars);
        PackU8Array(out, m.sha256);
        PackScalarLE(out, m.bytes);
    }

} // namespace RiftHandler::S2C
