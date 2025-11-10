#include "pch.h"
#include "../../include/RiftShard/RiftShard.hpp"
#include "internal/ShardImpl.hpp"

namespace rshard {

	bool RiftShard::init(const Config& cfg, SendFn send, ActiveConnsFn listActive, const DbBridge& db) {
		if (!d_) d_ = new Impl();
		return d_->init(cfg, std::move(send), std::move(listActive), db);
	}
	void RiftShard::on_connect(ConnId c) { if (d_) d_->on_connect(c); }
	void RiftShard::on_disconnect(ConnId c) { if (d_) d_->on_disconnect(c); }
	void RiftShard::on_packet(ConnId c, const uint8_t* b, uint32_t n) { if (d_) d_->on_packet(c, b, n); }
	void RiftShard::tick() { if (d_) d_->tick(); }
	void RiftShard::set_conn_identity(ConnId c, uint64_t u, uint64_t ch) { if (d_) d_->set_conn_identity(c, u, ch); }
	void RiftShard::shutdown() { if (d_) d_->shutdown(); }

} // namespace rshard
