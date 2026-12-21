#include "library/playlisttablemodel.h"

#include <QSqlQuery>

#include "library/autodj/tandaqueuestate.h"
#include "library/dao/playlistdao.h"
#include "library/dao/trackschema.h"
#include "library/queryutil.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "moc_playlisttablemodel.cpp"

namespace {

const QString kModelName = "playlist:";

} // anonymous namespace

PlaylistTableModel::PlaylistTableModel(QObject* parent,
        TrackCollectionManager* pTrackCollectionManager,
        const char* settingsNamespace,
        bool keepHiddenTracks)
        : TrackSetTableModel(parent, pTrackCollectionManager, settingsNamespace),
          m_iPlaylistId(kInvalidPlaylistId),
          m_keepHiddenTracks(keepHiddenTracks) {
    connect(&m_pTrackCollectionManager->internalCollection()->getPlaylistDAO(),
            &PlaylistDAO::tracksAdded,
            this,
            &PlaylistTableModel::playlistsChanged);
    connect(&m_pTrackCollectionManager->internalCollection()->getPlaylistDAO(),
            &PlaylistDAO::tracksMoved,
            this,
            &PlaylistTableModel::playlistsChanged);
    connect(&m_pTrackCollectionManager->internalCollection()->getPlaylistDAO(),
            &PlaylistDAO::tracksRemoved,
            this,
            &PlaylistTableModel::playlistsChanged);
}

void PlaylistTableModel::initSortColumnMapping() {
    // Add a bijective mapping between the SortColumnIds and column indices
    for (int i = 0; i < static_cast<int>(TrackModel::SortColumnId::IdMax); ++i) {
        m_columnIndexBySortColumnId[i] = -1;
    }
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Artist)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ARTIST);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Title)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TITLE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Album)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUM);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::AlbumArtist)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUMARTIST);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Year)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_YEAR);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Genre)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_GENRE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Composer)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COMPOSER);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Grouping)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_GROUPING);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::TrackNumber)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TRACKNUMBER);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::FileType)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_FILETYPE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::NativeLocation)] =
            fieldIndex(ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Comment)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COMMENT);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Duration)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DURATION);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::BitRate)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BITRATE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Bpm)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::ReplayGain)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_REPLAYGAIN);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::DateTimeAdded)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DATETIMEADDED);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::TimesPlayed)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::LastPlayedAt)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_LAST_PLAYED_AT);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Rating)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_RATING);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Key)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_KEY);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Preview)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Color)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COLOR);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::CoverArt)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COVERART);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Position)] =
            fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::PlaylistDateTimeAdded)] =
            fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_DATETIMEADDED);

    m_sortColumnIdByColumnIndex.clear();
    for (int i = static_cast<int>(TrackModel::SortColumnId::IdMin);
            i < static_cast<int>(TrackModel::SortColumnId::IdMax);
            ++i) {
        TrackModel::SortColumnId sortColumn = static_cast<TrackModel::SortColumnId>(i);
        m_sortColumnIdByColumnIndex.insert(
                m_columnIndexBySortColumnId[static_cast<int>(sortColumn)],
                sortColumn);
    }
}

void PlaylistTableModel::search(const QString& searchText) {
    const bool changed = searchText != currentSearch();
    TrackSetTableModel::search(searchText);
    if (changed && m_iPlaylistId != kInvalidPlaylistId) {
        emit playlistSearchChanged(m_iPlaylistId);
    }
}

QString PlaylistTableModel::searchForPlaylist(int playlistId) const {
    // The current search is saved to the map only when leaving a playlist.
    return playlistId == m_iPlaylistId ? currentSearch().trimmed()
                                       : m_searchTexts.value(playlistId).trimmed();
}

