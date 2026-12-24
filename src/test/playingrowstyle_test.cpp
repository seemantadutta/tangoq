// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playingrowstyle.h"

#include <gtest/gtest.h>

#include <QImage>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTableView>
#include <QTest>

#include "library/autodj/playingtitledelegate.h"
#include "test/mixxxtest.h"

namespace {

class PlayingRowStyleTest : public MixxxTest {
};

TEST_F(PlayingRowStyleTest, DefaultsAndSavedChoices) {
    PlayingRowStyle style(config());
    EXPECT_EQ(PlayingRowAnimation::None, style.animation());
    EXPECT_EQ(15, style.enlargePercent());
    EXPECT_EQ(1, style.animationSpeed());
    EXPECT_EQ(0, style.dimPercent());
    EXPECT_TRUE(style.animateTandaHeader());

    QSignalSpy changed(&style, &PlayingRowStyle::changed);
    style.setAnimation(PlayingRowAnimation::Glide);
    style.setEnlargePercent(30);
    EXPECT_EQ(2, changed.count());
    style.setEnlargePercent(30);
    EXPECT_EQ(2, changed.count());

    style.setAnimationSpeed(4);
    EXPECT_EQ(3, changed.count());
    style.setDimPercent(45);
    EXPECT_EQ(4, changed.count());
    style.setAnimateTandaHeader(false);
    EXPECT_EQ(5, changed.count());

    EXPECT_FALSE(style.expandPlayingTanda());
    style.setExpandPlayingTanda(true);
    EXPECT_EQ(6, changed.count());

    const PlayingRowStyle reopened(config());
    EXPECT_TRUE(reopened.expandPlayingTanda());
    EXPECT_EQ(4, reopened.animationSpeed());
    EXPECT_EQ(45, reopened.dimPercent());
    EXPECT_FALSE(reopened.animateTandaHeader());
    EXPECT_EQ(PlayingRowAnimation::Glide, reopened.animation());
    EXPECT_DOUBLE_EQ(1.3, reopened.scale());
}

TEST_F(PlayingRowStyleTest, SettingsOutOfRangeAreSafe) {
    const QString group = QStringLiteral("[TangoPlayingRow]");
    config()->setValue(ConfigKey(group, QStringLiteral("Animation")), 9);
    config()->setValue(ConfigKey(group, QStringLiteral("EnlargePercent")), 900);
    config()->setValue(ConfigKey(group, QStringLiteral("AnimationSpeed")), 3);
    const PlayingRowStyle style(config());
    EXPECT_EQ(1, style.animationSpeed());
    EXPECT_EQ(PlayingRowAnimation::None, style.animation());
    EXPECT_EQ(50, style.enlargePercent());
    config()->setValue(ConfigKey(group, QStringLiteral("DimOtherRowsPercent")), 100);
    EXPECT_EQ(80, style.dimPercent());
}

TEST_F(PlayingRowStyleTest, TheClockStartsOverWhenNoListMoves) {
    PlayingRowStyle style(config());
    int main = 0;
    int docked = 0;
    EXPECT_LT(style.elapsedFor(&main), 30);
    QTest::qSleep(60);
    EXPECT_GE(style.elapsedFor(&docked), 60) << "joins the list that moves";
    style.stopFor(&main);
    EXPECT_GE(style.elapsedFor(&docked), 60);
    style.stopFor(&docked);
    EXPECT_LT(style.elapsedFor(&main), 30);
}

TEST_F(PlayingRowStyleTest, GlideShowsBothEndsAndRestsThere) {
    using playingrowanimation::glideOffset;
    // 100 pixels take 2 seconds, and each rest takes 2 seconds.
    EXPECT_DOUBLE_EQ(0.0, glideOffset(0, 100));
    EXPECT_DOUBLE_EQ(0.0, glideOffset(1000, 100));
    EXPECT_NEAR(50.0, glideOffset(2000, 100), 0.01);
    EXPECT_NEAR(100.0, glideOffset(3000, 100), 0.01);
    EXPECT_NEAR(100.0, glideOffset(5000, 100), 0.01);
    EXPECT_NEAR(50.0, glideOffset(6000, 100), 0.01);
    EXPECT_NEAR(0.0, glideOffset(7500, 100), 0.01);
    EXPECT_NEAR(50.0, glideOffset(10000, 100), 0.01);
    EXPECT_NEAR(-50.0, glideOffset(2000, -100), 0.01) << "a title that fits";
    EXPECT_NEAR(0.0, glideOffset(5000, 0), 0.01);
}

TEST_F(PlayingRowStyleTest, TheSpeedDoesNotDependOnTheColumnWidth) {
    using namespace playingrowanimation;
    for (const int distance : {150, 400, 1200}) {
        EXPECT_NEAR(50.0, glideOffset(3000, distance) - glideOffset(2000, distance), 0.01)
                << distance;
        EXPECT_NEAR(50.0, scrollOffset(2000, distance) - scrollOffset(1000, distance), 0.01)
                << distance;
    }
}

TEST_F(PlayingRowStyleTest, ScrollGoesOneWayAndBreathComesBack) {
    using namespace playingrowanimation;
    EXPECT_DOUBLE_EQ(0.0, scrollOffset(0, 90));
    EXPECT_DOUBLE_EQ(45.0, scrollOffset(900, 90));
    EXPECT_GT(scrollOffset(1790, 90), 89.0);
    EXPECT_NEAR(5.0, scrollOffset(1900, 90), 0.01);

    EXPECT_NEAR(0.0, breath(0), 0.001);
    EXPECT_NEAR(1.0, breath(1600), 0.001);
    EXPECT_NEAR(0.0, breath(3200), 0.001);
}

class PlayingTitleDelegateTest : public MixxxTest {
  protected:
    void SetUp() override {
        m_model.setColumnCount(1);
        m_model.appendRow(new QStandardItem(QStringLiteral(
                "Organito de la Tarde (Instrumental, remastered 1940)")));
        m_model.appendRow(new QStandardItem(QStringLiteral("Tu")));
        m_view.setModel(&m_model);
        m_pDelegate = new PlayingTitleDelegate(&m_view);
        m_view.setItemDelegateForColumn(0, m_pDelegate);
        m_view.setColumnWidth(0, 150);
        m_view.resize(300, 200);
    }

