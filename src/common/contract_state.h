#pragma once

#include "codec.h"
#include "models.h"

#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace fdm::common {

// Only a successful DATA handshake can change the generation. A new run
// batch must first be selected explicitly with resetForBatch().
struct DataGeneration {
    BatchId active_batch_id {};
    std::uint32_t active_data_gen = 0;
    bool batch_bound = false;

    bool matches(const BatchId &batchId, std::uint32_t gen) const;
    bool canConfirm(const BatchId &batchId, std::uint32_t gen) const;
};

struct SampleBatchResult {
    bool accepted = false;
    bool complete = false;
    bool duplicate = false;
    bool rejected = false;
    MsgType type = MsgType::TelemetryBatch;
    std::vector<TelemetrySample> samples;
};

class SampleBatchReassembler {
public:
    bool confirmDataGeneration(const BatchId &batchId, std::uint32_t confirmedDataGen);
    void resetForBatch(const BatchId &newBatchId);
    SampleBatchResult accept(const BatchId &batchId, std::uint32_t channelGen,
                             const TelemetryBatchPayload &fragment);
    SampleBatchResult accept(const BatchId &batchId, std::uint32_t channelGen,
                             const BackfillBatchPayload &fragment);
    void expireAll();
    std::size_t pendingCount() const { return entries_.size(); }

private:
    struct Entry {
        std::vector<std::vector<TelemetrySample>> chunks;
        std::vector<bool> received;
    };

    SampleBatchResult acceptSamples(const BatchId &batchId, std::uint32_t channelGen,
                                    MsgType type, const ChunkHeader &header,
                                    const std::vector<TelemetrySample> &samples);
    DataGeneration context_;
    std::map<std::pair<MsgType, BatchId>, Entry> entries_;
    std::size_t pending_samples_ = 0;
};

struct FreshSnapshotResult {
    bool accepted = false;
    bool complete = false;
    bool duplicate = false;
    bool rejected = false;
    FreshSnapshotPayload snapshot;
};

class FreshSnapshotReassembler {
public:
    bool confirmDataGeneration(const BatchId &batchId, std::uint32_t confirmedDataGen);
    void resetForBatch(const BatchId &newBatchId);
    FreshSnapshotResult accept(const BatchId &batchId, std::uint32_t channelGen,
                               const FreshSnapshotPayload &fragment);
    void expireAll();
    bool ready() const { return ready_; }
    std::size_t pendingCount() const { return entries_.size(); }

private:
    struct Entry {
        std::vector<std::vector<FreshSnapshotItem>> chunks;
        std::vector<bool> received;
    };

    DataGeneration context_;
    std::map<BatchId, Entry> entries_;
    std::size_t pending_items_ = 0;
    bool ready_ = false;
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

enum class RequestAction { Execute, Replay, Conflict, ExpiredOrOutOfOrder };

struct RequestEvaluation {
    RequestAction action = RequestAction::Conflict;
    CommandStateEvidence evidence;
};

class CommandEvidenceStore {
public:
    explicit CommandEvidenceStore(
        std::size_t capacity = kCandidateCommandEvidenceCapacity);

    // Serialize verify -> evaluate -> execute only on Execute -> put final evidence.
    RequestEvaluation evaluateRequest(const BatchId &batchId, std::uint64_t cmdId,
                                      const CommandDigest &paramDigest) const;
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
    bool confirmHandshake(ChannelRole role, const BatchId &batchId, std::uint32_t confirmedGen);
    void markDisconnected(ChannelRole role);
    // Use this overload for deferred close callbacks from a particular socket.
    bool markDisconnected(ChannelRole role, const BatchId &batchId, std::uint32_t generation);
    void resetForNewBatch();
    SessionDecision accept(ChannelRole role, const BatchId &batchId,
                           std::uint32_t generation,
                           std::uint64_t channelSeq);
    std::uint32_t currentGeneration(ChannelRole role) const;
    bool initialized(ChannelRole role) const;
    bool connected(ChannelRole role) const;

private:
    struct State {
        bool connected = false;
        bool has_sequence = false;
        std::uint32_t generation = 0;
        std::uint64_t last_sequence = 0;
    };

    State &stateFor(ChannelRole role);
    const State &stateFor(ChannelRole role) const;

    BatchId batch_ {};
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
    // Byte counts alone are sufficient for CTRL. DATA requires an item
    // with a nonzero device_id so that any eviction produces a usable gap.
    QueueAdmission admit(ChannelRole role, std::uint64_t bytes,
                         std::uint64_t nowMonoMs);
    // Before sending, expire waiting items and publish any gaps. Once begun,
    // finish the entire frame in order, reporting only newly written bytes.
    QueueAdmission expireStale(std::uint64_t nowMonoMs);
    bool beginSendFront();
    bool completeInFlight(std::uint64_t bytes);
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

    void collectStale(std::uint64_t nowMonoMs, std::vector<TelemetryQueueItem> &dropped);
    void appendGapNotices(std::vector<TelemetryQueueItem> &dropped,
                          QueueAdmission *admission) const;

    std::uint64_t max_bytes_;
    std::uint64_t max_queue_age_ms_;
    std::uint64_t queued_data_bytes_ = 0;
    std::uint64_t in_flight_bytes_ = 0; // Included in queued_data_bytes_.
    std::uint64_t queued_control_bytes_ = 0;
    std::deque<QueueEntry> data_queue_;
};

} // namespace fdm::common
