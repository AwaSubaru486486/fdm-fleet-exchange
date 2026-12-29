#include "fakes.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSaveFile>
#include <algorithm>
#include <stdexcept>

namespace client_test {

FakeState::FakeState()
{
    AlarmRule rule;
    rule.rule_id = 1;
    rule.rule_version = 1;
    ruleTable[{1, 0}] = rule;
}

AlarmRule FakeState::storedRule(unsigned device)
{
    std::lock_guard lock(mutex);
    return ruleTable.at({1, device});
}

void FakeState::note(const QString &event, bool query)
{
    std::lock_guard lock(mutex);
    auto *current = QThread::currentThread();
    auto *&expected = query ? queryThread : actionThread;
    if (!expected) {
        expected = current;
    }
    if (current == QCoreApplication::instance()->thread() || expected != current
        || actionThread == queryThread) {
        wrongThread = true;
    }
    trace.append(event);
}

QStringList FakeState::events()
{
    std::lock_guard lock(mutex);
    return trace;
}

class Repository final : public IDataRepository {
public:
    explicit Repository(FakeState &state) : f(state) {}
    ~Repository() override { f.note("~repo"); }

    bool empty(const QString &name) const
    {
        f.note(name, true);
        if (f.mode == FakeState::Failure) {
            throw std::runtime_error("read failure / complete detail");
        }
        return f.mode == FakeState::Empty;
    }

    std::vector<DeviceVisualState> history(const HistoryQueryFilter &filter) const override
    {
        f.lastHistory = filter;
        if (f.holdHistory.exchange(false)) {
            f.readEntered.release();
            f.resumeRead.acquire();
        }
        if (empty("history")) {
            return {};
        }
        if (!f.historyData.empty()) {
            return f.historyData;
        }
        DeviceVisualState v;
        v.sample.device_id = filter.device_id;
        v.sample.sample_seq = UINT64_MAX;
        return {v};
    }

    std::vector<AlarmRecord> alarms(const HistoryQueryFilter &filter) const override
    {
        f.lastAlarms = filter;
        ++f.alarmReads;
        if (f.holdAlarms.exchange(false)) {
            f.readEntered.release();
            f.resumeRead.acquire();
        }
        if (empty("alarms")) {
            return {};
        }
        AlarmRecord a;
        a.run_batch_id = filter.run_batch_id;
        a.event_id = UINT64_MAX;
        a.device_id = filter.device_id;
        a.severity = filter.severity;
        return {a};
    }

    std::vector<AlarmRule> rules() const override
    {
        ++f.ruleReads;
        if (empty("rules")) {
            return {};
        }
        if (f.failRules) {
            throw std::runtime_error("rule readback failed");
        }
        std::vector<AlarmRule> rows;
        {
            std::lock_guard lock(f.mutex);
            for (const auto &item : f.ruleTable) {
                if (!f.omitOverrides || !item.second.device_id) {
                    rows.push_back(item.second);
                }
            }
        }
        // Hold the snapshot, not the storage lock, across a concurrent edit.
        if (f.holdRules.exchange(false)) {
            f.readEntered.release();
            f.resumeRead.acquire();
        }
        return rows;
    }

    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter &) const override
    {
        if (empty("commands")) {
            return {};
        }
        CommandDispatchRecord c;
        c.request.cmd_id = UINT64_MAX;
        return {c};
    }

    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter &) const override
    {
        if (empty("tasks")) {
            return {};
        }
        TaskTerminalRecord t;
        t.job_id = UINT64_MAX;
        return {t};
    }

    StatsSummary statistics(const HistoryQueryFilter &) const override
    {
        if (empty("statistics")) {
            return {};
        }
        StatsSummary s;
        s.observed_ms = 1;
        s.canceled_jobs = 1;
        s.consumed_mg = UINT64_MAX;
        return s;
    }

    bool exportHistory(const HistoryQueryFilter &filter, const std::string &path) const override
    {
        f.note("export", true);
        ++f.exports;
        f.lastHistory = filter;
        if (f.holdExport) {
            f.readEntered.release();
            f.resumeRead.acquire();
        }
        f.note("readDone", true);
        QSaveFile out(QString::fromStdString(path));
        const auto csv = QByteArray("device_id\n") + QByteArray::number(filter.device_id) + '\n';
        return f.mode != FakeState::Failure && out.open(QIODevice::WriteOnly)
            && out.write(csv) == csv.size() && out.commit();
    }

    PersistReceipt commit(const DeviceVisualState &) override { return {}; }
    PersistReceipt commit(const CommandDispatchRecord &) override { return {}; }
    PersistReceipt commit(const AlarmRecord &) override { return {}; }
    PersistReceipt commit(const TaskTerminalRecord &) override { return {}; }
    PersistReceipt saveRule(const AlarmRule &rule) override
    {
        std::lock_guard lock(f.mutex);
        f.ruleTable[{rule.rule_id, rule.device_id}] = rule;
        return {ArchiveStatus::Committed, 0, "saved"};
    }
    void close() override
    {
        f.note("repo.close");
        if (f.slowClose) {
            QThread::msleep(300);
        }
    }

