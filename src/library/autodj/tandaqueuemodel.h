// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QAbstractProxyModel>
#include <QColor>
#include <QFont>
#include <QUuid>
#include <QVector>
#include <optional>
#include <utility>

#include "library/autodj/tandaqueuechecks.h"
#include "library/trackmodel.h"

class PlaylistTableModel;
class AutoDJProcessor;
struct TandaSpan;
class TandaQueueState;
class TandaColorPalette;
class TandaEditor;

/// The playing track in the queue: larger bold red text on a dark red band,
/// with a bright red bar at the left edge.
namespace playingrow {
constexpr QColor kBandColor(0x4a, 0x14, 0x14);
constexpr QColor kBarColor(0xee, 0x44, 0x44);
constexpr QColor kTextColor(0xee, 0x44, 0x44);
constexpr int kBarWidth = 5;
// Breathing goes from one to the other.
constexpr QColor kDimBandColor(0x3a, 0x10, 0x10);
constexpr QColor kBrightBandColor(0x7a, 0x1f, 0x1f);
constexpr double kDimTitleOpacity = 0.65;
} // namespace playingrow

/// Tango-only presentation adapter for the flat Auto DJ playlist.
///
/// The source playlist remains the playback and persistence authority. This
/// model only inserts virtual tanda header rows and hides children of collapsed
/// tandas.
class TandaQueueModel final : public QAbstractProxyModel, public TrackModel {
    Q_OBJECT

  public:
    enum DataRole {
        RowKindRole = Qt::UserRole + 100,
        TandaIdRole,
        DisclosureActionRole,
        CurrentItemRole,
        // True on the Item Type cell of a row or tanda that fails a queue
        // check (see tandaqueuechecks.h); the cell then shows a red "!".
        ProblemRole,
    };
    enum class RowKind {
        Track,
        TandaHeader,
    };

    TandaQueueModel(PlaylistTableModel* pSourceModel,
            TandaQueueState* pState,
            AutoDJProcessor* pProcessor = nullptr,
            QObject* pParent = nullptr,
            TandaColorPalette* pColorPalette = nullptr);

