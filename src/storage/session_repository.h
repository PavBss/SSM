#pragma once

#include "core/diagnostic_event.h"
#include "core/system_snapshot.h"

#include <QSqlDatabase>
#include <QString>
#include <QVector>

#include <cstdint>
#include <optional>

namespace ssm {

struct SessionRecord {
    QString id;
    QString name;
    QDateTime startedAt;
    std::optional<QDateTime> endedAt;
    qint64 sampleCount = 0;
};

class SessionRepository {
public:
    SessionRepository() = default;
    ~SessionRepository();
    SessionRepository(const SessionRepository&) = delete;
    SessionRepository& operator=(const SessionRepository&) = delete;

    [[nodiscard]] bool open(
        const QString& databasePath,
        std::uint64_t maximumSizeMiB = 512,
        int retentionDays = 30,
        QString* error = nullptr);
    void close();
    [[nodiscard]] bool isOpen() const;
    [[nodiscard]] bool setRetentionPolicy(
        std::uint64_t maximumSizeMiB,
        int retentionDays,
        QString* error = nullptr);

    [[nodiscard]] QString createSession(
        const QString& name,
        const QDateTime& startedAt,
        QString* error = nullptr);
    [[nodiscard]] bool closeSession(
        const QString& sessionId,
        const QDateTime& endedAt,
        QString* error = nullptr);
    [[nodiscard]] bool renameSession(
        const QString& sessionId,
        const QString& name,
        QString* error = nullptr);
    [[nodiscard]] bool deleteSession(const QString& sessionId, QString* error = nullptr);

    [[nodiscard]] bool appendSnapshot(
        const QString& sessionId,
        const SystemSnapshot& snapshot,
        QString* error = nullptr);
    [[nodiscard]] bool upsertEvent(
        const QString& sessionId,
        const DiagnosticEvent& event,
        QString* error = nullptr);
    [[nodiscard]] bool replaceEvents(
        const QString& sessionId,
        const QVector<DiagnosticEvent>& events,
        QString* error = nullptr);

    [[nodiscard]] QVector<SessionRecord> listSessions(QString* error = nullptr) const;
    [[nodiscard]] QVector<SystemSnapshot> readSession(
        const QString& sessionId,
        QString* error = nullptr) const;
    [[nodiscard]] QVector<DiagnosticEvent> readEvents(
        const QString& sessionId,
        QString* error = nullptr) const;

private:
    [[nodiscard]] bool createSchema(QString* error);
    [[nodiscard]] bool prune(QString* error);
    [[nodiscard]] bool execute(const QString& sql, QString* error) const;
    void setError(QString* target, const QString& message) const;

    QSqlDatabase database_;
    QString connectionName_;
    QString databasePath_;
    std::uint64_t maximumSizeBytes_ = 512ULL * 1024ULL * 1024ULL;
    int retentionDays_ = 30;
    std::uint32_t samplesSincePrune_ = 0;
};

} // namespace ssm