private:
    FakeState &f;
};

class Controller final : public IConsoleController {
public:
    Controller(FakeState &state, IDataRepository &repository) : f(state), repo(repository) {}
    ~Controller() override { f.note("~controller"); }

    void observe(std::function<void(const DeviceVisualState &)> cb) override
    {
        if (!cb && f.deferDetach) {
            f.detachEntered.release();
            f.resumeDetach.acquire();
        }
        f.note(cb ? "visual+" : "visual-");
        f.visual = std::move(cb);
    }

    void observeCommand(std::function<void(const CommandDispatchRecord &)> cb) override
    {
        f.note(cb ? "command+" : "command-");
        f.command = std::move(cb);
        if (f.command && f.throwOnCommandObserver) {
            throw std::runtime_error("partial observer registration");
        }
    }

    void observeHealth(std::function<void(const ConsoleHealthState &)> cb) override
    {
        f.note(cb ? "health+" : "health-");
        f.health = std::move(cb);
        if (f.health) {
            f.health(f.initial);
            if (f.followupHealth) {
                f.health(*f.followupHealth);
            }
        }
    }

    bool startSimulator(const FleetInitConfig &config) override
    {
        f.note("start");
        f.startedPort = config.listen_port;
        ++f.starts;
        if (f.seedOverrideOnStart) {
            // 03 initializes missing rules before deciding the process result.
            auto rule = f.storedRule(0);
            rule.device_id = 37;
            rule.threshold_value = 23000;
            ++rule.rule_version;
            repo.saveRule(rule);
        }
        if (f.startResult && (f.stoppedSinceSnapshot
                              || f.initial.simulator_state == SimulatorProcessState::Stopped)) {
            ++f.newBatches;
            f.note("newBatch");
        }
        return f.startResult;
    }

    void stopSimulator() override { f.note("stop"); ++f.stops; }
    bool recoverSimulator() override
    {
        f.note("recover");
        ++f.recoveries;
        return f.recoverResult;
    }

    PersistReceipt updateRule(const AlarmRule &intent) override
    {
        f.note("edit");
        auto rule = intent;
        unsigned highest = 0;
        {
            std::lock_guard lock(f.mutex);
            for (const auto &item : f.ruleTable) {
                if (item.second.rule_id == rule.rule_id) {
                    highest = std::max(highest, item.second.rule_version);
                }
            }
        }
        if (highest == UINT32_MAX) {
            return {ArchiveStatus::Failed, 0, "version exhausted"};
        }
        rule.rule_version = highest + 1;
        auto receipt = repo.saveRule(rule);
        ++f.edits;
        return receipt;
    }

