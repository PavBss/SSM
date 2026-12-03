#include "history_buffer.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace ssm {
namespace {

std::optional<double> memoryPercent(const MemorySnapshot& memory) {
    if (!memory.totalBytes.has_value() || !memory.usedBytes.has_value() ||
        *memory.totalBytes == 0 || *memory.usedBytes > *memory.totalBytes) {
        return std::nullopt;
    }
    return static_cast<double>(*memory.usedBytes) / static_cast<double>(*memory.totalBytes) * 100.0;
}

std::pair<std::optional<double>, std::optional<double>> networkTotals(
    const std::vector<NetworkInterfaceSnapshot>& interfaces) {
    if (interfaces.empty()) {
        return {};
    }
    double receive = 0.0;
    double send = 0.0;
    bool complete = true;
    bool anyOperational = false;
    for (const auto& interface : interfaces) {
        if (!interface.operational) {
            continue;
        }
        anyOperational = true;
        if (!interface.receiveBytesPerSecond.has_value() || !interface.sendBytesPerSecond.has_value()) {
            complete = false;
            continue;
        }
        receive += *interface.receiveBytesPerSecond;
        send += *interface.sendBytesPerSecond;
    }
    if (!complete) {
        return {};
    }
    if (!anyOperational) {
        return {0.0, 0.0};
    }
    return {receive, send};
}

} // namespace

HistoryBuffer::HistoryBuffer(std::size_t capacity) : capacity_(capacity) {
    if (capacity_ == 0) {
        throw std::invalid_argument("HistoryBuffer capacity must be greater than zero.");
    }
    points_.reserve(capacity_);
}

void HistoryBuffer::append(const SystemSnapshot& snapshot) {
    if (!snapshot.timestamp.isValid()) {
        throw std::invalid_argument("HistoryBuffer requires a valid sample timestamp.");
    }

    HistoryPoint point;
    point.timestamp = snapshot.timestamp;
    point.cpuPercent = snapshot.cpuPercent;
    point.memoryPercent = memoryPercent(snapshot.memory);
    point.diskActivePercent = snapshot.disk.activePercent;
    for (const auto& engine : snapshot.gpu.engines) {
        if (engine.utilizationPercent.has_value() && std::isfinite(*engine.utilizationPercent)) {
            if (!point.peakGpuEnginePercent.has_value() ||
                *engine.utilizationPercent > *point.peakGpuEnginePercent) {
                point.peakGpuEnginePercent = engine.utilizationPercent;
            }
        }
    }
    const auto [receive, send] = networkTotals(snapshot.networkInterfaces);
    point.receiveBytesPerSecond = receive;
    point.sendBytesPerSecond = send;

    if (points_.size() == capacity_) {
        points_.erase(points_.begin());
    }
    points_.push_back(std::move(point));
}

void HistoryBuffer::setCapacity(std::size_t capacity) {
    if (capacity == 0) {
        throw std::invalid_argument("HistoryBuffer capacity must be greater than zero.");
    }
    capacity_ = capacity;
    if (points_.size() > capacity_) {
        points_.erase(points_.begin(), points_.end() - static_cast<std::ptrdiff_t>(capacity_));
    }
    points_.shrink_to_fit();
    points_.reserve(capacity_);
}

std::vector<HistoryPoint> HistoryBuffer::points() const {
    return points_;
}

std::size_t HistoryBuffer::capacity() const {
    return capacity_;
}

} // namespace ssm
