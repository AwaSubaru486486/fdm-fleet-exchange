#pragma once

#include "console_contracts.h"

#include <map>
#include <set>
#include <tuple>

namespace fdm::server {

using namespace fdm::common;

std::vector<AlarmRule> initialRules(const FleetInitConfig &config);
using RuleKey = std::pair<std::uint64_t, std::uint32_t>;
using RuleMap = std::map<RuleKey, AlarmRule>;

class AlarmBook {
public:
    void restore(const std::vector<AlarmRecord> &events);
    void select(const BatchId &batch, std::uint64_t utc);
    std::string loadRules(const std::vector<AlarmRule> &saved,
                          const std::vector<AlarmRule> &required = {});
    std::string planRules(const std::vector<AlarmRule> &expected,
                          std::vector<AlarmRule> &missing) const;
    void install(const AlarmRule &rule);
    bool prepare(AlarmRule &rule) const;
    void interrupt(std::uint32_t device);
    void sample(DeviceVisualState &state);
    void communication(DeviceVisualState &state, std::uint64_t elapsed, std::uint64_t utc);
    void summarize(DeviceVisualState &state) const;
    bool beginAck(const BatchId &batch, std::uint64_t event, AlarmRecord &record);
    void finishAck(const AlarmRecord &submitted, bool committed);
    std::vector<AlarmRecord> takeChanges();
    bool exhausted() const;

private:
    using EventKey = std::pair<BatchId, std::uint64_t>;
    using Key = std::tuple<BatchId, std::uint32_t, std::uint64_t>;
    struct Window {
        bool previous = false;
        bool timing = false;
        bool interrupted = false;
        std::uint64_t since = 0;
        std::uint64_t time = 0;
        std::int64_t value = 0;
        std::uint32_t version = 0;
        std::uint32_t confirmedVersion = 0;
    };
    struct Anchor {
        bool known = false;
        bool lost = false;
        std::uint64_t time = 0;
    };

    bool applies(const AlarmRule &rule, std::uint32_t device) const;
    void evaluate(DeviceVisualState &state, const AlarmRule &rule);
    void transition(const Key &key, const AlarmRule &rule, bool trigger, bool clear,
                    std::uint64_t time, std::uint64_t utc);
    void end(AlarmRecord &record, AlarmPhase phase, std::uint64_t utc);
    void badge(const AlarmRecord &record, bool add);

    BatchId batch_ {};
    RuleMap rules_;
    std::map<EventKey, AlarmRecord> events_;
    std::set<EventKey> acknowledging_;
    std::map<Key, std::uint64_t> active_;
    std::map<Key, Window> windows_;
    std::map<Key, Anchor> anchors_;
    std::map<BatchId, std::uint64_t> high_;
    std::map<std::uint32_t, std::array<std::uint32_t, 3>> counts_;
    std::vector<AlarmRecord> changes_;
};

} // namespace fdm::server
