#include "history_chart.h"

#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QFontMetrics>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ssm {

HistoryChart::HistoryChart(HistoryMetric metric, QWidget* parent)
    : QWidget(parent), metric_(metric) {
    setMinimumHeight(220);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void HistoryChart::setMetric(HistoryMetric metric) {
    if (metric_ != metric) {
        metric_ = metric;
        update();
    }
}

void HistoryChart::setPoints(std::vector<HistoryPoint> points) {
    points_ = std::move(points);
    update();
}

std::optional<double> HistoryChart::valueAt(const HistoryPoint& point) const {
    switch (metric_) {
    case HistoryMetric::Cpu: return point.cpuPercent;
    case HistoryMetric::Memory: return point.memoryPercent;
    case HistoryMetric::Gpu: return point.peakGpuEnginePercent;
    case HistoryMetric::Disk: return point.diskActivePercent;
    case HistoryMetric::Network: return std::nullopt;
    }
    return std::nullopt;
}

QString HistoryChart::metricName() const {
    switch (metric_) {
    case HistoryMetric::Cpu: return QStringLiteral("CPU usage");
    case HistoryMetric::Memory: return QStringLiteral("Physical memory used");
    case HistoryMetric::Gpu: return QStringLiteral("Peak GPU engine utilization");
    case HistoryMetric::Disk: return QStringLiteral("Disk active time");
    case HistoryMetric::Network: return QStringLiteral("Network throughput");
    }
    return {};
}

void HistoryChart::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), palette().color(QPalette::Base));

    const QColor textColor = palette().color(QPalette::Text);
    const QColor gridColor = palette().color(QPalette::Mid);
    const QRectF plot = QRectF(rect()).adjusted(58.0, 25.0, -16.0, -35.0);
    painter.setPen(QPen(gridColor, 1, Qt::DotLine));

    double maximum = 100.0;
    if (metric_ == HistoryMetric::Network) {
        maximum = 0.0;
        for (const auto& point : points_) {
            if (point.receiveBytesPerSecond.has_value()) {
                maximum = std::max(maximum, *point.receiveBytesPerSecond);
            }
            if (point.sendBytesPerSecond.has_value()) {
                maximum = std::max(maximum, *point.sendBytesPerSecond);
            }
        }
        if (maximum <= 0.0) {
            maximum = 1024.0;
        } else {
            maximum = std::pow(10.0, std::ceil(std::log10(maximum)));
        }
    }

    for (int step = 0; step <= 4; ++step) {
        const double ratio = static_cast<double>(step) / 4.0;
        const double y = plot.bottom() - ratio * plot.height();
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        const double labelValue = maximum * ratio;
        QString label;
        if (metric_ == HistoryMetric::Network) {
            const double kib = labelValue / 1024.0;
            label = kib >= 1024.0
                ? QStringLiteral("%1 MiB/s").arg(kib / 1024.0, 0, 'f', 1)
                : QStringLiteral("%1 KiB/s").arg(kib, 0, 'f', 0);
        } else {
            label = QStringLiteral("%1%").arg(labelValue, 0, 'f', 0);
        }
        painter.setPen(textColor);
        painter.drawText(QRectF(0.0, y - 9.0, 52.0, 18.0), Qt::AlignRight | Qt::AlignVCenter, label);
        painter.setPen(QPen(gridColor, 1, Qt::DotLine));
    }
    painter.setPen(textColor);
    painter.drawText(QRectF(plot.left(), 2.0, plot.width(), 18.0), Qt::AlignLeft, metricName());

    if (points_.empty()) {
        painter.setPen(textColor);
        painter.drawText(plot, Qt::AlignCenter, QStringLiteral("No samples yet"));
        return;
    }

    const QColor primaryColor = palette().color(QPalette::Highlight);
    auto drawLine = [&](auto valueFunction, const QColor& color, qreal width) {
        QPainterPath path;
        bool drawing = false;
        for (std::size_t i = 0; i < points_.size(); ++i) {
            const std::optional<double> value = valueFunction(points_[i]);
            if (!value.has_value() || !std::isfinite(*value)) {
                drawing = false;
                continue;
            }
            const double xRatio = points_.size() == 1
                ? 1.0
                : static_cast<double>(i) / static_cast<double>(points_.size() - 1);
            const double yRatio = std::clamp(*value / maximum, 0.0, 1.0);
            const QPointF point(plot.left() + xRatio * plot.width(), plot.bottom() - yRatio * plot.height());
            if (drawing) {
                path.lineTo(point);
            } else {
                path.moveTo(point);
                drawing = true;
            }
        }
        painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
    };

    if (metric_ == HistoryMetric::Network) {
        const QColor receiveColor = QColor(42, 153, 219);
        const QColor sendColor = QColor(225, 141, 37);
        drawLine([](const HistoryPoint& point) { return point.receiveBytesPerSecond; }, receiveColor, 2.0);
        drawLine([](const HistoryPoint& point) { return point.sendBytesPerSecond; }, sendColor, 2.0);
        painter.setPen(receiveColor);
        painter.drawText(QRectF(plot.right() - 180.0, 2.0, 82.0, 18.0), Qt::AlignRight, QStringLiteral("Receive"));
        painter.setPen(sendColor);
        painter.drawText(QRectF(plot.right() - 84.0, 2.0, 80.0, 18.0), Qt::AlignRight, QStringLiteral("Send"));
    } else {
        drawLine([this](const HistoryPoint& point) { return valueAt(point); }, primaryColor, 2.0);
    }

    const QFontMetrics fontMetrics(painter.font());
    const QString firstTime = points_.front().timestamp.toLocalTime().toString(QStringLiteral("hh:mm:ss"));
    const QString lastTime = points_.back().timestamp.toLocalTime().toString(QStringLiteral("hh:mm:ss"));
    painter.setPen(textColor);
    painter.drawText(QRectF(plot.left(), plot.bottom() + 8.0, 90.0, 18.0), Qt::AlignLeft, firstTime);
    painter.drawText(QRectF(plot.right() - fontMetrics.horizontalAdvance(lastTime), plot.bottom() + 8.0,
                            fontMetrics.horizontalAdvance(lastTime), 18.0), Qt::AlignRight, lastTime);
}

} // namespace ssm
