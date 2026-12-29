#include "inbox.h"

#include <stdexcept>

namespace fdm::client {
using namespace common;

void Inbox::post(const DeviceVisualState &value)
{
    std::lock_guard lock(mutex_);
    const auto &batch = value.run_batch_id;
    if (batch == BatchId{} || retired_.contains(batch) || !value.sample.device_id) {
        return;
    }
    const auto id = value.sample.device_id;
    auto &last = latest_[batch][id];
    if (value.sample.sample_seq < last.sample.sample_seq) {
        return;
    }
    last = value;
    auto &updates = pending_[batch][id];
    if (!value.offline && !value.data_stale && value.sample.sample_seq) {
        updates.sawFresh = true;
    }
    auto &queue = updates.samples;
    if (!queue.empty() && queue.back().sample.sample_seq == value.sample.sample_seq) {
        queue.back() = value; // keep the new badge even without a new curve point
        return;
    }
    if (queue.size() == curveCapacity) {
        queue.pop_front();
    }
    queue.push_back(value);
}

void Inbox::post(const CommandDispatchRecord &value)
{
    std::lock_guard lock(mutex_);
    // 03 may reconcile an older batch after the next HELLO.
    receipts_.push_back(value);
}

void Inbox::post(const ConsoleHealthState &value)
{
    // Release potentially full curve buffers only after dropping the lock.
    std::map<unsigned, DeviceUpdates> retiredFrame;
    std::map<unsigned, DeviceVisualState> retiredDevices;
    std::lock_guard lock(mutex_);
    if (!initial_) {
        initial_ = value;
    }
    if (retired_.contains(value.active_batch_id)) {
        return;
    }
    const auto &old = health_.active_batch_id;
    if (old != BatchId{} && old != value.active_batch_id) {
        retired_.insert(old);
        if (pending_.contains(old)) {
            retiredFrame = std::move(pending_.at(old));
        }
        if (latest_.contains(old)) {
            retiredDevices.swap(latest_.at(old));
        }
        pending_.erase(old);
        latest_.erase(old);
    }
    health_ = value;
}

Frame Inbox::take()
{
    std::lock_guard lock(mutex_);
    Frame frame;
    const auto it = pending_.find(health_.active_batch_id);
    if (it != pending_.end()) {
        frame.devices.swap(it->second);
        pending_.erase(it);
    }
    frame.commands.swap(receipts_);
    frame.health = health_;
    return frame;
}

ConsoleHealthState Inbox::initialSnapshot() const
{
    std::lock_guard lock(mutex_);
    if (!initial_) {
        throw std::runtime_error("未收到初始健康快照，禁止启动");
    }
    return *initial_;
}

ConsoleHealthState Inbox::snapshot() const
{
    std::lock_guard lock(mutex_);
    return health_;
}

bool Inbox::currentJob(const BatchId &batch, unsigned device, std::uint64_t job) const
{
    std::lock_guard lock(mutex_);
    const auto it = latest_.find(batch);
    if (batch != health_.active_batch_id || it == latest_.end() || !it->second.contains(device)) {
        return false;
    }
    const auto &value = it->second.at(device);
    const auto &sample = value.sample;
    return !value.offline && !value.data_stale && sample.sample_seq
        && sample.field_states.get(TelemetryFieldIndex::JobId) == FieldStatus::Valid
        && sample.job_id == job && job != 0;
}

} // namespace fdm::client