void PlaylistTableModel::selectPlaylist(int playlistId) {
    // qDebug() << "PlaylistTableModel::selectPlaylist" << playlistId;
    if (m_iPlaylistId == playlistId) {
        qDebug() << "Already focused on playlist " << playlistId;
        return;
    }
    // Store search text
    QString currSearch = currentSearch();
    if (m_iPlaylistId != kInvalidPlaylistId) {
        if (!currSearch.trimmed().isEmpty()) {
            m_searchTexts.insert(m_iPlaylistId, currSearch);
        } else {
            m_searchTexts.remove(m_iPlaylistId);
        }
    }

    if (!m_keepHiddenTracks) {
        // From Mixxx 2.1 we drop tracks that have been explicitly deleted
        // in the library (mixxx_deleted = 0) from playlists.
        // These invisible tracks, consuming a playlist position number were
        // a source user of confusion in the past.
        m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().removeHiddenTracks(m_iPlaylistId);
    }

    // Note: don't set m_iPlaylistId = playlistId before removing hidden tracks,
    // else (if tracks are removed) PlaylistDAO::tracksRemoved would trigger
    // playlistsChanged() which would call select() -- which is simply not required
    // because we'll trigger that ourselves later on.
    m_iPlaylistId = playlistId;
    m_isHistory = m_pTrackCollectionManager->internalCollection()
                          ->getPlaylistDAO()
                          .getHiddenType(m_iPlaylistId) == PlaylistDAO::PLHT_SET_LOG;
    loadTangoPlays();

    QString playlistTableName = "playlist_" + QString::number(m_iPlaylistId);
    QSqlQuery query(m_database);
    FieldEscaper escaper(m_database);

    QStringList columns;
    columns << PLAYLISTTRACKSTABLE_TRACKID + " AS " + LIBRARYTABLE_ID
            << PLAYLISTTRACKSTABLE_POSITION
            << PLAYLISTTRACKSTABLE_DATETIMEADDED
            << "'' AS " + LIBRARYTABLE_PREVIEW
            // For sorting the cover art column we give LIBRARYTABLE_COVERART
            // the same value as the cover digest.
            << LIBRARYTABLE_COVERART_DIGEST + " AS " + LIBRARYTABLE_COVERART;

    QString queryString = QString(
            "CREATE TEMPORARY VIEW IF NOT EXISTS %1 AS "
            "SELECT %2 FROM PlaylistTracks "
            "INNER JOIN library ON library.id = PlaylistTracks.track_id "
            "WHERE PlaylistTracks.playlist_id = %3")
                                  .arg(escaper.escapeString(playlistTableName),
                                          columns.join(","),
                                          QString::number(playlistId));
    query.prepare(queryString);
    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
    }

    columns[0] = LIBRARYTABLE_ID;
    // columns[1] = PLAYLISTTRACKSTABLE_POSITION from above
    // columns[2] = PLAYLISTTRACKSTABLE_DATETIMEADDED from above
    columns[3] = LIBRARYTABLE_PREVIEW;
    columns[4] = LIBRARYTABLE_COVERART;
    setTable(playlistTableName,
            LIBRARYTABLE_ID,
            columns,
            m_pTrackCollectionManager->internalCollection()->getTrackSource());

    // Restore search text
    setSearch(m_searchTexts.value(m_iPlaylistId));
    setDefaultSort(fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION), Qt::AscendingOrder);
    setSort(defaultSortColumn(), defaultSortOrder());
}

int PlaylistTableModel::addTracksWithTrackIds(const QModelIndex& insertionIndex,
        const QList<TrackId>& trackIds,
        int* pOutInsertionPos) {
    if (trackIds.isEmpty()) {
        return 0;
    }

    const int positionColumn = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    int position = index(insertionIndex.row(), positionColumn).data().toInt();

    // Handle weird cases like a drag and drop to an invalid index
    if (position <= 0) {
        position = rowCount() + 1;
    }

    if (pOutInsertionPos) {
        *pOutInsertionPos = position;
    }

    if (m_pTandaQueueState && position <= rowCount()) {
        m_pTandaQueueState->dissolveForInsertion(position);
    }

    int tracksAdded = m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().insertTracksIntoPlaylist(
            trackIds, m_iPlaylistId, position);

    if (trackIds.size() - tracksAdded > 0) {
        QString playlistName = m_pTrackCollectionManager->internalCollection()
                                       ->getPlaylistDAO()
                                       .getPlaylistName(m_iPlaylistId);
        qDebug() << "PlaylistTableModel::addTracks could not add"
                 << trackIds.size() - tracksAdded
                 << "to playlist id" << m_iPlaylistId << "name" << playlistName;
    }
    return tracksAdded;
}

