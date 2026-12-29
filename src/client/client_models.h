#pragma once

#include "inbox.h"

#include <QAbstractListModel>
#include <QVariantMap>

namespace fdm::client {

QString batchHex(const common::BatchId &id);
QVariantMap deviceRow(const common::DeviceVisualState &state, bool seenFresh);
QVariantMap historyRow(const common::DeviceVisualState &state);
QVariantMap commandRow(const common::CommandDispatchRecord &record);
QVariantMap alarmRow(const common::AlarmRecord &record);
QVariantMap ruleRow(const common::AlarmRule &rule);

class RowModel : public QAbstractListModel {
    Q_OBJECT
public:
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return roles_; }
    Q_INVOKABLE QVariantMap get(int row) const;
    void replace(QVariantList rows);

protected:
    explicit RowModel(const QVariantMap &schema);
    QList<int> updateRow(int row, const QVariantMap &next);
    QVariantList rows_;

private:
    QHash<int, QByteArray> roles_;
};

// One selected series is visible to QML. All printers retain raw points.
class DeviceCurveModel final : public RowModel {
public:
    DeviceCurveModel();
    void clear();
    void select(unsigned id);
    void append(unsigned id, const DeviceUpdates &updates);

private:
    struct Point {
        common::TelemetrySample sample;
        bool gapBefore;
    };
    std::map<unsigned, std::deque<Point>> series_;
    unsigned selected_ = 0;
    static QVariantMap pointRow(const Point &point);
};

class FleetDeviceModel final : public RowModel {
public:
    FleetDeviceModel();
    bool apply(const Frame &frame);
    int online() const { return online_; }
    // A sequence advances only on a new beat, never on a badge or link update.
    std::uint64_t sampleRevision() const { return sampleRevision_; }
    bool projects(common::CommandType type, unsigned id, std::uint64_t detail,
                  std::uint32_t version, std::uint64_t after) const;
    DeviceCurveModel curve;

private:
    common::BatchId batch_ {};
    std::map<unsigned, int> index_;
    struct Projection {
        common::DeviceVisualState state;
        std::uint64_t revision = 0;
        // Relevant job observations survive a later Idle in the same update
        // and a delayed receipt. Consecutive observations share one entry.
        struct JobBeat { std::uint64_t job, revision; };
        std::deque<JobBeat> jobBeats;
    };
    std::map<unsigned, Projection> projected_;
    std::uint64_t sampleRevision_ = 0;
    std::set<unsigned> seenFresh_;
    int online_ = 0;
};

class CommandModel final : public RowModel {
public:
    CommandModel();
    void merge(common::CommandDispatchRecord record);

private:
    std::vector<common::CommandDispatchRecord> records_;
    using Key = std::pair<common::BatchId, std::uint64_t>;
    std::map<Key, int> byCommand_;
    std::map<Key, int> byRequest_;
};

class AlarmModel final : public RowModel {
public:
    AlarmModel() : RowModel(alarmRow({})) {}
    void refresh(const QVariantList &rows);
    QVariantMap find(const QString &batch, const QString &event) const;
};

class RuleModel final : public RowModel {
    Q_OBJECT
public:
    RuleModel() : RowModel(ruleRow({})) {}
    void setRules(const std::vector<common::AlarmRule> &rules);
    Q_INVOKABLE QVariantMap effective(const QString &ruleId, unsigned device) const;
    const common::AlarmRule *find(std::uint64_t ruleId, unsigned device) const;

private:
    std::map<std::pair<std::uint64_t, unsigned>, common::AlarmRule> rules_;
};

} // namespace fdm::client
