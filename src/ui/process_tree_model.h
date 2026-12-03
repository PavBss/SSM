#pragma once

#include "core/system_snapshot.h"

#include <QAbstractItemModel>

#include <memory>
#include <vector>

namespace ssm {

class ProcessTreeModel final : public QAbstractItemModel {
public:
    explicit ProcessTreeModel(QObject* parent = nullptr);

    [[nodiscard]] QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                     int role = Qt::DisplayRole) const override;

    void setProcesses(const std::vector<ProcessSnapshot>& processes);

private:
    struct Node {
        ProcessSnapshot process;
        Node* parent = nullptr;
        std::vector<std::unique_ptr<Node>> children;
    };

    [[nodiscard]] Node* nodeAt(const QModelIndex& index) const;
    [[nodiscard]] int rowOf(const Node* node) const;
    [[nodiscard]] bool wouldCreateCycle(const Node* child, const Node* parent) const;

    std::vector<std::unique_ptr<Node>> roots_;
};

} // namespace ssm
