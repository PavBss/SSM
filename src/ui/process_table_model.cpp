#include "process_table_model.h"

#include <QStringList>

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

QString formatPercent(const std::optional<double>& value) {
    return value.has_value() ? QStringLiteral("%1%").arg(*value, 0, 'f', 1) : QStringLiteral("N/A");
}

QVariant optionalValue(const std::optional<double>& value) {
    return value.has_value() ? QVariant(*value) : QVariant();
}

QVariant optionalValue(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? QVariant::fromValue(static_cast<qulonglong>(*value)) : QVariant();
}

QVariant optionalValue(const std::optional<std::uint32_t>& value) {
    return value.has_value() ? QVariant(*value) : QVariant();
}

} // namespace

ProcessTableModel::ProcessTableModel(QObject* parent) : QAbstractTableModel(parent) {}

int ProcessTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(processes_.size());
}

int ProcessTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant ProcessTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount() ||
        index.column() < 0 || index.column() >= ColumnCount) {
        return {};
    }
    const ProcessSnapshot& process = processes_[static_cast<std::size_t>(index.row())];
    const int column = index.column();

    if (role == Qt::TextAlignmentRole && column != Name && column != Path) {
        return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (role == Qt::UserRole) {
        switch (column) {
        case Name: return process.name.toCaseFolded();
        case Pid: return process.pid;
        case ParentPid: return process.parentPid;
        case Cpu: return optionalValue(process.cpuPercent);
        case WorkingSet: return optionalValue(process.workingSetBytes);
        case PrivateBytes: return optionalValue(process.privateBytes);
        case Threads: return optionalValue(process.threadCount);
        case Handles: return optionalValue(process.handleCount);
        case ReadBytes: return optionalValue(process.readBytes);
        case WriteBytes: return optionalValue(process.writeBytes);
        case Path: return process.path.toCaseFolded();
        default: return {};
        }
    }
    if (role == Qt::ToolTipRole && (column == Name || column == Path)) {
        return process.path;
    }
    if (role != Qt::DisplayRole) {
        return {};
    }

    switch (column) {
    case Name: return process.name;
    case Pid: return process.pid;
    case ParentPid: return process.parentPid;
    case Cpu: return formatPercent(process.cpuPercent);
    case WorkingSet: return formatBytes(process.workingSetBytes);
    case PrivateBytes: return formatBytes(process.privateBytes);
    case Threads: return optionalValue(process.threadCount).isValid()
                            ? optionalValue(process.threadCount).toString() : QStringLiteral("N/A");
    case Handles: return optionalValue(process.handleCount).isValid()
                            ? optionalValue(process.handleCount).toString() : QStringLiteral("N/A");
    case ReadBytes: return formatBytes(process.readBytes);
    case WriteBytes: return formatBytes(process.writeBytes);
    case Path: return process.path.isEmpty() ? QStringLiteral("N/A") : process.path;
    default: return {};
    }
}

QVariant ProcessTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole || section < 0 || section >= ColumnCount) {
        return {};
    }
    static const QStringList headers{
        QStringLiteral("Name"), QStringLiteral("PID"), QStringLiteral("PPID"), QStringLiteral("CPU"),
        QStringLiteral("Working Set"), QStringLiteral("Private Bytes"), QStringLiteral("Threads"),
        QStringLiteral("Handles"), QStringLiteral("Read"), QStringLiteral("Written"), QStringLiteral("Path")};
    return headers[section];
}

void ProcessTableModel::setProcesses(std::vector<ProcessSnapshot> processes) {
    beginResetModel();
    processes_ = std::move(processes);
    endResetModel();
}

const ProcessSnapshot* ProcessTableModel::processAt(int row) const {
    if (row < 0 || row >= rowCount()) {
        return nullptr;
    }
    return &processes_[static_cast<std::size_t>(row)];
}

} // namespace ssm
