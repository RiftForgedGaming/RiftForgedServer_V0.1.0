// File: RiftEventBus/include/EventHandle.hpp

#pragma once

#include <functional>

namespace RFB {

    class EventHandle {
    public:
        EventHandle() = default;

        explicit EventHandle(std::function<void()> unsubscribe)
            : unsubscribeFn_(std::move(unsubscribe)) {
        }

        ~EventHandle() {
            unsubscribe();
        }

        void unsubscribe() {
            if (unsubscribeFn_) {
                unsubscribeFn_();
                unsubscribeFn_ = nullptr;
            }
        }

        EventHandle(const EventHandle&) = delete;
        EventHandle& operator=(const EventHandle&) = delete;

        EventHandle(EventHandle&& other) noexcept
            : unsubscribeFn_(std::move(other.unsubscribeFn_)) {
            other.unsubscribeFn_ = nullptr;
        }

        EventHandle& operator=(EventHandle&& other) noexcept {
            if (this != &other) {
                unsubscribe();
                unsubscribeFn_ = std::move(other.unsubscribeFn_);
                other.unsubscribeFn_ = nullptr;
            }
            return *this;
        }

        explicit operator bool() const {
            return unsubscribeFn_ != nullptr;
        }

    private:
        std::function<void()> unsubscribeFn_;
    };

}
