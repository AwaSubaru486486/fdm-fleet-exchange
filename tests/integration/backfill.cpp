#include "control.h"

#include <QDateTime>
#include <map>
#include <tuple>

namespace wave {

namespace {

using Key = std::tuple<BatchId, std::uint32_t, std::uint64_t>;

struct First {
    TelemetrySample sample;
    SampleSource source;
    std::uint64_t earliestUtc;
};

struct Trace {
    std::map<Key, First> first;
    std::vector<TelemetryGapNoticePayload> gaps;
    size_t frames = 0, rows = 0, hot = 0, cold = 0, injected = 0, snapshots = 0, repeats = 0;

    void add(const Packet &packet, const TelemetrySample &a, SampleSource source)
    {
        const auto &h = packet.frame.header;
        const Key key {h.run_batch_id, a.device_id, a.sample_seq};
        CHECK(a.device_id == 37 && !a.recv_real_utc_ms);
        const auto [it, inserted] = first.try_emplace(key, First{a, source, packet.utc});
        if (!inserted) {
            CHECK(it->second.sample == a && source == SampleSource::Backfill);
            if (it->second.source == SampleSource::Snapshot) {
                ++snapshots;
            } else {
                CHECK(it->second.source == SampleSource::Live);
                ++repeats;
            }
        } else if (source == SampleSource::Backfill) {
            if (a.hotend_temperature_centi_c > 26500) {
                if (a.fault_mask == faultMask(FaultBit::HotendOverTemperature)) {
                    ++injected;
                }
                ++hot;
            } else {
                CHECK(a.fault_mask == 0);
                ++cold;
            }
        }
    }

    // 期望完全来自线路，数据库不参与确定范围、源、数量或冷热分组。
    void read(const Wire &wire, const BatchId &batch)
    {
        std::map<std::uint32_t, std::uint64_t> sequence;
        std::map<std::uint32_t, std::uint64_t> boundary;
        for (const auto &p : wire.packets) {
            const auto &h = p.frame.header;
            if (p.direction != fromSim || h.channel_role != ChannelRole::Data) {
                continue;
            }
            CHECK(h.run_batch_id == batch && h.channel_seq == ++sequence[h.channel_gen]);
            if (h.msg_type == MsgType::FreshSnapshot) {
                const auto items = p.body<FreshSnapshotPayload>().items;
                CHECK(items.size() == 1 && validateFreshSnapshotItem(items.front()).ok);
                boundary[h.channel_gen] = items.front().live_start_seq;
                add(p, items.front().latest_sample, SampleSource::Snapshot);
            } else if (h.msg_type == MsgType::BackfillBatch) {
                const auto fill = p.body<BackfillBatchPayload>();
                CHECK(fill.chunk.chunk_count == 1 && !fill.chunk.chunk_index && !fill.samples.empty());
                ++frames;
                rows += fill.samples.size();
                std::uint64_t next = fill.samples.front().sample_seq;
                for (const auto &a : fill.samples) {
                    CHECK(a.sample_seq == next++ && a.sample_seq < boundary.at(h.channel_gen));
                    add(p, a, SampleSource::Backfill);
                }
                log("BackfillBatch gen=%1 seq=%2 n=%3..%4 rows=%5", h.channel_gen, h.channel_seq,
                    fill.samples.front().sample_seq, fill.samples.back().sample_seq, fill.samples.size());
            } else if (h.msg_type == MsgType::TelemetryBatch) {
                const auto live = p.body<TelemetryBatchPayload>();
                for (const auto &a : live.samples) {
                    CHECK(a.sample_seq >= boundary.at(h.channel_gen));
                    add(p, a, SampleSource::Live);
                }
            } else if (h.msg_type == MsgType::TelemetryGapNotice) {
                const auto gap = p.body<TelemetryGapNoticePayload>();
                CHECK(gap.run_batch_id == batch && gap.device_id == 37);
                CHECK(gap.missing_seq_to >= gap.missing_seq_from);
                CHECK(gap.dropped_count == gap.missing_seq_to - gap.missing_seq_from + 1);
                gaps.push_back(gap);
            }
        }
        CHECK(frames > 0 && int(frames) == wire.count(fromSim, MsgType::BackfillBatch));
        CHECK(rows == hot + cold + snapshots + repeats);
    }

