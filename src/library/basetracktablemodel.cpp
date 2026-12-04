#include "library/basetracktablemodel.h"

#include <QBuffer>
#include <QGuiApplication>
#include <QMimeData>
#include <QScreen>

#include "library/autodj/cortinaregistry.h"
#include "library/autodj/performanceregistry.h"
#include "library/autodj/tangoplay.h"
#include "library/autodj/tracklabelregistry.h"
#include "library/coverartcache.h"
#include "library/dao/trackschema.h"
#include "library/starrating.h"
#include "library/tabledelegates/bpmdelegate.h"
#include "library/tabledelegates/colordelegate.h"
#include "library/tabledelegates/coverartdelegate.h"
#include "library/tabledelegates/defaultdelegate.h"
#include "library/tabledelegates/locationdelegate.h"
#include "library/tabledelegates/multilineeditdelegate.h"
#include "library/tabledelegates/previewbuttondelegate.h"
#include "library/tabledelegates/stardelegate.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "moc_basetracktablemodel.cpp"
#include "track/tangostartcue.h"
#include "track/track.h"
#include "util/assert.h"
#include "util/clipboard.h"
#include "util/datetime.h"
#include "util/db/sqlite.h"
#include "util/logger.h"
#include "widget/wlibrary.h"
#include "widget/wtracktableview.h"

namespace {

const mixxx::Logger kLogger("BaseTrackTableModel");

constexpr double kRelativeHeightOfCoverartToolTip =
        0.165; // Height of the image for the cover art tooltip (Relative to the available screen size)

constexpr int kReplayGainPrecision = 2;

inline QSqlDatabase cloneDatabase(
        const QSqlDatabase& prototype) {
    const auto connectionName =
            QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto cloned = QSqlDatabase::cloneDatabase(
            prototype,
            connectionName);
    DEBUG_ASSERT(cloned.isValid());
    if (prototype.isOpen() && !cloned.open()) {
        kLogger.warning()
                << "Failed to open cloned database connection"
                << cloned
                << cloned.lastError();
    }
    return cloned;
}

QSqlDatabase cloneDatabase(
        TrackCollectionManager* pTrackCollectionManager) {
    VERIFY_OR_DEBUG_ASSERT(pTrackCollectionManager &&
            pTrackCollectionManager->internalCollection()) {
        return QSqlDatabase();
    }
    return cloneDatabase(
            pTrackCollectionManager->internalCollection()->database());
}

QString formatTangoStartTime(double seconds) {
    qint64 roundedSeconds = static_cast<qint64>(seconds + 0.5);
    if (roundedSeconds < 0) {
        roundedSeconds = 0;
    }
    const qint64 hours = roundedSeconds / 3600;
    const qint64 minutes = (roundedSeconds / 60) % 60;
    const qint64 remainingSeconds = roundedSeconds % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
                .arg(hours)
                .arg(minutes, 2, 10, QLatin1Char('0'))
                .arg(remainingSeconds, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2")
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainingSeconds, 2, 10, QLatin1Char('0'));
}

} // anonymous namespace

// static
constexpr int BaseTrackTableModel::kBpmColumnPrecisionDefault;
constexpr int BaseTrackTableModel::kBpmColumnPrecisionMinimum;
constexpr int BaseTrackTableModel::kBpmColumnPrecisionMaximum;

int BaseTrackTableModel::s_bpmColumnPrecision =
        kBpmColumnPrecisionDefault;

// static
void BaseTrackTableModel::setBpmColumnPrecision(int precision) {
    VERIFY_OR_DEBUG_ASSERT(precision >= BaseTrackTableModel::kBpmColumnPrecisionMinimum) {
        precision = BaseTrackTableModel::kBpmColumnPrecisionMinimum;
    }
    VERIFY_OR_DEBUG_ASSERT(precision <= BaseTrackTableModel::kBpmColumnPrecisionMaximum) {
        precision = BaseTrackTableModel::kBpmColumnPrecisionMaximum;
    }
    s_bpmColumnPrecision = precision;
}

bool BaseTrackTableModel::s_bApplyPlayedTrackColor =
        kApplyPlayedTrackColorDefault;

void BaseTrackTableModel::setApplyPlayedTrackColor(bool apply) {
    s_bApplyPlayedTrackColor = apply;
}

BaseTrackTableModel::BaseTrackTableModel(
        QObject* parent,
        TrackCollectionManager* pTrackCollectionManager,
        const char* settingsNamespace)
        : QAbstractTableModel(parent),
          TrackModel(cloneDatabase(pTrackCollectionManager), settingsNamespace),
          m_pTrackCollectionManager(pTrackCollectionManager),
          m_previewDeckGroup(PlayerManager::groupForPreviewDeck(0)),
          m_backgroundColorOpacity(WLibrary::kDefaultTrackTableBackgroundColorOpacity),
          m_trackPlayedColor(QColor(WTrackTableView::kDefaultTrackPlayedColor)),
          m_trackMissingColor(QColor(WTrackTableView::kDefaultTrackMissingColor)) {
    connect(&pTrackCollectionManager->internalCollection()->getTrackDAO(),
            &TrackDAO::tracksRemoved,
            this,
            &BaseTrackTableModel::slotTracksRemoved);
    connect(&PlayerInfo::instance(),
            &PlayerInfo::trackChanged,
            this,
            &BaseTrackTableModel::slotTrackChanged);
    CoverArtCache* pCache = CoverArtCache::instance();
    if (pCache) {
        connect(pCache,
                &CoverArtCache::coverFound,
                this,
                &BaseTrackTableModel::slotCoverFound);
    }
}

void BaseTrackTableModel::initTableColumnsAndHeaderProperties(
        const QStringList& tableColumns) {
    m_columnCache.setColumns(tableColumns);

    // Reset the column headers.
    m_columnHeaders.clear();

    VERIFY_OR_DEBUG_ASSERT(tableColumns.size() > 0) {
        return;
    }

    m_columnHeaders.resize(endFieldIndex());

    // Init the mapping of all columns, even for internal columns that are
    // hidden/invisible. Otherwise mapColumn() would not return a valid result
    // for those columns.
    for (int column = 0; column < ColumnCache::NUM_COLUMNS; ++column) {
        setHeaderProperties(static_cast<ColumnCache::Column>(column));
    }

    emit headerDataChanged(Qt::Horizontal, 0, tableColumns.size() - 1);
}

void BaseTrackTableModel::setHeaderProperties(ColumnCache::Column column) {
    // fieldIndex() is a virtual function that returns indexes from
    // this->m_columnCache and BaseTrackCache::m_columnCache, which are the
    // track meta data columns
    int section = fieldIndex(column);
    if (section < 0) {
        // Skipping header properties for unsupported column
        return;
    }
    VERIFY_OR_DEBUG_ASSERT(section < m_columnHeaders.size()) {
        return;
    }
    m_columnHeaders[section].column = column;
    m_columnHeaders[section].header[TrackModel::kHeaderNameRole] = m_columnCache.columnName(column);
    m_columnHeaders[section].header[Qt::DisplayRole] = m_columnCache.columnTitle(column);
    m_columnHeaders[section].header[TrackModel::kHeaderWidthRole] =
            m_columnCache.columnDefaultWidth(column);
}

bool BaseTrackTableModel::setHeaderData(
        int section,
        Qt::Orientation orientation,
        const QVariant& value,
        int role) {
    VERIFY_OR_DEBUG_ASSERT(section >= 0) {
        return false;
    }
    VERIFY_OR_DEBUG_ASSERT(section < m_columnHeaders.size()) {
        return false;
    }
    if (orientation != Qt::Horizontal) {
        // We only care about horizontal headers.
        return false;
    }
    m_columnHeaders[section].header[role] = value;
    emit headerDataChanged(orientation, section, section);
    return true;
}

