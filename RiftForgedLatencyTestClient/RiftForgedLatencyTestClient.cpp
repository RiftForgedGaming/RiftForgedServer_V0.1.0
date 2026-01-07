#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#define NOMINMAX // Prevents Windows.h from defining min/max macros
#include <windows.h>
#include <spdlog/spdlog.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <functional>
#include <unordered_map>

// Existing Rift Protocol Headers
#include "include/RMath.hpp"
#include "include/RiftNet/RiftClient.hpp"
#include "include/c2s_messages/c2s_messages.hpp"
#include "include/s2c_messages/s2c_messages.hpp"
#include "include/net/rfh_wire_pack.hpp"
#include "include/net/client_shims.hpp"
#include "include/net/Wire_Dispatch_Client.hpp"
#include "include/LatencyTestClient/LatencyTestTransport.hpp"
#include "utilities/Logger/Logger.hpp"

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;
namespace S2C = ::RiftHandler::S2C;

// =======================================================
// Shared Architecture Definitions
// =======================================================

struct MiniT { float px{}, py{}, pz{}, yaw{}; uint8_t hp{}, will{}; };

struct TokenBucket {
    double rate_per_s{ 30.0 }, burst{ 8.0 }, tokens{ 1.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();

    bool consume(double n = 1.0) {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        // Using (std::min) to avoid macro interference
        tokens = (std::min)(burst, tokens + dt * rate_per_s);
        if (tokens >= n) { tokens -= n; return true; }
        return false;
    }
};

struct ClientRuntime {
    std::unordered_map<uint32_t, MiniT> ents;
    std::atomic<uint64_t> my_id{ 0 };
    uint32_t input_seq{ 0 };
    TokenBucket moveLimiter{ 30.0, 8.0, 1.0 };
    TokenBucket actionLimiter{ 15.0, 6.0, 1.0 };
};

namespace RiftClientDispatch {
    struct NoopHandlers : IHandlers {
        void On(const S2C::S2C_Pong&) override {}
        void On(const S2C::S2C_JoinSuccess&) override {}
        void On(const S2C::S2C_JoinFailed&) override {}
        void On(const S2C::S2C_ResourceUpdate&) override {}
        void On(const S2C::S2C_ActionAccepted&) override {}
        void On(const S2C::S2C_ActionFailed&) override {}
        void On(const S2C::S2C_Snapshot&) override {}
        void On(const S2C::S2C_RiftStep&) override {}
        void On(const S2C::S2C_SpawnEffect&) override {}
        void On(const S2C::S2C_InventorySummary&) override {}
        void On(const S2C::S2C_ActiveSetChanged&) override {}
        void On(const S2C::S2C_InventoryGridResized&) override {}
        void On(const S2C::S2C_InventoryDelta&) override {}
        void On(const S2C::TreeVM&) override {}
        void On(const S2C::RankResult&) override {}
        void On(const S2C::S2C_LoginResult&) override {}
        void On(const S2C::S2C_UpdateDirective&) override {}
        void On(const S2C::S2C_ChatMessage&) override {}
        void On(const S2C::S2C_NameplateUpdate&) override {}
        void On(const S2C::S2C_NPCQuestGiver&) override {}
        void On(const S2C::S2C_NPCInteract&) override {}
        void On(const S2C::S2C_EnvironmentInteract&) override {}
        void On(const S2C::S2C_LootUpdate&) override {}
        void On(const S2C::S2C_TradeUpdate&) override {}
        void On(const S2C::S2C_QuestUpdate&) override {}
    };
}

// =======================================================
// NetClient Wrapper (Namespace RiftForgedAlpha)
// =======================================================
namespace RiftForgedAlpha {

    struct ClientHelloBody {
        std::uint16_t proto{ 2 };
        std::uint16_t caps{ 0 };
        std::uint32_t clientBuild{ 1021 };
        std::uint32_t launcherBuild{ 1005 };
    };

    struct ClientConfig {
        std::string host{ "127.0.0.1" };
        std::uint16_t port{ 10102 };
        ClientHelloBody hello{};
        std::uint32_t connect_timeout_ms{ 1500 };
    };

    class NetClient final {
    public:
        explicit NetClient(::RiftClientDispatch::IHandlers& handlers) : handlers_(handlers) {}

