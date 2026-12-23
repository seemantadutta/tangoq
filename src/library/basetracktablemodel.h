#pragma once

#include <QAbstractTableModel>
#include <QHash>
#include <QList>
#include <QPointer>
#include <optional>

#include "library/columncache.h"
#include "library/trackmodel.h"
#include "track/track_decl.h"

enum class TangoPlayRole;

class TrackCollectionManager;

/// Base class for tabular track list views.
///
/// The abstract model behind `WTrackTableView`.
///
/// Closely coupled with `BaseSqlTableModel` from which it has been extracted once.
///
/// Serves as an extension point for integrating external track data into Mixxx.
/// It allows to view track lists provided by external libraries using `WTrackTableView`
/// without importing redundant data into the Mixxx database.
class BaseTrackTableModel : public QAbstractTableModel, public TrackModel {
    Q_OBJECT
    DISALLOW_COPY_AND_ASSIGN(BaseTrackTableModel);

  public:
    explicit BaseTrackTableModel(
            QObject* parent,
            TrackCollectionManager* const pTrackCollectionManager,
            const char* settingsNamespace);
    ~BaseTrackTableModel() override = default;

    QVariant getFieldVariant(const QModelIndex& index, ColumnCache::Column column) const;
    QVariant getFieldVariant(const QModelIndex& index, const QString& fieldName) const;
    QString getFieldString(const QModelIndex& index, ColumnCache::Column column) const;

    ///////////////////////////////////////////////////////
    //  Overridable functions
    ///////////////////////////////////////////////////////

    virtual int fieldIndex(
            ColumnCache::Column column) const {
        return m_columnCache.fieldIndex(column);
    }

    virtual int endFieldIndex() const {
        return m_columnCache.endFieldIndex();
    }

    ///////////////////////////////////////////////////////
    // Inherited from QAbstractItemModel
    ///////////////////////////////////////////////////////

    QVariant headerData(
            int section,
            Qt::Orientation orientation,
            int role = Qt::DisplayRole) const final;
    bool setHeaderData(
            int section,
            Qt::Orientation orientation,
            const QVariant& value,
            int role = Qt::DisplayRole) final;

    QMimeData* mimeData(
            const QModelIndexList& indexes) const final;

    QVariant data(
            const QModelIndex& index,
            int role = Qt::DisplayRole) const final;
    bool setData(
            const QModelIndex& index,
            const QVariant& value,
            int role = Qt::EditRole) final;

    // Enables the Tango Auto DJ styling (row colors + display-only title marks).
    // Only the Auto DJ model turns this on, so other track tables are unaffected.
    void setShowCortinaMarks(bool enable);
    /// Show cortinas and duplicates without the queue's performance and pause marks.
    void enablePlaylistMarks();
    /// Show only which tracks are cortinas, for the library and crates.
    void enableLibraryCortinaMarks();
    bool showsLibraryCortinaMarks() const {
        return m_showLibraryCortinaMarks;
    }
    /// Show only which tracks are cortinas, for the lists of iTunes and other
    /// programs. The track ids there are not ours, so tracks are matched by
    /// their file location.
    void enableExternalCortinaMarks();
    // True only for the Auto DJ model (see setShowCortinaMarks). Used to scope the
    // cortina context-menu action to the Auto DJ list.
    bool showCortinaMarks() const {
        return m_showCortinaMarks;
    }

    /// Auto DJ stops after the track on this row, so the DJ can hand over for an
    /// announcement, then continue by re-enabling Auto DJ. Marks are positional:
    /// the same cortina sits on many rows and only one of them is the pause.
    void togglePauseAfterRow(int row);
    bool isPauseAfterRow(int row) const;
    /// Drops the mark once it has fired, or when the track is skipped past.
    void clearPauseAfterRow(int row);
    /// Marks the tracks on these rows as performances, or, when every one of
    /// them already is, sets them back to ordinary tracks. A performance has a
    /// pause before it (a pause after the row above) and a pause after it.
    /// Setting it back drops those pauses, except one that a neighbouring
    /// performance still needs.
    void togglePerformanceRows(const QList<int>& rows);
    /// Marks the tracks on these rows as cortinas, or, when every one of them
    /// already is, sets them back to ordinary tracks. A performance set as a
    /// cortina loses its pauses, as when it is set back to a track.
    void toggleCortinaRows(const QList<int>& rows);
    bool isPerformanceRow(int row) const;
    /// Transient UI marker for a pause-after rule that has fired. The original
    /// rule is consumed so resume does not stop again; this keeps the paused row
    /// visible while Auto DJ is waiting for the DJ to continue.
    void setActivePauseAfterRow(int row);
    void clearActivePauseAfterRow();
    bool isActivePauseAfterRow(int row) const {
        return row >= 0 && row == m_activePauseAfterRow;
    }
    /// The row of the announcement pause in progress, or -1.
    int activePauseAfterRow() const {
        return m_activePauseAfterRow;
    }
    bool hasActivePauseAfterRow() const {
        return m_activePauseAfterRow >= 0;
    }