    QImage cell(int row) {
        return m_view.viewport()
                ->grab(m_view.visualRect(m_model.index(row, 0)))
                .toImage();
    }

    QStandardItemModel m_model;
    QTableView m_view;
    PlayingTitleDelegate* m_pDelegate{nullptr};
};

TEST_F(PlayingTitleDelegateTest, ALongAndAShortTitleBothMove) {
    EXPECT_GT(m_pDelegate->overflow(m_model.index(0, 0)), 0);
    EXPECT_LT(m_pDelegate->overflow(m_model.index(1, 0)), 0);

    for (const auto animation : {PlayingRowAnimation::Glide, PlayingRowAnimation::Scroll}) {
        for (const int row : {0, 1}) {
            const int other = 1 - row;
            m_pDelegate->setMotion(row, animation, 0);
            const QImage start = cell(row);
            const QImage otherStart = cell(other);
            m_pDelegate->setMotion(row, animation, 3500);
            EXPECT_NE(start, cell(row));
            EXPECT_EQ(otherStart, cell(other));
        }
    }
}

TEST_F(PlayingTitleDelegateTest, AShortTitleGlidesToTheOtherSideOfItsCell) {
    // The horizontal center of the text, from 0 to 1.
    const auto center = [this](qint64 elapsed) {
        m_pDelegate->setMotion(1, PlayingRowAnimation::Glide, elapsed);
        const QImage image = cell(1);
        const QColor empty = image.pixelColor(image.width() / 2, 3);
        double sum = 0.0;
        int count = 0;
        // Without the grid lines at the edges.
        for (int y = 3; y < image.height() - 3; ++y) {
            for (int x = 0; x < image.width() - 3; ++x) {
                if (image.pixelColor(x, y) != empty) {
                    sum += x;
                    ++count;
                }
            }
        }
        return count > 0 ? sum / count / image.width() : -1.0;
    };
    const double start = center(0);
    EXPECT_GT(start, 0.0);
    EXPECT_LT(start, 0.3);
    // Each way takes a rest of 2 seconds and 20 ms a pixel.
    const int oneWay = 2000 - 20 * m_pDelegate->overflow(m_model.index(1, 0));
    EXPECT_GT(center(oneWay), 0.7);
    EXPECT_NEAR(start, center(2 * oneWay), 0.01);
}

TEST_F(PlayingTitleDelegateTest, StoppingRestoresTheStillTitle) {
    const QImage still = cell(0);
    m_pDelegate->setMotion(0, PlayingRowAnimation::Glide, 3500);
    EXPECT_NE(still, cell(0));
    m_pDelegate->stopMotion();
    EXPECT_EQ(still, cell(0));
}

} // namespace
