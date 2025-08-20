#pragma once
#include <cstdint>
#include <vector>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <functional>
#include "../../core/networkio/NetworkEndpoint.hpp"
#pragma once
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <mswsock.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Mswsock.lib")

// ——— Tunables (can move to a config later) ———
#ifndef RF_TX_WORKERS
#define RF_TX_WORKERS 4
#endif
#ifndef RF_TX_POST_BATCH
#define RF_TX_POST_BATCH 64
#endif
#ifndef RF_TX_MAX_OUTSTANDING
#define RF_TX_MAX_OUTSTANDING 512
#endif
#ifndef RF_TX_BUFS_PER_WORKER
#define RF_TX_BUFS_PER_WORKER 2048
#endif
#ifndef RF_TX_MTU
#define RF_TX_MTU 1200
#endif

namespace RiftNet {


    // Job: plaintext frame for one client -> produce ciphertext -> send
    struct TxJob {
        const uint8_t* plaintext{ nullptr };
        uint32_t       plain_len{ 0 };
        const ClientEndpoint* cli{ nullptr };
        uint64_t       tick{ 0 };
        uint64_t       seq{ 0 };
        bool is_baseline{ false };
    };

    // Completion stats (optional)
    struct TxStats {
        std::atomic<uint64_t> posts{ 0 };
        std::atomic<uint64_t> comps{ 0 };
        std::atomic<uint64_t> drops{ 0 };
    };

    using EncryptFn = std::function<size_t(const uint8_t* in, size_t inlen,
        uint8_t* out, size_t outcap,
        const ClientEndpoint* cli, uint64_t tick)>;

    // Overlapped send context
    struct SendCtx {
        OVERLAPPED ov{};
        WSABUF     buf{};
        sockaddr_storage addr{};
        int        addrlen{ 0 };
        uint8_t* slab_ptr{ nullptr }; // points into pool
        size_t     slab_cap{ 0 };
        uint64_t   seq{ 0 };
        const ClientEndpoint* cli{ nullptr };
    };

    // Lock-free-ish MPSC ring (simple)
    template<typename T>
    class SpscQ {
    public:
        explicit SpscQ(size_t cap) : cap_(cap), q_(cap) {}
        bool push(const T& v) {
            size_t head = head_.load(std::memory_order_relaxed);
            size_t next = (head + 1) % cap_;
            if (next == tail_.load(std::memory_order_acquire)) return false;
            q_[head] = v;
            head_.store(next, std::memory_order_release);
            return true;
        }
        bool pop(T& out) {
            size_t tail = tail_.load(std::memory_order_relaxed);
            if (tail == head_.load(std::memory_order_acquire)) return false;
            out = q_[tail];
            tail_.store((tail + 1) % cap_, std::memory_order_release);
            return true;
        }
    private:
        size_t cap_;
        std::vector<T> q_;
        std::atomic<size_t> head_{ 0 }, tail_{ 0 };
    };

    // Packet slab
    class PacketPool {
    public:
        PacketPool(size_t count, size_t bytes);
        ~PacketPool();
        uint8_t* alloc();
        void     free(uint8_t* p);
        size_t   capacity() const { return cap_; }
        size_t   bufsize()  const { return stride_; }
    private:
        uint8_t* base_{ nullptr };
        size_t   cap_{ 0 };
        size_t   stride_{ 0 };
        std::mutex m_;
        std::vector<uint8_t*> freelist_;
    };

    class TxEngine {
    public:
        TxEngine(SOCKET sock, HANDLE iocp, EncryptFn enc);
        ~TxEngine();

        // Enqueue a broadcast: same plaintext for many clients
        void enqueue_broadcast(const uint8_t* frame, uint32_t len,
            const std::vector<ClientEndpoint>& clients,
            uint64_t tick);

        const TxStats& stats() const { return stats_; }

    private:
        void worker_thread();
        void io_thread();

    private:
        SOCKET sock_{ INVALID_SOCKET };
        HANDLE iocp_{ nullptr };
        EncryptFn enc_;

        PacketPool pool_;
        SpscQ<SendCtx*> ready_;        // to IO thread
        std::vector<std::thread> workers_;
        std::thread io_;

        std::mutex q_m_;
        std::condition_variable q_cv_;
        std::queue<TxJob> jobs_;       // producer: main thread
        std::atomic<uint64_t> frame_seq_{ 0 };

        std::atomic<bool> stop_{ false };
        std::atomic<uint32_t> outstanding_{ 0 };
        TxStats stats_;

        // function pointer for WSASendMsg (optional)
        LPFN_WSASENDMSG pWSASendMsg_{ nullptr };
    };

    // Pending queue state (declarations only)
    struct PendingQ {
        uint64_t next_seq{ 0 };
        std::unordered_map<uint64_t, SendCtx*> pending;
    };

    // DECLARATIONS ONLY (no definitions in the header!)
    extern std::mutex pend_mtx_;
    extern std::unordered_map<const ClientEndpoint*, PendingQ> pend_;
} // namespace RiftNet
