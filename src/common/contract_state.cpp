#include "contract_state.h"

#include <algorithm>

namespace fdm::common {

namespace {

bool validChunkHeader(const ChunkHeader &header)
{
    return header.chunk_count >= 1
        && header.chunk_count <= kCandidateMaxChunkCount
        && header.chunk_index < header.chunk_count;
}

} // namespace

ChunkResult ChunkReassembler::accept(
    MsgType type, const ChunkHeader &header, std::uint32_t channelGen,
    std::span<const std::uint8_t> payload)
{
    ChunkResult result;
    if (!validChunkHeader(header)) {
        result.rejected = true;
        result.detail = "invalid chunk index or count";
        return result;
    }
    Key key;
    key.type = type;
    key.batch = header.batch_id;
    auto found = entries_.find(key);
    const bool newSet = found == entries_.end();
    if (newSet) {
        const auto knownGeneration = generation_by_key_.find(key);
        if (knownGeneration != generation_by_key_.end()
            && channelGen < knownGeneration->second) {
            result.rejected = true;
            result.detail = "old chunk generation";
            return result;
        }
    } else {
        const Entry &pending = found->second;
        if (pending.channel_gen != channelGen
            || pending.chunk_count != header.chunk_count) {
            result.rejected = true;
            result.detail = "chunk generation or count mismatch";
            return result;
        }
        if (pending.received[header.chunk_index]) {
            result.accepted = true;
            result.duplicate = true;
            result.detail = "duplicate chunk";
            return result;
        }
    }
    // Reject before allocating or changing the pending set. A retransmission
    // above never consumes the same budget twice.
    if ((newSet && entries_.size() >= kCandidateMaxPendingChunkSets)
        || payload.size() > kCandidateMaxReassemblyBytes - pending_bytes_) {
        result.rejected = true;
        result.detail = "chunk reassembly limit exceeded";
        return result;
    }
    if (newSet) {
        Entry entry;
        entry.channel_gen = channelGen;
        entry.chunk_count = header.chunk_count;
        entry.chunks.resize(header.chunk_count);
        entry.received.assign(header.chunk_count, false);
        found = entries_.emplace(key, std::move(entry)).first;
    }

    Entry &entry = found->second;
    entry.chunks[header.chunk_index].assign(payload.begin(), payload.end());
    pending_bytes_ += payload.size();
    entry.received[header.chunk_index] = true;
    result.accepted = true;
    const bool complete = std::all_of(
        entry.received.begin(), entry.received.end(),
        [](bool received) { return received; });
    if (!complete) {
        result.detail = "chunk set is incomplete";
        return result;
    }

    result.complete = true;
    for (const std::vector<std::uint8_t> &chunk : entry.chunks) {
        result.payload.insert(result.payload.end(), chunk.begin(), chunk.end());
    }
    pending_bytes_ -= result.payload.size();
    generation_by_key_[key] = entry.channel_gen;
    entries_.erase(found);
    return result;
}

void ChunkReassembler::expireAll()
{
    for (const auto &entry : entries_) {
        generation_by_key_[entry.first] = entry.second.channel_gen;
    }
    expired_count_ += entries_.size();
    entries_.clear();
    pending_bytes_ = 0;
}

void ChunkReassembler::reset()
{
    entries_.clear();
    generation_by_key_.clear();
    pending_bytes_ = 0;
    expired_count_ = 0;
}

std::size_t ChunkReassembler::pendingCount() const
{
    return entries_.size();
}

std::size_t ChunkReassembler::expiredCount() const
{
    return expired_count_;
}

FreshSnapshotResult FreshSnapshotReassembler::accept(
    const FreshSnapshotPayload &fragment, std::uint32_t channelGen)
{
    FreshSnapshotResult result;
    const ChunkHeader &header = fragment.chunk;
    if (!validChunkHeader(header)) {
        result.rejected = true;
        result.detail = "invalid snapshot chunk index or count";
        return result;
    }
    Key key;
    key.batch = header.batch_id;
    auto found = entries_.find(key);
    const bool newSet = found == entries_.end();
    if (newSet) {
        const auto knownGeneration = generation_by_key_.find(key);
        if (knownGeneration != generation_by_key_.end()
            && channelGen < knownGeneration->second) {
            result.rejected = true;
            result.detail = "old snapshot generation";
            return result;
        }
    } else {
        const Entry &pending = found->second;
        if (pending.channel_gen != channelGen
            || pending.chunk_count != header.chunk_count) {
            result.rejected = true;
            result.detail = "snapshot generation or count mismatch";
            return result;
        }
        if (pending.received[header.chunk_index]) {
            result.accepted = true;
            result.duplicate = true;
            result.detail = "duplicate snapshot chunk";
            return result;
        }
    }
    if ((newSet && entries_.size() >= kCandidateMaxPendingChunkSets)
        || fragment.items.size() > kCandidateMaxSnapshotItems - pending_items_) {
        result.rejected = true;
        result.detail = "snapshot reassembly limit exceeded";
        return result;
    }
    for (const FreshSnapshotItem &item : fragment.items) {
        if (!validateFreshSnapshotItem(item).ok) {
            result.rejected = true;
            result.detail = "invalid snapshot item";
            return result;
        }
    }
    if (newSet) {
        Entry entry;
        entry.channel_gen = channelGen;
        entry.chunk_count = header.chunk_count;
        entry.chunks.resize(header.chunk_count);
        entry.received.assign(header.chunk_count, false);
        found = entries_.emplace(key, std::move(entry)).first;
    }

    Entry &entry = found->second;
    entry.chunks[header.chunk_index] = fragment.items;
    pending_items_ += fragment.items.size();
    entry.received[header.chunk_index] = true;
    result.accepted = true;
    const bool complete = std::all_of(
        entry.received.begin(), entry.received.end(),
        [](bool received) { return received; });
    if (!complete) {
        result.detail = "snapshot is incomplete and remains unready";
        return result;
    }

    result.complete = true;
    result.snapshot.chunk.batch_id = header.batch_id;
    result.snapshot.chunk.chunk_index = 0;
    result.snapshot.chunk.chunk_count = 1;
    for (const std::vector<FreshSnapshotItem> &chunk : entry.chunks) {
        result.snapshot.items.insert(result.snapshot.items.end(),
                                     chunk.begin(), chunk.end());
    }
    pending_items_ -= result.snapshot.items.size();
    generation_by_key_[key] = entry.channel_gen;
    entries_.erase(found);
    result.detail = "snapshot complete";
    return result;
}

void FreshSnapshotReassembler::expireAll()
{
    for (const auto &entry : entries_) {
        generation_by_key_[entry.first] = entry.second.channel_gen;
    }
    entries_.clear();
    pending_items_ = 0;
}

void FreshSnapshotReassembler::reset()
{
    entries_.clear();
    generation_by_key_.clear();
    pending_items_ = 0;
}

std::size_t FreshSnapshotReassembler::pendingCount() const
{
    return entries_.size();
}

CommandEvidenceStore::CommandEvidenceStore(std::size_t capacity)
    : capacity_(std::max<std::size_t>(1, capacity))
{
}

EvidencePutStatus CommandEvidenceStore::put(
    const BatchId &batchId, const CmdRequestPayload &request,
    const CommandStateEvidence &evidence)
{
    if (request.cmd_id == 0 || evidence.cmd_id != request.cmd_id
        || !validateCommandEvidence(evidence).ok) {
        return EvidencePutStatus::Conflict;
    }
    Key key;
    key.batch = batchId;
    key.cmd_id = request.cmd_id;
    const auto found = entries_.find(key);
    if (found != entries_.end()) {
        const CmdRequestPayload &oldRequest = found->second.request;
        const bool same = oldRequest.target_scope == request.target_scope
            && oldRequest.device_id == request.device_id
            && oldRequest.cmd_type == request.cmd_type
            && oldRequest.params == request.params
            && oldRequest.param_digest == request.param_digest;
        return same ? EvidencePutStatus::DuplicateSame
                    : EvidencePutStatus::Conflict;
    }

    const auto lastAccepted = lastAcceptedCmdId_.find(batchId);
    if (lastAccepted != lastAcceptedCmdId_.end()
        && request.cmd_id <= lastAccepted->second) {
        return EvidencePutStatus::Conflict;
    }

    entries_.emplace(key, Entry{request, evidence});
    insertionOrder_.push_back(key);
    lastAcceptedCmdId_[batchId] = request.cmd_id;
    trim();
    return EvidencePutStatus::Inserted;
}

CommandQueryResult CommandEvidenceStore::query(
    const BatchId &batchId, std::uint64_t cmdId) const
{
    if (cmdId == 0) {
        return {};
    }
    Key key;
    key.batch = batchId;
    key.cmd_id = cmdId;
    const auto found = entries_.find(key);
    if (found != entries_.end()) {
        CommandQueryResult result;
        result.status = CmdQueryStatus::Found;
        result.evidence = found->second.evidence;
        return result;
    }
    const auto expired = expiredThroughCmdId_.find(batchId);
    if (expired != expiredThroughCmdId_.end()
        && cmdId <= expired->second) {
        CommandQueryResult result;
        result.status = CmdQueryStatus::EvidenceExpired;
        result.oldest_retained_cmd_id = oldestRetainedForBatch(batchId);
        return result;
    }
    return {};
}

void CommandEvidenceStore::setCapacity(std::size_t capacity)
{
    capacity_ = std::max<std::size_t>(1, capacity);
    trim();
}

std::size_t CommandEvidenceStore::size() const
{
    return entries_.size();
}

void CommandEvidenceStore::clear()
{
    entries_.clear();
    insertionOrder_.clear();
    expiredThroughCmdId_.clear();
    lastAcceptedCmdId_.clear();
}

void CommandEvidenceStore::trim()
{
    while (entries_.size() > capacity_ && !insertionOrder_.empty()) {
        const Key key = insertionOrder_.front();
        insertionOrder_.pop_front();
        const auto found = entries_.find(key);
        if (found == entries_.end()) {
            continue;
        }
        entries_.erase(found);
        auto expired = expiredThroughCmdId_.find(key.batch);
        if (expired == expiredThroughCmdId_.end()
            || key.cmd_id > expired->second) {
            expiredThroughCmdId_[key.batch] = key.cmd_id;
        }
    }
}

std::uint64_t CommandEvidenceStore::oldestRetainedForBatch(
    const BatchId &batchId) const
{
    for (const Key &key : insertionOrder_) {
        if (key.batch == batchId && entries_.find(key) != entries_.end()) {
            return key.cmd_id;
        }
    }
    return 0;
}

ChannelSessionTracker::State &ChannelSessionTracker::stateFor(ChannelRole role)
{
    return role == ChannelRole::Ctrl ? ctrl_ : data_;
}

const ChannelSessionTracker::State &ChannelSessionTracker::stateFor(
    ChannelRole role) const
{
    return role == ChannelRole::Ctrl ? ctrl_ : data_;
}

SessionDecision ChannelSessionTracker::accept(
    ChannelRole role, const BatchId &batchId, std::uint32_t generation,
    std::uint64_t channelSeq)
{
    State &state = stateFor(role);
    SessionDecision result;
    if (!state.initialized) {
        state.initialized = true;
        state.batch = batchId;
        state.generation = generation;
        state.last_sequence = channelSeq;
        result.accepted = true;
        result.detail = "new channel session";
        return result;
    }
    if (state.batch != batchId) {
        result.oldBatch = true;
        result.detail = "old or unexpected run batch";
        return result;
    }
    if (generation < state.generation) {
        result.oldGeneration = true;
        result.detail = "old channel generation";
        return result;
    }
    if (generation > state.generation) {
        state.generation = generation;
        state.last_sequence = channelSeq;
        result.accepted = true;
        result.detail = "new generation for this channel only";
        return result;
    }

    if (state.last_sequence == UINT64_MAX && channelSeq == 0) {
        state.last_sequence = channelSeq;
        result.accepted = true;
        result.sequenceWrapped = true;
        result.detail = "channel sequence wrapped";
        return result;
    }
    if (channelSeq <= state.last_sequence) {
        result.detail = "duplicate or old channel sequence";
        return result;
    }
    if (state.last_sequence != UINT64_MAX
        && channelSeq > state.last_sequence + 1) {
        result.sequenceGap = true;
        result.missingFrom = state.last_sequence + 1;
        result.missingTo = channelSeq - 1;
    }
    state.last_sequence = channelSeq;
    result.accepted = true;
    result.detail = result.sequenceGap ? "channel sequence gap recorded"
                                       : "accepted";
    return result;
}

std::uint32_t ChannelSessionTracker::currentGeneration(ChannelRole role) const
{
    return stateFor(role).generation;
}

bool ChannelSessionTracker::initialized(ChannelRole role) const
{
    return stateFor(role).initialized;
}

void ChannelSessionTracker::reset()
{
    ctrl_ = {};
    data_ = {};
}

TelemetryQueueGuard::TelemetryQueueGuard(std::uint64_t maxBytes,
                                         std::uint64_t maxQueueAgeMs)
    : max_bytes_(maxBytes), max_queue_age_ms_(maxQueueAgeMs)
{
}

QueueAdmission TelemetryQueueGuard::admit(
    ChannelRole role, const TelemetryQueueItem &item,
    std::uint64_t nowMonoMs)
{
    QueueAdmission result;
    if (role == ChannelRole::Ctrl) {
        result.controlPriority = true;
        const std::uint64_t available = max_bytes_
            - std::min(max_bytes_, queued_control_bytes_);
        if (item.bytes <= available) {
            queued_control_bytes_ += item.bytes;
            result.accepted = true;
        }
        return result;
    }

    std::vector<TelemetryQueueItem> dropped;
    while (!data_queue_.empty()) {
        const QueueEntry &front = data_queue_.front();
        const bool ageReached = nowMonoMs >= front.enqueueMonoMs
            && nowMonoMs - front.enqueueMonoMs >= max_queue_age_ms_;
        if (!ageReached) {
            break;
        }
        dropped.push_back(front.item);
        queued_data_bytes_ -= front.item.bytes;
        data_queue_.pop_front();
    }

    const bool cannotFit = item.bytes > max_bytes_
        || item.bytes > max_bytes_
            - std::min(max_bytes_, queued_data_bytes_);
    if (cannotFit) {
        while (!data_queue_.empty()
               && item.bytes <= max_bytes_
               && item.bytes > max_bytes_
                   - std::min(max_bytes_, queued_data_bytes_)) {
            const QueueEntry &front = data_queue_.front();
            dropped.push_back(front.item);
            queued_data_bytes_ -= front.item.bytes;
            data_queue_.pop_front();
        }
    }

    if (item.bytes > max_bytes_
        || item.bytes > max_bytes_
            - std::min(max_bytes_, queued_data_bytes_)) {
        dropped.push_back(item);
        result.shouldEmitGapNotice = true;
        appendGapNotices(dropped, &result);
        return result;
    }

    data_queue_.push_back({item, nowMonoMs});
    queued_data_bytes_ += item.bytes;
    result.accepted = true;
    if (!dropped.empty()) {
        result.shouldEmitGapNotice = true;
        appendGapNotices(dropped, &result);
    }
    return result;
}

QueueAdmission TelemetryQueueGuard::admit(ChannelRole role,
                                          std::uint64_t bytes,
                                          std::uint64_t nowMonoMs)
{
    TelemetryQueueItem item;
    item.bytes = bytes;
    return admit(role, item, nowMonoMs);
}

void TelemetryQueueGuard::releaseData(std::uint64_t bytes)
{
    std::uint64_t remaining = bytes;
    while (remaining != 0 && !data_queue_.empty()) {
        QueueEntry &front = data_queue_.front();
        if (remaining >= front.item.bytes) {
            remaining -= front.item.bytes;
            queued_data_bytes_ -= front.item.bytes;
            data_queue_.pop_front();
        } else {
            front.item.bytes -= remaining;
            queued_data_bytes_ -= remaining;
            remaining = 0;
        }
    }
    if (remaining != 0) {
        queued_data_bytes_ = 0;
        data_queue_.clear();
    }
}

void TelemetryQueueGuard::releaseControl(std::uint64_t bytes)
{
    queued_control_bytes_ = bytes >= queued_control_bytes_
        ? 0
        : queued_control_bytes_ - bytes;
}

std::uint64_t TelemetryQueueGuard::queuedDataBytes() const
{
    return queued_data_bytes_;
}

std::uint64_t TelemetryQueueGuard::maxBytes() const
{
    return max_bytes_;
}

std::uint64_t TelemetryQueueGuard::queuedControlBytes() const
{
    return queued_control_bytes_;
}

std::uint64_t TelemetryQueueGuard::maxQueueAgeMs() const
{
    return max_queue_age_ms_;
}

void TelemetryQueueGuard::appendGapNotices(
    const std::vector<TelemetryQueueItem> &dropped,
    QueueAdmission *admission) const
{
    for (const TelemetryQueueItem &item : dropped) {
        auto found = std::find_if(
            admission->gapNotices.begin(), admission->gapNotices.end(),
            [&item](const TelemetryGapNoticePayload &notice) {
                return notice.run_batch_id == item.batch_id
                    && notice.device_id == item.device_id;
            });
        if (found == admission->gapNotices.end()) {
            TelemetryGapNoticePayload notice;
            notice.run_batch_id = item.batch_id;
            notice.device_id = item.device_id;
            notice.missing_seq_from = item.missing_seq_from;
            notice.missing_seq_to = item.missing_seq_to;
            notice.reason = item.reason;
            notice.dropped_count = item.dropped_count;
            admission->gapNotices.push_back(notice);
            continue;
        }
        found->missing_seq_from = std::min(found->missing_seq_from,
                                           item.missing_seq_from);
        found->missing_seq_to = std::max(found->missing_seq_to,
                                         item.missing_seq_to);
        const std::uint64_t mergedCount =
            static_cast<std::uint64_t>(found->dropped_count)
            + item.dropped_count;
        found->dropped_count = mergedCount > UINT32_MAX
            ? UINT32_MAX
            : static_cast<std::uint32_t>(mergedCount);
    }
}

} // namespace fdm::common
