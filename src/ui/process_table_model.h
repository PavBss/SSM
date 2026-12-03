#pragma once

#include "core/system_snapshot.h"

#include <QAbstractTableModel>

namespace ssm {

class ProcessTableModel final : public QAbstractTableModel {
public:
    enum Column {
        Name,
        Pid,
        ParentPid,
        Cpu,
        WorkingSet,
        PrivateBytes,
        Threads,
        Handles,
        ReadBytes,
        WriteBytes,
        Path,
        ColumnCount
    };

    explicit ProcessTableModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                     int role = Qt::DisplayRole) const override;

    void setProcesses(std::vector<ProcessSnapshot> processes);
    [[nodiscard]] const ProcessSnapshot* processAt(int row) const;

private:
    std::vector<ProcessSnapshot> processes_;
};

} // namespace ssm
