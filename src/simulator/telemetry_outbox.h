#pragma once

#include "contract_state.h"

namespace fdm::simulator {

common::BatchId newId();

class TelemetryOutbox {
public:
    explicit TelemetryOutbox(const common::BatchId &batch,
                             std::uint64_t maxBytes = common::kCandidateMaxQueueBytes,
                             std::uint64_t maxAgeMs = common::kCandidateMaxQueueAgeMs);

    void record(const common::TelemetrySample &sample);
    void enableReplay() { replay_enabled_ = true; }
    bool replaySample(std::uint32_t deviceId, std::uint64_t seq, common::TypedMessage &message) const;
    void silence(std::uint32_t deviceId);
    void schedule(bool backfill, std::uint64_t nowMs, bool draining = false);
    bool beginNext(std::uint64_t nowMs, common::TypedMessage &message);
    bool written(std::uint64_t bytes);
    bool sending() const { return remaining_ != 0; }
    bool empty() const
    {
        return !sending() && waiting_.empty() && gaps_.empty() && pending_.empty();
    }
    std::uint64_t remainingBytes() const { return remaining_; }
    void disconnected();

private:
    struct Batch {
        bool backfill = false;
        bool silenced = false;
        std::uint64_t enqueued_ms = 0;
        std::vector<common::TelemetrySample> samples;
    };

    struct ReplayWindow {
        std::deque<common::TelemetrySample> samples;
        std::uint64_t snapshot_seq = 0;
    };

    void addGap(const common::TelemetryGapNoticePayload &gap);
    void accountForDrops(const common::QueueAdmission &result);
    void enqueue(Batch &batch, std::uint64_t nowMs);
    void restore(const Batch &batch);
    void removeSilenced();

    static constexpr std::size_t kHistoryPerDevice = 256;
    common::BatchId batch_id_;
    common::TelemetryQueueGuard guard_;
    std::map<std::uint32_t, std::deque<common::TelemetrySample>> pending_;
    bool replay_enabled_ = false;
    std::map<std::uint32_t, ReplayWindow> replay_;
    std::deque<Batch> waiting_;
    std::deque<common::TelemetryGapNoticePayload> gaps_;
    common::TelemetryGapNoticePayload gap_in_flight_;
    Batch in_flight_;
    bool has_silenced_ = false;
    std::uint64_t remaining_ = 0;
};

} // namespace fdm::simulator
