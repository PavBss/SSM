#include "metrics.h"

#include <cmath>

namespace ssm {

std::optional<double> calculateCounterRate(
    std::uint64_t current,
    std::uint64_t previous,
    double elapsedSeconds) {
    if (current < previous || !std::isfinite(elapsedSeconds) || elapsedSeconds <= 0.0) {
        return std::nullopt;
    }

    const double rate = static_cast<double>(current - previous) / elapsedSeconds;
    if (!std::isfinite(rate)) {
        return std::nullopt;
    }
    return rate;
}

std::optional<double> calculateCpuPercent(
    std::uint64_t idleDelta,
    std::uint64_t totalDelta) {
    if (totalDelta == 0 || idleDelta > totalDelta) {
        return std::nullopt;
    }

    return (1.0 - static_cast<double>(idleDelta) / static_cast<double>(totalDelta)) * 100.0;
}

} // namespace ssm
