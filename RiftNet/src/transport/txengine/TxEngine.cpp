#include "pch.h"
#include "../../core/serverimpl/ServerImpl.hpp"
#include "TxEngine.hpp"
#include <windows.h>
#include <ws2tcpip.h>
#include <cassert>
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>   // std::min
#include "TxEngine.hpp"
#include <windows.h>
#include <ws2tcpip.h>
#include <cassert>

#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Mswsock.lib")

namespace RiftNet {

    // ------- PacketPool -------
    PacketPool::PacketPool(size_t count, size_t bytes) : cap_(count), stride_(bytes) {
        base_ = (uint8_t*)_aligned_malloc(count * bytes, 64);
        freelist_.reserve(count);
        for (size_t i = 0; i < count; ++i) freelist_.push_back(base_ + i * bytes);
    }
    PacketPool::~PacketPool() { if (base_) _aligned_free(base_); }
    uint8_t* PacketPool::alloc() { std::lock_guard<std::mutex> lk(m_); if (freelist_.empty()) return nullptr; auto* p = freelist_.back(); freelist_.pop_back(); return p; }
    void PacketPool::free(uint8_t* p) { if (!p) return; std::lock_guard<std::mutex> lk(m_); freelist_.push_back(p); }

    // ------- helpers -------
    static void* get_extension(SOCKET s, GUID guid) {
        void* fn = nullptr; DWORD bytes = 0;
        WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid),
            &fn, sizeof(fn), &bytes, nullptr, nullptr);
        return fn;
    }

    // ------- TxEngine -------
    TxEngine::TxEngine(SOCKET sock, HANDLE iocp, EncryptFn enc)
        : sock_(sock)
        , iocp_(iocp)
        , enc_(std::move(enc))
        , pool_(RF_TX_WORKERS* RF_TX_BUFS_PER_WORKER, RF_TX_MTU)
        , ready_(RF_TX_MAX_OUTSTANDING * 2)
    {
        // Optional WSASendMsg (not required)
        GUID g = WSAID_WSASENDMSG;
        pWSASendMsg_ = (LPFN_WSASENDMSG)get_extension(sock_, g);

        // spawn workers
        for (int i = 0; i < RF_TX_WORKERS; i++) workers_.emplace_back(&TxEngine::worker_thread, this);
        // spawn io
        io_ = std::thread(&TxEngine::io_thread, this);
    }

    TxEngine::~TxEngine() {
        stop_.store(true, std::memory_order_release);
        q_cv_.notify_all();
        for (auto& t : workers_) if (t.joinable()) t.join();
        if (io_.joinable()) io_.join();
    }

    void TxEngine::enqueue_broadcast(const uint8_t* frame, uint32_t len,
        const std::vector<ClientEndpoint>& clients,
        uint64_t tick)
    {
        const uint64_t seq = frame_seq_.fetch_add(1, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(pend_mtx_);
            for (const auto& c : clients) {
                auto it = pend_.find(&c);
                if (it == pend_.end()) {
                    PendingQ q;
                    q.next_seq = seq;           // first frame we expect for this client
                    pend_.emplace(&c, std::move(q));
                }
            }
        }

        // initialize per-client 'next_seq' lazily
        {
            std::lock_guard<std::mutex> lk(pend_mtx_);
            for (const auto& c : clients) {
                auto& q = pend_[&c];
                if (q.next_seq == 0 && frame_seq_ > 0) {
                    // First time we see this client; set expected seq to current seq
                    q.next_seq = seq;
                }
            }
        }

        q_cv_.notify_all();
    }

    // Workers: encrypt/compress into slab, prepare SendCtx
    void TxEngine::worker_thread() {
        while (!stop_.load(std::memory_order_acquire)) {
            TxJob job{};
            {
                std::unique_lock<std::mutex> lk(q_m_);
                q_cv_.wait(lk, [&] { return stop_.load() || !jobs_.empty(); });
                if (stop_.load()) break;
                job = jobs_.front(); jobs_.pop();
            }

            uint8_t* slab = pool_.alloc();
            if (!slab) { stats_.drops++; continue; }

            size_t outlen = enc_(job.plaintext, job.plain_len, slab, pool_.bufsize(), job.cli, job.tick);
            if (outlen == 0 || outlen > pool_.bufsize()) { pool_.free(slab); stats_.drops++; continue; }

            auto* ctx = new SendCtx();
            ZeroMemory(&ctx->ov, sizeof(ctx->ov));
            ctx->buf.buf = reinterpret_cast<char*>(slab);
            ctx->buf.len = static_cast<ULONG>(outlen);
            ctx->addr = job.cli->addr;
            ctx->addrlen = job.cli->addrlen;
            ctx->slab_ptr = slab;
            ctx->slab_cap = pool_.bufsize();
            ctx->seq = job.seq;                 // tag seq
            ctx->cli = job.cli;

            // Hand to pending map (not the IO queue)
            {
                std::lock_guard<std::mutex> lk(pend_mtx_);
                pend_[job.cli].pending.emplace(job.seq, ctx);
            }
        }
    }


    // IO thread: batch post sends & harvest completions
    void TxEngine::io_thread() {
        std::vector<SendCtx*> batch; batch.reserve(RF_TX_POST_BATCH);
        DWORD bytes = 0; ULONG_PTR key = 0; LPOVERLAPPED ov = nullptr;

        HANDLE h = iocp_;
        while (!stop_.load(std::memory_order_acquire)) {

            // 1) Promote in-order contexts into a local 'batch'
            batch.clear();
            {
                std::lock_guard<std::mutex> lk(pend_mtx_);
                for (auto& kv : pend_) {
                    auto& q = kv.second;
                    // fill up to batch limit
                    while (batch.size() < RF_TX_POST_BATCH) {
                        auto it = q.pending.find(q.next_seq);
                        if (it == q.pending.end()) break;   // missing next, wait
                        batch.push_back(it->second);
                        q.pending.erase(it);
                        q.next_seq++;                        // expect next
                    }
                    if (batch.size() >= RF_TX_POST_BATCH) break;
                }
            }

            // 2) Post them (same as before)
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

            // 3) Reap completions (unchanged)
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
  


        // flush completions on shutdown
        while (GetQueuedCompletionStatus(h, &bytes, &key, &ov, 0)) {
            auto* ctx = CONTAINING_RECORD(ov, SendCtx, ov);
            pool_.free(ctx->slab_ptr); delete ctx;
            outstanding_.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    


} // namespace RiftNet
