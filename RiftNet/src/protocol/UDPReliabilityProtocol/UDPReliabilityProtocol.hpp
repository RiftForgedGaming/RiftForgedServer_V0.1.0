#pragma once
#include "../packet/Packet.hpp"
#include <cstdint>
#include <vector>
#include <functional>
#include <chrono>
#include <mutex>
#include <list>

namespace RiftNet::Protocol {

    struct ReliableConnectionState {
        // --- Sequence management ---
        uint16_t nextOutgoingSequence{ 1 };
        uint16_t highestReceivedSequence{ 0 };
        uint32_t receivedSequenceBitfield{ 0 };

        // --- RTT / RTO estimation (LAN-friendly defaults) ---
        float smoothedRTT_ms{ 2.0f };
        float rttVariance_ms{ 1.0f };
        float retransmissionTimeout_ms{ 16.0f };
        bool  isFirstRTTSample{ true };

        // --- Reliability tracking ---
        struct SentPacket {
            uint16_t sequence;
            std::chrono::steady_clock::time_point timeSent;
            std::vector<uint8_t> data;
            int retries{ 0 };
        };
        std::list<SentPacket> unacknowledgedPackets;

        // --- Timing & status ---
        std::chrono::steady_clock::time_point lastPacketReceivedTime{ std::chrono::steady_clock::now() };
        bool hasPendingAckToSend{ false };

        // Ack flush cadence
        std::chrono::steady_clock::time_point lastAckFlushTime{};
        float ackFlushInterval_ms{ 1.0f }; // flush pending ACKs within ~1ms if no payload

        // (optional) instrumentation
        uint64_t stats_retransmits{ 0 };
        uint64_t stats_ack_only_sent{ 0 };

        // --- Thread safety ---
        mutable std::mutex stateMutex;
    };

    class UDPReliabilityProtocol {
    public:
        static bool ProcessIncomingHeader(ReliableConnectionState& state, const ReliabilityPacketHeader& header);

        static std::vector<uint8_t> PrepareOutgoingPacket(
            ReliableConnectionState& state,
            const uint8_t* payload,
            uint32_t payloadSize);

        static void ProcessRetransmissions(
            ReliableConnectionState& state,
            std::chrono::steady_clock::time_point now,
            const std::function<void(const std::vector<uint8_t>&)>& sendFunc);

        static bool IsConnectionTimedOut(
            const ReliableConnectionState& state,
            std::chrono::steady_clock::time_point now,
            std::chrono::seconds timeout);

        // NEW: build and optionally flush an ACK-only reliable frame (0-byte payload)
        static std::vector<uint8_t> PrepareAckOnlyPacket(ReliableConnectionState& state);

        static void MaybeFlushAck(
            ReliableConnectionState& state,
            std::chrono::steady_clock::time_point now,
            const std::function<void(const std::vector<uint8_t>&)>& sendFunc,
            float minIntervalMs = 1.0f);
    };

} // namespace RiftNet::Protocol
