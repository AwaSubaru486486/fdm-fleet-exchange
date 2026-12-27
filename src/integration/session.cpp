#include "session.h"

#include "codec.h"
#include "command_digest.h"

#include <QCoreApplication>
#include <algorithm>

namespace wave {

QString argument(const QString &name)
{
    const auto args = QCoreApplication::arguments();
    const auto pos = args.indexOf(name);
    CHECK(pos > 0 && pos + 1 < args.size());
    return args[pos + 1];
}

QString batchHex(const BatchId &batch)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(batch.data()),
                                          batch.size()).toHex());
}

void printSample(const QString &origin, const DeviceVisualState &state)
{
    const auto &a = state.sample;
    log("%1 batch=%2 device=%3 n=%4 job=%5 sampleUTC=%6 recvUTC=%7 process_ms=%8 "
        "version=%9 hot=%10 bed=%11 heater=%12 fan=%13 feed=%14 flow=%15 layer=%16/%17 "
        "progress=%18 eta_s=%19 remaining_mg=%20 delta_mg=%21 state=%22 fault=%23",
        origin, batchHex(state.run_batch_id), a.device_id, a.sample_seq, a.job_id,
        a.sample_real_utc_ms, a.recv_real_utc_ms, a.process_time_ms, a.device_version,
        a.hotend_temperature_centi_c, a.bed_temperature_centi_c, a.heater_power_centi_pct,
        a.fan_speed_centi_pct, a.feed_rate_centi_mm_s, a.material_flow_mg_per_min,
        a.current_layer, a.total_layers, a.progress_centi_pct, a.remaining_time_s,
        a.filament_remaining_mg, a.filament_consumed_delta_mg, int(a.device_state), a.fault_mask);
}

DeviceVisualState findSample(const std::vector<DeviceVisualState> &rows, std::uint64_t seq)
{
    const auto match = [seq](const DeviceVisualState &row) {
        return row.sample.device_id == 37 && row.sample.sample_seq == seq;
    };
    CHECK(std::count_if(rows.begin(), rows.end(), match) == 1);
    return *std::find_if(rows.begin(), rows.end(), match);
}

CmdRequestPayload intent(CommandType type, const CommandParams &params)
{
    CmdRequestPayload request;
    request.cmd_type = type;
    request.device_id = 37;
    if (type == CommandType::SetSpeedMultiplier) {
        request.target_scope = CommandScope::Fleet;
        request.device_id = 0;
    }
    request.params = encodeCommandParams(type, params);
    CHECK(!request.params.empty());
    return request;
}

CmdRequestPayload insertJob(std::uint32_t layers)
{
    return intent(CommandType::InsertJob, InsertJobCommandParams{1, layers, 10, 200000});
}

std::uint64_t jobId(const CommandDispatchRecord &record)
{
    CommandParams params;
    CHECK(decodeCommandParams(record.request.cmd_type, record.request.params, &params));
    const auto id = std::get<InsertJobCommandParams>(params).job_id;
    CHECK(id > 0);
    return id;
}

Session::Session()
{
    config.listen_port = argument("--port").toUShort();
    config.devices.push_back({37, "Printer 37", "FDM", "sim://printer-037"});
    CHECK(directory.isAbsolute() && validateFleetInitConfig(config).ok);
}

Session::~Session()
{
    close();
}

void Session::open()
{
    CHECK(!controller);
    sawDegradation_ = false;
    if (!repo) {
        repo = createDataRepository(database.toStdString());
    }
    controller = createConsoleController(*repo);
    health = {};
    visuals.clear();
    receipts.clear();
    // 工程补充：服务线程仅复制借来的值，三个观察队列均由测试主线程读取和修改。
    // 每次重建更换接收对象，旧队列随对象销毁，不能把上次健康态当作续接成功。
    inbox_ = std::make_unique<QObject>();
    controller->observe([this](const DeviceVisualState &value) {
        QMetaObject::invokeMethod(inbox_.get(), [this, value] { visuals.push_back(value); },
                                  Qt::QueuedConnection);
    });
    controller->observeCommand([this](const CommandDispatchRecord &value) {
        QMetaObject::invokeMethod(inbox_.get(), [this, value] { receipts.push_back(value); },
                                  Qt::QueuedConnection);
    });
    controller->observeHealth([this](const ConsoleHealthState &value) {
        QMetaObject::invokeMethod(inbox_.get(), [this, value] {
            health = value;
            if (value.storage_degraded) {
                sawDegradation_ = true;
            }
            log("health ctrl=%1 data=%2 degraded=%3 dispatch=%4 recover=%5 state=%6 detail=%7",
                int(value.ctrl_handshake_ready), int(value.data_handshake_ready),
                int(value.storage_degraded), int(value.can_dispatch_command),
                int(value.can_recover_simulator), int(value.simulator_state),
                QString::fromStdString(value.status_summary));
        }, Qt::QueuedConnection);
    });
    QCoreApplication::processEvents();
}

