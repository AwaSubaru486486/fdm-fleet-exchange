#pragma once

#include "codec.h"
#include "models.h"

#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace fdm::common {

struct ChunkResult {
    bool accepted = false;
    bool complete = false;
    bool duplicate = false;
    bool rejected = false;
    bool expired = false;
    std::vector<std::uint8_t> payload;
    std::string detail;
};

class ChunkReassembler {
public:
    ChunkResult accept(MsgType type, const ChunkHeader &header,
                       std::uint32_t channelGen,
                       std::span<const std::uint8_t> payload);
    void expireAll();
    void reset();
    std::size_t pendingCount() const;
    std::size_t expiredCount() const;

private:
    struct Key {
        MsgType type = MsgType::FreshSnapshot;
        BatchId batch {};

        bool operator<(const Key &other) const
        {
            if (type != other.type) {
                return static_cast<std::uint8_t>(type)
                    < static_cast<std::uint8_t>(other.type);
            }
            return batch < other.batch;
        }
    };

    struct Entry {
        std::uint32_t channel_gen = 0;
        std::uint32_t chunk_count = 0;
        std::vector<std::vector<std::uint8_t>> chunks;
        std::vector<bool> received;
    };

    std::map<Key, Entry> entries_;
    std::map<Key, std::uint32_t> generation_by_key_;
    std::size_t pending_bytes_ = 0;
    std::size_t expired_count_ = 0;
};

struct FreshSnapshotResult {
    bool accepted = false;
    bool complete = false;
    bool duplicate = false;
    bool rejected = false;
    bool expired = false;
    FreshSnapshotPayload snapshot;
    std::string detail;
};

class FreshSnapshotReassembler {
public:
    FreshSnapshotResult accept(const FreshSnapshotPayload &fragment,
                               std::uint32_t channelGen);
    void expireAll();
    void reset();
    std::size_t pendingCount() const;

private:
    struct Key {
        BatchId batch {};

        bool operator<(const Key &other) const
        {
            return batch < other.batch;
        }
    };

    struct Entry {
        std::uint32_t channel_gen = 0;
        std::uint32_t chunk_count = 0;
        std::vector<std::vector<FreshSnapshotItem>> chunks;
        std::vector<bool> received;
    };

    std::map<Key, Entry> entries_;
    std::map<Key, std::uint32_t> generation_by_key_;
    std::size_t pending_items_ = 0;
};

enum class EvidencePutStatus : std::uint8_t {
    Inserted = 0,
    DuplicateSame = 1,
    Conflict = 2
};

struct CommandQueryResult {
    CmdQueryStatus status = CmdQueryStatus::NotFoundInBatch;
    std::uint64_t oldest_retained_cmd_id = 0;
    CommandStateEvidence evidence;
};

class CommandEvidenceStore {
public:
    explicit CommandEvidenceStore(
        std::size_t capacity = kCandidateCommandEvidenceCapacity);

    EvidencePutStatus put(const BatchId &batchId,
                          const CmdRequestPayload &request,
                          const CommandStateEvidence &evidence);
    CommandQueryResult query(const BatchId &batchId,
                             std::uint64_t cmdId) const;
    void setCapacity(std::size_t capacity);
    std::size_t size() const;
    void clear();

private:
    struct Key {
        BatchId batch {};
        std::uint64_t cmd_id = 0;

        bool operator<(const Key &other) const
        {
            if (batch != other.batch) {
                return batch < other.batch;
            }
            return cmd_id < other.cmd_id;
        }
    };

    struct Entry {
        CmdRequestPayload request;
        CommandStateEvidence evidence;
    };

    void trim();
    std::uint64_t oldestRetainedForBatch(const BatchId &batchId) const;

    std::size_t capacity_;
    std::map<Key, Entry> entries_;
    std::deque<Key> insertionOrder_;
    // New IDs within a run batch are strictly increasing, with cmd_id >= 1.
    // This records the largest command ID evicted from each batch.
    std::map<BatchId, std::uint64_t> expiredThroughCmdId_;
    std::map<BatchId, std::uint64_t> lastAcceptedCmdId_;
};

struct SessionDecision {
    bool accepted = false;
    bool oldGeneration = false;
    bool oldBatch = false;
    bool sequenceGap = false;
    bool sequenceWrapped = false;
    std::uint64_t missingFrom = 0;
    std::uint64_t missingTo = 0;
    std::string detail;
};

class ChannelSessionTracker {
public:
    SessionDecision accept(ChannelRole role, const BatchId &batchId,
                           std::uint32_t generation,
                           std::uint64_t channelSeq);
    std::uint32_t currentGeneration(ChannelRole role) const;
    bool initialized(ChannelRole role) const;
    void reset();

private:
    struct State {
        bool initialized = false;
        BatchId batch {};
        std::uint32_t generation = 0;
        std::uint64_t last_sequence = 0;
    };

    State &stateFor(ChannelRole role);
    const State &stateFor(ChannelRole role) const;

    State ctrl_;
    State data_;
};

struct QueueAdmission {
    bool accepted = false;
    bool controlPriority = false;
    bool shouldEmitGapNotice = false;
    std::vector<TelemetryGapNoticePayload> gapNotices;
};

struct TelemetryQueueItem {
    BatchId batch_id {};
    std::uint32_t device_id = 0;
    std::uint64_t missing_seq_from = 0;
    std::uint64_t missing_seq_to = 0;
    std::uint64_t bytes = 0;
    GapReason reason = GapReason::QueueLimit;
    std::uint32_t dropped_count = 1;
};

class TelemetryQueueGuard {
public:
    explicit TelemetryQueueGuard(
        std::uint64_t maxBytes = kCandidateMaxQueueBytes,
        std::uint64_t maxQueueAgeMs = kCandidateMaxQueueAgeMs);

    QueueAdmission admit(ChannelRole role, const TelemetryQueueItem &item,
                         std::uint64_t nowMonoMs);
    QueueAdmission admit(ChannelRole role, std::uint64_t bytes,
                         std::uint64_t nowMonoMs);
    QueueAdmission admit(ChannelRole role, std::uint64_t bytes)
    {
        return admit(role, bytes, 0);
    }
    void releaseData(std::uint64_t bytes);
    void releaseControl(std::uint64_t bytes);
    std::uint64_t queuedDataBytes() const;
    std::uint64_t queuedControlBytes() const;
    std::uint64_t maxBytes() const;
    std::uint64_t maxQueueAgeMs() const;

private:
    struct QueueEntry {
        TelemetryQueueItem item;
        std::uint64_t enqueueMonoMs = 0;
    };

    void appendGapNotices(const std::vector<TelemetryQueueItem> &dropped,
                          QueueAdmission *admission) const;

    std::uint64_t max_bytes_;
    std::uint64_t max_queue_age_ms_;
    std::uint64_t queued_data_bytes_ = 0;
    std::uint64_t queued_control_bytes_ = 0;
    std::deque<QueueEntry> data_queue_;
};

} // namespace fdm::common
