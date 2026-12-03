#include "report_exporter.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <cmath>

namespace ssm {
namespace {

QJsonValue jsonValue(const std::optional<double>& value) {
    return value.has_value() ? QJsonValue(*value) : QJsonValue(QJsonValue::Null);
}

QJsonValue jsonValue(const std::optional<std::uint64_t>& value) {
    return value.has_value()
        ? QJsonValue(QString::number(static_cast<qulonglong>(*value)))
        : QJsonValue(QJsonValue::Null);
}

QString timestamp(const QDateTime& value) {
    return value.isValid() ? value.toUTC().toString(Qt::ISODateWithMs) : QStringLiteral("N/A");
}

QString severityName(DiagnosticSeverity severity) {
    switch (severity) {
    case DiagnosticSeverity::Information:
        return QStringLiteral("Information");
    case DiagnosticSeverity::Warning:
        return QStringLiteral("Warning");
    case DiagnosticSeverity::Critical:
        return QStringLiteral("Critical");
    }
    return QStringLiteral("N/A");
}

QString optionalNumber(const std::optional<double>& value) {
    if (!value.has_value() || !std::isfinite(*value)) {
        return QStringLiteral("N/A");
    }
    return QString::number(*value, 'g', 15);
}

QString optionalBytes(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? QString::number(static_cast<qulonglong>(*value)) : QStringLiteral("N/A");
}

QJsonArray doubleArray(const std::vector<std::optional<double>>& values) {
    QJsonArray result;
    for (const auto& value : values) {
        result.append(jsonValue(value));
    }
    return result;
}

QJsonObject processJson(const ProcessSnapshot& process) {
    return {
        {QStringLiteral("pid"), static_cast<qint64>(process.pid)},
        {QStringLiteral("ppid"), static_cast<qint64>(process.parentPid)},
        {QStringLiteral("creation_time_100ns"), QString::number(static_cast<qulonglong>(process.creationTime100ns))},
        {QStringLiteral("name"), process.name},
        {QStringLiteral("path"), process.path},
        {QStringLiteral("cpu_percent"), jsonValue(process.cpuPercent)},
        {QStringLiteral("working_set_bytes"), jsonValue(process.workingSetBytes)},
        {QStringLiteral("private_bytes"), jsonValue(process.privateBytes)},
        {QStringLiteral("read_bytes"), jsonValue(process.readBytes)},
        {QStringLiteral("write_bytes"), jsonValue(process.writeBytes)},
        {QStringLiteral("threads"), process.threadCount.has_value()
             ? QJsonValue(static_cast<qint64>(*process.threadCount)) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("handles"), process.handleCount.has_value()
             ? QJsonValue(static_cast<qint64>(*process.handleCount)) : QJsonValue(QJsonValue::Null)}};
}

QJsonObject snapshotJson(const SystemSnapshot& snapshot) {
    QJsonArray volumes;
    for (const auto& volume : snapshot.disk.volumes) {
        volumes.append(QJsonObject{
            {QStringLiteral("name"), volume.name},
            {QStringLiteral("total_bytes"), jsonValue(volume.totalBytes)},
            {QStringLiteral("free_bytes"), jsonValue(volume.freeBytes)}});
    }
    QJsonArray engines;
    for (const auto& engine : snapshot.gpu.engines) {
        engines.append(QJsonObject{
            {QStringLiteral("name"), engine.name},
            {QStringLiteral("utilization_percent"), jsonValue(engine.utilizationPercent)}});
    }
    QJsonArray adapters;
    for (const auto& adapter : snapshot.gpu.adapters) {
        adapters.append(QJsonObject{
            {QStringLiteral("name"), adapter.name},
            {QStringLiteral("dedicated_total_bytes"), QString::number(static_cast<qulonglong>(adapter.dedicatedTotalBytes))},
            {QStringLiteral("shared_total_bytes"), QString::number(static_cast<qulonglong>(adapter.sharedTotalBytes))},
            {QStringLiteral("current_process_dedicated_bytes"), jsonValue(adapter.currentProcessDedicatedBytes)},
            {QStringLiteral("current_process_shared_bytes"), jsonValue(adapter.currentProcessSharedBytes)}});
    }
    QJsonArray network;
    for (const auto& interface : snapshot.networkInterfaces) {
        network.append(QJsonObject{
            {QStringLiteral("name"), interface.name},
            {QStringLiteral("description"), interface.description},
            {QStringLiteral("operational"), interface.operational},
            {QStringLiteral("receive_bytes_per_second"), jsonValue(interface.receiveBytesPerSecond)},
            {QStringLiteral("send_bytes_per_second"), jsonValue(interface.sendBytesPerSecond)}});
    }
    QJsonArray processes;
    for (const auto& process : snapshot.processes) {
        processes.append(processJson(process));
    }
    QJsonArray collectorErrors;
    for (const QString& error : snapshot.collectorErrors) {
        collectorErrors.append(error);
    }

    return {
        {QStringLiteral("timestamp_utc"), timestamp(snapshot.timestamp)},
        {QStringLiteral("cpu_percent"), jsonValue(snapshot.cpuPercent)},
        {QStringLiteral("per_logical_cpu_percent"), doubleArray(snapshot.perLogicalCpuPercent)},
        {QStringLiteral("processor"), QJsonObject{
             {QStringLiteral("model"), snapshot.processor.model},
             {QStringLiteral("architecture"), snapshot.processor.architecture},
             {QStringLiteral("cores"), static_cast<qint64>(snapshot.processor.coreCount)},
             {QStringLiteral("logical_processors"), static_cast<qint64>(snapshot.processor.logicalProcessorCount)}}},
        {QStringLiteral("memory"), QJsonObject{
             {QStringLiteral("total_bytes"), jsonValue(snapshot.memory.totalBytes)},
             {QStringLiteral("used_bytes"), jsonValue(snapshot.memory.usedBytes)},
             {QStringLiteral("available_bytes"), jsonValue(snapshot.memory.availableBytes)},
             {QStringLiteral("commit_bytes"), jsonValue(snapshot.memory.commitBytes)},
             {QStringLiteral("commit_limit_bytes"), jsonValue(snapshot.memory.commitLimitBytes)},
             {QStringLiteral("kernel_paged_bytes"), jsonValue(snapshot.memory.kernelPagedBytes)},
             {QStringLiteral("kernel_nonpaged_bytes"), jsonValue(snapshot.memory.kernelNonPagedBytes)}}},
        {QStringLiteral("disk"), QJsonObject{
             {QStringLiteral("read_bytes_per_second"), jsonValue(snapshot.disk.readBytesPerSecond)},
             {QStringLiteral("write_bytes_per_second"), jsonValue(snapshot.disk.writeBytesPerSecond)},
             {QStringLiteral("active_percent"), jsonValue(snapshot.disk.activePercent)},
             {QStringLiteral("volumes"), volumes}}},
        {QStringLiteral("gpu"), QJsonObject{
             {QStringLiteral("dedicated_bytes_in_use"), jsonValue(snapshot.gpu.dedicatedBytes)},
             {QStringLiteral("shared_bytes_in_use"), jsonValue(snapshot.gpu.sharedBytes)},
             {QStringLiteral("engines"), engines},
             {QStringLiteral("adapters"), adapters}}},
        {QStringLiteral("network_interfaces"), network},
        {QStringLiteral("processes"), processes},
        {QStringLiteral("collector_errors"), collectorErrors},
        {QStringLiteral("collection_duration_ms"), jsonValue(snapshot.collectionDurationMs)}};
}

QJsonObject eventJson(const DiagnosticEvent& event) {
    return {
        {QStringLiteral("id"), event.id},
        {QStringLiteral("rule"), event.rule},
        {QStringLiteral("title"), event.title},
        {QStringLiteral("description"), event.description},
        {QStringLiteral("recommendation"), event.recommendation},
        {QStringLiteral("severity"), severityName(event.severity)},
        {QStringLiteral("started_at_utc"), timestamp(event.startedAt)},
        {QStringLiteral("ended_at_utc"), event.endedAt.has_value()
             ? timestamp(*event.endedAt) : QStringLiteral("N/A")},
        {QStringLiteral("duration_ms"), QString::number(static_cast<qulonglong>(event.durationMs))},
        {QStringLiteral("active"), event.active}};
}

QByteArray jsonReport(
    const SessionRecord& session,
    const QVector<SystemSnapshot>& snapshots,
    const QVector<DiagnosticEvent>& events) {
    QJsonArray samples;
    for (const SystemSnapshot& snapshot : snapshots) {
        samples.append(snapshotJson(snapshot));
    }
    QJsonArray diagnostics;
    for (const DiagnosticEvent& event : events) {
        diagnostics.append(eventJson(event));
    }
    const QJsonObject document{
        {QStringLiteral("application"), QStringLiteral("Syntropic System Monitor")},
        {QStringLiteral("schema_version"), 1},
        {QStringLiteral("interpretation"), QStringLiteral(
             "Diagnostic patterns are observations and do not establish the cause of a performance issue.")},
        {QStringLiteral("session"), QJsonObject{
             {QStringLiteral("id"), session.id},
             {QStringLiteral("name"), session.name},
             {QStringLiteral("started_at_utc"), timestamp(session.startedAt)},
             {QStringLiteral("ended_at_utc"), session.endedAt.has_value()
                  ? timestamp(*session.endedAt) : QStringLiteral("N/A")}}},
        {QStringLiteral("samples"), samples},
        {QStringLiteral("events"), diagnostics}};
    return QJsonDocument(document).toJson(QJsonDocument::Indented);
}

QString csvCell(const QString& text) {
    QString escaped = text;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QByteArray csvReport(const QVector<SystemSnapshot>& snapshots) {
    QString output = QStringLiteral(
        "timestamp_utc,cpu_percent,memory_total_bytes,memory_used_bytes,memory_available_bytes,"
        "commit_bytes,commit_limit_bytes,disk_read_bytes_per_second,disk_write_bytes_per_second,"
        "disk_active_percent,gpu_dedicated_bytes,gpu_shared_bytes,receive_bytes_per_second,"
        "send_bytes_per_second,process_count,per_core_json,network_json,gpu_engines_json,processes_json\r\n");
    for (const SystemSnapshot& snapshot : snapshots) {
        double receive = 0.0;
        double send = 0.0;
        bool networkComplete = !snapshot.networkInterfaces.empty();
        QJsonArray network;
        for (const auto& interface : snapshot.networkInterfaces) {
            if (interface.operational) {
                if (!interface.receiveBytesPerSecond.has_value() || !interface.sendBytesPerSecond.has_value()) {
                    networkComplete = false;
                } else {
                    receive += *interface.receiveBytesPerSecond;
                    send += *interface.sendBytesPerSecond;
                }
            }
            network.append(QJsonObject{
                {QStringLiteral("name"), interface.name},
                {QStringLiteral("receive_bytes_per_second"), jsonValue(interface.receiveBytesPerSecond)},
                {QStringLiteral("send_bytes_per_second"), jsonValue(interface.sendBytesPerSecond)}});
        }
        QJsonArray cores = doubleArray(snapshot.perLogicalCpuPercent);
        QJsonArray engines;
        for (const auto& engine : snapshot.gpu.engines) {
            engines.append(QJsonObject{
                {QStringLiteral("name"), engine.name},
                {QStringLiteral("utilization_percent"), jsonValue(engine.utilizationPercent)}});
        }
        QJsonArray processes;
        for (const auto& process : snapshot.processes) {
            processes.append(processJson(process));
        }
        const auto row = QStringList{
            csvCell(timestamp(snapshot.timestamp)),
            csvCell(optionalNumber(snapshot.cpuPercent)),
            csvCell(optionalBytes(snapshot.memory.totalBytes)),
            csvCell(optionalBytes(snapshot.memory.usedBytes)),
            csvCell(optionalBytes(snapshot.memory.availableBytes)),
            csvCell(optionalBytes(snapshot.memory.commitBytes)),
            csvCell(optionalBytes(snapshot.memory.commitLimitBytes)),
            csvCell(optionalNumber(snapshot.disk.readBytesPerSecond)),
            csvCell(optionalNumber(snapshot.disk.writeBytesPerSecond)),
            csvCell(optionalNumber(snapshot.disk.activePercent)),
            csvCell(optionalBytes(snapshot.gpu.dedicatedBytes)),
            csvCell(optionalBytes(snapshot.gpu.sharedBytes)),
            csvCell(networkComplete ? QString::number(receive, 'g', 15) : QStringLiteral("N/A")),
            csvCell(networkComplete ? QString::number(send, 'g', 15) : QStringLiteral("N/A")),
            QString::number(snapshot.processes.size()),
            csvCell(QString::fromUtf8(QJsonDocument(cores).toJson(QJsonDocument::Compact))),
            csvCell(QString::fromUtf8(QJsonDocument(network).toJson(QJsonDocument::Compact))),
            csvCell(QString::fromUtf8(QJsonDocument(engines).toJson(QJsonDocument::Compact))),
            csvCell(QString::fromUtf8(QJsonDocument(processes).toJson(QJsonDocument::Compact)))};
        output += row.join(QLatin1Char(','));
        output += QStringLiteral("\r\n");
    }
    return output.toUtf8();
}

QString memorySummary(const SystemSnapshot& snapshot) {
    if (!snapshot.memory.usedBytes.has_value() || !snapshot.memory.totalBytes.has_value()) {
        return QStringLiteral("N/A");
    }
    return QStringLiteral("%1 / %2 bytes")
        .arg(static_cast<qulonglong>(*snapshot.memory.usedBytes))
        .arg(static_cast<qulonglong>(*snapshot.memory.totalBytes));
}

QString htmlReport(
    const SessionRecord& session,
    const QVector<SystemSnapshot>& snapshots,
    const QVector<DiagnosticEvent>& events) {
    QString html = QStringLiteral(
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>SSM diagnostic report</title>"
        "<style>body{font-family:Segoe UI,Arial,sans-serif;max-width:1200px;margin:2rem auto;padding:0 1rem;color:#20242a}"
        "table{border-collapse:collapse;width:100%;margin:1rem 0}th,td{border:1px solid #ccd2da;padding:.45rem;text-align:left}"
        "th{background:#edf1f5}code{white-space:pre-wrap}</style></head><body>");
    html += QStringLiteral("<h1>Syntropic System Monitor report</h1><p><strong>Session:</strong> %1</p>")
                .arg(session.name.toHtmlEscaped());
    html += QStringLiteral("<p><strong>Started:</strong> %1 &nbsp; <strong>Ended:</strong> %2</p>")
                .arg(timestamp(session.startedAt).toHtmlEscaped(),
                     (session.endedAt.has_value() ? timestamp(*session.endedAt) : QStringLiteral("N/A")).toHtmlEscaped());
    html += QStringLiteral("<p>Diagnostic patterns are observations and do not establish a confirmed cause.</p>");
    html += QStringLiteral("<h2>Samples (%1)</h2>").arg(snapshots.size());
    if (snapshots.isEmpty()) {
        html += QStringLiteral("<p>No samples were recorded in this session.</p>");
    } else {
        html += QStringLiteral("<table><thead><tr><th>Time (UTC)</th><th>CPU</th><th>Memory</th>"
                               "<th>Disk active</th><th>GPU dedicated</th><th>Processes</th></tr></thead><tbody>");
        for (const SystemSnapshot& snapshot : snapshots) {
            html += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td></tr>")
                        .arg(timestamp(snapshot.timestamp).toHtmlEscaped(),
                             optionalNumber(snapshot.cpuPercent).toHtmlEscaped(),
                             memorySummary(snapshot).toHtmlEscaped(),
                             optionalNumber(snapshot.disk.activePercent).toHtmlEscaped(),
                             optionalBytes(snapshot.gpu.dedicatedBytes).toHtmlEscaped())
                        .arg(snapshot.processes.size());
        }
        html += QStringLiteral("</tbody></table>");
    }
    html += QStringLiteral("<h2>Diagnostic events (%1)</h2>").arg(events.size());
    if (events.isEmpty()) {
        html += QStringLiteral("<p>No diagnostic events were recorded.</p>");
    } else {
        html += QStringLiteral("<table><thead><tr><th>Severity</th><th>Started (UTC)</th><th>Duration</th>"
                               "<th>Event</th><th>Evidence</th><th>Recommendation</th></tr></thead><tbody>");
        for (const DiagnosticEvent& event : events) {
            html += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3 ms</td><td>%4</td><td>%5</td><td>%6</td></tr>")
                        .arg(severityName(event.severity).toHtmlEscaped(),
                             timestamp(event.startedAt).toHtmlEscaped(),
                             QString::number(static_cast<qulonglong>(event.durationMs)),
                             event.title.toHtmlEscaped(), event.description.toHtmlEscaped(),
                             event.recommendation.toHtmlEscaped());
        }
        html += QStringLiteral("</tbody></table>");
    }
    html += QStringLiteral("</body></html>");
    return html;
}

bool writeAtomically(const QString& path, const QByteArray& data, QString* error) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not create report file: %1").arg(file.errorString());
        }
        return false;
    }
    const qint64 written = file.write(data);
    if (written != data.size()) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not write the complete report: %1").arg(file.errorString());
        }
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not finalize report file: %1").arg(file.errorString());
        }
        return false;
    }
    return true;
}

} // namespace

bool ReportExporter::exportSession(
    const SessionRecord& session,
    const QVector<SystemSnapshot>& snapshots,
    const QVector<DiagnosticEvent>& events,
    const QString& filePath,
    ReportFormat format,
    QString* error) {
    if (session.id.isEmpty() || !session.startedAt.isValid() || filePath.trimmed().isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("A session, start time and output path are required.");
        }
        return false;
    }

    QByteArray data;
    switch (format) {
    case ReportFormat::Json:
        data = jsonReport(session, snapshots, events);
        break;
    case ReportFormat::Csv:
        data = csvReport(snapshots);
        break;
    case ReportFormat::Html:
        data = htmlReport(session, snapshots, events).toUtf8();
        break;
    default:
        if (error != nullptr) {
            *error = QStringLiteral("Unsupported report format.");
        }
        return false;
    }
    return writeAtomically(filePath, data, error);
}

} // namespace ssm
