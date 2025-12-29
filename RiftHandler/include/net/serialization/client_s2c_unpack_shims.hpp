// RiftHandler/include/net/serialization/client_s2c_unpack_shims.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <array>
#include <type_traits>
#include <utility>
#include <cstring>

#include "include/s2c_messages/s2c_messages.hpp"
#include "include/net/serialization/rfh_wire_endian_and_serializers.hpp"

namespace RiftHandler::S2C {

    // -------------------------------------------------------------------------
    // Compile-time contract helpers (hard fail on schema drift)
    // -------------------------------------------------------------------------
    template<class T>
    inline constexpr bool dependent_false_v = false;

#define RFH_ASSERT_MEMBER(StructT, member) \
    static_assert(requires(StructT& x) { x.member; }, "Wire shim out of sync: missing member " #StructT "::" #member)

#define RFH_ASSERT_MEMBER_TYPE(StructT, member, TypeT) \
    static_assert(std::is_same_v<decltype(std::declval<StructT&>().member), TypeT>, \
        "Wire shim out of sync: " #StructT "::" #member " type mismatch")

    // -------------------------------------------------------------------------
    // Limits (defensive). Keep these aligned with your pack side.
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

    // -------------------------------------------------------------------------
    // Helpers
    // -------------------------------------------------------------------------
    static inline bool UnpackBytesFixed(const std::uint8_t* d, size_t& off, size_t max,
        std::uint8_t* out, size_t n)
    {
        if (off + n > max) return false;
        std::memcpy(out, d + off, n);
        off += n;
        return true;
    }

    static inline bool UnpackStr32Bounded(const uint8_t* d, size_t& off, size_t max,
        std::string& out, size_t maxChars)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        std::uint32_t n = 0;
        if (!UnpackScalarLE(d, off, max, n)) return false;
        if (n > maxChars) return false;
        if (off + static_cast<size_t>(n) > max) return false;

        out.assign(reinterpret_cast<const char*>(d + off), static_cast<size_t>(n));
        off += static_cast<size_t>(n);
        return true;
    }

    template<class CountT>
    static inline bool UnpackCountLE(const uint8_t* d, size_t& off, size_t max, CountT& outCount)
    {
        return ::RiftHandler::Wire::UnpackScalarLE(d, off, max, outCount);
    }

    static inline bool UnpackVecCount32Bounded(const uint8_t* d, size_t& off, size_t max,
        std::uint32_t& outCount, std::uint32_t bound)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        outCount = 0;
        if (!UnpackScalarLE(d, off, max, outCount)) return false;
        if (outCount > bound) return false;
        return true;
    }

    template <std::size_t N>
    static inline bool UnpackU8Array(const uint8_t* d, size_t& off, size_t max, std::array<std::uint8_t, N>& out)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        for (std::size_t i = 0; i < N; ++i) {
            if (!UnpackScalarLE(d, off, max, out[i])) return false;
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // Quantized net types
    // -------------------------------------------------------------------------
    inline bool UnpackQPos3(const uint8_t* d, size_t& off, size_t max, QPos3& p)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        return UnpackScalarLE(d, off, max, p.x)
            && UnpackScalarLE(d, off, max, p.y)
            && UnpackScalarLE(d, off, max, p.z);
    }

