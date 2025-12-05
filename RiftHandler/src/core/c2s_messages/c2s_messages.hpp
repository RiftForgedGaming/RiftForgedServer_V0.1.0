    #pragma once
    #include <cstdint>
    #include <vector>
    #include <stdexcept>
    #include <cstring>
    #include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

    #include "../common_types/common_types.hpp"

using namespace RF;
namespace RiftHandler::C2S {
    #pragma pack(push, 1)

        struct InputMessage {
            uint64_t player_tick;
            uint32_t input_seq;
            uint32_t buttons;
            float move_x, move_y;
            float aim_x, aim_y;
        };

        // =================== Stream Helpers ===================
        struct StreamWriter {
            std::vector<uint8_t>& out;
            explicit StreamWriter(std::vector<uint8_t>& buffer) : out(buffer) {}

            template<typename T>
            void write(const T& value) {
                const uint8_t* ptr = reinterpret_cast<const uint8_t*>(&value);
                out.insert(out.end(), ptr, ptr + sizeof(T));
            }

            void writeBytes(const void* ptr, size_t len) {
                const uint8_t* p = static_cast<const uint8_t*>(ptr);
                out.insert(out.end(), p, p + len);
            }
        };

        struct StreamReader {
            const uint8_t* data;
            size_t size;
            size_t offset = 0;

            StreamReader(const uint8_t* d, size_t s) : data(d), size(s) {}

            template<typename T>
            T read() {
                if (offset + sizeof(T) > size)
                    throw std::runtime_error("Unpack overflow");
                T val;
                std::memcpy(&val, data + offset, sizeof(T));
                offset += sizeof(T);
                return val;
            }

            void readBytes(void* dest, size_t len) {
                if (offset + len > size)
                    throw std::runtime_error("Unpack overflow");
                std::memcpy(dest, data + offset, len);
                offset += len;
            }
        };

        // =================== Movement ===================
        struct MovementInputMsg {
            uint64_t client_timestamp_ms{ 0 };
            uint32_t input_sequence{ 0 };
            Vec3     local_direction_intent{ 0.0f, 0.0f, 0.0f };
            Vec3     aim_direction{ 0.0f, 0.0f, 1.0f };
            bool     is_sprinting{ false };
            bool     is_jumping{ false };
            bool     is_crouching{ false };
            uint8_t  stance{ 0 };

            std::vector<uint8_t> Pack() const {
                std::vector<uint8_t> out;
                out.reserve(64);
                StreamWriter w(out);

                w.write(client_timestamp_ms);
                w.write(input_sequence);
                w.write(local_direction_intent);
                w.write(aim_direction);
                w.write(is_sprinting);
                w.write(is_jumping);
                w.write(is_crouching);
                w.write(stance);

                return out;
            }

            static MovementInputMsg Unpack(const uint8_t* data, size_t size) {
                StreamReader r(data, size);
                MovementInputMsg msg;

                msg.client_timestamp_ms = r.read<uint64_t>();
                msg.input_sequence = r.read<uint32_t>();
                msg.local_direction_intent = r.read<Vec3>();
                msg.aim_direction = r.read<Vec3>();
                msg.is_sprinting = r.read<bool>();
                msg.is_jumping = r.read<bool>();
                msg.is_crouching = r.read<bool>();
                msg.stance = r.read<uint8_t>();

                return msg;
            }
        };

        // =================== Turn Intent ===================
        struct TurnIntentMsg {
            uint64_t client_timestamp_ms;
            float    turn_delta_degrees;
        };

        // =================== RiftStep Activation ===================
           enum class RiftStepDirectionalIntent : uint8_t {
            Default_Backward = 0,
            Intentional_Forward = 1,
            Intentional_Backward = 2,
            Intentional_Left = 3,
            Intentional_Right = 4
        };

        // flags for optional fields
        //enum : uint16_t {
        //    RSF_HAS_HINT_TARGET = 1 << 0,  // packs client_hint_target (Vec3)
        //    RSF_RESERVED_1 = 1 << 1,
        //    RSF_RESERVED_2 = 1 << 2
        //};

        struct RiftStepActivationMsg {
            uint64_t                    client_timestamp_ms{ 0 };
            RiftStepDirectionalIntent   directional_intent{ RiftStepDirectionalIntent::Default_Backward };
             enum flags {
            RSF_HAS_HINT_TARGET = 1 << 0,  // packs client_hint_target (Vec3)
            RSF_RESERVED_1 = 1 << 1,
            RSF_RESERVED_2 = 1 << 2
        };
            uint16_t                    flags{ 0 };               // set RSF_HAS_HINT_TARGET if supplying hint
            Vec3                        client_hint_target{};   // only present on wire if flag set
        };

        // =================== Basic Attack Intent ===================
        struct BasicAttackIntentMsg {
            uint64_t client_timestamp_ms;
            Vec3     aim_direction;
            uint64_t source_entity_id;
            uint64_t target_entity_id;
        };

