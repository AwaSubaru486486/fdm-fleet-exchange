#include "query_worker.h"

#include "client_models.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace fdm::client {
using namespace common;

QString queryName(QueryKind kind)
{
    switch (kind) {
    case QueryKind::History: return "history";
    case QueryKind::Alarms: return "alarms";
    case QueryKind::Rules: return "rules";
    case QueryKind::Commands: return "commands";
    case QueryKind::Tasks: return "tasks";
    case QueryKind::Statistics: return "statistics";
    case QueryKind::ExportHistory: return "exportHistory";
    case QueryKind::ExportAlarms: return "exportAlarmsCsv";
    case QueryKind::Extension: return "extension";
    }
    return {};
}

bool isExport(QueryKind kind)
{
    return kind == QueryKind::ExportHistory || kind == QueryKind::ExportAlarms;
}

HistoryQueryFilter boundedHistory(HistoryQueryFilter filter)
{
    if (!filter.from_utc_ms && filter.to_utc_ms == UINT64_MAX) {
        filter.to_utc_ms = QDateTime::currentMSecsSinceEpoch();
        filter.from_utc_ms = filter.to_utc_ms - 10000;
    }
    return filter;
}

static QVariantMap ratio(double numerator, double denominator)
{
    if (!denominator) {
        return {{"calculable", false}, {"display", "—"}};
    }
    const double value = numerator / denominator;
    return {{"calculable", true}, {"value", value},
            {"display", QString::number(value * 100, 'f', 1) + "%"}};
}

static QVariantMap statisticsRow(const StatsSummary &s)
{
    QVariantList faults;
    for (const auto &item : s.top_faults) {
        faults.append(QVariantMap{{"fault", faultMask(item.fault)},
                                  {"count", QString::number(item.event_count)}});
    }
    const double terminal = double(s.completed_jobs) + double(s.canceled_jobs);
    return {{"completedJobs", QString::number(s.completed_jobs)},
            {"canceledJobs", QString::number(s.canceled_jobs)},
            {"consumedMg", QString::number(s.consumed_mg)},
            {"printingMs", QString::number(s.printing_ms)},
            {"observedMs", QString::number(s.observed_ms)},
            {"faultEvents", QString::number(s.fault_events)}, {"topFaults", faults},
            {"utilization", ratio(s.printing_ms, s.observed_ms)},
            {"completion", ratio(s.completed_jobs, terminal)},
            {"completionBasis", "仅基于终态任务（完成和取消）"}};
}

QueryWorker::QueryWorker(ClientOptions options) : options_(std::move(options)) {}

void QueryWorker::begin(const IDataReadRepository &repo, const IExtensionProvider *provider,
                        const std::vector<FleetDeviceConfig> &devices)
{
    repo_ = &repo;
    provider_ = provider;
    devices_ = devices;
    start();
}

void QueryWorker::submit(QueryRequest request)
{
    std::lock_guard lock(mutex_);
    if (phase_ != Phase::Open) {
        return;
    }
    // Drop superseded reads. An accepted export has a side effect and is
    // never silently replaced by a newer filter.
    if (!isExport(request.kind)) {
        std::erase_if(queue_, [&](const auto &old) { return old.kind == request.kind; });
    }
    auto position = queue_.end();
    if (!request.background) {
        position = std::find_if(queue_.begin(), queue_.end(),
                                [](const auto &queued) { return queued.background; });
    }
    queue_.insert(position, std::move(request));
    wake_.notify_one();
}

void QueryWorker::cancelExtension()
{
    std::lock_guard lock(mutex_);
    std::erase_if(queue_, [](const auto &item) { return item.kind == QueryKind::Extension; });
    wake_.notify_one();
}

void QueryWorker::closeAdmission()
{
    std::lock_guard lock(mutex_);
    if (phase_ == Phase::Open) {
        phase_ = Phase::AwaitingDetach;
        std::erase_if(queue_, [](const auto &request) { return !isExport(request.kind); });
    }
    wake_.notify_one();
}

void QueryWorker::drainAndStop()
{
    std::lock_guard lock(mutex_);
    phase_ = Phase::Draining;
    wake_.notify_one();
}

