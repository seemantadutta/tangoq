// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QList>
#include <QRect>

#include "library/autodj/playingrowstyle.h"
#include "library/tabledelegates/defaultdelegate.h"

/// Paints the title column of the queue. The playing track's title can move.
class PlayingTitleDelegate final : public DefaultDelegate {
    Q_OBJECT

  public:
    explicit PlayingTitleDelegate(QTableView* pTableView);

    void paint(QPainter* pPainter,
            const QStyleOptionViewItem& option,
            const QModelIndex& index) const override;

    /// How many pixels of this title do not fit in its cell. Negative when it
    /// fits: the room that is left.
    int overflow(const QModelIndex& index) const;

    /// Shows the title of this row where it is after this long. The view paints
    /// something of the trailing width after the title, which moves along.
    void setMotion(int row,
            PlayingRowAnimation animation,
            qint64 elapsed,
            int trailingWidth = 0);
    void stopMotion() {
        m_row = -1;
    }
    /// The row whose title moves, or -1.
    int movingRow() const {
        return m_row;
    }
    /// The part of the cell the moving title shows in. Spaces before a title
    /// keep their place: a tanda header has its arrow there.
    QRect movingArea(const QModelIndex& index, const QRect& cell) const;
    /// The left edge of each copy of the moving title.
    QList<double> movingLefts(const QModelIndex& index, const QRect& cell) const;
    /// The width of the title without the spaces before it.
    int movingTextWidth(const QModelIndex& index) const;

  private:
    int textWidth(const QModelIndex& index) const;
    QFont fontOf(const QModelIndex& index) const;
    int textMargin() const;

    const QTableView* const m_pTableView;
    int m_row{-1};
    PlayingRowAnimation m_animation{PlayingRowAnimation::None};
    qint64 m_elapsed{0};
    int m_trailingWidth{0};
};
