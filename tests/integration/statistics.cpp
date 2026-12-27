#include "control.h"

#include <QFile>
#include <algorithm>
#include <map>

namespace wave {

// 冷启两种时序都只有一代通道。先从线路建立首拍、快照和 Live 全集，
// 以工艺时差独立计时，随后才读取归档。n=0 是未采样的快照，不作区间左端。
void checkColdFlow(const Controlled &c, const HistoryQueryFilter &filter)
{
    const auto &s = c.s;
    std::vector<TelemetrySample> live;
    std::uint64_t first = 0, last = 0, observed = 0, printing = 0;
    unsigned beats = 0;
    CHECK(c.wire.good && c.wire.count(fromSim, MsgType::HelloReq) == 2);
    CHECK(c.wire.count(fromSim, MsgType::FreshSnapshot) == 1);
    CHECK(!c.wire.count(fromSim, MsgType::BackfillBatch));
    const auto snap = c.wire.last(fromSim, MsgType::FreshSnapshot).body<FreshSnapshotPayload>();
    CHECK(snap.items.size() == 1 && snap.items.front().latest_sample.sample_seq == 0);
    for (const auto &p : c.wire.packets) {
        if (p.direction != fromSim) {
            continue;
        }
        CHECK(p.frame.header.run_batch_id == filter.run_batch_id);
        if (p.frame.header.msg_type == MsgType::HeartbeatBatch) {
            const auto beat = p.body<HeartbeatBatchPayload>();
            CHECK(beat.items.size() == 1 && beat.items.front().device_id == 37 && beat.items.front().alive_flag);
            if (!beats++) {
                CHECK(!beat.items.front().last_sample_seq && beat.monotonic_send_ms < 500);
                first = beat.real_send_utc_ms;
            } else {
                CHECK(beat.real_send_utc_ms >= last && beat.real_send_utc_ms - last < s.config.offline_timeout_ms);
            }
            last = beat.real_send_utc_ms;
        } else if (p.frame.header.msg_type == MsgType::TelemetryBatch) {
            const auto batch = p.body<TelemetryBatchPayload>();
            for (const auto &a : batch.samples) {
                CHECK(a.device_id == 37 && a.sample_seq == live.size() + 1);
                CHECK(a.field_states.get(TelemetryFieldIndex::DeviceState) == FieldStatus::Valid);
                CHECK(a.device_state != DeviceState::Offline);
                if (!live.empty()) {
                    const auto &left = live.back();
                    const auto dt = a.process_time_ms - left.process_time_ms;
                    CHECK(dt == 500);
                    observed += dt;
                    if (left.device_state == DeviceState::Printing) {
                        printing += dt;
                    }
                }
                live.push_back(a);
            }
        }
    }
    CHECK(beats >= 2 && first && live.size() >= 4 && first <= live.front().sample_real_utc_ms);
    CHECK(live.back().sample_real_utc_ms < last + s.config.offline_timeout_ms);
    CHECK(observed == live.back().process_time_ms - live.front().process_time_ms);
    CHECK(!s.visuals.empty() && std::none_of(s.visuals.begin(), s.visuals.end(),
                                             [](const auto &v) { return v.offline; }));
    const auto rows = s.repo->history(filter);
    const auto stats = s.repo->statistics(filter);
    CHECK(rows.size() == live.size() + 1 && rows.front().source == SampleSource::Snapshot);
    CHECK(samplesHaveSameSourceFacts(rows.front().sample, snap.items.front().latest_sample));
    for (size_t i = 0; i < live.size(); ++i) {
        const auto &row = rows[i + 1];
        CHECK(row.run_batch_id == filter.run_batch_id && samplesHaveSameSourceFacts(row.sample, live[i]));
        CHECK(row.source == SampleSource::Live && !row.offline && !row.data_stale);
    }
    CHECK(stats.observed_ms == observed && stats.printing_ms == printing);
    log("W2-B01 case=%1 beats=%2 first_n=0 callbacks=%3 offline_flashes=0 n=1,2 Live=1 offline=0 stale=0 "
        "rows=%4 live=%5 wire_observed_ms=%6 db_observed_ms=%7 missing_ms=0 wire_printing_ms=%8",
        argument("--case"), beats, s.visuals.size(), rows.size(), live.size(), observed, stats.observed_ms, printing);
}

static QByteArray csvRow(const DeviceVisualState &v)
{
    const auto &a = v.sample;
    // 本场景仅含十六进制批号和十进制数。无任务时 JobId 是空单元格，不能写成 0。
    QStringList cells {batchHex(v.run_batch_id)};
    const auto add = [&](auto number) { cells.append(QString::number(number)); };
    add(a.device_id);
    add(a.sample_seq);
    add(a.sample_real_utc_ms);
    add(a.recv_real_utc_ms);
    add(a.process_time_ms);
    add(a.global_control_version);
    add(a.device_version);
    add(a.field_states.bits);
    add(a.hotend_temperature_centi_c);
    add(a.bed_temperature_centi_c);
    add(a.heater_power_centi_pct);
    add(a.fan_speed_centi_pct);
    add(a.feed_rate_centi_mm_s);
    add(a.material_flow_mg_per_min);
    add(a.current_layer);
    add(a.total_layers);
    add(a.progress_centi_pct);
    add(a.remaining_time_s);
    add(a.filament_remaining_mg);
    add(a.filament_consumed_delta_mg);
    cells.append(a.job_id ? QString::number(a.job_id) : QString());
    add(int(a.device_state));
    add(a.fault_mask);
    add(int(v.source));
    add(int(v.data_stale));
    add(int(v.offline));
    add(v.active_fault_mask);
    add(v.unacknowledged_count);
    add(int(v.highest_unacknowledged));
    add(v.effective_rule_version);
    CHECK(cells.size() == 31);
    return cells.join(',').toUtf8() + "\r\n";
}

static void checkCsv(const QString &path, const std::vector<DeviceVisualState> &rows)
{
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    CHECK(file.read(3) == QByteArray::fromHex("efbbbf"));
    CHECK(file.readLine() ==
        "run_batch_id,device_id,sample_seq,sample_real_utc_ms,recv_real_utc_ms,process_time_ms,"
        "global_control_version,device_version,field_states,hotend_temperature_centi_c,"
        "bed_temperature_centi_c,heater_power_centi_pct,fan_speed_centi_pct,feed_rate_centi_mm_s,"
        "material_flow_mg_per_min,current_layer,total_layers,progress_centi_pct,remaining_time_s,"
        "filament_remaining_mg,filament_consumed_delta_mg,job_id,device_state,fault_mask,source,"
        "data_stale,offline,active_fault_mask,unacknowledged_count,highest_unacknowledged,"
        "effective_rule_version\r\n");
    for (const auto &row : rows) {
        CHECK(file.readLine() == csvRow(row));
    }
    CHECK(file.atEnd() && file.error() == QFile::NoError);
    log("csv rows=%1 columns=31 all_fields=equal path=%2", rows.size(), path);
}

void checkStatisticsAndCsv(Session &s, const HistoryQueryFilter &filter)
{
    const auto rows = s.repo->history(filter);
    const auto tasks = s.repo->tasks(filter);
    const auto stats = s.repo->statistics(filter);
    CHECK(rows.size() > 2 && tasks.size() == 2);
    const auto completed = std::count_if(tasks.begin(), tasks.end(), [](const auto &t) {
        return t.state == TaskTerminalState::Completed;
    });
    CHECK(completed == 1 && stats.completed_jobs == 1 && stats.canceled_jobs == 1);
    CHECK(stats.completed_jobs + stats.canceled_jobs == tasks.size());

    // 两端通信均有效才计入 500 ms 区间，按左端状态归类。用料仓差值独立核对耗材。
    std::uint64_t consumed = 0, observed = 0, printing = 0;
    std::map<std::uint32_t, int> rises;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &a = rows[i].sample;
        CHECK(rows[i].run_batch_id == filter.run_batch_id && a.device_id == 37);
        consumed += a.filament_consumed_delta_mg;
        if (!i) {
            continue;
        }
        const auto &previous = rows[i - 1];
        CHECK(a.sample_seq == previous.sample.sample_seq + 1);
        CHECK(a.process_time_ms == previous.sample.process_time_ms + 500);
        if (i > 1) {
            CHECK(!previous.offline && !previous.data_stale && !rows[i].offline && !rows[i].data_stale);
            observed += 500;
            if (previous.sample.device_state == DeviceState::Printing) {
                printing += 500;
            }
        }
        if (a.fault_mask && a.fault_mask != previous.sample.fault_mask) {
            CHECK(previous.sample.fault_mask == 0);
            ++rises[a.fault_mask];
        }
    }
    CHECK(consumed > 0 && consumed == stats.consumed_mg);
    CHECK(consumed + rows.back().sample.filament_remaining_mg == s.config.devices[0].initial_filament_mg);
    CHECK(printing && printing < observed && stats.printing_ms == printing && stats.observed_ms == observed);
    CHECK(rises.size() == 4 && stats.fault_events == 4 && stats.top_faults.size() == 4);
    size_t rank = 0;
    for (const auto &[bit, count] : rises) {
        const auto &top = stats.top_faults.at(rank++);
        CHECK(count == 1 && top.event_count == 1 && faultMask(top.fault) == bit);
    }
    log("statistics completed=1 canceled=1 consumed_mg=%1 printing_ms=%2 observed_ms=%3 "
        "fault_events=4 top=1:1,8:1,16:1,32:1", consumed, printing, observed);
    const QString path = s.directory.filePath("设备 37 采样明细.csv");
    CHECK(s.repo->exportHistory(filter, path.toStdString()));
    checkCsv(path, rows);
}

} // namespace wave
