#include "pch.h"
#include "TxEngine.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ws2tcpip.h>
#include <cassert>
#include <algorithm>
#include <utility>
#include <cstring>

#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Mswsock.lib")

namespace RiftNet {

    // -------- PacketPool --------
    PacketPool::PacketPool(std::size_t count, std::size_t bytes) : cap_(count), stride_(bytes) {
        base_ = (std::uint8_t*)_aligned_malloc(count * bytes, 64);
        freelist_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) freelist_.push_back(base_ + i * bytes);
    }
    PacketPool::~PacketPool() { if (base_) _aligned_free(base_); }
    std::uint8_t* PacketPool::alloc() {
        std::lock_guard<std::mutex> lk(m_);
        if (freelist_.empty()) return nullptr;
        auto* p = freelist_.back(); freelist_.pop_back(); return p;
    }
    void PacketPool::free(std::uint8_t* p) {
        if (!p) return;
        std::lock_guard<std::mutex> lk(m_);
        freelist_.push_back(p);
    }

    static void* get_extension(SOCKET s, GUID guid) {
        void* fn = nullptr; DWORD bytes = 0;
        WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid),
            &fn, sizeof(fn), &bytes, nullptr, nullptr);
        return fn;
    }

    // FNV-1a 64 over sockaddr bytes
    ConnId TxEngine::derive_conn_id(const sockaddr_storage& ss, int len) {
        const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(&ss);
        std::uint64_t h = 1469598103934665603ull;
        for (int i = 0; i < len; ++i) { h ^= p[i]; h *= 1099511628211ull; }
        return h;
    }

    TxEngine::TxEngine(SOCKET sock, HANDLE iocp, EncryptByIdFn enc)
        : sock_(sock)
        , iocp_(iocp)
        , enc_(std::move(enc))
        , pool_(RF_TX_WORKERS* RF_TX_BUFS_PER_WORKER, RF_TX_MTU)
        , ready_(RF_TX_MAX_OUTSTANDING * 2)
    {
        GUID g = WSAID_WSASENDMSG;
        pWSASendMsg_ = (LPFN_WSASENDMSG)get_extension(sock_, g);

        for (int i = 0; i < RF_TX_WORKERS; i++)
            workers_.emplace_back(&TxEngine::worker_thread, this);

        io_ = std::thread(&TxEngine::io_thread, this);
    }

    TxEngine::~TxEngine() {
        stop_.store(true, std::memory_order_release);
        q_cv_.notify_all();
        for (auto& t : workers_) if (t.joinable()) t.join();
        if (io_.joinable()) io_.join();

        std::lock_guard<std::mutex> lk(pend_mtx_);
        for (auto& kv : pend_) {
            for (auto& it : kv.second.pending) {
                auto* ctx = it.second;
                pool_.free(ctx->slab_ptr);
                delete ctx;
            }
        }
        pend_.clear();
    }

    void TxEngine::enqueue_broadcast(const std::uint8_t* frame, std::uint32_t len,
        const std::vector<EndpointView>& clients,
        std::uint64_t tick)
    {
        const std::uint64_t seq = frame_seq_.fetch_add(1, std::memory_order_relaxed);
        auto plain = std::make_shared<std::vector<std::uint8_t>>(frame, frame + len);

        {   // init per-conn ordering
            std::lock_guard<std::mutex> lk(pend_mtx_);
            for (const auto& c : clients) {
                auto& q = pend_[c.cid];
                if (!q.inited) { q.next_seq = seq; q.inited = true; }
            }
        }
        {   // queue jobs
            std::unique_lock<std::mutex> lk(q_m_);
            for (const auto& c : clients) {
                TxJob j;
                j.plain = plain;
                j.cid = c.cid;
                j.addr = c.addr;
                j.addrlen = c.addrlen;
                j.tick = tick;
                j.seq = seq;
                j.is_baseline = false;
                jobs_.push(std::move(j));
            }
        }
        q_cv_.notify_all();
    }

    void TxEngine::worker_thread() {
        while (!stop_.load(std::memory_order_acquire)) {
            TxJob j{};
            {
                std::unique_lock<std::mutex> lk(q_m_);
                q_cv_.wait(lk, [&] { return stop_.load() || !jobs_.empty(); });
                if (stop_.load()) break;
                j = std::move(jobs_.front());
                jobs_.pop();
            }

            std::uint8_t* slab = pool_.alloc();
            if (!slab) { stats_.drops++; continue; }

            const std::size_t outlen = enc_(j.plain->data(), j.plain->size(),
                slab, pool_.bufsize(), j.cid, j.tick);
            if (!outlen || outlen > pool_.bufsize()) {
                pool_.free(slab); stats_.drops++; continue;
            }

            auto* ctx = new SendCtx();
            ZeroMemory(&ctx->ov, sizeof(ctx->ov));
            ctx->buf.buf = reinterpret_cast<char*>(slab);
            ctx->buf.len = static_cast<ULONG>(outlen);
            ctx->addr = j.addr;
            ctx->addrlen = j.addrlen;
            ctx->slab_ptr = slab;
            ctx->slab_cap = pool_.bufsize();
            ctx->seq = j.seq;

            {
                std::lock_guard<std::mutex> lk(pend_mtx_);
                pend_[j.cid].pending.emplace(j.seq, ctx);
            }
        }
    }

    void TxEngine::io_thread() {
        std::vector<SendCtx*> batch; batch.reserve(RF_TX_POST_BATCH);
        DWORD bytes = 0; ULONG_PTR key = 0; LPOVERLAPPED ov = nullptr;

        HANDLE h = iocp_;
        while (!stop_.load(std::memory_order_acquire)) {
            batch.clear();
            {
                std::lock_guard<std::mutex> lk(pend_mtx_);
                for (auto& kv : pend_) {
                    auto& q = kv.second;
                    while (batch.size() < RF_TX_POST_BATCH) {
                        auto it = q.pending.find(q.next_seq);
                        if (it == q.pending.end()) break;
                        batch.push_back(it->second);
                        q.pending.erase(it);
                        q.next_seq++;
                    }
                    if (batch.size() >= RF_TX_POST_BATCH) break;
                }
            }

            for (auto* c : batch) {
                DWORD sent = 0;
                int rc = WSASendTo(sock_, &c->buf, 1, &sent, 0,
                    (sockaddr*)&c->addr, c->addrlen,
                    &c->ov, nullptr);
                if (rc == SOCKET_ERROR) {
                    int e = WSAGetLastError();
                    if (e != WSA_IO_PENDING) {
                        pool_.free(c->slab_ptr); delete c; stats_.drops++;
                        continue;
                    }
                }
                outstanding_.fetch_add(1, std::memory_order_relaxed);
                stats_.posts++;
            }

            while (GetQueuedCompletionStatus(iocp_, &bytes, &key, &ov, 0)) {
                auto* ctx = CONTAINING_RECORD(ov, SendCtx, ov);
                pool_.free(ctx->slab_ptr);
                delete ctx;
                outstanding_.fetch_sub(1, std::memory_order_relaxed);
                stats_.comps++;
            }

            if (batch.empty() && outstanding_.load(std::memory_order_relaxed) == 0) {
                Sleep(0);
            }
        }

        while (GetQueuedCompletionStatus(h, &bytes, &key, &ov, 0)) {
            auto* ctx = CONTAINING_RECORD(ov, SendCtx, ov);
            pool_.free(ctx->slab_ptr); delete ctx;
            outstanding_.fetch_sub(1, std::memory_order_relaxed);
        }
    }

} // namespace RiftNet