QVariant BaseTrackTableModel::headerData(
        int section,
        Qt::Orientation orientation,
        int role) const {
    if (orientation == Qt::Horizontal) {
        switch (role) {
        case Qt::DisplayRole: {
            QVariant headerValue =
                    m_columnHeaders.value(section).header.value(role);
            if (!headerValue.isValid()) {
                // Try EditRole if DisplayRole wasn't present
                headerValue = m_columnHeaders.value(section).header.value(Qt::EditRole);
            }
            if (headerValue.isValid()) {
                return headerValue;
            } else {
                return QVariant(section).toString();
            }
        }
        case TrackModel::kHeaderWidthRole: {
            QVariant widthValue = m_columnHeaders.value(section).header.value(role);
            if (widthValue.isValid()) {
                return widthValue;
            }
            return ColumnCache::defaultColumnWidth();
        }
        case TrackModel::kHeaderNameRole: {
            return m_columnHeaders.value(section).header.value(role);
        }
        case Qt::ToolTipRole: {
            QVariant tooltip = m_columnHeaders.value(section).header.value(role);
            if (tooltip.isValid()) {
                return tooltip;
            }
            break;
        }
        default:
            break;
        }
    }
    return QAbstractTableModel::headerData(section, orientation, role);
}

int BaseTrackTableModel::columnCount(const QModelIndex& parent) const {
    VERIFY_OR_DEBUG_ASSERT(!parent.isValid()) {
        return 0;
    }
    return m_columnHeaders.size();
}

void BaseTrackTableModel::cutTracks(const QModelIndexList& indices) {
    copyTracks(indices);
    removeTracks(indices);
}

void BaseTrackTableModel::copyTracks(const QModelIndexList& indices) const {
    Clipboard::start();
    for (const QModelIndex& index : indices) {
        if (index.isValid()) {
            Clipboard::add(QUrl::fromLocalFile(getTrackLocation(index)));
        }
    }
    Clipboard::finish();
}

QList<int> BaseTrackTableModel::pasteTracks(const QModelIndex& insertionIndex) {
    // Don't paste into locked playlists and crates or into into History
    if (isLocked() || !hasCapabilities(TrackModel::Capability::ReceiveDrops)) {
        return QList<int>{};
    }

    int insertionPos = 0;
    const QList<QUrl> urls = Clipboard::urls();
    const QList<TrackId> trackIds = m_pTrackCollectionManager->resolveTrackIdsFromUrls(urls, true);
    if (!trackIds.isEmpty()) {
        addTracksWithTrackIds(insertionIndex, trackIds, &insertionPos);
    }

    QList<int> rows;
    for (const auto& trackId : trackIds) {
        const auto trackRows = getTrackRows(trackId);
        for (int trackRow : trackRows) {
            if (insertionPos == 0) {
                rows.append(trackRow);
            } else {
                int pos = getFieldVariant(index(trackRow, 0),
                        ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION)
                                  .toInt();
                // trackRows includes all instances in the table of the pasted
                // tracks. We only want to select the ones we just inserted
                if (pos >= insertionPos && pos < insertionPos + trackIds.size()) {
                    rows.append(trackRow);
                }
            }
        }
    }
    return rows;
}

bool BaseTrackTableModel::isColumnHiddenByDefault(
        int column) {
    return column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUMARTIST) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM_LOCK) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BITRATE) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_CHANNELS) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COMPOSER) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_FILETYPE) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_GROUPING) ||
            column == fieldIndex(ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PLAYED) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_REPLAYGAIN) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_SAMPLERATE) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TRACKNUMBER) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_YEAR);
}

QAbstractItemDelegate* BaseTrackTableModel::delegateForColumn(
        const int index, QObject* pParent) {
    auto* pTableView = qobject_cast<WTrackTableView*>(pParent);
    VERIFY_OR_DEBUG_ASSERT(pTableView) {
        return nullptr;
    }
    m_backgroundColorOpacity = pTableView->getBackgroundColorOpacity();
    // This is the color used for the text of played tracks.
    // data() uses this to compose the ForegroundRole QBrush if 'played' is checked.
    m_trackPlayedColor = pTableView->getTrackPlayedColor();
    connect(pTableView,
            &WTrackTableView::trackPlayedColorChanged,
            this,
            [this](QColor col) {
                m_trackPlayedColor = col;
            });
    // Same for the 'missing' color
    m_trackMissingColor = pTableView->getTrackMissingColor();
    connect(pTableView,
            &WTrackTableView::trackMissingColorChanged,
            this,
            [this](QColor col) {
                m_trackMissingColor = col;
            });
    if (index == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_RATING)) {
        return new StarDelegate(pTableView);
    } else if (index == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM)) {
        return new BPMDelegate(pTableView);
    } else if (PlayerInfo::instance().numPreviewDecks() > 0 &&
            index == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW)) {
        return new PreviewButtonDelegate(pTableView, index);
    } else if (index == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COMMENT)) {
        return new MultiLineEditDelegate(pTableView);
    } else if (index == fieldIndex(ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION)) {
        return new LocationDelegate(pTableView);
    } else if (index == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COLOR)) {
        return new ColorDelegate(pTableView);
    } else if (index == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COVERART)) {
        auto* pCoverArtDelegate =
                new CoverArtDelegate(pTableView);
        // WLibraryTableView -> CoverArtDelegate
        connect(pTableView,
                &WLibraryTableView::onlyCachedCoverArt,
                pCoverArtDelegate,
                &CoverArtDelegate::slotInhibitLazyLoading);
        // CoverArtDelegate -> BaseTrackTableModel
        connect(pCoverArtDelegate,
                &CoverArtDelegate::rowsChanged,
                this,
                &BaseTrackTableModel::slotRefreshCoverRows);
        return pCoverArtDelegate;
    }
    return new DefaultDelegate(pTableView);
}

void BaseTrackTableModel::setNowPlayingTrack(TrackId trackId) {
    if (trackId == m_nowPlayingTrackId) {
        return;
    }
    m_nowPlayingTrackId = trackId;
    // Repaint so the highlighted row's text color updates.
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0),
                index(rowCount() - 1, columnCount() - 1),
                {Qt::ForegroundRole});
    }
}

void BaseTrackTableModel::invalidateDuplicateTrackIds() {
    m_duplicateTrackIdsDirty = true;
    // Row inserts/removes, a model reset or a toggle can change which track sits
    // on a row, so the memoized start-time marks are recomputed on demand after
    // any of them. Plain repaints do not reach here, so the cache survives them.
    m_tangoStartTimeMarkCache.clear();
}

const QSet<TrackId>& BaseTrackTableModel::duplicateTrackIds() const {
    if (!m_duplicateTrackIdsDirty) {
        return m_duplicateTrackIds;
    }
    m_duplicateTrackIds.clear();
    QSet<TrackId> seen;
    const int rows = rowCount();
    for (int row = 0; row < rows; ++row) {
        const TrackId trackId(
                rawSiblingValue(index(row, 0), ColumnCache::COLUMN_LIBRARYTABLE_ID));
        if (!trackId.isValid()) {
            continue;
        }
        // A cortina between every tanda is the whole point, so repeats of one
        // are never duplicates.
        if (CortinaRegistry::instance().contains(trackId)) {
            continue;
        }
        // Record every occurrence of a repeated id, not just the later ones, so
        // both rows of a pair are marked and the repeat is obvious from either.
        if (seen.contains(trackId)) {
            m_duplicateTrackIds.insert(trackId);
        } else {
            seen.insert(trackId);
        }
    }
    m_duplicateTrackIdsDirty = false;
    return m_duplicateTrackIds;
}

bool BaseTrackTableModel::isPauseAfterRow(int row) const {
    return m_pauseAfterRows.contains(row);
}

