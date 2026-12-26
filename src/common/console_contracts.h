#pragma once

#include "models.h"

#include <functional>
#include <memory>

namespace fdm::common {

// Static libraries: 03 fdm_server, 04 fdm_data, 05 fdm_client, 06 fdm_extensions.
// Only 05 owns main(). Build fdm_console only with TARGET fdm_server AND
// TARGET fdm_data. CLIENT alone builds fdm_client and mock tests. No private
// 03/04/06 headers in 05. Link the optional provider only when available.
// Pass job_id/cmd_id/sample_seq as decimal strings across QML's JS Number
// boundary (2^53). SQLite INTEGER is signed: use decimal TEXT for full u64,
// with numeric ordering by length then digits, never a REAL conversion.

enum class AlarmClock { Process, Real };
enum class AlarmPhase { Active, RecoveredPhysical, InvalidatedByRuleChange,
                        BatchEndedRecoveryUnknown };
enum class SampleSource { Live, Backfill, Snapshot };
enum class TaskTerminalState { Completed, Canceled, Unknown };
enum class ArchiveStatus { Pending, Committed, Failed };

struct AlarmRule {
    std::uint64_t rule_id = 0;
    std::uint32_t rule_version = 0;
    TelemetryFieldIndex field = TelemetryFieldIndex::HotendTemperature;
    std::int32_t limit_centi_c = 26500;
    std::uint32_t duration_ms = 3000;
    std::int32_t rate_centi_c_per_s = 1500; // Positive rise, negative fall.
    std::uint32_t suppression_window_ms = 30000;
    AlarmClock clock = AlarmClock::Process;
    AlarmSeverity severity = AlarmSeverity::Warning;
};

struct AlarmRecord {
    BatchId run_batch_id {};
    std::uint64_t event_id = 0;
    std::uint32_t device_id = 0;
    std::uint64_t rule_id = 0;
    std::uint32_t rule_version = 0;
    std::uint64_t raised_utc_ms = 0;
    std::uint64_t ended_utc_ms = 0;
    AlarmPhase phase = AlarmPhase::Active;
    bool acknowledged = false;
    std::uint32_t reminder_count = 0; // Reminders never create another event.
};

struct DeviceVisualState {
    BatchId run_batch_id {};
    TelemetrySample sample;
    SampleSource source = SampleSource::Snapshot;
    bool data_stale = true;
    bool offline = true;
    std::uint32_t active_fault_mask = 0;
    std::uint32_t unacknowledged_count = 0;
    AlarmSeverity highest_unacknowledged = AlarmSeverity::Info;
    std::uint32_t effective_rule_version = 0;
};

struct TaskTerminalRecord {
    BatchId run_batch_id {};
    std::uint32_t device_id = 0;
    std::uint64_t job_id = 0;
    std::uint64_t sample_seq = 0;
    std::uint64_t cmd_id = 0;
    std::uint64_t ended_utc_ms = 0;
    TaskTerminalState state = TaskTerminalState::Unknown; // Never infer from ID changes.
};

struct CommandDispatchRecord {
    BatchId run_batch_id {};
    std::uint64_t request_id = 0;
    std::uint64_t cmd_id = 0;
    CommandExecStatus exec_status = CommandExecStatus::Unknown;
    ArchiveStatus archive_status = ArchiveStatus::Pending;
};

struct HistoryQueryFilter {
    BatchId run_batch_id {};
    std::uint32_t device_id = 0; // All devices if zero.
    std::uint64_t from_utc_ms = 0;
    std::uint64_t to_utc_ms = UINT64_MAX;
    bool filter_severity = false;
    AlarmSeverity severity = AlarmSeverity::Info;
};

struct FaultTopItem {
    FaultBit fault = FaultBit::None;
    std::uint64_t event_count = 0;
};

struct StatsSummary {
    std::uint64_t completed_jobs = 0;
    std::uint64_t canceled_jobs = 0;
    std::uint64_t consumed_mg = 0;
    std::vector<FaultTopItem> top_faults;
    std::uint64_t printing_ms = 0;
    std::uint64_t observed_ms = 0; // Leave a zero denominator undefined in the view.
    std::uint64_t fault_events = 0; // All faults, not just the top list.
};

struct PersistReceipt {
    ArchiveStatus status = ArchiveStatus::Pending;
    std::uint64_t request_id = 0;
    std::string detail;
};

class IDataReadRepository {
public:
    virtual ~IDataReadRepository() = default;
    virtual std::vector<DeviceVisualState> history(const HistoryQueryFilter &) const = 0;
    virtual std::vector<AlarmRecord> alarms(const HistoryQueryFilter &) const = 0;
    virtual std::vector<AlarmRule> rules() const = 0;
    virtual StatsSummary statistics(const HistoryQueryFilter &) const = 0;
    virtual bool exportHistory(const HistoryQueryFilter &, const std::string &path) const = 0;
};

class IDataRepository : public IDataReadRepository {
public:
    ~IDataRepository() override = default;
    virtual PersistReceipt commit(const DeviceVisualState &) = 0;
    virtual PersistReceipt commit(const AlarmRecord &) = 0;
    virtual PersistReceipt commit(const TaskTerminalRecord &) = 0;
    virtual PersistReceipt commit(const CommandDispatchRecord &) = 0;
    virtual PersistReceipt saveRule(const AlarmRule &) = 0;
    virtual void close() = 0;
};

class IConsoleController {
public:
    virtual ~IConsoleController() = default;
    virtual CommandDispatchRecord dispatch(std::uint64_t requestId,
                                          const CmdRequestPayload &) = 0;
    virtual PersistReceipt updateRule(const AlarmRule &) = 0;
    virtual PersistReceipt acknowledge(const BatchId &, std::uint64_t eventId) = 0;
    virtual bool startSimulator(const FleetInitConfig &) = 0;
    virtual void stopSimulator() = 0;
    virtual bool recoverSimulator() = 0;
    virtual void observe(std::function<void(const DeviceVisualState &)> callback) = 0;
    virtual void close() = 0;
};

class IExtensionProvider {
public:
    virtual ~IExtensionProvider() = default;
    virtual std::string report(const IDataReadRepository &,
                               const HistoryQueryFilter &) const = 0;
};

// Definitions belong to 04, 03 and 06 respectively. 05 creates and owns
// them in that order. The controller borrows the repository. Views and 06
// receive only const IDataReadRepository&. Detach observe({}) before views
// die, release 06, close/drain 03, then close 04 and destroy in reverse order.
std::unique_ptr<IDataRepository> createDataRepository(const std::string &databasePath);
std::unique_ptr<IConsoleController> createConsoleController(IDataRepository &repository);
std::unique_ptr<IExtensionProvider> createExtensionProvider();

} // namespace fdm::common