  signals:
    /// The set of pause-after rows changed: repaint, and re-read it.
    void pauseAfterRowsChanged();
    void pauseMarkEdited(int entryId, bool marked);

  public:
    // Calculate the number of columns from all valid
    // column headers.
    // Reimplement in derived classes if a more efficient
    // implementation is available.
    int columnCount(
            const QModelIndex& parent = QModelIndex()) const override;

    // Calls readWriteFlags() by default
    // Reimplement in derived classes if the table model
    // should be readOnly
    Qt::ItemFlags flags(
            const QModelIndex& index) const override;

    ///////////////////////////////////////////////////////
    // Inherited from TrackModel
    ///////////////////////////////////////////////////////

    QAbstractItemDelegate* delegateForColumn(
            const int column,
            QObject* pParent) final;

    int fieldIndex(
            const QString& fieldName) const override {
        return m_columnCache.fieldIndex(fieldName);
    }

    void cutTracks(const QModelIndexList& indices) override;
    void copyTracks(const QModelIndexList& indices) const override;
    QList<int> pasteTracks(const QModelIndex& index) override;

    bool isColumnHiddenByDefault(
            int column) override;

    TrackPointer getTrackByRef(
            const TrackRef& trackRef) const override;

    bool updateTrackGenre(
            Track* pTrack,
            const QString& genre) const override;
#if defined(__EXTRA_METADATA__)
    bool updateTrackMood(
            Track* pTrack,
            const QString& mood) const override;
#endif // __EXTRA_METADATA__

    static constexpr int kBpmColumnPrecisionDefault = 1;
    static constexpr int kBpmColumnPrecisionMinimum = 0;
    static constexpr int kBpmColumnPrecisionMaximum = 10;
    static void setBpmColumnPrecision(int precision);

    static constexpr bool kApplyPlayedTrackColorDefault = true;
    static void setApplyPlayedTrackColor(bool apply);

    /// Duration of a row in seconds, straight from the database column.
    ///
    /// data() cannot be used for this: for the duration column it returns a
    /// display string such as "3:22", so toDouble() on it silently yields 0.
    /// Reading it here avoids both that trap and constructing a Track, which
    /// would open the file and parse its tags.
    /// Returns 0.0 when the row has no usable duration.
    double durationSecondsForRow(int row) const;

    /// A lasting id for the queue entry on this row, or -1 when the model has
    /// none. It survives moves, inserts and removals, so marks and the Auto DJ
    /// cursor can find their exact row again when a track is in the queue more
    /// than once (a reused cortina).
    virtual int stableRowId(int row) const {
        Q_UNUSED(row);
        return -1;
    }
    /// The row now holding a stableRowId(), or -1 once it is gone.
    virtual int rowForStableRowId(int rowId) const {
        Q_UNUSED(rowId);
        return -1;
    }

  protected:
    /// How the track on this row was played, when the model knows it: the
    /// History recorded by TangoQ. Shown instead of the current marks, so a
    /// cortina or performance reads as one there for good.
    virtual std::optional<TangoPlayRole> playedTangoRole(const QModelIndex& index) const {
        Q_UNUSED(index);
        return std::nullopt;
    }

    // Build a map from the column names to their indices
    // used by fieldIndex().
    void initTableColumnsAndHeaderProperties(
            const QStringList& tableColumns);

    QString columnNameForFieldIndex(int index) const {
        return m_columnCache.columnNameForFieldIndex(index);
    }

    void setHeaderProperties(ColumnCache::Column column);

    ColumnCache::Column mapColumn(int column) const {
        if (column >= 0 && column < m_columnHeaders.size()) {
            return m_columnHeaders[column].column;
        } else {
            return ColumnCache::COLUMN_LIBRARYTABLE_INVALID;
        }
    }

    // Emit the dataChanged() signal for multiple rows in
    // a single column. The list of rows must be sorted in
    // ascending order without duplicates!
    void emitDataChangedForMultipleRowsInColumn(
            const QList<int>& rows,
            int column,
            const QVector<int>& roles = QVector<int>());

    const TrackId previewDeckTrackId() const {
        return m_previewDeckTrackId;
    }

    bool isBpmLocked(
            const QModelIndex& index) const;