    void compare(const std::vector<DeviceVisualState> &actual) const
    {
        CHECK(!first.empty() && first.size() == actual.size());
        auto expected = first.begin();
        auto gap = gaps.begin();
        std::uint64_t next = 0;
        size_t hotRows = 0, coldRows = 0;
        const auto now = std::uint64_t(QDateTime::currentMSecsSinceEpoch());
        for (const auto &row : actual) {
            const auto &a = row.sample;
            const Key key {row.run_batch_id, a.device_id, a.sample_seq};
            CHECK(expected->first == key);
            const auto &fact = expected->second;
            CHECK(row.source == fact.source && samplesHaveSameSourceFacts(a, fact.sample));
            CHECK(a.recv_real_utc_ms >= fact.earliestUtc && a.recv_real_utc_ms <= now);
            if (gap != gaps.end() && next == gap->missing_seq_from) {
                next = gap->missing_seq_to + 1;
                ++gap;
            }
            CHECK(a.sample_seq == next++);
            if (row.source == SampleSource::Backfill) {
                a.hotend_temperature_centi_c > 26500 ? ++hotRows : ++coldRows;
            }
            ++expected;
        }
        CHECK(gap == gaps.end() && hotRows == hot && coldRows == cold);
    }
};

} // namespace

void verifyReplay(Controlled &c, const DeviceVisualState &original,
                  const std::vector<DeviceVisualState> &before)
{
    auto &s = c.s;
    const auto filter = s.filter();
    const auto count = c.wire.count(fromSim, MsgType::BackfillBatch);
    const auto prior = c.wire.last(fromSim, MsgType::TelemetryBatch);
    const auto seq = original.sample.sample_seq;
    c.command("REPLAY_SAMPLE 37 " + QByteArray::number(seq));
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::BackfillBatch) == count + 1; }));
    const auto replay = c.wire.last(fromSim, MsgType::BackfillBatch);
    const auto copy = replay.body<BackfillBatchPayload>().samples;
    CHECK(copy.size() == 1 && samplesHaveSameSourceFacts(copy[0], original.sample));
    const auto &h = replay.frame.header;
    CHECK(h.channel_gen == prior.frame.header.channel_gen && h.channel_seq == prior.frame.header.channel_seq + 1);
    CHECK(QTest::qWaitFor([&] { return c.wire.last(fromSim, MsgType::TelemetryBatch).ms > replay.ms; }));
    const auto next = c.wire.last(fromSim, MsgType::TelemetryBatch);
    CHECK(next.frame.header.channel_gen == h.channel_gen && next.frame.header.channel_seq == h.channel_seq + 1);
    const auto following = next.body<TelemetryBatchPayload>().samples;
    CHECK(!following.empty());
    CHECK(following.front().sample_seq == prior.body<TelemetryBatchPayload>().samples.back().sample_seq + 1);
    s.live([&](const auto &a) { return a.sample_seq >= following.back().sample_seq; });
    for (const auto &a : following) {
        const auto seen = findSample(s.visuals, a.sample_seq);
        CHECK(seen.source == SampleSource::Live && samplesHaveSameSourceFacts(a, seen.sample));
    }
    c.stop();
    s.close();
    Trace trace;
    trace.read(c.wire, filter.run_batch_id);
    CHECK(trace.gaps.empty() && trace.snapshots == 1 && trace.repeats == 1 && trace.injected && trace.cold);
    auto db = createDataRepository(s.database.toStdString());
    const auto actual = db->history({});
    trace.compare(actual);
    for (const auto &first : before) {
        const auto kept = findSample(actual, first.sample.sample_seq);
        CHECK(kept.source == first.source && kept.sample == first.sample);
    }
    CHECK(findSample(actual, seq).sample == original.sample && original.sample.recv_real_utc_ms < replay.utc);
    CHECK(db->alarms({}).empty());
    db->close();
    log("B13 frames=%1 wire_rows=%2 hot=%3 cold=%4 snapshot_overlap=1 live_replay=1 gaps=0 "
        "all_keys=%5 first_receipts=%6 replay_seq=%7 next_seq=%8 next_live_n=%9..%10 alarms=0 fault_hot=%11",
        trace.frames, trace.rows, trace.hot, trace.cold, actual.size(), before.size(),
        h.channel_seq, next.frame.header.channel_seq, following.front().sample_seq, following.back().sample_seq,
        trace.injected);
}

void overflowGap()
{
    Controlled c;
    auto &s = c.s;
    s.config.process_sample_interval_ms = 100;
    c.start();
    const auto filter = s.filter();
    const auto speed = s.execute(intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000}));
    const auto prior = c.report(speed.evidence.applied_global_control_version);
    // 10× 每秒产生 100 点。让断链跨越单机缓存的容量，要求 02 真实发出缺口。
    c.command("BREAK_CHANNEL data 3500");
    CHECK(QTest::qWaitFor([&] { return !s.health.data_handshake_ready; }));
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::TelemetryGapNotice) > 0; }, 6000));
    const auto last = c.wire.last(fromSim, MsgType::FreshSnapshot);
    const auto n = last.body<FreshSnapshotPayload>().items.at(0).latest_sample.sample_seq;
    s.live([&](const auto &a) { return a.sample_seq > n; });
    c.stop();
    s.close();
    Trace trace;
    trace.read(c.wire, filter.run_batch_id);
    CHECK(trace.gaps.size() == 1 && trace.snapshots == 1);
    const auto &gap = trace.gaps.front();
    CHECK(gap.missing_seq_from == prior.sample.sample_seq + 1 && gap.missing_seq_to < n);
    const auto notice = c.wire.last(fromSim, MsgType::TelemetryGapNotice).frame.header;
    const auto fill = c.wire.last(fromSim, MsgType::BackfillBatch);
    CHECK(notice.channel_gen == fill.frame.header.channel_gen && notice.channel_seq < fill.frame.header.channel_seq);
    CHECK(fill.body<BackfillBatchPayload>().samples.front().sample_seq == gap.missing_seq_to + 1);
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history({});
    trace.compare(rows);
    CHECK(findSample(rows, prior.sample.sample_seq).sample == prior.sample);
    CHECK(findSample(rows, n + 1).source == SampleSource::Live);
    db->close();
    log("B09 retained_before=%1 gap=%2..%3 dropped=%4 retained_after=%5..%6 next_live=%7 all_keys=%8",
        prior.sample.sample_seq, gap.missing_seq_from, gap.missing_seq_to, gap.dropped_count,
        gap.missing_seq_to + 1, n, n + 1, rows.size());
}

} // namespace wave
