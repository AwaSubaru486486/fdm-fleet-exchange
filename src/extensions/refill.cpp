#include "analysis.h"

namespace fdm::extensions {
using namespace common;
using Field = TelemetryFieldIndex;

namespace {

struct Consumption {
    std::uint32_t amountMg;
    std::uint64_t durationMs;

    double secondsFor(std::uint32_t massMg) const
    {
        return double(massMg) * durationMs / (1000.0 * amountMg);
    }

    bool fallsShort(std::uint32_t remainingMg, std::uint32_t seconds) const
    {
        // For positive stock M, compare T/1000 with (C*S)/M exactly.
        // C and S fit in 32 bits. Only the remainders need cross multiplication.
        const std::uint64_t product = std::uint64_t(amountMg) * seconds;
        const auto elapsedWhole = durationMs / 1000;
        const auto requiredWhole = product / remainingMg;
        if (elapsedWhole != requiredWhole) {
            return elapsedWhole < requiredWhole;
        }
        return remainingMg * (durationMs % 1000) < 1000ULL * (product % remainingMg);
    }
};

bool completed(const TelemetrySample &sample)
{
    return sample.device_state == DeviceState::Printing
        && valid(sample, Field::Progress) && sample.progress_centi_pct >= 10000
        && valid(sample, Field::RemainingTime) && sample.remaining_time_s == 0;
}

bool runout(const DeviceVisualState &point)
{
    return (point.active_fault_mask & faultMask(FaultBit::FilamentRunout)) != 0;
}

bool samePrintSegment(const DeviceVisualState &left, const DeviceVisualState &right)
{
    const auto &a = left.sample;
    const auto &b = right.sample;
    if (!continuous(left, right) || a.device_state != DeviceState::Printing
        || b.device_state != DeviceState::Printing || runout(left) || runout(right)
        || completed(a) || completed(b)) {
        return false;
    }
    const auto jobStatus = a.field_states.get(Field::JobId);
    return jobStatus == b.field_states.get(Field::JobId)
        && (jobStatus != FieldStatus::Valid || a.job_id == b.job_id);
}

std::optional<Consumption> consumption(const Samples &samples, Forecast &result)
{
    const TelemetrySample &latest = samples.back()->sample;
    if (latest.device_state != DeviceState::Printing) {
        result.reason = "设备未在打印，不能按历史消耗外推";
        return std::nullopt;
    }

    // Walk back only through the final uninterrupted, non-increasing spool segment.
    std::size_t start = samples.size() - 1;
    while (start > 0) {
        const DeviceVisualState &left = *samples[start - 1];
        const DeviceVisualState &right = *samples[start];
        if (!samePrintSegment(left, right) || !valid(left.sample, Field::RemainingFilament)
            || left.sample.filament_remaining_mg < right.sample.filament_remaining_mg) {
            break;
        }
        --start;
    }

    if (start == samples.size() - 1) {
        result.reason = "当前连续打印段的有效耗材样本不足，或刚换料";
        return std::nullopt;
    }
    const TelemetrySample &first = samples[start]->sample;
    const auto elapsedMs = latest.process_time_ms - first.process_time_ms;
    const auto consumedMg = first.filament_remaining_mg - latest.filament_remaining_mg;
    if (consumedMg > 0 && elapsedMs >= 2000) {
        result.rateSource = "measured_consumption";
        return Consumption{consumedMg, elapsedMs};
    }
    if (consumedMg == 0 && valid(latest, Field::MaterialFlow) && latest.material_flow_mg_per_min > 0) {
        result.rateSource = "extrusion_flow_instant";
        return Consumption{latest.material_flow_mg_per_min, 60000};
    }
    result.reason = consumedMg > 0 ? "连续耗材观测不足 2 工艺秒" : "余料未下降且无有效正挤出流量";
    return std::nullopt;
}

} // namespace

Forecast forecast(const Samples &samples, const AlarmRule *rule)
{
    Forecast result;
    if (rule) {
        result.rule = *rule;
        result.thresholdMg = rule->threshold_value;
    }
    const DeviceVisualState &point = *samples.back();
    const TelemetrySample &latest = point.sample;
    if (!fresh(point)) {
        result.reason = "设备离线、数据过期或设备状态无效";
        return result;
    }
    if (!valid(latest, Field::RemainingFilament)) {
        result.reason = "最新余料读数缺失或无效";
        return result;
    }

    const auto remaining = latest.filament_remaining_mg;
    const bool hasTimeLeft = valid(latest, Field::RemainingTime) && latest.remaining_time_s > 0;
    const bool finished = completed(latest);
    result.remainingMg = remaining;
    if (remaining == 0) {
        result.status = RefillStatus::Dry;
        result.toThresholdSeconds = 0;
        result.toEmptySeconds = 0;
        result.shortForJob = hasTimeLeft;
        if (finished) {
            result.reason = "当前任务已完工，实测余料为零";
        }
        return result;
    }

    // Reaching the threshold is directly observable even if prediction must stop.
    if (result.thresholdMg >= 0 && remaining <= result.thresholdMg) {
        result.status = RefillStatus::BelowThreshold;
        result.toThresholdSeconds = 0;
    }
    if (runout(point)) {
        result.reason = finished
            ? "当前任务已完工，存在断料故障且实测余料仍为正，未按空仓处理并停止消耗外推"
            : "存在断料故障且实测余料仍为正，未按空仓处理并停止消耗外推";
        return result;
    }
    if (finished) {
        result.reason = "当前任务已完工，停止消耗外推";
        return result;
    }
    if (result.thresholdMg < 0) {
        result.reason = "低料规则阈值为负，无法预测";
        return result;
    }
    const auto rate = consumption(samples, result);
    if (!rate) {
        return result;
    }
    result.gramsPerHour = rate->amountMg * 3600.0 / rate->durationMs;
    result.toEmptySeconds = rate->secondsFor(remaining);
    result.shortForJob = hasTimeLeft && rate->fallsShort(remaining, latest.remaining_time_s);
    if (remaining > result.thresholdMg) {
        result.toThresholdSeconds = rate->secondsFor(remaining - result.thresholdMg);
        result.status = result.shortForJob ? RefillStatus::Warning : RefillStatus::Ok;
    }
    return result;
}

} // namespace fdm::extensions
