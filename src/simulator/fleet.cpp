#include "fleet.h"

#include "command_digest.h"

#include <QtGlobal>

namespace fdm::simulator {

using namespace common;

Fleet::Fleet(const FleetInitConfig &config, const BatchId &batch, std::size_t evidenceCapacity)
    : batch_(batch), store_(evidenceCapacity), interval_ms_(config.process_sample_interval_ms),
      speed_(config.default_speed_multiplier_centi)
{
    for (const auto &device : config.devices) {
        devices_.emplace(device.device_id, Device(device));
    }
}

void Fleet::advanceTo(std::uint64_t nowMs, std::uint64_t utcMs, TelemetryOutbox &outbox)
{
    if (nowMs <= last_real_ms_) {
        return;
    }
    // 只用单调时钟计算经过的时间。一次定时器延迟也要按原工艺边界逐点补齐。
    const auto multiplier = speed_ / 100;
    process_ms_ += (nowMs - last_real_ms_) * multiplier;
    last_real_ms_ = nowMs;
    while (process_ms_ - last_sample_ms_ >= interval_ms_) {
        last_sample_ms_ += interval_ms_;
        const auto age = (process_ms_ - last_sample_ms_) / multiplier;
        const auto sampleUtc = utcMs > age ? utcMs - age : 0;
        for (auto &entry : devices_) {
            Device &device = entry.second;
            device.step(batch_, interval_ms_, last_sample_ms_, sampleUtc, global_version_);
            if (!device.silent()) {
                outbox.record(device.latest());
            }
        }
    }
}

bool Fleet::setSilent(std::uint32_t id, bool silent, TelemetryOutbox &outbox)
{
    auto it = devices_.find(id);
    if (it == devices_.end()) {
        return false;
    }
    it->second.setSilent(silent);
    if (silent) {
        outbox.silence(id);
    }
    return true;
}

FreshSnapshotPayload Fleet::snapshot() const
{
    // 公共配置至多 1000 台，小于当前一帧的快照容量。
    Q_ASSERT(devices_.size() <= computeMaxSamplesPerFrame(kChunkBatchFixedBytes,
                                                         kFreshSnapshotItemWireBytes));
    FreshSnapshotPayload snapshot;
    snapshot.chunk = {newId(), 0, 1};
    for (const auto &entry : devices_) {
        const auto &device = entry.second;
        const auto &sample = device.latest();
        snapshot.items.push_back({device.heartbeat(), sample, sample.sample_seq + 1});
    }
    return snapshot;
}

HeartbeatBatchPayload Fleet::heartbeats(std::uint64_t utcMs) const
{
    HeartbeatBatchPayload batch;
    batch.real_send_utc_ms = utcMs;
    batch.monotonic_send_ms = last_real_ms_;
    batch.process_time_ms = process_ms_;
    batch.speed_multiplier_centi = speed_;
    batch.global_control_version = global_version_;
    for (const auto &entry : devices_) {
        if (!entry.second.silent()) {
            batch.items.push_back(entry.second.heartbeat());
        }
    }
    return batch;
}

CommandStateEvidence Fleet::evidence(const CmdRequestPayload &request, std::uint64_t utcMs,
                                     CommandExecStatus status, const std::string &summary) const
{
    CommandStateEvidence result;
    result.cmd_id = request.cmd_id;
    result.evidence_time_utc_ms = utcMs;
    result.exec_status = status;
    result.applied_global_control_version = global_version_;
    result.state_summary = summary;
    const auto device = devices_.find(request.device_id);
    if (device != devices_.end()) {
        const auto heartbeat = device->second.heartbeat();
        result.applied_device_version = heartbeat.device_version;
        result.device_state = heartbeat.device_state;
        result.fault_mask = heartbeat.fault_mask;
    }
    return result;
}

namespace {

CmdAckPayload makeAck(const CommandStateEvidence &result)
{
    return {result.cmd_id, result.exec_status, result.applied_device_version,
            result.applied_global_control_version, result};
}

} // namespace

CmdAckPayload Fleet::command(const CmdRequestPayload &request, std::uint64_t utcMs)
{
    using Status = CommandExecStatus;
    if (!verifyCommandParamDigest(request)) {
        return makeAck(evidence(request, utcMs, Status::RejectedInvalid, "invalid digest"));
    }
    const auto decision = store_.evaluateRequest(batch_, request.cmd_id, request.param_digest);
    switch (decision.action) {
    case RequestAction::Replay:
        return makeAck(decision.evidence);
    case RequestAction::Conflict:
        return makeAck(evidence(request, utcMs, Status::RejectedConflict, "command ID conflict"));
    case RequestAction::ExpiredOrOutOfOrder:
        return makeAck(evidence(request, utcMs, Status::Expired, "expired or out of order"));
    case RequestAction::Execute:
        break;
    }

    CommandParams params;
    bool applied = false;
    std::string summary = "invalid parameters";
    if (decodeCommandParams(request.cmd_type, request.params, &params)) {
        if (request.cmd_type == CommandType::SetSpeedMultiplier) {
            // 摘要校验已限定 Fleet、设备号 0 和 100/1000。此前的采样不再改写。
            speed_ = std::get<SetSpeedCommandParams>(params).speed_multiplier_centi;
            ++global_version_;
            applied = true;
            summary = "fleet speed x" + std::to_string(speed_ / 100);
        } else {
            auto device = devices_.find(request.device_id);
            summary = "unknown device";
            if (device != devices_.end()) {
                applied = device->second.apply(request.cmd_type, params, summary);
            }
        }
    }
    const Status status = applied ? Status::Executed : Status::RejectedInvalid;
    const auto result = evidence(request, utcMs, status, summary);
    // 同一事件循环内串行完成预判、执行、留证。丢回执只影响下游发送。
    const auto stored = store_.put(batch_, request, result);
    Q_ASSERT(stored == EvidencePutStatus::Inserted);
    return makeAck(result);
}

CmdQueryRespPayload Fleet::query(const CmdQueryReqPayload &request) const
{
    const auto record = store_.query(request.run_batch_id, request.cmd_id);
    CmdQueryRespPayload response;
    response.cmd_id = request.cmd_id;
    response.query_status = record.status;
    response.oldest_retained_cmd_id = record.oldest_retained_cmd_id;
    if (record.status == CmdQueryStatus::Found) {
        response.evidence = record.evidence;
    }
    return response;
}

} // namespace fdm::simulator
