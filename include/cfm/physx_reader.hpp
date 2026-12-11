#pragma once
#include "cfm/collision.hpp"
#include "cfm/reader.hpp"
#include <functional>

namespace cfm {
// Layouts are verified against the running CF 1.0.580.880 Unity ARM64 build.
// No game function calls, hooks, or memory writes are performed here.
class PhysxReader {
public:
    PhysxReader(MemoryRead,std::uint64_t unity_base,std::uint64_t il2cpp_base);
    ~PhysxReader();
    std::shared_ptr<const CoverSnapshot> read(std::uint64_t world,std::uint64_t game,
                                            std::uint64_t timestamp_ms);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
class CoverSampler {
public:
    struct Stats { std::uint64_t attempts=0,successes=0; double last_ms=0; };
    // A failed batch check clears the snapshot and pauses this sampler until it
    // is destroyed; a later request cannot resume the old process session.
    CoverSampler(MemoryRead,std::uint64_t unity_base,std::uint64_t il2cpp_base,
                 std::function<bool()> batch_check={});
    ~CoverSampler();
    void request(const Frame&,bool enabled);
    std::shared_ptr<const CoverSnapshot> snapshot(Stats&) const;
    void stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace cfm
