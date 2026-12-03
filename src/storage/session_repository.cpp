#include "session_repository.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ssm {
namespace {

QVariant databaseValue(const std::optional<double>& value) {
    return value.has_value() ? QVariant(*value) : QVariant();
}

QVariant databaseValue(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? QVariant::fromValue(static_cast<qlonglong>(*value)) : QVariant();
}

QJsonValue jsonValue(const std::optional<double>& value) {
    return value.has_value() ? QJsonValue(*value) : QJsonValue(QJsonValue::Null);
}

QJsonValue jsonValue(const std::optional<std::uint64_t>& value) {
    return value.has_value()
        ? QJsonValue(QString::number(static_cast<qulonglong>(*value)))
        : QJsonValue(QJsonValue::Null);
}

QJsonDocument jsonDocument(const QString& text, QJsonParseError& parseError) {
    return QJsonDocument::fromJson(text.toUtf8(), &parseError);
}

bool decodeDouble(const QJsonValue& value, std::optional<double>& destination) {
    if (value.isNull() || value.isUndefined()) {
        destination.reset();
        return true;
    }
    if (!value.isDouble()) {
        return false;
    }
    const double number = value.toDouble();
    if (!std::isfinite(number)) {
        return false;
    }
    destination = number;
    return true;
}

bool decodeUnsigned(const QJsonValue& value, std::optional<std::uint64_t>& destination) {
    if (value.isNull() || value.isUndefined()) {
        destination.reset();
        return true;
    }
    if (!value.isString()) {
        return false;
    }
    bool ok = false;
    const qulonglong number = value.toString().toULongLong(&ok);
    if (!ok) {
        return false;
    }
    destination = static_cast<std::uint64_t>(number);
    return true;
}

std::optional<double> readOptionalDouble(const QSqlQuery& query, int column) {
    if (query.isNull(column)) {
        return std::nullopt;
    }
    bool ok = false;
    const double value = query.value(column).toDouble(&ok);
    return ok && std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
}

std::optional<std::uint64_t> readOptionalUnsigned(const QSqlQuery& query, int column) {
    if (query.isNull(column)) {
        return std::nullopt;
    }
    bool ok = false;
    const qulonglong value = query.value(column).toULongLong(&ok);
    return ok ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(value)) : std::nullopt;
}

QDateTime utcDateTime(qint64 milliseconds) {
    return QDateTime::fromMSecsSinceEpoch(milliseconds, QTimeZone::utc());
}

QString sqliteError(const QString& operation, const QSqlQuery& query) {
    return QStringLiteral("%1: %2").arg(operation, query.lastError().text());
}

} // namespace

SessionRepository::~SessionRepository() {
    close();
}

bool SessionRepository::open(
    const QString& databasePath,
    std::uint64_t maximumSizeMiB,
    int retentionDays,
    QString* error) {
    close();
    if (databasePath.trimmed().isEmpty() || maximumSizeMiB < 16 || maximumSizeMiB > 4096 ||
        retentionDays < 1 || retentionDays > 3650) {
        setError(error, QStringLiteral("Invalid database path, size limit or retention period."));
        return false;
    }
    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        setError(error, QStringLiteral("The Qt SQLite driver (QSQLITE) is unavailable."));
        return false;
    }

    const QFileInfo fileInfo(databasePath);
    if (!QDir().mkpath(fileInfo.absolutePath())) {
        setError(error, QStringLiteral("Could not create the history database directory."));
        return false;
    }

    databasePath_ = fileInfo.absoluteFilePath();
    maximumSizeBytes_ = maximumSizeMiB * 1024ULL * 1024ULL;
    retentionDays_ = retentionDays;
    connectionName_ = QStringLiteral("ssm-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    database_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
    database_.setDatabaseName(databasePath_);
    database_.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (!database_.open()) {
        setError(error, QStringLiteral("Could not open the history database: %1").arg(database_.lastError().text()));
        close();
        return false;
    }

    QSqlQuery autoVacuum(database_);
    if (!autoVacuum.exec(QStringLiteral("PRAGMA auto_vacuum")) || !autoVacuum.next()) {
        setError(error, sqliteError(QStringLiteral("Could not inspect SQLite auto-vacuum mode"), autoVacuum));
        close();
        return false;
    }
    const int vacuumMode = autoVacuum.value(0).toInt();
    autoVacuum.finish();
    if (vacuumMode != 2) {
        if (!execute(QStringLiteral("PRAGMA auto_vacuum=INCREMENTAL"), error) ||
            !execute(QStringLiteral("VACUUM"), error)) {
            close();
            return false;
        }
    }
    if (!execute(QStringLiteral("PRAGMA foreign_keys=ON"), error) ||
        !execute(QStringLiteral("PRAGMA journal_mode=WAL"), error) ||
        !execute(QStringLiteral("PRAGMA synchronous=NORMAL"), error) ||
        !execute(QStringLiteral("PRAGMA temp_store=MEMORY"), error) ||
        !execute(QStringLiteral("PRAGMA wal_autocheckpoint=1000"), error) ||
        !createSchema(error)) {
        close();
        return false;
    }

    QSqlQuery pageSize(database_);
    if (!pageSize.exec(QStringLiteral("PRAGMA page_size")) || !pageSize.next()) {
        setError(error, sqliteError(QStringLiteral("Could not read SQLite page size"), pageSize));
        close();
        return false;
    }
    const qlonglong pageBytes = pageSize.value(0).toLongLong();
    if (pageBytes <= 0) {
        setError(error, QStringLiteral("SQLite reported an invalid page size."));
        close();
        return false;
    }
    const qlonglong maxPages = static_cast<qlonglong>(maximumSizeBytes_ / static_cast<std::uint64_t>(pageBytes));
    if (maxPages <= 0 || !execute(QStringLiteral("PRAGMA max_page_count=%1").arg(maxPages), error)) {
        close();
        return false;
    }
    return prune(error);
}

