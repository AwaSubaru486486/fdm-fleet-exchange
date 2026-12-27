#include "device.h"

#include <algorithm>
#include <cassert>

namespace fdm::simulator {

using namespace common;

Device::Device(const FleetDeviceConfig &config)
    : config_(config), noise_seed_(config.device_id)
{
    state_.device_id = config.device_id;
    state_.device_state = DeviceState::Idle;
    state_.device_version = 1;
    state_.global_control_version = 1;
    state_.filament_remaining_mg = config.initial_filament_mg;
    state_.hotend_temperature_centi_c = 20700;
    state_.bed_temperature_centi_c = 6200;
    latest_ = state_;
}

HeartbeatItem Device::heartbeat() const
{
    return {state_.device_id, state_.device_state, state_.device_version,
            latest_.sample_seq, state_.fault_mask, !silent_};
}

void Device::updateState()
{
    if (state_.fault_mask != 0) {
        state_.device_state = DeviceState::Fault;
    } else {
        state_.device_state = state_.job_id ? DeviceState::Printing : DeviceState::Idle;
    }
}

void Device::finishJob()
{
    state_.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
    state_.job_id = 0;
    state_.current_layer = 0;
    state_.total_layers = 0;
    state_.remaining_time_s = 0;
    state_.progress_centi_pct = 0;
    state_.feed_rate_centi_mm_s = 0;
    state_.material_flow_mg_per_min = 0;
    printed_ms_ = 0;
    layer_ms_ = 0;
    recovering_feed_ = false;
    updateState();
    ++state_.device_version;
}

bool Device::apply(CommandType type, const CommandParams &params, std::string &summary)
{
    // 参数类型、单一故障位与数值范围已经过公共 decodeCommandParams 校验。
    if (type == CommandType::InsertJob) {
        const auto &job = std::get<InsertJobCommandParams>(params);
        const std::uint64_t seconds = std::uint64_t(job.total_layers) * job.layer_duration_s;
        if (state_.device_state != DeviceState::Idle || seconds > UINT32_MAX) {
            summary = "device busy or duration out of range";
            return false;
        }
        layer_ms_ = std::uint64_t(job.layer_duration_s) * 1000;
        state_.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
        state_.job_id = job.job_id;
        state_.total_layers = job.total_layers;
        state_.remaining_time_s = static_cast<std::uint32_t>(seconds);
        summary = "inserted job " + std::to_string(job.job_id);
    } else if (type == CommandType::CancelJob) {
        const auto id = std::get<CancelJobCommandParams>(params).job_id;
        if (id != state_.job_id) {
            summary = "job not active";
            return false;
        }
        finishJob();
        summary = "cancelled job " + std::to_string(id);
        return true;
    } else if (type == CommandType::InjectFault || type == CommandType::ClearFault) {
        const FaultBit fault = std::get<FaultCommandParams>(params).fault;
        if (type == CommandType::InjectFault) {
            if (fault == FaultBit::HotendOverTemperature
                && config_.hotend_limit_centi_c >= 50000) {
                summary = "no representable temperature above limit";
                return false;
            }
            state_.fault_mask |= faultMask(fault);
            summary = "fault injected";
        } else {
            if (fault == FaultBit::FilamentRunout && state_.filament_remaining_mg == 0) {
                summary = "filament hopper empty";
                return false;
            }
            state_.fault_mask &= ~faultMask(fault);
            summary = "fault cleared";
        }
    } else {
        summary = "unsupported device command";
        return false;
    }
    updateState();
    ++state_.device_version;
    return true;
}

namespace {

int approach(int current, int target, int step)
{
    return current + std::clamp(target - current, -step, step);
}

} // namespace

void Device::updateTemperatures(std::uint32_t dtMs)
{
    // 每台设备独立的确定性噪声。只在采样时推进，倍速不改变同一工艺步的轨迹。
    noise_seed_ = noise_seed_ * 1664525u + 1013904223u;
    const int noise = static_cast<int>((noise_seed_ >> 8) % 301) - 150;
    const int warmMs = static_cast<int>(std::min<std::uint64_t>(state_.process_time_ms, 6000));
    const int hotend = 20700 + warmMs * 3 / 10 + noise;
    const int bed = 6200 + warmMs / 10 + noise;
    const int recoveryStep = static_cast<int>(dtMs);
    int &temperature = state_.hotend_temperature_centi_c;
    state_.bed_temperature_centi_c = approach(state_.bed_temperature_centi_c, bed, recoveryStep);
    state_.heater_power_centi_pct = 6000 + noise * 10;
    if (state_.fault_mask & faultMask(FaultBit::HotendOverTemperature)) {
        temperature = static_cast<int>(std::min(50000u, config_.hotend_limit_centi_c + 2000));
    } else if (state_.fault_mask & faultMask(FaultBit::HeaterFailure)) {
        state_.heater_power_centi_pct = 10000;
        temperature = std::max(2500, temperature - static_cast<int>(dtMs) * 3);
    } else {
        temperature = approach(temperature, hotend, recoveryStep);
    }
}

void Device::extrude(const BatchId &batch, std::uint32_t dtMs)
{
    if (filament_batch_ != batch) {
        filament_batch_ = batch;
        pending_remainder_ = 0;
    }
    const auto remainingJobMs = layer_ms_ * state_.total_layers - printed_ms_;
    const auto stepMs = static_cast<std::uint32_t>(std::min<std::uint64_t>(dtMs, remainingJobMs));
    const std::uint64_t flow = state_.material_flow_mg_per_min;
    const std::uint64_t available = std::uint64_t(state_.filament_remaining_mg) * 60000;
    const std::uint64_t need = flow * stepMs + pending_remainder_;

    // 整毫克计数尚未扣走上一步的尾数。比较完整分子后才能确定可打印的毫秒数。
    const bool enough = need <= available;
    const auto printableMs = enough ? stepMs
        : static_cast<std::uint32_t>((available - pending_remainder_) / flow);
    const auto used = filament_.addSampleChecked(batch, state_.material_flow_mg_per_min, printableMs);
    assert(used.ok);
    state_.filament_consumed_delta_mg = used.emitted_mg;
    if (!enough) {
        // 最后不足 1 ms 的余料折算成 1 ms 等量流量，仅入耗材账，不算完整打印时间。
        const auto tail = available - pending_remainder_ - flow * printableMs;
        const auto last = filament_.addSampleChecked(batch, static_cast<std::uint32_t>(tail), 1);
        assert(last.ok);
        state_.filament_consumed_delta_mg += last.emitted_mg;
    }
    pending_remainder_ = enough ? need % 60000 : 0;
    state_.filament_remaining_mg -= state_.filament_consumed_delta_mg;
    advanceJob(printableMs);
}

void Device::advanceJob(std::uint32_t dtMs)
{
    const std::uint64_t duration = layer_ms_ * state_.total_layers;
    printed_ms_ = std::min(duration, printed_ms_ + dtMs);
    state_.current_layer = static_cast<std::uint32_t>(printed_ms_ / layer_ms_);
    state_.progress_centi_pct = static_cast<std::uint16_t>(printed_ms_ * 10000 / duration);
    state_.remaining_time_s = static_cast<std::uint32_t>((duration - printed_ms_ + 999) / 1000);
}

void Device::step(const BatchId &batch, std::uint32_t dtMs, std::uint64_t processMs,
                  std::uint64_t utcMs, std::uint32_t globalVersion)
{
    ++state_.sample_seq;
    state_.process_time_ms = processMs;
    state_.sample_real_utc_ms = utcMs;
    state_.global_control_version = globalVersion;
    updateTemperatures(dtMs);

    // 20 工艺秒的三角波，错开机号相位，让进给、风扇和挤出量同步变化。
    const int phase = static_cast<int>((processMs + state_.device_id * 137u) % 20000);
    const int ramp = std::min(phase, 20000 - phase);
    state_.fan_speed_centi_pct = 5000 + ramp / 2;
    // 解除故障不等于物理补料，空料仓不能凭一次 ClearFault 多走一个工艺步。
    if (state_.device_state == DeviceState::Printing && state_.filament_remaining_mg != 0) {
        const std::uint32_t target = 4000 + ramp * 2 / 5;
        if (recovering_feed_) {
            state_.feed_rate_centi_mm_s = std::min(target, state_.feed_rate_centi_mm_s + dtMs * 8);
            recovering_feed_ = state_.feed_rate_centi_mm_s < target;
        } else {
            state_.feed_rate_centi_mm_s = target;
        }
        state_.material_flow_mg_per_min = 3000 + ramp / 2;
        extrude(batch, dtMs);
    } else {
        state_.feed_rate_centi_mm_s = 0;
        state_.material_flow_mg_per_min = 0;
        state_.filament_consumed_delta_mg = 0;
        recovering_feed_ = state_.job_id != 0;
    }

    if (state_.device_state == DeviceState::Printing && state_.filament_remaining_mg == 0) {
        // 增量属于刚结束的区间，检测到断料时的瞬时速度已降为零。
        state_.fault_mask |= faultMask(FaultBit::FilamentRunout);
        state_.feed_rate_centi_mm_s = 0;
        state_.material_flow_mg_per_min = 0;
        recovering_feed_ = true;
        updateState();
        ++state_.device_version;
    }
    latest_ = state_;
    if (state_.progress_centi_pct == 10000) {
        // 先保留带任务号的最后一帧，再释放设备。下一次采样才可见空闲态。
        finishJob();
    }
}

} // namespace fdm::simulator
