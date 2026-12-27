#include "storage.h"

#include <algorithm>
#include <array>

namespace fdm::common::storage {
namespace {

void addSaturated(std::uint64_t &total, std::uint64_t amount)
{
    total += std::min(amount, UINT64_MAX - total);
}

bool confirmedOnline(const DeviceVisualState &point)
{
    // In particular, an online CTRL channel can prove a backfilled sample was
    // online. A stale backfill or snapshot has no such evidence yet.
    return !point.offline && !point.data_stale && point.sample.device_state != DeviceState::Offline;
}

std::uint64_t effectiveTime(const TelemetrySample &s)
{
    return s.sample_real_utc_ms != 0 ? s.sample_real_utc_ms : s.recv_real_utc_ms;
}

void accumulateTime(const DeviceVisualState &previous, const DeviceVisualState &current,
                    StatsSummary &stats)
{
    const TelemetrySample &start = previous.sample;
    const TelemetrySample &end = current.sample;
    if (!confirmedOnline(previous) || !confirmedOnline(current)
        || start.field_states.get(TelemetryFieldIndex::DeviceState) != FieldStatus::Valid) {
        return;
    }

    // Attribute [previous, current) to the previous state. Use real time only
    // when neither endpoint has a process clock. Never bridge a rollback.
    std::uint64_t delta = 0;
    if (end.process_time_ms > start.process_time_ms) {
        delta = end.process_time_ms - start.process_time_ms;
    } else if (start.process_time_ms == 0 && end.process_time_ms == 0
               && effectiveTime(start) != 0 && effectiveTime(end) > effectiveTime(start)) {
        delta = effectiveTime(end) - effectiveTime(start);
    }
    addSaturated(stats.observed_ms, delta);
    if (start.device_state == DeviceState::Printing) {
        addSaturated(stats.printing_ms, delta);
    }
}

using FaultCounts = std::array<std::uint64_t, 32>;

void countRisingEdges(const TelemetrySample &previous, const TelemetrySample &current,
                      FaultCounts &counts, StatsSummary &stats)
{
    if (previous.field_states.get(TelemetryFieldIndex::FaultMask) != FieldStatus::Valid
        || current.field_states.get(TelemetryFieldIndex::FaultMask) != FieldStatus::Valid) {
        return;
    }
    const std::uint32_t rising = current.fault_mask & ~previous.fault_mask & kValidFaultMask;
    for (std::size_t bit = 0; bit < counts.size(); ++bit) {
        if ((rising & (1u << bit)) != 0) {
            addSaturated(counts[bit], 1);
            addSaturated(stats.fault_events, 1);
        }
    }
}

void rankFaults(const FaultCounts &counts, StatsSummary &stats)
{
    for (std::size_t bit = 0; bit < counts.size(); ++bit) {
        if (counts[bit] != 0) {
            stats.top_faults.push_back({static_cast<FaultBit>(1u << bit), counts[bit]});
        }
    }
    std::sort(stats.top_faults.begin(), stats.top_faults.end(),
              [](const FaultTopItem &a, const FaultTopItem &b) {
        if (a.event_count != b.event_count) {
            return a.event_count > b.event_count;
        }
        return faultMask(a.fault) < faultMask(b.fault);
    });
    if (stats.top_faults.size() > 5) {
        stats.top_faults.resize(5);
    }
}

void scanSamples(QSqlDatabase &db, const HistoryQueryFilter &filter, StatsSummary &stats)
{
    QSqlQuery query = historyRows(db, filter);
    FaultCounts counts {};
    DeviceVisualState previous;
    bool hasPrevious = false;
    while (nextRow(query)) {
        const DeviceVisualState point = readSample(query);
        const TelemetrySample &s = point.sample;
        const bool coldStart = s.sample_seq == 0 && point.source == SampleSource::Snapshot;
        if (!coldStart && s.field_states.get(TelemetryFieldIndex::ConsumedDelta) == FieldStatus::Valid) {
            addSaturated(stats.consumed_mg, s.filament_consumed_delta_mg);
        }

        // A first observation, a sequence gap or a different device/batch has
        // no known left endpoint. A set bit there is not a proven rising edge.
        if (hasPrevious && previous.run_batch_id == point.run_batch_id
            && previous.sample.device_id == s.device_id && previous.sample.sample_seq != UINT64_MAX
            && s.sample_seq == previous.sample.sample_seq + 1) {
            accumulateTime(previous, point, stats);
            countRisingEdges(previous.sample, s, counts, stats);
        }
        // Keep unknown and offline points as boundaries. Skipping them would
        // incorrectly join separate runs of confirmed online samples.
        previous = point;
        hasPrevious = true;
    }
    rankFaults(counts, stats);
}

} // namespace

StatsSummary summarize(QSqlDatabase &db, const HistoryQueryFilter &filter)
{
    StatsSummary stats;
    // Read both tables in the same snapshot even if another connection writes.
    execute(db, "BEGIN");
    try {
        for (const TaskTerminalRecord &task : loadTasks(db, filter)) {
            if (task.state == TaskTerminalState::Completed) {
                ++stats.completed_jobs;
            } else if (task.state == TaskTerminalState::Canceled) {
                ++stats.canceled_jobs;
            }
        }
        scanSamples(db, filter, stats);
        execute(db, "COMMIT");
    } catch (...) {
        db.rollback();
        throw;
    }
    return stats;
}

} // namespace fdm::common::storage
