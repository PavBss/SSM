#define NOMINMAX
#include "process_collector.h"

#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>

#include <unordered_map>
#include <utility>

namespace ssm {
namespace {

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE value = nullptr) : value_(value) {}
    ~ScopedHandle() {
        if (value_ != nullptr && value_ != INVALID_HANDLE_VALUE) {
            CloseHandle(value_);
        }
    }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    [[nodiscard]] HANDLE get() const { return value_; }

private:
    HANDLE value_;
};

std::uint64_t fileTimeValue(const FILETIME& time) {
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

} // namespace

std::size_t ProcessCollector::IdentityHash::operator()(const Identity& identity) const noexcept {
    const auto pidHash = std::hash<std::uint32_t>{}(identity.pid);
    const auto timeHash = std::hash<std::uint64_t>{}(identity.creationTime100ns);
    return pidHash ^ (timeHash + 0x9e3779b9U + (pidHash << 6U) + (pidHash >> 2U));
}

std::vector<ProcessSnapshot> ProcessCollector::collect(
    std::uint64_t systemTimeDelta100ns,
    QStringList& errors) {
    std::vector<ProcessSnapshot> processes;
    const HANDLE rawSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (rawSnapshot == INVALID_HANDLE_VALUE) {
        errors.append(QStringLiteral("Could not enumerate processes (Windows error %1).")
                          .arg(GetLastError()));
        return processes;
    }
    ScopedHandle snapshotHandle(rawSnapshot);

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshotHandle.get(), &entry)) {
        const DWORD error = GetLastError();
        if (error != ERROR_NO_MORE_FILES) {
            errors.append(QStringLiteral("Could not read the process list (Windows error %1).")
                              .arg(error));
        }
        return processes;
    }

    std::unordered_map<Identity, std::uint64_t, IdentityHash> currentCpuTimes;
    processes.reserve(128);
    bool hasEntry = true;
    while (hasEntry) {
        ProcessSnapshot process;
        process.pid = entry.th32ProcessID;
        process.parentPid = entry.th32ParentProcessID;
        process.name = QString::fromWCharArray(entry.szExeFile);
        process.threadCount = entry.cntThreads;

        HANDLE openedProcess = OpenProcess(
            PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process.pid);
        if (openedProcess == nullptr) {
            openedProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.pid);
        }
        ScopedHandle processHandle(openedProcess);

        if (processHandle.get() != nullptr) {
            FILETIME creationTime{};
            FILETIME exitTime{};
            FILETIME kernelTime{};
            FILETIME userTime{};
            if (GetProcessTimes(processHandle.get(), &creationTime, &exitTime, &kernelTime, &userTime)) {
                process.creationTime100ns = fileTimeValue(creationTime);
                const Identity identity{process.pid, process.creationTime100ns};
                const std::uint64_t cpuTime = fileTimeValue(kernelTime) + fileTimeValue(userTime);
                currentCpuTimes.emplace(identity, cpuTime);
                const auto previous = previousCpuTimes_.find(identity);
                if (previous != previousCpuTimes_.end() && cpuTime >= previous->second &&
                    systemTimeDelta100ns != 0) {
                    process.cpuPercent = (static_cast<double>(cpuTime - previous->second) /
                                          static_cast<double>(systemTimeDelta100ns)) * 100.0;
                }
            }

            std::vector<wchar_t> path(32768);
            DWORD pathLength = static_cast<DWORD>(path.size());
            if (QueryFullProcessImageNameW(processHandle.get(), 0, path.data(), &pathLength)) {
                process.path = QString::fromWCharArray(path.data(), static_cast<qsizetype>(pathLength));
            }

            PROCESS_MEMORY_COUNTERS_EX memory{};
            if (GetProcessMemoryInfo(
                    processHandle.get(),
                    reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&memory),
                    sizeof(memory))) {
                process.workingSetBytes = memory.WorkingSetSize;
                process.privateBytes = memory.PrivateUsage;
            }

            IO_COUNTERS io{};
            if (GetProcessIoCounters(processHandle.get(), &io)) {
                process.readBytes = io.ReadTransferCount;
                process.writeBytes = io.WriteTransferCount;
            }

            DWORD handleCount = 0;
            if (GetProcessHandleCount(processHandle.get(), &handleCount)) {
                process.handleCount = handleCount;
            }
        }

        processes.push_back(std::move(process));
        hasEntry = Process32NextW(snapshotHandle.get(), &entry) != FALSE;
        if (!hasEntry) {
            const DWORD error = GetLastError();
            if (error != ERROR_NO_MORE_FILES) {
                errors.append(QStringLiteral("Process enumeration ended unexpectedly (Windows error %1).")
                                  .arg(error));
            }
        }
    }

    previousCpuTimes_ = std::move(currentCpuTimes);
    return processes;
}

} // namespace ssm
