#include "control.h"

#include <algorithm>
#include <iterator>
#include <map>

namespace wave {

namespace {

struct Beat {
    std::uint64_t through;
    std::uint64_t sent;
    qint64 arrival;
};

struct Point {
    TelemetrySample sample;
    SampleSource source;
    bool inFill = false;
    bool offline = false;
};

using Timeline = std::map<std::uint64_t, Point>;

struct Window {
    HistoryQueryFilter filter;
    std::uint64_t job = 0;
    std::uint64_t before = 0;
    std::uint64_t overlap = 0;
    std::uint64_t firstRecv = 0;
};

std::vector<Beat> beats(const Wire &wire)
{
    std::vector<Beat> result;
    for (const auto &p : wire.packets) {
        if (p.direction != fromSim || p.frame.header.msg_type != MsgType::HeartbeatBatch) {
            continue;
        }
        const auto body = p.body<HeartbeatBatchPayload>();
        for (const auto &item : body.items) {
            if (item.device_id == 37 && item.alive_flag) {
                CHECK(body.real_send_utc_ms && (result.empty() || result.back().sent < body.real_send_utc_ms));
                CHECK(result.empty() || result.back().through <= item.last_sample_seq);
                result.push_back({item.last_sample_seq, body.real_send_utc_ms, p.ms});
            }
        }
    }
    return result;
}

// 仅用指定批次、设备的真实上行帧建表。重叠键保留最先到达的来源，两个载荷必须相同。
Timeline capture(const Wire &wire, const Window &w)
{
    Timeline points;
    const auto add = [&](const TelemetrySample &a, SampleSource source) {
        CHECK(a.device_id == 37);
        if (a.sample_real_utc_ms < w.filter.from_utc_ms || a.sample_real_utc_ms > w.filter.to_utc_ms) {
            return;
        }
        auto [it, fresh] = points.emplace(a.sample_seq, Point{a, source});
        auto &point = it->second;
        if (!fresh) {
            CHECK(a.sample_seq == w.overlap && point.source == SampleSource::Snapshot);
            CHECK(source == SampleSource::Backfill && !point.inFill);
            CHECK(samplesHaveSameSourceFacts(a, point.sample));
        }
        if (source == SampleSource::Backfill) {
            CHECK(a.job_id == w.job && a.device_state == DeviceState::Printing);
            CHECK(w.before < a.sample_seq && a.sample_seq <= w.overlap);
            point.inFill = true;
        }
    };
    for (const auto &p : wire.packets) {
        if (p.direction != fromSim) {
            continue;
        }
        const auto &h = p.frame.header;
        CHECK(h.run_batch_id == w.filter.run_batch_id);
        if (h.msg_type == MsgType::FreshSnapshot) {
            const auto snapshot = p.body<FreshSnapshotPayload>();
            CHECK(snapshot.items.size() == 1);
            add(snapshot.items.front().latest_sample, SampleSource::Snapshot);
        } else if (h.msg_type == MsgType::BackfillBatch) {
            const auto batch = p.body<BackfillBatchPayload>();
            for (const auto &a : batch.samples) {
                add(a, SampleSource::Backfill);
            }
        } else if (h.msg_type == MsgType::TelemetryBatch) {
            const auto batch = p.body<TelemetryBatchPayload>();
            for (const auto &a : batch.samples) {
                add(a, SampleSource::Live);
            }
        }
    }
    CHECK(points.at(w.overlap).source == SampleSource::Snapshot && points.at(w.overlap).inFill);
    CHECK(points.at(w.overlap - 1).inFill && points.at(w.overlap + 1).source == SampleSource::Live);
    return points;
}

struct Durations {
    std::uint64_t observed = 0, printing = 0;
    std::uint64_t included = 0, excluded = 0, overlapEdges = 0;
    unsigned filled = 0, outages = 0;
};

// 在打开复查库之前算完所有期望。缺拍只在超过超时门槛后形成离线区间，
// 复联首拍所报末序号仍须用采样 UTC 定位，不能直接视为在线。
Durations measure(Timeline &points, const std::vector<Beat> &valid, std::uint32_t timeout)
{
    Durations d;
    CHECK(valid.size() >= 3 && valid.front().through <= points.begin()->first);
    CHECK(valid.back().through >= points.rbegin()->first);
    for (size_t i = 1; i < valid.size(); ++i) {
        const auto &left = valid[i - 1];
        const auto &right = valid[i];
        if (left.sent + timeout <= right.sent) {
            ++d.outages;
            for (auto &[n, point] : points) {
                const auto t = point.sample.sample_real_utc_ms;
                if (n > left.through && n <= right.through) {
                    CHECK(t >= left.sent + timeout && t < right.sent);
                    point.offline = true;
                }
            }
        }
    }
    const Point *prev = nullptr;
    for (const auto &[n, point] : points) {
        const auto &a = point.sample;
        CHECK(a.field_states.get(TelemetryFieldIndex::DeviceState) == FieldStatus::Valid);
        CHECK(a.device_state != DeviceState::Offline);
        d.filled += point.inFill;
        if (prev && prev->sample.sample_seq + 1 == n) {
            const auto &left = prev->sample;
            CHECK(a.process_time_ms > left.process_time_ms);
            const auto dt = a.process_time_ms - left.process_time_ms;
            const bool touches = prev->inFill || point.inFill;
            if (point.source == SampleSource::Snapshot || prev->source == SampleSource::Snapshot) {
                d.overlapEdges += dt;
            }
            if (!point.offline && !prev->offline) {
                d.observed += dt;
                if (left.device_state == DeviceState::Printing) {
                    d.printing += dt;
                    d.included += touches ? dt : 0;
                }
            } else if (touches) {
                d.excluded += dt;
            }
        }
        prev = &point;
    }
    CHECK(d.filled >= 2 && d.printing > 0 && d.observed > d.printing);
    return d;
}

void verify(const Controlled &c, const Window &w, bool outage)
{
    const auto &wire = c.wire;
    const auto &s = c.s;
    const auto valid = beats(wire);
    auto points = capture(wire, w);
    const auto d = measure(points, valid, s.config.offline_timeout_ms);
    const auto &overlap = points.at(w.overlap);
    const auto cover = std::find_if(valid.begin(), valid.end(), [&](const auto &b) {
        return b.through >= w.overlap;
    });
    CHECK(cover != valid.end() && cover != valid.begin());
    const auto &prior = *std::prev(cover);
    CHECK(prior.through == w.before && d.outages == unsigned(outage));
    const auto snap = wire.last(fromSim, MsgType::FreshSnapshot);
    const auto fill = wire.last(fromSim, MsgType::BackfillBatch);
    CHECK(snap.ms <= fill.ms && prior.arrival < snap.ms);
    CHECK(d.overlapEdges == 2 * s.config.process_sample_interval_ms);
    if (outage) {
        CHECK(cover->through == w.overlap && cover->arrival < snap.ms);
        CHECK(d.excluded >= d.overlapEdges && !d.included);
    } else {
        CHECK(fill.ms < cover->arrival && w.firstRecv < cover->sent);
        CHECK(d.included >= d.overlapEdges && !d.excluded);
        CHECK(d.filled == w.overlap - w.before);
    }
    const QString label = outage ? "R2-08" : "R2-07";
    log("%1 valid_beats=%2 last_n=%3 last_utc=%4 cover_n=%5 cover_utc=%6 timeout_ms=%7 "
        "snapshot_n=%8 sample_utc=%9 recv_utc=%10 arrival_ms(beat,snap,fill,cover)=%11,%12,%13,%14",
        label, valid.size(), w.before, prior.sent, cover->through, cover->sent, s.config.offline_timeout_ms,
        w.overlap, overlap.sample.sample_real_utc_ms, w.firstRecv, prior.arrival, snap.ms, fill.ms, cover->arrival);
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history(w.filter);
    const auto stats = db->statistics(w.filter);
    db->close();
    CHECK(rows.size() == points.size());
    for (const auto &[n, point] : points) {
        const auto row = findSample(rows, n);
        CHECK(row.run_batch_id == w.filter.run_batch_id && row.source == point.source);
        CHECK(samplesHaveSameSourceFacts(row.sample, point.sample));
        CHECK(point.offline == (outage && point.inFill));
        CHECK(row.offline == point.offline && row.data_stale == point.offline);
        if (point.inFill) {
            CHECK(point.sample.sample_real_utc_ms > prior.sent && point.sample.sample_real_utc_ms < cover->sent);
            if (!outage) {
                CHECK(row.sample.recv_real_utc_ms < cover->sent);
            }
        }
        if (n == w.overlap) {
            CHECK(row.sample.recv_real_utc_ms == w.firstRecv);
        }
    }
    log("%1 rows=%2 fill_including_overlap=%3 display_online=1 archived_offline=%4 stale=%5 "
        "overlap_edges_ms=%6 fill_included_ms=%7 fill_excluded_ms=%8 "
        "wire_printing_ms=%9 wire_observed_ms=%10 db_printing_ms=%11 db_observed_ms=%12",
        label, points.size(), d.filled, int(overlap.offline), int(overlap.offline), d.overlapEdges,
        d.included, d.excluded, d.printing, d.observed, stats.printing_ms, stats.observed_ms);
    CHECK(stats.printing_ms == d.printing && stats.observed_ms == d.observed);
}

void exercise(bool outage)
{
    Controlled c;
    auto &s = c.s;
    auto &wire = c.wire;
    // 950 ms 使复联首拍落在两次采样之间，待 CTRL 确认后再放开 DATA。
    s.config.default_speed_multiplier_centi = outage ? 100 : 1000;
    s.config.process_sample_interval_ms = outage ? 950 : 500;
    c.start();
    Window w;
    w.filter = s.filter();
    const auto lastReport = [&] {
        return wire.last(fromSim, MsgType::TelemetryBatch).body<TelemetryBatchPayload>().samples.back();
    };
    s.live([&](const auto &a) { return a.process_time_ms > 10 * s.config.default_speed_multiplier_centi; });
    const auto idle = lastReport();
    CHECK(idle.device_state == DeviceState::Idle && !idle.job_id);
    w.filter.from_utc_ms = idle.sample_real_utc_ms;
    w.job = jobId(s.execute(insertJob()));
    s.live([&](const auto &a) { return a.job_id == w.job && a.device_state == DeviceState::Printing; });
    w.before = lastReport().sample_seq;
    CHECK(QTest::qWaitFor([&] {
        const auto valid = beats(wire);
        return !valid.empty() && valid.back().through == w.before;
    }));
    if (outage) {
        const auto anchor = wire.last(fromSim, MsgType::HeartbeatBatch);
        c.command("SILENCE 37 1");
        CHECK(QTest::qWaitFor([&] { return s.visuals.back().offline; }, 7000));
        c.command("BREAK_CHANNEL data 20000");
        // 新一代 CTRL 握手后立即发首拍。按线路上的 1× 单调时钟把重拨对齐到
        // 采样后约 250 ms，给随后的 DATA 握手留出余量。下方仍逐帧验证实际顺序。
        const auto beat = anchor.body<HeartbeatBatchPayload>();
        CHECK(beat.speed_multiplier_centi == 100);
        const auto now = qint64(beat.monotonic_send_ms) + wire.clock.elapsed() - anchor.ms;
        const auto interval = s.config.process_sample_interval_ms;
        const auto next = ((now + 2300 + interval - 1) / interval) * interval;
        c.command("BREAK_CHANNEL ctrl " + QByteArray::number(next + 250 - now));
        c.command("SILENCE 37 0");
        CHECK(QTest::qWaitFor([&] { return !s.health.data_handshake_ready && !s.health.ctrl_handshake_ready; }));
        CHECK(QTest::qWaitFor([&] { return s.health.ctrl_handshake_ready && !s.visuals.back().offline; }));
        CHECK(!s.health.data_handshake_ready && beats(wire).back().through > w.before);
        c.command("BREAK_CHANNEL data 30");
    } else {
        c.command("BREAK_CHANNEL data 500");
        CHECK(QTest::qWaitFor([&] { return !s.health.data_handshake_ready; }));
        CHECK(s.health.ctrl_handshake_ready && !s.visuals.back().offline);
    }
    CHECK(QTest::qWaitFor([&] {
        return wire.count(fromSim, MsgType::BackfillBatch) && s.health.data_handshake_ready
            && s.visuals.back().source == SampleSource::Snapshot && !s.visuals.back().data_stale;
    }));
    CHECK(wire.count(fromSim, MsgType::FreshSnapshot) == 2 && !s.visuals.back().offline);
    CHECK(wire.count(fromSim, MsgType::HelloReq) == (outage ? 4 : 3));
    const auto snap = wire.last(fromSim, MsgType::FreshSnapshot).body<FreshSnapshotPayload>();
    w.overlap = snap.items.at(0).latest_sample.sample_seq;
    CHECK(w.overlap > w.before && s.visuals.back().sample.sample_seq == w.overlap);
    w.firstRecv = s.visuals.back().sample.recv_real_utc_ms;
    if (!outage) {
        const auto pending = s.repo->history(w.filter);
        CHECK(std::none_of(pending.begin(), pending.end(), [&](const auto &v) {
            return v.sample.sample_seq > w.before;
        }));
        CHECK(beats(wire).back().through == w.before);
    }
    s.live([&](const auto &a) { return a.sample_seq > w.overlap + 2 && a.job_id == w.job; });
    const auto end = lastReport();
    w.filter.to_utc_ms = end.sample_real_utc_ms;
    CHECK(QTest::qWaitFor([&] { return beats(wire).back().through >= end.sample_seq; }));
    c.stop();
    s.close();
    verify(c, w, outage);
}

} // namespace

void beforeCoverage() { exercise(false); }
void snapshotAfterOutage() { exercise(true); }

} // namespace wave
