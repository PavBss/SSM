#pragma once

#include "platform/windows/pdh_collector.h"
#include "platform/windows/process_collector.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace ssm {

class WindowsSystemCollector {
public:
    WindowsSystemCollector();
    [[nodiscard]] SystemSnapshot collect();

private:
    struct InterfaceCounters {
        std::uint64_t received = 0;
        std::uint64_t sent = 0;
    };

    [[nodiscard]] ProcessorInfo readProcessorInfo(QStringList& errors) const;
    [[nodiscard]] MemorySnapshot readMemory(QStringList& errors) const;
    [[nodiscard]] std::vector<VolumeSnapshot> readVolumes(QStringList& errors) const;
    [[nodiscard]] std::vector<NetworkInterfaceSnapshot> readNetwork(
        QStringList& errors,
        std::chrono::steady_clock::time_point now);
    [[nodiscard]] std::vector<GpuAdapterSnapshot> readGpuAdapters(QStringList& errors) const;

    QStringList initializationErrors_;
    PdhCollector pdhCollector_;
    ProcessCollector processCollector_;
    ProcessorInfo processorInfo_;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> previousSystemTimes_;
    std::chrono::steady_clock::time_point previousNetworkTime_{};
    std::unordered_map<std::uint64_t, InterfaceCounters> previousInterfaces_;
};

} // namespace ssm
