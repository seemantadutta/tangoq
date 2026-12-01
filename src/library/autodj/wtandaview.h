// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QUuid>

#include "widget/wtracktableview.h"

class TandaQueueModel;

/// Track table that shows tandas: their headers have a triangle and can be
/// expanded and collapsed with the mouse, the keyboard and a menu. Nothing can
/// be edited here; WTandaQueueView adds that for the Auto DJ queue.
///
/// With a model that has no tandas it is an ordinary track table.
class WTandaView : public WTrackTableView {
    Q_OBJECT

  public:
    WTandaView(QWidget* pParent,
            UserSettingsPointer pConfig,
            Library* pLibrary,
            double backgroundColorOpacity);

    void scrollTo(const QModelIndex& index,
            ScrollHint hint = EnsureVisible) override;

  protected:
    void contextMenuEvent(QContextMenuEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void keyPressEvent(QKeyEvent* pEvent) override;
    void paintEvent(QPaintEvent* pEvent) override;

    /// The shown model, or null if it has no tandas.
    TandaQueueModel* tandaModel() const;
    virtual void showTandaHeaderMenu(const QPoint& globalPos, const QUuid& id);
    QString toggleText(const QUuid& id) const;
    void toggleTanda(const QUuid& id);

    /// The tanda whose header the left mouse button was pressed on.
    QUuid m_pressedHeaderTandaId;
};
