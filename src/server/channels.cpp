#include "service.h"

#include <algorithm>

namespace fdm::server {

static constexpr qint64 nsPerMs = 1'000'000;

bool Peer::send(const TypedMessage &message)
{
    if (socket->state() != QAbstractSocket::ConnectedState) {
        return false;
    }
    FrameHeader header;
    header.run_batch_id = batch;
    header.channel_role = role;
    header.channel_gen = generation;
    header.channel_seq = ++sent;
    header.msg_type = message.type;
    if (message.type == MsgType::CmdRequest) {
        header.flags = kFlagAckRequired;
    }
    const auto bytes = encodeFrame(header, encodeTypedMessage(message));
    if (bytes.empty()) {
        return false;
    }
    const auto size = static_cast<qint64>(bytes.size());
    const auto written = socket->write(reinterpret_cast<const char *>(bytes.data()), size);
    if (written > 0 && written < size) {
        socket->abort(); // A prefix cannot form a valid command. Do not append another frame.
    }
    return written == size;
}

bool Service::sendCtrl(const TypedMessage &message)
{
    return ctrl_ && sessions_.connected(ChannelRole::Ctrl) && ctrl_->send(message);
}

void Service::newPeer()
{
    while (auto *socket = listener_->nextPendingConnection()) {
        auto &peer = peers_[socket];
        peer.socket = socket;
        socket->setReadBufferSize(kCandidateMaxInFlightBytes);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            receive(peers_.at(socket));
        });
        // Defer removal until the current decoder loop has relinquished Peer.
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            if (socket->bytesAvailable()) {
                receive(peers_.at(socket));
            }
            disconnected(peers_.at(socket));
            peers_.erase(socket);
            socket->deleteLater();
        }, Qt::QueuedConnection);
        QTimer::singleShot(5000, socket, [this, socket] {
            auto it = peers_.find(socket);
            if (it != peers_.end() && !it->second.generation) {
                socket->abort();
            }
        });
        if (socket->bytesAvailable()) {
            receive(peer);
        }
    }
}

void Service::disconnected(Peer &peer)
{
    if (!peer.generation || !sessions_.markDisconnected(peer.role, peer.batch, peer.generation)) {
        return;
    }
    if (peer.role == ChannelRole::Data) {
        data_ = nullptr;
        stale();
    } else {
        ctrl_ = nullptr;
        // All tails have the same wait interval. Merge their heads by
        // deadline to restore arrival order across devices on CTRL loss.
        historyTimer_->stop();
        std::multimap<qint64, Device *> heads;
        auto enqueueHead = [&](Device &device) {
            if (!device.pendingHistory.empty()) {
                heads.emplace(device.pendingHistory.front().deadline, &device);
            }
        };
        for (auto &[id, device] : devices_) {
            enqueueHead(device);
        }
        while (!heads.empty()) {
            auto &device = *heads.begin()->second;
            heads.erase(heads.begin());
            classifyAndArchive(device, device.pendingHistory.front().original);
            device.pendingHistory.pop_front();
            enqueueHead(device);
        }
        queried_.clear();
        if (stop_.waiting() && peer.batch == stop_.batch && peer.generation == stop_.generation) {
            cancelStop();
            return;
        }
    }
    changeHealth(stop_.draining ? "等待尾部数据归档及进程退出" : "通道断开");
    drainStop();
}

static bool validDiagnostic(const ErrorNackPayload &nack)
{
    if (nack.error_code == ErrorCode::None || nack.error_code > ErrorCode::InvalidPayload) {
        return false;
    }
    return nack.error_code == ErrorCode::UnsupportedMessage
        || isMessageForRole(nack.rejected_type, ChannelRole::Ctrl)
        || isMessageForRole(nack.rejected_type, ChannelRole::Data);
}

