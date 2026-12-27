#pragma once

#include "filament.h"
#include "models.h"

namespace fdm::simulator {

class Device {
public:
    explicit Device(const common::FleetDeviceConfig &config);

    bool apply(common::CommandType type, const common::CommandParams &params,
               std::string &summary);
    void step(const common::BatchId &batch, std::uint32_t dtMs, std::uint64_t processMs,
              std::uint64_t utcMs, std::uint32_t globalVersion);

    common::HeartbeatItem heartbeat() const;
    const common::TelemetrySample &latest() const { return latest_; }
    bool silent() const { return silent_; }
    void setSilent(bool silent) { silent_ = silent; }

private:
    void updateState();
    void updateTemperatures(std::uint32_t dtMs);
    void extrude(const common::BatchId &batch, std::uint32_t dtMs);
    void advanceJob(std::uint32_t dtMs);
    void finishJob();

    common::FleetDeviceConfig config_;
    common::FilamentDeductionAccumulator filament_;
    common::BatchId filament_batch_ {};
    std::uint64_t pending_remainder_ = 0; // 单位 1/60000 mg，跨任务保留。
    // 命令只改当前真值。同一序号的历史采样即使在重连时也不能被回写。
    common::TelemetrySample state_;
    common::TelemetrySample latest_;
    std::uint64_t layer_ms_ = 0;
    std::uint64_t printed_ms_ = 0;
    std::uint32_t noise_seed_ = 0;
    bool recovering_feed_ = false;
    bool silent_ = false;
};

} // namespace fdm::simulator
