#pragma once

#include "core/diagnostic_event.h"
#include "core/system_snapshot.h"

#include <QObject>
#include <QThread>
#include <QVector>

namespace ssm {

class MonitorWorker;

class MonitoringEngine final : public QObject {
    Q_OBJECT

public:
    explicit MonitoringEngine(QString databasePath, int intervalMs = 1000,
                              std::uint64_t maximumSizeMiB = 512, int retentionDays = 30,
                              QObject* parent = nullptr);
    ~MonitoringEngine() override;

    void start();
    void stop();
    void setInterval(int intervalMs);
    void setStoragePolicy(int maximumSizeMiB, int retentionDays);
    void startNewSession(const QString& name);

signals:
    void snapshotReady(ssm::SystemSnapshot snapshot);
    void diagnosticEventsReady(QVector<ssm::DiagnosticEvent> events);
    void sessionChanged(QString sessionId, QString sessionName);
    void recordingChanged(bool recording);
    void errorOccurred(QString message);

private:
    QThread thread_;
    MonitorWorker* worker_ = nullptr;
};

} // namespace ssm