    PersistReceipt acknowledge(const BatchId &batch, std::uint64_t event) override
    {
        f.note("ack");
        f.acknowledgements.emplace_back(batch, event);
        ++f.acks;
        return {ArchiveStatus::Committed, 0, "acked"};
    }

    CommandDispatchRecord dispatch(std::uint64_t id, const CmdRequestPayload &intent) override
    {
        f.note("dispatch");
        CommandDispatchRecord sent;
        sent.run_batch_id = f.initial.active_batch_id;
        sent.request_id = id;
        sent.request = intent;
        sent.request.cmd_id = ++f.dispatches;
        sent.lifecycle = CommandLifecycle::SentPending;
        sent.archive_status = ArchiveStatus::Committed;
        auto done = sent;
        done.lifecycle = CommandLifecycle::Concluded;
        done.archive_status = ArchiveStatus::Failed;
        done.has_evidence = true;
        done.exec_status = CommandExecStatus::Executed;
        done.evidence.cmd_id = done.request.cmd_id;
        done.evidence.exec_status = done.exec_status;
        done.evidence.applied_device_version = 10;
        done.evidence.applied_global_control_version = 3;
        if (f.onReceipt) f.onReceipt(done);
        f.command(done);
        return sent;
    }

    void close() override { f.note("controller.close"); }

private:
    FakeState &f;
    IDataRepository &repo;
};