void Service::receive(Peer &peer)
{
    const QByteArray bytes = peer.socket->readAll();
    const auto *start = reinterpret_cast<const std::uint8_t *>(bytes.constData());
    const auto events = peer.decoder.pushOnline({start, static_cast<std::size_t>(bytes.size())});
    peer.decoder.clearIssues();
    for (const auto &event : events) {
        if (event.issue.error != DecodeError::None) {
            qInfo("Rejected frame, decoder issue %u", unsigned(event.issue.error));
            if (event.disconnect || !peer.generation) {
                peer.socket->abort();
                return;
            }
            continue;
        }
        const auto &frame = event.frame;
        const auto &header = frame.header;
        const ChannelRole bound = peer.generation ? peer.role : header.channel_role;
        TypedMessage msg;
        if ((!peer.generation && header.msg_type != MsgType::HelloReq)
            || !decodeTypedMessage(header.msg_type, frame.payload, &msg)
            || !validateFrameAndBody(header, msg, bound)) {
            qInfo("Rejected frame type %u", unsigned(header.msg_type));
            if (!peer.generation) {
                peer.socket->abort();
                return;
            }
            continue;
        }
        if (msg.type == MsgType::HelloReq) {
            if (!hello(peer, header, std::get<HelloReqPayload>(msg.body))) {
                peer.socket->abort();
                return;
            }
            continue;
        }
        if (header.run_batch_id != peer.batch || header.channel_gen != peer.generation) {
            continue;
        }
        // The v1 decoder preserves raw diagnostic enums. Reject invalid
        // semantics before spending the sequence number of a valid frame.
        if (msg.type == MsgType::ErrorNack
            && !validDiagnostic(std::get<ErrorNackPayload>(msg.body))) {
            qInfo("Ignoring invalid diagnostic");
            continue;
        }
        if (msg.type == MsgType::ShutdownNotice
            && (std::get<ShutdownNoticePayload>(msg.body).reason != ShutdownReason::Normal
                || !stop_.waiting() || peer.batch != stop_.batch
                || peer.generation != stop_.generation || clock_.elapsed() >= stop_.deadline)) {
            qInfo("Ignoring invalid or unsolicited shutdown notice");
            continue;
        }
        const auto accepted = sessions_.accept(bound, peer.batch, peer.generation, header.channel_seq);
        if (!accepted.accepted) {
            continue;
        }
        if (accepted.sequenceGap && bound == ChannelRole::Data && msg.type != MsgType::ErrorNack) {
            qInfo("DATA channel sequence gap");
            for (const auto &[id, device] : devices_) {
                alarms_.interrupt(id);
            }
        }
        message(peer, msg);
    }
}

bool Service::hello(Peer &peer, const FrameHeader &header, const HelloReqPayload &req)
{
    const auto role = header.channel_role;
    const auto &batch = header.run_batch_id;
    const auto gen = header.channel_gen;
    const bool repeat = peer.generation != 0;
    const bool newBatch = batch != health.active_batch_id;
    Peer *&current = role == ChannelRole::Ctrl ? ctrl_ : data_;
    if (stop_.draining || closing_ || batch == BatchId{} || retired_.contains(batch)
        || req.instance_token == BatchId{}
        || (repeat && (&peer != current || peer.batch != batch || peer.generation != gen))
        || (newBatch && (ctrl_ || data_))
        || (!newBatch && req.instance_token != token_)
        || (!repeat && !newBatch && gen <= sessions_.currentGeneration(role))) {
        return false;
    }
    if (!process_.bind(req, batch, role, repeat)) {
        return false;
    }
    if (newBatch) {
        selectBatch(batch);
        token_ = req.instance_token;
    }
    if (!sessions_.confirmHandshake(role, batch, gen)) {
        return false;
    }
    const auto decision = sessions_.accept(role, batch, gen, header.channel_seq);
    if (!repeat && !decision.accepted) {
        return false;
    }
    if (!repeat) {
        peer.role = role;
        peer.batch = batch;
        peer.generation = gen;
        Peer *old = current;
        current = &peer;
        if (role == ChannelRole::Ctrl && stop_.waiting() && stop_.generation != gen) {
            cancelStop();
        }
        if (old) {
            old->socket->disconnectFromHost();
        }
        if (role == ChannelRole::Data) {
            snapshots_.confirmDataGeneration(batch, gen);
            samples_.confirmDataGeneration(batch, gen);
            stale();
        }
    }
    HelloAckPayload ack {gen, req.pid_clue, req.start_time_hint_utc_ms, req.instance_token};
    if (!peer.send({MsgType::HelloAck, ack})) {
        return false;
    }
    if (!repeat) {
        changeHealth("握手成功");
        if (role == ChannelRole::Ctrl) {
            reconcile();
        }
    }
    return true;
}

