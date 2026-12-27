#pragma once

#include "device.h"
#include "telemetry_outbox.h"

namespace fdm::simulator {

class Fleet {
public:
    Fleet(const common::FleetInitConfig &config, const common::BatchId &batch,
          std::size_t evidenceCapacity = common::kCandidateCommandEvidenceCapacity);

    void advanceTo(std::uint64_t nowMs, std::uint64_t utcMs, TelemetryOutbox &outbox);
    bool setSilent(std::uint32_t id, bool silent, TelemetryOutbox &outbox);
    common::FreshSnapshotPayload snapshot() const;
    common::HeartbeatBatchPayload heartbeats(std::uint64_t utcMs) const;
    common::CmdAckPayload command(const common::CmdRequestPayload &request, std::uint64_t utcMs);
    common::CmdQueryRespPayload query(const common::CmdQueryReqPayload &request) const;

private:
    common::CommandStateEvidence evidence(const common::CmdRequestPayload &request,
                                          std::uint64_t utcMs, common::CommandExecStatus status,
                                          const std::string &summary) const;

    common::BatchId batch_;
    std::map<std::uint32_t, Device> devices_;
    common::CommandEvidenceStore store_;
    std::uint32_t interval_ms_;
    std::uint32_t speed_;
    std::uint32_t global_version_ = 1;
    std::uint64_t last_real_ms_ = 0;
    std::uint64_t process_ms_ = 0;
    std::uint64_t last_sample_ms_ = 0;
};

} // namespace fdm::simulator
