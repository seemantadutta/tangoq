// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/wtandaqueueview.h"

#include <QAction>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFontMetrics>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <algorithm>
#include <utility>

#include "library/autodj/autodjfeature.h"
#include "library/autodj/autodjqueuereset.h"
#include "library/autodj/cortinaregistry.h"
#include "library/autodj/playingrowstyle.h"
#include "library/autodj/playingtitledelegate.h"
#include "library/autodj/tandaeditor.h"
#include "library/autodj/tandaqueuemodel.h"
#include "library/autodj/tandaqueuestate.h"
#include "library/library.h"
#include "library/playlisttablemodel.h"
#include "moc_wtandaqueueview.cpp"
#include "track/track.h"
#include "util/defs.h"
#include "util/dnd.h"
#include "widget/wtrackmenu.h"

namespace {

const char* kTandaHeaderMimeType = "application/x-mixxx-tanda-header";
constexpr int kProgressPipDiameter = 8;
constexpr int kProgressPipGap = 5;
// From the end of a header's text to its first pip.
constexpr int kProgressPipsLeft = 10;
// The rest of the playing tanda is dimmed this much less.
constexpr double kPlayingGroupDimming = 0.35;
// About 30 frames a second while the playing row moves.
constexpr int kAnimationFrameMillis = 33;
// The drop line starts here when tracks stay in their tanda.
constexpr int kInsideTandaInset = 40;
constexpr int kAnimationIdleMillis = 250;

QUuid tandaIdFromMimeData(const QMimeData* pMimeData) {
    if (!pMimeData || !pMimeData->hasFormat(kTandaHeaderMimeType)) {
        return {};
    }
    return QUuid(QString::fromUtf8(pMimeData->data(kTandaHeaderMimeType)));
}

void drawProgressPip(
        QPainter* pPainter, const QRectF& rect, const QColor& color, QChar state) {
    QPen pen(color);
    pen.setWidth(1);
    pPainter->setPen(pen);
    pPainter->setBrush(Qt::NoBrush);
    pPainter->drawEllipse(rect);

    if (state == QLatin1Char('1')) {
        pPainter->setBrush(color);
        pPainter->drawEllipse(rect);
    } else if (state == QLatin1Char('h')) {
        pPainter->setBrush(color);
        pPainter->drawPie(rect, 90 * 16, 180 * 16);
    }

    pPainter->setBrush(Qt::NoBrush);
    pPainter->drawEllipse(rect);
}

} // namespace

WTandaQueueView::WTandaQueueView(QWidget* pParent,
        UserSettingsPointer pConfig,
        Library* pLibrary,
        double backgroundColorOpacity)
        : WTandaView(pParent,
                  pConfig,
                  pLibrary,
                  backgroundColorOpacity),
          m_pChangeTandaTypeMenu(new QMenu(tr("Change tanda type"), this)),
          m_pTandaSeparator(new QAction(this)),
          m_pToggleCollapsedAction(new QAction(this)),
          m_pRenameAction(new QAction(tr("Rename tanda..."), this)),
          m_pUngroupAction(new QAction(tr("Unmake Tanda"), this)),
          m_pRemoveAction(new QAction(tr("Remove"), this)),
          m_pMoveUpAction(new QAction(tr("Move tanda up"), this)),
          m_pMoveDownAction(new QAction(tr("Move tanda down"), this)),
          m_pPlayingRowStyle(PlayingRowStyle::shared(pConfig)) {
    connect(m_pPlayingRowStyle,
            &PlayingRowStyle::changed,
            this,
            &WTandaQueueView::updatePlayingRowStyle);
    connect(&m_animationTimer,
            &QTimer::timeout,
            this,
            &WTandaQueueView::animationTick);

    m_pauseBlinkTimer.setInterval(500);
    connect(&m_pauseBlinkTimer, &QTimer::timeout, this, [this] {
        m_pauseBlinkOn = !m_pauseBlinkOn;
        // Only the queue has pause marks; do not repaint other lists.
        if (TandaEditor* pEditor = editor(); pEditor && pEditor->isAutoDJQueue()) {
            viewport()->update();
        }
    });
    m_pauseBlinkTimer.start();

    m_pTandaSeparator->setSeparator(true);

    const QList<std::pair<QString, TandaType>> classifyTypes = {
            {tr("Make Tango tanda"), TandaType::Tango},
            {tr("Make Vals tanda"), TandaType::Vals},
            {tr("Make Milonga tanda"), TandaType::Milonga},
            {tr("Make Nuevo / Alternative tanda"), TandaType::NuevoAlternative},
    };
    for (const auto& entry : classifyTypes) {
        QAction* pAction = new QAction(entry.first, this);
        m_classifyActions.append(pAction);
        connect(pAction, &QAction::triggered, this, [this, type = entry.second] {
            classifySelection(type);
        });
    }

    const auto addChangeTypeActions = [this] {
        const QList<std::pair<QString, TandaType>> types = {
                {tr("Tango"), TandaType::Tango},
                {tr("Vals"), TandaType::Vals},
                {tr("Milonga"), TandaType::Milonga},
                {tr("Nuevo / Alternative"), TandaType::NuevoAlternative},
        };
        for (const auto& entry : types) {
            QAction* pAction = m_pChangeTandaTypeMenu->addAction(entry.first);
            connect(pAction, &QAction::triggered, this, [this, type = entry.second] {
                if (TandaEditor* pEditor = editor();
                        pEditor && !m_contextTandaId.isNull()) {
                    pEditor->changeTandaType(m_contextTandaId, type);
                }
            });
        }
    };
    addChangeTypeActions();

    connect(m_pToggleCollapsedAction, &QAction::triggered, this, [this] {
        toggleTanda(m_contextTandaId);
    });
    connect(m_pRenameAction, &QAction::triggered, this, [this] {
        renameContextTanda();
    });
    connect(m_pUngroupAction, &QAction::triggered, this, [this] {
        if (TandaEditor* pEditor = editor();
                pEditor && !m_contextTandaId.isNull()) {
            pEditor->ungroupTanda(m_contextTandaId);
        }
    });
    // Show the same Remove shortcut hint as the track context menu (Cmd+Backspace
    // on macOS). Like a track's right-click Remove, this removes immediately
    // without a confirmation dialog; only the keyboard shortcut confirms.
    m_pRemoveAction->setShortcut(QKeySequence(
            static_cast<int>(kHideRemoveShortcutModifier) | kHideRemoveShortcutKey));
    m_pRemoveAction->setShortcutVisibleInContextMenu(true);
    connect(m_pRemoveAction, &QAction::triggered, this, [this] {
        removeSelectedTracks();
    });
    connect(m_pMoveUpAction, &QAction::triggered, this, [this] {
        moveContextTanda(true);
    });
    connect(m_pMoveDownAction, &QAction::triggered, this, [this] {
        moveContextTanda(false);
    });
}

