#include "live_value_label.h"

#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>

namespace ssm {

LiveValueLabel::LiveValueLabel(QWidget* parent)
    : QLabel(parent), opacityEffect_(new QGraphicsOpacityEffect(this)),
      animation_(new QPropertyAnimation(opacityEffect_, "opacity", this)) {
    setGraphicsEffect(opacityEffect_);
    animation_->setDuration(90);
    animation_->setEasingCurve(QEasingCurve::InOutCubic);
    connect(animation_, &QPropertyAnimation::finished, this, [this] {
        if (fadingOut_) {
            QLabel::setText(pendingText_);
            fadingOut_ = false;
            animation_->setStartValue(opacityEffect_->opacity());
            animation_->setEndValue(1.0);
            animation_->start();
        } else if (pendingText_ != text()) {
            fadeOut();
        }
    });
}

void LiveValueLabel::setLiveText(const QString& text) {
    if (text == pendingText_) {
        return;
    }
    pendingText_ = text;
    if (animation_->state() == QAbstractAnimation::Stopped) {
        fadeOut();
    }
}

void LiveValueLabel::fadeOut() {
    if (pendingText_ == text()) {
        return;
    }
    fadingOut_ = true;
    animation_->setStartValue(opacityEffect_->opacity());
    animation_->setEndValue(0.78);
    animation_->start();
}

} // namespace ssm
