#include "event_session_models.h"

#include <QColor>
#include <QStringList>

#include <utility>

namespace ssm {
namespace {

QString severityText(DiagnosticSeverity severity) {
    switch (severity) {
    case DiagnosticSeverity::Information: return QStringLiteral("Information");
    case DiagnosticSeverity::Warning: return QStringLiteral("Warning");
    case DiagnosticSeverity::Critical: return QStringLiteral("Critical");
    }
    return QStringLiteral("N/A");
}

QString dateText(const QDateTime& value) {
    return value.isValid() ? value.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
                           : QStringLiteral("N/A");
}

} // namespace

DiagnosticTableModel::DiagnosticTableModel(QObject* parent) : QAbstractTableModel(parent) {}

int DiagnosticTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : events_.size();
}

int DiagnosticTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant DiagnosticTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= events_.size() ||
        index.column() < 0 || index.column() >= ColumnCount) {
        return {};
    }
    const DiagnosticEvent& event = events_[index.row()];
    if (role == Qt::UserRole) {
        switch (index.column()) {
        case Time: return event.startedAt.toMSecsSinceEpoch();
        case Severity: return static_cast<int>(event.severity);
        case Duration: return QVariant::fromValue(static_cast<qulonglong>(event.durationMs));
        default: return event.title.toCaseFolded();
        }
    }
    if (role == Qt::ForegroundRole && index.column() == Severity) {
        switch (event.severity) {
        case DiagnosticSeverity::Critical: return QColor(194, 52, 52);
        case DiagnosticSeverity::Warning: return QColor(184, 112, 16);
        case DiagnosticSeverity::Information: return QColor(72, 112, 148);
        }
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (index.column()) {
    case Time: return dateText(event.startedAt);
    case Severity: return severityText(event.severity);
    case Title: return event.title;
    case Duration: return QStringLiteral("%1 s").arg(static_cast<double>(event.durationMs) / 1000.0, 0, 'f', 1);
    case Evidence: return event.description;
    case Recommendation: return event.recommendation;
    default: return {};
    }
}

QVariant DiagnosticTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole || section < 0 || section >= ColumnCount) {
        return {};
    }
    static const QStringList headers{QStringLiteral("Time"), QStringLiteral("Severity"), QStringLiteral("Event"),
                                     QStringLiteral("Duration"), QStringLiteral("Evidence"), QStringLiteral("Recommendation")};
    return headers[section];
}

void DiagnosticTableModel::setEvents(QVector<DiagnosticEvent> events) {
    beginResetModel();
    events_ = std::move(events);
    endResetModel();
}

const DiagnosticEvent* DiagnosticTableModel::eventAt(int row) const {
    return row >= 0 && row < events_.size() ? &events_[row] : nullptr;
}

SessionTableModel::SessionTableModel(QObject* parent) : QAbstractTableModel(parent) {}

int SessionTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : sessions_.size();
}

int SessionTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant SessionTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= sessions_.size() ||
        index.column() < 0 || index.column() >= ColumnCount) {
        return {};
    }
    const SessionRecord& session = sessions_[index.row()];
    if (role == Qt::UserRole) {
        if (index.column() == Name) return session.id;
        if (index.column() == Started) return session.startedAt.toMSecsSinceEpoch();
        if (index.column() == Samples) return session.sampleCount;
        return {};
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (index.column()) {
    case Name: return session.name;
    case Started: return dateText(session.startedAt);
    case Ended: return session.endedAt.has_value() ? dateText(*session.endedAt) : QStringLiteral("Recording");
    case Samples: return session.sampleCount;
    case Status: return session.endedAt.has_value() ? QStringLiteral("Saved") : QStringLiteral("Recording");
    default: return {};
    }
}

QVariant SessionTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole || section < 0 || section >= ColumnCount) {
        return {};
    }
    static const QStringList headers{QStringLiteral("Name"), QStringLiteral("Started"), QStringLiteral("Ended"),
                                     QStringLiteral("Samples"), QStringLiteral("Status")};
    return headers[section];
}

void SessionTableModel::setSessions(QVector<SessionRecord> sessions) {
    beginResetModel();
    sessions_ = std::move(sessions);
    endResetModel();
}

const SessionRecord* SessionTableModel::sessionAt(int row) const {
    return row >= 0 && row < sessions_.size() ? &sessions_[row] : nullptr;
}

} // namespace ssm