void BaseTrackTableModel::togglePauseAfterRow(int row) {
    // QHash::remove() returns bool in Qt 6; "did not remove" means it was not
    // marked, so this toggles it on. Comparing the result against 0 reads as a
    // count and MSVC flags the bool/int mix.
    if (!m_pauseAfterRows.remove(row)) {
        const TrackId trackId(
                rawSiblingValue(index(row, 0), ColumnCache::COLUMN_LIBRARYTABLE_ID));
        m_pauseAfterRows.insert(row, PauseMark{trackId, stableRowId(row)});
    }
    emit pauseAfterRowsChanged();
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0),
                index(rowCount() - 1, columnCount() - 1),
                {Qt::DisplayRole});
    }
}

void BaseTrackTableModel::togglePerformanceRows(const QList<int>& rows) {
    QList<TrackId> trackIds;
    for (int row : rows) {
        const TrackId trackId = getTrackId(index(row, 0));
        if (trackId.isValid()) {
            trackIds.append(trackId);
        }
    }
    if (trackIds.isEmpty()) {
        return;
    }
    PerformanceRegistry& performances = PerformanceRegistry::instance();
    bool allPerformances = true;
    for (const TrackId& trackId : std::as_const(trackIds)) {
        if (!performances.contains(trackId)) {
            allPerformances = false;
            break;
        }
    }
    if (allPerformances) {
        for (const TrackId& trackId : std::as_const(trackIds)) {
            performances.unmark(trackId);
        }
        dropPerformancePauses(rows);
        return;
    }
    for (const TrackId& trackId : std::as_const(trackIds)) {
        // A track is a cortina or a performance, never both.
        CortinaRegistry::instance().unmark(trackId);
        performances.mark(trackId);
    }
    for (int row : rows) {
        if (!isPauseAfterRow(row)) {
            togglePauseAfterRow(row);
        }
        if (row > 0 && !isPauseAfterRow(row - 1)) {
            togglePauseAfterRow(row - 1);
        }
    }
}

void BaseTrackTableModel::dropPerformancePauses(const QList<int>& rows) {
    const auto isPerformanceRow = [this](int row) {
        return row >= 0 && row < rowCount() &&
                PerformanceRegistry::instance().contains(getTrackId(index(row, 0)));
    };
    for (int row : rows) {
        // The pause after this row is also the pause before the next one.
        if (!isPerformanceRow(row + 1)) {
            clearPauseAfterRow(row);
        }
        // The pause before it is also the pause after the row above.
        if (row > 0 && !isPerformanceRow(row - 1)) {
            clearPauseAfterRow(row - 1);
        }
    }
}

void BaseTrackTableModel::toggleCortinaRows(const QList<int>& rows) {
    QList<TrackId> trackIds;
    for (int row : rows) {
        const TrackId trackId = getTrackId(index(row, 0));
        if (trackId.isValid()) {
            trackIds.append(trackId);
        }
    }
    if (trackIds.isEmpty()) {
        return;
    }
    CortinaRegistry& cortinas = CortinaRegistry::instance();
    bool allCortinas = true;
    for (const TrackId& trackId : std::as_const(trackIds)) {
        if (!cortinas.contains(trackId)) {
            allCortinas = false;
            break;
        }
    }
    if (allCortinas) {
        for (const TrackId& trackId : std::as_const(trackIds)) {
            cortinas.unmark(trackId);
        }
        return;
    }
    // A track is a cortina or a performance, never both. A performance set
    // as a cortina loses the pauses it brought.
    QList<int> performanceRows;
    for (int row : rows) {
        if (PerformanceRegistry::instance().contains(getTrackId(index(row, 0)))) {
            performanceRows.append(row);
        }
    }
    for (const TrackId& trackId : std::as_const(trackIds)) {
        PerformanceRegistry::instance().unmark(trackId);
        cortinas.mark(trackId);
    }
    dropPerformancePauses(performanceRows);
}

void BaseTrackTableModel::clearPauseAfterRow(int row) {
    if (!m_pauseAfterRows.remove(row)) {
        // Nothing was marked on this row, so there is nothing to announce.
        return;
    }
    emit pauseAfterRowsChanged();
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0),
                index(rowCount() - 1, columnCount() - 1),
                {Qt::DisplayRole});
    }
}

void BaseTrackTableModel::setActivePauseAfterRow(int row) {
    if (m_activePauseAfterRow == row) {
        return;
    }
    m_activePauseAfterRow = row;
    m_activePauseAfterRowId = stableRowId(row);
    emit pauseAfterRowsChanged();
}

void BaseTrackTableModel::clearActivePauseAfterRow() {
    if (m_activePauseAfterRow < 0) {
        return;
    }
    m_activePauseAfterRow = -1;
    m_activePauseAfterRowId = -1;
    emit pauseAfterRowsChanged();
}

int BaseTrackTableModel::reanchoredRow(int oldRow, TrackId trackId, int rowId) const {
    if (rowId >= 0) {
        const int row = rowForStableRowId(rowId);
        if (row >= 0) {
            return row;
        }
    }
    if (!trackId.isValid()) {
        return -1;
    }
    const QVector<int> candidates = getTrackRows(trackId);
    if (candidates.isEmpty()) {
        return -1;
    }
    int bestRow = candidates.first();
    for (int candidate : candidates) {
        if (qAbs(candidate - oldRow) < qAbs(bestRow - oldRow)) {
            bestRow = candidate;
        }
    }
    return bestRow;
}

void BaseTrackTableModel::reanchorPauseAfterRows() {
    const int rows = rowCount();
    // The model goes momentarily empty in the middle of every rebuild: a
    // transient clear followed by a full insert. Re-anchoring against nothing
    // would find no occurrence of any marked track and conclude they had all
    // been deleted, so every edit would silently drop the marks. Wait for the
    // insert pass, which re-anchors properly. AutoDJProcessor::
    // reanchorKeepQueueCursor() sidesteps the same trap.
    if (rows == 0) {
        return;
    }
    // Each mark follows its own queue entry. Only when that entry has no id
    // does it fall back to the nearest copy of its track; a copy of the same
    // cortina moved or added nearby must not take the mark.
    QHash<int, PauseMark> reanchored;
    for (auto it = m_pauseAfterRows.constBegin();
            it != m_pauseAfterRows.constEnd();
            ++it) {
        const int oldRow = it.key();
        const PauseMark& mark = it.value();
        if (!mark.trackId.isValid() && mark.rowId < 0) {
            // Nothing to anchor to; keep the row if it still exists.
            if (oldRow < rows) {
                reanchored.insert(oldRow, mark);
            }
            continue;
        }
        const int row = reanchoredRow(oldRow, mark.trackId, mark.rowId);
        if (row < 0) {
            // The marked track was removed from the queue, so the pause it
            // described no longer has a place to happen. Drop it rather than
            // stopping the set at some unrelated row.
            continue;
        }
        reanchored.insert(row, mark);
    }
    // The pause being held right now follows its queue entry too.
    int activeRow = m_activePauseAfterRow;
    if (activeRow >= 0) {
        activeRow = m_activePauseAfterRowId >= 0
                ? rowForStableRowId(m_activePauseAfterRowId)
                : (activeRow < rows ? activeRow : -1);
    }
    if (reanchored == m_pauseAfterRows && activeRow == m_activePauseAfterRow) {
        return;
    }
    m_pauseAfterRows = reanchored;
    m_activePauseAfterRow = activeRow;
    if (activeRow < 0) {
        m_activePauseAfterRowId = -1;
    }
    emit pauseAfterRowsChanged();
    // The tag moved to a different row, and rows that did not otherwise change
    // are not repainted on their own.
    emit dataChanged(index(0, 0),
            index(rows - 1, columnCount() - 1),
            {Qt::DisplayRole});
}