        // =================== Use Ability ===================
        struct UseAbilityMsg {
            uint64_t client_timestamp_ms;
            uint32_t ability_id;
            uint64_t target_entity_id;
            Vec3     target_position;
        };

        struct InteractMsg {
            uint64_t client_timestamp_ms;
            uint64_t target_entity_id;
            Vec3     target_position;
        };
        // =================== Ping ===================
        struct PingMsg {
            uint64_t client_timestamp_ms;
        };
		// ================= Login Request ===================
        struct C2S_Login {
        char  token[512];   // JWT or HMAC ticket
        char  launcher_ver[16];
        uint32_t client_build;
        };

        // =================== Join Request ===================
        struct JoinRequestMsg {
            uint64_t client_timestamp_ms;
            char character_id_to_load[36]; // UUID
            char username[32];             // Display username
        };
        // ================= PLAYER SIM INTERACTION =============
        struct RequestInventory {
            uint64_t client_timestamp_ms;

        };

        struct SwapActiveSet {
            uint64_t client_timestamp_ms{ 0 };
            // Optional: if you send a value 0..2, server switches to that loadout and then swaps A<->B.
            // If you leave it at 0xFF, server uses current active loadout.
            uint8_t  loadout_index{ 0xFF };
            uint8_t  _pad0{ 0 }; uint16_t _pad1{ 0 };
        };

        struct RequestAscensionTree {
            uint64_t client_timestamp_ms;
            uint32_t charachter_id;
        };

        struct IncreaseNodeRank {
            uint64_t client_timestamp_ms;
            uint32_t charachter_id;
        };

        // Session token: launcher gives GUID; client sends once after hello.
        struct SessionTokenMsg {
            uint8_t guid[16]{};
            std::vector<uint8_t> Pack() const {
                std::vector<uint8_t> out; out.reserve(16);
                out.insert(out.end(), std::begin(guid), std::end(guid));
                return out;
            }
            static SessionTokenMsg Unpack(const uint8_t* data, size_t n) {
                if (n < 16) throw std::runtime_error("SessionTokenMsg: short body");
                SessionTokenMsg m{}; std::memcpy(m.guid, data, 16); return m;
            }
        };

        struct QuitMsg {
            uint64_t client_timestamp_ms;
		};
        // Reason codes mirror S2C enum, but kept here for client-side intent if needed
        enum class LoginFailReason : uint16_t {
            OK = 0,
            BadCredentials = 100,
            NoAccess = 101,
            RedeemNeeded = 102,
            UpdateRequired = 199,
            ServerBusy = 200
        };

        // Client → server: credentials-based login (encrypted channel)
        struct LoginCredentialsMsg {
            std::string email;        // utf-8
            std::string password;     // utf-8
            std::string channel;      // e.g. "alpha"
            std::string platform;     // e.g. "win-x64"
            std::string clientVersion;// e.g. "0.0.1"

            std::vector<uint8_t> Pack() const {
                std::vector<uint8_t> out; out.reserve(64);
                StreamWriter w(out);
                auto putStr = [&](const std::string& s) {
                    uint16_t L = (uint16_t)std::min<size_t>(s.size(), 0xFFFF);
                    w.write(L); if (L) w.writeBytes(s.data(), L);
                    };
                putStr(email);
                putStr(password);
                putStr(channel);
                putStr(platform);
                putStr(clientVersion);
                return out;
            }

            static LoginCredentialsMsg Unpack(const uint8_t* data, size_t size) {
                StreamReader r(data, size);
                auto getStr = [&] {
                    uint16_t L = r.read<uint16_t>();
                    std::string s; s.resize(L);
                    if (L) r.readBytes(s.data(), L);
                    return s;
                    };
                LoginCredentialsMsg m{};
                m.email = getStr();
                m.password = getStr();
                m.channel = getStr();
                m.platform = getStr();
                m.clientVersion = getStr();
                return m;
            }
        };

        // Client → server: redeem a license key (encrypted channel)
        struct RedeemKeyMsg {
            std::string code; // utf-8, human-entered

            std::vector<uint8_t> Pack() const {
                std::vector<uint8_t> out; out.reserve(16);
                StreamWriter w(out);
                uint16_t L = (uint16_t)std::min<size_t>(code.size(), 0xFFFF);
                w.write(L); if (L) w.writeBytes(code.data(), L);
                return out;
            }
            static RedeemKeyMsg Unpack(const uint8_t* data, size_t size) {
                StreamReader r(data, size);
                RedeemKeyMsg m{};
                uint16_t L = r.read<uint16_t>();
                m.code.resize(L);
                if (L) r.readBytes(m.code.data(), L);
                return m;
            }
        };

        // Client → server: resume with previously issued 16B session + version info
        struct SessionResumeMsg {
            uint8_t     sessionGuid[16]{}; // opaque 16 bytes from previous login
            std::string channel;           // "alpha"
            std::string clientVersion;     // "0.0.1"

