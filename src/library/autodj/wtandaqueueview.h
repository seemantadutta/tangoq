// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QList>
#include <QTimer>
#include <QUuid>

#include "library/autodj/tandaeditor.h"
#include "library/autodj/wtandaview.h"

class QAction;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QPainter;
class PlayingRowStyle;
class QMenu;
class TandaQueueModel;
class TandaQueueState;
enum class TandaType;

/// Editing behavior for tandas: the Auto DJ queue and playlists.
///
/// It edits through the shown model's TandaEditor. A model without one, such
/// as a History session, is shown read-only as WTandaView does, and a model
/// without tandas is an ordinary track table.
///
/// Virtual header rows are command targets only. Ordinary track rows continue
/// through WTrackTableView and retain its loading, editing, drag/drop, and track
/// context-menu behavior.
class WTandaQueueView final : public WTandaView {
    Q_OBJECT

  public:
    WTandaQueueView(QWidget* pParent,
            UserSettingsPointer pConfig,
            Library* pLibrary,
            double backgroundColorOpacity);

    ~WTandaQueueView() override;

    void setModel(QAbstractItemModel* pModel) override;

    /// Shows the playing row as it is this long into its animation, and
    /// repaints only what moved. False when nothing moves now.
    bool showAnimationAt(qint64 elapsed);
    /// How much a row is dimmed, from 0 to 1, because another row plays.
    double dimmingOfRow(int row) const;
    /// Where a tanda of this list starts after it is dropped at this point, or
    /// -1 when there is no such tanda.
    int destinationAnchorForDrop(const QPoint& position, const QUuid& id) const;
    bool staysInPlace(const QList<int>& rows, int destRow) const override;
    bool dropChanges(const QList<int>& rows, const QPoint& position) const override;
    /// Whether these rows are tracks of one tanda and stay in it when they are
    /// dropped at this point. The lower half of its header is inside, and so is
    /// its last track. Any other row and the empty space are outside.
    bool dropStaysInTanda(const QList<int>& rows, const QPoint& position) const;
    /// The main queue and the docked queue show the same list.
    bool showsSameList(const QObject* pView) const override;
    /// The row that the drop line is above when this tanda of this list is
    /// dropped at this point, or a tanda of another list without an id. -1 when
    /// the drop changes nothing.
    int tandaDropLineRow(const QPoint& position, const QUuid& id) const;

    bool isAnimationTimerActive() const {
        return m_animationTimer.isActive();
    }

  public slots:
    void setTrackTableFont(const QFont& font) override;
    void setTrackTableRowHeight(int rowHeight) override;

  protected:
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void dragEnterEvent(QDragEnterEvent* pEvent) override;
    void dragMoveEvent(QDragMoveEvent* pEvent) override;
    void dragLeaveEvent(QDragLeaveEvent* pEvent) override;
    void dropEvent(QDropEvent* pEvent) override;
    int dropLineRowAt(const QPoint& position) const override;
    int dropLineInsetAt(const QPoint& position) const override;
    void dropRows(const QList<int>& rows, const QPoint& position) override;
    // Drag-and-drop and the keyboard both move tracks through here. A move
    // that includes the playing track is refused as a whole.
    void moveRows(QList<int> selectedRows, int destRow) override;
    void keyPressEvent(QKeyEvent* pEvent) override;
    void paintEvent(QPaintEvent* pEvent) override;
    bool outlinesSelectedRow(int row) const override;
    // Tanda-specific wording for the hide/remove confirmation when the selection
    // includes one or more tanda headers; otherwise defers to the track wording.
    bool overrideHideRemoveConfirmationText(
            QString* pTitle, QString* pMessage) const override;
    void showTandaHeaderMenu(const QPoint& globalPos, const QUuid& id) override;
    void prepareTrackMenu(
            WTrackMenu* pTrackMenu, const QModelIndexList& indices) override;

  private slots:
    /// Makes the playing row taller, and every other row the usual height.
    void updateRowHeights();
    /// The DJ changed the size or the animation of the playing row.
    void updatePlayingRowStyle();
    /// Another row plays, or the list was rebuilt.
    void playingRowMoved();

