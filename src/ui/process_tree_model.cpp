#include "process_tree_model.h"

#include <QStringList>

#include <unordered_map>

namespace ssm {
namespace {

QString formatBytes(const std::optional<std::uint64_t>& value) {
    if (!value.has_value()) {
        return QStringLiteral("N/A");
    }
    static const QStringList units{QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"), QStringLiteral("GiB"), QStringLiteral("TiB")};
    double amount = static_cast<double>(*value);
    int unit = 0;
    while (amount >= 1024.0 && unit < units.size() - 1) {
        amount /= 1024.0;
        ++unit;
    }
    return QStringLiteral("%1 %2").arg(amount, 0, 'f', unit == 0 ? 0 : 1).arg(units[unit]);
}

QVariant optionalValue(const std::optional<double>& value) {
    return value.has_value() ? QVariant(*value) : QVariant();
}

QVariant optionalValue(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? QVariant::fromValue(static_cast<qulonglong>(*value)) : QVariant();
}

} // namespace

ProcessTreeModel::ProcessTreeModel(QObject* parent) : QAbstractItemModel(parent) {}

QModelIndex ProcessTreeModel::index(int row, int column, const QModelIndex& parentIndex) const {
    if (row < 0 || column < 0 || column >= columnCount(parentIndex)) {
        return {};
    }
    Node* parentNode = nodeAt(parentIndex);
    if (parentIndex.isValid() && parentIndex.column() != 0) {
        return {};
    }
    if (parentNode == nullptr) {
        if (static_cast<std::size_t>(row) >= roots_.size()) {
            return {};
        }
        return createIndex(row, column, roots_[static_cast<std::size_t>(row)].get());
    }
    if (static_cast<std::size_t>(row) >= parentNode->children.size()) {
        return {};
    }
    return createIndex(row, column, parentNode->children[static_cast<std::size_t>(row)].get());
}

QModelIndex ProcessTreeModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return {};
    }
    Node* parentNode = nodeAt(child)->parent;
    if (parentNode == nullptr) {
        return {};
    }
    return createIndex(rowOf(parentNode), 0, parentNode);
}

int ProcessTreeModel::rowCount(const QModelIndex& parentIndex) const {
    if (parentIndex.isValid() && parentIndex.column() != 0) {
        return 0;
    }
    Node* parentNode = nodeAt(parentIndex);
    return parentNode == nullptr ? static_cast<int>(roots_.size())
                                 : static_cast<int>(parentNode->children.size());
}

int ProcessTreeModel::columnCount(const QModelIndex& parentIndex) const {
    Q_UNUSED(parentIndex);
    return 5;
}

QVariant ProcessTreeModel::data(const QModelIndex& modelIndex, int role) const {
    if (!modelIndex.isValid() || modelIndex.column() < 0 || modelIndex.column() >= columnCount()) {
        return {};
    }
    const Node* node = nodeAt(modelIndex);
    if (node == nullptr) {
        return {};
    }
    const ProcessSnapshot& process = node->process;
    const int column = modelIndex.column();
    if (role == Qt::TextAlignmentRole && column != 0 && column != 4) {
        return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (role == Qt::UserRole) {
        switch (column) {
        case 0: return process.name.toCaseFolded();
        case 1: return process.pid;
        case 2: return optionalValue(process.cpuPercent);
        case 3: return optionalValue(process.workingSetBytes);
        case 4: return process.path.toCaseFolded();
        default: return {};
        }
    }
    if (role == Qt::ToolTipRole && (column == 0 || column == 4)) {
        return process.path;
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (column) {
    case 0: return process.name;
    case 1: return process.pid;
    case 2: return process.cpuPercent.has_value()
                    ? QStringLiteral("%1%").arg(*process.cpuPercent, 0, 'f', 1) : QStringLiteral("N/A");
    case 3: return formatBytes(process.workingSetBytes);
    case 4: return process.path.isEmpty() ? QStringLiteral("N/A") : process.path;
    default: return {};
    }
}

QVariant ProcessTreeModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole || section < 0 || section >= columnCount()) {
        return {};
    }
    static const QStringList headers{
        QStringLiteral("Name"), QStringLiteral("PID"), QStringLiteral("CPU"),
        QStringLiteral("Working Set"), QStringLiteral("Path")};
    return headers[section];
}

void ProcessTreeModel::setProcesses(const std::vector<ProcessSnapshot>& processes) {
    beginResetModel();
    roots_.clear();
    std::vector<std::unique_ptr<Node>> nodes;
    nodes.reserve(processes.size());
    std::unordered_map<std::uint32_t, Node*> byPid;
    byPid.reserve(processes.size());
    for (const ProcessSnapshot& process : processes) {
        auto node = std::make_unique<Node>();
        node->process = process;
        byPid.emplace(process.pid, node.get());
        nodes.push_back(std::move(node));
    }

    for (auto& node : nodes) {
        if (!node) {
            continue;
        }
        const auto parentIt = byPid.find(node->process.parentPid);
        if (parentIt != byPid.end() && parentIt->second != node.get() &&
            !wouldCreateCycle(node.get(), parentIt->second)) {
            node->parent = parentIt->second;
            node->parent->children.push_back(std::move(node));
        } else {
            roots_.push_back(std::move(node));
        }
    }
    endResetModel();
}

ProcessTreeModel::Node* ProcessTreeModel::nodeAt(const QModelIndex& modelIndex) const {
    return modelIndex.isValid() ? static_cast<Node*>(modelIndex.internalPointer()) : nullptr;
}

int ProcessTreeModel::rowOf(const Node* node) const {
    if (node == nullptr) {
        return -1;
    }
    const auto& siblings = node->parent == nullptr ? roots_ : node->parent->children;
    for (std::size_t i = 0; i < siblings.size(); ++i) {
        if (siblings[i].get() == node) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool ProcessTreeModel::wouldCreateCycle(const Node* child, const Node* parentNode) const {
    for (const Node* current = parentNode; current != nullptr; current = current->parent) {
        if (current == child) {
            return true;
        }
    }
    return false;
}

} // namespace ssm
