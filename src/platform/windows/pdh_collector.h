#pragma once

#include "core/system_snapshot.h"

#include <pdh.h>

namespace ssm {

class PdhCollector {
public:
    explicit PdhCollector(QStringList& errors);
    ~PdhCollector();

    PdhCollector(const PdhCollector&) = delete;
    PdhCollector& operator=(const PdhCollector&) = delete;

    void collect(SystemSnapshot& snapshot);

private:
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER totalCpu_ = nullptr;
    PDH_HCOUNTER perCoreCpu_ = nullptr;
    PDH_HCOUNTER gpuEngines_ = nullptr;
    PDH_HCOUNTER gpuDedicated_ = nullptr;
    PDH_HCOUNTER gpuShared_ = nullptr;
    PDH_HCOUNTER diskRead_ = nullptr;
    PDH_HCOUNTER diskWrite_ = nullptr;
    PDH_HCOUNTER diskActive_ = nullptr;
    static void reportError(SystemSnapshot& snapshot, const QString& message);
};

} // namespace ssm
