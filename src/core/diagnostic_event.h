#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>

#include <cstdint>
#include <optional>

namespace ssm {

enum class DiagnosticSeverity : std::uint8_t {
    Information = 0,
    Warning = 1,
    Critical = 2
};

struct DiagnosticEvent {
    QString id;
    QString rule;
    QString title;
    QString description;
    QString recommendation;
    DiagnosticSeverity severity = DiagnosticSeverity::Information;
    QDateTime startedAt;
    std::optional<QDateTime> endedAt;
    std::uint64_t durationMs = 0;
    bool active = true;
};

} // namespace ssm

Q_DECLARE_METATYPE(ssm::DiagnosticEvent)