QString FakeState::validReport(const BatchId &batch)
{
    // Two observed devices, four summaries and a bounded, sparse I10 window.
    return QString(R"(
    {
      "schema_version":1,
      "batch_id_hex": "%1",
      "generated_utc_ms": "18446744073709551615",
      "capabilities": {
        "digital_twin": true,
        "zone_mapping": true,
        "heat_map": true,
        "refill_forecast": true,
        "vision_pilot": false
      },
      "window": {
        "from_utc_ms": "1000",
        "to_utc_ms": "9000",
        "sample_count": 200
      },
      "coverage": {
        "observed_devices": 2,
        "configured_devices_hint": 100,
        "unknown_devices": 98,
        "valid_telemetry_devices": 2,
        "uncalculable_reason": ""
      },
      "zones": [
        {
          "device_id": 1,
          "zone_id": "A",
          "zone_index": 0,
          "row": 1,
          "col": 1,
          "slot_in_zone": 1,
          "latest_state": 1,
          "offline": false,
          "data_stale": false,
          "active_fault_mask": 0,
          "unacknowledged_count": 0,
          "sample_count": 100
        },
        {
          "device_id": 37,
          "zone_id": "B",
          "zone_index": 1,
          "row": 3,
          "col": 2,
          "slot_in_zone": 12,
          "latest_state": 2,
          "offline": false,
          "data_stale": false,
          "active_fault_mask": 0,
          "unacknowledged_count": 0,
          "sample_count": 100
        }
      ],
      "zone_summaries": [
        {
          "zone_id": "A",
          "device_range_start": 1,
          "device_range_end": 25,
          "expected_devices": 25,
          "observed_devices": 1,
          "unknown_devices": 24,
          "printing_count": 0,
          "idle_count": 1,
          "paused_count": 0,
          "fault_count": 0,
          "offline_count": 0,
          "stale_count": 0,
          "mean_hotend_c": 25,
          "mean_hotend_deviation_c": -100,
          "mean_utilization_pct": 0,
          "mean_filament_remaining_g": 2000,
          "alarm_count": 0,
          "refill_urgent_count": 0,
          "uncalculable_reason": ""
        },
        {
          "zone_id": "B",
          "device_range_start": 26,
          "device_range_end": 50,
          "expected_devices": 25,
          "observed_devices": 1,
          "unknown_devices": 24,
          "printing_count": 1,
          "idle_count": 0,
          "paused_count": 0,
          "fault_count": 0,
          "offline_count": 0,
          "stale_count": 0,
          "mean_hotend_c": 225,
          "mean_hotend_deviation_c": 100,
          "mean_utilization_pct": 62.5,
          "mean_filament_remaining_g": 420,
          "alarm_count": 3,
          "refill_urgent_count": 1,
          "uncalculable_reason": ""
        },
        {
          "zone_id": "C",
          "device_range_start": 51,
          "device_range_end": 75,
          "expected_devices": 25,
          "observed_devices": 0,
          "unknown_devices": 25,
          "printing_count": 0,
          "idle_count": 0,
          "paused_count": 0,
          "fault_count": 0,
          "offline_count": 0,
          "stale_count": 0,
          "mean_hotend_c": null,
          "mean_hotend_deviation_c": null,
          "mean_utilization_pct": null,
          "mean_filament_remaining_g": null,
          "alarm_count": 0,
          "refill_urgent_count": 0,
          "uncalculable_reason": "当前时间窗内无遥测样本"
        },
        {
          "zone_id": "D",
          "device_range_start": 76,
          "device_range_end": 100,
          "expected_devices": 25,
          "observed_devices": 0,
          "unknown_devices": 25,
          "printing_count": 0,
          "idle_count": 0,
          "paused_count": 0,
          "fault_count": 0,
          "offline_count": 0,
          "stale_count": 0,
          "mean_hotend_c": null,
          "mean_hotend_deviation_c": null,
          "mean_utilization_pct": null,
          "mean_filament_remaining_g": null,
          "alarm_count": 0,
          "refill_urgent_count": 0,
          "uncalculable_reason": "当前时间窗内无遥测样本"
        }
      ],
      "heat_map": [
        {
          "device_id": 1,
          "zone_id": "A",
          "zone_index": 0,
          "row": 1,
          "col": 1,
          "slot_in_zone": 1,
          "latest_state": 1,
          "offline": false,
          "data_stale": false,
          "active_fault_mask": 0,
          "unacknowledged_count": 0,
          "sample_count": 100,
          "latest_sample_seq": "100",
          "latest_sample_utc_ms": "9000",
          "latest_recv_utc_ms": "9000",
          "hotend_c": 25,
          "hotend_sample_seq": "100",
          "hotend_deviation_c": -100,
          "bed_c": 24,
          "bed_sample_seq": "100",
          "filament_remaining_g": 2000,
          "filament_sample_seq": "100",
          "utilization_pct": 0,
          "utilization_uncalculable_reason": "",
          "alarm_count": 0
        },
        {
          "device_id": 37,
          "zone_id": "B",
          "zone_index": 1,
          "row": 3,
          "col": 2,
          "slot_in_zone": 12,
          "latest_state": 2,
          "offline": false,
          "data_stale": false,
          "active_fault_mask": 0,
          "unacknowledged_count": 0,
          "sample_count": 100,
          "latest_sample_seq": "100",
          "latest_sample_utc_ms": "9000",
          "latest_recv_utc_ms": "9000",
          "hotend_c": 225,
          "hotend_sample_seq": "100",
          "hotend_deviation_c": 100,
          "bed_c": 60,
          "bed_sample_seq": "100",
          "filament_remaining_g": 420,
          "filament_sample_seq": "100",
          "utilization_pct": 62.5,
          "utilization_uncalculable_reason": "",
          "alarm_count": 3
        }
      ],
      "heat_summary": {
        "fleet_median_hotend_c": 125,
        "valid_telemetry_devices": 2,
        "valid_hotend_devices": 2,
        "hotend_c": {
          "valid_devices": 2,
          "min": 25,
          "max": 225
        },
        "hotend_deviation_c": {
          "valid_devices": 2,
          "min": -100,
          "max": 100
        },
        "bed_c": {
          "valid_devices": 2,
          "min": 24,
          "max": 60
        },
        "utilization_pct": {
          "valid_devices": 2,
          "min": 0,
          "max": 62.5
        },
        "filament_remaining_g": {
          "valid_devices": 2,
          "min": 420,
          "max": 2000
        },
        "alarm_count_range": {
          "valid_devices": 2,
          "min": 0,
          "max": 3
        }
      },
      "refill_forecast": [
        {
          "device_id": 1,
          "remaining_mg": 2000000,
          "remaining_g": 2000,
          "threshold_mg": 500000,
          "threshold_g": 500,
          "threshold_rule_id": "5",
          "threshold_rule_version": 1,
          "threshold_source": "fleet_default",
          "rate_source": null,
          "consumption_rate_g_per_process_h": null,
          "eta_calculable": false,
          "eta_to_threshold_process_s": null,
          "eta_to_empty_process_s": null,
          "short_for_current_job": false,
          "status": "uncalculable",
          "uncalculable_reason": "设备未在打印，不能按历史消耗外推"
        },
        {
          "device_id": 37,
          "remaining_mg": 420000,
          "remaining_g": 420,
          "threshold_mg": 500000,
          "threshold_g": 500,
          "threshold_rule_id": "5",
          "threshold_rule_version": 1,
          "threshold_source": "fleet_default",
          "rate_source": "measured_consumption",
          "consumption_rate_g_per_process_h": 210,
          "eta_calculable": true,
          "eta_to_threshold_process_s": 0,
          "eta_to_empty_process_s": 7200,
          "short_for_current_job": true,
          "status": "below_threshold",
          "uncalculable_reason": ""
        }
      ],
      "vision": {
        "enabled": false,
        "status": "not_enabled",
        "reason": "视觉异常识别试点未启用"
      }
    }
    )").arg(batchHex(batch));
}