void SessionRepository::close() {
    if (connectionName_.isEmpty()) {
        return;
    }
    const QString oldConnection = connectionName_;
    if (database_.isValid()) {
        database_.close();
    }
    database_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(oldConnection);
    connectionName_.clear();
    databasePath_.clear();
}

bool SessionRepository::isOpen() const {
    return database_.isValid() && database_.isOpen();
}

bool SessionRepository::setRetentionPolicy(
    std::uint64_t maximumSizeMiB,
    int retentionDays,
    QString* error) {
    if (!isOpen() || maximumSizeMiB < 16 || maximumSizeMiB > 4096 ||
        retentionDays < 1 || retentionDays > 3650) {
        setError(error, QStringLiteral("Invalid database size limit or retention period."));
        return false;
    }
    QSqlQuery pageSize(database_);
    if (!pageSize.exec(QStringLiteral("PRAGMA page_size")) || !pageSize.next()) {
        setError(error, sqliteError(QStringLiteral("Could not read SQLite page size"), pageSize));
        return false;
    }
    const qlonglong pageBytes = pageSize.value(0).toLongLong();
    if (pageBytes <= 0) {
        setError(error, QStringLiteral("SQLite reported an invalid page size."));
        return false;
    }
    const std::uint64_t newMaximumBytes = maximumSizeMiB * 1024ULL * 1024ULL;
    const qlonglong maxPages = static_cast<qlonglong>(newMaximumBytes / static_cast<std::uint64_t>(pageBytes));
    if (maxPages <= 0 || !execute(QStringLiteral("PRAGMA max_page_count=%1").arg(maxPages), error)) {
        return false;
    }
    maximumSizeBytes_ = newMaximumBytes;
    retentionDays_ = retentionDays;
    return prune(error);
}

QString SessionRepository::createSession(
    const QString& name,
    const QDateTime& startedAt,
    QString* error) {
    if (!isOpen() || name.trimmed().isEmpty() || !startedAt.isValid()) {
        setError(error, QStringLiteral("A database, non-empty session name and valid start time are required."));
        return {};
    }
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("INSERT INTO sessions(id, name, started_at) VALUES(:id, :name, :started_at)"));
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":name"), name.trimmed());
    query.bindValue(QStringLiteral(":started_at"), startedAt.toMSecsSinceEpoch());
    if (!query.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not create a session"), query));
        return {};
    }
    return id;
}

bool SessionRepository::closeSession(const QString& sessionId, const QDateTime& endedAt, QString* error) {
    if (!isOpen() || sessionId.isEmpty() || !endedAt.isValid()) {
        setError(error, QStringLiteral("A database, session ID and valid end time are required."));
        return false;
    }
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("UPDATE sessions SET ended_at=:ended_at WHERE id=:id AND ended_at IS NULL"));
    query.bindValue(QStringLiteral(":ended_at"), endedAt.toMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), sessionId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        setError(error, query.lastError().isValid()
                            ? sqliteError(QStringLiteral("Could not close the session"), query)
                            : QStringLiteral("The session is missing or already closed."));
        return false;
    }
    return true;
}

bool SessionRepository::renameSession(const QString& sessionId, const QString& name, QString* error) {
    if (!isOpen() || sessionId.isEmpty() || name.trimmed().isEmpty()) {
        setError(error, QStringLiteral("A session ID and non-empty name are required."));
        return false;
    }
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("UPDATE sessions SET name=:name WHERE id=:id"));
    query.bindValue(QStringLiteral(":name"), name.trimmed());
    query.bindValue(QStringLiteral(":id"), sessionId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        setError(error, query.lastError().isValid()
                            ? sqliteError(QStringLiteral("Could not rename the session"), query)
                            : QStringLiteral("The session was not found."));
        return false;
    }
    return true;
}

bool SessionRepository::deleteSession(const QString& sessionId, QString* error) {
    if (!isOpen() || sessionId.isEmpty()) {
        setError(error, QStringLiteral("A database and session ID are required."));
        return false;
    }
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("DELETE FROM sessions WHERE id=:id AND ended_at IS NOT NULL"));
    query.bindValue(QStringLiteral(":id"), sessionId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        setError(error, query.lastError().isValid()
                            ? sqliteError(QStringLiteral("Could not delete the session"), query)
                            : QStringLiteral("The session was not found or is still recording."));
        return false;
    }
    return true;
}

