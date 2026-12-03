#define NOMINMAX
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include "system_collector.h"

#include "core/metrics.h"

#include <QElapsedTimer>

#include <iphlpapi.h>
#include <netioapi.h>
#include <psapi.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace ssm {
namespace {

std::uint64_t fileTimeValue(const FILETIME& time) {
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

QString winError(const QString& operation, DWORD error) {
    return QStringLiteral("%1 (Windows error %2).").arg(operation).arg(error);
}

class ScopedMibTable {
public:
    explicit ScopedMibTable(PMIB_IF_TABLE2 table) : table_(table) {}
    ~ScopedMibTable() {
        if (table_ != nullptr) {
            FreeMibTable(table_);
        }
    }
    ScopedMibTable(const ScopedMibTable&) = delete;
    ScopedMibTable& operator=(const ScopedMibTable&) = delete;
    [[nodiscard]] PMIB_IF_TABLE2 get() const { return table_; }

private:
    PMIB_IF_TABLE2 table_;
};

template <typename T>
class ScopedCom {
public:
    explicit ScopedCom(T* value = nullptr) : value_(value) {}
    ~ScopedCom() {
        if (value_ != nullptr) {
            value_->Release();
        }
    }
    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;
    [[nodiscard]] T* get() const { return value_; }
    T* operator->() const { return value_; }

private:
    T* value_;
};

QString processorArchitecture(WORD architecture) {
    switch (architecture) {
    case PROCESSOR_ARCHITECTURE_AMD64:
        return QStringLiteral("x64");
    case PROCESSOR_ARCHITECTURE_ARM64:
        return QStringLiteral("ARM64");
    case PROCESSOR_ARCHITECTURE_INTEL:
        return QStringLiteral("x86");
    default:
        return QStringLiteral("Unknown");
    }
}

} // namespace

WindowsSystemCollector::WindowsSystemCollector()
    : pdhCollector_(initializationErrors_), processorInfo_(readProcessorInfo(initializationErrors_)) {}

SystemSnapshot WindowsSystemCollector::collect() {
    QElapsedTimer collectionTimer;
    collectionTimer.start();

    SystemSnapshot snapshot;
    snapshot.timestamp = QDateTime::currentDateTimeUtc();
    snapshot.processor = processorInfo_;
    snapshot.collectorErrors = initializationErrors_;

    pdhCollector_.collect(snapshot);

    FILETIME idleTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    std::uint64_t systemDelta = 0;
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        const std::uint64_t idle = fileTimeValue(idleTime);
        const std::uint64_t total = fileTimeValue(kernelTime) + fileTimeValue(userTime);
        if (previousSystemTimes_.has_value()) {
            const auto [previousIdle, previousTotal] = *previousSystemTimes_;
            if (idle >= previousIdle && total >= previousTotal) {
                const std::uint64_t idleDelta = idle - previousIdle;
                systemDelta = total - previousTotal;
                snapshot.cpuPercent = calculateCpuPercent(idleDelta, systemDelta);
            }
        }
        previousSystemTimes_ = std::make_pair(idle, total);
    } else {
        snapshot.collectorErrors.append(winError(QStringLiteral("Could not read system CPU times"), GetLastError()));
    }

    snapshot.memory = readMemory(snapshot.collectorErrors);
    snapshot.disk.volumes = readVolumes(snapshot.collectorErrors);
    const auto now = std::chrono::steady_clock::now();
    snapshot.networkInterfaces = readNetwork(snapshot.collectorErrors, now);
    snapshot.gpu.adapters = readGpuAdapters(snapshot.collectorErrors);
    snapshot.processes = processCollector_.collect(systemDelta, snapshot.collectorErrors);
    snapshot.collectionDurationMs = static_cast<std::uint64_t>(collectionTimer.elapsed());
    return snapshot;
}

