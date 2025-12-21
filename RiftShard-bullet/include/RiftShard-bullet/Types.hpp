#pragma once
#include <cstdint>
#include <vector>

namespace rshard {

    using ConnId = std::uint32_t;
    using EID = std::uint32_t;
    using Bytes = std::vector<std::uint8_t>;

    // What kind of pre-step query is being asked (helps you enforce “pre-step only” rules)
    enum class QueryKind : std::uint8_t {
        Distance,
        LOS,
        Seen,
        AOE_Contains,
        GroundedProbe
    };

    // Optional: pre-step query request format (if you want to batch them)
    struct PreStepQuery {
        QueryKind kind{};
        EID       requester{ 0 };
        EID       target{ 0 };
        float     radius{ 0.0f };
    };

} // namespace rshard