bool SessionRepository::appendSnapshot(
    const QString& sessionId,
    const SystemSnapshot& snapshot,
    QString* error) {
    if (!isOpen() || sessionId.isEmpty() || !snapshot.timestamp.isValid()) {
        setError(error, QStringLiteral("A database, session ID and valid sample time are required."));
        return false;
    }

    QJsonArray cores;
    for (const auto& value : snapshot.perLogicalCpuPercent) {
        cores.append(jsonValue(value));
    }
    QJsonArray volumes;
    for (const auto& volume : snapshot.disk.volumes) {
        volumes.append(QJsonObject{
            {QStringLiteral("name"), volume.name},
            {QStringLiteral("total"), jsonValue(volume.totalBytes)},
            {QStringLiteral("free"), jsonValue(volume.freeBytes)}});
    }
    QJsonArray engines;
    for (const auto& engine : snapshot.gpu.engines) {
        engines.append(QJsonObject{
            {QStringLiteral("name"), engine.name},
            {QStringLiteral("utilization"), jsonValue(engine.utilizationPercent)}});
    }
    QJsonArray adapters;
    for (const auto& adapter : snapshot.gpu.adapters) {
        adapters.append(QJsonObject{
            {QStringLiteral("name"), adapter.name},
            {QStringLiteral("dedicated_total"), QString::number(static_cast<qulonglong>(adapter.dedicatedTotalBytes))},
            {QStringLiteral("shared_total"), QString::number(static_cast<qulonglong>(adapter.sharedTotalBytes))},
            {QStringLiteral("process_dedicated"), jsonValue(adapter.currentProcessDedicatedBytes)},
            {QStringLiteral("process_shared"), jsonValue(adapter.currentProcessSharedBytes)}});
    }
    QJsonArray network;
    for (const auto& interface : snapshot.networkInterfaces) {
        network.append(QJsonObject{
            {QStringLiteral("name"), interface.name},
            {QStringLiteral("description"), interface.description},
            {QStringLiteral("operational"), interface.operational},
            {QStringLiteral("receive_bps"), jsonValue(interface.receiveBytesPerSecond)},
            {QStringLiteral("send_bps"), jsonValue(interface.sendBytesPerSecond)}});
    }
    QJsonArray errors;
    for (const QString& item : snapshot.collectorErrors) {
        errors.append(item);
    }

    const QString coresJson = QString::fromUtf8(QJsonDocument(cores).toJson(QJsonDocument::Compact));
    const QString volumesJson = QString::fromUtf8(QJsonDocument(volumes).toJson(QJsonDocument::Compact));
    const QString enginesJson = QString::fromUtf8(QJsonDocument(engines).toJson(QJsonDocument::Compact));
    const QString adaptersJson = QString::fromUtf8(QJsonDocument(adapters).toJson(QJsonDocument::Compact));
    const QString networkJson = QString::fromUtf8(QJsonDocument(network).toJson(QJsonDocument::Compact));
    const QString errorsJson = QString::fromUtf8(QJsonDocument(errors).toJson(QJsonDocument::Compact));

    auto writeSample = [&](QString& failure, bool& full) {
        if (!database_.transaction()) {
            failure = QStringLiteral("Could not begin the sample transaction: %1").arg(database_.lastError().text());
            full = database_.lastError().nativeErrorCode() == QStringLiteral("13");
            return false;
        }
        QSqlQuery sample(database_);
        sample.prepare(QStringLiteral(
            "INSERT INTO samples(session_id, ts, cpu, cpu_cores_json, mem_total, mem_used, mem_available, "
            "mem_commit, mem_commit_limit, mem_kernel_paged, mem_kernel_nonpaged, disk_read, disk_write, "
            "disk_active, disk_volumes_json, gpu_dedicated, gpu_shared, gpu_engines_json, gpu_adapters_json, "
            "network_json, errors_json, collection_duration_ms) VALUES("
            ":session_id, :ts, :cpu, :cpu_cores, :mem_total, :mem_used, :mem_available, :mem_commit, "
            ":mem_commit_limit, :mem_kernel_paged, :mem_kernel_nonpaged, :disk_read, :disk_write, "
            ":disk_active, :disk_volumes, :gpu_dedicated, :gpu_shared, :gpu_engines, :gpu_adapters, "
            ":network, :errors, :duration)"));
        sample.bindValue(QStringLiteral(":session_id"), sessionId);
        sample.bindValue(QStringLiteral(":ts"), snapshot.timestamp.toMSecsSinceEpoch());
        sample.bindValue(QStringLiteral(":cpu"), databaseValue(snapshot.cpuPercent));
        sample.bindValue(QStringLiteral(":cpu_cores"), coresJson);
        sample.bindValue(QStringLiteral(":mem_total"), databaseValue(snapshot.memory.totalBytes));
        sample.bindValue(QStringLiteral(":mem_used"), databaseValue(snapshot.memory.usedBytes));
        sample.bindValue(QStringLiteral(":mem_available"), databaseValue(snapshot.memory.availableBytes));
        sample.bindValue(QStringLiteral(":mem_commit"), databaseValue(snapshot.memory.commitBytes));
        sample.bindValue(QStringLiteral(":mem_commit_limit"), databaseValue(snapshot.memory.commitLimitBytes));
        sample.bindValue(QStringLiteral(":mem_kernel_paged"), databaseValue(snapshot.memory.kernelPagedBytes));
        sample.bindValue(QStringLiteral(":mem_kernel_nonpaged"), databaseValue(snapshot.memory.kernelNonPagedBytes));
        sample.bindValue(QStringLiteral(":disk_read"), databaseValue(snapshot.disk.readBytesPerSecond));
        sample.bindValue(QStringLiteral(":disk_write"), databaseValue(snapshot.disk.writeBytesPerSecond));
        sample.bindValue(QStringLiteral(":disk_active"), databaseValue(snapshot.disk.activePercent));
        sample.bindValue(QStringLiteral(":disk_volumes"), volumesJson);
        sample.bindValue(QStringLiteral(":gpu_dedicated"), databaseValue(snapshot.gpu.dedicatedBytes));
        sample.bindValue(QStringLiteral(":gpu_shared"), databaseValue(snapshot.gpu.sharedBytes));
        sample.bindValue(QStringLiteral(":gpu_engines"), enginesJson);
        sample.bindValue(QStringLiteral(":gpu_adapters"), adaptersJson);
        sample.bindValue(QStringLiteral(":network"), networkJson);
        sample.bindValue(QStringLiteral(":errors"), errorsJson);
        sample.bindValue(QStringLiteral(":duration"), databaseValue(snapshot.collectionDurationMs));
        if (!sample.exec()) {
            failure = sqliteError(QStringLiteral("Could not save a system sample"), sample);
            full = sample.lastError().nativeErrorCode() == QStringLiteral("13");
            database_.rollback();
            return false;
        }
        const qlonglong sampleId = sample.lastInsertId().toLongLong();

        QSqlQuery process(database_);
        process.prepare(QStringLiteral(
            "INSERT INTO process_samples(sample_id, pid, ppid, creation_time, name, path, cpu, working_set, "
            "private_bytes, read_bytes, write_bytes, thread_count, handle_count) VALUES("
            ":sample_id, :pid, :ppid, :creation_time, :name, :path, :cpu, :working_set, :private_bytes, "
            ":read_bytes, :write_bytes, :thread_count, :handle_count)"));
        for (const ProcessSnapshot& item : snapshot.processes) {
            process.bindValue(QStringLiteral(":sample_id"), sampleId);
            process.bindValue(QStringLiteral(":pid"), item.pid);
            process.bindValue(QStringLiteral(":ppid"), item.parentPid);
            process.bindValue(QStringLiteral(":creation_time"), static_cast<qlonglong>(item.creationTime100ns));
            process.bindValue(QStringLiteral(":name"), item.name);
            process.bindValue(QStringLiteral(":path"), item.path.isNull() ? QStringLiteral("") : item.path);
            process.bindValue(QStringLiteral(":cpu"), databaseValue(item.cpuPercent));
            process.bindValue(QStringLiteral(":working_set"), databaseValue(item.workingSetBytes));
            process.bindValue(QStringLiteral(":private_bytes"), databaseValue(item.privateBytes));
            process.bindValue(QStringLiteral(":read_bytes"), databaseValue(item.readBytes));
            process.bindValue(QStringLiteral(":write_bytes"), databaseValue(item.writeBytes));
            process.bindValue(QStringLiteral(":thread_count"), item.threadCount.has_value()
                                  ? QVariant(*item.threadCount) : QVariant());
            process.bindValue(QStringLiteral(":handle_count"), item.handleCount.has_value()
                                  ? QVariant(*item.handleCount) : QVariant());
            if (!process.exec()) {
                failure = sqliteError(QStringLiteral("Could not save process data"), process);
                full = process.lastError().nativeErrorCode() == QStringLiteral("13");
                database_.rollback();
                return false;
            }
        }
        if (!database_.commit()) {
            failure = QStringLiteral("Could not commit the sample: %1").arg(database_.lastError().text());
            full = database_.lastError().nativeErrorCode() == QStringLiteral("13");
            database_.rollback();
            return false;
        }
        return true;
    };

    QString failure;
    bool full = false;
    if (!writeSample(failure, full)) {
        if (full) {
            QString pruneError;
            if (prune(&pruneError)) {
                failure.clear();
                full = false;
                if (writeSample(failure, full)) {
                    ++samplesSincePrune_;
                    return true;
                }
            }
        }
        setError(error, failure);
        return false;
    }

    ++samplesSincePrune_;
    if (samplesSincePrune_ >= 120) {
        samplesSincePrune_ = 0;
        QString pruneError;
        if (!prune(&pruneError)) {
            setError(error, QStringLiteral("Sample saved, but retention cleanup failed: %1").arg(pruneError));
        }
    }
    return true;
}