class Extension final : public IExtensionProvider {
public:
    explicit Extension(FakeState &state) : f(state) {}
    ~Extension() override { f.note("~extension"); }
    std::string report(const IDataReadRepository &, const HistoryQueryFilter &filter) const override
    {
        f.note("report", true);
        f.lastReport = filter;
        ++f.reports;
        QThread::msleep(f.reportDelay);
        if (f.mode == FakeState::Failure) {
            throw std::runtime_error("provider exception");
        }
        // Move only the fixture timestamps, not malformed windows under test.
        auto report = f.reportJson;
        return report.replace("\"1000\"", "\"" + QString::number(filter.from_utc_ms) + "\"")
                     .replace("\"9000\"", "\"" + QString::number(filter.to_utc_ms) + "\"").toStdString();
    }

private:
    FakeState &f;
};

Factories FakeState::factories()
{
    Factories factories;
    factories.repository = [this](const std::string &path) {
        note("repo");
        if (slowRepository) {
            creatingRepository.release();
            QThread::msleep(150);
        }
        database = QString::fromStdString(path);
        return std::make_unique<Repository>(*this);
    };
    factories.controller = [this](IDataRepository &repo) {
        note("controller");
        return std::make_unique<Controller>(*this, repo);
    };
    if (withExtension) {
        factories.extension = [this] {
            note("extension");
            return std::make_unique<Extension>(*this);
        };
    }
    return factories;
}

Session::Session()
{
    options.directory = dir.filePath("data");
    options.instance = "client-unit";
}

void Session::begin()
{
    ui = std::make_unique<ConsoleBridge>(options, fake.factories());
    QObject::connect(ui.get(), &ConsoleBridge::initialized, ui.get(), [this] { initialized = true; });
    QObject::connect(ui.get(), &ConsoleBridge::closed, ui.get(), [this] { closed = true; });
    ui->begin();
}

void Session::finish()
{
    if (ui && !closed) {
        QEventLoop loop;
        QObject::connect(ui.get(), &ConsoleBridge::closed, &loop, &QEventLoop::quit);
        ui->requestExit();
        fake.resumeRead.release();
        fake.resumeDetach.release();
        if (!closed) {
            loop.exec();
        }
    }
}

Session::~Session()
{
    finish();
}

QVariantMap Session::result(const QString &name) const
{
    return ui->results().value(name).toMap();
}

} // namespace client_test
