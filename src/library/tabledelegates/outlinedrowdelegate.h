// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QAbstractItemDelegate>

/// Paints a selected cell as if it were not selected, so the row keeps its own
/// colors. The view outlines the row, and the current cell in it.
class OutlinedRowDelegate final : public QAbstractItemDelegate {
    Q_OBJECT

  public:
    using QAbstractItemDelegate::QAbstractItemDelegate;

    /// The delegate that does the painting.
    void setCellDelegate(const QAbstractItemDelegate* pDelegate) {
        m_pCellDelegate = pDelegate;
    }

    void paint(QPainter* pPainter,
            const QStyleOptionViewItem& option,
            const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option,
            const QModelIndex& index) const override;

  private:
    const QAbstractItemDelegate* m_pCellDelegate{nullptr};
};
