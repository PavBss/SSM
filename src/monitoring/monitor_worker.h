#pragma once

#include "core/diagnostic_event.h"
#include "core/system_snapshot.h"
#include "diagnostics/diagnostic_engine.h"
#include "platform/windows/system_collector.h"
#include "storage/session_repository.h"

#include <QObject>
#include <QTimer>
#include <QVector>

#include <memory>

namespace ssm {

class MonitorWorker final : public QObject {
    Q_OBJECT

public:
    MonitorWorker(QString databasePath, int intervalMs, std::uint64_t maximumSizeMiB,
                  int retentionDays, QObject* parent = nullptr);

public slots:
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

private slots:
    void collectOnce();

private:
    [[nodiscard]] bool beginSession(const QString& name);

    QString databasePath_;
    QString sessionId_;
    QString sessionName_;
    int intervalMs_ = 1000;
    std::uint64_t maximumSizeMiB_ = 512;
    int retentionDays_ = 30;
    QTimer* timer_ = nullptr;
    std::unique_ptr<WindowsSystemCollector> collector_;
    SessionRepository repository_;
    DiagnosticEngine diagnostics_;
};

} // namespace ssm
