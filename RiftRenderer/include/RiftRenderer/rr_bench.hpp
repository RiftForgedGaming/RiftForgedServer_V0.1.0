#pragma once
#include "rr_api.hpp"
#include "rr_types.hpp"

namespace rr {

    enum class BenchKind : uint32_t {
        DrawBurst,             // N draws, minimal state
        SkinPaletteUpdate,     // Map/Update bone SB each frame
        TextureThrash,         // Bind many SRVs per frame
        CBUpdateBandwidth,     // Constant buffer update throughput
        IndexThroughput        // Big index buffers, cache stress
    };

    struct BenchParams { uint32_t iterations = 1000; uint32_t batchSize = 1000; };

    class RR_API BenchRunner {
    public:
        static BenchRunner* Create(Device*);
        virtual void Destroy() = 0;
        virtual double Run(BenchKind, const BenchParams&) = 0; // returns average ms
    protected: BenchRunner() = default; virtual ~BenchRunner() = default; RR_NO_COPY(BenchRunner);
    };

} // namespace rr