void BaseTrackTableModel::setShowCortinaMarks(bool enable) {
    if (m_showCortinaMarks == enable) {
        return;
    }
    m_showCortinaMarks = enable;
    refreshTangoStartCueObservers();
    if (enable) {
        // Repaint the whole table (text color + title prefix) whenever the set of
        // tagged tracks changes.
        connect(&TrackLabelRegistry::instance(),
                &TrackLabelRegistry::trackLabelsChanged,
                this,
                [this]() {
                    if (rowCount() > 0) {
                        emit dataChanged(index(0, 0),
                                index(rowCount() - 1, columnCount() - 1),
                                {Qt::DisplayRole});
                    }
                });
        connect(&CortinaRegistry::instance(),
                &CortinaRegistry::cortinaMarksChanged,
                this,
                [this]() {
                    if (rowCount() > 0) {
                        emit dataChanged(index(0, 0),
                                index(rowCount() - 1, columnCount() - 1),
                                {Qt::ForegroundRole, Qt::DisplayRole});
                    }
                });
        connect(&PerformanceRegistry::instance(),
                &PerformanceRegistry::performanceMarksChanged,
                this,
                [this]() {
                    if (rowCount() > 0) {
                        emit dataChanged(index(0, 0),
                                index(rowCount() - 1, columnCount() - 1),
                                {Qt::ForegroundRole, Qt::DisplayRole});
                    }
                });
    } else {
        disconnect(&CortinaRegistry::instance(), nullptr, this, nullptr);
        disconnect(&PerformanceRegistry::instance(), nullptr, this, nullptr);
    }
    if (enable) {
        // Any queue edit can create or resolve a duplicate, and tagging a track
        // as a cortina takes it out of the reckoning, so recompute after both.
        connect(this,
                &QAbstractItemModel::rowsInserted,
                this,
                &BaseTrackTableModel::invalidateDuplicateTrackIds);
        connect(this,
                &QAbstractItemModel::rowsRemoved,
                this,
                &BaseTrackTableModel::invalidateDuplicateTrackIds);
        connect(this,
                &QAbstractItemModel::modelReset,
                this,
                &BaseTrackTableModel::invalidateDuplicateTrackIds);
        connect(&CortinaRegistry::instance(),
                &CortinaRegistry::cortinaMarksChanged,
                this,
                &BaseTrackTableModel::invalidateDuplicateTrackIds);
        connect(&PerformanceRegistry::instance(),
                &PerformanceRegistry::performanceMarksChanged,
                this,
                &BaseTrackTableModel::invalidateDuplicateTrackIds);
        // Rows renumber on every queue edit, so the marks have to follow their
        // tracks or they would come to describe unrelated rows.
        connect(this,
                &QAbstractItemModel::rowsInserted,
                this,
                &BaseTrackTableModel::reanchorPauseAfterRows);
        connect(this,
                &QAbstractItemModel::rowsRemoved,
                this,
                &BaseTrackTableModel::reanchorPauseAfterRows);
        connect(this,
                &QAbstractItemModel::modelReset,
                this,
                &BaseTrackTableModel::reanchorPauseAfterRows);
    } else {
        // Leaving Tango mode drops the marks: they are a Tango concept, and a
        // stale one would fire the next time Tango came back on.
        if (!m_pauseAfterRows.isEmpty()) {
            m_pauseAfterRows.clear();
            emit pauseAfterRowsChanged();
        }
    }
    invalidateDuplicateTrackIds();
    // The flag itself decides the title prefix and row colour, so the rows on
    // screen are stale either way round - repaint them, not just when the set of
    // tagged tracks changes.
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0),
                index(rowCount() - 1, columnCount() - 1),
                {Qt::ForegroundRole, Qt::DisplayRole});
    }
}

QString BaseTrackTableModel::tangoStartTimeMark(const QModelIndex& index) const {
    // Reading the id from the query record is cheap and does not resolve the
    // track. Resolving the track (below) can re-import tags from disk, so it
    // must happen at most once per track, not on every repaint of this cell.
    const TrackId trackId(rawSiblingValue(
            index, ColumnCache::COLUMN_LIBRARYTABLE_ID));
    if (trackId.isValid()) {
        const auto cached = m_tangoStartTimeMarkCache.constFind(trackId);
        if (cached != m_tangoStartTimeMarkCache.constEnd()) {
            return cached.value();
        }
    }

    const QString mark = computeTangoStartTimeMark(index);
    if (trackId.isValid()) {
        m_tangoStartTimeMarkCache.insert(trackId, mark);
    }
    return mark;
}

QString BaseTrackTableModel::computeTangoStartTimeMark(
        const QModelIndex& index) const {
    const TrackPointer pTrack = getTrack(index);
    if (!pTrack) {
        return QString();
    }

    const CuePointer pStartCue = pTrack->findCueByType(mixxx::CueType::Intro);
    const CuePointer pFirstSoundCue = pTrack->findCueByType(mixxx::CueType::N60dBSound);
    const auto classification = mixxx::tango::classifyStartCue(
            pStartCue ? pStartCue->getPosition() : mixxx::audio::FramePos(),
            pStartCue ? pStartCue->getLabel() : QString(),
            pFirstSoundCue ? pFirstSoundCue->getPosition() : mixxx::audio::FramePos());
    if (!classification.hasExplicitStart()) {
        return QString();
    }

    const auto sampleRate = pTrack->getSampleRate();
    if (!sampleRate.isValid()) {
        return QString();
    }
    return formatTangoStartTime(classification.explicitStart.value() / sampleRate);
}

void BaseTrackTableModel::refreshTangoStartCueObservers() {
    while (!m_tangoStartCueTracksByGroup.isEmpty()) {
        stopObservingTangoStartCueTrack(m_tangoStartCueTracksByGroup.constBegin().key());
    }
    if (!m_showCortinaMarks) {
        return;
    }

    const auto loadedTracks = PlayerInfo::instance().getLoadedTracks();
    for (auto it = loadedTracks.constBegin(); it != loadedTracks.constEnd(); ++it) {
        observeTangoStartCueTrack(it.key(), it.value());
    }
}

void BaseTrackTableModel::observeTangoStartCueTrack(
        const QString& group,
        const TrackPointer& pTrack) {
    stopObservingTangoStartCueTrack(group);
    if (!m_showCortinaMarks || !pTrack) {
        return;
    }
    m_tangoStartCueTracksByGroup.insert(group, pTrack);
    connect(pTrack.get(),
            &Track::cuesUpdated,
            this,
            &BaseTrackTableModel::slotTrackCuesUpdated,
            Qt::UniqueConnection);
}

void BaseTrackTableModel::stopObservingTangoStartCueTrack(const QString& group) {
    const TrackPointer pOldTrack = m_tangoStartCueTracksByGroup.take(group);
    if (!pOldTrack) {
        return;
    }
    for (auto it = m_tangoStartCueTracksByGroup.constBegin();
            it != m_tangoStartCueTracksByGroup.constEnd();
            ++it) {
        if (it.value() == pOldTrack) {
            return;
        }
    }
    disconnect(pOldTrack.get(),
            &Track::cuesUpdated,
            this,
            &BaseTrackTableModel::slotTrackCuesUpdated);
}

