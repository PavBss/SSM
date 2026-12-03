#include "diagnostic_engine.h"

#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ssm {
namespace {

QString processIdentity(const ProcessSnapshot& process) {
    return QStringLiteral("%1@%2").arg(process.pid).arg(process.creationTime100ns);
}

std::optional<double> percentOf(std::uint64_t part, std::uint64_t total) {
    if (total == 0) {
        return std::nullopt;
    }
    const double percent = static_cast<double>(part) / static_cast<double>(total) * 100.0;
    if (!std::isfinite(percent)) {
        return std::nullopt;
    }
    return percent;
}

} // namespace

DiagnosticEngine::DiagnosticEngine(DiagnosticThresholds thresholds)
    : thresholds_(std::move(thresholds)) {}

void DiagnosticEngine::updateRule(
    const QString& key,
    const std::optional<bool>& condition,
    const QString& rule,
    const QString& title,
    const QString& description,
    const QString& recommendation,
    DiagnosticSeverity severity,
    std::uint64_t sustainedMs,
    const QDateTime& timestamp,
    std::vector<DiagnosticEvent>& output,
    std::optional<QDateTime> startOverride) {
    if (!condition.has_value() || !timestamp.isValid()) {
        return;
    }

    auto it = rules_.find(key);
    if (!*condition) {
        if (it == rules_.end()) {
            return;
        }
        if (it->event.has_value()) {
            DiagnosticEvent event = *it->event;
            event.active = false;
            event.endedAt = timestamp;
            event.durationMs = static_cast<std::uint64_t>(
                std::max<qint64>(0, event.startedAt.msecsTo(timestamp)));
            output.push_back(event);
        }
        rules_.erase(it);
        return;
    }

    if (it == rules_.end()) {
        RuleState state;
        state.conditionSince = startOverride.value_or(timestamp);
        it = rules_.insert(key, std::move(state));
    }

    const qint64 elapsed = it->conditionSince.msecsTo(timestamp);
    if (elapsed < 0) {
        return;
    }

    if (!it->event.has_value()) {
        if (static_cast<std::uint64_t>(elapsed) < sustainedMs) {
            return;
        }
        DiagnosticEvent event;
        event.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        event.rule = rule;
        event.title = title;
        event.description = description;
        event.recommendation = recommendation;
        event.severity = severity;
        event.startedAt = it->conditionSince;
        event.durationMs = static_cast<std::uint64_t>(elapsed);
        event.active = true;
        it->event = event;
        output.push_back(event);
        return;
    }

    it->event->title = title;
    it->event->description = description;
    it->event->recommendation = recommendation;
    it->event->severity = severity;
    it->event->durationMs = static_cast<std::uint64_t>(elapsed);
    it->event->active = true;
    output.push_back(*it->event);
}

std::optional<QDateTime> DiagnosticEngine::growthStart(
    const QString& identity,
    const ProcessSnapshot& process,
    const QDateTime& timestamp) {
    if (!process.privateBytes.has_value() || !timestamp.isValid()) {
        return std::nullopt;
    }

    auto& points = growthHistory_[identity];
    if (points.isEmpty() || points.back().timestamp.msecsTo(timestamp) >= 5'000) {
        points.push_back({timestamp, *process.privateBytes});
    }

    const QDateTime windowStart = timestamp.addMSecs(-static_cast<qint64>(thresholds_.growthWindowMs));
    while (!points.isEmpty() && points.front().timestamp < windowStart) {
        points.removeFirst();
    }
    if (points.size() < 5 || points.front().timestamp.msecsTo(points.back().timestamp) <
                                  static_cast<qint64>(thresholds_.growthWindowMs)) {
        return std::nullopt;
    }

    const std::uint64_t first = points.front().privateBytes;
    const std::uint64_t last = points.back().privateBytes;
    if (last <= first || last - first < thresholds_.growthMinimumBytes) {
        return std::nullopt;
    }

    const double durationMinutes = static_cast<double>(
        points.front().timestamp.msecsTo(points.back().timestamp)) / 60'000.0;
    const double rateBytesPerMinute = static_cast<double>(last - first) / durationMinutes;
    if (!std::isfinite(rateBytesPerMinute) || rateBytesPerMinute < thresholds_.growthMinimumBytesPerMinute) {
        return std::nullopt;
    }

    int decreases = 0;
    for (qsizetype i = 1; i < points.size(); ++i) {
        if (points[i].privateBytes < points[i - 1].privateBytes) {
            ++decreases;
        }
    }
    const qsizetype maximumDecreaseCount = std::max<qsizetype>(1, (points.size() - 1) / 5);
    if (static_cast<qsizetype>(decreases) > maximumDecreaseCount) {
        return std::nullopt;
    }
    return points.front().timestamp;
}

