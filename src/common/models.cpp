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
    if (config.listen_host.empty() || config.listen_port < 1024
        || config.listen_port > 65535) {
        result.addError("listen_host is empty or listen_port is out of range");
    }
    if (config.process_sample_interval_ms == 0
        || config.process_sample_interval_ms > 60000) {
        result.addError("process_sample_interval_ms is out of range");
    }
    if (config.offline_timeout_ms < 3ull * config.heartbeat_interval_ms) {
        result.addError("offline_timeout_ms must cover at least three heartbeats");
    }
    const InitialRules &rules = config.initial_rules;
    if (rules.overtemp_duration_ms == 0 || rules.temp_rate_limit_centi_c_per_s == 0
        || rules.suppression_window_ms == 0) {
        result.addError("initial_rules values must be positive");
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
    if (config.default_speed_multiplier_centi != 100
        && config.default_speed_multiplier_centi != 1000) {
        result.addError("default_speed_multiplier_centi is out of range");
    }

    std::set<std::uint32_t> deviceIds;
    for (const FleetDeviceConfig &device : config.devices) {
        if (device.device_id == 0 || device.device_id > config.max_devices) {
            result.addError("device_id must be in 1..max_devices");
        }
        if (device.name.empty() || device.model.empty() || device.endpoint.empty()) {
            result.addError("device name, model and endpoint must be non-empty");
        }
        if (!deviceIds.insert(device.device_id).second) {
            result.addError("duplicate device_id");
        }
        if (device.hotend_limit_centi_c > 50000
            || device.bed_limit_centi_c > 50000) {
            result.addError("temperature limit is out of range");
        }
        if (device.initial_filament_mg > 50000000u
            || device.initial_filament_mg <= device.low_filament_threshold_mg) {
            result.addError("initial_filament_mg must exceed low_filament_threshold_mg and be <= 50000000");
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
    if (evidence.device_state > DeviceState::Stopping) {
        result.addError("evidence device_state is unknown");
    }
    return result;
}

ValidationResult validateTelemetrySample(const TelemetrySample &sample)
{
    ValidationResult result;
    if (sample.device_id == 0) {
        result.addError("device_id must be non-zero");
    }
    // sample_seq == 0 is the cold-start snapshot, before the first sample.
    if (sample.device_state > DeviceState::Stopping) {
        result.addError("device_state is unknown");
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

bool samplesHaveSameSourceFacts(TelemetrySample a, TelemetrySample b)
{
    a.recv_real_utc_ms = 0;
    b.recv_real_utc_ms = 0;
    return a == b;
}

bool validHeartbeatItem(const HeartbeatItem &item)
{
    return item.device_id != 0 && item.device_state <= DeviceState::Stopping
        && isValidFaultMask(item.fault_mask);
}

bool validChunkHeader(const ChunkHeader &header)
{
    return header.chunk_count >= 1 && header.chunk_count <= kCandidateMaxChunkCount
        && header.chunk_index < header.chunk_count;
}

ValidationResult validateFreshSnapshotItem(const FreshSnapshotItem &item)
{
    ValidationResult result = validateTelemetrySample(item.latest_sample);
    if (!validHeartbeatItem(item.heartbeat)
        || item.heartbeat.device_id != item.latest_sample.device_id) {
        result.addError("invalid or mismatched snapshot heartbeat");
    }
    const auto seq = item.latest_sample.sample_seq;
    if (item.heartbeat.last_sample_seq != seq || seq == UINT64_MAX
        || item.live_start_seq != seq + 1) {
        result.addError("inconsistent snapshot sequence boundary");
    }
    return result;
}

} // namespace fdm::common