    const QPointer<TrackCollectionManager> m_pTrackCollectionManager;

    ///////////////////////////////////////////////////////
    //  Overridable functions
    ///////////////////////////////////////////////////////

    // Use this if you want a model that is read-only.
    virtual Qt::ItemFlags readOnlyFlags(
            const QModelIndex& index) const;
    // Use this if you want a model that can be changed
    virtual Qt::ItemFlags readWriteFlags(
            const QModelIndex& index) const;

    /// Return the raw data value at the given index.
    ///
    /// Expected types by ColumnCache field (pass-through = not validated):
    /// COLUMN_LIBRARYTABLE_ID: int (pass-through)
    /// COLUMN_LIBRARYTABLE_ARTIST: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_TITLE: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_ALBUM: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_ALBUMARTIST: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_YEAR: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_GENRE: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_COMPOSER: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_GROUPING: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_TRACKNUMBER: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_FILETYPE: QString (pass-through)
    /// COLUMN_TRACKLOCATIONSTABLE_LOCATION: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_COMMENT: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_DURATION: double (seconds)/mixxx::Duration
    /// COLUMN_LIBRARYTABLE_BITRATE: int (kbps)/mixxx::audio::Bitrate
    /// COLUMN_LIBRARYTABLE_BPM: double (beats per minute)/mixxx::Bpm
    /// COLUMN_LIBRARYTABLE_REPLAYGAIN: double (ratio)/mixxx::ReplayGain
    /// COLUMN_LIBRARYTABLE_URL: QString (unsupported)
    /// COLUMN_LIBRARYTABLE_SAMPLERATE: int (Hz)/mixxx::audio::SampleRate (unsupported)
    /// COLUMN_LIBRARYTABLE_WAVESUMMARYHEX: QVariant (pass-through)
    /// COLUMN_LIBRARYTABLE_CHANNELS: int/mixxx::audio::ChannelCount (unsupported)
    /// COLUMN_LIBRARYTABLE_MIXXXDELETED: bool (pass-through)
    /// COLUMN_LIBRARYTABLE_DATETIMEADDED: QDateTime
    /// COLUMN_LIBRARYTABLE_HEADERPARSED: bool (pass-through)
    /// COLUMN_LIBRARYTABLE_TIMESPLAYED: int
    /// COLUMN_LIBRARYTABLE_PLAYED: bool
    /// COLUMN_LIBRARYTABLE_RATING: int
    /// COLUMN_LIBRARYTABLE_KEY: QString (literal key name, pass-through)
    /// COLUMN_LIBRARYTABLE_KEY_ID: int (internal key code)
    /// COLUMN_LIBRARYTABLE_BPM_LOCK: bool
    /// COLUMN_LIBRARYTABLE_PREVIEW: bool
    /// COLUMN_LIBRARYTABLE_COLOR: mixxx::RgbColor::code_t
    /// COLUMN_LIBRARYTABLE_COVERART: virtual column for CoverArtDelegate
    /// COLUMN_LIBRARYTABLE_COVERART_SOURCE: int (pass-through)
    /// COLUMN_LIBRARYTABLE_COVERART_TYPE: int (pass-through)
    /// COLUMN_LIBRARYTABLE_COVERART_LOCATION: QString (pass-through)
    /// COLUMN_LIBRARYTABLE_COVERART_COLOR: mixxx::RgbColor::code_t (pass-through)
    /// COLUMN_LIBRARYTABLE_COVERART_DIGEST: QByteArray (pass-through)
    /// COLUMN_LIBRARYTABLE_COVERART_HASH: quint16 (pass-through)
    /// COLUMN_LIBRARYTABLE_LAST_PLAYED_AT: QDateTime
    /// COLUMN_PLAYLISTTABLE_DATETIMEADDED: QDateTime
    virtual QVariant rawValue(
            const QModelIndex& index) const = 0;

    QVariant roleValue(
            const QModelIndex& index,
            QVariant&& rawValue,
            int role) const;

    virtual bool setTrackValueForColumn(
            const TrackPointer& pTrack,
            int column,
            const QVariant& value,
            int role) {
        Q_UNUSED(pTrack);
        Q_UNUSED(column);
        Q_UNUSED(value);
        Q_UNUSED(role);
        return false;
    }

  private slots:
    void slotTrackChanged(
            const QString& group,
            TrackPointer pNewTrack,
            TrackPointer pOldTrack);
    void slotTrackCuesUpdated();

    void slotRefreshCoverRows(
            const QList<int>& rows);

    void slotRefreshAllRows();

    void slotTracksRemoved(const QSet<TrackId>& trackIds);

