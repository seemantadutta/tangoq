// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/selectionstyle.h"

#include <utility>

#include "library/autodj/tandacolorpalette.h"
#include "moc_selectionstyle.cpp"

namespace {

const ConfigKey kModeKey(QStringLiteral("[TangoSelection]"), QStringLiteral("Mode"));
const ConfigKey kColorKey(QStringLiteral("[TangoSelection]"), QStringLiteral("Color"));

} // namespace

SelectionStyle::SelectionStyle(UserSettingsPointer pConfig, QObject* pParent)
        : QObject(pParent),
          m_pConfig(std::move(pConfig)) {
}

// static
SelectionStyle* SelectionStyle::shared(const UserSettingsPointer& pConfig) {
    // Lives as long as the process, like TandaColorPalette::shared().
    static SelectionStyle* s_pStyle = new SelectionStyle(pConfig);
    if (!s_pStyle->m_pConfig && pConfig) {
        s_pStyle->m_pConfig = pConfig;
    }
    return s_pStyle;
}

// static
QColor SelectionStyle::defaultColor() {
    // A neutral gray, which stands for no type of music.
    return QColor(0x6c, 0x6c, 0x6c);
}

SelectionStyle::Mode SelectionStyle::mode() const {
    const int value = m_pConfig ? m_pConfig->getValue(kModeKey, 0) : 0;
    return value == static_cast<int>(Mode::Filled) ? Mode::Filled : Mode::Outline;
}

void SelectionStyle::setMode(Mode mode) {
    if (!m_pConfig || mode == this->mode()) {
        return;
    }
    m_pConfig->setValue(kModeKey, static_cast<int>(mode));
    emit changed();
}

QColor SelectionStyle::color() const {
    const QColor configured(m_pConfig ? m_pConfig->getValueString(kColorKey) : QString());
    return configured.isValid() ? configured : defaultColor();
}

void SelectionStyle::setColor(const QColor& color) {
    if (!m_pConfig || !color.isValid() || color == this->color()) {
        return;
    }
    m_pConfig->setValue(kColorKey, color.name(QColor::HexRgb));
    emit changed();
}

QString SelectionStyle::styleSheet() const {
    if (mode() == Mode::Outline) {
        // The view paints the outline.
        return QStringLiteral(
                "WTrackTableView { selection-background-color: transparent; }"
                "WTrackTableView::item:selected { background-color: transparent; }");
    }
    const QColor background = color();
    return QStringLiteral(
            "WTrackTableView { selection-background-color: %1; selection-color: %2; }"
            "WTrackTableView::item:selected { background-color: %1; }")
            .arg(background.name(QColor::HexRgb),
                    TandaColorPalette::autoTextColor(background).name(QColor::HexRgb));
}
