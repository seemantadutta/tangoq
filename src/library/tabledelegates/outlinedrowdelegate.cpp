// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/tabledelegates/outlinedrowdelegate.h"

#include <QBrush>
#include <QPainter>

#include "moc_outlinedrowdelegate.cpp"

void OutlinedRowDelegate::paint(QPainter* pPainter,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const {
    if (!m_pCellDelegate) {
        return;
    }
    QStyleOptionViewItem opt = option;
    opt.state.setFlag(QStyle::State_Selected, false);
    // The skins darken the current cell of a row that is not selected.
    opt.state.setFlag(QStyle::State_HasFocus, false);
    // Qt has painted the cell as selected already. The background of the row
    // covers that, but not whole in every style: on Windows lines stay visible.
    const QBrush background = index.data(Qt::BackgroundRole).value<QBrush>();
    if (background.style() != Qt::NoBrush && background.isOpaque()) {
        pPainter->fillRect(opt.rect, background);
    }
    m_pCellDelegate->paint(pPainter, opt, index);
}

QSize OutlinedRowDelegate::sizeHint(const QStyleOptionViewItem& option,
        const QModelIndex& index) const {
    return m_pCellDelegate ? m_pCellDelegate->sizeHint(option, index) : QSize();
}
