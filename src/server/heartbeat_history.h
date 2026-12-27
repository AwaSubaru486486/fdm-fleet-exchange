#pragma once

#include "console_contracts.h"

#include <deque>

namespace fdm::server {

// One instance per device in the selected batch. DATA reconnects retain
// these ranges. A new console has no evidence before its first heartbeat.
class HeartbeatHistory {
public:
    void beat(std::uint64_t sequence, std::uint64_t sentUtc)
    {
        if (!hasFirstBeat_) {
            hasFirstBeat_ = true;
            firstBeatSeq_ = sequence;
            firstBeatUtc_ = sentUtc;
        }
        lastSentUtc_ = sentUtc;
        if (!ranges_.empty()) {
            auto &last = ranges_.back();
            if (!last.offline) {
                if (sequence >= last.to) {
                    last.to = sequence;
                }
                return;
            }
            // The last reported sample may itself predate reconnection.
            // Keep that sequence in both ranges and resolve the boundary
            // using the simulator's sampling and heartbeat timestamps.
            if (sequence < last.from) {
                ranges_.pop_back();
            } else {
                last.to = sequence;
                last.endUtc = sentUtc;
            }
        }
        append({sequence, sequence, false, sentUtc});
    }

    void timeout(std::uint32_t timeoutMs)
    {
        // Before the first CTRL beat there is no simulator UTC anchor.
        // A local timeout proves present loss, not when old rows were sampled.
        if (ranges_.empty() || ranges_.back().offline || ranges_.back().to == UINT64_MAX) {
            return;
        }
        const auto boundary = lastSentUtc_ && lastSentUtc_ <= UINT64_MAX - timeoutMs
            ? lastSentUtc_ + timeoutMs : UINT64_MAX;
        append({ranges_.back().to + 1, UINT64_MAX, true, boundary});
    }

    bool beforeFirstBeat(const common::TelemetrySample &sample) const
    {
        return hasFirstBeat_ && (sample.sample_seq < firstBeatSeq_
            || (sample.sample_seq == firstBeatSeq_
                && (!firstBeatUtc_ || sample.sample_real_utc_ms < firstBeatUtc_)));
    }

    bool beyondOnlineEnd(std::uint64_t sequence) const
    {
        return !ranges_.empty() && !ranges_.back().offline && sequence > ranges_.back().to;
    }

    void classify(common::DeviceVisualState &history) const
    {
        history.offline = false;
        history.data_stale = true; // No continuous evidence for this sample.
        const auto &sample = history.sample;
        if (beforeFirstBeat(sample)) {
            return;
        }
        for (auto it = ranges_.rbegin(); it != ranges_.rend(); ++it) {
            if (sample.sample_seq < it->from || sample.sample_seq > it->to) {
                continue;
            }
            if (it->offline) {
                // A sequence between beats may have been sampled before
                // the timeout. Silence alone does not make it offline.
                history.offline = sample.sample_real_utc_ms >= it->boundaryUtc
                    && sample.sample_real_utc_ms < it->endUtc;
            } else {
                if (sample.sample_seq == it->from
                    && (!it->boundaryUtc || sample.sample_real_utc_ms < it->boundaryUtc)) {
                    continue; // May be in an earlier outage or before this console started.
                }
                history.data_stale = false;
            }
            return;
        }
    }

private:
    struct Range {
        std::uint64_t from;
        std::uint64_t to;
        bool offline;
        std::uint64_t boundaryUtc;
        std::uint64_t endUtc = UINT64_MAX;
    };

    void append(Range range)
    {
        constexpr std::size_t maxRanges = 128;
        if (ranges_.size() == maxRanges) {
            ranges_.pop_front();
        }
        ranges_.push_back(range);
    }

    std::deque<Range> ranges_;
    // The first boundary outlives eviction of the oldest coverage ranges.
    bool hasFirstBeat_ = false;
    std::uint64_t firstBeatSeq_ = 0;
    std::uint64_t firstBeatUtc_ = 0;
    std::uint64_t lastSentUtc_ = 0;
};

} // namespace fdm::server