QVariant BaseTrackTableModel::data(
        const QModelIndex& index,
        int role) const {
    if (!index.isValid()) {
        return QVariant();
    }

    if (role == Qt::BackgroundRole) {
        const auto rgbColorValue = rawSiblingValue(
                index,
                ColumnCache::COLUMN_LIBRARYTABLE_COLOR);
        const auto rgbColor = mixxx::RgbColor::fromQVariant(rgbColorValue);
        if (!rgbColor) {
            return QVariant();
        }
        auto bgColor = mixxx::RgbColor::toQColor(rgbColor);
        DEBUG_ASSERT(bgColor.isValid());
        DEBUG_ASSERT(m_backgroundColorOpacity >= 0.0);
        DEBUG_ASSERT(m_backgroundColorOpacity <= 1.0);
        bgColor.setAlphaF(static_cast<float>(m_backgroundColorOpacity));
        return QBrush(bgColor);
    } else if (role == Qt::ForegroundRole) {
        // Currently playing track: red text (Auto DJ Tango mode now-playing).
        if (m_nowPlayingTrackId.isValid()) {
            const auto rowId = rawSiblingValue(
                    index, ColumnCache::COLUMN_LIBRARYTABLE_ID);
            if (TrackId(rowId) == m_nowPlayingTrackId) {
                return QVariant::fromValue(QColor(0xee, 0x44, 0x44));
            }
        }
        // History recorded by TangoQ: a row played as a cortina or a
        // performance keeps that colour, whatever its marks are now.
        if (const auto playedRole = playedTangoRole(index)) {
            if (*playedRole == TangoPlayRole::Cortina) {
                return QVariant::fromValue(QColor(0x33, 0x88, 0xff));
            }
            if (*playedRole == TangoPlayRole::Performance) {
                return QVariant::fromValue(QColor(0x44, 0xcc, 0x88));
            }
        }
        // Auto DJ Tango mode: cortinas blue, tracks queued more than once amber.
        // Order is deliberate - the red now-playing colour above wins over both,
        // and blue wins over amber, so a repeated cortina still reads as a
        // cortina rather than as a mistake.
        if (m_showCortinaMarks) {
            const TrackId trackId(rawSiblingValue(
                    index, ColumnCache::COLUMN_LIBRARYTABLE_ID));
            if (CortinaRegistry::instance().contains(trackId)) {
                return QVariant::fromValue(QColor(0x33, 0x88, 0xff));
            }
            if (PerformanceRegistry::instance().contains(trackId)) {
                return QVariant::fromValue(QColor(0x44, 0xcc, 0x88));
            }
            if (duplicateTrackIds().contains(trackId)) {
                return QVariant::fromValue(QColor(0xff, 0xaa, 0x33));
            }
        }
        // Custom text color for missing tracks
        // Visible in playlists, crates and Missing feature.
        // Check this first so played, missing tracks (unlikely case, but possible)
        // get the 'missing' color.
        // Note: this is not helpful in Tracks -> Missing, so override it with
        // the regular track color (WTrackTableView { color: #xxx; }) like this:
        // #DlgMissing WTrackTableView { qproperty-trackMissingColor: #xxx; }
        auto missingRaw = rawSiblingValue(
                index,
                ColumnCache::COLUMN_TRACKLOCATIONSTABLE_FSDELETED);
        if (!missingRaw.isNull() &&
                missingRaw.canConvert<bool>() &&
                missingRaw.toBool()) {
            return QVariant::fromValue(m_trackMissingColor);
        }
        if (s_bApplyPlayedTrackColor) {
            // Custom text color for played tracks
            auto playedRaw = rawSiblingValue(
                    index,
                    ColumnCache::COLUMN_LIBRARYTABLE_PLAYED);
            if (!playedRaw.isNull() &&
                    playedRaw.canConvert<bool>() &&
                    playedRaw.toBool()) {
                // TODO Maybe adjust color for bright track colors?
                // Here or in DefaultDelegate
                return QVariant::fromValue(m_trackPlayedColor);
            }
        }
    }

    // Return the preferred (default) width of the Color column.
    // This works around inconsistencies when the width is determined by
    // color values. See https://github.com/mixxxdj/mixxx/issues/12850
    if (role == Qt::SizeHintRole) {
        const auto field = mapColumn(index.column());
        if (field == ColumnCache::COLUMN_LIBRARYTABLE_COLOR) {
            return QSize(ColumnCache::defaultColumnWidth() / 2, 0);
        }
    }

    // Only retrieve a value for supported roles
    if (role != Qt::DisplayRole &&
            role != Qt::EditRole &&
            role != Qt::CheckStateRole &&
            role != Qt::ToolTipRole &&
            role != kDataExportRole &&
            role != Qt::TextAlignmentRole) {
        return QVariant();
    }

    // Tag a History row played as a cortina or a performance, as the Auto DJ
    // list does (display only; the stored title is untouched).
    if (role == Qt::DisplayRole &&
            mapColumn(index.column()) == ColumnCache::COLUMN_LIBRARYTABLE_TITLE) {
        if (const auto playedRole = playedTangoRole(index)) {
            if (*playedRole == TangoPlayRole::Cortina ||
                    *playedRole == TangoPlayRole::Performance) {
                return QStringLiteral("[-- %1 --] %2")
                        .arg(*playedRole == TangoPlayRole::Cortina
                                        ? QStringLiteral("CORTINA")
                                        : QStringLiteral("PERFORMANCE"),
                                roleValue(index, rawValue(index), role).toString());
            }
        }
    }

    // Tag the Auto DJ list title (display only; the stored title is untouched).
    // The tags compose because a cortina can also be the point the set pauses
    // at, and a colour could not say which of the two it meant. A cortina is
    // never also a duplicate, so only the pause tag ever joins another.
    if (role == Qt::DisplayRole && m_showCortinaMarks &&
            mapColumn(index.column()) == ColumnCache::COLUMN_LIBRARYTABLE_TITLE) {
        const TrackId trackId(rawSiblingValue(
                index, ColumnCache::COLUMN_LIBRARYTABLE_ID));
        QStringList marks;
        if (CortinaRegistry::instance().contains(trackId)) {
            marks << QStringLiteral("CORTINA");
        } else if (PerformanceRegistry::instance().contains(trackId)) {
            marks << QStringLiteral("PERFORMANCE");
        } else if (duplicateTrackIds().contains(trackId)) {
            marks << QStringLiteral("DUPLICATE");
        }
        const QString startTimeMark = tangoStartTimeMark(index);
        if (!startTimeMark.isEmpty()) {
            marks << startTimeMark;
        }
        if (isPauseAfterRow(index.row()) || isActivePauseAfterRow(index.row())) {
            marks << QStringLiteral("PAUSE AFTER");
        }
        // A display name stands in for the title when the DJ has given the
        // track one - the real title often says nothing about the job the track
        // does tonight. Only this column changes; artist and album still show
        // the real metadata, so the row remains identifiable as its file.
        QString title = TrackLabelRegistry::instance().label(trackId);
        if (title.isEmpty()) {
            title = roleValue(index, rawValue(index), role).toString();
        }
        if (!marks.isEmpty()) {
            return QStringLiteral("[-- %1 --] %2")
                    .arg(marks.join(QStringLiteral(" -- ")), title);
        }
        if (TrackLabelRegistry::instance().contains(trackId)) {
            return title;
        }
    }

    return roleValue(index, rawValue(index), role);
}

QVariant BaseTrackTableModel::rawSiblingValue(
        const QModelIndex& index,
        ColumnCache::Column siblingField) const {
    VERIFY_OR_DEBUG_ASSERT(index.isValid()) {
        return QVariant();
    }
    VERIFY_OR_DEBUG_ASSERT(siblingField != ColumnCache::COLUMN_LIBRARYTABLE_INVALID) {
        return QVariant();
    }
    const int siblingColumn = fieldIndex(siblingField);
    if (siblingColumn < 0) {
        // Unsupported or unknown column/field
        // FIXME: This should never happen but it does. But why??
        return QVariant();
    }
    const QModelIndex siblingIndex = index.sibling(index.row(), siblingColumn);
    return rawValue(siblingIndex);
}