bool SessionRepository::upsertEvent(
    const QString& sessionId,
    const DiagnosticEvent& event,
    QString* error) {
    if (!isOpen() || sessionId.isEmpty() || event.id.isEmpty() || !event.startedAt.isValid()) {
        setError(error, QStringLiteral("A database, session ID, event ID and valid event time are required."));
        return false;
    }
    QSqlQuery query(database_);
    query.prepare(QStringLiteral(
        "INSERT INTO diagnostic_events(event_id, session_id, rule, title, description, recommendation, severity, "
        "started_at, ended_at, duration_ms, active) VALUES(:event_id, :session_id, :rule, :title, :description, "
        ":recommendation, :severity, :started_at, :ended_at, :duration, :active) "
        "ON CONFLICT(event_id) DO UPDATE SET title=excluded.title, description=excluded.description, "
        "recommendation=excluded.recommendation, severity=excluded.severity, ended_at=excluded.ended_at, "
        "duration_ms=excluded.duration_ms, active=excluded.active"));
    query.bindValue(QStringLiteral(":event_id"), event.id);
    query.bindValue(QStringLiteral(":session_id"), sessionId);
    query.bindValue(QStringLiteral(":rule"), event.rule);
    query.bindValue(QStringLiteral(":title"), event.title);
    query.bindValue(QStringLiteral(":description"), event.description);
    query.bindValue(QStringLiteral(":recommendation"), event.recommendation);
    query.bindValue(QStringLiteral(":severity"), static_cast<int>(event.severity));
    query.bindValue(QStringLiteral(":started_at"), event.startedAt.toMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":ended_at"), event.endedAt.has_value()
                        ? QVariant(event.endedAt->toMSecsSinceEpoch()) : QVariant());
    query.bindValue(QStringLiteral(":duration"), static_cast<qlonglong>(event.durationMs));
    query.bindValue(QStringLiteral(":active"), event.active ? 1 : 0);
    if (!query.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not save a diagnostic event"), query));
        return false;
    }
    return true;
}

