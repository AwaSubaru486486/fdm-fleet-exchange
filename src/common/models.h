#pragma once

#include "types.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fdm::common {

struct ValidationResult {
    bool ok = true;
    std::vector<std::string> errors;

    void addError(const std::string &message)
    {
        ok = false;
        errors.push_back(message);
    }
};

struct FleetDeviceConfig {
    std::uint32_t device_id = 0;
    std::string name;
    std::string endpoint;
    std::uint32_t hotend_limit_centi_c = 30000;
    std::uint32_t bed_limit_centi_c = 12000;
    std::uint32_t low_filament_threshold_mg = 500000;
};

struct FleetInitConfig {
    std::uint32_t schema_version = 1;
    std::uint32_t heartbeat_interval_ms = 1000;
    std::uint32_t telemetry_interval_ms = 1000;
    std::uint32_t max_devices = 100;
    std::uint32_t default_speed_multiplier_centi = 100;
    std::vector<FleetDeviceConfig> devices;
};

struct FieldStateSet {
    std::uint32_t bits = 0;

    FieldStatus get(TelemetryFieldIndex index) const
    {
        const std::uint32_t shift =
            static_cast<std::uint32_t>(index) * 2u;
        return static_cast<FieldStatus>((bits >> shift) & 0x3u);
    }

    void set(TelemetryFieldIndex index, FieldStatus status)
    {
        const std::uint32_t shift =
            static_cast<std::uint32_t>(index) * 2u;
        const std::uint32_t mask = 0x3u << shift;
        bits = (bits & ~mask)
            | ((static_cast<std::uint32_t>(status) & 0x3u) << shift);
    }
};

struct TelemetrySample {
    std::uint32_t device_id = 0;
    std::uint64_t sample_seq = 0;
    std::uint64_t sample_real_utc_ms = 0;
    std::uint64_t recv_real_utc_ms = 0;
    std::uint64_t process_time_ms = 0;
    std::uint32_t global_control_version = 0;
    std::uint32_t device_version = 0;
    FieldStateSet field_states = [] {
        FieldStateSet states;
        states.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
        return states;
    }();
    std::uint64_t job_id = 0;
    DeviceState device_state = DeviceState::Offline;
    std::uint32_t fault_mask = 0;
    std::int32_t hotend_temperature_centi_c = 0;
    std::int32_t bed_temperature_centi_c = 0;
    std::uint16_t heater_power_centi_pct = 0;
    std::uint16_t fan_speed_centi_pct = 0;
    std::uint32_t feed_rate_centi_mm_s = 0;
    std::uint32_t material_flow_mg_per_min = 0;
    std::uint32_t current_layer = 0;
    std::uint32_t total_layers = 0;
    std::uint16_t progress_centi_pct = 0;
    std::uint32_t remaining_time_s = 0;
    std::uint32_t filament_remaining_mg = 0;
    std::uint32_t filament_consumed_delta_mg = 0;
};

struct HeartbeatItem {
    std::uint32_t device_id = 0;
    DeviceState device_state = DeviceState::Offline;
    std::uint32_t device_version = 0;
    std::uint64_t last_sample_seq = 0;
    std::uint32_t fault_mask = 0;
    bool alive_flag = false;
};

struct HeartbeatBatchPayload {
    std::uint64_t real_send_utc_ms = 0;
    std::uint64_t monotonic_send_ms = 0;
    std::uint64_t process_time_ms = 0;
    std::uint32_t speed_multiplier_centi = 100;
    std::uint32_t global_control_version = 0;
    std::vector<HeartbeatItem> items;
};

struct HelloReqPayload {
    std::uint32_t requested_gen = 0;
    std::uint64_t pid_clue = 0;
    std::uint64_t start_time_hint_utc_ms = 0;
    std::array<std::uint8_t, 16> instance_token {};
};

struct HelloAckPayload {
    std::uint32_t confirmed_gen = 0;
    std::uint64_t pid_clue = 0;
    std::uint64_t start_time_hint_utc_ms = 0;
    std::array<std::uint8_t, 16> instance_token {};
};

struct CommandStateEvidence {
    std::uint64_t cmd_id = 0;
    CommandExecStatus exec_status = CommandExecStatus::Unknown;
    std::uint64_t evidence_time_utc_ms = 0;
    std::uint32_t applied_device_version = 0;
    std::uint32_t applied_global_control_version = 0;
    DeviceState device_state = DeviceState::Offline;
    std::uint32_t fault_mask = 0;
    std::string state_summary;
};

struct CmdRequestPayload {
    std::uint64_t cmd_id = 0;
    CommandScope target_scope = CommandScope::SingleDevice;
    std::uint32_t device_id = 0;
    CommandType cmd_type = CommandType::InjectFault;
    std::vector<std::uint8_t> params;
    std::array<std::uint8_t, 32> param_digest {};
};

struct CmdAckPayload {
    std::uint64_t cmd_id = 0;
    CommandExecStatus exec_status = CommandExecStatus::Unknown;
    std::uint32_t applied_device_version = 0;
    std::uint32_t applied_global_control_version = 0;
    CommandStateEvidence evidence;
};

struct CmdQueryReqPayload {
    std::uint64_t cmd_id = 0;
    BatchId run_batch_id {};
};

struct CmdQueryRespPayload {
    std::uint64_t cmd_id = 0;
    CmdQueryStatus query_status = CmdQueryStatus::NotFoundInBatch;
    std::uint64_t oldest_retained_cmd_id = 0;
    CommandStateEvidence evidence;
};

struct ErrorNackPayload {
    ErrorCode error_code = ErrorCode::None;
    MsgType rejected_type = MsgType::ErrorNack;
    std::uint32_t detail_value = 0;
};

struct ShutdownNoticePayload {
    ShutdownReason reason = ShutdownReason::Normal;
    std::uint64_t shutdown_utc_ms = 0;
};

struct ChunkHeader {
    BatchId batch_id {};
    std::uint32_t chunk_index = 0;
    std::uint32_t chunk_count = 0;
};

struct FreshSnapshotItem {
    HeartbeatItem heartbeat;
    TelemetrySample latest_sample;
    std::uint64_t live_start_seq = 0;
};

struct FreshSnapshotPayload {
    ChunkHeader chunk;
    std::vector<FreshSnapshotItem> items;
};

struct TelemetryBatchPayload {
    ChunkHeader chunk;
    std::vector<TelemetrySample> samples;
};

struct TelemetryGapNoticePayload {
    BatchId run_batch_id {};
    std::uint32_t device_id = 0;
    std::uint64_t missing_seq_from = 0;
    std::uint64_t missing_seq_to = 0;
    GapReason reason = GapReason::Backpressure;
    std::uint32_t dropped_count = 0;
};

struct BackfillBatchPayload {
    ChunkHeader chunk;
    std::vector<TelemetrySample> samples;
};

ValidationResult validateFleetInitConfig(const FleetInitConfig &config);
ValidationResult validateCommandEvidence(const CommandStateEvidence &evidence);
ValidationResult validateTelemetrySample(const TelemetrySample &sample);
ValidationResult validateFreshSnapshotItem(const FreshSnapshotItem &item);

} // namespace fdm::common
