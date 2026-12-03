#include "monitor_worker.h"

#include <QDateTime>

#include <algorithm>
#include <utility>

namespace ssm {

MonitorWorker::MonitorWorker(QString databasePath, int intervalMs, std::uint64_t maximumSizeMiB,
                             int retentionDays, QObject* parent)
    : QObject(parent), databasePath_(std::move(databasePath)),
      intervalMs_(std::clamp(intervalMs, 500, 5000)),
      maximumSizeMiB_(maximumSizeMiB), retentionDays_(retentionDays) {}

void MonitorWorker::start() {
    if (timer_ != nullptr && timer_->isActive()) {
        return;
    }
    if (!repository_.isOpen()) {
        QString error;
        if (!repository_.open(databasePath_, maximumSizeMiB_, retentionDays_, &error)) {
            emit errorOccurred(error);
            emit recordingChanged(false);
            return;
        }
    }
    if (!collector_) {
        collector_ = std::make_unique<WindowsSystemCollector>();
    }
    const QString name = QStringLiteral("Session %1")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    if (!beginSession(name)) {
        emit recordingChanged(false);
        return;
    }
    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::CoarseTimer);
    timer_->setInterval(intervalMs_);
    connect(timer_, &QTimer::timeout, this, &MonitorWorker::collectOnce);
    timer_->start();
    emit recordingChanged(true);
    collectOnce();
}

void MonitorWorker::stop() {
    if (timer_ != nullptr) {
        timer_->stop();
        timer_->deleteLater();
        timer_ = nullptr;
    }
    if (!sessionId_.isEmpty()) {
        QString error;
        if (!repository_.closeSession(sessionId_, QDateTime::currentDateTimeUtc(), &error)) {
            emit errorOccurred(error);
        }
        sessionId_.clear();
        sessionName_.clear();
        emit sessionChanged({}, {});
    }
    emit recordingChanged(false);
}

void MonitorWorker::setInterval(int intervalMs) {
    if (intervalMs < 500 || intervalMs > 5000) {
        emit errorOccurred(QStringLiteral("Collection interval must be between 500 and 5000 ms."));
        return;
    }
    intervalMs_ = intervalMs;
    if (timer_ != nullptr) {
        timer_->setInterval(intervalMs_);
    }
}

void MonitorWorker::setStoragePolicy(int maximumSizeMiB, int retentionDays) {
    if (maximumSizeMiB < 16 || maximumSizeMiB > 4096 || retentionDays < 1 || retentionDays > 3650) {
        emit errorOccurred(QStringLiteral("Database limit must be 16–4096 MiB and retention 1–3650 days."));
        return;
    }
    maximumSizeMiB_ = static_cast<std::uint64_t>(maximumSizeMiB);
    retentionDays_ = retentionDays;
    if (repository_.isOpen()) {
        QString error;
        if (!repository_.setRetentionPolicy(maximumSizeMiB_, retentionDays_, &error)) {
            emit errorOccurred(error);
        }
    }
}

void MonitorWorker::startNewSession(const QString& name) {
    if (repository_.isOpen() && !sessionId_.isEmpty()) {
        QString error;
        if (!repository_.closeSession(sessionId_, QDateTime::currentDateTimeUtc(), &error)) {
            emit errorOccurred(error);
            return;
        }
        sessionId_.clear();
    }
    if (!repository_.isOpen()) {
        QString error;
        if (!repository_.open(databasePath_, maximumSizeMiB_, retentionDays_, &error)) {
            emit errorOccurred(error);
            emit recordingChanged(false);
            return;
        }
    }
    if (!collector_) {
        collector_ = std::make_unique<WindowsSystemCollector>();
    }
    if (!beginSession(name.trimmed().isEmpty() ? QStringLiteral("Session") : name.trimmed())) {
        emit recordingChanged(false);
        return;
    }
    diagnostics_.reset();
    if (timer_ == nullptr) {
        timer_ = new QTimer(this);
        timer_->setTimerType(Qt::CoarseTimer);
        timer_->setInterval(intervalMs_);
        connect(timer_, &QTimer::timeout, this, &MonitorWorker::collectOnce);
    }
    timer_->start();
    emit recordingChanged(true);
    collectOnce();
}

void MonitorWorker::collectOnce() {
    if (!collector_ || sessionId_.isEmpty()) {
        return;
    }
    SystemSnapshot snapshot = collector_->collect();
    QString error;
    if (!repository_.appendSnapshot(sessionId_, snapshot, &error)) {
        emit errorOccurred(QStringLiteral("Sample was not recorded: %1").arg(error));
    }

    QVector<DiagnosticEvent> events;
    const auto detected = diagnostics_.consume(snapshot);
    events.reserve(static_cast<qsizetype>(detected.size()));
    for (const DiagnosticEvent& event : detected) {
        events.push_back(event);
        if (!repository_.upsertEvent(sessionId_, event, &error)) {
            emit errorOccurred(QStringLiteral("Diagnostic event was not recorded: %1").arg(error));
        }
    }
    emit snapshotReady(std::move(snapshot));
    if (!events.isEmpty()) {
        emit diagnosticEventsReady(std::move(events));
    }
}

bool MonitorWorker::beginSession(const QString& name) {
    QString error;
    const QDateTime startedAt = QDateTime::currentDateTimeUtc();
    const QString id = repository_.createSession(name, startedAt, &error);
    if (id.isEmpty()) {
        emit errorOccurred(error);
        return false;
    }
    sessionId_ = id;
    sessionName_ = name;
    emit sessionChanged(sessionId_, sessionName_);
    return true;
}

} // namespace ssm
