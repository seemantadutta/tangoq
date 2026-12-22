// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QColor>
#include <QObject>

#include "preferences/usersettings.h"

/// How the track lists show which rows are selected.
///
/// The preferences and every track list use shared(), so a change shows at
/// once. Tests may construct their own.
class SelectionStyle final : public QObject {
    Q_OBJECT

  public:
    enum class Mode {
        /// A light outline. The rows keep their own colors, so a color always
        /// tells what a track is and never that it is selected.
        Outline = 0,
        /// The rows are filled with color().
        Filled = 1,
    };

    explicit SelectionStyle(UserSettingsPointer pConfig, QObject* pParent = nullptr);

    static SelectionStyle* shared(const UserSettingsPointer& pConfig);

    static QColor defaultColor();

    Mode mode() const;
    void setMode(Mode mode);

    QColor color() const;
    void setColor(const QColor& color);

    /// The rules that put this on top of the skin's own selection color.
    QString styleSheet() const;

  signals:
    void changed();

  private:
    UserSettingsPointer m_pConfig;
};
