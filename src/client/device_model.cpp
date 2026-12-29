#include "client_models.h"

#include <algorithm>

namespace fdm::client {
using namespace common;
using Field = TelemetryFieldIndex;

QString batchHex(const BatchId &id)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(id.data()),
                                          id.size()).toHex());
}

static QVariantMap reading(const TelemetrySample &sample, Field field, QVariant value)
{
    const auto status = sample.field_states.get(field);
    const bool valid = status == FieldStatus::Valid;
    return {{"valid", valid}, {"status", int(status)}, {"value", valid ? value : QVariant("—")}};
}

static QVariantMap sampleRow(const DeviceVisualState &state)
{
    const auto &s = state.sample;
    return {
        {"batchId", batchHex(state.run_batch_id)}, {"deviceId", s.device_id},
        {"sampleSeq", QString::number(s.sample_seq)}, {"source", int(state.source)},
        {"sampleUtcMs", QString::number(s.sample_real_utc_ms)},
        {"recvUtcMs", QString::number(s.recv_real_utc_ms)},
        {"processMs", QString::number(s.process_time_ms)},
        {"deviceVersion", s.device_version}, {"globalControlVersion", s.global_control_version},
        {"fieldStates", s.field_states.bits},
        {"offline", state.offline}, {"dataStale", state.data_stale},
        {"activeFaultMask", state.active_fault_mask},
        {"unacknowledgedCount", state.unacknowledged_count},
        {"highestUnacknowledged", int(state.highest_unacknowledged)},
        {"effectiveRuleVersion", state.effective_rule_version},
        {"jobId", reading(s, Field::JobId, QString::number(s.job_id))},
        {"deviceState", reading(s, Field::DeviceState, int(s.device_state))},
        {"faultMask", reading(s, Field::FaultMask, s.fault_mask)},
        {"hotend", reading(s, Field::HotendTemperature, s.hotend_temperature_centi_c)},
        {"bed", reading(s, Field::BedTemperature, s.bed_temperature_centi_c)},
        {"heaterPower", reading(s, Field::HeaterPower, s.heater_power_centi_pct)},
        {"fanSpeed", reading(s, Field::FanSpeedCentiPct, s.fan_speed_centi_pct)},
        {"feedRate", reading(s, Field::FeedRate, s.feed_rate_centi_mm_s)},
        {"materialFlow", reading(s, Field::MaterialFlow, s.material_flow_mg_per_min)},
        {"currentLayer", reading(s, Field::CurrentLayer, s.current_layer)},
        {"totalLayers", reading(s, Field::TotalLayers, s.total_layers)},
        {"progress", reading(s, Field::Progress, s.progress_centi_pct)},
        {"remainingTime", reading(s, Field::RemainingTime, s.remaining_time_s)},
        {"remainingFilamentMg", reading(s, Field::RemainingFilament, s.filament_remaining_mg)},
        {"consumedDeltaMg", reading(s, Field::ConsumedDelta, s.filament_consumed_delta_mg)}
    };
}

QVariantMap historyRow(const DeviceVisualState &state)
{
    // An archived sequence zero is a real snapshot. A single stored row
    // cannot tell us whether a fresh beat preceded a communication gap.
    auto row = sampleRow(state);
    row.insert("coldStartSnapshot", state.sample.sample_seq == 0);
    row.insert("coverageUnknown", !state.offline && state.data_stale);
    return row;
}

QVariantMap deviceRow(const DeviceVisualState &state, bool seenFresh)
{
    QVariantMap row;
    if (state.sample.sample_seq) {
        row = sampleRow(state);
    } else {
        auto placeholder = state;
        for (int i = 0; i < int(Field::Count); ++i) {
            placeholder.sample.field_states.set(Field(i), FieldStatus::Missing);
        }
        row = sampleRow(placeholder);
    }
    QString connection = "Online";
    if (state.offline) {
        connection = "Offline";
    } else if (state.data_stale || !state.sample.sample_seq) {
        connection = seenFresh ? "DataStale" : "PendingFirstBeat";
    }
    row.insert("connection", connection);
    row.insert("hasSeenFreshSample", seenFresh);
    return row;
}

DeviceCurveModel::DeviceCurveModel() : RowModel(pointRow({})) {}

QVariantMap DeviceCurveModel::pointRow(const Point &point)
{
    const auto &s = point.sample;
    return {{"sampleSeq", QString::number(s.sample_seq)}, {"gapBefore", point.gapBefore},
            {"sampleUtcMs", QString::number(s.sample_real_utc_ms)},
            {"processMs", QString::number(s.process_time_ms)},
            {"hotend", reading(s, Field::HotendTemperature, s.hotend_temperature_centi_c)},
            {"bed", reading(s, Field::BedTemperature, s.bed_temperature_centi_c)}};
}

void DeviceCurveModel::clear()
{
    series_.clear();
    replace({});
}

void DeviceCurveModel::select(unsigned id)
{
    selected_ = id;
    QVariantList points;
    if (series_.contains(id)) {
        for (const auto &point : series_.at(id)) {
            points.append(pointRow(point));
        }
    }
    replace(std::move(points));
}

void DeviceCurveModel::append(unsigned id, const DeviceUpdates &updates)
{
    auto &points = series_[id];
    QVariantList added;
    for (const auto &state : updates.samples) {
        const auto seq = state.sample.sample_seq;
        if (!seq || (!points.empty() && seq <= points.back().sample.sample_seq)) {
            continue;
        }
        const bool gap = !points.empty() && seq - points.back().sample.sample_seq != 1;
        points.push_back({state.sample, gap});
        if (points.size() > curveCapacity) {
            points.pop_front();
        }
        if (selected_ == id) {
            added.append(pointRow(points.back()));
        }
    }
    if (added.isEmpty()) {
        return;
    }
    const int excess = rows_.size() + added.size() - int(curveCapacity);
    if (excess > 0) {
        beginRemoveRows({}, 0, excess - 1);
        rows_.remove(0, excess);
        endRemoveRows();
    }
    beginInsertRows({}, rowCount(), rowCount() + added.size() - 1);
    rows_.append(added);
    endInsertRows();
}

