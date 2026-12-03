#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <vector>

namespace ssm {

struct ProcessorInfo {
    QString model;
    QString architecture;
    std::uint32_t coreCount = 0;
    std::uint32_t logicalProcessorCount = 0;
};

struct MemorySnapshot {
    std::optional<std::uint64_t> totalBytes;
    std::optional<std::uint64_t> usedBytes;
    std::optional<std::uint64_t> availableBytes;
    std::optional<std::uint64_t> commitBytes;
    std::optional<std::uint64_t> commitLimitBytes;
    std::optional<std::uint64_t> kernelPagedBytes;
    std::optional<std::uint64_t> kernelNonPagedBytes;
};

struct VolumeSnapshot {
    QString name;
    std::optional<std::uint64_t> totalBytes;
    std::optional<std::uint64_t> freeBytes;
};

struct DiskSnapshot {
    std::optional<double> readBytesPerSecond;
    std::optional<double> writeBytesPerSecond;
    std::optional<double> activePercent;
    std::vector<VolumeSnapshot> volumes;
};

struct NetworkInterfaceSnapshot {
    QString name;
    QString description;
    bool operational = false;
    std::optional<double> receiveBytesPerSecond;
    std::optional<double> sendBytesPerSecond;
};

struct GpuEngineSnapshot {
    QString name;
    std::optional<double> utilizationPercent;
};

struct GpuAdapterSnapshot {
    QString name;
    std::uint64_t dedicatedTotalBytes = 0;
    std::uint64_t sharedTotalBytes = 0;
    std::optional<std::uint64_t> currentProcessDedicatedBytes;
    std::optional<std::uint64_t> currentProcessSharedBytes;
};

struct GpuSnapshot {
    std::optional<std::uint64_t> dedicatedBytes;
    std::optional<std::uint64_t> sharedBytes;
    std::vector<GpuAdapterSnapshot> adapters;
    std::vector<GpuEngineSnapshot> engines;
};

struct ProcessSnapshot {
    std::uint32_t pid = 0;
    std::uint32_t parentPid = 0;
    std::uint64_t creationTime100ns = 0;
    QString name;
    QString path;
    std::optional<double> cpuPercent;
    std::optional<std::uint64_t> workingSetBytes;
    std::optional<std::uint64_t> privateBytes;
    std::optional<std::uint64_t> readBytes;
    std::optional<std::uint64_t> writeBytes;
    std::optional<std::uint32_t> threadCount;
    std::optional<std::uint32_t> handleCount;
};

struct SystemSnapshot {
    QDateTime timestamp;
    std::optional<double> cpuPercent;
    std::vector<std::optional<double>> perLogicalCpuPercent;
    ProcessorInfo processor;
    MemorySnapshot memory;
    DiskSnapshot disk;
    GpuSnapshot gpu;
    std::vector<NetworkInterfaceSnapshot> networkInterfaces;
    std::vector<ProcessSnapshot> processes;
    QStringList collectorErrors;
    std::optional<std::uint64_t> collectionDurationMs;
};

} // namespace ssm

Q_DECLARE_METATYPE(ssm::SystemSnapshot)
