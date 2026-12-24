#pragma once

#include <QAbstractItemModel>
#include <QPointer>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <optional>

#include "control/controlproxy.h"
#include "control/pollingcontrolproxy.h"
#include "library/dao/playlistdao.h"
#include "library/trackmodel.h" // Can't forward declare enums
#include "preferences/usersettings.h"
#include "util/duration.h"
#include "util/parented_ptr.h"
#include "widget/wlibrarytableview.h"

class ControlProxy;
class DlgTagFetcher;
class DlgTrackInfo;
class ExternalTrackCollection;
class Library;
class OutlinedRowDelegate;
class SelectionStyle;
class WTrackMenu;

class WTrackTableView : public WLibraryTableView {
    Q_OBJECT
  public:
    WTrackTableView(
            QWidget* pParent,
            UserSettingsPointer pConfig,
            Library* pLibrary,
            double backgroundColorOpacity);
    ~WTrackTableView() override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    /// Lets a selected row with an outline keep its own colors.
    QAbstractItemDelegate* itemDelegateForIndex(const QModelIndex& index) const override;
#endif
#ifdef __LINUX__
    void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;
#endif
    void contextMenuEvent(QContextMenuEvent * event) override;
    QString columnNameOfIndex(const QModelIndex& index) const;
    void onSearch(const QString& text) override;
    void onShow() override;
    bool hasFocus() const override;
    void setFocus() override;
    void pasteFromSidebar() override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* pEvent) override;
    void activateSelectedTrack();
    void loadSelectedTrackToGroup(const QString& group, bool play);
    void assignNextTrackColor() override;
    void assignPreviousTrackColor() override;
    TrackModel::SortColumnId getColumnIdFromCurrentIndex() override;
    /// Without the tracks of external lists that are not in the library.
    QList<TrackId> getSelectedTrackIds() const;
    bool isTrackInCurrentView(const TrackId& trackId);
    void setSelectedTracks(const QList<TrackId>& tracks);
    TrackId getCurrentTrackId() const;
    bool setCurrentTrackId(const TrackId& trackId, int column = 0, bool scrollToTrack = false);

    void addToAutoDJBottom();
    void addToAutoDJTop();
    void addToAutoDJReplace();
    void selectTrack(const TrackId&);

    void removeSelectedTracks();
    void cutSelectedTracks();
    void copySelectedTracks();
    void pasteTracks(const QModelIndex& index);

    void moveSelection(int delta);
    virtual void moveRows(QList<int> selectedRows, int destRow);
    /// The row that a drop at this point lands above: the one below the nearest
    /// edge between two rows, also beside the columns. The number of rows when
    /// it lands at the end.
    int dropRowAt(const QPoint& position) const;
    /// The row that the drop line is above while something is dragged over the
    /// list. The number of rows when it is at the end, -1 when there is none.
    int dropLineRow() const;
    /// Whether moving these rows above that one leaves the order as it is.
    virtual bool staysInPlace(const QList<int>& rows, int destRow) const;
    /// Whether dropping these rows of this list at this point changes anything.
    virtual bool dropChanges(const QList<int>& rows, const QPoint& position) const;
    /// Whether this is a track list that shows the same list as this one, or
    /// this one itself. A drag between the two moves tracks instead of adding
    /// them again.
    virtual bool showsSameList(const QObject* pView) const;
    /// Moves the selected tracks of a view that shows the same list to where a
    /// drop at this point lands.
    void moveSelectedTracksFrom(WTrackTableView* pView, const QPoint& position);
    /// Which way the list scrolls while something is dragged at this point:
    /// -1 is up, 1 is down and 0 is not at all.
    int dragScrollDirection(const QPoint& position) const;
    void moveSelectedTracks(QKeyEvent* event);
    void selectTracksById(const QList<TrackId>& tracks, int prevColumn);
    void selectTracksByPosition(const QList<int>& positions, int prevColum);

    double getBackgroundColorOpacity() const {
        return m_backgroundColorOpacity;
    }

    Q_PROPERTY(QColor focusBorderColor
                    MEMBER m_focusBorderColor
                            NOTIFY focusBorderColorChanged
                                    DESIGNABLE true);
    QColor getFocusBorderColor() const {
        return m_focusBorderColor;
    }

    // Default color for played tracks' text color. #555555, bit darker than Qt::darkgray.
    // BaseTrackTableModel uses this for the ForegroundRole of played tracks.
    static constexpr const char* kDefaultTrackPlayedColor = "#555555";
    Q_PROPERTY(QColor trackPlayedColor
                    MEMBER m_trackPlayedColor
                            NOTIFY trackPlayedColorChanged
                                    DESIGNABLE true);
    QColor getTrackPlayedColor() const {
        return m_trackPlayedColor;
    }
    // Default color for missing tracks' text color. #ee0000, bit darker than Qt::red.
    // BaseTrackTableModel uses this for the ForegroundRole of missing tracks.
    static constexpr const char* kDefaultTrackMissingColor = "#ff0000";
    Q_PROPERTY(QColor trackMissingColor
                    MEMBER m_trackMissingColor
                            NOTIFY trackMissingColorChanged
                                    DESIGNABLE true);
    QColor getTrackMissingColor() const {
        return m_trackMissingColor;
    }

  signals:
    void trackMenuVisible(bool visible);
    void focusBorderColorChanged(QColor col);
    void trackPlayedColorChanged(QColor col);
    void trackMissingColorChanged(QColor col);

  public slots:
    void loadTrackModel(QAbstractItemModel* model, bool restoreState = false);
    void slotMouseDoubleClicked(const QModelIndex &);
    void slotUnhide();
    void slotPurge();
    void slotDeleteTracksFromDisk();
    void slotShowHideTrackMenu(bool show);

    void slotSaveCurrentViewState() {
        saveCurrentViewState();
    };
    bool slotRestoreCurrentViewState() {
        return restoreCurrentViewState();
    };
    void slotrestoreCurrentIndex() {
        restoreCurrentIndex();
    }

  private slots:
    void doSortByColumn(int headerSection, Qt::SortOrder sortOrder);
    void applySortingIfVisible();
    void applySorting();

    // Signalled 20 times per second (every 50ms) by GuiTick.
    void slotGuiTick50ms(double);
    void slotScrollValueChanged(int);

    void slotSortingChanged(int headerSection, Qt::SortOrder order);
    void keyNotationChanged();

  protected:
    QString getModelStateKey() const override;
    /// Allows specialized track-table views to add or update actions in the
    /// ordinary track context menu immediately before it is shown.
    virtual void prepareTrackMenu(
            WTrackMenu* pTrackMenu, const QModelIndexList& indices);
    void mousePressEvent(QMouseEvent* pEvent) override;
    // Mouse move event, implemented to hide the text and show an icon instead
    // when dragging.
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    /// Draws the Auto DJ "pause after" rule beneath marked rows, after the table
    /// has painted itself.
    void paintEvent(QPaintEvent* pEvent) override;
    /// Whether a selected row keeps its own colors and gets an outline.
    virtual bool outlinesSelectedRow(int row) const;
    /// Where the columns end, or the edge of the list.
    int rowsRightEdge() const;
    void dragMoveEvent(QDragMoveEvent * event) override;
    void dragEnterEvent(QDragEnterEvent * event) override;
    void dropEvent(QDropEvent * event) override;
    void dragLeaveEvent(QDragLeaveEvent* pEvent) override;
    bool viewportEvent(QEvent* pEvent) override;

    /// Shows where a drop at this point lands.
    void showDropLine(const QPoint& position);
    void hideDropLine();
    /// As dropLineRow(), for tracks dropped at this point. Lists where a drop
    /// has no place of its own, such as crates, have no line.
    virtual int dropLineRowAt(const QPoint& position) const;
    /// How far from the left the line starts for a drop at this point.
    virtual int dropLineInsetAt(const QPoint& position) const;
    /// Moves these rows of this list to where a drop at this point lands.
    virtual void dropRows(const QList<int>& rows, const QPoint& position);
    // Returns the list of selected row numbers, or an empty list if none are selected.
    QList<int> getSelectedRowNumbers() const;
    /// The view with the dragged tracks when they come from this list.
    QPointer<const WTrackTableView> m_pOwnTracksView;

    // Removes or hides the selected rows through the shared confirmation dialog.
    // Protected so specialized views (e.g. the tanda queue) remove grouped rows
    // with the same prompt as ordinary tracks.
    void hideOrRemoveSelectedTracks();

    // Lets a specialized view supply its own hide/remove confirmation title and
    // message for the current selection (e.g. the tanda queue when whole tandas
    // are selected). Returns true and fills the strings to override the default
    // track wording, false to keep it.
    virtual bool overrideHideRemoveConfirmationText(
            QString* pTitle, QString* pMessage) const;

  protected:
    WTrackMenu* trackMenu() const {
        return m_pTrackMenu.get();
    }
    Library* library() const {
        return m_pLibrary;
    }

  private:
    void addToAutoDJ(PlaylistDAO::AutoDJSendLoc loc);

    void enableCachedOnly();
    void updateSelectionStyle();
    bool isOutlined(int row) const;
    void paintSelectionOutlines();
    void paintDropLine();
    void scrollWhileDragging();
    void selectionChanged(const QItemSelection &selected,
                          const QItemSelection &deselected) override;

    // Returns the list of selected row indices, or an empty list if none are selected.
    QModelIndexList getSelectedRows() const;

    // Returns the current TrackModel, or returns NULL if none is set.
    TrackModel* getTrackModel() const;

    void initTrackMenu();
    void showTrackMenu(const QPoint pos, const QModelIndex& index);

    const UserSettingsPointer m_pConfig;
    Library* const m_pLibrary;

    // Context menu container
    parented_ptr<WTrackMenu> m_pTrackMenu;

    SelectionStyle* const m_pSelectionStyle;
    OutlinedRowDelegate* const m_pOutlinedRowDelegate;
    bool m_paintingRows{false};
    // Where the pointer is, not the line: the rows can scroll under it.
    std::optional<QPoint> m_dropPoint;
    QTimer m_dragScrollTimer;
    int m_dragScrollTicks{0};

    const double m_backgroundColorOpacity;
    QColor m_focusBorderColor;
    QColor m_trackPlayedColor;
    QColor m_trackMissingColor;
    bool m_sorting;

    // Control the delay to load a cover art.
    mixxx::Duration m_lastUserAction;
    bool m_selectionChangedSinceLastGuiTick;
    bool m_loadCachedOnly;

    ControlProxy* m_pCOTGuiTick;
    ControlProxy* m_pKeyNotation;
    ControlProxy* m_pSortColumn;
    ControlProxy* m_pSortOrder;
    // Drives [Library],font_size_knob for Ctrl+wheel live font resizing.
    ControlProxy* m_pFontSizeKnob;
    // Accumulates high-resolution wheel deltas so a trackpad also steps.
    int m_iFontSizeWheelAccumulator;
};
