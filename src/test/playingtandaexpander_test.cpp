// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playingtandaexpander.h"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QTest>

#include "library/autodj/playingrowstyle.h"
#include "library/autodj/tandaqueuestate.h"
#include "test/mixxxtest.h"

namespace {

// The queue: tanda 1 (positions 1 to 3), a cortina (4), tanda 2 (5 to 7) and
// tanda 3 (8 to 10), all collapsed.
class PlayingTandaExpanderTest : public MixxxTest {
  protected:
    PlayingTandaExpanderTest()
            : m_style(config()),
              m_state(UserSettingsPointer()),
              m_expander(&m_state, &m_style) {
    }

    void SetUp() override {
        for (int id = 1; id <= 10; ++id) {
            m_queue.append(TrackId(QVariant(id)));
        }
        m_state.reconcileQueue(m_queue);
        m_first = makeTanda({1, 2, 3});
        m_second = makeTanda({5, 6, 7});
        m_third = makeTanda({8, 9, 10});
        m_expander.setIsBusy([this] { return m_busy; });
        m_style.setExpandPlayingTanda(true);
        settle();
    }

    QUuid makeTanda(const QVector<int>& positions) {
        const QUuid id = m_state.classify(positions, TandaType::Tango);
        EXPECT_FALSE(id.isNull());
        m_state.setCollapsed(id, true);
        return id;
    }

    static void settle() {
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
    }

    void play(int position) {
        m_expander.setPlayingPosition(position);
        settle();
    }

    // Which of the three tandas are expanded.
    QString expanded() const {
        QString result;
        const QList<QUuid> ids{m_first, m_second, m_third};
        for (int i = 0; i < ids.size(); ++i) {
            const TandaSpan* pSpan = m_state.spanById(ids.at(i));
            if (pSpan && !pSpan->collapsed) {
                result += QString::number(i + 1);
            }
        }
        return result;
    }

    QVector<TrackId> m_queue;
    PlayingRowStyle m_style;
    TandaQueueState m_state;
    PlayingTandaExpander m_expander;
    QUuid m_first;
    QUuid m_second;
    QUuid m_third;
    bool m_busy{false};
};

TEST_F(PlayingTandaExpanderTest, ATandaIsExpandedOnlyWhileItPlays) {
    EXPECT_EQ(QString(), expanded());
    play(1);
    EXPECT_EQ(QStringLiteral("1"), expanded());
    play(3);
    EXPECT_EQ(QStringLiteral("1"), expanded());
    play(4);
    EXPECT_EQ(QString(), expanded());
    play(5);
    EXPECT_EQ(QStringLiteral("2"), expanded());
    // No cortina between these two.
    play(8);
    EXPECT_EQ(QStringLiteral("3"), expanded());
    play(0);
    EXPECT_EQ(QString(), expanded());
}

TEST_F(PlayingTandaExpanderTest, NothingChangesWhenItIsOff) {
    m_style.setExpandPlayingTanda(false);
    play(1);
    play(5);
    EXPECT_EQ(QString(), expanded());
}

TEST_F(PlayingTandaExpanderTest, ATandaThatTheDjCollapsesStaysCollapsed) {
    play(1);
    ASSERT_EQ(QStringLiteral("1"), expanded());
    m_state.setCollapsed(m_first, true);
    settle();
    play(2);
    EXPECT_EQ(QString(), expanded());
}

TEST_F(PlayingTandaExpanderTest, ATandaThatTheDjExpandedStaysExpanded) {
    m_state.setCollapsed(m_first, false);
    play(1);
    play(4);
    EXPECT_EQ(QStringLiteral("1"), expanded());

    // Collapsed and expanded again while it plays: now it is the DJ's choice.
    play(5);
    m_state.setCollapsed(m_second, true);
    m_state.setCollapsed(m_second, false);
    play(8);
    EXPECT_EQ(QStringLiteral("123"), expanded());
}

TEST_F(PlayingTandaExpanderTest, TurningItOnExpandsThePlayingTanda) {
    m_style.setExpandPlayingTanda(false);
    play(2);
    ASSERT_EQ(QString(), expanded());
    m_style.setExpandPlayingTanda(true);
    settle();
    EXPECT_EQ(QStringLiteral("1"), expanded());
    // Another setting does not expand it again.
    m_state.setCollapsed(m_first, true);
    m_style.setEnlargePercent(30);
    settle();
    EXPECT_EQ(QString(), expanded());
}

TEST_F(PlayingTandaExpanderTest, TurningItOffLeavesTheTandaAsItIs) {
    play(1);
    m_style.setExpandPlayingTanda(false);
    play(4);
    EXPECT_EQ(QStringLiteral("1"), expanded());
}

TEST_F(PlayingTandaExpanderTest, ATandaMadeAroundThePlayingTrackExpands) {
    m_state.ungroup(m_first);
    play(2);
    ASSERT_EQ(QString(), expanded());
    m_first = makeTanda({1, 2, 3});
    settle();
    EXPECT_EQ(QStringLiteral("1"), expanded());
}

TEST_F(PlayingTandaExpanderTest, AnEditAboveThePlayingTandaExpandsNoOtherOne) {
    play(5);
    ASSERT_EQ(QStringLiteral("2"), expanded());
    // The cortina is removed: the tandas know that before the position does.
    m_queue.remove(3);
    m_state.reconcileQueue(m_queue);
    m_expander.setPlayingPosition(4);
    settle();
    EXPECT_EQ(QStringLiteral("2"), expanded());
    play(7);
    EXPECT_EQ(QStringLiteral("3"), expanded());
}

TEST_F(PlayingTandaExpanderTest, RowsStayStillWhileTheDjIsBusy) {
    m_busy = true;
    play(1);
    QTest::qWait(400);
    EXPECT_EQ(QString(), expanded());
    m_busy = false;
    QTest::qWait(400);
    EXPECT_EQ(QStringLiteral("1"), expanded());
}

} // namespace