bool BaseTrackTableModel::setData(
        const QModelIndex& index,
        const QVariant& value,
        int role) {
    const int column = index.column();
    if (role == Qt::CheckStateRole) {
        const auto field = mapColumn(index.column());
        if (field == ColumnCache::COLUMN_LIBRARYTABLE_INVALID) {
            return false;
        }
        const auto checked = value.toInt() > 0;
        switch (field) {
        // TangoQ: Played shows the count only and cannot be ticked, so a
        // click cannot add or remove a play (#99).
        case ColumnCache::COLUMN_LIBRARYTABLE_BPM: {
            QModelIndex bpmLockedIndex = index.sibling(
                    index.row(),
                    fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM_LOCK));
            return setData(bpmLockedIndex, checked, Qt::EditRole);
        }
        default:
            return false;
        }
    }

    TrackPointer pTrack = getTrack(index);
    if (!pTrack) {
        return false;
    }

    // Do not save the track here. Changing the track dirties it and the caching
    // system will automatically save the track once it is unloaded from
    // memory. rryan 10/2010
    return setTrackValueForColumn(pTrack, column, value, role);
}

QVariant BaseTrackTableModel::composeCoverArtToolTipHtml(
        const QModelIndex& index) const {
    // Determine height of the cover art image depending on the screen size
    // Assuming that the view is on whatever Qt considers the primary screen.
    QGuiApplication* app = static_cast<QGuiApplication*>(QCoreApplication::instance());
    VERIFY_OR_DEBUG_ASSERT(app) {
        qWarning() << "Unable to get application's QGuiApplication instance, "
                      "cannot determine primary screen";
        return QVariant();
    }
    QScreen* pViewScreen = app->primaryScreen();

    unsigned int absoluteHeightOfCoverartToolTip = static_cast<int>(
            pViewScreen->availableGeometry().height() *
            kRelativeHeightOfCoverartToolTip);
    const auto coverInfo = getCoverInfo(index);
    if (!coverInfo.hasImage()) {
        return QPixmap();
    }
    m_toolTipIndex = index;
    QPixmap pixmap = CoverArtCache::getCachedCover(
            coverInfo,
            absoluteHeightOfCoverartToolTip);
    if (pixmap.isNull()) {
        // Cache miss -> Don't show a tooltip, refresh cache
        // Height used for the width, in assumption that covers are squares
        CoverArtCache::requestUncachedCover(
                this,
                coverInfo,
                absoluteHeightOfCoverartToolTip);
        //: Tooltip text on the cover art column shown when the cover is read from disk
        return tr("Fetching image ...");
    }
    QByteArray data;
    QBuffer buffer(&data);
    pixmap.save(&buffer, "BMP"); // Binary bitmap format, without compression effort
    QString html = QString(
            "<img src='data:image/bmp;base64, %0'>")
                           .arg(QString::fromLatin1(data.toBase64()));
    return html;
}

