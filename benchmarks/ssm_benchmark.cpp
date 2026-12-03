#define NOMINMAX
#include <windows.h>
#include <psapi.h>

#include "ui/main_window.h"
#include "storage/session_repository.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

std::uint64_t fileTimeValue(const FILETIME& time) {
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

bool readProcessStats(std::uint64_t& cpuTime100ns, std::uint64_t& workingSetBytes,
                      std::uint64_t& peakWorkingSetBytes) {
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
        return false;
    }
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&memory),
                              sizeof(memory))) {
        return false;
    }
    cpuTime100ns = fileTimeValue(kernel) + fileTimeValue(user);
    workingSetBytes = memory.WorkingSetSize;
    peakWorkingSetBytes = memory.PeakWorkingSetSize;
    return true;
}

QJsonObject makeReport(int durationSeconds, DWORD logicalProcessors,
                       const std::vector<double>& cpuPercentages,
                       const std::vector<std::uint64_t>& workingSetBytes,
                       std::uint64_t peakWorkingSetBytes, qint64 samplesRecorded) {
    double cpuSum = 0.0;
    double cpuMaximum = 0.0;
    QJsonArray cpuSamples;
    for (double value : cpuPercentages) {
        cpuSum += value;
        cpuMaximum = std::max(cpuMaximum, value);
        cpuSamples.append(value);
    }
    std::uint64_t memorySum = 0;
    std::uint64_t memoryMaximum = 0;
    QJsonArray memorySamples;
    for (std::uint64_t value : workingSetBytes) {
        memorySum += value;
        memoryMaximum = std::max(memoryMaximum, value);
        memorySamples.append(static_cast<qint64>(value));
    }
    const double cpuAverage = cpuPercentages.empty() ? 0.0 : cpuSum / cpuPercentages.size();
    const double memoryAverage = workingSetBytes.empty() ? 0.0 :
        static_cast<double>(memorySum) / workingSetBytes.size();
    return {
        {QStringLiteral("application"), QStringLiteral("Syntropic System Monitor")},
        {QStringLiteral("version"), QStringLiteral("0.1.0")},
        {QStringLiteral("measured_at_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {QStringLiteral("duration_seconds"), durationSeconds},
        {QStringLiteral("logical_processors"), static_cast<int>(logicalProcessors)},
        {QStringLiteral("cpu_percent_of_total_machine_average"), cpuAverage},
        {QStringLiteral("cpu_percent_of_total_machine_max_interval"), cpuMaximum},
        {QStringLiteral("working_set_average_bytes"), static_cast<qint64>(memoryAverage)},
        {QStringLiteral("working_set_max_sampled_bytes"), static_cast<qint64>(memoryMaximum)},
        {QStringLiteral("working_set_process_high_water_bytes"), static_cast<qint64>(peakWorkingSetBytes)},
        {QStringLiteral("samples_recorded"), samplesRecorded},
        {QStringLiteral("cpu_interval_samples_percent"), cpuSamples},
        {QStringLiteral("working_set_interval_samples_bytes"), memorySamples},
        {QStringLiteral("measurement_scope"),
         QStringLiteral("Release UI, monitoring thread, Windows collectors, and SQLite session recording.")}
    };
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Syntropic"));
    QCoreApplication::setApplicationName(QStringLiteral("SSM Benchmark"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption durationOption({QStringLiteral("d"), QStringLiteral("duration")},
        QStringLiteral("Measurement duration in seconds (10–600)."), QStringLiteral("seconds"),
        QStringLiteral("30"));
    const QCommandLineOption outputOption({QStringLiteral("o"), QStringLiteral("output")},
        QStringLiteral("Write the JSON report to this file."), QStringLiteral("path"));
    parser.addOption(durationOption);
    parser.addOption(outputOption);
    parser.process(application);

    bool durationOk = false;
    const int durationSeconds = parser.value(durationOption).toInt(&durationOk);
    if (!durationOk || durationSeconds < 10 || durationSeconds > 600) {
        std::cerr << "Duration must be between 10 and 600 seconds.\n";
        return 2;
    }
    const DWORD logicalProcessors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (logicalProcessors == 0) {
        std::cerr << "Could not determine the number of active logical processors.\n";
        return 1;
    }

    QTemporaryDir temporaryData;
    if (!temporaryData.isValid()) {
        std::cerr << "Could not create temporary benchmark data directory.\n";
        return 1;
    }
    QSettings settings;
    settings.setValue(QStringLiteral("monitoring/intervalMs"), 1000);
    settings.setValue(QStringLiteral("history/points"), 600);
    settings.setValue(QStringLiteral("storage/maximumSizeMiB"), 64);
    settings.setValue(QStringLiteral("storage/retentionDays"), 1);

    const QString databasePath = temporaryData.filePath(QStringLiteral("benchmark.sqlite"));
    std::uint64_t peakWorkingSet = 0;
    std::vector<double> cpuSamples;
    std::vector<std::uint64_t> memorySamples;
    QStringList statusMessages;
    int applicationResult = 0;
    {
        ssm::MainWindow window(databasePath);
        QObject::connect(window.statusBar(), &QStatusBar::messageChanged, &application,
                         [&statusMessages](const QString& message) {
                             if (!message.isEmpty()) {
                                 statusMessages.push_back(message);
                             }
                         });
        window.show();
        std::uint64_t previousCpu = 0;
        std::uint64_t workingSet = 0;
        if (!readProcessStats(previousCpu, workingSet, peakWorkingSet)) {
            std::cerr << "Could not read benchmark process CPU and memory counters.\n";
            return 1;
        }
        auto previousTime = std::chrono::steady_clock::now();
        QTimer sampler;
        sampler.setInterval(500);
        QObject::connect(&sampler, &QTimer::timeout, &application, [&] {
            const auto now = std::chrono::steady_clock::now();
            std::uint64_t cpu = 0;
            std::uint64_t sampledWorkingSet = 0;
            std::uint64_t processPeak = 0;
            if (!readProcessStats(cpu, sampledWorkingSet, processPeak)) {
                std::cerr << "Could not sample benchmark process CPU and memory counters.\n";
                application.exit(1);
                return;
            }
            const double elapsed100ns = std::chrono::duration<double>(now - previousTime).count() * 10'000'000.0;
            if (cpu >= previousCpu && elapsed100ns > 0.0) {
                const double machinePercent = static_cast<double>(cpu - previousCpu) * 100.0 /
                    (elapsed100ns * static_cast<double>(logicalProcessors));
                cpuSamples.push_back(machinePercent);
            }
            memorySamples.push_back(sampledWorkingSet);
            peakWorkingSet = std::max(peakWorkingSet, processPeak);
            previousCpu = cpu;
            previousTime = now;
        });
        sampler.start();
        QTimer::singleShot(durationSeconds * 1000, &application, [&] {
            sampler.stop();
            window.close();
            application.quit();
        });
        applicationResult = application.exec();
    }
    if (applicationResult != 0) {
        return applicationResult;
    }

    ssm::SessionRepository verification;
    QString storageError;
    if (!verification.open(databasePath, 64, 1, &storageError)) {
        std::cerr << "Benchmark monitoring session could not be verified: "
                  << storageError.toStdString() << '\n';
        return 1;
    }
    const QVector<ssm::SessionRecord> sessions = verification.listSessions(&storageError);
    if (!storageError.isEmpty() || sessions.isEmpty() || sessions.front().sampleCount == 0) {
        std::cerr << "Benchmark did not record system samples; saved sessions: "
                  << sessions.size() << "; details: ";
        for (const ssm::SessionRecord& session : sessions) {
            std::cerr << session.name.toStdString() << " (" << session.sampleCount << " samples), ";
        }
        std::cerr << "; storage: " << storageError.toStdString()
                  << "; UI status: " << statusMessages.join(QStringLiteral(" | ")).toStdString() << '\n';
        return 1;
    }

    const QJsonObject report = makeReport(durationSeconds, logicalProcessors, cpuSamples,
                                          memorySamples, peakWorkingSet, sessions.front().sampleCount);
    const QByteArray json = QJsonDocument(report).toJson(QJsonDocument::Indented);
    std::cout << json.constData() << std::endl;
    if (parser.isSet(outputOption)) {
        QSaveFile output(parser.value(outputOption));
        if (!output.open(QIODevice::WriteOnly) || output.write(json) != json.size() || !output.commit()) {
            std::cerr << "Could not atomically save benchmark report: "
                      << output.errorString().toStdString() << '\n';
            return 1;
        }
    }
    return 0;
}
