#pragma once

#include "core/system_snapshot.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ssm {

class ProcessCollector {
public:
    [[nodiscard]] std::vector<ProcessSnapshot> collect(
        std::uint64_t systemTimeDelta100ns,
        QStringList& errors);

private:
    struct Identity {
        std::uint32_t pid = 0;
        std::uint64_t creationTime100ns = 0;
        bool operator==(const Identity&) const = default;
    };

    struct IdentityHash {
        std::size_t operator()(const Identity& identity) const noexcept;
    };

    std::unordered_map<Identity, std::uint64_t, IdentityHash> previousCpuTimes_;
};

} // namespace ssm