bool SessionRepository::replaceEvents(
    const QString& sessionId,
    const QVector<DiagnosticEvent>& events,
    QString* error) {
    if (!isOpen() || sessionId.isEmpty()) {
        setError(error, QStringLiteral("An open history database and session ID are required."));
        return false;
    }
    if (!database_.transaction()) {
        setError(error, QStringLiteral("Could not begin the event replacement transaction: %1")
                            .arg(database_.lastError().text()));
        return false;
    }
    QSqlQuery remove(database_);
    remove.prepare(QStringLiteral("DELETE FROM diagnostic_events WHERE session_id=:session_id"));
    remove.bindValue(QStringLiteral(":session_id"), sessionId);
    if (!remove.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not clear previous diagnostic events"), remove));
        database_.rollback();
        return false;
    }
    for (const DiagnosticEvent& event : events) {
        if (!upsertEvent(sessionId, event, error)) {
            database_.rollback();
            return false;
        }
    }
    if (!database_.commit()) {
        setError(error, QStringLiteral("Could not commit re-analysis results: %1").arg(database_.lastError().text()));
        database_.rollback();
        return false;
    }
    return true;
}

QVector<SessionRecord> SessionRepository::listSessions(QString* error) const {
    QVector<SessionRecord> sessions;
    if (!isOpen()) {
        setError(error, QStringLiteral("The history database is not open."));
        return sessions;
    }
    QSqlQuery query(database_);
    if (!query.exec(QStringLiteral(
            "SELECT s.id, s.name, s.started_at, s.ended_at, COUNT(p.id) "
            "FROM sessions s LEFT JOIN samples p ON p.session_id=s.id "
            "GROUP BY s.id ORDER BY s.started_at DESC"))) {
        setError(error, sqliteError(QStringLiteral("Could not list sessions"), query));
        return sessions;
    }
    while (query.next()) {
        SessionRecord session;
        session.id = query.value(0).toString();
        session.name = query.value(1).toString();
        session.startedAt = utcDateTime(query.value(2).toLongLong());
        if (!query.isNull(3)) {
            session.endedAt = utcDateTime(query.value(3).toLongLong());
        }
        session.sampleCount = query.value(4).toLongLong();
        sessions.push_back(std::move(session));
    }
    return sessions;
}