QVariant BaseTrackTableModel::roleValue(
        const QModelIndex& index,
        QVariant&& rawValue,
        int role) const {
    const auto field = mapColumn(index.column());
    if (field == ColumnCache::COLUMN_LIBRARYTABLE_INVALID) {
        return std::move(rawValue);
    }
    switch (role) {
    case Qt::ToolTipRole:
    case kDataExportRole:
        switch (field) {
        case ColumnCache::COLUMN_LIBRARYTABLE_COLOR:
            return mixxx::RgbColor::toQString(mixxx::RgbColor::fromQVariant(rawValue));
        case ColumnCache::COLUMN_LIBRARYTABLE_COVERART:
            return composeCoverArtToolTipHtml(index);
        case ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW:
            return QVariant();
        case ColumnCache::COLUMN_LIBRARYTABLE_RATING:
        case ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED:
            return std::move(rawValue);
        default:
            // Same value as for Qt::DisplayRole (see below)
            break;
        }
        [[fallthrough]];
    // NOTE: for export we need to fall through to Qt::DisplayRole,
    // so do not add any other role cases here, or the export
    // will be empty
    case Qt::DisplayRole:
        switch (field) {
        case ColumnCache::COLUMN_LIBRARYTABLE_DURATION: {
            if (rawValue.isNull()) {
                return QVariant();
            }
            double durationInSeconds;
            if (rawValue.canConvert<mixxx::Duration>()) {
                const auto duration = rawValue.value<mixxx::Duration>();
                VERIFY_OR_DEBUG_ASSERT(duration >= mixxx::Duration::empty()) {
                    return QVariant();
                }
                durationInSeconds = duration.toDoubleSeconds();
            } else {
                VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<double>()) {
                    return QVariant();
                }
                bool ok;
                durationInSeconds = rawValue.toDouble(&ok);
                VERIFY_OR_DEBUG_ASSERT(ok && durationInSeconds >= 0) {
                    return QVariant();
                }
            }
            return mixxx::Duration::formatTime(
                    durationInSeconds,
                    mixxx::Duration::Precision::SECONDS);
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_RATING: {
            if (rawValue.isNull()) {
                return QVariant();
            }
            VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<int>()) {
                return QVariant();
            }
            bool ok;
            const auto starCount = rawValue.toInt(&ok);
            VERIFY_OR_DEBUG_ASSERT(ok && starCount >= StarRating::kMinStarCount) {
                return QVariant();
            }
            return QVariant::fromValue(StarRating(starCount));
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED: {
            if (rawValue.isNull()) {
                return QVariant();
            }
            VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<int>()) {
                return QVariant();
            }
            bool ok;
            const auto timesPlayed = rawValue.toInt(&ok);
            VERIFY_OR_DEBUG_ASSERT(ok && timesPlayed >= 0) {
                return QVariant();
            }
            return QString::number(timesPlayed);
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_DATETIMEADDED:
        case ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_DATETIMEADDED: {
            VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<QDateTime>()) {
                return QVariant();
            }
            // TODO: This is a hot code path, executed very often while library scrolling,
            // and localDateTimeFromUtc is time consuming, probably because,
            // we pass around QDateTime with a wrong time zone set
            QDateTime dt = mixxx::localDateTimeFromUtc(rawValue.toDateTime());
            if (role == Qt::ToolTipRole || role == kDataExportRole) {
                // localized text date: "Wednesday, May 20, 1998 03:40:13 AM CEST"
                return dt;
            }
            if (field == ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_DATETIMEADDED) {
                // Timestamp column in history feature:
                // Use localized date/time format without text: "5/20/98 03:40 AM"
                return mixxx::displayLocalDateTime(dt);
            }
            // For Date Added, use just the date: "5/20/98"
            return dt.date();
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_LAST_PLAYED_AT: {
            QDateTime lastPlayedAt;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            if (rawValue.metaType().id() == QMetaType::QString) {
#else
            if (rawValue.type() == QVariant::String) {
#endif
                // column value
                lastPlayedAt = mixxx::sqlite::readGeneratedTimestamp(rawValue);
            } else {
                // cached in memory (local time)
                lastPlayedAt = rawValue.toDateTime().toUTC();
            }
            if (!lastPlayedAt.isValid()) {
                return QVariant();
            }
            DEBUG_ASSERT(lastPlayedAt.timeSpec() == Qt::UTC);
            // TODO: This is a hot code path, executed very often while library scrolling,
            // and localDateTimeFromUtc is time consuming, probably because,
            // we pass around QDateTime with a wrong time zone set
            QDateTime dt = mixxx::localDateTimeFromUtc(lastPlayedAt);
            if (role == Qt::ToolTipRole || role == kDataExportRole) {
                return dt;
            }
            return dt.date();
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_BPM: {
            mixxx::Bpm bpm;
            if (!rawValue.isNull()) {
                if (rawValue.canConvert<mixxx::Bpm>()) {
                    bpm = rawValue.value<mixxx::Bpm>();
                } else {
                    VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<double>()) {
                        return QVariant();
                    }
                    bool ok;
                    const auto bpmValue = rawValue.toDouble(&ok);
                    VERIFY_OR_DEBUG_ASSERT(ok) {
                        return QVariant();
                    }
                    bpm = mixxx::Bpm(bpmValue);
                }
            }
            if (bpm.isValid()) {
                if (role == Qt::ToolTipRole || role == kDataExportRole) {
                    return QString::number(bpm.value(), 'f', 4);
                } else {
                    // Use the locale here to make the display and editor consistent.
                    // Custom precision, set in DlgPrefLibrary.
                    return QLocale().toString(bpm.value(), 'f', s_bpmColumnPrecision);
                }
            } else {
                return QChar('-');
            }
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_BITRATE: {
            if (rawValue.isNull()) {
                return QVariant();
            }
            if (rawValue.canConvert<mixxx::audio::Bitrate>()) {
                // return value as is
                return std::move(rawValue);
            } else {
                VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<int>()) {
                    return QVariant();
                }
                bool ok;
                const auto bitrateValue = rawValue.toInt(&ok);
                VERIFY_OR_DEBUG_ASSERT(ok) {
                    return QVariant();
                }
                if (mixxx::audio::Bitrate(bitrateValue).isValid()) {
                    // return value as is
                    return std::move(rawValue);
                } else {
                    // clear invalid values
                    return QVariant();
                }
            }
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_KEY:
            // The Key value is determined by either the KEY_ID or KEY column
            return KeyUtils::keyFromKeyTextAndIdFields(
                    rawValue,
                    rawSiblingValue(
                            index, ColumnCache::COLUMN_LIBRARYTABLE_KEY_ID));
        case ColumnCache::COLUMN_LIBRARYTABLE_REPLAYGAIN: {
            if (rawValue.isNull()) {
                return QVariant();
            }
            double rgRatio;
            if (rawValue.canConvert<mixxx::ReplayGain>()) {
                rgRatio = rawValue.value<mixxx::ReplayGain>().getRatio();
            } else {
                VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<double>()) {
                    return QVariant();
                }
                bool ok;
                rgRatio = rawValue.toDouble(&ok);
                VERIFY_OR_DEBUG_ASSERT(ok) {
                    return QVariant();
                }
            }
            if (role == Qt::ToolTipRole || role == kDataExportRole) {
                return mixxx::ReplayGain::ratioToString(rgRatio);
            } else {
                return mixxx::ReplayGain::ratioToString(rgRatio, kReplayGainPrecision);
            }
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_CHANNELS:
            // Not yet supported
            DEBUG_ASSERT(rawValue.isNull());
            break;
        case ColumnCache::COLUMN_LIBRARYTABLE_SAMPLERATE:
            // Not yet supported
            DEBUG_ASSERT(rawValue.isNull());
            break;
        case ColumnCache::COLUMN_LIBRARYTABLE_URL:
            // Not yet supported
            DEBUG_ASSERT(rawValue.isNull());
            break;
        default:
            // Otherwise, just use the column value
            break;
        }
        break;
    case Qt::EditRole:
        switch (field) {
        case ColumnCache::COLUMN_LIBRARYTABLE_BPM: {
            bool ok;
            const auto bpmValue = rawValue.toDouble(&ok);
            if (!ok) {
                return mixxx::Bpm::kValueUndefined;
            }
            return mixxx::Bpm{bpmValue}.valueOr(mixxx::Bpm::kValueUndefined);
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED:
            return index.sibling(
                                index.row(),
                                fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PLAYED))
                    .data()
                    .toBool();
        case ColumnCache::COLUMN_LIBRARYTABLE_RATING:
            VERIFY_OR_DEBUG_ASSERT(rawValue.canConvert<int>()) {
                return QVariant();
            }
            return QVariant::fromValue(StarRating(rawValue.toInt()));
        default:
            // Otherwise, just use the column value
            break;
        }
        break;
    case Qt::CheckStateRole: {
        QVariant boolValue;
        switch (field) {
        case ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW:
            boolValue = rawValue;
            break;
        case ColumnCache::COLUMN_LIBRARYTABLE_BPM:
            boolValue = rawSiblingValue(
                    index,
                    ColumnCache::COLUMN_LIBRARYTABLE_BPM_LOCK);
            break;
        default:
            // No check state supported
            return QVariant();
        }
        // Flags in the database are stored as integers that are
        // convertible to bool.
        if (!boolValue.isNull() && boolValue.canConvert<bool>()) {
            return boolValue.toBool() ? Qt::Checked : Qt::Unchecked;
        } else {
            // Undecidable
            return Qt::PartiallyChecked;
        }
    }
    // Right align BPM, duration and bitrate so big/small values can easily be
    // spotted by length (number of digits)
    case Qt::TextAlignmentRole: {
        switch (field) {
        case ColumnCache::COLUMN_LIBRARYTABLE_BPM:
        case ColumnCache::COLUMN_LIBRARYTABLE_DURATION:
        case ColumnCache::COLUMN_LIBRARYTABLE_BITRATE:
        case ColumnCache::COLUMN_LIBRARYTABLE_TRACKNUMBER: {
            // We need to cast to int due to a bug similar to
            // https://bugreports.qt.io/browse/QTBUG-67582
            return static_cast<int>(Qt::AlignVCenter | Qt::AlignRight);
        }
        case ColumnCache::COLUMN_LIBRARYTABLE_DATETIMEADDED:
        case ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_DATETIMEADDED:
        case ColumnCache::COLUMN_LIBRARYTABLE_LAST_PLAYED_AT: {
            return static_cast<int>(Qt::AlignVCenter | Qt::AlignHCenter);
        }
        default:
            return QVariant(); // default AlignLeft for all other columns
        }
    }
    default:
        DEBUG_ASSERT(!"unexpected role");
        break;
    }
    return std::move(rawValue);
}

bool BaseTrackTableModel::isBpmLocked(
        const QModelIndex& index) const {
    return getFieldVariant(index, ColumnCache::COLUMN_LIBRARYTABLE_BPM_LOCK).toBool();
}

Qt::ItemFlags BaseTrackTableModel::defaultItemFlags(
        const QModelIndex& index) const {
    if (index.isValid()) {
        return QAbstractItemModel::flags(index) |
                // Enable dragging songs from this data model to elsewhere
                // like the waveform widget to load a track into a Player
                Qt::ItemIsDragEnabled;
    } else {
        return Qt::ItemIsEnabled;
    }
}

Qt::ItemFlags BaseTrackTableModel::readOnlyFlags(
        const QModelIndex& index) const {
    return defaultItemFlags(index);
}

Qt::ItemFlags BaseTrackTableModel::readWriteFlags(
        const QModelIndex& index) const {
    if (!index.isValid()) {
        return defaultItemFlags(index);
    }

    const int column = index.column();
    if (column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BITRATE) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_CHANNELS) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COLOR) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COVERART) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DATETIMEADDED) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_LAST_PLAYED_AT) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PLAYED) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DURATION) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_FILETYPE) ||
            column == fieldIndex(ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_REPLAYGAIN) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_SAMPLERATE)) {
        return readOnlyFlags(index);
    }

    Qt::ItemFlags itemFlags = defaultItemFlags(index);
    if (column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM_LOCK)) {
        // Checkable cells
        itemFlags |= Qt::ItemIsUserCheckable;
    } else if (column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM)) {
        // Always allow checking of the BPM-locked indicator
        itemFlags |= Qt::ItemIsUserCheckable;
        // Allow editing of BPM only if not locked
        if (!isBpmLocked(index)) {
            itemFlags |= Qt::ItemIsEditable;
        }
    } else {
        // Cells are editable by default
        itemFlags |= Qt::ItemIsEditable;
    }
    return itemFlags;
}

Qt::ItemFlags BaseTrackTableModel::flags(
        const QModelIndex& index) const {
    return readWriteFlags(index);
}