        bool Connect(const ClientConfig& cfg) {
            cfg_ = cfg;
            if (!transport_.init(cfg_.host.c_str(), cfg_.port)) return false;

            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(cfg_.connect_timeout_ms);
            std::vector<RFAlpha::Net::ConnEvent> evs;

            while (!transport_.is_connected() && std::chrono::steady_clock::now() < deadline) {
                transport_.pump(1);
                transport_.drain_conn_events(evs);
                for (const auto& e : evs) {
                    if (e.type == RFAlpha::Net::ConnEvent::Type::Connected) break;
                    if (e.type == RFAlpha::Net::ConnEvent::Type::ConnectFailed) return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }

            if (transport_.is_connected()) {
                C2S::C2S_JoinRequestMsg join{};
                join.client_timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                Send(join, true);
                return true;
            }
            return false;
        }

        bool IsConnected() const { return transport_.is_connected(); }

        void DispatchInbox() {
            transport_.pump(0);
            std::vector<RFAlpha::Net::Packet> pkts;
            transport_.drain_packets(pkts);
            for (auto& pkt : pkts) {
                if (pkt.bytes.empty()) continue;
                (void)::RiftClientDispatch::DispatchAll(handlers_, pkt.bytes.data(), pkt.bytes.size());
            }
        }

        template<class Msg>
        void Send(const Msg& m, bool priority = false) {
            std::vector<std::uint8_t> frame = ::RiftHandler::Pack(m);
            if (priority) transport_.send_fast(transport_.conn_id(), frame);
            else transport_.send(transport_.conn_id(), frame);
        }

        void SendRawFrame(RWire::Kind kind, const void* body, std::uint32_t blen, bool priority) {
            std::vector<std::uint8_t> out;
            RWire::Header hdr{ (std::uint16_t)kind, RWire::kVersion, blen };
            RWire::PackHeader(out, hdr);
            if (blen && body) {
                const auto* p = static_cast<const std::uint8_t*>(body);
                out.insert(out.end(), p, p + blen);
            }
            if (priority) transport_.send_fast(transport_.conn_id(), out);
            else transport_.send(transport_.conn_id(), out);
        }

    private:
        ::RiftClientDispatch::IHandlers& handlers_;
        ClientConfig cfg_{};
        RFAlpha::Net::ClientTransport transport_{};
    };
}

// =======================================================
// Headless Bot Logic
// =======================================================

class RiftBot {
public:
    uint32_t botId;
    RiftClientDispatch::NoopHandlers handlers;
    RiftForgedAlpha::NetClient net;
    ClientRuntime rt;
    float currentYaw = 0.0f;
    float spawnX{ 2048.0f };
    float spawnZ{ 2048.0f };
    RiftBot(uint32_t id) : botId(id), net(handlers) {
        currentYaw = (float)(id * 0.0628f);
    }

    void Connect(const std::string& host, uint16_t port) {
        RiftForgedAlpha::ClientConfig cfg{};
        cfg.host = host;
        cfg.port = port;
        if (!net.Connect(cfg)) {
            spdlog::error("[Bot {}] Failed to connect", botId);
        }
    }

    void Tick(float dt) {
        if (!net.IsConnected()) return;
        net.DispatchInbox();

        currentYaw += 0.5f * dt;
        float aimX = std::sinf(currentYaw);
        float aimZ = std::cosf(currentYaw);

        SendMovement(0.0f, 1.0f, aimX, aimZ);

        if (rt.actionLimiter.consume(1.0)) {
            C2S::C2S_BasicAttackIntentMsg msg{};
            msg.client_timestamp_ms = GetNowMs();
            net.Send(msg, true);
        }
    }

private:
    uint64_t GetNowMs() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void SendMovement(float strafe, float forward, float aimX, float aimZ) {
        if (!rt.moveLimiter.consume()) return;
        std::vector<uint8_t> body;
        auto put_u8 = [&](uint8_t v) { body.push_back(v); };
        auto put_u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) put_u8(uint8_t((v >> (8 * i)) & 0xFF)); };
        auto put_u64 = [&](uint64_t v) { for (int i = 0; i < 8; i++) put_u8(uint8_t((v >> (8 * i)) & 0xFF)); };
        auto put_f32 = [&](float f) { uint32_t u; std::memcpy(&u, &f, 4); put_u32(u); };

        put_u64(GetNowMs());
        put_u32(++rt.input_seq);
        put_f32(strafe); put_f32(0.0f); put_f32(forward);
        put_f32(aimX); put_f32(0.0f); put_f32(aimZ);
        put_u32(0u);
        net.SendRawFrame(RWire::Kind::C2S_MovementInput, body.data(), (uint32_t)body.size(), false);
    }
};

int main(int argc, char** argv) {
    const int BOT_COUNT = 100;
    const char* host = "127.0.0.1";
    uint16_t port = 10102;
    const float spawnRadius = 25.0f; // Slightly larger radius for better separation
    RiftNet::Logging::Logger::Init();
    spdlog::info("Launching RiftForged Latency Test: {} clients", BOT_COUNT);

    std::vector<std::unique_ptr<RiftBot>> bots;
    for (int i = 0; i < BOT_COUNT; ++i) {
        auto bot = std::make_unique<RiftBot>(i);

        // Circular distribution logic
        float angle = i * (6.28318f / BOT_COUNT);
        bot->spawnX = 2048.0f + std::cosf(angle) * spawnRadius;
        bot->spawnZ = 2048.0f + std::sinf(angle) * spawnRadius;

        spdlog::info("[Orchestrator] Spawning Bot {}/{}...", i + 1, BOT_COUNT);

        bot->Connect(host, port);
        bots.push_back(std::move(bot));

        // --- THE FIX: Sleep Delay ---
        // 250ms allows the server to fully "seat" the player in the physics world
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    spdlog::info("All {} bots spawned. Transitioning to steady-state simulation.", BOT_COUNT);

    auto lastFrame = std::chrono::steady_clock::now();
    while (true) {
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;

        for (auto& bot : bots) {
            bot->Tick(dt);
        }

        // Limit the local simulation tick to ~30Hz
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }

    return 0;
}