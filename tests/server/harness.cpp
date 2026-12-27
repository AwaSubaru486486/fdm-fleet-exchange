#include "harness.h"

#include <QTcpServer>
#include <stdexcept>

namespace fdm::server::test {

static const PersistReceipt success {ArchiveStatus::Committed, 0, {}};
static const PersistReceipt failure {ArchiveStatus::Failed, 0, "mock write failure"};

std::vector<DeviceVisualState> Repository::history(const HistoryQueryFilter &) const
{
    if (failReadAt == 6) {
        throw std::runtime_error("mock history failure");
    }
    std::lock_guard guard(lock);
    return rows;
}

std::vector<AlarmRecord> Repository::alarms(const HistoryQueryFilter &) const
{
    if (failAlarmRead || failReadAt == 2) {
        throw std::runtime_error("mock alarm history failure");
    }
    std::lock_guard guard(lock);
    return events;
}

std::vector<AlarmRule> Repository::rules() const
{
    if (failRulesRead || failReadAt == 1) {
        throw std::runtime_error("mock read failure");
    }
    std::lock_guard guard(lock);
    return limits;
}

std::vector<CommandDispatchRecord> Repository::commands(const HistoryQueryFilter &filter) const
{
    if (failReadAt == (filter.only_pending_commands ? 3 : 4)) {
        throw std::runtime_error("mock command history failure");
    }
    std::lock_guard guard(lock);
    if (!filter.only_pending_commands) {
        ++fullReads;
        return records;
    }
    ++pendingReads;
    std::vector<CommandDispatchRecord> pending;
    for (const auto &item : records) {
        if (item.lifecycle == Life::SentPending) {
            pending.push_back(item);
        }
    }
    return pending;
}

std::vector<TaskTerminalRecord> Repository::tasks(const HistoryQueryFilter &) const
{
    if (failReadAt == 5) {
        throw std::runtime_error("mock task history failure");
    }
    std::lock_guard guard(lock);
    return jobs;
}

PersistReceipt Repository::commit(const DeviceVisualState &row)
{
    ++writes;
    const int ms = delay.exchange(0);
    if (ms) {
        QThread::msleep(ms);
    }
    std::lock_guard guard(lock);
    for (const auto &prior : rows) {
        if (prior.run_batch_id == row.run_batch_id && prior.sample.device_id == row.sample.device_id
            && prior.sample.sample_seq == row.sample.sample_seq) {
            if (samplesHaveSameSourceFacts(prior.sample, row.sample)) {
                return success;
            }
            ++conflicts;
            return {ArchiveStatus::Committed, 0, "conflict"};
        }
    }
    rows.push_back(row);
    return success;
}

PersistReceipt Repository::commit(const AlarmRecord &record)
{
    ++writes;
    if (record.acknowledged && failAck) {
        return failure;
    }
    std::lock_guard guard(lock);
    changes.push_back(record);
    for (auto &item : events) {
        if (item.run_batch_id == record.run_batch_id && item.event_id == record.event_id) {
            item = record;
            return success;
        }
    }
    events.push_back(record);
    return success;
}

PersistReceipt Repository::commit(const TaskTerminalRecord &task)
{
    ++writes;
    if (blockTask.exchange(false)) {
        writeEntered.release();
        if (!allowWrite.tryAcquire(1, 8000)) {
            return failure;
        }
    }
    std::lock_guard guard(lock);
    jobs.push_back(task);
    return success;
}

PersistReceipt Repository::commit(const CommandDispatchRecord &record)
{
    ++writes;
    if (record.archive_status == ArchiveStatus::Committed) {
        prematureSuccess = true;
    }
    const int ms = delayIntent.exchange(0);
    if (ms) {
        QThread::msleep(ms);
    }
    if (record.lifecycle == Life::SentPending ? failIntent.load() : failResult.load()) {
        return failure;
    }
    std::lock_guard guard(lock);
    for (auto &item : records) {
        if (item.run_batch_id == record.run_batch_id && item.request.cmd_id == record.request.cmd_id) {
            item = record;
            return success;
        }
    }
    records.push_back(record);
    return success;
}

PersistReceipt Repository::saveRule(const AlarmRule &rule)
{
    ++writes;
    if (blockRule.exchange(false)) {
        writeEntered.release();
        if (!allowWrite.tryAcquire(1, 8000)) {
            return failure;
        }
    }
    const int attempt = ++saves;
    if (failSave || attempt == failSaveAt) {
        return failure;
    }
    std::lock_guard guard(lock);
    for (auto &item : limits) {
        if (item.rule_id == rule.rule_id && item.device_id == rule.device_id) {
            item = rule;
            return success;
        }
    }
    limits.push_back(rule);
    return success;
}

quint16 freePort()
{
    QTcpServer probe;
    return probe.listen(QHostAddress::LocalHost, 0) ? probe.serverPort() : 0;
}

FleetInitConfig fleet()
{
    FleetInitConfig config;
    config.listen_port = freePort();
    config.devices = {{1, "一号机", "M1", "sim://1"}, {2, "B", "M2", "sim://2"}};
    return config;
}

TelemetrySample reading(std::uint64_t seq, std::uint64_t time, int hot, std::uint32_t device)
{
    TelemetrySample row;
    row.device_id = device;
    row.device_state = DeviceState::Printing;
    row.sample_seq = seq;
    row.sample_real_utc_ms = 1200000 + time;
    row.recv_real_utc_ms = 1;
    row.process_time_ms = time;
    row.hotend_temperature_centi_c = hot;
    row.filament_remaining_mg = 2000000;
    return row;
}

CmdRequestPayload insertJob(std::uint64_t placeholder)
{
    CmdRequestPayload request;
    request.device_id = 1;
    request.cmd_type = CommandType::InsertJob;
    request.params = encodeCommandParams(request.cmd_type,
        InsertJobCommandParams{placeholder, 100, 30, 200000});
    return request;
}

CmdAckPayload executed(std::uint64_t cmd, std::uint32_t version)
{
    CmdAckPayload ack;
    ack.cmd_id = cmd;
    ack.exec_status = CommandExecStatus::Executed;
    ack.applied_device_version = version;
    ack.evidence = {cmd, ack.exec_status, 123456, version, 0, DeviceState::Printing, 0, "as executed"};
    return ack;
}

bool Wire::connectTo(quint16 port, ChannelRole role, std::uint32_t gen, BatchId batch)
{
    socket.abort();
    decoder.reset();
    messages.clear();
    header = {};
    header.channel_role = role;
    header.channel_gen = gen;
    header.run_batch_id = batch;
    socket.connectToHost(QHostAddress::LocalHost, port);
    return socket.waitForConnected(1500);
}

bool Wire::send(const TypedMessage &msg, bool split)
{
    header.msg_type = msg.type;
    ++header.channel_seq;
    const auto bytes = encodeFrame(header, encodeTypedMessage(msg));
    if (bytes.size() <= 8) {
        return false;
    }
    const auto *raw = reinterpret_cast<const char *>(bytes.data());
    if (split) {
        socket.write(raw, 8);
        socket.flush();
        QTest::qWait(2);
    }
    const qint64 skip = split ? 8 : 0;
    const auto size = static_cast<qint64>(bytes.size()) - skip;
    const bool ok = socket.write(raw + skip, size) == size;
    socket.flush();
    return ok;
}

bool Wire::read(MsgType expected, int timeout)
{
    QElapsedTimer timer;
    timer.start();
    while (messages.empty() && timer.elapsed() < timeout) {
        if (!socket.bytesAvailable() && !socket.waitForReadyRead(timeout - timer.elapsed())) {
            break;
        }
        const auto bytes = socket.readAll();
        const auto *raw = reinterpret_cast<const std::uint8_t *>(bytes.constData());
        for (const auto &event : decoder.pushOnline({raw, static_cast<std::size_t>(bytes.size())})) {
            const auto &frame = event.frame;
            TypedMessage msg;
            if (event.issue.error != DecodeError::None || frame.header.run_batch_id != header.run_batch_id
                || frame.header.channel_gen != header.channel_gen
                || !decodeTypedMessage(frame.header.msg_type, frame.payload, &msg)
                || !validateFrameAndBody(frame.header, msg, header.channel_role)) {
                return false;
            }
            messages.push_back(msg);
        }
    }
    return !messages.empty() && messages.front().type == expected;
}

bool Wire::hello(BatchId token, quint64 hint)
{
    const auto pid = static_cast<std::uint64_t>(QCoreApplication::applicationPid());
    const HelloReqPayload req {header.channel_gen, pid, hint, token};
    if (!send({MsgType::HelloReq, req}, true) || !read(MsgType::HelloAck)) {
        return false;
    }
    const auto ack = std::get<HelloAckPayload>(messages.front().body);
    messages.pop_front();
    return ack.instance_token == token && ack.confirmed_gen == header.channel_gen;
}

bool Wire::beat(std::vector<std::uint32_t> ids, std::uint32_t speed, std::uint64_t last,
                std::uint64_t sent)
{
    HeartbeatBatchPayload body;
    body.real_send_utc_ms = sent;
    body.speed_multiplier_centi = speed;
    for (auto id : ids) {
        body.items.push_back({id, DeviceState::Printing, 1, last, 0, true});
    }
    return send({MsgType::HeartbeatBatch, body});
}

bool Wire::backfill(const std::vector<TelemetrySample> &rows)
{
    return send({MsgType::BackfillBatch, BackfillBatchPayload{{{9}, 0, 1}, rows}});
}

bool Wire::snapshot(std::vector<std::uint32_t> ids, std::uint64_t last, ChunkHeader chunk)
{
    FreshSnapshotPayload body;
    body.chunk = chunk;
    for (auto id : ids) {
        body.items.push_back({{id, DeviceState::Printing, 1, last, 0, true},
                              reading(last, 0, 23000, id), last + 1});
    }
    header.flags = chunk.chunk_count > 1 ? kFlagChunked : 0;
    const bool ok = send({MsgType::FreshSnapshot, body});
    header.flags = 0;
    return ok;
}

bool Wire::live(const std::vector<TelemetrySample> &rows, ChunkHeader chunk)
{
    header.flags = chunk.chunk_count > 1 ? kFlagChunked : 0;
    const bool ok = send({MsgType::TelemetryBatch, TelemetryBatchPayload{chunk, rows}});
    header.flags = 0;
    return ok;
}

Fixture::Fixture()
{
    options = parseOptions({"server", "--data-dir", directory.path(),
                            "--simulator-path", QCoreApplication::applicationFilePath()});
    options.launch = [this](const QString &, const QStringList &, qint64 *pid) {
        ++launches;
        *pid = QCoreApplication::applicationPid();
        return true;
    };
}

void Fixture::create()
{
    controller = makeController(repo, options);
    controller->observeHealth([this](const auto &health) {
        std::lock_guard guard(lock);
        healthState = health;
        ++notifications;
    });
    controller->observe([this](const auto &state) {
        std::lock_guard guard(lock);
        states[state.sample.device_id] = state;
    });
    controller->observeCommand([this](const auto &result) {
        std::lock_guard guard(lock);
        results.push_back(result);
    });
}

bool Fixture::start()
{
    create();
    return controller->startSimulator(config);
}

bool Fixture::connectBoth()
{
    return start() && ctrl.connectTo(config.listen_port, ChannelRole::Ctrl, 1) && ctrl.hello()
        && data.connectTo(config.listen_port, ChannelRole::Data, 1) && data.hello()
        && ctrl.beat() && data.snapshot();
}

ConsoleHealthState Fixture::health()
{
    std::lock_guard guard(lock);
    return healthState;
}

DeviceVisualState Fixture::view(std::uint32_t id)
{
    std::lock_guard guard(lock);
    return states[id];
}

std::vector<CommandDispatchRecord> Fixture::outcomes()
{
    std::lock_guard guard(lock);
    return results;
}

} // namespace fdm::server::test