void Service::selectBatch(const BatchId &batch)
{
    flushHistory(true);
    if (health.active_batch_id != BatchId{}) {
        retired_.insert(health.active_batch_id);
    }
    sessions_.resetForNewBatch();
    snapshots_.resetForBatch(batch);
    samples_.resetForBatch(batch);
    health.active_batch_id = batch;
    health.speed_multiplier_centi = config_.default_speed_multiplier_centi;
    queried_.clear();
    stop_ = {};
    alarms_.select(batch, utcNow());
    saveAlarms();
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (it->first.first != batch) {
            const auto record = it->second;
            it = pending_.erase(it);
            conclude(record, nullptr);
        } else {
            ++it;
        }
    }
    devices_.clear();
    for (const auto &config : config_.devices) {
        Device &device = devices_[config.device_id];
        device.state.run_batch_id = batch;
        device.state.sample.device_id = config.device_id;
        device.lastBeat = clock_.elapsed();
        alarms_.summarize(device.state);
        publishVisual(device);
    }
}

void Service::stale()
{
    for (auto &[id, device] : devices_) {
        alarms_.interrupt(id);
        device.liveStart = 0;
        device.gaps.clear();
        if (!device.state.data_stale) {
            device.state.data_stale = true;
            publishVisual(device);
        }
    }
}

void Service::message(Peer &peer, const TypedMessage &msg)
{
    switch (msg.type) {
    case MsgType::ErrorNack:
        qInfo("Peer diagnostic ErrorNack %u", unsigned(std::get<ErrorNackPayload>(msg.body).error_code));
        break;
    case MsgType::ShutdownNotice:
        stop_.draining = true;
        stop_.deadline = clock_.elapsed() + 3000;
        process_.normalStop();
        changeHealth("停机已确认，等待尾部数据归档及进程退出");
        drainStop();
        break;
    case MsgType::HeartbeatBatch:
        heartbeat(std::get<HeartbeatBatchPayload>(msg.body));
        break;
    case MsgType::CmdAck:
        acceptAck(std::get<CmdAckPayload>(msg.body));
        break;
    case MsgType::CmdQueryResp:
        acceptQuery(std::get<CmdQueryRespPayload>(msg.body));
        break;
    case MsgType::FreshSnapshot:
        snapshot(std::get<FreshSnapshotPayload>(msg.body));
        break;
    case MsgType::TelemetryGapNotice: {
        const auto &notice = std::get<TelemetryGapNoticePayload>(msg.body);
        gap(notice.device_id, notice.missing_seq_from, notice.missing_seq_to);
        break;
    }
    case MsgType::TelemetryBatch:
    case MsgType::BackfillBatch: {
        const bool live = msg.type == MsgType::TelemetryBatch;
        const auto completed = live
            ? samples_.accept(peer.batch, peer.generation, std::get<TelemetryBatchPayload>(msg.body))
            : samples_.accept(peer.batch, peer.generation, std::get<BackfillBatchPayload>(msg.body));
        if (completed.complete) {
            for (const auto &row : completed.samples) {
                sample(row, live ? SampleSource::Live : SampleSource::Backfill);
            }
        }
        break;
    }
    default: break;
    }
}

void Service::heartbeat(const HeartbeatBatchPayload &body)
{
    if (body.speed_multiplier_centi != 100 && body.speed_multiplier_centi != 1000) {
        return;
    }
    if (health.speed_multiplier_centi != body.speed_multiplier_centi) {
        health.speed_multiplier_centi = body.speed_multiplier_centi;
        changeHealth("倍速已更新");
    }
    const std::uint64_t now = clock_.elapsed();
    for (const auto &item : body.items) {
        auto it = devices_.find(item.device_id);
        if (it == devices_.end() || !item.alive_flag) {
            continue;
        }
        auto &device = it->second;
        checkHeartbeat(device, now);
        if (!device.pendingHistory.empty()
            && clock_.nsecsElapsed() >= device.pendingHistory.front().deadline) {
            // A heartbeat dispatched ahead of an overdue timer is too late.
            flushHistory(device, false);
        }
        device.lastBeat = now;
        const bool becameOnline = !device.seenValidBeat || device.state.offline;
        device.seenValidBeat = true;
        device.timeoutReported = false;
        device.state.offline = false;
        device.coverage.beat(item.last_sample_seq, body.real_send_utc_ms);
        flushHistory(device, false);
        if (becameOnline) {
            if (rulesReady_) {
                alarms_.communication(device.state, now, utcNow());
                saveAlarms();
            }
            publishVisual(device);
        }
    }
}