FleetDeviceModel::FleetDeviceModel() : RowModel(deviceRow({}, false)) {}

bool FleetDeviceModel::projects(CommandType type, unsigned id, std::uint64_t detail,
                                std::uint32_t version, std::uint64_t after) const
{
    if (!version && type == CommandType::InsertJob) {
        const auto it = projected_.find(id);
        if (!detail || it == projected_.end()) return false;
        const auto &beats = it->second.jobBeats;
        return std::any_of(beats.begin(), beats.end(), [&](const auto &beat) {
            return beat.job == detail && beat.revision > after;
        });
    }
    const bool fleet = type == CommandType::SetSpeedMultiplier;
    for (const auto &[device, projection] : projected_) {
        const auto &v = projection.state;
        const auto &s = v.sample;
        if ((!fleet && id != device) || !s.sample_seq || v.offline || v.data_stale) {
            continue;
        }
        if (version) {
            if ((fleet ? s.global_control_version : s.device_version) >= version) return true;
            continue;
        }
        // No version fence: require a strictly newer, fresh observation after
        // the receipt AND the requested effect. Speed is checked by the bridge.
        if (projection.revision <= after || v.source == SampleSource::Backfill) continue;
        const auto valid = [&](Field field) { return s.field_states.get(field) == FieldStatus::Valid; };
        switch (type) {
        case CommandType::SetSpeedMultiplier: return true;
        case CommandType::InsertJob: return false; // handled by job identity above
        case CommandType::CancelJob:
            return (valid(Field::JobId) && s.job_id != detail)
                || (valid(Field::DeviceState) && s.device_state == DeviceState::Idle);
        case CommandType::InjectFault:
        case CommandType::ClearFault:
            return valid(Field::FaultMask)
                && bool(s.fault_mask & detail) == (type == CommandType::InjectFault);
        }
    }
    return false;
}

bool FleetDeviceModel::apply(const Frame &frame)
{
    const bool changed = batch_ != frame.health.active_batch_id;
    if (changed) {
        batch_ = frame.health.active_batch_id;
        index_.clear();
        projected_.clear();
        seenFresh_.clear();
        curve.clear();
        online_ = 0;
        replace({});
    }
    bool badgesChanged = changed;
    const int previousCount = rowCount();
    QVariantList inserted;
    std::map<int, QList<int>> updatesByRow;
    for (const auto &[id, updates] : frame.devices) {
        if (updates.sawFresh) {
            seenFresh_.insert(id);
        }
        const auto &last = updates.samples.back();
        auto &projection = projected_[id];
        auto sequence = projection.state.sample.sample_seq;
        for (const auto &v : updates.samples) {
            const auto &s = v.sample;
            if (s.sample_seq <= sequence || s.device_id != id || v.run_batch_id != batch_) continue;
            sequence = s.sample_seq;
            projection.revision = !v.offline && !v.data_stale ? ++sampleRevision_ : 0;
            if (!projection.revision || v.source == SampleSource::Backfill || !s.job_id) continue;
            const auto valid = [&](Field field) { return s.field_states.get(field) == FieldStatus::Valid; };
            if (!valid(Field::JobId)) continue;
            const bool printing = valid(Field::DeviceState) && s.device_state == DeviceState::Printing;
            // Match 03's completion evidence, including a terminal fault frame.
            const bool completed = valid(Field::Progress) && s.progress_centi_pct == 10000
                && valid(Field::RemainingTime) && s.remaining_time_s == 0;
            if (!printing && !completed) continue;
            auto &beats = projection.jobBeats;
            if (!beats.empty() && beats.back().job == s.job_id) {
                beats.back().revision = projection.revision;
            } else {
                if (beats.size() == curveCapacity) beats.pop_front();
                beats.push_back({s.job_id, projection.revision});
            }
        }
        projection.state = last;
        const auto row = deviceRow(last, seenFresh_.contains(id));
        curve.append(id, updates);
        if (index_.contains(id)) {
            const int i = index_.at(id);
            const auto old = get(i);
            if (old.value("connection") == "Online") {
                --online_;
            }
            if (old.value("unacknowledgedCount") != row.value("unacknowledgedCount")
                || old.value("highestUnacknowledged") != row.value("highestUnacknowledged")) {
                badgesChanged = true;
            }
            auto roles = updateRow(i, row);
            if (!roles.isEmpty()) {
                updatesByRow.emplace(i, std::move(roles));
            }
        } else {
            index_[id] = previousCount + inserted.size();
            inserted.append(row);
            badgesChanged |= last.unacknowledged_count != 0;
        }
        if (row.value("connection") == "Online") {
            ++online_;
        }
    }
    if (!inserted.empty()) {
        beginInsertRows({}, previousCount, previousCount + inserted.size() - 1);
        rows_.append(inserted);
        endInsertRows();
    }
    for (auto it = updatesByRow.begin(); it != updatesByRow.end();) {
        const auto &roles = it->second;
        const int first = it->first;
        int last = first;
        while (++it != updatesByRow.end() && it->first == last + 1 && it->second == roles) {
            ++last;
        }
        emit dataChanged(index(first), index(last), roles);
    }
    return badgesChanged;
}

} // namespace fdm::client