void Session::start(bool expectDegradation)
{
    if (!controller) {
        open();
    }
    const bool started = controller->startSimulator(config);
    QCoreApplication::processEvents();
    CHECK(started);
    waitReady(expectDegradation);
}

void Session::close()
{
    if (controller) {
        controller->observe({});
        controller->observeCommand({});
        controller->observeHealth({});
        controller->close();
        controller.reset();
        inbox_.reset();
    }
    if (repo) {
        repo->close();
        repo.reset();
    }
}

HistoryQueryFilter Session::filter() const
{
    HistoryQueryFilter f;
    f.filter_batch = true;
    f.run_batch_id = health.active_batch_id;
    f.device_id = 37;
    CHECK(f.run_batch_id != BatchId{});
    return f;
}

CommandDispatchRecord Session::send(const CmdRequestPayload &request)
{
    const auto record = controller->dispatch(++nextRequest_, request);
    log("dispatch request=%1 cmd=%2 type=%3 gen=%4 life=%5 archive=%6 detail=%7",
        record.request_id, record.request.cmd_id, int(request.cmd_type), record.issued_ctrl_gen,
        int(record.lifecycle), int(record.archive_status), QString::fromStdString(record.status_detail));
    CHECK(record.request_id == nextRequest_ && record.run_batch_id == health.active_batch_id);
    CHECK(record.request.cmd_id && record.issued_ctrl_gen && verifyCommandParamDigest(record.request));
    CHECK(record.lifecycle == CommandLifecycle::SentPending && !record.has_evidence);
    CHECK(record.archive_status == ArchiveStatus::Committed);
    return record;
}

CommandDispatchRecord Session::result(const CommandDispatchRecord &sent)
{
    const auto matches = [&](const CommandDispatchRecord &r) {
        return r.run_batch_id == sent.run_batch_id && r.request.cmd_id == sent.request.cmd_id;
    };
    CHECK(QTest::qWaitFor([&] { return std::any_of(receipts.begin(), receipts.end(), matches); }));
    const auto record = *std::find_if(receipts.begin(), receipts.end(), matches);
    const auto &e = record.evidence;
    log("receipt cmd=%1 status=%2 evidence=%3 v=%4 global=%5 detail=%6", record.request.cmd_id,
        int(record.exec_status), int(record.has_evidence), e.applied_device_version,
        e.applied_global_control_version, QString::fromStdString(e.state_summary));
    CHECK(record.request_id == sent.request_id && record.lifecycle == CommandLifecycle::Concluded);
    CHECK(record.has_evidence && record.exec_status == CommandExecStatus::Executed);
    CHECK(e.cmd_id == sent.request.cmd_id && e.exec_status == record.exec_status);
    CHECK(record.archive_status == ArchiveStatus::Committed && !health.storage_degraded);
    return record;
}

CommandDispatchRecord Session::execute(const CmdRequestPayload &request)
{
    return result(send(request));
}

DeviceVisualState Session::live(const std::function<bool(const TelemetrySample &)> &accept)
{
    CHECK(QTest::qWaitFor([&] {
        if (visuals.empty()) {
            return false;
        }
        const auto &v = visuals.back();
        return v.source == SampleSource::Live && v.run_batch_id == health.active_batch_id
            && v.sample.device_id == 37 && !v.data_stale && !v.offline && accept(v.sample);
    }, 6000));
    return visuals.back();
}

} // namespace wave