void Service::classifyAndArchive(const Device &device, DeviceVisualState copy)
{
    device.coverage.classify(copy);
    archive(copy); // Never feed historical evidence back into observers or alarms.
}

bool Service::resolvePendingMatch(Device &device, const DeviceVisualState &original)
{
    // This queue is scoped to one batch and device. The first facts for a
    // sequence must reach the writer before a conflict can claim that key.
    auto &pending = device.pendingHistory;
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        const auto &sample = it->original.sample;
        if (sample.sample_seq != original.sample.sample_seq) {
            continue;
        }
        const bool duplicate = samplesHaveSameSourceFacts(sample, original.sample);
        const bool immediate = original.source == SampleSource::Live && !device.awaitingFirstBeat();
        if (duplicate && !immediate) {
            return true;
        }
        classifyAndArchive(device, it->original);
        pending.erase(it);
        if (!duplicate) {
            if (immediate) {
                archive(original);
            } else {
                classifyAndArchive(device, original);
            }
        }
        return true;
    }
    return false;
}

void Service::archiveHistory(Device &device, const DeviceVisualState &original)
{
    if (!restored_ || resolvePendingMatch(device, original)) {
        return;
    }
    const bool waitingForCoverage = ctrl_ && ctrl_->socket->state() == QAbstractSocket::ConnectedState
        && !device.state.offline && device.coverage.beyondOnlineEnd(original.sample.sample_seq);
    if (!device.awaitingFirstBeat() && !waitingForCoverage) {
        classifyAndArchive(device, original);
        return;
    }
    constexpr std::size_t maxPending = 512;
    constexpr int waitMs = 2500;
    auto &pending = device.pendingHistory;
    if (pending.size() == maxPending) {
        classifyAndArchive(device, pending.front().original);
        pending.pop_front();
    }
    // Each service owns its thread. Break clock ties even when multiple
    // devices arrive in one DATA frame, without touching the sample facts.
    static thread_local qint64 lastDeadline = 0;
    lastDeadline = std::max(lastDeadline + 1, clock_.nsecsElapsed() + waitMs * nsPerMs);
    pending.push_back({original, lastDeadline});
    if (!historyTimer_->isActive()) {
        historyTimer_->start(waitMs);
    }
}

void Service::flushHistory(Device &device, bool all)
{
    const auto now = clock_.nsecsElapsed();
    std::erase_if(device.pendingHistory, [&](const Device::PendingHistory &item) {
        if (!all && now < item.deadline && (device.awaitingFirstBeat()
            || device.coverage.beyondOnlineEnd(item.original.sample.sample_seq))) {
            return false;
        }
        classifyAndArchive(device, item.original);
        return true;
    });
}

void Service::flushHistory(bool all)
{
    historyTimer_->stop();
    qint64 next = 0;
    for (auto &[id, device] : devices_) {
        flushHistory(device, all);
        if (!device.pendingHistory.empty()) {
            const auto deadline = device.pendingHistory.front().deadline;
            next = next ? std::min(next, deadline) : deadline;
        }
    }
    if (next) {
        const auto delayMs = (next - clock_.nsecsElapsed() + nsPerMs - 1) / nsPerMs;
        historyTimer_->start(static_cast<int>(std::max<qint64>(1, delayMs)));
    }
}

void Service::snapshot(const FreshSnapshotPayload &body)
{
    const auto &batch = health.active_batch_id;
    const auto result = snapshots_.accept(batch, data_->generation, body);
    if (!result.accepted) {
        return;
    }
    if (!result.complete || !snapshots_.ready() || result.snapshot.items.size() != devices_.size()) {
        stale();
        return;
    }
    // The common reassembler already guarantees unique IDs and seq + 1.
    // Check the entire set before exposing even the first device.
    auto &numbers = numbers_[batch];
    for (const auto &item : result.snapshot.items) {
        const auto id = item.heartbeat.device_id;
        if (!devices_.contains(id) || item.live_start_seq <= numbers.lastLive[id]
            || item.live_start_seq < devices_.at(id).liveStart) {
            stale();
            return;
        }
    }
    for (const auto &item : result.snapshot.items) {
        Device &device = devices_.at(item.heartbeat.device_id);
        checkHeartbeat(device, clock_.elapsed());
        auto &state = device.state;
        const auto last = numbers.lastLive[item.heartbeat.device_id];
        if (last && item.latest_sample.sample_seq > last) {
            qInfo("Snapshot gap for device %u from %llu through %llu",
                  unsigned(item.heartbeat.device_id), static_cast<unsigned long long>(last + 1),
                  static_cast<unsigned long long>(item.latest_sample.sample_seq));
            alarms_.interrupt(item.heartbeat.device_id);
        }
        state.sample = item.latest_sample;
        state.sample.recv_real_utc_ms = utcNow();
        numbers.job = std::max(numbers.job, state.sample.job_id);
        device.liveStart = item.live_start_seq;
        state.data_stale = false;
        state.source = SampleSource::Snapshot;
        if (state.sample.field_states.get(TelemetryFieldIndex::FaultMask) == FieldStatus::Valid) {
            state.active_fault_mask = state.sample.fault_mask;
        }
        alarms_.summarize(state);
        archiveHistory(device, state);
        publishVisual(device);
    }
}