ProcessorInfo WindowsSystemCollector::readProcessorInfo(QStringList& errors) const {
    ProcessorInfo info;
    SYSTEM_INFO systemInfo{};
    GetNativeSystemInfo(&systemInfo);
    info.architecture = processorArchitecture(systemInfo.wProcessorArchitecture);

    DWORD bufferBytes = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bufferBytes);
    if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && bufferBytes > 0) {
        std::vector<std::byte> buffer(bufferBytes);
        if (GetLogicalProcessorInformationEx(
                RelationProcessorCore,
                reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()),
                &bufferBytes)) {
            std::size_t offset = 0;
            while (offset + sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) <= bufferBytes) {
                const auto* entry = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
                    buffer.data() + offset);
                if (entry->Size == 0 || offset + entry->Size > bufferBytes) {
                    errors.append(QStringLiteral("Processor topology returned an invalid record."));
                    break;
                }
                if (entry->Relationship == RelationProcessorCore) {
                    ++info.coreCount;
                    for (WORD i = 0; i < entry->Processor.GroupCount; ++i) {
                        info.logicalProcessorCount += static_cast<std::uint32_t>(
                            std::popcount(static_cast<std::uint64_t>(entry->Processor.GroupMask[i].Mask)));
                    }
                }
                offset += entry->Size;
            }
        } else {
            errors.append(winError(QStringLiteral("Could not read processor topology"), GetLastError()));
        }
    } else {
        errors.append(winError(QStringLiteral("Could not size processor topology"), GetLastError()));
    }

    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
            0,
            KEY_QUERY_VALUE,
            &key) == ERROR_SUCCESS) {
        DWORD type = 0;
        DWORD bytes = 0;
        if (RegQueryValueExW(key, L"ProcessorNameString", nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
            type == REG_SZ && bytes >= sizeof(wchar_t)) {
            std::vector<wchar_t> name(bytes / sizeof(wchar_t) + 1, L'\0');
            if (RegQueryValueExW(
                    key,
                    L"ProcessorNameString",
                    nullptr,
                    &type,
                    reinterpret_cast<BYTE*>(name.data()),
                    &bytes) == ERROR_SUCCESS) {
                info.model = QString::fromWCharArray(name.data()).trimmed();
            }
        }
        RegCloseKey(key);
    }
    return info;
}

MemorySnapshot WindowsSystemCollector::readMemory(QStringList& errors) const {
    MemorySnapshot memory;
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        memory.totalBytes = status.ullTotalPhys;
        memory.availableBytes = status.ullAvailPhys;
        if (status.ullAvailPhys <= status.ullTotalPhys) {
            memory.usedBytes = status.ullTotalPhys - status.ullAvailPhys;
        }
    } else {
        errors.append(winError(QStringLiteral("Could not read physical memory status"), GetLastError()));
    }

    PERFORMANCE_INFORMATION performance{};
    performance.cb = sizeof(performance);
    if (GetPerformanceInfo(&performance, sizeof(performance))) {
        const auto pageSize = static_cast<std::uint64_t>(performance.PageSize);
        memory.commitBytes = static_cast<std::uint64_t>(performance.CommitTotal) * pageSize;
        memory.commitLimitBytes = static_cast<std::uint64_t>(performance.CommitLimit) * pageSize;
        memory.kernelPagedBytes = static_cast<std::uint64_t>(performance.KernelPaged) * pageSize;
        memory.kernelNonPagedBytes = static_cast<std::uint64_t>(performance.KernelNonpaged) * pageSize;
    } else {
        errors.append(winError(QStringLiteral("Could not read commit and kernel memory"), GetLastError()));
    }
    return memory;
}

std::vector<VolumeSnapshot> WindowsSystemCollector::readVolumes(QStringList& errors) const {
    std::vector<VolumeSnapshot> volumes;
    const DWORD mask = GetLogicalDrives();
    if (mask == 0) {
        errors.append(winError(QStringLiteral("Could not enumerate logical drives"), GetLastError()));
        return volumes;
    }

    for (unsigned int index = 0; index < 26; ++index) {
        if ((mask & (1U << index)) == 0) {
            continue;
        }
        const wchar_t root[] = {static_cast<wchar_t>(L'A' + index), L':', L'\\', L'\0'};
        VolumeSnapshot volume;
        volume.name = QString::fromWCharArray(root, 3);
        ULARGE_INTEGER available{};
        ULARGE_INTEGER total{};
        ULARGE_INTEGER freeTotal{};
        if (GetDiskFreeSpaceExW(root, &available, &total, &freeTotal)) {
            volume.totalBytes = total.QuadPart;
            volume.freeBytes = available.QuadPart;
        } else {
            errors.append(winError(QStringLiteral("Could not read free space for %1")
                                       .arg(QString::fromWCharArray(root, 3)), GetLastError()));
        }
        volumes.push_back(std::move(volume));
    }
    return volumes;
}