void WTandaQueueView::setModel(QAbstractItemModel* pModel) {
    if (TandaQueueModel* pOldModel = tandaModel()) {
        stopAnimation();
        disconnect(pOldModel->tandaState(), nullptr, this, nullptr);
        disconnect(pOldModel,
                &QAbstractItemModel::modelReset,
                this,
                &WTandaQueueView::playingRowMoved);
        disconnect(pOldModel,
                &TandaQueueModel::playingVisibleRowChanged,
                this,
                &WTandaQueueView::playingRowMoved);
    }
    WTandaView::setModel(pModel);
    TandaQueueModel* pNewModel = tandaModel();
    if (pNewModel && pNewModel->showsPlayingRow()) {
        // Connected after the base class, so the row header is up to date.
        connect(pNewModel,
                &QAbstractItemModel::modelReset,
                this,
                &WTandaQueueView::playingRowMoved);
        connect(pNewModel,
                &TandaQueueModel::playingVisibleRowChanged,
                this,
                &WTandaQueueView::playingRowMoved);
        connect(pNewModel->tandaState(),
                &TandaQueueState::aboutToCollapseByTangoQ,
                this,
                &WTandaQueueView::rememberRows);
        connect(pNewModel->tandaState(),
                &TandaQueueState::collapsedByTangoQ,
                this,
                &WTandaQueueView::restoreRows);
    }
    updatePlayingRowStyle();
}

void WTandaQueueView::setTrackTableFont(const QFont& font) {
    WTandaView::setTrackTableFont(font);
    updatePlayingRowStyle();
}

void WTandaQueueView::setTrackTableRowHeight(int rowHeight) {
    WTandaView::setTrackTableRowHeight(rowHeight);
    updateRowHeights();
}

void WTandaQueueView::updateRowHeights() {
    const TandaQueueModel* pModel = tandaModel();
    if (!pModel || !pModel->showsPlayingRow()) {
        return;
    }
    QHeaderView* pRows = verticalHeader();
    const int usualHeight = pRows->defaultSectionSize();
    for (int row = 0; row < pRows->count(); ++row) {
        const int height = pModel->isInPlayingTanda(row)
                ? qRound(usualHeight * m_pPlayingRowStyle->scale())
                : usualHeight;
        if (pRows->sectionSize(row) != height) {
            pRows->resizeSection(row, height);
        }
    }
}

void WTandaQueueView::updatePlayingFont() {
    TandaQueueModel* pModel = tandaModel();
    if (!pModel || !pModel->showsPlayingRow()) {
        return;
    }
    QFont playingFont = font();
    playingFont.setBold(true);
    const double scale = m_pPlayingRowStyle->scale();
    if (playingFont.pointSizeF() > 0) {
        playingFont.setPointSizeF(playingFont.pointSizeF() * scale);
    } else {
        playingFont.setPixelSize(qRound(playingFont.pixelSize() * scale));
    }
    pModel->setPlayingFont(playingFont);
}

void WTandaQueueView::updatePlayingRowStyle() {
    stopAnimation();
    updatePlayingFont();
    updateRowHeights();
    updateAnimationTimer();
    viewport()->update();
}

void WTandaQueueView::playingRowMoved() {
    stopAnimation();
    updateRowHeights();
    updateAnimationTimer();
    // Other rows are dimmed now.
    viewport()->update();
}

void WTandaQueueView::updateAnimationTimer() {
    const TandaQueueModel* pModel = tandaModel();
    if (m_pPlayingRowStyle->animation() == PlayingRowAnimation::None || !pModel ||
            pModel->playingVisibleRow() < 0) {
        m_animationTimer.stop();
    } else if (!m_animationTimer.isActive()) {
        m_animationTimer.start(kAnimationIdleMillis);
    }
}

bool WTandaQueueView::canAnimate() const {
    const TandaQueueModel* pModel = tandaModel();
    if (!pModel || pModel->playingVisibleRow() < 0 || !pModel->isPlayingRowAudible() ||
            m_pPlayingRowStyle->animation() == PlayingRowAnimation::None ||
            (pModel->isHeaderRow(pModel->playingVisibleRow()) &&
                    !m_pPlayingRowStyle->animateTandaHeader()) ||
            !isVisible() || window()->isMinimized() ||
            m_pPlayingRowStyle->reducedMotion()) {
        return false;
    }
    const int top = rowViewportPosition(pModel->playingVisibleRow());
    return top < viewport()->height() &&
            top + rowHeight(pModel->playingVisibleRow()) > 0;
}

void WTandaQueueView::animationTick() {
    if (showAnimationAt(m_pPlayingRowStyle->elapsedFor(this))) {
        if (m_animationTimer.interval() != kAnimationFrameMillis) {
            m_animationTimer.setInterval(kAnimationFrameMillis);
        }
        return;
    }
    // Nothing moves: only look now and then whether that changed.
    m_pPlayingRowStyle->stopFor(this);
    if (m_animationTimer.interval() != kAnimationIdleMillis) {
        m_animationTimer.setInterval(kAnimationIdleMillis);
    }
}

bool WTandaQueueView::showAnimationAt(qint64 elapsed) {
    if (!canAnimate()) {
        stopAnimation();
        return false;
    }
    TandaQueueModel* pModel = tandaModel();
    const int row = pModel->playingVisibleRow();
    const PlayingRowAnimation animation = m_pPlayingRowStyle->animation();
    elapsed *= m_pPlayingRowStyle->animationSpeed();
    if (animation == PlayingRowAnimation::Breathe) {
        m_animating = true;
        pModel->setPlayingBreath(playingrowanimation::breath(elapsed));
        viewport()->update(0, rowViewportPosition(row), viewport()->width(), rowHeight(row));
        return true;
    }
    const QModelIndex title = pModel->index(row, pModel->summaryColumn());
    auto* pDelegate = qobject_cast<PlayingTitleDelegate*>(
            itemDelegateForColumn(title.column()));
    if (!pDelegate) {
        stopAnimation();
        return false;
    }
    m_animating = true;
    // The header of a collapsed tanda takes its progress pips along.
    const int pips = static_cast<int>(pModel->tandaProgressStatesForRow(row).size());
    pDelegate->setMotion(row,
            animation,
            elapsed,
            pips > 0 ? kProgressPipsLeft + pips * (kProgressPipDiameter + kProgressPipGap) : 0);
    viewport()->update(visualRect(title));
    return true;
}

void WTandaQueueView::stopAnimation() {
    m_pPlayingRowStyle->stopFor(this);
    if (!m_animating) {
        return;
    }
    m_animating = false;
    if (TandaQueueModel* pModel = tandaModel()) {
        pModel->setPlayingBreath(std::nullopt);
        if (auto* pDelegate = qobject_cast<PlayingTitleDelegate*>(
                    itemDelegateForColumn(pModel->summaryColumn()))) {
            pDelegate->stopMotion();
        }
    }
    viewport()->update();
}

WTandaQueueView::~WTandaQueueView() {
    m_pPlayingRowStyle->stopFor(this);
}

TandaEditor* WTandaQueueView::editor() const {
    TandaQueueModel* pModel = tandaModel();
    return pModel ? pModel->editor() : nullptr;
}

TandaQueueState* WTandaQueueView::tandaState() const {
    TandaEditor* pEditor = editor();
    return pEditor ? pEditor->tandaState() : nullptr;
}

bool WTandaQueueView::isShownListLocked() const {
    TandaQueueModel* pModel = tandaModel();
    return pModel && pModel->isLocked();
}

