#include "pdh_collector.h"

#include <pdhmsg.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace ssm {
namespace {

bool validStatus(DWORD status) {
    return status == ERROR_SUCCESS || status == PDH_CSTATUS_NEW_DATA;
}

std::optional<double> readScalar(PDH_HCOUNTER counter, SystemSnapshot& snapshot,
                                 const QString& key, const auto& report) {
    if (counter == nullptr) {
        return std::nullopt;
    }

    PDH_FMT_COUNTERVALUE value{};
    const PDH_STATUS status = PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, nullptr, &value);
    if (status != ERROR_SUCCESS) {
        report(snapshot, key, QStringLiteral("PDH could not read %1 (status 0x%2).")
                                   .arg(key).arg(static_cast<unsigned long>(status), 0, 16));
        return std::nullopt;
    }
    if (!validStatus(value.CStatus) || !std::isfinite(value.doubleValue)) {
        return std::nullopt;
    }
    return value.doubleValue;
}

std::vector<std::pair<QString, double>> readArray(PDH_HCOUNTER counter, SystemSnapshot& snapshot,
                                                   const QString& key, const auto& report) {
    std::vector<std::pair<QString, double>> result;
    if (counter == nullptr) {
        return result;
    }

    DWORD bufferSize = 0;
    DWORD itemCount = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(
        counter, PDH_FMT_DOUBLE, &bufferSize, &itemCount, nullptr);
    if (status == ERROR_SUCCESS && itemCount == 0) {
        return result;
    }
    if (status != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bufferSize == 0) {
        report(snapshot, key, QStringLiteral("PDH could not size %1 (status 0x%2).")
                                   .arg(key).arg(static_cast<unsigned long>(status), 0, 16));
        return result;
    }

    std::vector<std::byte> buffer(bufferSize);
    auto* items = reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buffer.data());
    status = PdhGetFormattedCounterArrayW(
        counter, PDH_FMT_DOUBLE, &bufferSize, &itemCount, items);
    if (status != ERROR_SUCCESS) {
        report(snapshot, key, QStringLiteral("PDH could not read %1 (status 0x%2).")
                                   .arg(key).arg(static_cast<unsigned long>(status), 0, 16));
        return result;
    }

    result.reserve(itemCount);
    for (DWORD i = 0; i < itemCount; ++i) {
        const auto& item = items[i];
        if (item.szName == nullptr || !validStatus(item.FmtValue.CStatus) ||
            !std::isfinite(item.FmtValue.doubleValue)) {
            continue;
        }
        result.emplace_back(QString::fromWCharArray(item.szName), item.FmtValue.doubleValue);
    }
    return result;
}

void addCounter(PDH_HQUERY query, const wchar_t* path, PDH_HCOUNTER& target, QStringList& errors) {
    const PDH_STATUS status = PdhAddEnglishCounterW(query, path, 0, &target);
    if (status != ERROR_SUCCESS) {
        target = nullptr;
        errors.append(QStringLiteral("PDH counter unavailable (%1): %2")
                          .arg(QString::fromWCharArray(path), QString::number(status, 16)));
    }
}

} // namespace

