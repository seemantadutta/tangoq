// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPropertyAnimation>
#include <QSequentialAnimationGroup>

class RecoveryToast final : public QLabel {
  public:
    RecoveryToast(QWidget* parent, const QString& message, int holdMs = 6000)
            : QLabel(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setTextFormat(Qt::PlainText);
        setStyleSheet(QStringLiteral(
                "background: #263643; color: white; "
                "border-radius: 8px; padding: 12px 18px;"));
        setText(fontMetrics().elidedText(message, Qt::ElideRight, parent->width() - 80));
        adjustSize();
        const int x = (parent->width() - width()) / 2;
        move(x, parent->height());
        auto* opacity = new QGraphicsOpacityEffect(this);
        opacity->setOpacity(1.0);
        setGraphicsEffect(opacity);
        auto* sequence = new QSequentialAnimationGroup(this);
        auto* rise = new QPropertyAnimation(this, "pos");
        rise->setDuration(240);
        rise->setEasingCurve(QEasingCurve::OutCubic);
        rise->setEndValue(QPoint(x, parent->height() - height() - 36));
        sequence->addAnimation(rise);
        sequence->addPause(holdMs);
        auto* fade = new QPropertyAnimation(opacity, "opacity");
        fade->setDuration(240);
        fade->setEndValue(0.0);
        sequence->addAnimation(fade);
        connect(sequence, &QSequentialAnimationGroup::finished, this, &QObject::deleteLater);
        show();
        sequence->start();
    }
};
