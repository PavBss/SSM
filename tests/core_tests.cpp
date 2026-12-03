#include "src/core/metrics.h"
#include "diagnostics/diagnostic_engine.h"
#include "monitoring/history_buffer.h"
#include "reporting/report_exporter.h"
#include "storage/session_repository.h"
#include "ui/process_table_model.h"
#include "ui/process_tree_model.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimeZone>

#include <cassert>
#include <cmath>

namespace {

void testSustainedCpuDiagnostic() {
    ssm::DiagnosticEngine engine;
    ssm::SystemSnapshot snapshot;
    const auto start = QDateTime::fromMSecsSinceEpoch(1'000'000, QTimeZone::utc());

    snapshot.timestamp = start;
    snapshot.cpuPercent = 95.0;
    assert(engine.consume(snapshot).empty());

    snapshot.timestamp = start.addSecs(9);
    assert(engine.consume(snapshot).empty());

    snapshot.timestamp = start.addSecs(10);
    auto events = engine.consume(snapshot);
    assert(events.size() == 1);
    assert(events.front().active);
    assert(events.front().durationMs == 10'000);

    snapshot.timestamp = start.addSecs(12);
    snapshot.cpuPercent = 40.0;
    events = engine.consume(snapshot);
    assert(events.size() == 1);
    assert(!events.front().active);
    assert(events.front().durationMs == 12'000);
}

void testSessionStorageRoundTrip() {
    QTemporaryDir directory;
    assert(directory.isValid());

    ssm::SessionRepository repository;
    QString error;
    assert(repository.open(directory.filePath(QStringLiteral("history.sqlite")), 16, 14, &error));

    const auto timestamp = QDateTime::fromMSecsSinceEpoch(2'000'000, QTimeZone::utc());
    const QString sessionId = repository.createSession(QStringLiteral("Round trip"), timestamp, &error);
    assert(!sessionId.isEmpty());

    ssm::SystemSnapshot snapshot;
    snapshot.timestamp = timestamp;
    snapshot.cpuPercent = 42.5;
    snapshot.perLogicalCpuPercent = {10.0, std::nullopt, 75.0};
    snapshot.memory.totalBytes = 16ULL * 1024ULL * 1024ULL * 1024ULL;
    snapshot.memory.availableBytes = 8ULL * 1024ULL * 1024ULL * 1024ULL;
    snapshot.disk.readBytesPerSecond = 1'024.0;
    snapshot.networkInterfaces.push_back({QStringLiteral("Ethernet"), QStringLiteral("Adapter"), true, 200.0, 100.0});
    ssm::ProcessSnapshot inaccessibleProcess;
    inaccessibleProcess.pid = 501;
    inaccessibleProcess.name = QStringLiteral("restricted.exe");
    snapshot.processes.push_back(inaccessibleProcess);
    assert(repository.appendSnapshot(sessionId, snapshot, &error));

    ssm::DiagnosticEvent event;
    event.id = QStringLiteral("event-1");
    event.rule = QStringLiteral("cpu.high");
    event.title = QStringLiteral("High CPU");
    event.description = QStringLiteral("Test event");
    event.recommendation = QStringLiteral("Review processes");
    event.severity = ssm::DiagnosticSeverity::Warning;
    event.startedAt = timestamp;
    event.durationMs = 5'000;
    event.active = true;
    assert(repository.upsertEvent(sessionId, event, &error));

    const auto sessions = repository.listSessions(&error);
    assert(sessions.size() == 1);
    assert(sessions.front().id == sessionId);
    const auto savedSnapshots = repository.readSession(sessionId, &error);
    assert(savedSnapshots.size() == 1);
    assert(savedSnapshots.front().cpuPercent.has_value());
    assert(std::abs(*savedSnapshots.front().cpuPercent - 42.5) < 0.001);
    assert(savedSnapshots.front().perLogicalCpuPercent.size() == 3);
    assert(!savedSnapshots.front().perLogicalCpuPercent[1].has_value());
    assert(savedSnapshots.front().networkInterfaces.size() == 1);
    assert(savedSnapshots.front().networkInterfaces.front().name == QStringLiteral("Ethernet"));
    assert(savedSnapshots.front().processes.size() == 1);
    assert(savedSnapshots.front().processes.front().path.isEmpty());
    const auto savedEvents = repository.readEvents(sessionId, &error);
    assert(savedEvents.size() == 1);
    assert(savedEvents.front().id == event.id);
    assert(savedEvents.front().durationMs == event.durationMs);
    repository.close();
}

void testHistoryIsBoundedAndOrdered() {
    ssm::HistoryBuffer history(2);
    const auto start = QDateTime::fromMSecsSinceEpoch(3'000'000, QTimeZone::utc());
    for (int i = 0; i < 3; ++i) {
        ssm::SystemSnapshot snapshot;
        snapshot.timestamp = start.addSecs(i);
        snapshot.cpuPercent = 10.0 + i;
        history.append(snapshot);
    }
    const auto points = history.points();
    assert(points.size() == 2);
    assert(points.front().timestamp == start.addSecs(1));
    assert(points.back().timestamp == start.addSecs(2));
    assert(points.front().cpuPercent.has_value());
    assert(std::abs(*points.front().cpuPercent - 11.0) < 0.001);
    history.setCapacity(1);
    const auto resized = history.points();
    assert(resized.size() == 1);
    assert(resized.front().timestamp == start.addSecs(2));
}

void testReportFormatsEscapeUserData() {
    QTemporaryDir directory;
    assert(directory.isValid());

    ssm::SessionRecord session;
    session.id = QStringLiteral("session-1");
    session.name = QStringLiteral("<img src=x>");
    session.startedAt = QDateTime::fromMSecsSinceEpoch(4'000'000, QTimeZone::utc());
    ssm::SystemSnapshot snapshot;
    snapshot.timestamp = session.startedAt;
    snapshot.cpuPercent = 35.0;
    ssm::ProcessSnapshot process;
    process.pid = 42;
    process.name = QStringLiteral("worker, \"blue\"");
    process.path = QStringLiteral("C:\\Program Files\\worker.exe");
    process.privateBytes = 1'024;
    snapshot.processes.push_back(process);
    QVector<ssm::SystemSnapshot> snapshots{snapshot};

    ssm::DiagnosticEvent event;
    event.id = QStringLiteral("event-1");
    event.rule = QStringLiteral("cpu.high");
    event.title = QStringLiteral("<script>title</script>");
    event.description = QStringLiteral("Evidence text");
    event.recommendation = QStringLiteral("Review the process");
    event.startedAt = session.startedAt;
    QVector<ssm::DiagnosticEvent> events{event};

    QString error;
    const QString jsonPath = directory.filePath(QStringLiteral("report.json"));
    assert(ssm::ReportExporter::exportSession(
        session, snapshots, events, jsonPath, ssm::ReportFormat::Json, &error));
    QFile jsonFile(jsonPath);
    assert(jsonFile.open(QIODevice::ReadOnly));
    const QJsonDocument json = QJsonDocument::fromJson(jsonFile.readAll());
    assert(json.isObject());
    assert(json.object().value(QStringLiteral("session")).toObject()
               .value(QStringLiteral("name")).toString() == session.name);
    assert(json.object().value(QStringLiteral("samples")).toArray().size() == 1);
    assert(json.object().value(QStringLiteral("events")).toArray().size() == 1);

    const QString htmlPath = directory.filePath(QStringLiteral("report.html"));
    assert(ssm::ReportExporter::exportSession(
        session, snapshots, events, htmlPath, ssm::ReportFormat::Html, &error));
    QFile htmlFile(htmlPath);
    assert(htmlFile.open(QIODevice::ReadOnly));
    const QByteArray html = htmlFile.readAll();
    assert(html.contains("&lt;img src=x&gt;"));
    assert(html.contains("&lt;script&gt;title&lt;/script&gt;"));
    assert(!html.contains("<img src=x>"));

    const QString csvPath = directory.filePath(QStringLiteral("report.csv"));
    assert(ssm::ReportExporter::exportSession(
        session, snapshots, events, csvPath, ssm::ReportFormat::Csv, &error));
    QFile csvFile(csvPath);
    assert(csvFile.open(QIODevice::ReadOnly));
    const QByteArray csv = csvFile.readAll();
    assert(csv.startsWith("timestamp_utc,cpu_percent"));
    assert(csv.contains("processes_json"));
}

void testProcessModelsShowRowsAndParentLinks() {
    ssm::ProcessSnapshot parent;
    parent.pid = 10;
    parent.name = QStringLiteral("parent.exe");
    ssm::ProcessSnapshot child;
    child.pid = 11;
    child.parentPid = 10;
    child.name = QStringLiteral("child.exe");
    const std::vector<ssm::ProcessSnapshot> processes{parent, child};

    ssm::ProcessTableModel table;
    table.setProcesses(processes);
    assert(table.rowCount() == 2);
    assert(table.data(table.index(1, ssm::ProcessTableModel::Pid)).toUInt() == 11);

    ssm::ProcessTreeModel tree;
    tree.setProcesses(processes);
    assert(tree.rowCount() == 1);
    const QModelIndex parentIndex = tree.index(0, 0);
    assert(tree.data(parentIndex).toString() == QStringLiteral("parent.exe"));
    assert(tree.rowCount(parentIndex) == 1);
    const QModelIndex childIndex = tree.index(0, 0, parentIndex);
    assert(tree.data(childIndex).toString() == QStringLiteral("child.exe"));
    assert(tree.parent(childIndex) == parentIndex);
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    using ssm::calculateCounterRate;
    using ssm::calculateCpuPercent;

    const auto rate = calculateCounterRate(2000, 1000, 2.0);
    assert(rate.has_value() && std::abs(*rate - 500.0) < 0.001);
    assert(!calculateCounterRate(900, 1000, 1.0).has_value());
    assert(!calculateCounterRate(1100, 1000, 0.0).has_value());
    assert(!calculateCounterRate(1100, 1000, -1.0).has_value());

    const auto cpu = calculateCpuPercent(25, 100);
    assert(cpu.has_value() && std::abs(*cpu - 75.0) < 0.001);
    assert(!calculateCpuPercent(0, 0).has_value());
    assert(!calculateCpuPercent(101, 100).has_value());

    testSustainedCpuDiagnostic();
    testSessionStorageRoundTrip();
    testHistoryIsBoundedAndOrdered();
    testReportFormatsEscapeUserData();
    testProcessModelsShowRowsAndParentLinks();
}
