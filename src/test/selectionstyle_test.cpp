// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/selectionstyle.h"

#include <gtest/gtest.h>

#include <QSignalSpy>

#include "test/mixxxtest.h"

namespace {

class SelectionStyleTest : public MixxxTest {
};

TEST_F(SelectionStyleTest, DefaultsToAnOutlineAndSavesChoices) {
    SelectionStyle style(config());
    EXPECT_EQ(SelectionStyle::Mode::Outline, style.mode());
    EXPECT_EQ(SelectionStyle::defaultColor(), style.color());

    QSignalSpy changed(&style, &SelectionStyle::changed);
    style.setMode(SelectionStyle::Mode::Filled);
    style.setColor(QColor(0x12, 0x34, 0x56));
    EXPECT_EQ(2, changed.count());
    style.setColor(QColor());
    style.setColor(QColor(0x12, 0x34, 0x56));
    EXPECT_EQ(2, changed.count());

    const SelectionStyle reopened(config());
    EXPECT_EQ(SelectionStyle::Mode::Filled, reopened.mode());
    EXPECT_EQ(QColor(0x12, 0x34, 0x56), reopened.color());
}

TEST_F(SelectionStyleTest, BrokenSettingsAreSafe) {
    const QString group = QStringLiteral("[TangoSelection]");
    config()->setValue(ConfigKey(group, QStringLiteral("Mode")), 7);
    config()->setValue(ConfigKey(group, QStringLiteral("Color")), QStringLiteral("teal-ish"));
    const SelectionStyle style(config());
    EXPECT_EQ(SelectionStyle::Mode::Outline, style.mode());
    EXPECT_EQ(SelectionStyle::defaultColor(), style.color());
}

} // namespace
