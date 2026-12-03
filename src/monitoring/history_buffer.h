#pragma once

#include "core/system_snapshot.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace ssm {

struct HistoryPoint {
    QDateTime timestamp;
    std::optional<double> cpuPercent;
    std::optional<double> memoryPercent;
    std::optional<double> peakGpuEnginePercent;
    std::optional<double> diskActivePercent;
    std::optional<double> receiveBytesPerSecond;
    std::optional<double> sendBytesPerSecond;
};

class HistoryBuffer {
public:
    explicit HistoryBuffer(std::size_t capacity = 600);

    void append(const SystemSnapshot& snapshot);
    void setCapacity(std::size_t capacity);
    [[nodiscard]] std::vector<HistoryPoint> points() const;
    [[nodiscard]] std::size_t capacity() const;

private:
    std::size_t capacity_;
    std::vector<HistoryPoint> points_;
};

} // namespace ssm
