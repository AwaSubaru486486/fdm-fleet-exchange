#include "control.h"

#include <QDateTime>
#include <map>

namespace wave {

namespace {

enum class Coverage { Online, Offline, Unknown };

struct Interval {
    Coverage kind;
    std::uint64_t beginUtc = 0;
    std::uint64_t endUtc = 0;
};

std::uint64_t utc()
{
    return QDateTime::currentMSecsSinceEpoch();
}

void interrupt(Controlled &c, Interval &window)
{
    auto &s = c.s;
    const auto beat = c.wire.last(fromSim, MsgType::HeartbeatBatch).body<HeartbeatBatchPayload>();
    CHECK(beat.items.size() == 1 && beat.items[0].alive_flag);
    if (window.kind == Coverage::Online) {
        // 于两次采样之间续接，最后一次正常心跳已覆盖待补回的所有历史点。
        c.command("BREAK_CHANNEL data 3200");
        CHECK(QTest::qWaitFor([&] { return !s.health.data_handshake_ready; }));
        CHECK(s.health.ctrl_handshake_ready && s.health.can_dispatch_command);
    } else if (window.kind == Coverage::Offline) {
        c.command("SILENCE 37 1");
        CHECK(QTest::qWaitFor([&] { return s.visuals.back().offline; }, 7000));
        window.beginUtc = beat.real_send_utc_ms + s.config.offline_timeout_ms;
        CHECK(utc() >= window.beginUtc);
        // SILENCE 自身不排队样本。已超时后恢复采集，但保持 CTRL 断开，
        // DATA 先续接，此时采到并补回的点全在已证实的离线区间。
        c.command("BREAK_CHANNEL data 2300");
        c.command("BREAK_CHANNEL ctrl 3600");
        c.command("SILENCE 37 0");
        CHECK(QTest::qWaitFor([&] { return !s.health.ctrl_handshake_ready && !s.health.data_handshake_ready; }));
    } else {
        c.command("BREAK_CHANNEL both 3000");
        CHECK(QTest::qWaitFor([&] { return !s.health.ctrl_handshake_ready && !s.health.data_handshake_ready; }));
        s.close();
        window.beginUtc = utc();
        QTest::qWait(1800);
        CHECK(s.process.alive());
        window.endUtc = utc();
        s.start();
    }
}

void checkTime(const Controlled &c, const Interval &window, const HistoryQueryFilter &filter,
               std::uint64_t job, std::uint64_t snapshot)
{
    const auto &s = c.s;
    std::map<std::uint64_t, TelemetrySample> expected;
    std::uint64_t coveredThrough = 0;
    for (const auto &p : c.wire.packets) {
        if (p.direction != fromSim) {
            continue;
        }
        const auto &h = p.frame.header;
        CHECK(h.run_batch_id == filter.run_batch_id);
        if (h.msg_type == MsgType::HeartbeatBatch) {
            const auto beat = p.body<HeartbeatBatchPayload>();
            if (window.kind == Coverage::Online) {
                CHECK(beat.items.size() == 1 && beat.items[0].alive_flag);
                coveredThrough = beat.items.front().last_sample_seq;
            }
        }
        if (h.msg_type != MsgType::BackfillBatch) {
            continue;
        }
        const auto fill = p.body<BackfillBatchPayload>();
        for (const auto &a : fill.samples) {
            CHECK(a.device_id == 37 && a.job_id == job && a.device_state == DeviceState::Printing);
            if (a.sample_seq != snapshot) {
                CHECK(a.sample_seq < snapshot && expected.emplace(a.sample_seq, a).second);
                if (window.kind == Coverage::Online) {
                    CHECK(a.sample_seq <= coveredThrough);
                }
            }
        }
    }
    CHECK(expected.size() >= 2);
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history(filter);
    const auto stats = db->statistics(filter);
    db->close();
    std::uint64_t printing = 0, observed = 0, contributed = 0, rejected = 0;
    size_t checked = 0, inside = 0;
    bool previousOnline = false;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        const auto &a = row.sample;
        const auto it = expected.find(a.sample_seq);
        const bool backfill = it != expected.end();
        CHECK(backfill == (row.source == SampleSource::Backfill));
        if (backfill) {
            CHECK(samplesHaveSameSourceFacts(it->second, a));
            CHECK(row.offline == (window.kind == Coverage::Offline));
            CHECK(row.data_stale == (window.kind != Coverage::Online));
            ++checked;
            if (window.beginUtc <= a.sample_real_utc_ms && a.sample_real_utc_ms < window.endUtc) {
                ++inside;
            }
        }
        // 只用线路分组和预设通信状态决定补录的有效性，不从被测统计值反推。
        const bool online = backfill ? window.kind == Coverage::Online : !row.offline && !row.data_stale;
        CHECK(a.device_state != DeviceState::Offline);
        if (i) {
            const auto &left = rows[i - 1];
            const bool adjacent = left.sample.sample_seq + 1 == a.sample_seq;
            const bool touches = backfill || left.source == SampleSource::Backfill;
            if (adjacent && previousOnline && online) {
                CHECK(a.process_time_ms - left.sample.process_time_ms == 500);
                observed += 500;
                if (left.sample.device_state == DeviceState::Printing) {
                    printing += 500;
                    if (touches) {
                        contributed += 500;
                    }
                }
            } else if (adjacent && touches) {
                rejected += 500;
            }
        }
        previousOnline = online;
    }
    CHECK(checked == expected.size() && printing > 0 && observed >= printing);
    CHECK(stats.printing_ms == printing && stats.observed_ms == observed);
    if (window.kind == Coverage::Online) {
        CHECK(contributed > 0 && rejected == 0);
    } else {
        CHECK(contributed == 0 && rejected > 0 && inside > 0);
        if (window.kind == Coverage::Offline) {
            CHECK(inside == checked);
        }
    }
    const auto name = window.kind == Coverage::Online ? "online"
        : window.kind == Coverage::Offline ? "offline" : "unknown";
    log("B07 %1 backfill=%2 n=%3..%4 offline=%5 stale=%6 in_window=%7 included_ms=%8 "
        "excluded_ms=%9 printing_ms=%10 observed_ms=%11 recomputed=equal", name, checked,
        expected.begin()->first, expected.rbegin()->first, int(window.kind == Coverage::Offline),
        int(window.kind != Coverage::Online), inside, contributed, rejected, printing, observed);
}

void exercise(Coverage kind)
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto f = s.filter();
    const auto pid = s.process.pid;
    const auto job = jobId(s.execute(insertJob()));
    const auto prior = s.live([&](const auto &a) { return a.job_id == job; });
    Interval window {kind};
    interrupt(c, window);
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::BackfillBatch) > 0; }, 6000));
    const auto snap = c.wire.last(fromSim, MsgType::FreshSnapshot);
    const auto n = snap.body<FreshSnapshotPayload>().items.at(0).latest_sample.sample_seq;
    CHECK(n > prior.sample.sample_seq && c.wire.count(fromSim, MsgType::FreshSnapshot) == 2);
    if (kind == Coverage::Online) {
        CHECK(c.wire.count(fromSim, MsgType::HelloReq) == 3);
        window.beginUtc = prior.sample.sample_real_utc_ms;
        window.endUtc = snap.utc;
    } else if (kind == Coverage::Offline) {
        CHECK(s.visuals.back().offline && !s.health.ctrl_handshake_ready);
        CHECK(QTest::qWaitFor([&] { return !s.visuals.back().offline && s.health.ctrl_handshake_ready; }));
        const auto resumed = c.wire.last(fromSim, MsgType::HeartbeatBatch).body<HeartbeatBatchPayload>();
        CHECK(resumed.items.size() == 1 && resumed.items.front().alive_flag);
        window.endUtc = resumed.real_send_utc_ms;
    }
    const auto resumed = s.live([&](const auto &a) { return a.sample_seq > n + 2 && a.job_id == job; });
    CHECK(resumed.run_batch_id == f.run_batch_id && s.process.pid == pid);
    for (const auto &v : s.visuals) {
        CHECK(v.source != SampleSource::Backfill);
    }
    c.stop();
    s.close();
    checkTime(c, window, f, job, n);
}

} // namespace

void onlineTime() { exercise(Coverage::Online); }
void offlineTime() { exercise(Coverage::Offline); }
void unknownTime() { exercise(Coverage::Unknown); }

} // namespace wave