std::vector<DiagnosticEvent> DiagnosticEngine::consume(const SystemSnapshot& snapshot) {
    std::vector<DiagnosticEvent> output;
    const QDateTime& timestamp = snapshot.timestamp;
    if (!timestamp.isValid()) {
        return output;
    }

    const std::optional<bool> highCpu = snapshot.cpuPercent.has_value()
        ? std::optional<bool>(*snapshot.cpuPercent >= thresholds_.highCpuPercent)
        : std::nullopt;
    const double cpuValue = snapshot.cpuPercent.value_or(0.0);
    updateRule(
        QStringLiteral("cpu.high"), highCpu, QStringLiteral("cpu.high"),
        QStringLiteral("Sustained high CPU usage"),
        QStringLiteral("Total CPU usage is %1%.").arg(cpuValue, 0, 'f', 1),
        QStringLiteral("Inspect the busiest processes and compare their activity with the timeline."),
        cpuValue >= 98.0 ? DiagnosticSeverity::Critical : DiagnosticSeverity::Warning,
        thresholds_.highCpuDurationMs, timestamp, output);

    std::optional<double> availablePercent;
    if (snapshot.memory.totalBytes.has_value() && snapshot.memory.availableBytes.has_value() &&
        *snapshot.memory.availableBytes <= *snapshot.memory.totalBytes) {
        availablePercent = percentOf(*snapshot.memory.availableBytes, *snapshot.memory.totalBytes);
    }
    const std::optional<bool> lowMemory = availablePercent.has_value()
        ? std::optional<bool>(*availablePercent < thresholds_.lowAvailableMemoryPercent)
        : std::nullopt;
    updateRule(
        QStringLiteral("memory.low_available"), lowMemory, QStringLiteral("memory.low_available"),
        QStringLiteral("Low available memory"),
        QStringLiteral("Available physical memory is %1% of total.")
            .arg(availablePercent.value_or(0.0), 0, 'f', 1),
        QStringLiteral("Review working sets of the largest processes and check whether pressure persists."),
        availablePercent.value_or(100.0) < 5.0 ? DiagnosticSeverity::Critical : DiagnosticSeverity::Warning,
        thresholds_.memoryPressureDurationMs, timestamp, output);

    std::optional<double> commitPercent;
    if (snapshot.memory.commitBytes.has_value() && snapshot.memory.commitLimitBytes.has_value()) {
        commitPercent = percentOf(*snapshot.memory.commitBytes, *snapshot.memory.commitLimitBytes);
    }
    const std::optional<bool> highCommit = commitPercent.has_value()
        ? std::optional<bool>(*commitPercent >= thresholds_.highCommitPercent)
        : std::nullopt;
    updateRule(
        QStringLiteral("memory.commit_high"), highCommit, QStringLiteral("memory.commit_high"),
        QStringLiteral("High commit charge"),
        QStringLiteral("Commit charge is %1% of the current commit limit.")
            .arg(commitPercent.value_or(0.0), 0, 'f', 1),
        QStringLiteral("Review private memory use and system page-file capacity."),
        commitPercent.value_or(0.0) >= 98.0 ? DiagnosticSeverity::Critical : DiagnosticSeverity::Warning,
        thresholds_.memoryPressureDurationMs, timestamp, output);

    const std::optional<bool> highDisk = snapshot.disk.activePercent.has_value()
        ? std::optional<bool>(*snapshot.disk.activePercent >= thresholds_.highDiskActivityPercent)
        : std::nullopt;
    updateRule(
        QStringLiteral("disk.active_high"), highDisk, QStringLiteral("disk.active_high"),
        QStringLiteral("Sustained high disk activity"),
        QStringLiteral("Disk active time is %1%.")
            .arg(snapshot.disk.activePercent.value_or(0.0), 0, 'f', 1),
        QStringLiteral("Compare disk throughput and process I/O over the same time range."),
        snapshot.disk.activePercent.value_or(0.0) >= 98.0
            ? DiagnosticSeverity::Critical : DiagnosticSeverity::Warning,
        thresholds_.highDiskDurationMs, timestamp, output);

    QSet<QString> currentProcessIdentities;
    currentProcessIdentities.reserve(static_cast<qsizetype>(snapshot.processes.size()));
    for (const ProcessSnapshot& process : snapshot.processes) {
        const QString identity = processIdentity(process);
        currentProcessIdentities.insert(identity);

        if (process.cpuPercent.has_value()) {
            const QString key = QStringLiteral("process.cpu:%1").arg(identity);
            const bool high = *process.cpuPercent >= thresholds_.processCpuPercent;
            updateRule(
                key, high, QStringLiteral("process.cpu"),
                QStringLiteral("High CPU use: %1").arg(process.name),
                QStringLiteral("Process %1 (PID %2) uses %3% of total system CPU capacity.")
                    .arg(process.name).arg(process.pid).arg(*process.cpuPercent, 0, 'f', 1),
                QStringLiteral("Check the process path and its recent activity before taking action."),
                DiagnosticSeverity::Warning, thresholds_.processOutlierDurationMs, timestamp, output);
            processRuleIdentities_.insert(key, identity);
        }

        if (process.privateBytes.has_value() && snapshot.memory.totalBytes.has_value()) {
            const auto percent = percentOf(*process.privateBytes, *snapshot.memory.totalBytes);
            const QString key = QStringLiteral("process.memory:%1").arg(identity);
            const std::optional<bool> large = percent.has_value()
                ? std::optional<bool>(*percent >= thresholds_.processPrivateMemoryPercent)
                : std::nullopt;
            updateRule(
                key, large, QStringLiteral("process.memory"),
                QStringLiteral("Large private memory use: %1").arg(process.name),
                QStringLiteral("Process %1 (PID %2) uses %3 MiB of private memory (%4% of physical RAM).")
                    .arg(process.name).arg(process.pid)
                    .arg(static_cast<double>(*process.privateBytes) / (1024.0 * 1024.0), 0, 'f', 1)
                    .arg(percent.value_or(0.0), 0, 'f', 1),
                QStringLiteral("Check whether the workload is expected and compare repeated samples."),
                DiagnosticSeverity::Warning, thresholds_.processOutlierDurationMs, timestamp, output);
            processRuleIdentities_.insert(key, identity);
        }

        const auto start = growthStart(identity, process, timestamp);
        std::optional<bool> growing;
        if (process.privateBytes.has_value()) {
            growing = start.has_value();
        }
        const QString leakKey = QStringLiteral("process.growth:%1").arg(identity);
        const QString growthDescription = process.privateBytes.has_value()
            ? QStringLiteral("Private memory for %1 (PID %2) is %3 MiB and has grown consistently over five minutes. This can indicate a leak, but does not prove one.")
                  .arg(process.name).arg(process.pid)
                  .arg(static_cast<double>(*process.privateBytes) / (1024.0 * 1024.0), 0, 'f', 1)
            : QString();
        updateRule(
            leakKey, growing, QStringLiteral("process.growth"),
            QStringLiteral("Possible memory growth: %1").arg(process.name), growthDescription,
            QStringLiteral("Compare longer samples and check whether the process releases memory after its workload."),
            DiagnosticSeverity::Information, 0, timestamp, output, start);
        processRuleIdentities_.insert(leakKey, identity);
    }

    QStringList disappearedRules;
    for (auto it = processRuleIdentities_.cbegin(); it != processRuleIdentities_.cend(); ++it) {
        if (!currentProcessIdentities.contains(it.value())) {
            disappearedRules.append(it.key());
        }
    }
    for (const QString& key : disappearedRules) {
        updateRule(key, false, {}, {}, {}, {}, DiagnosticSeverity::Information, 0, timestamp, output);
        processRuleIdentities_.remove(key);
    }
    for (auto it = growthHistory_.begin(); it != growthHistory_.end();) {
        if (!currentProcessIdentities.contains(it.key())) {
            it = growthHistory_.erase(it);
        } else {
            ++it;
        }
    }
    return output;
}

void DiagnosticEngine::reset() {
    rules_.clear();
    processRuleIdentities_.clear();
    growthHistory_.clear();
}

} // namespace ssm
