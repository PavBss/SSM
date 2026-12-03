#pragma once

#include <QLabel>

class QGraphicsOpacityEffect;
class QPropertyAnimation;

namespace ssm {

class LiveValueLabel final : public QLabel {
public:
    explicit LiveValueLabel(QWidget* parent = nullptr);
    void setLiveText(const QString& text);

private:
    void fadeOut();

    QGraphicsOpacityEffect* opacityEffect_ = nullptr;
    QPropertyAnimation* animation_ = nullptr;
    QString pendingText_;
    bool fadingOut_ = false;
};

} // namespace ssm
