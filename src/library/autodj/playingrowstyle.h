// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <optional>

#include "preferences/usersettings.h"

enum class PlayingRowAnimation {
    None = 0,
    // The title glides to its end and back, pausing at both.
    Glide = 1,
    // The title scrolls in one direction, round and round.
    Scroll = 2,
    // The band and the title brighten and fade.
    Breathe = 3,
};

/// The DJ's settings for the playing row of the TangoQ queue.
///
/// The preferences and every queue view use shared(), so a change shows at
/// once. Tests may construct their own.
class PlayingRowStyle final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kDefaultEnlargePercent = 15;
    static constexpr int kMaxEnlargePercent = 50;
    static constexpr int kMaxDimPercent = 80;

    explicit PlayingRowStyle(UserSettingsPointer pConfig, QObject* pParent = nullptr);

    static PlayingRowStyle* shared(const UserSettingsPointer& pConfig);

    PlayingRowAnimation animation() const;
    void setAnimation(PlayingRowAnimation animation);

    /// How many times faster than usual the animation runs:
    /// 1, 2, 4 or 8.
    int animationSpeed() const;
    void setAnimationSpeed(int speed);

    /// How much larger the playing tanda, or a playing track outside any tanda,
    /// is than the other rows.
    int enlargePercent() const;
    void setEnlargePercent(int percent);
    double scale() const {
        return 1.0 + enlargePercent() / 100.0;
    }

    /// Whether the header of a collapsed tanda is animated while it stands in
    /// for the playing track.
    bool animateTandaHeader() const;
    void setAnimateTandaHeader(bool animate);

    /// Whether a collapsed tanda expands while it plays. Off by default.
    bool expandPlayingTanda() const;
    void setExpandPlayingTanda(bool expand);

    /// How much the other rows are dimmed while a track plays. 0 is off.
    /// Not in the preferences: a dimmed track looks like one that has played
    /// (decided 2026-12-21).
    int dimPercent() const;
    void setDimPercent(int percent);

    /// How long the animation has been running, in milliseconds. All lists that
    /// move share one clock, so they move together. It starts over when a list
    /// begins to move and no other one does.
    qint64 elapsedFor(const void* pList);
    void stopFor(const void* pList) {
        m_movingLists.remove(pList);
    }

    /// Whether the system asks for less motion. No animation runs then.
    bool reducedMotion() const;
    void setReducedMotionForTest(std::optional<bool> reduced) {
        m_reducedMotionForTest = reduced;
    }

  signals:
    void changed();

  private:
    UserSettingsPointer m_pConfig;
    std::optional<bool> m_reducedMotionForTest;
    QElapsedTimer m_clock;
    QSet<const void*> m_movingLists;
};

/// Where each animation is after some time, in milliseconds.
namespace playingrowanimation {
/// Pixels the title is shifted to the left, from 0 to overflow and back. A
/// negative overflow shifts it to the right.
double glideOffset(qint64 elapsed, int overflow);
/// Pixels the title is shifted to the left, from 0 up to distance.
double scrollOffset(qint64 elapsed, int distance);
/// From 0 (dim) to 1 (bright) and back.
double breath(qint64 elapsed);
} // namespace playingrowanimation
