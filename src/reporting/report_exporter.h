#pragma once

#include "core/diagnostic_event.h"
#include "core/system_snapshot.h"
#include "storage/session_repository.h"

#include <QString>
#include <QVector>

namespace ssm {

enum class ReportFormat {
    Json,
    Csv,
    Html
};

class ReportExporter {
public:
    [[nodiscard]] static bool exportSession(
        const SessionRecord& session,
        const QVector<SystemSnapshot>& snapshots,
        const QVector<DiagnosticEvent>& events,
        const QString& filePath,
        ReportFormat format,
        QString* error = nullptr);
};

} // namespace ssm
