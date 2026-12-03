#include "monitoring_engine.h"

#include "monitor_worker.h"

#include <QMetaObject>

#include <utility>

namespace ssm {

MonitoringEngine::MonitoringEngine(QString databasePath, int intervalMs, std::uint64_t maximumSizeMiB,
                                   int retentionDays, QObject* parent)
    : QObject(parent), worker_(new MonitorWorker(
          std::move(databasePath), intervalMs, maximumSizeMiB, retentionDays)) {
    qRegisterMetaType<ssm::SystemSnapshot>("ssm::SystemSnapshot");
    qRegisterMetaType<ssm::DiagnosticEvent>("ssm::DiagnosticEvent");
    qRegisterMetaType<QVector<ssm::DiagnosticEvent>>("QVector<ssm::DiagnosticEvent>");
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(worker_, &MonitorWorker::snapshotReady, this, &MonitoringEngine::snapshotReady);
    connect(worker_, &MonitorWorker::diagnosticEventsReady, this, &MonitoringEngine::diagnosticEventsReady);
    connect(worker_, &MonitorWorker::sessionChanged, this, &MonitoringEngine::sessionChanged);
    connect(worker_, &MonitorWorker::recordingChanged, this, &MonitoringEngine::recordingChanged);
    connect(worker_, &MonitorWorker::errorOccurred, this, &MonitoringEngine::errorOccurred);
    thread_.setObjectName(QStringLiteral("SSM monitoring"));
    thread_.start();
}

MonitoringEngine::~MonitoringEngine() {
    if (thread_.isRunning()) {
        QMetaObject::invokeMethod(worker_, "stop", Qt::BlockingQueuedConnection);
        thread_.quit();
        thread_.wait();
    }
}

void MonitoringEngine::start() {
    QMetaObject::invokeMethod(worker_, "start", Qt::QueuedConnection);
}

void MonitoringEngine::stop() {
    QMetaObject::invokeMethod(worker_, "stop", Qt::QueuedConnection);
}

void MonitoringEngine::setInterval(int intervalMs) {
    QMetaObject::invokeMethod(worker_, "setInterval", Qt::QueuedConnection, Q_ARG(int, intervalMs));
}

void MonitoringEngine::setStoragePolicy(int maximumSizeMiB, int retentionDays) {
    QMetaObject::invokeMethod(worker_, "setStoragePolicy", Qt::QueuedConnection,
                              Q_ARG(int, maximumSizeMiB), Q_ARG(int, retentionDays));
}

void MonitoringEngine::startNewSession(const QString& name) {
    QMetaObject::invokeMethod(
        worker_, "startNewSession", Qt::QueuedConnection, Q_ARG(QString, name));
}

} // namespace ssm