void QueryWorker::run()
{
    using Clock = std::chrono::steady_clock;
    auto nextReport = Clock::now();
    for (;;) {
        QueryResult result;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] {
                return phase_ == Phase::Draining || (phase_ == Phase::Open && !queue_.empty());
            });
            if (phase_ == Phase::Draining && queue_.empty()) {
                return;
            }
            // Also enforce spacing at the point of execution. The GUI timer
            // alone cannot account for an earlier query blocking the queue.
            if (queue_.front().kind == QueryKind::Extension && Clock::now() < nextReport) {
                wake_.wait_until(lock, nextReport);
                continue;
            }
            result.request = std::move(queue_.front());
            queue_.pop_front();
        }
        QElapsedTimer clock;
        clock.start();
        if (result.request.kind == QueryKind::Extension) {
            auto &window = result.request.filter;
            window.to_utc_ms = QDateTime::currentMSecsSinceEpoch();
            window.from_utc_ms = window.to_utc_ms - 10000;
        }
        try {
            read(result);
        } catch (const std::exception &e) {
            result.error = QString::fromUtf8(e.what());
            if (result.error.isEmpty()) {
                result.error = "查询失败，未提供原因";
            }
        } catch (...) {
            result.error = "读取或导出时发生未知异常";
        }
        result.elapsedMs = clock.elapsed();
        if (result.request.kind == QueryKind::Extension) {
            nextReport = Clock::now() + std::chrono::seconds(result.elapsedMs > 1500 ? 10 : 2);
        }
        emit completed(result);
    }
}

void QueryWorker::read(QueryResult &result) const
{
    const auto &request = result.request;
    const auto &filter = request.filter;
    switch (request.kind) {
    case QueryKind::History: {
        // Freeze the repository order (batch, device, numeric sample sequence).
        // The graph gets its own time-sorted copy in History.qml.
        for (const auto &s : repo_->history(boundedHistory(filter))) result.rows.append(historyRow(s));
        break;
    }
    case QueryKind::Alarms:
        for (const auto &a : repo_->alarms(filter)) {
            result.rows.append(alarmRow(a));
        }
        break;
    case QueryKind::Rules:
        result.rules = repo_->rules();
        for (const auto &r : result.rules) {
            result.rows.append(ruleRow(r));
        }
        break;
    case QueryKind::Commands:
        for (const auto &c : repo_->commands(filter)) {
            result.rows.append(commandRow(c));
        }
        break;
    case QueryKind::Tasks:
        for (const auto &t : repo_->tasks(filter)) {
            result.rows.append(QVariantMap{
                {"batchId", batchHex(t.run_batch_id)}, {"deviceId", t.device_id},
                {"jobId", QString::number(t.job_id)}, {"sampleSeq", QString::number(t.sample_seq)},
                {"cmdId", QString::number(t.cmd_id)}, {"endedUtcMs", QString::number(t.ended_utc_ms)},
                {"state", int(t.state)}});
        }
        break;
    case QueryKind::Statistics: {
        const auto s = repo_->statistics(filter);
        result.details = statisticsRow(s);
        if (s.observed_ms || s.printing_ms || s.completed_jobs || s.canceled_jobs
            || s.consumed_mg || s.fault_events || !s.top_faults.empty()) {
            result.rows.append(result.details);
        }
        break;
    }
    case QueryKind::ExportHistory:
    case QueryKind::ExportAlarms:
        if (!request.frozenHistory.isEmpty()) {
            exportHistoryCsv(options_, request.frozenHistory, request.path);
            result.details = {{"path", request.path}, {"basis", "按打开对话框时的历史快照导出"},
                              {"rowCount", request.frozenHistory.size()}};
            break;
        }
        if (request.kind == QueryKind::ExportAlarms) {
            exportAlarmsCsv(options_, *repo_, filter, request.path);
        } else {
            checkExportPath(options_, request.path);
            if (!repo_->exportHistory(boundedHistory(filter), request.path.toStdString())) {
                throw std::runtime_error("遥测 CSV 导出失败，请检查文件权限和目标路径");
            }
        }
        result.details = {{"path", request.path}, {"basis", "按提交时的筛选快照重新查询"}};
        break;
    case QueryKind::Extension:
        if (!provider_ || !filter.filter_batch || filter.run_batch_id == BatchId{}) {
            throw std::runtime_error("扩展未启用或批次未就绪");
        }
        result.details = parseReport(provider_->report(*repo_, filter), filter, devices_);
        break;
    }
}

} // namespace fdm::client