    void slotCoverFound(
            const QObject* pRequester,
            const CoverInfo& coverInfo,
            const QPixmap& pixmap);

  private:
    QVariant rawSiblingValue(
            const QModelIndex& index,
            ColumnCache::Column siblingField) const;

    /// Track ids that occur on more than one row, so every occurrence can be
    /// marked. Cortinas are excluded: repeating them is the point of a cortina.
    const QSet<TrackId>& duplicateTrackIds() const;
    void observeDuplicateTrackIds();
    void invalidateDuplicateTrackIds();

    /// Follow the marks when rows shift under them. A queue edit renumbers rows,
    /// so each mark is re-resolved to the occurrence of its remembered track
    /// nearest its old row - the same disambiguation the Tango cursor uses.
    void reanchorPauseAfterRows();
    QString tangoStartTimeMark(const QModelIndex& index) const;
    // Resolves the track and reads its cues; call only on a cache miss.
    QString computeTangoStartTimeMark(const QModelIndex& index) const;
    void refreshTangoStartCueObservers();
    void observeTangoStartCueTrack(
            const QString& group,
            const TrackPointer& pTrack);
    void stopObservingTangoStartCueTrack(const QString& group);

    // Track models may reference tracks by an external id
    // TODO: TrackId should only be used for tracks from
    // the internal database.
    virtual TrackId doGetTrackId(
            const TrackPointer& pTrack) const;

    QVariant composeCoverArtToolTipHtml(
            const QModelIndex& index) const;

    Qt::ItemFlags defaultItemFlags(
            const QModelIndex& index) const;

    QList<QUrl> collectUrls(
            const QModelIndexList& indexes) const;

    const QString m_previewDeckGroup;

    double m_backgroundColorOpacity;
    QColor m_trackPlayedColor;
    QColor m_trackMissingColor;

    ColumnCache m_columnCache;

    struct ColumnHeader {
        ColumnCache::Column column = ColumnCache::COLUMN_LIBRARYTABLE_INVALID;
        QHash</*role*/ int, QVariant> header;
    };
    QVector<ColumnHeader> m_columnHeaders;

    TrackId m_previewDeckTrackId;
    // When true, render Tango Auto DJ row colors and display-only title marks.
    bool m_showCortinaMarks = false;
    bool m_showPlaylistMarks = false;
    bool m_showLibraryCortinaMarks = false;
    bool m_showExternalCortinaMarks = false;

    /// Whether the track on this row is a cortina.
    bool isCortina(const QModelIndex& index, TrackId trackId) const;
    /// Repaint the rows whenever a track becomes a cortina or stops being one.
    void repaintOnCortinaChange();

    // The locations of all cortinas, for external lists. Looking each row up
    // while painting would be slow, so they are read once for the whole list.
    mutable bool m_cortinaLocationsDirty = true;
    mutable QSet<QString> m_cortinaLocations;
    QHash<QString, TrackPointer> m_tangoStartCueTracksByGroup;

    // Start-time mark shown in the title cell, memoized per track id. Computing
    // it needs the full Track (to read its cues), so resolving it on every
    // repaint would re-import tags from disk for every visible row each frame.
    // The cache holds one entry per track (an empty string means "no mark");
    // slotTrackCuesUpdated() drops a track's entry and a rebuild clears it all.
    mutable QHash<TrackId, QString> m_tangoStartTimeMarkCache;

    // Ids appearing on more than one row, excluding cortinas. Scanning every row
    // per cell would be quadratic, so it is computed once per queue edit and
    // cached; invalidateDuplicateTrackIds() marks it stale.
    mutable bool m_duplicateTrackIdsDirty = true;
    mutable QSet<TrackId> m_duplicateTrackIds;

    // A row Auto DJ pauses after remembers its queue entry (stableRowId) and
    // its track, so the mark can follow that exact entry when the queue is
    // edited (see reanchorPauseAfterRows).
    struct PauseMark {
        TrackId trackId;
        int rowId{-1};
        bool operator==(const PauseMark& other) const {
            return trackId == other.trackId && rowId == other.rowId;
        }
    };
    QHash<int, PauseMark> m_pauseAfterRows;
    int m_activePauseAfterRow{-1};
    int m_activePauseAfterRowId{-1};
    // The row a mark or the active pause belongs to after an edit: its queue
    // entry when that is still there, else the copy of its track nearest to
    // where it was, else -1.
    int reanchoredRow(int oldRow, TrackId trackId, int rowId) const;

    mutable QModelIndex m_toolTipIndex;

    static int s_bpmColumnPrecision;

    static bool s_bApplyPlayedTrackColor;
};
