// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playingtitledelegate.h"

#include <QFontMetrics>
#include <QPainter>
#include <QStyle>
#include <algorithm>

#include "moc_playingtitledelegate.cpp"

namespace {

QString withoutLeadingSpaces(const QString& text) {
    int start = 0;
    while (start < text.size() && text.at(start).isSpace()) {
        ++start;
    }
    return text.mid(start);
}

} // namespace

PlayingTitleDelegate::PlayingTitleDelegate(QTableView* pTableView)
        : DefaultDelegate(pTableView),
          m_pTableView(pTableView) {
}

QFont PlayingTitleDelegate::fontOf(const QModelIndex& index) const {
    return index.data(Qt::FontRole).value<QFont>().resolve(m_pTableView->font());
}

int PlayingTitleDelegate::textMargin() const {
    // As Qt lays out the text of an item.
    return m_pTableView->style()->pixelMetric(
                   QStyle::PM_FocusFrameHMargin, nullptr, m_pTableView) +
            1;
}

int PlayingTitleDelegate::textWidth(const QModelIndex& index) const {
    return QFontMetrics(fontOf(index)).horizontalAdvance(index.data().toString());
}

int PlayingTitleDelegate::movingTextWidth(const QModelIndex& index) const {
    return QFontMetrics(fontOf(index))
            .horizontalAdvance(withoutLeadingSpaces(index.data().toString()));
}

int PlayingTitleDelegate::overflow(const QModelIndex& index) const {
    return textWidth(index) + (index.row() == m_row ? m_trailingWidth : 0) +
            2 * textMargin() - m_pTableView->columnWidth(index.column());
}

void PlayingTitleDelegate::setMotion(int row,
        PlayingRowAnimation animation,
        qint64 elapsed,
        int trailingWidth) {
    m_row = row;
    m_animation = animation;
    m_elapsed = elapsed;
    m_trailingWidth = trailingWidth;
}

QRect PlayingTitleDelegate::movingArea(const QModelIndex& index, const QRect& cell) const {
    const int leadingSpaces = textWidth(index) - movingTextWidth(index);
    return cell.adjusted(textMargin() + leadingSpaces, 0, -textMargin(), 0);
}

QList<double> PlayingTitleDelegate::movingLefts(
        const QModelIndex& index, const QRect& cell) const {
    const QRect area = movingArea(index, cell);
    if (m_animation == PlayingRowAnimation::Scroll) {
        // A second copy follows the first. It enters as the first one leaves.
        const int gap = 2 * QFontMetrics(fontOf(index)).height();
        const int distance = std::max(
                movingTextWidth(index) + m_trailingWidth + gap, area.width());
        const double left =
                area.left() - playingrowanimation::scrollOffset(m_elapsed, distance);
        return {left, left + distance};
    }
    // To the left when the title is cut off, or else through the free room.
    return {area.left() - playingrowanimation::glideOffset(m_elapsed, overflow(index))};
}

void PlayingTitleDelegate::paint(QPainter* pPainter,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const {
    if (index.row() != m_row) {
        DefaultDelegate::paint(pPainter, option, index);
        return;
    }

    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    const QString text = withoutLeadingSpaces(opt.text);
    // The style paints the background, then the text goes on top at its
    // shifted place.
    opt.text.clear();
    m_pTableView->style()->drawControl(
            QStyle::CE_ItemViewItem, &opt, pPainter, m_pTableView);

    const QRect area = movingArea(index, opt.rect);
    const int width = movingTextWidth(index);
    pPainter->save();
    pPainter->setClipRect(area, Qt::IntersectClip);
    pPainter->setFont(opt.font);
    const QVariant color = index.data(Qt::ForegroundRole);
    pPainter->setPen(color.canConvert<QBrush>()
                    ? color.value<QBrush>().color()
                    : opt.palette.color(QPalette::Text));
    const QList<double> lefts = movingLefts(index, opt.rect);
    for (const double left : lefts) {
        pPainter->drawText(QRectF(left, area.top(), width + 1, area.height()),
                Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                text);
    }
    pPainter->restore();
}