    QModelIndex mapToSource(const QModelIndex& proxyIndex) const override;
    QModelIndex mapFromSource(const QModelIndex& sourceIndex) const override;
    QModelIndex index(int row,
            int column,
            const QModelIndex& parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index,
            const QVariant& value,
            int role = Qt::EditRole) override;
    QVariant headerData(int section,
            Qt::Orientation orientation,
            int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;

    bool isHeaderRow(int proxyRow) const;
    QUuid tandaIdForRow(int proxyRow) const;

    int sourceRowForVisibleRow(int proxyRow) const;
    /// The source row whose "pause after" line is drawn under this visible
    /// row: the track itself, or for a collapsed tanda's header, the tanda's
    /// last track. -1 when there is none.
    int pauseSourceRowForVisibleRow(int proxyRow) const;
    /// Whether the track on this visible row may be moved (see
    /// AutoDJProcessor::canMoveQueueRow). Tanda header rows answer true.
    bool canMoveVisibleRow(int proxyRow) const;
    /// The same for a whole tanda.
    bool canMoveTanda(const QUuid& id) const;
    /// The visible row that stands for the playing track: its own row, or the
    /// header of the collapsed tanda it is in. -1 when there is none.
    int playingVisibleRow() const {
        return m_playingVisibleRow;
    }
    /// Whether this is the queue, the only list that shows the playing track.
    bool showsPlayingRow() const {
        return m_pProcessor;
    }
    /// The font of the playing row, which the view knows.
    void setPlayingFont(const QFont& font);
    /// Whether a row belongs to the tanda that plays, or is the playing track
    /// itself. These rows are larger than the others.
    bool isInPlayingTanda(int proxyRow) const;
    /// The first and last visible row of what the DJ follows while a track
    /// plays: its tanda and the cortina after it. For a track outside any
    /// tanda, that track and the tanda or track that comes next. -1 when
    /// nothing plays.
    std::pair<int, int> playingGroupRows() const;
    /// Whether the playing track sounds now, rather than being silent.
    bool isPlayingRowAudible() const;
    /// How bright the breathing row is, from 0 to 1, or none when it does not
    /// breathe. The view repaints the row itself: dataChanged() may repaint
    /// the whole list, which is too much for an animation.
    void setPlayingBreath(std::optional<double> breath) {
        m_playingBreath = breath;
    }
    int disclosureColumn() const;
    int summaryColumn() const;
    QString tandaProgressStatesForRow(int proxyRow) const;
    // This helper shares a name with QAbstractProxyModel::mapSelectionToSource
    // but takes a different argument; keep the base overload visible so it is not
    // hidden (-Woverloaded-virtual).
    using QAbstractProxyModel::mapSelectionToSource;
    QModelIndexList mapSelectionToSource(const QModelIndexList& indices) const;
    /// The tracks of these rows in queue order, each once. A tanda header
    /// stands for all its tracks, also when it is collapsed.
    TrackIdList trackIdsForSelection(const QModelIndexList& indices) const;
    PlaylistTableModel* playlistModel() const {
        return m_pPlaylistModel;
    }

    TrackPointer getTrack(const QModelIndex& index) const override;
    TrackPointer getTrackByRef(const TrackRef& trackRef) const override;
    QUrl getTrackUrl(const QModelIndex& index) const override;
    QString getTrackLocation(const QModelIndex& index) const override;
    TrackId getTrackId(const QModelIndex& index) const override;
    CoverInfo getCoverInfo(const QModelIndex& index) const override;
    const QVector<int> getTrackRows(TrackId trackId) const override;
    int getTrackRowByPosition(int position) const override;
    const QList<int> getSelectedPositions(const QModelIndexList& indices) const override;
    void search(const QString& searchText) override;
    const QString currentSearch() const override;
    bool isColumnInternal(int column) override;
    bool isColumnHiddenByDefault(int column) override;
    QList<int> defaultColumnOrder() const override;
    const QList<int>& searchColumns() const override;
    void removeTracks(const QModelIndexList& indices) override;
    void cutTracks(const QModelIndexList& indices) override;
    void copyTracks(const QModelIndexList& indices) const override;
    QList<int> pasteTracks(const QModelIndex& index) override;
    int addTracks(const QModelIndex& index, const QList<QString>& locations) override;
    int addTracksWithTrackIds(const QModelIndex& index,
            const QList<TrackId>& tracks,
            int* pOutInsertionPos) override;
    void moveTrack(const QModelIndex& sourceIndex,
            const QModelIndex& destIndex) override;
    bool isLocked() override;
    QAbstractItemDelegate* delegateForColumn(int column, QObject* pParent) override;
    Capabilities getCapabilities() const override;
    QString getModelSetting(const QString& name) override;
    bool setModelSetting(const QString& name, const QVariant& value) override;
    int defaultSortColumn() const override;
    Qt::SortOrder defaultSortOrder() const override;
    void setDefaultSort(int sortColumn, Qt::SortOrder sortOrder) override;
    bool isColumnSortable(int column) const override;
    SortColumnId sortColumnIdFromColumnIndex(int index) const override;
    int columnIndexFromSortColumnId(SortColumnId sortColumn) const override;
    int fieldIndex(const QString& fieldName) const override;
    void select() override;
    void removeTrackRows(const QSet<TrackId>& trackIds) override;
    void maybeStopModelPopulation() override;
    QString modelKey(bool noSearch) const override;
    bool getRequireConfirmationToHideRemoveTracks() override;
    void setRequireConfirmationToHideRemoveTracks(bool require) override;
    bool updateTrackGenre(Track* pTrack, const QString& genre) const override;
#if defined(__EXTRA_METADATA__)
    bool updateTrackMood(Track* pTrack, const QString& mood) const override;
#endif

    /// Shows a list that cannot be edited, such as a History session, rather
    /// than the Auto DJ queue. Rows are placed by their stored position, so
    /// the list may be searched; it cannot be sorted, reordered or edited. A
    /// track's category (cortina, performance) is the role it was played with,
    /// and there are no queue checks.
    void setReadOnly(bool readOnly);
    /// The tandas shown, also when they cannot be edited (History).
    TandaQueueState* tandaState() const {
        return m_pState;
    }
    bool isReadOnly() const {
        return m_readOnly;
    }

    /// Shows a playlist rather than the Auto DJ queue: no queue checks, no
    /// sorting (it would break up the tandas), and the playlist's own column
    /// layout. While a search hides rows, rows are placed by their stored
    /// position, as in a read-only list.
    void setPlaylistMode(bool playlistMode);
    bool isPlaylistMode() const {
        return m_playlistMode;
    }

    /// What edits this list's tandas; null for a list that cannot be edited.
    void setEditor(TandaEditor* pEditor) {
        m_pEditor = pEditor;
    }
    TandaEditor* editor() const {
        return placesByPosition() ? nullptr : m_pEditor;
    }
    bool isSearching() const;
    /// Only the filtered view is locked. Other lists can still append by id.
    bool isSearchedPlaylist() const {
        return m_playlistMode && isSearching();
    }
    /// Whether tandas can be made or moved by position right now: an editable
    /// list that is not searched, so every row is shown where it is stored.
    bool canEditTandaPositions() const;
    bool canAddTandaToQueue() const;

    /// Whether this tanda is shown as one line. A search in a read-only list
    /// shows every tanda expanded, so that no match is hidden.
    bool isTandaCollapsed(const QUuid& id) const;
    /// Expands or collapses this tanda.
    void toggleTanda(const QUuid& id);
    QColor headerTextColor(int proxyRow) const;

    // Rename support for the queue view's "Rename tanda..." action.
    // tandaLabel() is the editable label (custom name, or the auto type label);
    // tandaSummary() is the full "label - N track(s)" string shown collapsed.
    QString tandaLabel(const QUuid& id) const;
    QString tandaSummary(const QUuid& id) const;
    // Applies text edited from the tandaSummary() prefill: strips the count
    // suffix to recover the label, reverting to the auto name if it matches the
    // type label. Returns true if the stored name changed.
    bool renameTandaFromDisplayText(const QUuid& id, const QString& text);

  signals:
    void playingVisibleRowChanged();

  private slots:
    void rebuild();
    // Another row is playing: repaint the highlight, headers and pips.
    void playingRowChanged();
    void sourceDataChanged(const QModelIndex& topLeft,
            const QModelIndex& bottomRight,
            const QVector<int>& roles);

  private:
    struct VisibleRow {
        RowKind kind{RowKind::Track};
        int sourceRow{-1};
        QUuid tandaId;
    };

    const VisibleRow* visibleRow(int proxyRow) const;
    int findPlayingVisibleRow() const;
    QColor playingBandColor() const;
    QColor breathingTitleColor(QColor color) const;
    // Index of the appended, source-less Item Type column.
    int tandaTypeColumn() const;
    QModelIndex sourceIndexForInsertion(const QModelIndex& proxyIndex) const;
    QString tandaTypeLabel(const QUuid& id) const;
    // Remaps the header-state key to a tango-specific one so the proxy's column
    // layout stays independent of the wrapped Auto DJ playlist model.
    QString mapModelSettingName(const QString& name) const;
    QString tandaProgressStates(const TandaSpan& span) const;
    bool isSearchingReadOnly() const;
    /// Rows are placed by their stored position rather than by row number:
    /// a read-only list, or a playlist while a search hides rows.
    bool placesByPosition() const;
    bool showsCollapsed(const TandaSpan& span) const;
    // The one-based position in the list that a source row is stored with.
    int positionOfSourceRow(int sourceRow) const;
    QList<int> sourceRowsOf(const TandaSpan& span) const;

    // Computes the current tanda's state (track count, playing index, ordinal in
    // the set) and pushes it to the processor for the toolbar HUD.
    void publishHudTandaState();
    QString tandaDuration(const QUuid& id) const;
    // Re-runs the queue checks, e.g. after an edit or a mark changed. Returns
    // whether any result changed.
    bool recomputeChecks();
    // Repaints the Item Type column after recomputeChecks() outside a rebuild.
    void refreshCheckMarks();
    QString problemText(tandaqueuechecks::Problem problem,
            const QUuid& tandaId,
            int sourceRow) const;
    QString problemsText(const QList<tandaqueuechecks::Problem>& problems,
            const QUuid& tandaId,
            int sourceRow) const;
    QString genreForSourceRow(int sourceRow) const;

    PlaylistTableModel* const m_pPlaylistModel;
    TandaQueueState* const m_pState;
    AutoDJProcessor* const m_pProcessor;
    TandaColorPalette* const m_pColorPalette;
    QVector<VisibleRow> m_visibleRows;
    QVector<int> m_proxyRowBySourceRow;
    int m_playingVisibleRow{-1};
    QFont m_playingFont;
    std::optional<double> m_playingBreath;
    tandaqueuechecks::Result m_checks;
    bool m_readOnly{false};
    bool m_playlistMode{false};
    TandaEditor* m_pEditor{nullptr};
};