bool PlaylistTableModel::appendTrack(TrackId trackId) {
    if (!trackId.isValid()) {
        return false;
    }
    return m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().appendTrackToPlaylist(trackId, m_iPlaylistId);
}

void PlaylistTableModel::removeTrack(const QModelIndex& index) {
    if (m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().isPlaylistLocked(m_iPlaylistId)) {
        return;
    }

    const int positionColumnIndex = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    int position = index.sibling(index.row(), positionColumnIndex).data().toInt();
    if (m_pTandaQueueState) {
        m_pTandaQueueState->dissolveForRemoval({position});
    }
    m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().removeTrackFromPlaylist(m_iPlaylistId, position);
}

void PlaylistTableModel::removeTracks(const QModelIndexList& indices) {
    if (m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().isPlaylistLocked(m_iPlaylistId)) {
        return;
    }

    const int positionColumnIndex = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);

    QList<int> trackPositions;
    foreach (QModelIndex index, indices) {
        int trackPosition = index.sibling(index.row(), positionColumnIndex).data().toInt();
        trackPositions.append(trackPosition);
    }

    if (m_pTandaQueueState) {
        m_pTandaQueueState->dissolveForRemoval(trackPositions.toVector());
    }

    m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().removeTracksFromPlaylist(
            m_iPlaylistId,
            std::move(trackPositions));

    if (trackPositions.contains(1)) {
        emit firstTrackChanged();
    }
}

void PlaylistTableModel::moveTrack(const QModelIndex& sourceIndex,
        const QModelIndex& destIndex) {
    int playlistPositionColumn = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);

    int newPosition = destIndex.sibling(destIndex.row(), playlistPositionColumn).data().toInt();
    int oldPosition = sourceIndex.sibling(sourceIndex.row(), playlistPositionColumn).data().toInt();

    if (newPosition > oldPosition) {
        // new position moves up due to closing the gap of the old position
        --newPosition;
    }

    //qDebug() << "old pos" << oldPosition << "new pos" << newPosition;
    if (newPosition < 0 || newPosition == oldPosition) {
        // Invalid for the position to be 0 or less.
        // or no move at all
        return;
    } else if (newPosition == 0) {
        // Dragged out of bounds, which is past the end of the rows...
        newPosition = m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().getMaxPosition(m_iPlaylistId);
    }

    if (m_pTandaQueueState) {
        m_pTandaQueueState->dissolveForIndividualMove(oldPosition, newPosition);
    }

    m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().moveTrack(m_iPlaylistId, oldPosition, newPosition);

    if (oldPosition == 1 || newPosition == 1) {
        emit firstTrackChanged();
    }
}

void PlaylistTableModel::restoreQueuePauses() {
    const auto database = m_pTrackCollectionManager->internalCollection()->database();
    QSqlQuery query(database);
    if (!database.tables().contains(QStringLiteral("tangoq_pause"))) {
        return;
    }
    // PlaylistTracks ids may be reused. Remove a mark with its entry, even
    // if a queue is cleared and refilled in one transaction. SchemaManager
    // splits SQL at every semicolon, so install the trigger here.
    if (!query.exec(QStringLiteral(
                "CREATE TRIGGER IF NOT EXISTS tangoq_pause_removed AFTER DELETE ON PlaylistTracks "
                "BEGIN DELETE FROM tangoq_pause WHERE entry_id = OLD.id; END"))) {
        qWarning() << "Could not install queue pause cleanup";
        return;
    }
    query.prepare(QStringLiteral(
            "SELECT entry_id FROM tangoq_pause JOIN PlaylistTracks "
            "ON PlaylistTracks.id = entry_id WHERE playlist_id = ?"));
    query.addBindValue(m_iPlaylistId);
    if (!query.exec()) {
        qWarning() << "Queue pauses will only last for this run";
        return;
    }
    while (query.next()) {
        const int row = rowForStableRowId(query.value(0).toInt());
        if (row >= 0 && !isPauseAfterRow(row)) {
            togglePauseAfterRow(row);
        }
    }
    connect(this, &BaseTrackTableModel::pauseMarkEdited, this, [database](int entry, bool marked) {
        if (entry < 0) {
            return;
        }
        QSqlQuery change(database);
        change.prepare(marked
                        ? QStringLiteral("INSERT OR IGNORE INTO tangoq_pause (entry_id) VALUES (?)")
                        : QStringLiteral("DELETE FROM tangoq_pause WHERE entry_id = ?"));
        change.addBindValue(entry);
        if (!change.exec()) {
            qWarning() << "Could not save queue pause";
        }
    });
}