std::vector<NetworkInterfaceSnapshot> WindowsSystemCollector::readNetwork(
    QStringList& errors,
    std::chrono::steady_clock::time_point now) {
    PMIB_IF_TABLE2 rawTable = nullptr;
    const DWORD status = GetIfTable2(&rawTable);
    if (status != NO_ERROR) {
        errors.append(QStringLiteral("Could not read network interfaces (Windows error %1).").arg(status));
        return {};
    }
    ScopedMibTable table(rawTable);

    double elapsedSeconds = 0.0;
    if (previousNetworkTime_ != std::chrono::steady_clock::time_point{}) {
        elapsedSeconds = std::chrono::duration<double>(now - previousNetworkTime_).count();
    }

    std::vector<NetworkInterfaceSnapshot> interfaces;
    std::unordered_map<std::uint64_t, InterfaceCounters> currentCounters;
    interfaces.reserve(table.get()->NumEntries);
    currentCounters.reserve(table.get()->NumEntries);
    for (ULONG i = 0; i < table.get()->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table.get()->Table[i];
        const std::uint64_t key = row.InterfaceLuid.Value;
        NetworkInterfaceSnapshot networkEntry;
        networkEntry.name = QString::fromWCharArray(row.Alias);
        networkEntry.description = QString::fromWCharArray(row.Description);
        networkEntry.operational = row.OperStatus == IfOperStatusUp;

        const InterfaceCounters counters{row.InOctets, row.OutOctets};
        const auto previous = previousInterfaces_.find(key);
        if (previous != previousInterfaces_.end()) {
            networkEntry.receiveBytesPerSecond = calculateCounterRate(
                counters.received, previous->second.received, elapsedSeconds);
            networkEntry.sendBytesPerSecond = calculateCounterRate(
                counters.sent, previous->second.sent, elapsedSeconds);
        }
        currentCounters.emplace(key, counters);
        interfaces.push_back(std::move(networkEntry));
    }
    previousInterfaces_ = std::move(currentCounters);
    previousNetworkTime_ = now;
    return interfaces;
}

std::vector<GpuAdapterSnapshot> WindowsSystemCollector::readGpuAdapters(QStringList& errors) const {
    IDXGIFactory1* rawFactory = nullptr;
    const HRESULT factoryStatus = CreateDXGIFactory1(
        __uuidof(IDXGIFactory1), reinterpret_cast<void**>(&rawFactory));
    if (FAILED(factoryStatus)) {
        errors.append(QStringLiteral("DXGI adapter enumeration is unavailable (HRESULT 0x%1).")
                          .arg(static_cast<quint32>(factoryStatus), 8, 16, QLatin1Char('0')));
        return {};
    }
    ScopedCom<IDXGIFactory1> factory(rawFactory);

    std::vector<GpuAdapterSnapshot> adapters;
    for (UINT index = 0;; ++index) {
        IDXGIAdapter1* rawAdapter = nullptr;
        const HRESULT adapterStatus = factory->EnumAdapters1(index, &rawAdapter);
        if (adapterStatus == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(adapterStatus)) {
            errors.append(QStringLiteral("DXGI adapter enumeration failed (HRESULT 0x%1).")
                              .arg(static_cast<quint32>(adapterStatus), 8, 16, QLatin1Char('0')));
            break;
        }
        ScopedCom<IDXGIAdapter1> adapter(rawAdapter);
        DXGI_ADAPTER_DESC1 description{};
        const HRESULT descriptionStatus = adapter->GetDesc1(&description);
        if (FAILED(descriptionStatus)) {
            errors.append(QStringLiteral("Could not read a DXGI adapter description (HRESULT 0x%1).")
                              .arg(static_cast<quint32>(descriptionStatus), 8, 16, QLatin1Char('0')));
            continue;
        }
        if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
            continue;
        }

        GpuAdapterSnapshot info;
        info.name = QString::fromWCharArray(description.Description);
        info.dedicatedTotalBytes = description.DedicatedVideoMemory;
        info.sharedTotalBytes = description.SharedSystemMemory;

        IDXGIAdapter3* rawAdapter3 = nullptr;
        if (SUCCEEDED(adapter->QueryInterface(
                __uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&rawAdapter3)))) {
            ScopedCom<IDXGIAdapter3> adapter3(rawAdapter3);
            DXGI_QUERY_VIDEO_MEMORY_INFO localMemory{};
            DXGI_QUERY_VIDEO_MEMORY_INFO sharedMemory{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                    0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localMemory))) {
                info.currentProcessDedicatedBytes = localMemory.CurrentUsage;
            }
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                    0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &sharedMemory))) {
                info.currentProcessSharedBytes = sharedMemory.CurrentUsage;
            }
        }
        adapters.push_back(std::move(info));
    }
    return adapters;
}

} // namespace ssm
