// File: RiftShard/src/RiftShard/RiftShard.cpp
#include "pch.h"
#include "../../include/RiftShard/RiftShard.hpp"
#include "internal/ShardImpl.hpp"

#include <new>
#include <utility>

namespace rshard {

    bool RiftShard::init(const Config& cfg,
        SendFn send,
        ActiveConnsFn listActiveConns,
        const DbBridge& db)
    {
        shutdown();

        d_ = new (std::nothrow) Impl();
        if (!d_) return false;

        if (!d_->init(cfg, std::move(send), std::move(listActiveConns), db)) {
            delete d_;
            d_ = nullptr;
            return false;
        }
        return true;
    }

    void RiftShard::on_connect(ConnId c) { if (d_) d_->on_connect(c); }
    void RiftShard::on_disconnect(ConnId c) { if (d_) d_->on_disconnect(c); }

    void RiftShard::on_packet(ConnId c, const uint8_t* data, uint32_t n)
    {
        if (!d_ || !data || n == 0) return;
        d_->on_packet(c, data, n);
    }

    void RiftShard::tick() { if (d_) d_->tick(); }

    void RiftShard::set_conn_identity(ConnId c, uint64_t userId, uint64_t charId)
    {
        if (d_) d_->set_conn_identity(c, userId, charId);
    }

    void RiftShard::shutdown()
    {
        if (!d_) return;
        d_->shutdown();
        delete d_;
        d_ = nullptr;
    }

} // namespace rshard
