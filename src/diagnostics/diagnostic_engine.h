#pragma once

#include "core/diagnostic_event.h"
#include "core/system_snapshot.h"

#include <QHash>
#include <QVector>

#include <cstdint>
#include <optional>
#include <vector>

namespace ssm {

struct DiagnosticThresholds {
    double highCpuPercent = 90.0;
    std::uint64_t highCpuDurationMs = 10'000;
    double lowAvailableMemoryPercent = 10.0;
    double highCommitPercent = 90.0;
    std::uint64_t memoryPressureDurationMs = 5'000;
    double highDiskActivityPercent = 90.0;
    std::uint64_t highDiskDurationMs = 10'000;
    double processCpuPercent = 50.0;
    double processPrivateMemoryPercent = 25.0;
    std::uint64_t processOutlierDurationMs = 10'000;
    std::uint64_t growthWindowMs = 300'000;
    std::uint64_t growthMinimumBytes = 10ULL * 1024ULL * 1024ULL;
    double growthMinimumBytesPerMinute = 2.0 * 1024.0 * 1024.0;
};

class DiagnosticEngine {
public:
    explicit DiagnosticEngine(DiagnosticThresholds thresholds = {});

    [[nodiscard]] std::vector<DiagnosticEvent> consume(const SystemSnapshot& snapshot);
    void reset();

private:
    struct RuleState {
        QDateTime conditionSince;
        std::optional<DiagnosticEvent> event;
    };

    struct GrowthPoint {
        QDateTime timestamp;
        std::uint64_t privateBytes = 0;
    };

    void updateRule(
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
        std::optional<QDateTime> startOverride = std::nullopt);

    [[nodiscard]] std::optional<QDateTime> growthStart(
        const QString& processIdentity,
        const ProcessSnapshot& process,
        const QDateTime& timestamp);

    DiagnosticThresholds thresholds_;
    QHash<QString, RuleState> rules_;
    QHash<QString, QString> processRuleIdentities_;
    QHash<QString, QVector<GrowthPoint>> growthHistory_;
};

} // namespace ssm