void Service::gap(std::uint32_t id, std::uint64_t from, std::uint64_t until)
{
    const auto it = devices_.find(id);
    if (it == devices_.end() || !it->second.liveStart || until < it->second.liveStart) {
        return; // Includes historical gaps below the snapshot's live boundary.
    }
    Device &device = it->second;
    auto &end = device.gaps[from];
    end = std::max(end, until);
    consumeGaps(device);
}

void Service::consumeGaps(Device &device)
{
    // A gap can be announced before older telemetry leaves the peer's queue.
    // Consume only intervals covering the next expected sequence, in order.
    while (device.liveStart && !device.gaps.empty()) {
        const auto first = device.gaps.begin();
        if (first->first > device.liveStart) {
            break;
        }
        const auto last = first->second;
        device.gaps.erase(first);
        if (last < device.liveStart) {
            continue;
        }
        const auto id = device.state.sample.device_id;
        qInfo("Telemetry gap for device %u through %llu", unsigned(id),
              static_cast<unsigned long long>(last));
        alarms_.interrupt(id);
        device.liveStart = last == UINT64_MAX ? 0 : last + 1;
    }
}

void Service::sample(TelemetrySample row, SampleSource source)
{
    auto found = devices_.find(row.device_id);
    if (found == devices_.end()) {
        return;
    }
    row.recv_real_utc_ms = utcNow();
    auto &device = found->second;
    const BatchId &batch = health.active_batch_id;
    auto &numbers = numbers_[batch];
    if (source == SampleSource::Backfill) {
        // A gap may have crossed the CTRL timeout since the last timer tick.
        // Close just the historical range here. Backfill never emits a live alert.
        if (device.seenValidBeat && !device.timeoutReported
            && static_cast<std::uint64_t>(clock_.elapsed()) - device.lastBeat >= config_.offline_timeout_ms) {
            device.coverage.timeout(config_.offline_timeout_ms);
            flushHistory(device, true);
        }
        DeviceVisualState history;
        history.run_batch_id = batch;
        history.sample = row;
        history.source = source;
        numbers.job = std::max(numbers.job, row.job_id);
        archiveHistory(device, history);
        return;
    }
    auto &state = device.state;
    if (state.data_stale || !device.liveStart || row.sample_seq < device.liveStart
        || row.process_time_ms < state.sample.process_time_ms) {
        return;
    }
    if (row.sample_seq > device.liveStart) {
        gap(row.device_id, device.liveStart, row.sample_seq - 1);
        if (!device.liveStart || row.sample_seq < device.liveStart) {
            return;
        }
    }
    checkHeartbeat(device, clock_.elapsed());
    numbers.lastLive[row.device_id] = row.sample_seq;
    numbers.job = std::max(numbers.job, row.job_id);
    device.liveStart = row.sample_seq == UINT64_MAX ? 0 : row.sample_seq + 1;
    state.sample = row;
    state.source = source;
    if (row.field_states.get(TelemetryFieldIndex::FaultMask) == FieldStatus::Valid) {
        state.active_fault_mask = row.fault_mask;
    }
    if (rulesReady_) {
        alarms_.sample(state);
        saveAlarms();
    }
    if (device.awaitingFirstBeat()) {
        archiveHistory(device, state);
    } else if (!resolvePendingMatch(device, state)) {
        if (!state.offline && device.coverage.beforeFirstBeat(state.sample)) {
            classifyAndArchive(device, state);
        } else {
            archive(state);
        }
    }
    publishVisual(device);
    consumeGaps(device);
}

} // namespace fdm::server
