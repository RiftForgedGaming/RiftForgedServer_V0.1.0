#pragma once
#include <cstdint>
#include <vector>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>
#include <queue>
#include <functional>
#include <memory>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <mswsock.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Mswsock.lib")

#ifndef RF_TX_WORKERS
#define RF_TX_WORKERS 12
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

    using ConnId = std::uint64_t;

    // Minimal data needed to send packets to a client (no heavy types)
    struct EndpointView {
        sockaddr_storage addr{};
        int              addrlen{ 0 };
        ConnId           cid{ 0 };
    };

    struct TxJob {
        std::shared_ptr<const std::vector<std::uint8_t>> plain;
        ConnId         cid{ 0 };
        sockaddr_storage addr{};
        int            addrlen{ 0 };
        std::uint64_t  tick{ 0 };
        std::uint64_t  seq{ 0 };
        bool           is_baseline{ false };
    };

    struct TxStats {
        std::atomic<std::uint64_t> posts{ 0 };
        std::atomic<std::uint64_t> comps{ 0 };
        std::atomic<std::uint64_t> drops{ 0 };
    };

    // Encrypt/sign/compress by connection id
    // NOTE: no parameter names — avoids SAL macro collisions
    using EncryptByIdFn = std::function<std::size_t(
        const std::uint8_t*, std::size_t, std::uint8_t*, std::size_t, ConnId, std::uint64_t)>;

    struct SendCtx {
        OVERLAPPED ov{};
        WSABUF     buf{};
        sockaddr_storage addr{};
        int        addrlen{ 0 };
        std::uint8_t* slab_ptr{ nullptr };
        std::size_t  slab_cap{ 0 };
        std::uint64_t seq{ 0 };
    };

    template<typename T>
    class SpscQ {
    public:
        explicit SpscQ(std::size_t cap) : cap_(cap), q_(cap) {}
        bool push(const T& v) {
            std::size_t head = head_.load(std::memory_order_relaxed);
            std::size_t next = (head + 1) % cap_;
            if (next == tail_.load(std::memory_order_acquire)) return false;
            q_[head] = v;
            head_.store(next, std::memory_order_release);
            return true;
        }
        bool pop(T& out) {
            std::size_t tail = tail_.load(std::memory_order_relaxed);
            if (tail == head_.load(std::memory_order_acquire)) return false;
            out = q_[tail];
            tail_.store((tail + 1) % cap_, std::memory_order_release);
            return true;
        }
    private:
        std::size_t cap_;
        std::vector<T> q_;
        std::atomic<std::size_t> head_{ 0 }, tail_{ 0 };
    };

    class PacketPool {
    public:
        PacketPool(std::size_t count, std::size_t bytes);
        ~PacketPool();
        std::uint8_t* alloc();
        void          free(std::uint8_t* p);
        std::size_t   capacity() const { return cap_; }
        std::size_t   bufsize()  const { return stride_; }
    private:
        std::uint8_t* base_{ nullptr };
        std::size_t   cap_{ 0 };
        std::size_t   stride_{ 0 };
        std::mutex    m_;
        std::vector<std::uint8_t*> freelist_;
    };

    struct PendingQ {
        std::uint64_t next_seq{ 0 };
        std::unordered_map<std::uint64_t, SendCtx*> pending;
        bool inited{ false };
    };

    class TxEngine {
    public:
        TxEngine(SOCKET sock, HANDLE iocp, EncryptByIdFn enc);
        ~TxEngine();

        void enqueue_broadcast(const std::uint8_t* frame, std::uint32_t len,
            const std::vector<EndpointView>& clients,
            std::uint64_t tick);

        const TxStats& stats() const { return stats_; }

        static ConnId derive_conn_id(const sockaddr_storage& ss, int len);

    private:
        void worker_thread();
        void io_thread();

    private:
        SOCKET sock_{ INVALID_SOCKET };
        HANDLE iocp_{ nullptr };
        EncryptByIdFn enc_;

        PacketPool pool_;
        SpscQ<SendCtx*> ready_;
        std::vector<std::thread> workers_;
        std::thread io_;

        std::mutex q_m_;
        std::condition_variable q_cv_;
        std::queue<TxJob> jobs_;
        std::atomic<std::uint64_t> frame_seq_{ 0 };

        std::atomic<bool> stop_{ false };
        std::atomic<std::uint32_t> outstanding_{ 0 };
        TxStats stats_;

        std::mutex pend_mtx_;
        std::unordered_map<ConnId, PendingQ> pend_;

        LPFN_WSASENDMSG pWSASendMsg_{ nullptr };
    };

} // namespace RiftNet
