// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playingrowstyle.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "moc_playingrowstyle.cpp"
#include "util/reducedmotion.h"

namespace {

const ConfigKey kAnimationKey(
        QStringLiteral("[TangoPlayingRow]"), QStringLiteral("Animation"));
const ConfigKey kSpeedKey(
        QStringLiteral("[TangoPlayingRow]"), QStringLiteral("AnimationSpeed"));
const ConfigKey kAnimateHeaderKey(
        QStringLiteral("[TangoPlayingRow]"), QStringLiteral("AnimateTandaHeader"));
const ConfigKey kExpandTandaKey(
        QStringLiteral("[TangoPlayingRow]"), QStringLiteral("ExpandPlayingTanda"));
const ConfigKey kDimKey(
        QStringLiteral("[TangoPlayingRow]"), QStringLiteral("DimOtherRowsPercent"));
const ConfigKey kEnlargeKey(
        QStringLiteral("[TangoPlayingRow]"), QStringLiteral("EnlargePercent"));

// The same in every list, whatever its column widths.
constexpr double kPixelsPerMilli = 0.05;
// How long a gliding title rests at either end.
constexpr double kGlideRestMillis = 2000.0;
constexpr qint64 kBreathMillis = 3200;

// 0 to 1, slow at both ends.
double ease(double progress) {
    return 0.5 - 0.5 * std::cos(std::numbers::pi * progress);
}

} // namespace

PlayingRowStyle::PlayingRowStyle(UserSettingsPointer pConfig, QObject* pParent)
        : QObject(pParent),
          m_pConfig(std::move(pConfig)) {
}

// static
PlayingRowStyle* PlayingRowStyle::shared(const UserSettingsPointer& pConfig) {
    // Lives as long as the process, like TandaColorPalette::shared().
    static PlayingRowStyle* s_pStyle = new PlayingRowStyle(pConfig);
    if (!s_pStyle->m_pConfig && pConfig) {
        s_pStyle->m_pConfig = pConfig;
    }
    return s_pStyle;
}

PlayingRowAnimation PlayingRowStyle::animation() const {
    const int value = m_pConfig ? m_pConfig->getValue(kAnimationKey, 0) : 0;
    return value >= static_cast<int>(PlayingRowAnimation::None) &&
                    value <= static_cast<int>(PlayingRowAnimation::Breathe)
            ? static_cast<PlayingRowAnimation>(value)
            : PlayingRowAnimation::None;
}

void PlayingRowStyle::setAnimation(PlayingRowAnimation animation) {
    if (!m_pConfig || animation == this->animation()) {
        return;
    }
    m_pConfig->setValue(kAnimationKey, static_cast<int>(animation));
    emit changed();
}

int PlayingRowStyle::animationSpeed() const {
    const int speed = m_pConfig ? m_pConfig->getValue(kSpeedKey, 1) : 1;
    return speed == 2 || speed == 4 || speed == 8 ? speed : 1;
}

void PlayingRowStyle::setAnimationSpeed(int speed) {
    if (!m_pConfig || speed == animationSpeed()) {
        return;
    }
    m_pConfig->setValue(kSpeedKey, speed);
    emit changed();
}

int PlayingRowStyle::enlargePercent() const {
    return m_pConfig ? std::clamp(m_pConfig->getValue(kEnlargeKey, kDefaultEnlargePercent),
                               0,
                               kMaxEnlargePercent)
                     : kDefaultEnlargePercent;
}

void PlayingRowStyle::setEnlargePercent(int percent) {
    if (!m_pConfig || percent == enlargePercent()) {
        return;
    }
    m_pConfig->setValue(kEnlargeKey, std::clamp(percent, 0, kMaxEnlargePercent));
    emit changed();
}

bool PlayingRowStyle::animateTandaHeader() const {
    return !m_pConfig || m_pConfig->getValue(kAnimateHeaderKey, true);
}

void PlayingRowStyle::setAnimateTandaHeader(bool animate) {
    if (!m_pConfig || animate == animateTandaHeader()) {
        return;
    }
    m_pConfig->setValue(kAnimateHeaderKey, animate);
    emit changed();
}

bool PlayingRowStyle::expandPlayingTanda() const {
    return m_pConfig && m_pConfig->getValue(kExpandTandaKey, false);
}

void PlayingRowStyle::setExpandPlayingTanda(bool expand) {
    if (!m_pConfig || expand == expandPlayingTanda()) {
        return;
    }
    m_pConfig->setValue(kExpandTandaKey, expand);
    emit changed();
}

int PlayingRowStyle::dimPercent() const {
    return m_pConfig
            ? std::clamp(m_pConfig->getValue(kDimKey, 0), 0, kMaxDimPercent)
            : 0;
}

void PlayingRowStyle::setDimPercent(int percent) {
    if (!m_pConfig || percent == dimPercent()) {
        return;
    }
    m_pConfig->setValue(kDimKey, std::clamp(percent, 0, kMaxDimPercent));
    emit changed();
}

qint64 PlayingRowStyle::elapsedFor(const void* pList) {
    if (m_movingLists.isEmpty()) {
        m_clock.start();
    }
    m_movingLists.insert(pList);
    return m_clock.elapsed();
}

bool PlayingRowStyle::reducedMotion() const {
    return m_reducedMotionForTest ? *m_reducedMotionForTest : mixxx::reducedMotion();
}

namespace playingrowanimation {

double glideOffset(qint64 elapsed, int overflow) {
    const double moveMillis = std::abs(overflow) / kPixelsPerMilli;
    const double oneWay = kGlideRestMillis + moveMillis;
    // It starts in the middle of a rest.
    double time = std::fmod(static_cast<double>(elapsed), 2.0 * oneWay);
    if (time > oneWay) {
        time = 2.0 * oneWay - time;
    }
    const double moved = std::clamp(time - kGlideRestMillis / 2.0, 0.0, moveMillis);
    return std::copysign(moved * kPixelsPerMilli, overflow);
}

double scrollOffset(qint64 elapsed, int distance) {
    return distance > 0
            ? std::fmod(static_cast<double>(elapsed) * kPixelsPerMilli, distance)
            : 0.0;
}

double breath(qint64 elapsed) {
    return ease(2.0 * static_cast<double>(elapsed % kBreathMillis) / kBreathMillis);
}

} // namespace playingrowanimation