PdhCollector::PdhCollector(QStringList& errors) {
    const PDH_STATUS openStatus = PdhOpenQueryW(nullptr, 0, &query_);
    if (openStatus != ERROR_SUCCESS) {
        query_ = nullptr;
        errors.append(QStringLiteral("PDH query could not be opened (%1).")
                          .arg(QString::number(openStatus, 16)));
        return;
    }

    addCounter(query_, L"\\Processor(_Total)\\% Processor Time", totalCpu_, errors);
    addCounter(query_, L"\\Processor(*)\\% Processor Time", perCoreCpu_, errors);
    addCounter(query_, L"\\GPU Engine(*)\\Utilization Percentage", gpuEngines_, errors);
    addCounter(query_, L"\\GPU Adapter Memory(*)\\Dedicated Usage", gpuDedicated_, errors);
    addCounter(query_, L"\\GPU Adapter Memory(*)\\Shared Usage", gpuShared_, errors);
    addCounter(query_, L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec", diskRead_, errors);
    addCounter(query_, L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec", diskWrite_, errors);
    addCounter(query_, L"\\PhysicalDisk(_Total)\\% Disk Time", diskActive_, errors);

    PdhCollectQueryData(query_);
}

PdhCollector::~PdhCollector() {
    if (query_ != nullptr) {
        PdhCloseQuery(query_);
    }
}

void PdhCollector::collect(SystemSnapshot& snapshot) {
    if (query_ == nullptr) {
        return;
    }
    const PDH_STATUS collectStatus = PdhCollectQueryData(query_);
    if (collectStatus != ERROR_SUCCESS) {
        reportError(snapshot, QStringLiteral("PDH query collection failed (status 0x%1).")
                       .arg(static_cast<unsigned long>(collectStatus), 0, 16));
        return;
    }

    const auto report = [this](SystemSnapshot& target, const QString& key, const QString& message) {
        Q_UNUSED(key);
        reportError(target, message);
    };
    snapshot.cpuPercent = readScalar(totalCpu_, snapshot, QStringLiteral("total CPU"), report);
    auto cores = readArray(perCoreCpu_, snapshot, QStringLiteral("per-core CPU"), report);
    std::sort(cores.begin(), cores.end(), [](const auto& a, const auto& b) {
        bool aOk = false;
        bool bOk = false;
        const auto aIndex = a.first.toUInt(&aOk);
        const auto bIndex = b.first.toUInt(&bOk);
        if (aOk && bOk) {
            return aIndex < bIndex;
        }
        return a.first < b.first;
    });
    snapshot.perLogicalCpuPercent.reserve(cores.size());
    for (const auto& [name, percent] : cores) {
        Q_UNUSED(name);
        snapshot.perLogicalCpuPercent.emplace_back(percent);
    }

    for (const auto& [name, percent] : readArray(gpuEngines_, snapshot, QStringLiteral("GPU engines"), report)) {
        snapshot.gpu.engines.push_back({name, percent});
    }

    std::uint64_t dedicatedTotal = 0;
    bool hasDedicated = false;
    for (const auto& [name, value] : readArray(gpuDedicated_, snapshot, QStringLiteral("GPU dedicated memory"), report)) {
        Q_UNUSED(name);
        if (value >= 0.0 && value <= static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
            dedicatedTotal += static_cast<std::uint64_t>(value);
            hasDedicated = true;
        }
    }
    if (hasDedicated) {
        snapshot.gpu.dedicatedBytes = dedicatedTotal;
    }

    std::uint64_t sharedTotal = 0;
    bool hasShared = false;
    for (const auto& [name, value] : readArray(gpuShared_, snapshot, QStringLiteral("GPU shared memory"), report)) {
        Q_UNUSED(name);
        if (value >= 0.0 && value <= static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
            sharedTotal += static_cast<std::uint64_t>(value);
            hasShared = true;
        }
    }
    if (hasShared) {
        snapshot.gpu.sharedBytes = sharedTotal;
    }

    snapshot.disk.readBytesPerSecond = readScalar(diskRead_, snapshot, QStringLiteral("disk read rate"), report);
    snapshot.disk.writeBytesPerSecond = readScalar(diskWrite_, snapshot, QStringLiteral("disk write rate"), report);
    snapshot.disk.activePercent = readScalar(diskActive_, snapshot, QStringLiteral("disk activity"), report);
}

void PdhCollector::reportError(SystemSnapshot& snapshot, const QString& message) {
    if (std::none_of(snapshot.collectorErrors.cbegin(), snapshot.collectorErrors.cend(),
                     [&message](const QString& existing) { return existing == message; })) {
        snapshot.collectorErrors.append(message);
    }
}

} // namespace ssm
