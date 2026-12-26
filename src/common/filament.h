#pragma once

#include "types.h"

#include <cstdint>

namespace fdm::common {

struct FilamentStepResult {
    bool ok = false;
    std::uint32_t emitted_mg = 0;
};

class FilamentDeductionAccumulator {
public:
    FilamentStepResult addSampleChecked(const BatchId &batchId,
                                        std::uint32_t flowMgPerMin,
                                        std::uint32_t dtMs)
    {
        if (flowMgPerMin > kMaxMaterialFlowMgPerMin
            || dtMs > kMaxFilamentSampleDtMs) {
            return {};
        }

        // Each numerator unit is 1/60000 mg. Commit a batch change only
        // after the step and the cumulative total have passed all checks.
        const bool sameBatch = hasBatch_ && batchId == batchId_;
        const std::uint64_t previous = sameBatch ? totalEmittedMg_ : 0;
        const std::uint64_t product = static_cast<std::uint64_t>(flowMgPerMin)
            * static_cast<std::uint64_t>(dtMs);
        const std::uint64_t numerator = product + (sameBatch ? remainder_ : 0);
        const std::uint64_t wholeMg = numerator / 60000u;
        if (wholeMg > UINT32_MAX || wholeMg > UINT64_MAX - previous) {
            return {};
        }
        batchId_ = batchId;
        hasBatch_ = true;
        remainder_ = numerator % 60000u;
        totalEmittedMg_ = previous + wholeMg;
        return {true, static_cast<std::uint32_t>(wholeMg)};
    }

    std::uint32_t addSample(const BatchId &batchId,
                            std::uint32_t flowMgPerMin, std::uint32_t dtMs)
    {
        return addSampleChecked(batchId, flowMgPerMin, dtMs).emitted_mg;
    }

    void resetForBatch(const BatchId &batchId)
    {
        batchId_ = batchId;
        hasBatch_ = true;
        remainder_ = 0;
        totalEmittedMg_ = 0;
    }

    void reset()
    {
        hasBatch_ = false;
        batchId_ = {};
        remainder_ = 0;
        totalEmittedMg_ = 0;
    }

    std::uint64_t totalEmittedMg() const
    {
        return totalEmittedMg_;
    }

    std::uint64_t fractionalMicroMg() const
    {
        return remainder_ / 60u; // Whole micrograms in the fractional mg.
    }

private:
    BatchId batchId_ {};
    bool hasBatch_ = false;
    std::uint64_t remainder_ = 0;
    std::uint64_t totalEmittedMg_ = 0;
};

} // namespace fdm::common
