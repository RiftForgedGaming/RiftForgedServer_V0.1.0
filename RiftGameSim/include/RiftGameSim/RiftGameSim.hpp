// RiftGameSim/include/RiftGameSim/RiftGameSim.hpp
#pragma once
#include <utility>
#include <vector>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftGameSim/Gameplay.hpp"
#include "include/RiftGameSim/AbilityHooks.hpp"
#include "include/RiftBag/RiftBag.hpp"

namespace RF { class RiftState; }
namespace RF::World { class RiftWorld; }

namespace RF::GameSim {

    struct Content {
        const void* abilities_user{ nullptr };
        Gameplay::Content::FindAbilityFn find_ability{ nullptr };

        const RiftAbilities::StatusResolver* statuses{ nullptr };
        const RiftAbilitiesRuntime::NativeRegistry* natives{ nullptr };
        RiftAbilities::Hooks hooks{};

        const RiftBag::Bag* bag{ nullptr };
    };

    struct Config {
        bool enforceCooldown = true;
        bool enforceWill = true;
    };

    class RiftGameSim final {
    public:
        RiftGameSim(RF::RiftState& state, RF::World::RiftWorld& world, Content content, Config cfg = {});

        void enqueue(ClientID fromClient, const Intent& in);
        void tick(RF::Tick now, float dt);

        std::vector<Event> drain_events();
        Content content_{};
        Config cfg_{};
    private:
        RF::RiftState& state_;
        RF::World::RiftWorld& world_;

        RiftAbilities::Hooks hooks_;
        RiftAbilitiesRuntime::NativeRegistry* native_registry = nullptr;
        Gameplay gameplay_;

        std::vector<std::pair<ClientID, Intent>> intents_;
        std::vector<Event> events_;
    };

} // namespace RF::GameSim
