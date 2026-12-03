#pragma once

#include <cstdint>
#include <optional>

namespace ssm {

[[nodiscard]] std::optional<double> calculateCounterRate(
    std::uint64_t current,
    std::uint64_t previous,
    double elapsedSeconds);

[[nodiscard]] std::optional<double> calculateCpuPercent(
    std::uint64_t idleDelta,
    std::uint64_t totalDelta);

} // namespace ssm
