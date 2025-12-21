// File: RiftDispatch/include/RiftDispatch/Wire_Dispatch_Client.hpp

#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include "include/s2c_messages/s2c_messages.hpp"
#include "include/net/Wire_Dispatch_Client.hpp"
namespace RiftClientDispatch {

    struct IHandlers {
        virtual ~IHandlers() = default;

        virtual void On(const RiftHandler::S2C::S2C_Pong&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_JoinSuccess&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_JoinFailed&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_ResourceUpdate&) = 0;

        // unified action path
        virtual void On(const RiftHandler::S2C::S2C_ActionAccepted&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_ActionFailed&) = 0;

        // snapshots + authored events
        virtual void On(const RiftHandler::S2C::SnapshotMsg&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_RiftStep&) = 0;
        virtual void On(const RiftHandler::S2C::S2C_SpawnEffect&) = 0;
    };

    inline bool DispatchS2C(const uint8_t* data, size_t len, IHandlers& h) {
        using RiftHandler::Wire::Header;
        using RiftHandler::Wire::Kind;

        Header hdr{};
        size_t off = 0;
        if (!RiftHandler::Wire::UnpackHeader(data, off, len, hdr)) return false;

        uint16_t v{};
        switch (static_cast<Kind>(hdr.kind)) {

        case Kind::S2C_Pong: {
            RiftHandler::S2C::S2C_Pong m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        case Kind::S2C_JoinSuccess: {
            RiftHandler::S2C::S2C_JoinSuccess m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        case Kind::S2C_JoinFailed: {
            RiftHandler::S2C::S2C_JoinFailed m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        case Kind::S2C_ResourceUpdate: {
            RiftHandler::S2C::S2C_ResourceUpdate m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        case Kind::S2C_ActionAccepted: {
            RiftHandler::S2C::S2C_ActionAccepted m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        case Kind::S2C_ActionFailed: {
            RiftHandler::S2C::S2C_ActionFailed m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        case Kind::S2C_Snapshot: {
            RiftHandler::S2C::SnapshotMsg m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

                               // If your Kind enum still says "S2C_RiftStepInitiated", map it here:
        case Kind::S2C_RiftStep: {
            RiftHandler::S2C::S2C_RiftStep m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

                               // If your Kind enum still says "S2C_Effect", map it here:
        case Kind::S2C_SpawnEffect: {
            RiftHandler::S2C::S2C_SpawnEffect m{};
            if (!RiftHandler::Wire::Unpack(data, len, m, &v)) return false;
            h.On(m); return true;
        }

        default:
            return false;
        }
    }
}