int PlaylistTableModel::stableRowId(int row) const {
    if (row < 0 || row >= rowCount()) {
        return -1;
    }
    const int position = rawValue(
            index(row,
                    fieldIndex(
                            ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION)))
                                 .toInt();
    return m_pTrackCollectionManager->internalCollection()
            ->getPlaylistDAO()
            .playlistTrackRowId(m_iPlaylistId, position);
}

int PlaylistTableModel::rowForStableRowId(int rowId) const {
    if (rowId < 0) {
        return -1;
    }
    const int position = m_pTrackCollectionManager->internalCollection()
                                 ->getPlaylistDAO()
                                 .positionOfPlaylistTrackRow(m_iPlaylistId, rowId);
    if (position <= 0) {
        return -1;
    }
    // Rows are normally in position order, so try the obvious row first.
    const int guess = position - 1;
    const int positionColumn =
            fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    const auto positionAtRow = [this, positionColumn](int row) {
        return rawValue(index(row, positionColumn)).toInt();
    };
    if (guess < rowCount() && positionAtRow(guess) == position) {
        return guess;
    }
    for (int row = 0; row < rowCount(); ++row) {
        if (positionAtRow(row) == position) {
            return row;
        }
    }
    return -1;
}

bool PlaylistTableModel::isLocked() {
    return m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().isPlaylistLocked(m_iPlaylistId);
}

void PlaylistTableModel::shuffleTracks(const QModelIndexList& shuffle, const QModelIndex& exclude) {
    QList<int> positions;
    QHash<int, TrackId> allIds;
    const int positionColumn = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    const int idColumn = fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ID);
    int excludePos = -1;
    if (exclude.row() > -1) {
        // this is used to exclude the already loaded track at pos #1 if used from running Auto-DJ
        excludePos = exclude.sibling(exclude.row(), positionColumn).data().toInt();
    }
    int numOfTracks = rowCount();
    if (shuffle.count() > 1) {
        // if there is more then one track selected, shuffle selection only
        foreach (QModelIndex shuffleIndex, shuffle) {
            int oldPosition = shuffleIndex.sibling(shuffleIndex.row(), positionColumn).data().toInt();
            if (oldPosition != excludePos) {
                positions.append(oldPosition);
            }
        }
    } else {
        // if there is no track or only one selected, shuffle all tracks
        for (int i = 0; i < numOfTracks; i++) {
            int oldPosition = index(i, positionColumn).data().toInt();
            if (oldPosition != excludePos) {
                positions.append(oldPosition);
            }
        }
    }
    // Set up list of all IDs
    for (int i = 0; i < numOfTracks; i++) {
        int position = index(i, positionColumn).data().toInt();
        TrackId trackId(index(i, idColumn).data());
        allIds.insert(position, trackId);
    }
    if (m_pTandaQueueState) {
        m_pTandaQueueState->dissolveForReorder(positions.toVector());
    }
    m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().shuffleTracks(m_iPlaylistId, positions, allIds);
}

const QList<int> PlaylistTableModel::getSelectedPositions(const QModelIndexList& indices) const {
    if (indices.isEmpty()) {
        return {};
    }
    QList<int> positions;
    const int positionColumn = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    for (auto idx : indices) {
        int pos = idx.siblingAtColumn(positionColumn).data().toInt();
        positions.append(pos);
    }
    return positions;
}

mixxx::Duration PlaylistTableModel::getTotalDuration(const QModelIndexList& indices) {
    if (indices.isEmpty()) {
        return mixxx::Duration::empty();
    }

    double durationTotal = 0.0;
    const int durationColumnIndex = fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DURATION);
    for (const auto& index : indices) {
        durationTotal += index.sibling(index.row(), durationColumnIndex)
                                 .data(Qt::EditRole)
                                 .toDouble();
    }

    return mixxx::Duration::fromSeconds(durationTotal);
}