    inline bool UnpackQQuat(const uint8_t* d, size_t& off, size_t max, QQuat& q)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        return UnpackScalarLE(d, off, max, q.x)
            && UnpackScalarLE(d, off, max, q.y)
            && UnpackScalarLE(d, off, max, q.z)
            && UnpackScalarLE(d, off, max, q.w);
    }

    // -------------------------------------------------------------------------
    // Core
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_Pong& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.server_tick)
            && UnpackScalarLE(d, off, max, m.echo_client_seq);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_JoinSuccess& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        RFH_ASSERT_MEMBER(S2C_JoinSuccess, player_entity_id);
        RFH_ASSERT_MEMBER_TYPE(S2C_JoinSuccess, player_entity_id, Shared::EntityID);

        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.tick_hz)
            && UnpackScalarLE(d, off, max, m.proto_version)
            && UnpackScalarLE(d, off, max, m.motd_tag);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_JoinFailed& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.reason_code)
            && UnpackScalarLE(d, off, max, m.reason_tag);
    }

    // -------------------------------------------------------------------------
    // Resources
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_ResourceUpdate& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        m = {};
        return UnpackEnumLE(d, off, max, m.type)
            && UnpackScalarLE(d, off, max, m.current_value)
            && UnpackScalarLE(d, off, max, m.max_value);
    }

    // -------------------------------------------------------------------------
    // Actions
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_ActionAccepted& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.server_tick)
            && UnpackScalarLE(d, off, max, m.client_seq)
            && UnpackEnumLE(d, off, max, m.kind)
            && UnpackScalarLE(d, off, max, m.action_id)
            && UnpackScalarLE(d, off, max, m.projectile_entity_id);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_ActionFailed& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.server_tick)
            && UnpackScalarLE(d, off, max, m.client_seq)
            && UnpackEnumLE(d, off, max, m.kind)
            && UnpackScalarLE(d, off, max, m.action_id)
            && UnpackEnumLE(d, off, max, m.reason);
    }

    // -------------------------------------------------------------------------
    // Effects
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, EffectParam& p)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        p = {};
        return UnpackScalarLE(d, off, max, p.key)
            && UnpackScalarLE(d, off, max, p.value);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, RiftStepEffectPayload& e)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        e = {};
        if (!UnpackEnumLE(d, off, max, e.kind)) return false;
        if (!UnpackScalarLE(d, off, max, e.effect_tag)) return false;
        if (!UnpackScalarLE(d, off, max, e.lod)) return false;

        std::uint32_t count = 0;
        if (!UnpackVecCount32Bounded(d, off, max, count, kMaxEffectParams)) return false;

        e.params.clear();
        e.params.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            EffectParam p{};
            if (!Unpack(d, off, max, p)) return false;
            e.params.push_back(std::move(p));
        }
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, EffectData& e)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        e = {};
        if (!UnpackScalarLE(d, off, max, e.effect_tag)) return false;
        if (!UnpackScalarLE(d, off, max, e.variant)) return false;
        if (!UnpackScalarLE(d, off, max, e.lod)) return false;

        std::uint32_t count = 0;
        if (!UnpackVecCount32Bounded(d, off, max, count, kMaxEffectParams)) return false;

        e.params.clear();
        e.params.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            EffectParam p{};
            if (!Unpack(d, off, max, p)) return false;
            e.params.push_back(std::move(p));
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // Snapshots
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, EntityState& e)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackAnimStateLE;

        RFH_ASSERT_MEMBER(EntityState, resonance_level);
        RFH_ASSERT_MEMBER(EntityState, class_level);

        e = {};
        return UnpackScalarLE(d, off, max, e.id)
            && UnpackQPos3(d, off, max, e.pos)
            && UnpackQQuat(d, off, max, e.rot)
            && UnpackScalarLE(d, off, max, e.current_health)
            && UnpackScalarLE(d, off, max, e.max_health)
            && UnpackScalarLE(d, off, max, e.current_will)
            && UnpackScalarLE(d, off, max, e.max_will)
            && UnpackScalarLE(d, off, max, e.resonance_level)
            && UnpackScalarLE(d, off, max, e.class_level)
            && UnpackAnimStateLE(d, off, max, e.anim)
            && UnpackScalarLE(d, off, max, e.status_bits)
            && UnpackScalarLE(d, off, max, e.flags);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_Snapshot& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        std::uint32_t count = 0;

        if (!UnpackScalarLE(d, off, max, m.server_tick)) return false;
        if (!UnpackVecCount32Bounded(d, off, max, count, kMaxSnapshotEntities)) return false;

        m.entity_states.clear();
        m.entity_states.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            EntityState e{};
            if (!Unpack(d, off, max, e)) return false;
            m.entity_states.push_back(std::move(e));
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // RiftStep
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_RiftStep& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.server_tick)) return false;
        if (!UnpackScalarLE(d, off, max, m.instigator_entity_id)) return false;

        if (!UnpackQPos3(d, off, max, m.actual_start_position)) return false;
        if (!UnpackQPos3(d, off, max, m.calculated_target_position)) return false;
        if (!UnpackQPos3(d, off, max, m.actual_final_position)) return false;

        if (!UnpackScalarLE(d, off, max, m.cosmetic_travel_ms)) return false;

        if (!UnpackScalarLE(d, off, max, m.vfx_start_tag)) return false;
        if (!UnpackScalarLE(d, off, max, m.vfx_travel_tag)) return false;
        if (!UnpackScalarLE(d, off, max, m.vfx_end_tag)) return false;

        std::uint32_t entryCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, entryCount, kMaxRiftStepEffects)) return false;

        m.entry_effects.clear();
        m.entry_effects.reserve(entryCount);
        for (std::uint32_t i = 0; i < entryCount; ++i) {
            RiftStepEffectPayload e{};
            if (!Unpack(d, off, max, e)) return false;
            m.entry_effects.push_back(std::move(e));
        }

        std::uint32_t exitCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, exitCount, kMaxRiftStepEffects)) return false;

        m.exit_effects.clear();
        m.exit_effects.reserve(exitCount);
        for (std::uint32_t i = 0; i < exitCount; ++i) {
            RiftStepEffectPayload e{};
            if (!Unpack(d, off, max, e)) return false;
            m.exit_effects.push_back(std::move(e));
        }

        return true;
    }

    // -------------------------------------------------------------------------
    // Generic effect spawn
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_SpawnEffect& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.server_tick)) return false;
        if (!UnpackScalarLE(d, off, max, m.source_entity_id)) return false;
        if (!UnpackScalarLE(d, off, max, m.target_entity_id)) return false;
        if (!UnpackQPos3(d, off, max, m.position)) return false;

        if (!UnpackScalarLE(d, off, max, m.dir_x)) return false;
        if (!UnpackScalarLE(d, off, max, m.dir_y)) return false;
        if (!UnpackScalarLE(d, off, max, m.dir_z)) return false;

        if (!UnpackScalarLE(d, off, max, m.lifespan_ms)) return false;
        if (!UnpackScalarLE(d, off, max, m.flags)) return false;

        std::uint32_t count = 0;
        if (!UnpackVecCount32Bounded(d, off, max, count, kMaxSpawnEffects)) return false;

        m.effects.clear();
        m.effects.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            EffectData e{};
            if (!Unpack(d, off, max, e)) return false;
            m.effects.push_back(std::move(e));
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // Inventory
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, InventoryRow& r)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        r = {};
        return UnpackScalarLE(d, off, max, r.iid)
            && UnpackScalarLE(d, off, max, r.defId)
            && UnpackEnumLE(d, off, max, r.where)
            && UnpackScalarLE(d, off, max, r.loadoutOrSlot)
            && UnpackScalarLE(d, off, max, r.setAB)
            && UnpackScalarLE(d, off, max, r.hand);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_InventorySummary& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        std::uint32_t count = 0;

        if (!UnpackScalarLE(d, off, max, m.activeLoadout)) return false;
        if (!UnpackScalarLE(d, off, max, m.activeSetB)) return false;

        if (!UnpackVecCount32Bounded(d, off, max, count, kMaxInventoryRows)) return false;

        m.rows.clear();
        m.rows.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            InventoryRow r{};
            if (!Unpack(d, off, max, r)) return false;
            m.rows.push_back(std::move(r));
        }
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_ActiveSetChanged& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.activeLoadout)
            && UnpackScalarLE(d, off, max, m.activeSetB);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_InventoryGridResized& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.newCapacity);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_InventoryDelta& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        std::uint32_t count = 0;

        if (!UnpackVecCount32Bounded(d, off, max, count, kMaxInventoryRows)) return false;

        m.rows.clear();
        m.rows.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            InventoryRow r{};
            if (!Unpack(d, off, max, r)) return false;
            m.rows.push_back(std::move(r));
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // Ascension Tree VM (meta lane)
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, ReqVM& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        if (!UnpackStr32Bounded(d, off, max, m.text, kMaxVMTextChars)) return false;
        if (!UnpackScalarLE(d, off, max, m.met)) return false;
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, NodeVM& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.id)) return false;
        if (!UnpackStr32Bounded(d, off, max, m.name, kMaxNameChars)) return false;
        if (!UnpackScalarLE(d, off, max, m.kind)) return false;
        if (!UnpackScalarLE(d, off, max, m.rank)) return false;
        if (!UnpackScalarLE(d, off, max, m.maxRank)) return false;
        if (!UnpackScalarLE(d, off, max, m.canIncrease)) return false;
        if (!UnpackScalarLE(d, off, max, m.nextCostRP)) return false;

        std::uint32_t reqCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, reqCount, kMaxTreeReqsPerNode)) return false;

        m.reqs.clear();
        m.reqs.reserve(reqCount);
        for (std::uint32_t i = 0; i < reqCount; ++i) {
            ReqVM r{};
            if (!Unpack(d, off, max, r)) return false;
            m.reqs.push_back(std::move(r));
        }

        std::uint32_t tagCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, tagCount, kMaxTreeTagsPerNode)) return false;

        m.tags.clear();
        m.tags.reserve(tagCount);
        for (std::uint32_t i = 0; i < tagCount; ++i) {
            std::string t;
            if (!UnpackStr32Bounded(d, off, max, t, kMaxNameChars)) return false;
            m.tags.push_back(std::move(t));
        }

        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, ClusterVM& m)
    {
        m = {};

        if (!UnpackStr32Bounded(d, off, max, m.title, kMaxNameChars)) return false;

        std::uint32_t nodeCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, nodeCount, kMaxTreeNodesPerCluster)) return false;

        m.nodes.clear();
        m.nodes.reserve(nodeCount);
        for (std::uint32_t i = 0; i < nodeCount; ++i) {
            NodeVM n{};
            if (!Unpack(d, off, max, n)) return false;
            m.nodes.push_back(std::move(n));
        }
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, BranchVM& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackStr32Bounded(d, off, max, m.name, kMaxNameChars)) return false;
        if (!UnpackScalarLE(d, off, max, m.unlocked)) return false;

        std::uint32_t clusterCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, clusterCount, kMaxTreeClustersPerBr)) return false;

        m.clusters.clear();
        m.clusters.reserve(clusterCount);
        for (std::uint32_t i = 0; i < clusterCount; ++i) {
            ClusterVM c{};
            if (!Unpack(d, off, max, c)) return false;
            m.clusters.push_back(std::move(c));
        }

        std::uint32_t sideCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, sideCount, kMaxTreeSideNodes)) return false;

        m.sideNodes.clear();
        m.sideNodes.reserve(sideCount);
        for (std::uint32_t i = 0; i < sideCount; ++i) {
            NodeVM n{};
            if (!Unpack(d, off, max, n)) return false;
            m.sideNodes.push_back(std::move(n));
        }

        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, TreeVM& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.resonanceAvailable)) return false;
        if (!UnpackScalarLE(d, off, max, m.resonanceSpent)) return false;

        std::uint32_t brCount = 0;
        if (!UnpackVecCount32Bounded(d, off, max, brCount, kMaxTreeBranches)) return false;

        m.branches.clear();
        m.branches.reserve(brCount);
        for (std::uint32_t i = 0; i < brCount; ++i) {
            BranchVM b{};
            if (!Unpack(d, off, max, b)) return false;
            m.branches.push_back(std::move(b));
        }
        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, RankResult& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.ok)) return false;
        if (!UnpackStr32Bounded(d, off, max, m.reason, kMaxVMReasonChars)) return false;
        if (!Unpack(d, off, max, m.updatedNode)) return false;
        if (!UnpackScalarLE(d, off, max, m.resonanceAvailable)) return false;
        if (!UnpackScalarLE(d, off, max, m.resonanceSpent)) return false;
        return true;
    }

    // -------------------------------------------------------------------------
    // Auth / Versioning (meta lane)
    // -------------------------------------------------------------------------

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_LoginResult& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        m = {};

        if (!UnpackScalarLE(d, off, max, m.ok)) return false;
        if (!UnpackEnumLE(d, off, max, m.reason)) return false;

        // Wire is always 16 bytes, no length prefix.
        // Storage is expected to be contiguous and byte-addressable.
        static_assert(sizeof(m.sessionGuid) == 16, "S2C_LoginResult::sessionGuid must be 16 bytes.");
        if (!UnpackBytesFixed(d, off, max,
            reinterpret_cast<std::uint8_t*>(m.sessionGuid.data()),
            m.sessionGuid.size()))
        {
            return false;
        }

        if (!UnpackScalarLE(d, off, max, m.userId)) return false;
        if (!UnpackScalarLE(d, off, max, m.charId)) return false;

        if (!UnpackStr32Bounded(d, off, max, m.username, kMaxUsernameChars)) return false;

        if (!UnpackScalarLE(d, off, max, m.hasAlpha)) return false;
        return true;
    }


    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_UpdateDirective& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackStr32Bounded(d, off, max, m.targetVersion, kMaxVersionChars)) return false;
        if (!UnpackStr32Bounded(d, off, max, m.zipUrl, kMaxUrlChars)) return false;

        if (!UnpackU8Array(d, off, max, m.sha256)) return false;

        if (!UnpackScalarLE(d, off, max, m.bytes)) return false;
        return true;
    }

    // -------------------------------------------------------------------------
    // Chat
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_ChatMessage& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        using ::RiftHandler::Wire::UnpackEnumLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.server_tick)) return false;
        if (!UnpackEnumLE(d, off, max, m.channel)) return false;

        if (!UnpackScalarLE(d, off, max, m.from_user)) return false;
        if (!UnpackScalarLE(d, off, max, m.from_char)) return false;
        if (!UnpackScalarLE(d, off, max, m.from_entity)) return false;

        if (!UnpackScalarLE(d, off, max, m.to_user)) return false;
        if (!UnpackScalarLE(d, off, max, m.to_char)) return false;

        if (!UnpackStr32Bounded(d, off, max, m.text, kMaxChatTextChars)) return false;
        if (!UnpackScalarLE(d, off, max, m.flags)) return false;

        return true;
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_NameplateUpdate& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;

        m = {};
        if (!UnpackScalarLE(d, off, max, m.entity_id)) return false;
        if (!UnpackStr32Bounded(d, off, max, m.name, kMaxNameChars)) return false;
        if (!UnpackScalarLE(d, off, max, m.flags)) return false;
        return true;
    }

    // -------------------------------------------------------------------------
    // World interactions (meta lane)
    // -------------------------------------------------------------------------
    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_NPCQuestGiver& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.character_level)
            && UnpackScalarLE(d, off, max, m.npc_entity_id)
            && UnpackScalarLE(d, off, max, m.prerequisites_met);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_NPCInteract& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.npc_entity_id)
            && UnpackScalarLE(d, off, max, m.interact_failed)
            && UnpackScalarLE(d, off, max, m.dialog_tag);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_EnvironmentInteract& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.object_entity_id)
            && UnpackScalarLE(d, off, max, m.interact_failed);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_LootUpdate& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.loot_entity_id)
            && UnpackScalarLE(d, off, max, m.is_rare)
            && UnpackScalarLE(d, off, max, m.is_vaelith_drop);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_TradeUpdate& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.trade_partner_entity_id)
            && UnpackScalarLE(d, off, max, m.trade_successful)
            && UnpackScalarLE(d, off, max, m.trade_update_tag);
    }

    inline bool Unpack(const uint8_t* d, size_t& off, size_t max, S2C_QuestUpdate& m)
    {
        using ::RiftHandler::Wire::UnpackScalarLE;
        m = {};
        return UnpackScalarLE(d, off, max, m.player_entity_id)
            && UnpackScalarLE(d, off, max, m.quest_id)
            && UnpackScalarLE(d, off, max, m.quest_completed)
            && UnpackScalarLE(d, off, max, m.quest_update_tag);
    }

#undef RFH_ASSERT_MEMBER
#undef RFH_ASSERT_MEMBER_TYPE

} // namespace RiftHandler::S2C
