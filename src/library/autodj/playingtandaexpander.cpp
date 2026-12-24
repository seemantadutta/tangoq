// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playingtandaexpander.h"

#include <QApplication>

#include "library/autodj/playingrowstyle.h"
#include "library/autodj/tandaqueuestate.h"
#include "moc_playingtandaexpander.cpp"

namespace {

// How long to wait before looking again whether the DJ is done.
constexpr int kBusyMillis = 200;

} // namespace

PlayingTandaExpander::PlayingTandaExpander(TandaQueueState* pState,
        PlayingRowStyle* pStyle,
        QObject* pParent)
        : QObject(pParent),
          m_pState(pState),
          m_pStyle(pStyle),
          m_isBusy([] {
              return QApplication::mouseButtons() != Qt::NoButton ||
                      QApplication::activePopupWidget() ||
                      QApplication::activeModalWidget();
          }),
          m_enabled(pStyle->expandPlayingTanda()) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &PlayingTandaExpander::update);
    const auto updateSoon = [this] {
        m_timer.start(0);
    };
    connect(m_pState, &TandaQueueState::spansChanged, this, updateSoon);
    connect(m_pStyle, &PlayingRowStyle::changed, this, updateSoon);
    connect(m_pState,
            &TandaQueueState::collapsedChanged,
            this,
            &PlayingTandaExpander::collapsedChanged);
}

void PlayingTandaExpander::setPlayingPosition(int oneBasedPosition) {
    m_playingPosition = oneBasedPosition;
    m_timer.start(0);
}

void PlayingTandaExpander::update() {
    if (m_isBusy()) {
        m_timer.start(kBusyMillis);
        return;
    }
    const bool wasEnabled = m_enabled;
    m_enabled = m_pStyle->expandPlayingTanda();
    if (!m_enabled) {
        m_expandedTanda = QUuid();
    }
    const TandaSpan* pSpan = m_pState->spanAtPosition(m_playingPosition);
    const QUuid playing = pSpan ? pSpan->id : QUuid();
    if (!m_enabled || (wasEnabled && playing == m_playingTanda)) {
        m_playingTanda = playing;
        return;
    }
    m_playingTanda = playing;
    m_changing = true;
    if (m_expandedTanda != playing) {
        m_pState->setCollapsedByTangoQ(m_expandedTanda, true);
        m_expandedTanda = QUuid();
    }
    if (m_pState->setCollapsedByTangoQ(playing, false)) {
        m_expandedTanda = playing;
    }
    m_changing = false;
}

void PlayingTandaExpander::collapsedChanged(const QUuid& id) {
    if (!m_changing && id == m_expandedTanda) {
        // The DJ's choice from now on.
        m_expandedTanda = QUuid();
    }
}
