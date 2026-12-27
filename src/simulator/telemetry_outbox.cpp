#include "telemetry_outbox.h"

#include <QUuid>

#include <algorithm>

namespace fdm::simulator {

using namespace common;

BatchId newId()
{
    // toRfc4122 按网络顺序给出 16 字节，不能直接复制 Windows GUID 的内存。
    const QByteArray bytes = QUuid::createUuid().toRfc4122();
    BatchId id {};
    std::copy(bytes.cbegin(), bytes.cend(), id.begin());
    return id;
}

namespace {

constexpr std::size_t frameOverhead = kFrameHeaderBytes + kFrameTrailerBytes;

std::uint64_t sampleFrameBytes(std::size_t count)
{
    return frameOverhead + kChunkBatchFixedBytes + count * kTelemetrySampleWireBytes;
}

} // namespace

TelemetryOutbox::TelemetryOutbox(const BatchId &batch, std::uint64_t maxBytes,
                                 std::uint64_t maxAgeMs)
    : batch_id_(batch), guard_(maxBytes, maxAgeMs)
{
}

void TelemetryOutbox::addGap(const TelemetryGapNoticePayload &gap)
{
    // 断线可持续任意久。相邻丢样合并成区间，不能跨过仍可送达的中段。
    for (auto &previous : gaps_) {
        if (previous.device_id != gap.device_id || previous.reason != gap.reason) {
            continue;
        }
        if (previous.missing_seq_to + 1 == gap.missing_seq_from
            || gap.missing_seq_to + 1 == previous.missing_seq_from) {
            previous.missing_seq_from = std::min(previous.missing_seq_from, gap.missing_seq_from);
            previous.missing_seq_to = std::max(previous.missing_seq_to, gap.missing_seq_to);
            previous.dropped_count += std::min(UINT32_MAX - previous.dropped_count, gap.dropped_count);
            return;
        }
    }
    gaps_.push_back(gap);
}

void TelemetryOutbox::record(const TelemetrySample &sample)
{
    if (replay_enabled_) {
        // 独立保留测试原样，发送完成后也可重放，不占用生产队列的字节预算。
        auto &recent = replay_[sample.device_id].samples;
        if (recent.size() == kHistoryPerDevice) {
            recent.pop_front();
        }
        recent.push_back(sample);
    }
    auto &history = pending_[sample.device_id];
    if (history.size() == kHistoryPerDevice) {
        const auto seq = history.front().sample_seq;
        addGap({batch_id_, sample.device_id, seq, seq, GapReason::QueueLimit, 1});
        history.pop_front();
    }
    history.push_back(sample);
}

bool TelemetryOutbox::replaySample(std::uint32_t deviceId, std::uint64_t seq,
                                   TypedMessage &message) const
{
    const auto device = replay_.find(deviceId);
    if (device == replay_.end() || seq == 0) {
        return false;
    }
    const auto &window = device->second;
    for (const auto &sample : window.samples) {
        if (sample.sample_seq != seq) {
            continue;
        }
        const ChunkHeader chunk {newId(), 0, 1};
        if (seq <= window.snapshot_seq) {
            message = {MsgType::BackfillBatch, BackfillBatchPayload{chunk, {sample}}};
        } else {
            message = {MsgType::TelemetryBatch, TelemetryBatchPayload{chunk, {sample}}};
        }
        return true;
    }
    return false;
}

void TelemetryOutbox::silence(std::uint32_t deviceId)
{
    pending_.erase(deviceId);
    for (auto &batch : waiting_) {
        if (batch.samples.front().device_id == deviceId) {
            batch.silenced = true;
            has_silenced_ = true;
        }
    }
    if (!in_flight_.samples.empty() && in_flight_.samples.front().device_id == deviceId) {
        in_flight_.silenced = true;
    }
}

void TelemetryOutbox::removeSilenced()
{
    // 等在途帧完整写完再过滤队列。其他设备按原顺序、原排队时间重新登记。
    std::deque<Batch> previous;
    previous.swap(waiting_);
    guard_ = TelemetryQueueGuard(guard_.maxBytes(), guard_.maxQueueAgeMs());
    for (auto &batch : previous) {
        if (!batch.silenced) {
            enqueue(batch, batch.enqueued_ms);
        }
    }
    has_silenced_ = false;
}

void TelemetryOutbox::accountForDrops(const QueueAdmission &result)
{
    // 公共队列按入队先后淘汰，通知可能合并并按设备重排。用丢样总数同步移除队首。
    std::size_t dropped = 0;
    for (const auto &gap : result.gapNotices) {
        addGap(gap);
        dropped += gap.dropped_count;
    }
    while (dropped != 0) {
        Q_ASSERT(!waiting_.empty() && waiting_.front().samples.size() <= dropped);
        dropped -= waiting_.front().samples.size();
        waiting_.pop_front();
    }
}

void TelemetryOutbox::enqueue(Batch &batch, std::uint64_t nowMs)
{
    const auto &first = batch.samples.front();
    TelemetryQueueItem item;
    item.batch_id = batch_id_;
    item.device_id = first.device_id;
    item.missing_seq_from = first.sample_seq;
    item.missing_seq_to = batch.samples.back().sample_seq;
    item.dropped_count = static_cast<std::uint32_t>(batch.samples.size());
    item.bytes = sampleFrameBytes(batch.samples.size());

    const auto result = guard_.admit(ChannelRole::Data, item, nowMs);
    if (result.accepted) {
        accountForDrops(result);
        batch.enqueued_ms = nowMs;
        waiting_.push_back(std::move(batch));
    } else {
        // 已先按同一个 nowMs 清过期项。被拒的是新帧，队首没有被替换。
        for (const auto &gap : result.gapNotices) {
            addGap(gap);
        }
    }
}

void TelemetryOutbox::schedule(bool backfill, std::uint64_t nowMs, bool draining)
{
    if (backfill && replay_enabled_ && !draining) {
        // 每次 DATA 快照均重新划分实时与历史，包含上代已经发完的样本。
        for (auto &entry : replay_) {
            auto &window = entry.second;
            window.snapshot_seq = window.samples.back().sample_seq;
        }
    }
    accountForDrops(guard_.expireStale(nowMs));
    const auto limit = computeMaxSamplesPerFrame(kChunkBatchFixedBytes, kTelemetrySampleWireBytes);
    for (auto &entry : pending_) {
        auto &history = entry.second;
        while (!history.empty()) {
            auto capacity = limit;
            if (draining) {
                // 停机期间不再产样，不让末批挤掉早帧。释放空间后由 pump 继续刷入。
                const auto room = guard_.maxBytes() - guard_.queuedDataBytes();
                if (room < sampleFrameBytes(1)) {
                    return;
                }
                const auto fit = (room - sampleFrameBytes(0)) / kTelemetrySampleWireBytes;
                capacity = std::min<std::uint64_t>(limit, fit);
            }
            Batch batch;
            batch.backfill = backfill;
            while (!history.empty() && batch.samples.size() < capacity) {
                if (!batch.samples.empty()
                    && history.front().sample_seq != batch.samples.back().sample_seq + 1) {
                    break;
                }
                batch.samples.push_back(history.front());
                history.pop_front();
            }
            enqueue(batch, nowMs);
        }
    }
    pending_.clear();
}

bool TelemetryOutbox::beginNext(std::uint64_t nowMs, TypedMessage &message)
{
    accountForDrops(guard_.expireStale(nowMs));
    if (sending()) {
        return false;
    }
    if (has_silenced_) {
        removeSilenced();
    }
    if (!gaps_.empty()) {
        // 缓存溢出可能先于较早帧的排队超时。只选择未被同机早帧挡住的最早缺口，
        // 样本帧仍从公共保护器和 waiting_ 的同一个队首取出。
        std::map<std::uint32_t, std::uint64_t> firstWaiting;
        for (const auto &batch : waiting_) {
            const auto &first = batch.samples.front();
            firstWaiting.try_emplace(first.device_id, first.sample_seq);
        }
        // 有界排空中，尚未获得队列空间的旧样本也必须排在后段缺口之前。
        for (const auto &entry : pending_) {
            if (!entry.second.empty()) {
                firstWaiting.try_emplace(entry.first, entry.second.front().sample_seq);
            }
        }
        auto next = gaps_.end();
        for (auto it = gaps_.begin(); it != gaps_.end(); ++it) {
            const auto earlier = firstWaiting.find(it->device_id);
            if (earlier != firstWaiting.end() && earlier->second < it->missing_seq_from) {
                continue;
            }
            if (next == gaps_.end() || it->missing_seq_from < next->missing_seq_from) {
                next = it;
            }
        }
        if (next != gaps_.end()) {
            gap_in_flight_ = *next;
            gaps_.erase(next);
            message = {MsgType::TelemetryGapNotice, gap_in_flight_};
            remaining_ = frameOverhead + encodeTypedMessage(message).size();
            return true;
        }
    }
    if (!guard_.beginSendFront()) {
        return false;
    }
    in_flight_ = std::move(waiting_.front());
    waiting_.pop_front();
    remaining_ = sampleFrameBytes(in_flight_.samples.size());
    // 每个单机连续区间独立成组，单帧丢失不会留下等待拼接的其他分片。
    const ChunkHeader chunk {newId(), 0, 1};
    if (in_flight_.backfill) {
        message = {MsgType::BackfillBatch, BackfillBatchPayload{chunk, in_flight_.samples}};
    } else {
        message = {MsgType::TelemetryBatch, TelemetryBatchPayload{chunk, in_flight_.samples}};
    }
    return true;
}

bool TelemetryOutbox::written(std::uint64_t bytes)
{
    if (bytes == 0 || bytes > remaining_) {
        return false;
    }
    if (!in_flight_.samples.empty() && !guard_.completeInFlight(bytes)) {
        return false;
    }
    remaining_ -= bytes;
    if (!sending()) {
        in_flight_ = {};
    }
    return true;
}

void TelemetryOutbox::restore(const Batch &batch)
{
    if (batch.silenced) {
        return;
    }
    for (auto it = batch.samples.rbegin(); it != batch.samples.rend(); ++it) {
        auto &history = pending_[it->device_id];
        if (history.size() < kHistoryPerDevice) {
            history.push_front(*it);
        } else {
            addGap({batch_id_, it->device_id, it->sample_seq, it->sample_seq,
                    GapReason::QueueLimit, 1});
        }
    }
}

void TelemetryOutbox::disconnected()
{
    // TCP 半帧不能跨连接续写。先回收较新的待发帧，再按完整样本回收在途帧。
    while (!waiting_.empty()) {
        restore(waiting_.back());
        waiting_.pop_back();
    }
    if (sending()) {
        if (in_flight_.samples.empty()) {
            addGap(gap_in_flight_);
        } else {
            restore(in_flight_);
        }
    }
    remaining_ = 0;
    in_flight_ = {};
    has_silenced_ = false;
    guard_ = TelemetryQueueGuard(guard_.maxBytes(), guard_.maxQueueAgeMs());
}

} // namespace fdm::simulator
