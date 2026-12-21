// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/wtandaview.h"

#include <QBrush>
#include <QContextMenuEvent>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <utility>

#include "library/autodj/tandaqueuemodel.h"
#include "moc_wtandaview.cpp"

namespace {

constexpr int kDisclosureHitWidth = 24;

} // namespace

WTandaView::WTandaView(QWidget* pParent,
        UserSettingsPointer pConfig,
        Library* pLibrary,
        double backgroundColorOpacity)
        : WTrackTableView(pParent,
                  std::move(pConfig),
                  pLibrary,
                  backgroundColorOpacity) {
}

void WTandaView::scrollTo(const QModelIndex& index, ScrollHint hint) {
    if (!tandaModel()) {
        WTrackTableView::scrollTo(index, hint);
        return;
    }
    // The Title column is usually wider than the docked panel. Qt then aligns
    // the current cell's left edge with the viewport, which pushes the #,
    // Preview and Item Type columns out of sight on every click. The list is
    // navigated by row, so scroll vertically only and keep the column offset.
    const int horizontalPosition = horizontalScrollBar()->value();
    WTrackTableView::scrollTo(index, hint);
    horizontalScrollBar()->setValue(horizontalPosition);
}

void WTandaView::contextMenuEvent(QContextMenuEvent* pEvent) {
    TandaQueueModel* pModel = tandaModel();
    const QModelIndex clicked = indexAt(pEvent->pos());
    const int row = rowAt(pEvent->pos().y());
    if (!pModel || row < 0) {
        WTrackTableView::contextMenuEvent(pEvent);
        return;
    }

    if (pModel->isHeaderRow(row)) {
        const QModelIndex headerIndex = pModel->index(row,
                clicked.isValid() ? clicked.column() : pModel->summaryColumn());
        if (!selectionModel()->isRowSelected(row, QModelIndex())) {
            selectionModel()->clearSelection();
            selectionModel()->select(headerIndex,
                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
            setCurrentIndex(headerIndex);
        }
        pEvent->accept();
        showTandaHeaderMenu(
                pEvent->globalPos(), pModel->tandaIdForRow(row));
        return;
    }

    WTrackTableView::contextMenuEvent(pEvent);
}

void WTandaView::mousePressEvent(QMouseEvent* pEvent) {
    TandaQueueModel* pModel = tandaModel();
    const int row = rowAt(pEvent->pos().y());
    m_pressedHeaderTandaId = {};
    const int summaryLeft = pModel ? columnViewportPosition(pModel->summaryColumn()) : -1;
    if (pEvent->button() == Qt::LeftButton && pModel && !pModel->isSearchedPlaylist() &&
            pModel->isHeaderRow(row) && summaryLeft >= 0 &&
            pEvent->pos().x() >= summaryLeft &&
            pEvent->pos().x() < summaryLeft + kDisclosureHitWidth) {
        toggleTanda(pModel->tandaIdForRow(row));
        pEvent->accept();
        return;
    }
    if (pEvent->button() == Qt::LeftButton && pModel &&
            pModel->isHeaderRow(row)) {
        m_pressedHeaderTandaId = pModel->tandaIdForRow(row);
    }
    WTrackTableView::mousePressEvent(pEvent);
}

void WTandaView::mouseDoubleClickEvent(QMouseEvent* pEvent) {
    TandaQueueModel* pModel = tandaModel();
    const int row = rowAt(pEvent->pos().y());
    if (pModel && pModel->isHeaderRow(row)) {
        toggleTanda(pModel->tandaIdForRow(row));
        pEvent->accept();
        return;
    }
    WTrackTableView::mouseDoubleClickEvent(pEvent);
}

void WTandaView::mouseMoveEvent(QMouseEvent* pEvent) {
    if (!m_pressedHeaderTandaId.isNull() && pEvent->buttons() == Qt::LeftButton) {
        // A header is not a track and cannot be dragged to a deck.
        pEvent->accept();
        return;
    }
    WTrackTableView::mouseMoveEvent(pEvent);
}

void WTandaView::keyPressEvent(QKeyEvent* pEvent) {
    TandaQueueModel* pModel = tandaModel();
    const QModelIndex current = currentIndex();
    if (pModel && current.isValid() && pModel->isHeaderRow(current.row())) {
        if (pEvent->key() == Qt::Key_Return || pEvent->key() == Qt::Key_Enter ||
                pEvent->key() == Qt::Key_Space) {
            toggleTanda(pModel->tandaIdForRow(current.row()));
            pEvent->accept();
            return;
        }
        if (pEvent->matches(QKeySequence::Cut) ||
                pEvent->matches(QKeySequence::Copy)) {
            pEvent->accept();
            return;
        }
    }
    WTrackTableView::keyPressEvent(pEvent);
}

void WTandaView::paintEvent(QPaintEvent* pEvent) {
    WTrackTableView::paintEvent(pEvent);

    TandaQueueModel* pModel = tandaModel();
    const int firstRow = rowAt(0);
    if (!pModel || firstRow < 0 || pModel->isSearchedPlaylist()) {
        return;
    }
    int lastRow = rowAt(viewport()->height() - 1);
    if (lastRow < 0) {
        lastRow = pModel->rowCount() - 1;
    }
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing, true);
    const int disclosureLeft = columnViewportPosition(pModel->summaryColumn());
    for (int row = firstRow; row <= lastRow; ++row) {
        if (!pModel->isHeaderRow(row)) {
            continue;
        }
        const int centerY = rowViewportPosition(row) + rowHeight(row) / 2;
        const QColor headerColor = pModel->headerTextColor(row);
        painter.setPen(QPen(headerColor));
        painter.setBrush(QBrush(headerColor));
        const int x = disclosureLeft >= 0 ? disclosureLeft + 8 : 8;
        QPolygon triangle;
        if (pModel->isTandaCollapsed(pModel->tandaIdForRow(row))) {
            triangle << QPoint(x, centerY - 5)
                     << QPoint(x, centerY + 5)
                     << QPoint(x + 6, centerY);
        } else {
            triangle << QPoint(x - 2, centerY - 3)
                     << QPoint(x + 8, centerY - 3)
                     << QPoint(x + 3, centerY + 4);
        }
        painter.drawPolygon(triangle);
    }
}

TandaQueueModel* WTandaView::tandaModel() const {
    return qobject_cast<TandaQueueModel*>(model());
}

void WTandaView::showTandaHeaderMenu(const QPoint& globalPos, const QUuid& id) {
    if (id.isNull()) {
        return;
    }
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("AutoDJContextMenu"));
    connect(menu.addAction(toggleText(id)), &QAction::triggered, this, [this, id] {
        toggleTanda(id);
    });
    menu.exec(globalPos);
}

QString WTandaView::toggleText(const QUuid& id) const {
    const TandaQueueModel* pModel = tandaModel();
    return pModel && pModel->isTandaCollapsed(id) ? tr("Expand tanda")
                                                  : tr("Collapse tanda");
}

void WTandaView::toggleTanda(const QUuid& id) {
    if (TandaQueueModel* pModel = tandaModel()) {
        pModel->toggleTanda(id);
    }
}
