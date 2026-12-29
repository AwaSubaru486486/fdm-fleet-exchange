#pragma once

#include "console_contracts.h"

#include <array>
#include <optional>

namespace fdm::extensions {

constexpr std::uint32_t zoneSize = 25;
constexpr std::uint32_t fixedZones = 4;

struct Reading {
    std::optional<double> value;
    std::uint64_t sequence = 0;
};

struct Heat {
    Reading hotendC;
    Reading bedC;
    Reading filamentG;
    std::optional<double> deviationC;
    std::optional<double> utilizationPct;

    bool hasReading() const
    {
        return hotendC.value || bedC.value || filamentG.value || utilizationPct;
    }
};

enum class RefillStatus { Uncalculable, Dry, BelowThreshold, Warning, Ok };

struct Forecast {
    std::optional<common::AlarmRule> rule;
    std::int64_t thresholdMg = common::FleetDeviceConfig{}.low_filament_threshold_mg;
    std::optional<std::uint32_t> remainingMg;
    std::optional<double> gramsPerHour;
    const char *rateSource = nullptr;
    std::optional<double> toThresholdSeconds;
    std::optional<double> toEmptySeconds;
    bool shortForJob = false;
    RefillStatus status = RefillStatus::Uncalculable;
    const char *reason = "";
};

struct DeviceAnalysis {
    common::DeviceVisualState latest;
    std::int64_t sampleCount = 0;
    std::int64_t alarmCount = 0;
    Heat heat;
    Forecast refill;
};

struct WindowAnalysis {
    std::vector<DeviceAnalysis> devices;
    std::int64_t sampleCount = 0;
    std::uint32_t capacityHint = fixedZones * zoneSize;
    std::array<std::int64_t, fixedZones> zoneAlarms {};
    std::optional<double> medianHotendC;
};

bool valid(const common::TelemetrySample &sample, common::TelemetryFieldIndex field);
bool offline(const common::DeviceVisualState &point);
bool fresh(const common::DeviceVisualState &point);
bool continuous(const common::DeviceVisualState &left, const common::DeviceVisualState &right);

// Pointers borrow the single history result only during analysis, never across reports.
using Samples = std::vector<const common::DeviceVisualState *>;
Forecast forecast(const Samples &samples, const common::AlarmRule *rule);
WindowAnalysis analyze(const common::IDataReadRepository &repo, const common::HistoryQueryFilter &filter);

} // namespace fdm::extensions