QList<QUrl> BaseTrackTableModel::collectUrls(
        const QModelIndexList& indexes) const {
    QList<QUrl> urls;
    urls.reserve(indexes.size());
    // The list of indexes we're given contains separates indexes for each
    // column, so even if only one row is selected, we'll have columnCount()
    // indices.  We need to only count each row once:
    QSet<int> visitedRows;
    for (const auto& index : indexes) {
        if (visitedRows.contains(index.row())) {
            continue;
        }
        visitedRows.insert(index.row());
        QUrl url = getTrackUrl(index);
        if (url.isValid()) {
            urls.append(url);
        }
    }
    return urls;
}

QMimeData* BaseTrackTableModel::mimeData(
        const QModelIndexList& indexes) const {
    const auto urls = collectUrls(indexes);
    if (urls.isEmpty()) {
        return nullptr;
    } else {
        QMimeData* mimeData = new QMimeData();
        mimeData->setUrls(urls);
        return mimeData;
    }
}

void BaseTrackTableModel::slotTrackChanged(
        const QString& group,
        TrackPointer pNewTrack,
        TrackPointer pOldTrack) {
    Q_UNUSED(pOldTrack);
    if (group == m_previewDeckGroup) {
        // If there was a previously loaded track, refresh its rows so the
        // preview state will update.
        if (m_previewDeckTrackId.isValid()) {
            const int numColumns = columnCount();
            const auto rows = getTrackRows(m_previewDeckTrackId);
            m_previewDeckTrackId = TrackId(); // invalidate
            for (int row : rows) {
                QModelIndex topLeft = index(row, 0);
                QModelIndex bottomRight = index(row, numColumns);
                emit dataChanged(topLeft, bottomRight);
            }
        }
        m_previewDeckTrackId = doGetTrackId(pNewTrack);
    }
    if (m_showCortinaMarks) {
        observeTangoStartCueTrack(group, pNewTrack);
    }
}

void BaseTrackTableModel::slotTrackCuesUpdated() {
    if (!m_showCortinaMarks) {
        return;
    }
    Track* pTrack = qobject_cast<Track*>(sender());
    if (!pTrack) {
        return;
    }
    const TrackId trackId = pTrack->getId();
    if (!trackId.isValid()) {
        return;
    }
    // Drop the memoized start-time mark so the repaint below recomputes it once.
    m_tangoStartTimeMarkCache.remove(trackId);
    const int titleColumn = fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TITLE);
    VERIFY_OR_DEBUG_ASSERT(titleColumn >= 0) {
        return;
    }
    const auto rows = getTrackRows(trackId);
    for (int row : rows) {
        if (row >= rowCount()) {
            continue;
        }
        const QModelIndex titleIndex = index(row, titleColumn);
        emit dataChanged(titleIndex, titleIndex, {Qt::DisplayRole});
    }
}

void BaseTrackTableModel::slotRefreshCoverRows(
        const QList<int>& rows) {
    if (rows.isEmpty()) {
        return;
    }
    const int column = fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COVERART);
    VERIFY_OR_DEBUG_ASSERT(column >= 0) {
        return;
    }
    emitDataChangedForMultipleRowsInColumn(rows, column);
}

void BaseTrackTableModel::slotRefreshAllRows() {
    select();
}

void BaseTrackTableModel::slotTracksRemoved(const QSet<TrackId>& trackIds) {
    removeTrackRows(trackIds);
}

void BaseTrackTableModel::emitDataChangedForMultipleRowsInColumn(
        const QList<int>& rows,
        int column,
        const QVector<int>& roles) {
    DEBUG_ASSERT(column >= 0);
    DEBUG_ASSERT(column < columnCount());
    int beginRow = -1;
    int endRow = -1;
    for (const int row : rows) {
        DEBUG_ASSERT(row >= rows.first());
        DEBUG_ASSERT(row <= rows.last());
        DEBUG_ASSERT(row >= 0);
        if (row >= rowCount()) {
            // The number of rows might have changed since the signal
            // has been emitted. This case seems to occur after switching
            // to a different view with less rows.
            continue;
        }
        if (beginRow < 0) {
            // Start the first stride
            DEBUG_ASSERT(beginRow == endRow);
            DEBUG_ASSERT(row == rows.first());
            beginRow = row;
            endRow = row + 1;
        } else if (row == endRow) {
            // Continue the current stride
            ++endRow;
        } else {
            // Finish the current stride...
            DEBUG_ASSERT(beginRow >= rows.first());
            DEBUG_ASSERT(beginRow < endRow);
            DEBUG_ASSERT(endRow - 1 <= rows.last());
            QModelIndex topLeft = index(beginRow, column);
            QModelIndex bottomRight = index(endRow - 1, column);
            emit dataChanged(topLeft, bottomRight, roles);
            // ...before starting the next stride
            // Rows are expected to be sorted in ascending order
            // without duplicates!
            DEBUG_ASSERT(row >= endRow);
            beginRow = row;
            endRow = row + 1;
        }
    }
    if (beginRow < endRow) {
        // Finish the final stride
        DEBUG_ASSERT(beginRow >= rows.first());
        DEBUG_ASSERT(endRow - 1 <= rows.last());
        QModelIndex topLeft = index(beginRow, column);
        QModelIndex bottomRight = index(endRow - 1, column);
        emit dataChanged(topLeft, bottomRight, roles);
    }
}

TrackPointer BaseTrackTableModel::getTrackByRef(
        const TrackRef& trackRef) const {
    return m_pTrackCollectionManager->getTrackByRef(trackRef);
}

TrackId BaseTrackTableModel::doGetTrackId(
        const TrackPointer& pTrack) const {
    return pTrack ? pTrack->getId() : TrackId();
}

bool BaseTrackTableModel::updateTrackGenre(
        Track* pTrack,
        const QString& genre) const {
    return m_pTrackCollectionManager->updateTrackGenre(pTrack, genre);
}

#if defined(__EXTRA_METADATA__)
bool BaseTrackTableModel::updateTrackMood(
        Track* pTrack,
        const QString& mood) const {
    return m_pTrackCollectionManager->updateTrackMood(pTrack, mood);
}
#endif // __EXTRA_METADATA__

void BaseTrackTableModel::slotCoverFound(
        const QObject* pRequester,
        const CoverInfo& coverInfo,
        const QPixmap& pixmap) {
    Q_UNUSED(pixmap);
    if (pRequester != this ||
            getTrackLocation(m_toolTipIndex) != coverInfo.trackLocation) {
        return;
    }
    emit dataChanged(m_toolTipIndex, m_toolTipIndex, {Qt::ToolTipRole});
}

QVariant BaseTrackTableModel::getFieldVariant(
        const QModelIndex& index, ColumnCache::Column column) const {
    return index.sibling(index.row(), fieldIndex(column)).data();
}

QVariant BaseTrackTableModel::getFieldVariant(
        const QModelIndex& index, const QString& fieldName) const {
    return index.sibling(index.row(), fieldIndex(fieldName)).data();
}

QString BaseTrackTableModel::getFieldString(
        const QModelIndex& index, ColumnCache::Column column) const {
    return getFieldVariant(index, column).toString();
}

double BaseTrackTableModel::durationSecondsForRow(int row) const {
    const int column = fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DURATION);
    if (column < 0) {
        return 0.0;
    }
    const QVariant value = rawValue(index(row, column));
    if (value.isNull()) {
        return 0.0;
    }
    if (value.canConvert<mixxx::Duration>()) {
        const auto duration = value.value<mixxx::Duration>();
        return duration >= mixxx::Duration::empty() ? duration.toDoubleSeconds() : 0.0;
    }
    bool ok = false;
    const double seconds = value.toDouble(&ok);
    return (ok && seconds > 0.0) ? seconds : 0.0;
}
