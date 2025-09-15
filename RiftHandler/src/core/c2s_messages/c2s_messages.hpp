    #pragma once
    #include <cstdint>
    #include <vector>
    #include <stdexcept>
    #include <cstring>
    #include "../common_types/common_types.hpp"



    namespace RiftHandler::C2S {
        using Shared::Vec3;
        using Shared::Quaternion;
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
        enum : uint16_t {
            RSF_HAS_HINT_TARGET = 1 << 0,  // packs client_hint_target (Vec3)
            RSF_RESERVED_1 = 1 << 1,
            RSF_RESERVED_2 = 1 << 2
        };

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

        // =================== Join Request ===================
        struct JoinRequestMsg {
            uint64_t client_timestamp_ms;
            char character_id_to_load[36]; // UUID
            char username[32];             // Display username
        };

    #pragma pack(pop)

    } // namespace RiftHandler::C2S