QVector<SystemSnapshot> SessionRepository::readSession(const QString& sessionId, QString* error) const {
    QVector<SystemSnapshot> snapshots;
    if (!isOpen() || sessionId.isEmpty()) {
        setError(error, QStringLiteral("An open history database and session ID are required."));
        return snapshots;
    }

    QHash<qlonglong, qsizetype> sampleIndexes;
    QSqlQuery sampleQuery(database_);
    sampleQuery.prepare(QStringLiteral(
        "SELECT id, ts, cpu, cpu_cores_json, mem_total, mem_used, mem_available, mem_commit, mem_commit_limit, "
        "mem_kernel_paged, mem_kernel_nonpaged, disk_read, disk_write, disk_active, disk_volumes_json, "
        "gpu_dedicated, gpu_shared, gpu_engines_json, gpu_adapters_json, network_json, errors_json, "
        "collection_duration_ms FROM samples WHERE session_id=:session_id ORDER BY ts, id"));
    sampleQuery.bindValue(QStringLiteral(":session_id"), sessionId);
    if (!sampleQuery.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not read session samples"), sampleQuery));
        return snapshots;
    }

    while (sampleQuery.next()) {
        SystemSnapshot snapshot;
        const qlonglong sampleId = sampleQuery.value(0).toLongLong();
        snapshot.timestamp = utcDateTime(sampleQuery.value(1).toLongLong());
        snapshot.cpuPercent = readOptionalDouble(sampleQuery, 2);

        QJsonParseError parseError{};
        const QJsonDocument coresDoc = jsonDocument(sampleQuery.value(3).toString(), parseError);
        if (parseError.error != QJsonParseError::NoError || !coresDoc.isArray()) {
            setError(error, QStringLiteral("Stored per-core CPU data is invalid: %1").arg(parseError.errorString()));
            return {};
        }
        for (const QJsonValue& value : coresDoc.array()) {
            std::optional<double> percent;
            if (!decodeDouble(value, percent)) {
                setError(error, QStringLiteral("Stored per-core CPU value is invalid."));
                return {};
            }
            snapshot.perLogicalCpuPercent.push_back(percent);
        }

        snapshot.memory.totalBytes = readOptionalUnsigned(sampleQuery, 4);
        snapshot.memory.usedBytes = readOptionalUnsigned(sampleQuery, 5);
        snapshot.memory.availableBytes = readOptionalUnsigned(sampleQuery, 6);
        snapshot.memory.commitBytes = readOptionalUnsigned(sampleQuery, 7);
        snapshot.memory.commitLimitBytes = readOptionalUnsigned(sampleQuery, 8);
        snapshot.memory.kernelPagedBytes = readOptionalUnsigned(sampleQuery, 9);
        snapshot.memory.kernelNonPagedBytes = readOptionalUnsigned(sampleQuery, 10);
        snapshot.disk.readBytesPerSecond = readOptionalDouble(sampleQuery, 11);
        snapshot.disk.writeBytesPerSecond = readOptionalDouble(sampleQuery, 12);
        snapshot.disk.activePercent = readOptionalDouble(sampleQuery, 13);
        snapshot.gpu.dedicatedBytes = readOptionalUnsigned(sampleQuery, 15);
        snapshot.gpu.sharedBytes = readOptionalUnsigned(sampleQuery, 16);
        snapshot.collectionDurationMs = readOptionalUnsigned(sampleQuery, 21);

        auto parseJsonColumn = [&](int column, const QString& label) -> std::optional<QJsonArray> {
            QJsonParseError errorInfo{};
            const QJsonDocument document = jsonDocument(sampleQuery.value(column).toString(), errorInfo);
            if (errorInfo.error != QJsonParseError::NoError || !document.isArray()) {
                setError(error, QStringLiteral("Stored %1 data is invalid: %2").arg(label, errorInfo.errorString()));
                return std::nullopt;
            }
            return document.array();
        };

        const auto volumes = parseJsonColumn(14, QStringLiteral("volume"));
        const auto engines = parseJsonColumn(17, QStringLiteral("GPU engine"));
        const auto adapters = parseJsonColumn(18, QStringLiteral("GPU adapter"));
        const auto network = parseJsonColumn(19, QStringLiteral("network"));
        const auto errors = parseJsonColumn(20, QStringLiteral("collector error"));
        if (!volumes || !engines || !adapters || !network || !errors) {
            return {};
        }

        for (const QJsonValue& value : *volumes) {
            if (!value.isObject()) {
                setError(error, QStringLiteral("Stored volume entry is invalid."));
                return {};
            }
            const QJsonObject object = value.toObject();
            VolumeSnapshot volume;
            volume.name = object.value(QStringLiteral("name")).toString();
            if (!decodeUnsigned(object.value(QStringLiteral("total")), volume.totalBytes) ||
                !decodeUnsigned(object.value(QStringLiteral("free")), volume.freeBytes)) {
                setError(error, QStringLiteral("Stored volume capacity is invalid."));
                return {};
            }
            snapshot.disk.volumes.push_back(std::move(volume));
        }
        for (const QJsonValue& value : *engines) {
            if (!value.isObject()) {
                setError(error, QStringLiteral("Stored GPU engine entry is invalid."));
                return {};
            }
            const QJsonObject object = value.toObject();
            GpuEngineSnapshot engine;
            engine.name = object.value(QStringLiteral("name")).toString();
            if (!decodeDouble(object.value(QStringLiteral("utilization")), engine.utilizationPercent)) {
                setError(error, QStringLiteral("Stored GPU engine utilization is invalid."));
                return {};
            }
            snapshot.gpu.engines.push_back(std::move(engine));
        }
        for (const QJsonValue& value : *adapters) {
            if (!value.isObject()) {
                setError(error, QStringLiteral("Stored GPU adapter entry is invalid."));
                return {};
            }
            const QJsonObject object = value.toObject();
            GpuAdapterSnapshot adapter;
            adapter.name = object.value(QStringLiteral("name")).toString();
            bool dedicatedOk = false;
            bool sharedOk = false;
            adapter.dedicatedTotalBytes = object.value(QStringLiteral("dedicated_total")).toString().toULongLong(&dedicatedOk);
            adapter.sharedTotalBytes = object.value(QStringLiteral("shared_total")).toString().toULongLong(&sharedOk);
            if (!dedicatedOk || !sharedOk ||
                !decodeUnsigned(object.value(QStringLiteral("process_dedicated")), adapter.currentProcessDedicatedBytes) ||
                !decodeUnsigned(object.value(QStringLiteral("process_shared")), adapter.currentProcessSharedBytes)) {
                setError(error, QStringLiteral("Stored GPU adapter memory is invalid."));
                return {};
            }
            snapshot.gpu.adapters.push_back(std::move(adapter));
        }
        for (const QJsonValue& value : *network) {
            if (!value.isObject()) {
                setError(error, QStringLiteral("Stored network interface entry is invalid."));
                return {};
            }
            const QJsonObject object = value.toObject();
            NetworkInterfaceSnapshot interface;
            interface.name = object.value(QStringLiteral("name")).toString();
            interface.description = object.value(QStringLiteral("description")).toString();
            interface.operational = object.value(QStringLiteral("operational")).toBool();
            if (!decodeDouble(object.value(QStringLiteral("receive_bps")), interface.receiveBytesPerSecond) ||
                !decodeDouble(object.value(QStringLiteral("send_bps")), interface.sendBytesPerSecond)) {
                setError(error, QStringLiteral("Stored network rate is invalid."));
                return {};
            }
            snapshot.networkInterfaces.push_back(std::move(interface));
        }
        for (const QJsonValue& value : *errors) {
            if (!value.isString()) {
                setError(error, QStringLiteral("Stored collector error entry is invalid."));
                return {};
            }
            snapshot.collectorErrors.append(value.toString());
        }
        sampleIndexes.insert(sampleId, snapshots.size());
        snapshots.push_back(std::move(snapshot));
    }

    QSqlQuery processQuery(database_);
    processQuery.prepare(QStringLiteral(
        "SELECT p.sample_id, p.pid, p.ppid, p.creation_time, p.name, p.path, p.cpu, p.working_set, "
        "p.private_bytes, p.read_bytes, p.write_bytes, p.thread_count, p.handle_count "
        "FROM process_samples p JOIN samples s ON s.id=p.sample_id "
        "WHERE s.session_id=:session_id ORDER BY s.ts, p.pid"));
    processQuery.bindValue(QStringLiteral(":session_id"), sessionId);
    if (!processQuery.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not read process history"), processQuery));
        return {};
    }
    while (processQuery.next()) {
        const auto sampleIndex = sampleIndexes.constFind(processQuery.value(0).toLongLong());
        if (sampleIndex == sampleIndexes.cend()) {
            setError(error, QStringLiteral("Process history references a missing sample."));
            return {};
        }
        ProcessSnapshot process;
        process.pid = processQuery.value(1).toUInt();
        process.parentPid = processQuery.value(2).toUInt();
        process.creationTime100ns = static_cast<std::uint64_t>(processQuery.value(3).toULongLong());
        process.name = processQuery.value(4).toString();
        process.path = processQuery.value(5).toString();
        process.cpuPercent = readOptionalDouble(processQuery, 6);
        process.workingSetBytes = readOptionalUnsigned(processQuery, 7);
        process.privateBytes = readOptionalUnsigned(processQuery, 8);
        process.readBytes = readOptionalUnsigned(processQuery, 9);
        process.writeBytes = readOptionalUnsigned(processQuery, 10);
        if (!processQuery.isNull(11)) {
            process.threadCount = processQuery.value(11).toUInt();
        }
        if (!processQuery.isNull(12)) {
            process.handleCount = processQuery.value(12).toUInt();
        }
        snapshots[*sampleIndex].processes.push_back(std::move(process));
    }
    return snapshots;
}

