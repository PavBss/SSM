#pragma once

#include "monitoring/history_buffer.h"

#include <QWidget>

#include <vector>

namespace ssm {

enum class HistoryMetric {
    Cpu,
    Memory,
    Gpu,
    Disk,
    Network
};

class HistoryChart final : public QWidget {
public:
    explicit HistoryChart(HistoryMetric metric, QWidget* parent = nullptr);

    void setMetric(HistoryMetric metric);
    void setPoints(std::vector<HistoryPoint> points);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    [[nodiscard]] std::optional<double> valueAt(const HistoryPoint& point) const;
    [[nodiscard]] QString metricName() const;

    HistoryMetric metric_;
    std::vector<HistoryPoint> points_;
};

} // namespace ssm
