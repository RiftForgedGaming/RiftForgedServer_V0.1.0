//#pragma once
//
//#include <array>
//#include <atomic>
//#include <chrono>
//#include <condition_variable>
//#include <cstdint>
//#include <deque>
//#include <mutex>
//#include <string>
//#include <thread>
//#include <utility>
//#include <vector>
//#include <algorithm>
//
//// ---- RiftNet ----
//#include "include/RiftNet/RiftNet.hpp"
//
//// ---- RiftHandler wire + messages ----
//#include "include/net/rfh_wire_pack.hpp"
//
//// IMPORTANT: this must pull in client C2S PackBody shims + client S2C Unpack shims.
//// (Your project already has this pattern.)
//#include "include/net/client_shims.hpp"
//#include "include/net/Wire_Dispatch_Client.hpp"
//
//namespace RiftForgedAlpha {
//
//    namespace RWire = ::RiftHandler::Wire;
//
//    // -----------------------------
//    // Utility
//    // -----------------------------
//    inline std::uint64_t NowMs() noexcept {
//        using namespace std::chrono;
//        return (std::uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
//    }
//
//    inline std::array<std::uint8_t, 16> ParseGuidStringToBytes(const std::string& in) {
//        auto hex = [](char c) -> int {
//            if (c >= '0' && c <= '9') return c - '0';
//            c |= 0x20;
//            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
//            return -1;
//            };
//
//        std::string s;
//        s.reserve(32);
//        for (char c : in) {
//            if (c == '{' || c == '}' || c == '-' || c == ' ') continue;
//            s.push_back(c);
//        }
//        if (s.size() != 32) return {};
//
//        auto read_u32 = [&](int off) -> std::uint32_t {
//            std::uint32_t v = 0;
//            for (int i = 0; i < 8; i++) v = (v << 4) | (std::uint32_t)hex(s[off + i]);
//            return v;
//            };
//        auto read_u16 = [&](int off) -> std::uint16_t {
//            std::uint16_t v = 0;
//            for (int i = 0; i < 4; i++) v = (std::uint16_t)((v << 4) | (std::uint16_t)hex(s[off + i]));
//            return v;
//            };
//        auto read_u8 = [&](int off) -> std::uint8_t {
//            return (std::uint8_t)((hex(s[off]) << 4) | hex(s[off + 1]));
//            };
//
//        std::uint32_t data1 = read_u32(0);
//        std::uint16_t data2 = read_u16(8);
//        std::uint16_t data3 = read_u16(12);
//
//        std::uint8_t d4[8];
//        for (int i = 0; i < 8; i++) d4[i] = read_u8(16 + 2 * i);
//
//        std::array<std::uint8_t, 16> out{};
//        out[0] = (std::uint8_t)(data1 & 0xFF);
//        out[1] = (std::uint8_t)((data1 >> 8) & 0xFF);
//        out[2] = (std::uint8_t)((data1 >> 16) & 0xFF);
//        out[3] = (std::uint8_t)((data1 >> 24) & 0xFF);
//
//        out[4] = (std::uint8_t)(data2 & 0xFF);
//        out[5] = (std::uint8_t)((data2 >> 8) & 0xFF);
//
//        out[6] = (std::uint8_t)(data3 & 0xFF);
//        out[7] = (std::uint8_t)((data3 >> 8) & 0xFF);
//
//        for (int i = 0; i < 8; i++) out[8 + i] = d4[i];
//        return out;
//    }
//
//    // -----------------------------
//    // Config
//    // -----------------------------
//    struct ClientHelloBody {
//        std::uint16_t proto{ 2 };
//        std::uint16_t caps{ 0 };
//        std::uint32_t clientBuild{ 0 };
//        std::uint32_t launcherBuild{ 0 };
//    };
//
//    struct ClientConfig {
//        std::string host{ "127.0.0.1" };
//        std::uint16_t port{ 10101 };
//
//        // Optional: if present, SendSessionToken() can be called after connect.
//        std::array<std::uint8_t, 16> sessionSid{};
//        bool hasSessionSid{ false };
//
//        // Optional: send a hello right after connect.
//        ClientHelloBody hello{};
//
//        // Threading model
//        bool use_background_poll{ true };
//        bool use_tx_thread{ true };
//
//        // Connect wait (ms) for the "connected" event to arrive.
//        std::uint32_t connect_timeout_ms{ 1500 };
//    };
//
//    // -----------------------------
//    // Net client wrapper
//    // -----------------------------
//    class NetClient final {
//    public:
//        explicit NetClient(::RiftClientDispatch::IHandlers& handlers)
//            : handlers_(handlers) {
//        }
//
//        ~NetClient() { Disconnect(); }
//
//        NetClient(const NetClient&) = delete;
//        NetClient& operator=(const NetClient&) = delete;
//
//        bool Connect(const ClientConfig& cfg) {
//            Disconnect();
//            cfg_ = cfg;
//
//            ::RiftClientConfig ncfg{};
//            ncfg.event_callback = &NetClient::EventThunk;
//            ncfg.user_data = this;
//
//            h_ = ::rift_client_create(&ncfg);
//            if (!h_) return false;
//
//            if (::rift_client_connect(h_, cfg_.host.c_str(), cfg_.port) != RIFT_SUCCESS) {
//                ::rift_client_destroy(h_);
//                h_ = nullptr;
//                return false;
//            }
//
//            // If background poll is enabled, start it before waiting so events can arrive.
//            if (cfg_.use_background_poll) startPollThread_();
//
//            // Wait for connect event (and poll manually if background poll is disabled).
//            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(cfg_.connect_timeout_ms);
//            while (!connected_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
//                if (!cfg_.use_background_poll) (void)::rift_client_poll(h_, 1);
//                std::this_thread::sleep_for(std::chrono::milliseconds(2));
//            }
//
//            if (!connected_.load(std::memory_order_acquire)) {
//                Disconnect();
//                return false;
//            }
//
//            if (cfg_.use_tx_thread) startTxThread_();
//
//            // Post-connect handshake (raw frames; keep it fast and explicit).
//            SendClientHello(cfg_.hello);
//            //if (cfg_.hasSessionSid) SendSessionToken(cfg_.sessionSid);
//
//            return true;
//        }
//
//        void Disconnect() {
//            stopTxThread_();
//            stopPollThread_();
//
//            {
//                std::lock_guard<std::mutex> lk(inbox_mtx_);
//                inbox_.clear();
//            }
//
//            connected_.store(false, std::memory_order_release);
//
//            if (h_) {
//                ::rift_client_disconnect(h_);
//                // Give RiftNet a moment to drain/flush any pending state.
//                for (int i = 0; i < 10; ++i) (void)::rift_client_poll(h_, 5);
//                ::rift_client_destroy(h_);
//                h_ = nullptr;
//            }
//        }
//
//        bool IsConnected() const noexcept { return connected_.load(std::memory_order_acquire); }
//
//        // Main-thread: drain inbox and dispatch via RiftHandler.
//        // Call this once per frame (or more if you want).
//        void DispatchInbox() {
//            std::vector<std::vector<std::uint8_t>> local;
//            {
//                std::lock_guard<std::mutex> lk(inbox_mtx_);
//                if (inbox_.empty()) return;
//                local.swap(inbox_);
//            }
//
//            for (auto& pkt : local) {
//                if (pkt.empty()) continue;
//                // DispatchAll already hard-rails against infinite loop and calls your handler's
//                // OnBadPacket / OnUnknown / etc. as needed.
//                (void)::RiftClientDispatch::DispatchAll(handlers_, pkt.data(), pkt.size());
//            }
//        }
//
//        // Manual polling option (if you disabled background poll).
//        void PollOnce(std::uint32_t ms = 1) {
//            if (!h_) return;
//            (void)::rift_client_poll(h_, ms);
//        }
//
//        // -----------------------------
//        // Send helpers
//        // -----------------------------
//        void SendClientHello(const ClientHelloBody& hello) {
//            SendRawFrame(RWire::Kind::C2S_JoinRequest, &hello, (std::uint32_t)sizeof(hello), /*priority=*/true);
//        }
//
//        //void SendSessionToken(const std::array<std::uint8_t, 16>& sid) {
//        //    SendRawFrame(RWire::Kind::C2S_SessionToken, sid.data(), 16u, /*priority=*/true);
//        //}
//
//        void SendRawFrame(RWire::Kind kind, const void* body, std::uint32_t blen, bool priority) {
//            std::vector<std::uint8_t> out;
//            out.reserve((size_t)RWire::kHeaderLenOffset + (size_t)blen);
//
//            RWire::Header hdr{ (std::uint16_t)kind, RWire::kVersion, blen };
//            RWire::PackHeader(out, hdr);
//
//            if (blen && body) {
//                const auto* p = static_cast<const std::uint8_t*>(body);
//                out.insert(out.end(), p, p + blen);
//            }
//
//            enqueueSend_(std::move(out), priority);
//        }
//
//        template<class Msg>
//        void Send(const Msg& m, bool priority = false) {
//            // This uses RiftHandler::Wire::ToKind<Msg> specializations from your client pack shims.
//            // If a Msg has no ToKind specialization, it will fail at compile time (good).
//            std::vector<std::uint8_t> frame = ::RiftHandler::Pack(m);
//            enqueueSend_(std::move(frame), priority);
//        }
//
//    private:
//        // -----------------------------
//        // RiftNet callback
//        // -----------------------------
//        static void EventThunk(const ::RiftEvent* ev, void* user) {
//            auto* self = static_cast<NetClient*>(user);
//            if (!self) return;
//            self->OnEvent_(ev);
//        }
//
//        void OnEvent_(const ::RiftEvent* ev) {
//            if (!ev) return;
//
//            switch (ev->type) {
//            case RIFT_EVENT_CLIENT_CONNECTED:
//                connected_.store(true, std::memory_order_release);
//                break;
//
//            case RIFT_EVENT_CLIENT_DISCONNECTED:
//                connected_.store(false, std::memory_order_release);
//                // Clear buffers immediately; handlers/UI can react on their own.
//                {
//                    std::lock_guard<std::mutex> lk(inbox_mtx_);
//                    inbox_.clear();
//                }
//                break;
//
//            case RIFT_EVENT_PACKET_RECEIVED: {
//                const ::RiftPacket& p = ev->data.packet;
//                if (!p.data || p.size == 0) break;
//
//                {
//                    std::lock_guard<std::mutex> lk(inbox_mtx_);
//                    inbox_.emplace_back(p.data, p.data + p.size);
//                }
//
//                // critical: prevent per-packet heap leak
//                ::rift_packet_release(p.owned_handle);
//            } break;
//
//
//            default:
//                break;
//            }
//        }
//
//        // -----------------------------
//        // TX worker
//        // -----------------------------
//        struct TxItem {
//            std::vector<std::uint8_t> bytes;
//            bool priority{ false };
//        };
//
//        void enqueueSend_(std::vector<std::uint8_t>&& bytes, bool priority) {
//            if (!h_) return;
//
//            if (!cfg_.use_tx_thread) {
//                // Direct send (same thread as caller). Use this only if RiftNet send is safe for your call sites.
//                ::rift_client_send(h_, bytes.data(), (std::uint32_t)bytes.size());
//                return;
//            }
//
//            {
//                std::lock_guard<std::mutex> lk(tx_mtx_);
//                if (tx_q_.size() >= kMaxTxQ) {
//                    // Drop first non-priority; if all are priority, drop the new one.
//                    auto it = std::find_if(tx_q_.begin(), tx_q_.end(),
//                        [](const TxItem& i) { return !i.priority; });
//                    if (it != tx_q_.end()) tx_q_.erase(it);
//                    else return;
//                }
//                tx_q_.push_back(TxItem{ std::move(bytes), priority });
//            }
//            tx_cv_.notify_one();
//        }
//
//        void startTxThread_() {
//            tx_running_.store(true, std::memory_order_release);
//            tx_thread_ = std::jthread([this](std::stop_token st) {
//                while (!st.stop_requested() && tx_running_.load(std::memory_order_acquire)) {
//                    TxItem item;
//                    {
//                        std::unique_lock<std::mutex> lk(tx_mtx_);
//                        tx_cv_.wait(lk, [&] {
//                            return st.stop_requested()
//                                || !tx_running_.load(std::memory_order_acquire)
//                                || !tx_q_.empty();
//                            });
//                        if (st.stop_requested() || !tx_running_.load(std::memory_order_acquire)) break;
//                        item = std::move(tx_q_.front());
//                        tx_q_.pop_front();
//                    }
//                    if (h_ && !item.bytes.empty()) {
//                        ::rift_client_send(h_, item.bytes.data(), (std::uint32_t)item.bytes.size());
//                    }
//                }
//                });
//        }
//
//        void stopTxThread_() {
//            tx_running_.store(false, std::memory_order_release);
//            tx_cv_.notify_all();
//            if (tx_thread_.joinable()) tx_thread_.request_stop();
//            {
//                std::lock_guard<std::mutex> lk(tx_mtx_);
//                tx_q_.clear();
//            }
//        }
//
//        // -----------------------------
//        // Poll worker (RX)
//        // -----------------------------
//        void startPollThread_() {
//            poll_running_.store(true, std::memory_order_release);
//            poll_thread_ = std::jthread([this](std::stop_token st) {
//                while (!st.stop_requested() && poll_running_.load(std::memory_order_acquire)) {
//                    if (h_) (void)::rift_client_poll(h_, 1);
//                    std::this_thread::sleep_for(std::chrono::milliseconds(0));
//                }
//                });
//        }
//
//        void stopPollThread_() {
//            poll_running_.store(false, std::memory_order_release);
//            if (poll_thread_.joinable()) poll_thread_.request_stop();
//        }
//
//    private:
//        static constexpr size_t kMaxTxQ = 256;
//
//        ::RiftClientDispatch::IHandlers& handlers_;
//        ClientConfig cfg_{};
//
//        ::RiftClientHandle h_{ nullptr };
//        std::atomic<bool> connected_{ false };
//
//        // inbox (RX)
//        std::mutex inbox_mtx_;
//        std::vector<std::vector<std::uint8_t>> inbox_;
//
//        // tx thread
//        std::atomic<bool> tx_running_{ false };
//        std::jthread tx_thread_;
//        std::mutex tx_mtx_;
//        std::condition_variable tx_cv_;
//        std::deque<TxItem> tx_q_;
//
//        // poll thread
//        std::atomic<bool> poll_running_{ false };
//        std::jthread poll_thread_;
//    };
//
//} // namespace RiftForgedAlpha