QVector<DiagnosticEvent> SessionRepository::readEvents(const QString& sessionId, QString* error) const {
    QVector<DiagnosticEvent> events;
    if (!isOpen() || sessionId.isEmpty()) {
        setError(error, QStringLiteral("An open history database and session ID are required."));
        return events;
    }
    QSqlQuery query(database_);
    query.prepare(QStringLiteral(
        "SELECT event_id, rule, title, description, recommendation, severity, started_at, ended_at, duration_ms, active "
        "FROM diagnostic_events WHERE session_id=:session_id ORDER BY started_at, event_id"));
    query.bindValue(QStringLiteral(":session_id"), sessionId);
    if (!query.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not read diagnostic events"), query));
        return events;
    }
    while (query.next()) {
        const int severity = query.value(5).toInt();
        if (severity < static_cast<int>(DiagnosticSeverity::Information) ||
            severity > static_cast<int>(DiagnosticSeverity::Critical)) {
            setError(error, QStringLiteral("Stored diagnostic severity is invalid."));
            return {};
        }
        DiagnosticEvent event;
        event.id = query.value(0).toString();
        event.rule = query.value(1).toString();
        event.title = query.value(2).toString();
        event.description = query.value(3).toString();
        event.recommendation = query.value(4).toString();
        event.severity = static_cast<DiagnosticSeverity>(severity);
        event.startedAt = utcDateTime(query.value(6).toLongLong());
        if (!query.isNull(7)) {
            event.endedAt = utcDateTime(query.value(7).toLongLong());
        }
        event.durationMs = static_cast<std::uint64_t>(query.value(8).toULongLong());
        event.active = query.value(9).toInt() != 0;
        events.push_back(std::move(event));
    }
    return events;
}