bool WTandaQueueView::isSearchedPlaylist() const {
    TandaQueueModel* pModel = tandaModel();
    return pModel && pModel->isSearchedPlaylist();
}

bool WTandaQueueView::canEditTandaPositions() const {
    TandaQueueModel* pModel = tandaModel();
    return pModel && pModel->canEditTandaPositions() && !isShownListLocked();
}

void WTandaQueueView::mouseMoveEvent(QMouseEvent* pEvent) {
    if (isSearchedPlaylist() && pEvent->buttons() == Qt::LeftButton) {
        // No drag at all, of tracks or tandas.
        pEvent->accept();
        return;
    }
    if (tandaModel() && !m_pressedHeaderTandaId.isNull() &&
            pEvent->buttons() == Qt::LeftButton &&
            DragAndDropHelper::mouseMoveInitiatesDrag(pEvent)) {
        // Also from History or a locked playlist: there the tanda is only
        // copied out.
        startTandaDrag(m_pressedHeaderTandaId);
        pEvent->accept();
        return;
    }
    if (!canEditTandaPositions()) {
        // Read-only (History), locked or searched: a header does not drag.
        WTandaView::mouseMoveEvent(pEvent);
        return;
    }
    // Skip WTandaView on purpose: it stops a pressed header from dragging,
    // because History is read-only, while the queue and playlists move tandas
    // by their header.
    WTrackTableView::mouseMoveEvent(pEvent); // clazy:exclude=skipped-base-method
}

void WTandaQueueView::dragEnterEvent(QDragEnterEvent* pEvent) {
    if (isSearchedPlaylist()) {
        pEvent->ignore();
        return;
    }
    if (showsSameList(pEvent->source()) && canEditTandaPositions() &&
            !tandaIdFromMimeData(pEvent->mimeData()).isNull()) {
        pEvent->acceptProposedAction();
        return;
    }
    if (acceptsTandasFrom(pEvent)) {
        pEvent->setDropAction(Qt::CopyAction);
        pEvent->accept();
        return;
    }
    WTandaView::dragEnterEvent(pEvent);
}

void WTandaQueueView::dragMoveEvent(QDragMoveEvent* pEvent) {
    // The drop line and the whole set are easy to see while placing a track.
    // Not in dragEnterEvent(): a refused drag never leaves.
    setDragOver(true);
    if (isSearchedPlaylist()) {
        hideDropLine();
        pEvent->ignore();
        return;
    }
    const QUuid ownTandaId = showsSameList(pEvent->source()) && canEditTandaPositions()
            ? tandaIdFromMimeData(pEvent->mimeData())
            : QUuid();
    m_dragsTandas = !ownTandaId.isNull() || acceptsTandasFrom(pEvent);
    if (m_dragsTandas) {
        m_draggedTandaId = ownTandaId;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        showDropLine(pEvent->position().toPoint());
#else
        showDropLine(pEvent->pos());
#endif
        if (ownTandaId.isNull()) {
            pEvent->setDropAction(Qt::CopyAction);
            pEvent->accept();
        } else {
            pEvent->acceptProposedAction();
        }
        return;
    }
    WTandaView::dragMoveEvent(pEvent);
}

