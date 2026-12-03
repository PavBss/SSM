#pragma once

#include "core/diagnostic_event.h"
#include "storage/session_repository.h"

#include <QAbstractTableModel>
#include <QVector>

namespace ssm {

class DiagnosticTableModel final : public QAbstractTableModel {
public:
    enum Column { Time, Severity, Title, Duration, Evidence, Recommendation, ColumnCount };

    explicit DiagnosticTableModel(QObject* parent = nullptr);
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                     int role = Qt::DisplayRole) const override;
    void setEvents(QVector<DiagnosticEvent> events);
    [[nodiscard]] const DiagnosticEvent* eventAt(int row) const;

private:
    QVector<DiagnosticEvent> events_;
};

class SessionTableModel final : public QAbstractTableModel {
public:
    enum Column { Name, Started, Ended, Samples, Status, ColumnCount };

    explicit SessionTableModel(QObject* parent = nullptr);
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                     int role = Qt::DisplayRole) const override;
    void setSessions(QVector<SessionRecord> sessions);
    [[nodiscard]] const SessionRecord* sessionAt(int row) const;

private:
    QVector<SessionRecord> sessions_;
};

} // namespace ssm