bool SessionRepository::createSchema(QString* error) {
    const QStringList statements{
        QStringLiteral("CREATE TABLE IF NOT EXISTS sessions ("
                       "id TEXT PRIMARY KEY, name TEXT NOT NULL, started_at INTEGER NOT NULL, ended_at INTEGER NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS samples ("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT, session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE, "
                       "ts INTEGER NOT NULL, cpu REAL NULL, cpu_cores_json TEXT NOT NULL, mem_total INTEGER NULL, "
                       "mem_used INTEGER NULL, mem_available INTEGER NULL, mem_commit INTEGER NULL, "
                       "mem_commit_limit INTEGER NULL, mem_kernel_paged INTEGER NULL, mem_kernel_nonpaged INTEGER NULL, "
                       "disk_read REAL NULL, disk_write REAL NULL, disk_active REAL NULL, disk_volumes_json TEXT NOT NULL, "
                       "gpu_dedicated INTEGER NULL, gpu_shared INTEGER NULL, gpu_engines_json TEXT NOT NULL, "
                       "gpu_adapters_json TEXT NOT NULL, network_json TEXT NOT NULL, errors_json TEXT NOT NULL, "
                       "collection_duration_ms INTEGER NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_samples_session_time ON samples(session_id, ts)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS process_samples ("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT, sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE, "
                       "pid INTEGER NOT NULL, ppid INTEGER NOT NULL, creation_time INTEGER NOT NULL, name TEXT NOT NULL, "
                       "path TEXT NOT NULL, cpu REAL NULL, working_set INTEGER NULL, private_bytes INTEGER NULL, "
                       "read_bytes INTEGER NULL, write_bytes INTEGER NULL, thread_count INTEGER NULL, handle_count INTEGER NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_process_sample_pid ON process_samples(sample_id, pid)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS diagnostic_events ("
                       "event_id TEXT PRIMARY KEY, session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE, "
                       "rule TEXT NOT NULL, title TEXT NOT NULL, description TEXT NOT NULL, recommendation TEXT NOT NULL, "
                       "severity INTEGER NOT NULL, started_at INTEGER NOT NULL, ended_at INTEGER NULL, "
                       "duration_ms INTEGER NOT NULL, active INTEGER NOT NULL)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_events_session_time ON diagnostic_events(session_id, started_at)")};
    for (const QString& statement : statements) {
        if (!execute(statement, error)) {
            return false;
        }
    }
    return true;
}

bool SessionRepository::prune(QString* error) {
    if (!isOpen()) {
        setError(error, QStringLiteral("The history database is not open."));
        return false;
    }
    const qint64 cutoff = QDateTime::currentDateTimeUtc().addDays(-retentionDays_).toMSecsSinceEpoch();
    QSqlQuery expired(database_);
    expired.prepare(QStringLiteral("DELETE FROM sessions WHERE ended_at IS NOT NULL AND started_at < :cutoff"));
    expired.bindValue(QStringLiteral(":cutoff"), cutoff);
    if (!expired.exec()) {
        setError(error, sqliteError(QStringLiteral("Could not remove expired sessions"), expired));
        return false;
    }

    auto databaseBytes = [&]() {
        QFileInfo mainFile(databasePath_);
        QFileInfo walFile(databasePath_ + QStringLiteral("-wal"));
        return static_cast<std::uint64_t>(std::max<qint64>(0, mainFile.size())) +
               static_cast<std::uint64_t>(std::max<qint64>(0, walFile.size()));
    };
    auto vacuumAndCheckpoint = [&]() -> bool {
        QSqlQuery vacuum(database_);
        if (!vacuum.exec(QStringLiteral("PRAGMA incremental_vacuum(512)"))) {
            setError(error, sqliteError(QStringLiteral("Could not reclaim database pages"), vacuum));
            return false;
        }
        QSqlQuery checkpoint(database_);
        if (!checkpoint.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"))) {
            setError(error, sqliteError(QStringLiteral("Could not checkpoint the history database"), checkpoint));
            return false;
        }
        return true;
    };

    if (!vacuumAndCheckpoint()) {
        return false;
    }
    while (databaseBytes() > maximumSizeBytes_) {
        QSqlQuery oldest(database_);
        if (!oldest.exec(QStringLiteral(
                "SELECT id FROM sessions WHERE ended_at IS NOT NULL ORDER BY started_at LIMIT 1"))) {
            setError(error, sqliteError(QStringLiteral("Could not select an old session for retention"), oldest));
            return false;
        }
        if (!oldest.next()) {
            break;
        }
        const QString sessionId = oldest.value(0).toString();
        QSqlQuery remove(database_);
        remove.prepare(QStringLiteral("DELETE FROM sessions WHERE id=:id"));
        remove.bindValue(QStringLiteral(":id"), sessionId);
        if (!remove.exec() || !vacuumAndCheckpoint()) {
            if (remove.lastError().isValid()) {
                setError(error, sqliteError(QStringLiteral("Could not remove an old session"), remove));
            }
            return false;
        }
    }

    while (databaseBytes() > maximumSizeBytes_) {
        QSqlQuery remove(database_);
        if (!remove.exec(QStringLiteral(
                "DELETE FROM samples WHERE id IN (SELECT id FROM samples ORDER BY ts LIMIT 1000)"))) {
            setError(error, sqliteError(QStringLiteral("Could not trim the oldest samples"), remove));
            return false;
        }
        if (remove.numRowsAffected() == 0) {
            break;
        }
        if (!vacuumAndCheckpoint()) {
            return false;
        }
    }

    if (databaseBytes() > maximumSizeBytes_) {
        setError(error, QStringLiteral("History database is above its configured size limit."));
        return false;
    }
    return true;
}

bool SessionRepository::execute(const QString& sql, QString* error) const {
    QSqlQuery query(database_);
    if (!query.exec(sql)) {
        setError(error, sqliteError(QStringLiteral("SQLite command failed"), query));
        return false;
    }
    return true;
}

void SessionRepository::setError(QString* target, const QString& message) const {
    if (target != nullptr) {
        *target = message;
    }
}

} // namespace ssm
