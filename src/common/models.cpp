#include "models.h"

#include <algorithm>
#include <set>

namespace fdm::common {

ValidationResult validateFleetInitConfig(const FleetInitConfig &config)
{
    ValidationResult result;
    if (config.schema_version != 1) {
        result.addError("schema_version must be 1");
    }
    if (config.heartbeat_interval_ms == 0
        || config.heartbeat_interval_ms > 60000) {
        result.addError("heartbeat_interval_ms is out of range");
    }
    if (config.telemetry_interval_ms == 0
        || config.telemetry_interval_ms > 60000) {
        result.addError("telemetry_interval_ms is out of range");
    }
    if (config.max_devices == 0 || config.max_devices > 1000) {
        result.addError("max_devices is out of range");
    }
    if (config.devices.size() > config.max_devices) {
        result.addError("devices exceeds max_devices");
    }
    if (config.default_speed_multiplier_centi == 0
        || config.default_speed_multiplier_centi > 1000) {
        result.addError("default_speed_multiplier_centi is out of range");
    }

    std::set<std::uint32_t> deviceIds;
    for (const FleetDeviceConfig &device : config.devices) {
        if (device.device_id == 0) {
            result.addError("device_id must be non-zero");
        }
        if (!deviceIds.insert(device.device_id).second) {
            result.addError("duplicate device_id");
        }
        if (device.hotend_limit_centi_c > 50000
            || device.bed_limit_centi_c > 50000) {
            result.addError("temperature limit is out of range");
        }
        if (device.low_filament_threshold_mg > 50000000u) {
            result.addError("low_filament_threshold_mg is out of range");
        }
    }
    return result;
}

ValidationResult validateCommandEvidence(const CommandStateEvidence &evidence)
{
    ValidationResult result;
    if (!isValidFaultMask(evidence.fault_mask)) {
        result.addError("evidence fault_mask contains an unknown bit");
    }
    if (evidence.state_summary.size() > kMaxStateSummaryBytes) {
        result.addError("state_summary exceeds the byte limit");
    }
    // API v1 assigns every uint8_t value from Accepted (0) through Expired.
    if (evidence.exec_status > CommandExecStatus::Expired) {
        result.addError("evidence exec_status is unknown");
    }
    return result;
}

ValidationResult validateTelemetrySample(const TelemetrySample &sample)
{
    ValidationResult result;
    if (sample.device_id == 0) {
        result.addError("device_id must be non-zero");
    }
    if (sample.hotend_temperature_centi_c < -5000
        || sample.hotend_temperature_centi_c > 50000) {
        result.addError("hotend_temperature_centi_c is out of range");
    }
    if (sample.bed_temperature_centi_c < -5000
        || sample.bed_temperature_centi_c > 50000) {
        result.addError("bed_temperature_centi_c is out of range");
    }
    if (sample.heater_power_centi_pct > 10000
        || sample.fan_speed_centi_pct > 10000
        || sample.progress_centi_pct > 10000) {
        result.addError("percentage value is out of range");
    }
    if (sample.feed_rate_centi_mm_s > 50000) {
        result.addError("feed_rate_centi_mm_s is out of range");
    }
    if (sample.material_flow_mg_per_min > kMaxMaterialFlowMgPerMin) {
        result.addError("material_flow_mg_per_min is out of range");
    }
    if (sample.filament_remaining_mg > 50000000u) {
        result.addError("filament_remaining_mg is out of range");
    }
    if (!isValidFaultMask(sample.fault_mask)) {
        result.addError("fault_mask contains an unknown bit");
    }
    const FieldStatus jobStatus =
        sample.field_states.get(TelemetryFieldIndex::JobId);
    if (jobStatus == FieldStatus::Valid && sample.job_id == 0) {
        result.addError("job_id must be non-zero when valid");
    }
    if (jobStatus != FieldStatus::Valid && sample.job_id != 0) {
        result.addError(
            "job_id must be zero when missing, invalid, or not applicable");
    }
    return result;
}

ValidationResult validateFreshSnapshotItem(const FreshSnapshotItem &item)
{
    ValidationResult result;
    if (item.heartbeat.device_id != item.latest_sample.device_id) {
        result.addError("heartbeat and latest_sample device_id must match");
    }
    const ValidationResult sampleResult = validateTelemetrySample(item.latest_sample);
    result.ok = result.ok && sampleResult.ok;
    result.errors.insert(result.errors.end(), sampleResult.errors.begin(),
                         sampleResult.errors.end());
    if (!isValidFaultMask(item.heartbeat.fault_mask)) {
        result.addError("heartbeat fault_mask contains an unknown bit");
    }
    return result;
}

} // namespace fdm::common