  private:
    void updatePlayingFont();
    void updateAnimationTimer();
    void animationTick();
    void setDragOver(bool over);
    void dimRows(QPainter* pPainter, int firstRow, int lastRow) const;
    /// Back to the look without animation.
    void stopAnimation();
    bool canAnimate() const;
    /// What edits the shown tandas, or null when they cannot be edited.
    TandaEditor* editor() const;
    TandaQueueState* tandaState() const;
    /// Whether tandas can be made or moved now: editable, not searched, and
    /// not a locked playlist.
    bool canEditTandaPositions() const;
    bool isShownListLocked() const;
    /// A playlist filtered by a search. Nothing moves there, by drag or by
    /// keyboard: the rows shown are not where they are stored (2026-12-05).
    bool isSearchedPlaylist() const;
    bool selectedRowsAreHeaders() const;
    /// The selected tandas, top to bottom, or only this one when it is not
    /// selected: what a header menu or drag sends to another list.
    QVector<QUuid> selectedTandaIdsWith(const QUuid& id) const;
    QVector<TandaEditor::TandaCopy> tandaCopiesFor(const QUuid& id) const;
    /// Starts dragging this tanda: to move it within this list, or to copy it
    /// into another as a tanda. Other targets receive its tracks.
    void startTandaDrag(const QUuid& id);
    /// Whether a drag from another list brings tandas this list can take.
    bool acceptsTandasFrom(const QDropEvent* pEvent) const;
    /// The one-based list position a drop at this point lands on: a header
    /// stands for its tanda's first track, and past the last row is the
    /// list's size + 1. -1 when there is no list.
    int dropPosition(const QPoint& position) const;
    /// As dropPosition(), for a drop above this row.
    int positionAboveRow(int row) const;
    /// The tanda that all these rows are tracks of, or null.
    const TandaSpan* tandaOfTracks(const QList<int>& rows) const;
    /// The tanda that these tracks leave at its edge when they are dropped at
    /// this point. Moving them does not end it, as they stay beside it.
    QUuid tandaLeftBy(const QList<int>& rows, const QPoint& position) const;
    /// Ungroups the tanda that tracks leave, and selects them where they are
    /// now, from this one-based position on.
    void leaveTanda(const QUuid& id, int firstPosition, int tracks);
    /// Whether the playing track is among these rows. A message says so.
    bool refuseToMove(const QList<int>& rows);
    void selectRows(const QList<int>& rows);
    static QList<int> rowsDraggedFrom(const WTrackTableView* pView);
    /// Alt+Up on the first track of a tanda, or Alt+Down on the last one.
    bool leaveTandaByKey(bool up);
    /// Where a tanda dropped at this point lands: as dropPosition(), but after
    /// a tanda, never inside it.
    int tandaDropPosition(const QPoint& position) const;
    QVector<int> selectedQueuePositions(bool* pAllLeaves = nullptr) const;
    bool canClassifySelection() const;
    bool selectionContainsTandaLeaves() const;
    // The selected tracks marked as cortinas, and whether that is all of them.
    QList<TrackPointer> selectedCortinas() const;
    bool selectionIsAllCortinas() const;
    void classifySelection(TandaType type);
    void setContextTanda(const QUuid& id);
    void moveContextTanda(bool up);
    // Selects the header of this tanda wherever it now is. A move rebuilds the
    // list and leaves the selection on the old row number, so without this a
    // second Alt+Up/Down would act on whatever row took the tanda's place.
    void selectTandaHeader(const QUuid& id);
    void renameContextTanda();

    // A row that can be found again after the list was rebuilt: a track by its
    // source row, or the header of a tanda.
    struct RowId {
        int sourceRow{-1};
        QUuid tandaId;
    };
    RowId rowId(int row) const;
    // -1 when the row is not shown now.
    int rowOf(const RowId& id) const;
    // Before and after TangoQ expands or collapses a tanda: the selection stays,
    // and so does the top row.
    void rememberRows();
    void restoreRows(const QUuid& id, bool collapsed);
    void scrollRowToTop(int row, int offset = 0);

    void showError(const QString& message);

    QUuid m_contextTandaId;
    QList<QAction*> m_classifyActions;
    QMenu* m_pChangeTandaTypeMenu;
    QAction* m_pTandaSeparator;
    QAction* m_pToggleCollapsedAction;
    QAction* m_pRenameAction;
    QAction* m_pUngroupAction;
    QAction* m_pRemoveAction;
    QAction* m_pMoveUpAction;
    QAction* m_pMoveDownAction;
    PlayingRowStyle* const m_pPlayingRowStyle;
    // While something is dragged over the queue, nothing is dimmed.
    bool m_dragOver{false};
    // Whether tandas are dragged over the queue, and which one of its own.
    bool m_dragsTandas{false};
    QUuid m_draggedTandaId;
    QTimer m_animationTimer;
    bool m_animating{false};
    QTimer m_pauseBlinkTimer;
    bool m_pauseBlinkOn{true};
    // What rememberRows() saw.
    QList<RowId> m_selectedRowIds;
    RowId m_currentRowId;
    int m_currentColumn{-1};
    RowId m_topRowId;
    int m_topRowOffset{0};
};
