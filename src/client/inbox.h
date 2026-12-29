#pragma once

#include "console_contracts.h"

#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>

namespace fdm::client {

constexpr std::size_t curveCapacity = 360;

struct DeviceUpdates {
    bool sawFresh = false;
    std::deque<common::DeviceVisualState> samples;
};

struct Frame {
    common::ConsoleHealthState health;
    std::map<unsigned, DeviceUpdates> devices;
    std::vector<common::CommandDispatchRecord> commands;
};

// 03 may deliver DATA before CTRL announces the new batch. Only take() on
// the GUI thread consumes a bucket. Workers can still check its last target.
class Inbox {
public:
    void post(const common::DeviceVisualState &value);
    void post(const common::CommandDispatchRecord &value);
    void post(const common::ConsoleHealthState &value);
    Frame take();
    common::ConsoleHealthState initialSnapshot() const;
    common::ConsoleHealthState snapshot() const;
    bool currentJob(const common::BatchId &batch, unsigned device, std::uint64_t job) const;

private:
    mutable std::mutex mutex_;
    std::optional<common::ConsoleHealthState> initial_;
    common::ConsoleHealthState health_;
    std::set<common::BatchId> retired_;
    std::map<common::BatchId, std::map<unsigned, DeviceUpdates>> pending_;
    std::vector<common::CommandDispatchRecord> receipts_;
    std::map<common::BatchId, std::map<unsigned, common::DeviceVisualState>> latest_;
};

} // namespace fdm::client