            std::vector<uint8_t> Pack() const {
                std::vector<uint8_t> out; out.reserve(16 + 16);
                StreamWriter w(out);
                w.writeBytes(sessionGuid, 16);
                auto putStr = [&](const std::string& s) {
                    uint16_t L = (uint16_t)std::min<size_t>(s.size(), 0xFFFF);
                    w.write(L); if (L) w.writeBytes(s.data(), L);
                    };
                putStr(channel);
                putStr(clientVersion);
                return out;
            }
            static SessionResumeMsg Unpack(const uint8_t* data, size_t size) {
                StreamReader r(data, size);
                SessionResumeMsg m{};
                r.readBytes(m.sessionGuid, 16);
                auto getStr = [&] {
                    uint16_t L = r.read<uint16_t>();
                    std::string s; s.resize(L);
                    if (L) r.readBytes(s.data(), L);
                    return s;
                    };
                m.channel = getStr();
                m.clientVersion = getStr();
                return m;
            }
        };
        struct ChatSendMsg {
            uint64_t                client_timestamp_ms{ 0 };
            Shared::ChatChannel           channel{ Shared::ChatChannel::Local };
            std::string             text;            // utf-8, bounded at pack time
            std::string             targetName;      // for Whisper (utf-8, optional)

            // Optional helpers if you want local pack/unpack (we also provide shims)
            std::vector<uint8_t> Pack() const {
                std::vector<uint8_t> out; out.reserve(64);
                return out; // use pack shim file instead
            }
        };

        // =================== Inventory / Bag / Equip ===================

// ---- add to each new C2S struct in c2s_messages.hpp ----
        struct MoveGridMsg {
            uint32_t from{ 0 }; int32_t to{ 0 };
            static MoveGridMsg Unpack(const uint8_t* data, size_t n) {
                StreamReader r(data, n); MoveGridMsg m{};
                m.from = r.read<uint32_t>(); m.to = r.read<int32_t>(); return m;
            }
        };

        struct EquipArmorMsg {
            uint8_t slot{ 0 }; uint16_t playerLevel{ 1 }; uint64_t iid{ 0 };
            static EquipArmorMsg Unpack(const uint8_t* d, size_t n) {
                StreamReader r(d, n); EquipArmorMsg m{};
                m.slot = r.read<uint8_t>(); m.playerLevel = r.read<uint16_t>(); m.iid = r.read<uint64_t>(); return m;
            }
        };

        struct UnequipArmorMsg {
            uint8_t slot{ 0 }; uint8_t toGridHasValue{ 0 }; uint32_t toGrid{ 0 };
            static UnequipArmorMsg Unpack(const uint8_t* d, size_t n) {
                StreamReader r(d, n); UnequipArmorMsg m{};
                m.slot = r.read<uint8_t>(); m.toGridHasValue = r.read<uint8_t>(); m.toGrid = r.read<uint32_t>(); return m;
            }
        };

        struct EquipWeaponMsg {
            uint8_t loadout{ 0 }, set{ 0 }, hand{ 0 }; uint16_t playerLevel{ 1 }; uint64_t iid{ 0 };
            static EquipWeaponMsg Unpack(const uint8_t* d, size_t n) {
                StreamReader r(d, n); EquipWeaponMsg m{};
                m.loadout = r.read<uint8_t>(); m.set = r.read<uint8_t>(); m.hand = r.read<uint8_t>();
                m.playerLevel = r.read<uint16_t>(); m.iid = r.read<uint64_t>(); return m;
            }
        };

        struct UnequipWeaponMsg {
            uint8_t loadout{ 0 }, set{ 0 }, hand{ 0 }, toGridHasValue{ 0 }; uint32_t toGrid{ 0 };
            static UnequipWeaponMsg Unpack(const uint8_t* d, size_t n) {
                StreamReader r(d, n); UnequipWeaponMsg m{};
                m.loadout = r.read<uint8_t>(); m.set = r.read<uint8_t>(); m.hand = r.read<uint8_t>();
                m.toGridHasValue = r.read<uint8_t>(); m.toGrid = r.read<uint32_t>(); return m;
            }
        };

        struct ResizeGridMsg {
            uint8_t newCap{ 32 };
            static ResizeGridMsg Unpack(const uint8_t* d, size_t n) {
                StreamReader r(d, n); ResizeGridMsg m{}; m.newCap = r.read<uint8_t>(); return m;
            }
        };

        struct SetActiveSetMsg {
            uint8_t loadout{ 0 }, set{ 0 };
            static SetActiveSetMsg Unpack(const uint8_t* d, size_t n) {
                StreamReader r(d, n); SetActiveSetMsg m{}; m.loadout = r.read<uint8_t>(); m.set = r.read<uint8_t>(); return m;
            }
        };


    #pragma pack(pop)

    } // namespace RiftHandler::C2S
