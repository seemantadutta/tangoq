// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QObject>
#include <QTimer>
#include <QUuid>
#include <functional>
#include <utility>

class PlayingRowStyle;
class TandaQueueState;

/// Expands a collapsed tanda while it plays, when the DJ wants that (see
/// PlayingRowStyle::expandPlayingTanda()), and collapses it afterwards.
///
/// The DJ has the last word: a tanda that the DJ collapses or expands stays
/// that way.
class PlayingTandaExpander final : public QObject {
    Q_OBJECT

  public:
    PlayingTandaExpander(TandaQueueState* pState,
            PlayingRowStyle* pStyle,
            QObject* pParent = nullptr);

    /// The one-based place of the playing track in the queue, or 0.
    void setPlayingPosition(int oneBasedPosition);

    /// Rows do not move while this answers true. By default: while a mouse
    /// button is down, or a menu or a dialog waits for the DJ.
    void setIsBusy(std::function<bool()> isBusy) {
        m_isBusy = std::move(isBusy);
    }

  private:
    void update();
    void collapsedChanged(const QUuid& id);

    TandaQueueState* const m_pState;
    PlayingRowStyle* const m_pStyle;
    std::function<bool()> m_isBusy;
    // An edit changes the tandas and the playing position one after the other,
    // so look only when both are done.
    QTimer m_timer;
    int m_playingPosition{0};
    bool m_enabled{false};
    bool m_changing{false};
    // The playing tanda, once it was looked at.
    QUuid m_playingTanda;
    // The tanda to collapse when it no longer plays.
    QUuid m_expandedTanda;
};
