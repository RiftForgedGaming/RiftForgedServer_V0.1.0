#include "include/RiftGameSim/RiftGameSim.hpp"

namespace RF::GameSim {

    RiftGameSim::RiftGameSim(
        RF::RiftState& state,
        RF::World::RiftWorld& world,
        Content content,
        Config cfg
    )
        : state_(state)
        , world_(world)
        , content_(content)
        , cfg_(cfg)
        , hooks_(BuildAbilityHooks(state_, world_))
        , gameplay_(
            state_, // FIX: Pass state reference as the first argument
            Gameplay::Content{
                content_.abilities_user,
                content_.find_ability,
                content_.statuses,
                content_.natives
            },
            hooks_,
            Gameplay::Config{ cfg_.enforceCooldown, cfg_.enforceWill },
            content_.bag
        )
    {
    }

    void RiftGameSim::enqueue(ClientID fromClient, const Intent& in)
    {
        intents_.push_back({ fromClient, in });
    }

    void RiftGameSim::tick(RF::Tick now, float dt)
    {
        (void)dt;

        for (auto& q : intents_) {
            gameplay_.enqueue(q.second);
        }
        intents_.clear();

        gameplay_.tick(now);

        auto ev = gameplay_.drain_events();
        events_.insert(events_.end(), ev.begin(), ev.end());
    }

    std::vector<Event> RiftGameSim::drain_events()
    {
        auto out = std::move(events_);
        events_.clear();
        return out;
    }

} // namespace RF::GameSim