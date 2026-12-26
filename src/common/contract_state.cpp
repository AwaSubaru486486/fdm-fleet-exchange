#include "contract_state.h"

#include <algorithm>
#include <set>
#include <tuple>

namespace fdm::common {

bool DataGeneration::matches(const BatchId &batchId, std::uint32_t gen) const
{
    return batch_bound && batchId == active_batch_id && gen != 0 && gen == active_data_gen;
}

bool DataGeneration::canConfirm(const BatchId &batchId, std::uint32_t gen) const
{
    return gen != 0 && gen >= active_data_gen && (!batch_bound || batchId == active_batch_id);
}

bool SampleBatchReassembler::confirmDataGeneration(const BatchId &batchId, std::uint32_t gen)
{
    if (!context_.canConfirm(batchId, gen)) {
        return false;
    }
    if (!context_.matches(batchId, gen)) {
        expireAll();
        context_ = {batchId, gen, true};
    }
    return true;
}

void SampleBatchReassembler::resetForBatch(const BatchId &newBatchId)
{
    expireAll();
    context_ = {newBatchId, 0, true};
}

void SampleBatchReassembler::expireAll()
{
    entries_.clear();
    pending_samples_ = 0;
}

SampleBatchResult SampleBatchReassembler::accept(
    const BatchId &batchId, std::uint32_t channelGen, const TelemetryBatchPayload &fragment)
{
    return acceptSamples(batchId, channelGen, MsgType::TelemetryBatch, fragment.chunk, fragment.samples);
}

SampleBatchResult SampleBatchReassembler::accept(
    const BatchId &batchId, std::uint32_t channelGen, const BackfillBatchPayload &fragment)
{
    return acceptSamples(batchId, channelGen, MsgType::BackfillBatch, fragment.chunk, fragment.samples);
}

SampleBatchResult SampleBatchReassembler::acceptSamples(
    const BatchId &batchId, std::uint32_t channelGen, MsgType type,
    const ChunkHeader &header, const std::vector<TelemetrySample> &samples)
{
    SampleBatchResult result;
    result.type = type;
    result.rejected = true;
    if (!context_.matches(batchId, channelGen) || !validChunkHeader(header)
        || samples.size() > computeMaxSamplesPerFrame(kChunkBatchFixedBytes, kTelemetrySampleWireBytes)) {
        return result;
    }
    const auto key = std::make_pair(type, header.chunk_set_id);
    auto found = entries_.find(key);
    const bool newSet = found == entries_.end();
    const auto index = header.chunk_index;
    if (!newSet) {
        const Entry &pending = found->second;
        if (pending.chunks.size() != header.chunk_count) {
            return result;
        }
        if (pending.received[index]) {
            result.duplicate = pending.chunks[index] == samples;
            result.accepted = result.duplicate;
            result.rejected = !result.duplicate;
            return result;
        }
    }
    if ((newSet && entries_.size() >= kCandidateMaxPendingChunkSets)
        || samples.size() > kCandidateMaxPendingSamples - pending_samples_) {
        return result;
    }
    for (const auto &sample : samples) {
        if (sample.sample_seq == 0 || !validateTelemetrySample(sample).ok) {
            return result;
        }
    }
    if (newSet) {
        Entry entry;
        entry.chunks.resize(header.chunk_count);
        entry.received.resize(header.chunk_count);
        found = entries_.emplace(key, std::move(entry)).first;
    }
    Entry &entry = found->second;
    entry.chunks[index] = samples;
    entry.received[index] = true;
    pending_samples_ += samples.size();
    result.accepted = true;
    result.rejected = false;
    if (std::find(entry.received.begin(), entry.received.end(), false) != entry.received.end()) {
        return result;
    }
    for (const auto &part : entry.chunks) {
        result.samples.insert(result.samples.end(), part.begin(), part.end());
    }
    pending_samples_ -= result.samples.size();
    entries_.erase(found);
    result.complete = true;
    return result;
}

bool FreshSnapshotReassembler::confirmDataGeneration(const BatchId &batchId, std::uint32_t gen)
{
    if (!context_.canConfirm(batchId, gen)) {
        return false;
    }
    if (!context_.matches(batchId, gen)) {
        expireAll();
        context_ = {batchId, gen, true};
    }
    return true;
}

void FreshSnapshotReassembler::resetForBatch(const BatchId &newBatchId)
{
    expireAll();
    context_ = {newBatchId, 0, true};
}

void FreshSnapshotReassembler::expireAll()
{
    entries_.clear();
    pending_items_ = 0;
    ready_ = false;
}

FreshSnapshotResult FreshSnapshotReassembler::accept(
    const BatchId &batchId, std::uint32_t channelGen, const FreshSnapshotPayload &fragment)
{
    FreshSnapshotResult result;
    result.rejected = true;
    const auto &header = fragment.chunk;
    if (!context_.matches(batchId, channelGen) || !validChunkHeader(header)
        || fragment.items.size() > computeMaxSamplesPerFrame(kChunkBatchFixedBytes, kFreshSnapshotItemWireBytes)) {
        return result;
    }
    auto found = entries_.find(header.chunk_set_id);
    const bool newSet = found == entries_.end();
    const auto index = header.chunk_index;
    if (!newSet) {
        const Entry &pending = found->second;
        if (pending.chunks.size() != header.chunk_count) {
            return result;
        }
        if (pending.received[index]) {
            result.duplicate = pending.chunks[index] == fragment.items;
            result.accepted = result.duplicate;
            result.rejected = !result.duplicate;
            return result;
        }
    }
    if ((newSet && entries_.size() >= kCandidateMaxPendingChunkSets)
        || fragment.items.size() > kCandidateMaxSnapshotItems - pending_items_) {
        return result;
    }
    // Validate the whole fragment before committing any of its items.
    std::set<std::uint32_t> devices;
    if (!newSet) {
        for (const auto &part : found->second.chunks) {
            for (const auto &item : part) {
                devices.insert(item.heartbeat.device_id);
            }
        }
    }
    for (const auto &item : fragment.items) {
        if (!validateFreshSnapshotItem(item).ok || !devices.insert(item.heartbeat.device_id).second) {
            return result;
        }
    }
    if (newSet) {
        Entry entry;
        entry.chunks.resize(header.chunk_count);
        entry.received.resize(header.chunk_count);
        found = entries_.emplace(header.chunk_set_id, std::move(entry)).first;
    }
    Entry &entry = found->second;
    entry.chunks[index] = fragment.items;
    entry.received[index] = true;
    pending_items_ += fragment.items.size();
    result.accepted = true;
    result.rejected = false;
    ready_ = false;
    if (std::find(entry.received.begin(), entry.received.end(), false) != entry.received.end()) {
        return result;
    }
    result.snapshot.chunk = {header.chunk_set_id, 0, 1};
    for (const auto &part : entry.chunks) {
        result.snapshot.items.insert(result.snapshot.items.end(), part.begin(), part.end());
    }
    pending_items_ -= result.snapshot.items.size();
    entries_.erase(found);
    ready_ = entries_.empty();
    result.complete = true;
    return result;
}

CommandEvidenceStore::CommandEvidenceStore(std::size_t capacity)
    : capacity_(std::max<std::size_t>(1, capacity))
{
}

RequestEvaluation CommandEvidenceStore::evaluateRequest(
    const BatchId &batchId, std::uint64_t cmdId, const CommandDigest &paramDigest) const
{
    if (cmdId == 0) {
        return {};
    }
    const auto retained = entries_.find(Key{batchId, cmdId});
    if (retained != entries_.end()) {
        if (retained->second.request.param_digest != paramDigest) {
            return {};
        }
        return {RequestAction::Replay, retained->second.evidence};
    }
    const auto last = lastAcceptedCmdId_.find(batchId);
    if (last != lastAcceptedCmdId_.end() && cmdId <= last->second) {
        return {RequestAction::ExpiredOrOutOfOrder, {}};
    }
    return {RequestAction::Execute, {}};
}

EvidencePutStatus CommandEvidenceStore::put(
    const BatchId &batchId, const CmdRequestPayload &request,
    const CommandStateEvidence &evidence)
{
    if (request.cmd_id == 0 || evidence.cmd_id != request.cmd_id
        || evidence.exec_status == CommandExecStatus::Accepted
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

bool ChannelSessionTracker::confirmHandshake(
    ChannelRole role, const BatchId &batchId, std::uint32_t confirmedGen)
{
    if ((role != ChannelRole::Ctrl && role != ChannelRole::Data) || confirmedGen == 0
        || ((ctrl_.generation || data_.generation) && batchId != batch_)) {
        return false;
    }
    State &state = stateFor(role);
    if (confirmedGen <= state.generation) {
        // Repeated HELLO does not rewind a live stream or revive a closed socket.
        return confirmedGen == state.generation && state.connected;
    }
    batch_ = batchId;
    state = {true, false, confirmedGen, 0};
    return true;
}

void ChannelSessionTracker::markDisconnected(ChannelRole role)
{
    if (role == ChannelRole::Ctrl || role == ChannelRole::Data) {
        stateFor(role).connected = false;
    }
}

bool ChannelSessionTracker::markDisconnected(
    ChannelRole role, const BatchId &batchId, std::uint32_t generation)
{
    if (!connected(role) || batchId != batch_ || generation != currentGeneration(role)) {
        return false;
    }
    markDisconnected(role);
    return true;
}

SessionDecision ChannelSessionTracker::accept(
    ChannelRole role, const BatchId &batchId, std::uint32_t generation,
    std::uint64_t channelSeq)
{
    SessionDecision result;
    if (!connected(role) || batchId != batch_ || generation != currentGeneration(role)) {
        result.oldBatch = initialized(role) && batchId != batch_;
        result.oldGeneration = generation < currentGeneration(role);
        result.detail = "socket not bound to this batch and generation";
        return result;
    }
    State &state = stateFor(role);
    if (!state.has_sequence) {
        state.has_sequence = true;
        state.last_sequence = channelSeq;
        result.accepted = true;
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
    if (role != ChannelRole::Ctrl && role != ChannelRole::Data) {
        return 0;
    }
    return stateFor(role).generation;
}

bool ChannelSessionTracker::initialized(ChannelRole role) const
{
    return currentGeneration(role) != 0;
}

bool ChannelSessionTracker::connected(ChannelRole role) const
{
    return initialized(role) && stateFor(role).connected;
}

void ChannelSessionTracker::resetForNewBatch()
{
    batch_ = {};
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

    if (role != ChannelRole::Data || item.bytes == 0 || item.device_id == 0
        || item.missing_seq_from > item.missing_seq_to
        || item.reason < GapReason::Backpressure || item.reason > GapReason::QueueLimit) {
        return result;
    }
    std::vector<TelemetryQueueItem> dropped;
    collectStale(nowMonoMs, dropped);
    if (item.bytes > max_bytes_ - in_flight_bytes_) {
        // No amount of eviction would make this frame fit.
        dropped.push_back(item);
    } else {
        while (item.bytes > max_bytes_ - queued_data_bytes_) {
            const auto &front = data_queue_.front();
            dropped.push_back(front.item);
            queued_data_bytes_ -= front.item.bytes;
            data_queue_.pop_front();
        }
        data_queue_.push_back({item, nowMonoMs});
        queued_data_bytes_ += item.bytes;
        result.accepted = true;
    }
    appendGapNotices(dropped, &result);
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

void TelemetryQueueGuard::collectStale(
    std::uint64_t nowMonoMs, std::vector<TelemetryQueueItem> &dropped)
{
    while (!data_queue_.empty()) {
        const auto &front = data_queue_.front();
        if (nowMonoMs < front.enqueueMonoMs || nowMonoMs - front.enqueueMonoMs < max_queue_age_ms_) {
            break;
        }
        dropped.push_back(front.item);
        queued_data_bytes_ -= front.item.bytes;
        data_queue_.pop_front();
    }
}

QueueAdmission TelemetryQueueGuard::expireStale(std::uint64_t nowMonoMs)
{
    QueueAdmission result;
    std::vector<TelemetryQueueItem> dropped;
    collectStale(nowMonoMs, dropped);
    appendGapNotices(dropped, &result);
    return result;
}

bool TelemetryQueueGuard::beginSendFront()
{
    if (in_flight_bytes_ != 0 || data_queue_.empty()) {
        return false;
    }
    in_flight_bytes_ = data_queue_.front().item.bytes;
    data_queue_.pop_front();
    return true;
}

bool TelemetryQueueGuard::completeInFlight(std::uint64_t bytes)
{
    if (bytes == 0 || bytes > in_flight_bytes_) {
        return false;
    }
    in_flight_bytes_ -= bytes;
    queued_data_bytes_ -= bytes;
    return true;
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
    std::vector<TelemetryQueueItem> &dropped, QueueAdmission *admission) const
{
    std::sort(dropped.begin(), dropped.end(),
              [](const TelemetryQueueItem &a, const TelemetryQueueItem &b) {
        return std::tie(a.batch_id, a.device_id, a.reason, a.missing_seq_from)
             < std::tie(b.batch_id, b.device_id, b.reason, b.missing_seq_from);
    });
    auto &notices = admission->gapNotices;
    for (const auto &item : dropped) {
        if (!notices.empty()) {
            auto &last = notices.back();
            const auto end = last.missing_seq_to;
            const bool touches = item.missing_seq_from <= end
                || (end != UINT64_MAX && item.missing_seq_from == end + 1);
            if (last.run_batch_id == item.batch_id && last.device_id == item.device_id
                && last.reason == item.reason && touches) {
                last.missing_seq_to = std::max(end, item.missing_seq_to);
                last.dropped_count += std::min(UINT32_MAX - last.dropped_count, item.dropped_count);
                continue;
            }
        }
        notices.push_back({item.batch_id, item.device_id, item.missing_seq_from,
                           item.missing_seq_to, item.reason, item.dropped_count});
    }
    admission->shouldEmitGapNotice = !notices.empty();
}

} // namespace fdm::common