bool PlaylistTableModel::isColumnInternal(int column) {
    return column == fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_TRACKID) ||
            TrackSetTableModel::isColumnInternal(column);
}

bool PlaylistTableModel::isColumnHiddenByDefault(int column) {
    // TangoQ (#104): a fresh install shows the same columns as Tracks
    // (Preview, Title, Artist, Album), plus the position. Every other column
    // is hidden by default and can be shown from the header's right-click menu.
    return !(column == fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TITLE) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ARTIST) ||
            column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUM));
}

QList<int> PlaylistTableModel::defaultColumnOrder() const {
    // Left-to-right order for a fresh install. Matches isColumnHiddenByDefault().
    return {
            fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION),
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW),
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TITLE),
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ARTIST),
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUM),
    };
}

TrackModel::Capabilities PlaylistTableModel::getCapabilities() const {
    TrackModel::Capabilities caps =
            Capability::ReceiveDrops |
            Capability::Reorder |
            Capability::AddToTrackSet |
            Capability::EditMetadata |
            Capability::LoadToDeck |
            Capability::LoadToSampler |
            Capability::LoadToPreviewDeck |
            Capability::ResetPlayed |
            Capability::RemoveFromDisk |
            Capability::Hide |
            Capability::Analyze |
            Capability::Properties;

    if (m_iPlaylistId !=
            m_pTrackCollectionManager->internalCollection()
                    ->getPlaylistDAO()
                    .getPlaylistIdFromName(AUTODJ_TABLE)) {
        // Only allow Add to AutoDJ and sorting if we aren't currently showing
        // the AutoDJ queue.
        caps |= Capability::AddToAutoDJ | Capability::RemovePlaylist | Capability::Sorting;
    } else {
        caps |= Capability::Remove;
    }
    if (m_pTrackCollectionManager->internalCollection()
                    ->getPlaylistDAO()
                    .getHiddenType(m_iPlaylistId) == PlaylistDAO::PLHT_SET_LOG) {
        // Disallow reordering and hiding tracks, as well as adding tracks via
        // drag'n'drop for history playlists
        caps &= ~(Capability::ReceiveDrops | Capability::Reorder | Capability::Hide);
        // TangoQ: History is the record of what was played, so tracks cannot
        // be removed from it either. A session can still be renamed, joined
        // or deleted as a whole. Cleaning up a night for a gig happens when
        // it is promoted, not here.
        caps.setFlag(Capability::RemovePlaylist, false);
    }
    bool locked = m_pTrackCollectionManager->internalCollection()->getPlaylistDAO().isPlaylistLocked(m_iPlaylistId);
    if (locked) {
        caps |= Capability::Locked;
    }

    return caps;
}

QString PlaylistTableModel::modelKey(bool noSearch) const {
    if (noSearch) {
        return kModelName + m_tableName;
    }
    return kModelName + m_tableName +
            QStringLiteral("#") +
            currentSearch();
}

void PlaylistTableModel::playlistsChanged(const QSet<int>& playlistIds) {
    if (playlistIds.contains(m_iPlaylistId)) {
        loadTangoPlays();
        select(); // Repopulate the data model.
    }
}

void PlaylistTableModel::loadTangoPlays() {
    m_tangoPlays.clear();
    if (m_isHistory) {
        m_tangoPlays = tangoplay::load(m_database, m_iPlaylistId);
    }
}

void PlaylistTableModel::reloadTangoPlays() {
    if (!m_isHistory) {
        return;
    }
    loadTangoPlays();
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    }
}

std::optional<TangoPlayRole> PlaylistTableModel::playedTangoRole(
        const QModelIndex& index) const {
    if (!m_isHistory || m_tangoPlays.isEmpty()) {
        return std::nullopt;
    }
    const int position =
            rawValue(index.sibling(index.row(),
                             fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION)))
                    .toInt();
    const auto it = m_tangoPlays.constFind(position);
    if (it == m_tangoPlays.constEnd()) {
        return std::nullopt;
    }
    return it->role;
}