void WTandaQueueView::dropEvent(QDropEvent* pEvent) {
    setDragOver(false);
    hideDropLine();
    if (isSearchedPlaylist()) {
        pEvent->ignore();
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPoint dropPoint = pEvent->position().toPoint();
#else
    const QPoint dropPoint = pEvent->pos();
#endif
    if (acceptsTandasFrom(pEvent)) {
        // A tanda from another list arrives as a tanda, where it is dropped.
        QString error;
        const QVector<TandaEditor::TandaCopy> tandas = TandaEditor::decodeTandas(
                pEvent->mimeData()->data(TandaEditor::kTandaMimeType));
        if (editor()->addTandas(tandas, tandaDropPosition(dropPoint), &error).isEmpty() &&
                !error.isEmpty()) {
            showError(error);
        }
        pEvent->setDropAction(Qt::CopyAction);
        pEvent->accept();
        return;
    }
    const QUuid id = tandaIdFromMimeData(pEvent->mimeData());
    if (!showsSameList(pEvent->source()) || id.isNull()) {
        WTandaView::dropEvent(pEvent);
        return;
    }
    TandaEditor* pEditor = editor();
    if (!pEditor || !canEditTandaPositions()) {
        pEvent->ignore();
        return;
    }

    const int destination = destinationAnchorForDrop(dropPoint, id);
    if (destination <= 0) {
        pEvent->ignore();
        return;
    }
    QString error;
    if (!pEditor->moveTanda(id, destination, &error) &&
            !error.isEmpty()) {
        showError(error);
    }
    pEvent->acceptProposedAction();
}

void WTandaQueueView::keyPressEvent(QKeyEvent* pEvent) {
    if (isSearchedPlaylist() && pEvent->key() == kPropertiesShortcutKey &&
            (pEvent->modifiers() & kPropertiesShortcutModifier)) {
        pEvent->accept();
        return;
    }
    if (isSearchedPlaylist() && pEvent->modifiers().testFlag(Qt::AltModifier)) {
        switch (pEvent->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
        case Qt::Key_Home:
        case Qt::Key_End:
            // The keyboard moves of WTrackTableView: refused here, as drags.
            pEvent->accept();
            return;
        default:
            break;
        }
    }
    TandaQueueModel* pModel = tandaModel();
    const QModelIndex current = currentIndex();
    if (pEvent->modifiers().testFlag(Qt::AltModifier) &&
            (pEvent->key() == Qt::Key_Up || pEvent->key() == Qt::Key_Down) &&
            leaveTandaByKey(pEvent->key() == Qt::Key_Up)) {
        pEvent->accept();
        return;
    }
    if (pModel && editor() && current.isValid() && pModel->isHeaderRow(current.row())) {
        const QUuid id = pModel->tandaIdForRow(current.row());
        if (canEditTandaPositions() &&
                pEvent->modifiers().testFlag(Qt::AltModifier) &&
                (pEvent->key() == Qt::Key_Up ||
                        pEvent->key() == Qt::Key_Down)) {
            setContextTanda(id);
            moveContextTanda(pEvent->key() == Qt::Key_Up);
            selectTandaHeader(id);
            pEvent->accept();
            return;
        }
        if (pEvent->matches(QKeySequence::Delete) ||
                pEvent->key() == Qt::Key_Backspace) {
            hideOrRemoveSelectedTracks();
            pEvent->accept();
            return;
        }
    }
    WTandaView::keyPressEvent(pEvent);
}

bool WTandaQueueView::outlinesSelectedRow(int row) const {
    // Nothing covers the red band of the playing row.
    const TandaQueueModel* pModel = tandaModel();
    return WTandaView::outlinesSelectedRow(row) ||
            (pModel && row == pModel->playingVisibleRow());
}

double WTandaQueueView::dimmingOfRow(int row) const {
    const TandaQueueModel* pModel = tandaModel();
    if (!pModel || m_dragOver || row == pModel->playingVisibleRow() ||
            pModel->playingVisibleRow() < 0 ||
            (selectionModel() &&
                    selectionModel()->rowIntersectsSelection(row, QModelIndex()))) {
        return 0.0;
    }
    const auto [first, last] = pModel->playingGroupRows();
    return m_pPlayingRowStyle->dimPercent() / 100.0 *
            (row >= first && row <= last ? kPlayingGroupDimming : 1.0);
}

void WTandaQueueView::dimRows(QPainter* pPainter, int firstRow, int lastRow) const {
    if (m_pPlayingRowStyle->dimPercent() == 0) {
        return;
    }
    for (int row = firstRow; row <= lastRow; ++row) {
        const double dimming = dimmingOfRow(row);
        if (dimming > 0.0) {
            pPainter->fillRect(0,
                    rowViewportPosition(row),
                    rowsRightEdge(),
                    rowHeight(row),
                    QColor(0, 0, 0, qRound(255 * dimming)));
        }
    }
}

void WTandaQueueView::setDragOver(bool over) {
    if (m_dragOver != over) {
        m_dragOver = over;
        viewport()->update();
    }
}

void WTandaQueueView::dragLeaveEvent(QDragLeaveEvent* pEvent) {
    setDragOver(false);
    WTandaView::dragLeaveEvent(pEvent);
}

void WTandaQueueView::paintEvent(QPaintEvent* pEvent) {
    WTandaView::paintEvent(pEvent);

    TandaQueueModel* pModel = tandaModel();
    if (!pModel) {
        return;
    }
    const int firstRow = rowAt(0);
    if (firstRow < 0) {
        return;
    }
    int lastRow = rowAt(viewport()->height() - 1);
    if (lastRow < 0) {
        lastRow = pModel->rowCount() - 1;
    }
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (int row = firstRow; row <= lastRow; ++row) {
        if (!pModel->isHeaderRow(row)) {
            continue;
        }
        const int y = rowViewportPosition(row);
        const int height = rowHeight(row);
        const int centerY = y + height / 2;
        const QModelIndex summaryIndex = pModel->index(row, pModel->summaryColumn());
        const QColor headerColor = pModel->headerTextColor(row);
        const QString progressStates = pModel->tandaProgressStatesForRow(row);
        if (!progressStates.isEmpty()) {
            // Bold, and larger when the header stands for the playing track.
            const QFont headerFont =
                    summaryIndex.data(Qt::FontRole).value<QFont>().resolve(font());
            const QFontMetrics fontMetrics(headerFont);
            const QString label =
                    pModel->data(summaryIndex, Qt::DisplayRole).toString();
            const int pipTop = centerY - kProgressPipDiameter / 2;
            const auto drawPips = [&](double pipLeft) {
                for (const QChar state : progressStates) {
                    drawProgressPip(&painter,
                            QRectF(pipLeft,
                                    pipTop,
                                    kProgressPipDiameter,
                                    kProgressPipDiameter),
                            headerColor,
                            state);
                    pipLeft += kProgressPipDiameter + kProgressPipGap;
                }
            };
            const auto* pDelegate = qobject_cast<PlayingTitleDelegate*>(
                    itemDelegateForColumn(summaryIndex.column()));
            if (pDelegate && pDelegate->movingRow() == row) {
                const QRect cell = visualRect(summaryIndex);
                painter.save();
                painter.setClipRect(pDelegate->movingArea(summaryIndex, cell));
                const QList<double> lefts = pDelegate->movingLefts(summaryIndex, cell);
                for (const double left : lefts) {
                    drawPips(left + pDelegate->movingTextWidth(summaryIndex) +
                            kProgressPipsLeft);
                }
                painter.restore();
            } else {
                drawPips(columnViewportPosition(pModel->summaryColumn()) +
                        fontMetrics.horizontalAdvance(label) + kProgressPipsLeft);
            }
        }
    }

    // Before the bar and the pause lines, which stay bright.
    dimRows(&painter, firstRow, lastRow);

    const int playingRow = pModel->playingVisibleRow();
    if (playingRow >= firstRow && playingRow <= lastRow) {
        painter.fillRect(0,
                rowViewportPosition(playingRow),
                playingrow::kBarWidth,
                rowHeight(playingRow),
                playingrow::kBarColor);
    }

    if (!pModel->playlistModel()->showCortinaMarks()) {
        return;
    }
    QPen pausePen(QColor(0xb6, 0x54, 0x54));
    pausePen.setWidth(2);
    QPen activePausePen(QColor(0xff, 0x66, 0x66));
    activePausePen.setWidth(3);
    for (int row = firstRow; row <= lastRow; ++row) {
        // A collapsed tanda's header carries its last track's line (#84).
        const int sourceRow = pModel->pauseSourceRowForVisibleRow(row);
        if (sourceRow < 0) {
            continue;
        }
        const bool activePause =
                pModel->playlistModel()->isActivePauseAfterRow(sourceRow);
        if (!pModel->playlistModel()->isPauseAfterRow(sourceRow) &&
                !(activePause && m_pauseBlinkOn)) {
            continue;
        }
        painter.setPen(activePause ? activePausePen : pausePen);
        const int y = rowViewportPosition(row) + rowHeight(row) - 1;
        painter.drawLine(0, y, viewport()->width(), y);
    }
}

void WTandaQueueView::prepareTrackMenu(
        WTrackMenu* pTrackMenu, const QModelIndexList& indices) {
    if (!tandaModel() || !editor()) {
        // The library pane shows many lists in turn: hide the tanda items left
        // from an editable one.
        for (QAction* pAction : std::as_const(m_classifyActions)) {
            pAction->setVisible(false);
        }
        m_pTandaSeparator->setVisible(false);
        return;
    }
    const QList<QAction*> actions = pTrackMenu->actions();
    QAction* pBefore = actions.isEmpty() ? nullptr : actions.first();
    if (!pTrackMenu->actions().contains(m_pTandaSeparator)) {
        for (QAction* pAction : std::as_const(m_classifyActions)) {
            pTrackMenu->insertAction(pBefore, pAction);
        }
        pTrackMenu->insertAction(pBefore, m_pTandaSeparator);
    }

    Q_UNUSED(indices);
    const bool canClassify = canClassifySelection();
    for (QAction* pAction : std::as_const(m_classifyActions)) {
        pAction->setVisible(canClassify);
    }
    // "Set as Track" stays available for cortinas inside a tanda, the fix for
    // the red "!" the queue checks put on them.
    pTrackMenu->setCortinaToggleAllowed(
            !selectionContainsTandaLeaves() || selectionIsAllCortinas());

    m_pTandaSeparator->setVisible(canClassify);
}

bool WTandaQueueView::selectedRowsAreHeaders() const {
    TandaQueueModel* pModel = tandaModel();
    if (!pModel || !selectionModel()) {
        return false;
    }
    QSet<int> rows;
    for (const QModelIndex& index : selectionModel()->selectedIndexes()) {
        rows.insert(index.row());
    }
    for (int row : std::as_const(rows)) {
        if (pModel->isHeaderRow(row)) {
            return true;
        }
    }
    return false;
}

bool WTandaQueueView::overrideHideRemoveConfirmationText(
        QString* pTitle, QString* pMessage) const {
    TandaQueueModel* pModel = tandaModel();
    if (!pModel || !selectionModel()) {
        return false;
    }
    QSet<int> rows;
    for (const QModelIndex& index : selectionModel()->selectedIndexes()) {
        rows.insert(index.row());
    }
    int tandaCount = 0;
    for (int row : std::as_const(rows)) {
        if (pModel->isHeaderRow(row)) {
            ++tandaCount;
        }
    }
    if (tandaCount == 0) {
        // No tanda header selected, so this removes plain tracks. Keep the
        // default track wording.
        return false;
    }
    *pTitle = tr("Confirm tanda removal");
    const TandaEditor* pEditor = editor();
    if (pEditor && !pEditor->isAutoDJQueue()) {
        *pMessage = tandaCount > 1
                ? tr("Are you sure you want to remove the selected tandas and "
                     "their tracks from the playlist?")
                : tr("Are you sure you want to remove this tanda and its tracks "
                     "from the playlist?");
        return true;
    }
    *pMessage = tandaCount > 1
            ? tr("Are you sure you want to remove the selected tandas and their "
                 "tracks from the queue?")
            : tr("Are you sure you want to remove this tanda and its tracks "
                 "from the queue?");
    return true;
}

QVector<int> WTandaQueueView::selectedQueuePositions(bool* pAllLeaves) const {
    if (pAllLeaves) {
        *pAllLeaves = true;
    }
    QVector<int> positions;
    TandaQueueModel* pModel = tandaModel();
    if (!pModel || !selectionModel()) {
        if (pAllLeaves) {
            *pAllLeaves = false;
        }
        return positions;
    }
    for (const QModelIndex& index : selectionModel()->selectedRows()) {
        const QModelIndex sourceIndex = pModel->mapToSource(index);
        if (!sourceIndex.isValid()) {
            if (pAllLeaves) {
                *pAllLeaves = false;
            }
            continue;
        }
        positions.append(sourceIndex.row() + 1);
    }
    std::sort(positions.begin(), positions.end());
    return positions;
}

bool WTandaQueueView::canClassifySelection() const {
    if (selectedRowsAreHeaders() || !canEditTandaPositions()) {
        return false;
    }
    TandaQueueModel* pModel = tandaModel();
    const TandaQueueState* pState = tandaState();
    if (!pModel || !pState) {
        return false;
    }
    bool allLeaves = false;
    const QVector<int> positions = selectedQueuePositions(&allLeaves);
    if (!allLeaves || positions.isEmpty()) {
        return false;
    }
    for (int index = 0; index < positions.size(); ++index) {
        const int position = positions.at(index);
        const QModelIndex sourceIndex =
                pModel->playlistModel()->index(position - 1, 0);
        Q_UNUSED(sourceIndex);
        // A cortina in the selection does not hide the action: making the
        // tanda explains the mark and offers to clear it (classifySelection).
        if ((index > 0 && position != positions.at(index - 1) + 1) ||
                pState->spanAtPosition(position)) {
            return false;
        }
    }
    return true;
}

QList<TrackPointer> WTandaQueueView::selectedCortinas() const {
    QList<TrackPointer> cortinas;
    TandaQueueModel* pModel = tandaModel();
    if (!pModel) {
        return cortinas;
    }
    for (int position : selectedQueuePositions()) {
        const QModelIndex sourceIndex =
                pModel->playlistModel()->index(position - 1, 0);
        if (CortinaRegistry::instance().contains(
                    pModel->playlistModel()->getTrackId(sourceIndex))) {
            if (TrackPointer pTrack = pModel->playlistModel()->getTrack(sourceIndex)) {
                cortinas.append(pTrack);
            }
        }
    }
    return cortinas;
}

bool WTandaQueueView::selectionIsAllCortinas() const {
    bool allLeaves = false;
    const QVector<int> positions = selectedQueuePositions(&allLeaves);
    return allLeaves && !positions.isEmpty() &&
            selectedCortinas().size() == positions.size();
}

bool WTandaQueueView::selectionContainsTandaLeaves() const {
    if (selectedRowsAreHeaders()) {
        return true;
    }
    bool allLeaves = false;
    const QVector<int> positions = selectedQueuePositions(&allLeaves);
    const TandaQueueState* pState = tandaState();
    if (!allLeaves || !pState) {
        return false;
    }
    for (int position : positions) {
        if (pState->spanAtPosition(position)) {
            return true;
        }
    }
    return false;
}

void WTandaQueueView::classifySelection(TandaType type) {
    if (!canClassifySelection()) {
        return;
    }
    // A tanda cannot contain a cortina. Cortina marks are remembered, so a
    // track marked by mistake shows up here: say so, and offer to clear it.
    const QList<TrackPointer> cortinas = selectedCortinas();
    if (!cortinas.isEmpty()) {
        const QString what = cortinas.size() == 1
                ? tr("\"%1\" is marked as a cortina.").arg(cortinas.first()->getTitle())
                : tr("%n of the selected tracks are marked as cortinas.",
                          nullptr,
                          static_cast<int>(cortinas.size()));
        QMessageBox box(QMessageBox::Question,
                tr("TangoQ"),
                what + QChar('\n') + tr("A tanda cannot contain a cortina."),
                QMessageBox::NoButton,
                this);
        QPushButton* pUnmark = box.addButton(
                tr("Unmark and make tanda"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(pUnmark);
        box.exec();
        if (box.clickedButton() != pUnmark) {
            return;
        }
        for (const TrackPointer& pTrack : cortinas) {
            CortinaRegistry::instance().unmark(pTrack->getId());
        }
    }
    TandaEditor* pEditor = editor();
    if (!pEditor) {
        return;
    }
    QString error;
    if (pEditor->makeTanda(selectedQueuePositions(), type, &error).isNull() &&
            !error.isEmpty()) {
        showError(error);
    }
}

void WTandaQueueView::setContextTanda(const QUuid& id) {
    m_contextTandaId = id;
    const TandaQueueState* pState = tandaState();
    const TandaSpan* pSpan = pState ? pState->spanById(id) : nullptr;
    m_pToggleCollapsedAction->setText(toggleText(id));
    const bool editable = pSpan && !isShownListLocked();
    m_pChangeTandaTypeMenu->menuAction()->setEnabled(editable);
    m_pRenameAction->setEnabled(editable);
    m_pUngroupAction->setEnabled(editable);
    m_pRemoveAction->setEnabled(editable);
    const bool movable = pSpan && canEditTandaPositions();
    m_pMoveUpAction->setEnabled(movable && pSpan->anchorPosition > 1);
    m_pMoveDownAction->setEnabled(movable &&
            pSpan->anchorPosition + pSpan->members.size() - 1 <
                    pState->queueSnapshot().size());
}

int WTandaQueueView::destinationAnchorForDrop(
        const QPoint& position, const QUuid& id) const {
    const TandaQueueState* pState = tandaState();
    const TandaSpan* pSpan = pState ? pState->spanById(id) : nullptr;
    const int dropAt = tandaDropPosition(position);
    if (!pSpan || dropAt <= 0) {
        return -1;
    }
    // The tracks after the tanda move up to fill its place.
    return dropAt > pSpan->anchorPosition
            ? dropAt - static_cast<int>(pSpan->members.size())
            : dropAt;
}

int WTandaQueueView::dropPosition(const QPoint& position) const {
    return positionAboveRow(dropRowAt(position));
}

int WTandaQueueView::positionAboveRow(int row) const {
    TandaQueueModel* pModel = tandaModel();
    const TandaQueueState* pState = tandaState();
    if (!pModel || !pState || row < 0) {
        return -1;
    }
    if (row >= pModel->rowCount()) {
        return static_cast<int>(pState->queueSnapshot().size()) + 1;
    }
    if (pModel->isHeaderRow(row)) {
        const TandaSpan* pTarget = pState->spanById(pModel->tandaIdForRow(row));
        return pTarget ? pTarget->anchorPosition : -1;
    }
    const int sourceRow = pModel->sourceRowForVisibleRow(row);
    return sourceRow >= 0 ? sourceRow + 1 : -1;
}

int WTandaQueueView::tandaDropPosition(const QPoint& position) const {
    const int dropAt = dropPosition(position);
    const TandaQueueState* pState = tandaState();
    const TandaSpan* pTarget = pState ? pState->spanAtPosition(dropAt) : nullptr;
    return pTarget && pTarget->anchorPosition < dropAt
            ? pTarget->anchorPosition + static_cast<int>(pTarget->members.size())
            : dropAt;
}

int WTandaQueueView::tandaDropLineRow(const QPoint& position, const QUuid& id) const {
    const TandaQueueModel* pModel = tandaModel();
    const TandaQueueState* pState = tandaState();
    const int dropAt = tandaDropPosition(position);
    if (!pModel || !pState || dropAt <= 0) {
        return -1;
    }
    if (!id.isNull()) {
        const TandaSpan* pSpan = pState->spanById(id);
        if (!pSpan || !pModel->canMoveTanda(id) ||
                destinationAnchorForDrop(position, id) == pSpan->anchorPosition) {
            return -1;
        }
    }
    // A header comes before the first track of its tanda.
    const int rows = pModel->rowCount();
    for (int row = 0; row < rows; ++row) {
        if (positionAboveRow(row) == dropAt) {
            return row;
        }
    }
    return rows;
}

int WTandaQueueView::dropLineRowAt(const QPoint& position) const {
    if (m_dragsTandas) {
        return tandaDropLineRow(position, m_draggedTandaId);
    }
    const TandaQueueModel* pModel = tandaModel();
    const auto* pView = qobject_cast<const WTandaQueueView*>(m_pOwnTracksView);
    if (pModel && pView) {
        // moveRows() refuses the playing track.
        const QList<int> rows = pView->getSelectedRowNumbers();
        for (const int row : rows) {
            if (!pModel->canMoveVisibleRow(row)) {
                return -1;
            }
        }
    }
    const int row = WTandaView::dropLineRowAt(position);
    // Other tracks dropped between a header and its first track land above the
    // header.
    return row > 0 && pModel && pModel->isHeaderRow(row - 1) &&
                    positionAboveRow(row - 1) == positionAboveRow(row) &&
                    dropLineInsetAt(position) == 0
            ? row - 1
            : row;
}

int WTandaQueueView::dropLineInsetAt(const QPoint& position) const {
    return !m_dragsTandas && m_pOwnTracksView &&
                    dropStaysInTanda(rowsDraggedFrom(m_pOwnTracksView), position)
            ? kInsideTandaInset
            : 0;
}

QList<int> WTandaQueueView::rowsDraggedFrom(const WTrackTableView* pView) {
    const auto* pTandaView = qobject_cast<const WTandaQueueView*>(pView);
    return pTandaView ? pTandaView->getSelectedRowNumbers() : QList<int>();
}

const TandaSpan* WTandaQueueView::tandaOfTracks(const QList<int>& rows) const {
    const TandaQueueModel* pModel = tandaModel();
    const TandaQueueState* pState = tandaState();
    if (!pModel || !pState || rows.isEmpty()) {
        return nullptr;
    }
    const TandaSpan* pTanda = nullptr;
    for (const int row : rows) {
        const int sourceRow = pModel->isHeaderRow(row) ? -1 : pModel->sourceRowForVisibleRow(row);
        const TandaSpan* pSpan = sourceRow < 0 ? nullptr : pState->spanAtPosition(sourceRow + 1);
        if (!pSpan || (pTanda && pSpan != pTanda)) {
            return nullptr;
        }
        pTanda = pSpan;
    }
    return pTanda;
}

bool WTandaQueueView::dropStaysInTanda(
        const QList<int>& rows, const QPoint& position) const {
    const TandaQueueModel* pModel = tandaModel();
    const TandaSpan* pSpan = tandaOfTracks(rows);
    const int row = rowAt(position.y());
    if (!pSpan || row < 0) {
        return false;
    }
    if (pModel->isHeaderRow(row)) {
        return pModel->tandaIdForRow(row) == pSpan->id && dropRowAt(position) > row;
    }
    return tandaOfTracks({row}) == pSpan;
}

QUuid WTandaQueueView::tandaLeftBy(
        const QList<int>& rows, const QPoint& position) const {
    const TandaSpan* pSpan = tandaOfTracks(rows);
    if (!pSpan || !canEditTandaPositions() || dropStaysInTanda(rows, position)) {
        return {};
    }
    const int dropAt = dropPosition(position);
    return dropAt == pSpan->anchorPosition ||
                    dropAt == pSpan->anchorPosition + pSpan->members.size()
            ? pSpan->id
            : QUuid();
}

bool WTandaQueueView::dropChanges(
        const QList<int>& rows, const QPoint& position) const {
    return !tandaLeftBy(rows, position).isNull() ||
            WTandaView::dropChanges(rows, position);
}

void WTandaQueueView::dropRows(const QList<int>& rows, const QPoint& position) {
    const QUuid id = tandaLeftBy(rows, position);
    if (id.isNull()) {
        WTandaView::dropRows(rows, position);
        return;
    }
    if (refuseToMove(rows)) {
        return;
    }
    const int tracks = static_cast<int>(rows.size());
    const int dropAt = dropPosition(position);
    const bool above = dropAt == tandaOfTracks(rows)->anchorPosition;
    if (WTandaView::dropChanges(rows, position)) {
        WTandaView::moveRows(rows, dropRowAt(position));
    }
    leaveTanda(id, above ? dropAt : dropAt - tracks, tracks);
}

void WTandaQueueView::leaveTanda(const QUuid& id, int firstPosition, int tracks) {
    if (!editor() || !editor()->ungroupTanda(id)) {
        return;
    }
    // The header went, so the tracks have other rows.
    const TandaQueueModel* pModel = tandaModel();
    QList<int> rows;
    for (int sourceRow = firstPosition - 1; sourceRow < firstPosition - 1 + tracks; ++sourceRow) {
        const QModelIndex index =
                pModel->mapFromSource(pModel->playlistModel()->index(sourceRow, 0));
        if (index.isValid()) {
            rows.append(index.row());
        }
    }
    selectRows(rows);
}

bool WTandaQueueView::leaveTandaByKey(bool up) {
    if (!canEditTandaPositions()) {
        return false;
    }
    const QList<int> rows = getSelectedRowNumbers();
    const TandaSpan* pSpan = tandaOfTracks(rows);
    if (!pSpan) {
        return false;
    }
    const auto [first, last] = std::minmax_element(rows.cbegin(), rows.cend());
    const int edge = tandaModel()->sourceRowForVisibleRow(up ? *first : *last) + 1;
    if (*last - *first + 1 != rows.size() ||
            edge != pSpan->anchorPosition + (up ? 0 : pSpan->members.size() - 1)) {
        return false;
    }
    // A copy: the span goes with the tanda.
    const QUuid id = pSpan->id;
    if (!refuseToMove(rows)) {
        leaveTanda(id,
                tandaModel()->sourceRowForVisibleRow(*first) + 1,
                static_cast<int>(rows.size()));
    }
    return true;
}

void WTandaQueueView::selectRows(const QList<int>& rows) {
    if (!selectionModel() || rows.isEmpty()) {
        return;
    }
    const int column = std::max(0, currentIndex().column());
    selectionModel()->setCurrentIndex(
            model()->index(rows.first(), column), QItemSelectionModel::NoUpdate);
    clearSelection();
    for (const int row : rows) {
        selectionModel()->select(model()->index(row, 0),
                QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
}

bool WTandaQueueView::showsSameList(const QObject* pView) const {
    if (pView == this) {
        return true;
    }
    const auto* pOther = qobject_cast<const WTandaQueueView*>(pView);
    const TandaQueueModel* pModel = tandaModel();
    const TandaQueueModel* pOtherModel = pOther ? pOther->tandaModel() : nullptr;
    // The rows are the same too: which tandas are collapsed is shared.
    return pModel && pOtherModel &&
            pModel->playlistModel() == pOtherModel->playlistModel() &&
            pModel->rowCount() == pOtherModel->rowCount();
}

bool WTandaQueueView::staysInPlace(const QList<int>& rows, int destRow) const {
    const TandaQueueModel* pModel = tandaModel();
    if (!pModel || !tandaState()) {
        return WTandaView::staysInPlace(rows, destRow);
    }
    // By place in the list: a header is a row, but not a track.
    QList<int> positions;
    for (const int row : rows) {
        const int sourceRow = pModel->sourceRowForVisibleRow(row);
        if (sourceRow >= 0) {
            positions.append(sourceRow + 1);
        }
    }
    return WTandaView::staysInPlace(positions, positionAboveRow(destRow));
}

bool WTandaQueueView::acceptsTandasFrom(const QDropEvent* pEvent) const {
    return !showsSameList(pEvent->source()) && pEvent->mimeData() &&
            pEvent->mimeData()->hasFormat(TandaEditor::kTandaMimeType) &&
            editor() && !isShownListLocked() && !isSearchedPlaylist();
}

QVector<QUuid> WTandaQueueView::selectedTandaIdsWith(const QUuid& id) const {
    QVector<QUuid> ids;
    TandaQueueModel* pModel = tandaModel();
    if (pModel && selectionModel()) {
        QList<int> rows;
        const QModelIndexList selected = selectionModel()->selectedRows();
        for (const QModelIndex& index : selected) {
            if (pModel->isHeaderRow(index.row())) {
                rows.append(index.row());
            }
        }
        std::sort(rows.begin(), rows.end());
        for (int row : std::as_const(rows)) {
            ids.append(pModel->tandaIdForRow(row));
        }
    }
    if (!ids.contains(id)) {
        ids = {id};
    }
    return ids;
}

QVector<TandaEditor::TandaCopy> WTandaQueueView::tandaCopiesFor(const QUuid& id) const {
    QVector<TandaEditor::TandaCopy> copies;
    TandaQueueModel* pModel = tandaModel();
    const TandaQueueState* pState = pModel ? pModel->tandaState() : nullptr;
    if (!pState) {
        return copies;
    }
    const QVector<QUuid> ids = selectedTandaIdsWith(id);
    for (const QUuid& tandaId : ids) {
        if (const TandaSpan* pSpan = pState->spanById(tandaId)) {
            copies.append(TandaEditor::copyOf(*pSpan));
        }
    }
    return copies;
}

void WTandaQueueView::startTandaDrag(const QUuid& id) {
    TandaQueueModel* pModel = tandaModel();
    if (!pModel) {
        return;
    }
    const QVector<QUuid> ids = selectedTandaIdsWith(id);
    QModelIndexList headerIndices;
    for (int row = 0; row < pModel->rowCount(); ++row) {
        if (pModel->isHeaderRow(row) && ids.contains(pModel->tandaIdForRow(row))) {
            headerIndices.append(pModel->index(row, 0));
        }
    }
    // The tracks as URLs, for targets that take tracks only.
    QMimeData* pMimeData = pModel->mimeData(headerIndices);
    if (!pMimeData) {
        pMimeData = new QMimeData;
    }
    // Within this list, only the pressed tanda moves.
    pMimeData->setData(kTandaHeaderMimeType, id.toString(QUuid::WithoutBraces).toUtf8());
    pMimeData->setData(TandaEditor::kTandaMimeType,
            TandaEditor::encodeTandas(tandaCopiesFor(id)));
    auto* pDrag = new QDrag(this);
    pDrag->setMimeData(pMimeData);
    DragAndDropHelper::setDragIcon(pDrag, this);
    pDrag->exec(Qt::CopyAction | Qt::MoveAction, Qt::MoveAction);
}

void WTandaQueueView::moveContextTanda(bool up) {
    TandaEditor* pEditor = editor();
    if (!pEditor || m_contextTandaId.isNull() || !canEditTandaPositions()) {
        return;
    }
    QString error;
    const bool moved = up
            ? pEditor->moveTandaUp(m_contextTandaId, &error)
            : pEditor->moveTandaDown(m_contextTandaId, &error);
    if (!moved && !error.isEmpty()) {
        showError(error);
    }
}

void WTandaQueueView::selectTandaHeader(const QUuid& id) {
    TandaQueueModel* pModel = tandaModel();
    if (!pModel || id.isNull()) {
        return;
    }
    for (int row = 0; row < pModel->rowCount(); ++row) {
        if (pModel->isHeaderRow(row) && pModel->tandaIdForRow(row) == id) {
            const QModelIndex headerIndex = pModel->index(row,
                    currentIndex().isValid() ? currentIndex().column()
                                             : pModel->summaryColumn());
            selectionModel()->clearSelection();
            selectionModel()->select(headerIndex,
                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
            setCurrentIndex(headerIndex);
            scrollTo(headerIndex);
            return;
        }
    }
}

WTandaQueueView::RowId WTandaQueueView::rowId(int row) const {
    const TandaQueueModel* pModel = tandaModel();
    if (row < 0 || !pModel) {
        return {};
    }
    return pModel->isHeaderRow(row)
            ? RowId{-1, pModel->tandaIdForRow(row)}
            : RowId{pModel->sourceRowForVisibleRow(row), QUuid()};
}

int WTandaQueueView::rowOf(const RowId& id) const {
    const TandaQueueModel* pModel = tandaModel();
    if (id.sourceRow >= 0) {
        return pModel->mapFromSource(pModel->playlistModel()->index(id.sourceRow, 0)).row();
    }
    for (int row = 0; !id.tandaId.isNull() && row < pModel->rowCount(); ++row) {
        if (pModel->isHeaderRow(row) && pModel->tandaIdForRow(row) == id.tandaId) {
            return row;
        }
    }
    return -1;
}

void WTandaQueueView::rememberRows() {
    m_selectedRowIds.clear();
    const QModelIndexList selected = selectionModel()->selectedRows();
    for (const QModelIndex& index : selected) {
        m_selectedRowIds.append(rowId(index.row()));
    }
    m_currentRowId = rowId(currentIndex().row());
    m_currentColumn = currentIndex().column();
    const int topRow = rowAt(0);
    m_topRowId = rowId(topRow);
    m_topRowOffset = topRow < 0 ? 0 : rowViewportPosition(topRow);
}

void WTandaQueueView::restoreRows(const QUuid& id, bool collapsed) {
    // The new rows and the range of the scroll bar.
    executeDelayedItemsLayout();
    updateGeometries();

    int topRow = rowOf(m_topRowId);
    int offset = m_topRowOffset;
    if (topRow < 0 && collapsed) {
        // It was a track of this tanda.
        topRow = rowOf({-1, id});
        offset = 0;
    }
    if (topRow >= 0) {
        scrollRowToTop(topRow, offset);
    }

    if (const int row = rowOf(m_currentRowId); row >= 0) {
        // Making it current must not scroll to it.
        const int scrolled = verticalScrollBar()->value();
        selectionModel()->setCurrentIndex(
                model()->index(row, m_currentColumn), QItemSelectionModel::NoUpdate);
        verticalScrollBar()->setValue(scrolled);
    }
    for (const RowId& selected : std::as_const(m_selectedRowIds)) {
        if (const int row = rowOf(selected); row >= 0) {
            selectionModel()->select(model()->index(row, 0),
                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }
}

void WTandaQueueView::scrollRowToTop(int row, int offset) {
    if (verticalScrollMode() == QAbstractItemView::ScrollPerPixel) {
        verticalScrollBar()->setValue(verticalHeader()->sectionPosition(row) - offset);
    } else {
        verticalScrollBar()->setValue(verticalHeader()->visualIndex(row));
    }
}

void WTandaQueueView::renameContextTanda() {
    TandaQueueModel* pModel = tandaModel();
    if (pModel == nullptr || m_contextTandaId.isNull() || !editor() ||
            isShownListLocked()) {
        return;
    }
    // Prefill the full "label - N track(s)" summary but preselect only the
    // label, so typing replaces the name while the live track count is kept.
    const QString label = pModel->tandaLabel(m_contextTandaId);
    const QString summary = pModel->tandaSummary(m_contextTandaId);

    QInputDialog dialog(this);
    dialog.setWindowTitle(tr("Rename Tanda"));
    dialog.setLabelText(tr("Tanda name:"));
    dialog.setInputMode(QInputDialog::TextInput);
    dialog.setTextValue(summary);
    if (auto* pLineEdit = dialog.findChild<QLineEdit*>()) {
        const int labelLength = static_cast<int>(label.length());
        // Deferred so it runs after the dialog's show-time select-all.
        QTimer::singleShot(0, pLineEdit, [pLineEdit, labelLength] {
            pLineEdit->setSelection(0, labelLength);
        });
    }
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    pModel->renameTandaFromDisplayText(m_contextTandaId, dialog.textValue());
}

void WTandaQueueView::showTandaHeaderMenu(
        const QPoint& globalPos, const QUuid& id) {
    if (id.isNull()) {
        return;
    }
    TandaEditor* pEditor = editor();
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("AutoDJContextMenu"));
    if (pEditor) {
        setContextTanda(id);
        menu.addAction(m_pToggleCollapsedAction);
        menu.addMenu(m_pChangeTandaTypeMenu);
        menu.addAction(m_pRenameAction);
        menu.addAction(m_pUngroupAction);
        menu.addAction(m_pRemoveAction);
    } else if (!isSearchedPlaylist()) {
        // A History session can still be expanded and collapsed.
        connect(menu.addAction(toggleText(id)), &QAction::triggered, this, [this, id] {
            toggleTanda(id);
        });
    }
    // Add the selected tandas to a playlist, as tandas: the track menu's own
    // submenu, so it lists the same playlists and can create one.
    WTrackMenu* pTrackMenu = trackMenu();
    const QVector<TandaEditor::TandaCopy> copies = tandaCopiesFor(id);
    if (pTrackMenu && pTrackMenu->playlistMenu() && !copies.isEmpty() && library()) {
        QModelIndexList indices =
                selectionModel() ? selectionModel()->selectedRows() : QModelIndexList();
        if (indices.isEmpty()) {
            indices = {currentIndex()};
        }
        pTrackMenu->loadTrackModelIndices(indices);
        const QByteArray encoded = TandaEditor::encodeTandas(copies);
        pTrackMenu->setPlaylistSender([this, encoded](int playlistId) {
            QString error;
            if (library()->addTandasToPlaylist(playlistId, encoded, &error) == 0 &&
                    !error.isEmpty()) {
                showError(error);
            }
        });
        menu.addSeparator();
        menu.addMenu(pTrackMenu->playlistMenu());
    }
    // Copy whole tandas from playlists (including locked ones) and History.
    TandaEditor* pQueueEditor = library() ? library()->autoDJTandaEditor() : nullptr;
    if (pQueueEditor && !copies.isEmpty() && tandaModel()->canAddTandaToQueue()) {
        QAction* pAddToQueue = menu.addAction(tr("Add to TangoQ"));
        connect(pAddToQueue, &QAction::triggered, this, [this, pQueueEditor, copies] {
            QString error;
            if (pQueueEditor->addTandas(copies, 0, &error).isEmpty() &&
                    !error.isEmpty()) {
                showError(error);
            }
        });
    }
    if (!pEditor) {
        menu.exec(globalPos);
        if (pTrackMenu) {
            pTrackMenu->setPlaylistSender({});
        }
        return;
    }
    menu.addSeparator();
    menu.addAction(m_pMoveUpAction);
    menu.addAction(m_pMoveDownAction);
    // Same reset offered on loose tracks (WTrackMenu), so a tanda header is not a
    // dead spot for it. Gated to Tango/stopped/not-LIVE/idle by the helper.
    if (pEditor->isAutoDJQueue() && mixxx::canResetAutoDJQueueState()) {
        menu.addSeparator();
        QAction* pReset =
                menu.addAction(tr("Eject decks and reset TangoQ state"));
        connect(pReset, &QAction::triggered, this, [this] {
            mixxx::resetAutoDJQueueState(this);
        });
    }
    menu.exec(globalPos);
    if (pTrackMenu) {
        pTrackMenu->setPlaylistSender({});
    }
}

void WTandaQueueView::moveRows(QList<int> selectedRows, int destRow) {
    if (!refuseToMove(selectedRows)) {
        WTandaView::moveRows(std::move(selectedRows), destRow);
    }
}

bool WTandaQueueView::refuseToMove(const QList<int>& rows) {
    const TandaQueueModel* pModel = tandaModel();
    if (!pModel || std::all_of(rows.cbegin(), rows.cend(), [pModel](int row) {
            return pModel->canMoveVisibleRow(row);
        })) {
        return false;
    }
    showError(AutoDJFeature::playingTrackIsFixedMessage());
    return true;
}

void WTandaQueueView::showError(const QString& message) {
    QMessageBox::information(this, tr("TangoQ"), message);
}
