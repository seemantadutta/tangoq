#include "library/trackset/setlogfeature.h"

#include <QDateTime>
#include <QMenu>
#include <QSqlQuery>
#include <QSqlTableModel>
#include <QTimeZone>

#include "control/controlobject.h"
#include "library/autodj/playedtandas.h"
#include "library/autodj/tandacolorpalette.h"
#include "library/autodj/tandaqueuemodel.h"
#include "library/autodj/tandaqueuestate.h"
#include "library/dao/settingsdao.h"
#include "library/library.h"
#include "library/library_prefs.h"
#include "library/playlisttablemodel.h"
#include "library/queryutil.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "library/treeitem.h"
#include "mixer/playerinfo.h"
#include "moc_setlogfeature.cpp"
#include "track/track.h"
#include "util/make_const_iterator.h"
#include "widget/wlibrary.h"
#include "widget/wlibrarysidebar.h"
#include "widget/wtracktableview.h"

namespace {
constexpr int kNumToplevelHistoryEntries = 5;
} // namespace

using namespace mixxx::library::prefs;

SetlogFeature::SetlogFeature(
        Library* pLibrary,
        UserSettingsPointer pConfig)
        : BasePlaylistFeature(
                  pLibrary,
                  pConfig,
                  new PlaylistTableModel(
                          nullptr,
                          pLibrary->trackCollectionManager(),
                          "mixxx.db.model.setlog",
                          /*keep hidden tracks*/ true),
                  QStringLiteral("SETLOGHOME"),
                  QStringLiteral("history"),
                  QStringLiteral("SetlogCountsDurations"),
                  /*keep hidden tracks*/ true),
          m_currentPlaylistId(kInvalidPlaylistId),
          m_yearNodeId(kInvalidPlaylistId),
          m_pLibrary(pLibrary),
          m_pConfig(pConfig),
          m_pHistoryTandaState(std::make_unique<TandaQueueState>(UserSettingsPointer())),
          m_pHistoryTandaModel(new TandaQueueModel(m_pPlaylistTableModel,
                  m_pHistoryTandaState.get(),
                  nullptr,
                  this,
                  TandaColorPalette::shared(pConfig))),
          m_showingTandas(false) {
    m_pHistoryTandaModel->setReadOnly(true);
    connect(m_pHistoryTandaState.get(),
            &TandaQueueState::collapsedChanged,
            this,
            [this](const QUuid& id, bool collapsed) {
                playedtandas::saveCollapsed(
                        m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                        m_pHistoryTandaState.get(),
                        id,
                        collapsed);
            });
    keepEveryHistorySession(m_pConfig);
    // remove unneeded entries
    deleteAllUnlockedPlaylistsWithFewerTracks();

    QString placeholderName = "historyPlaceholder";
    // remove previously created placeholder playlists
    const QList<QPair<int, QString>> pls = m_playlistDao.getPlaylists(PlaylistDAO::PLHT_UNKNOWN);
    QStringList plsToDelete;
    for (const QPair<int, QString>& pl : pls) {
        if (pl.second.startsWith(placeholderName)) {
            plsToDelete.append(QString::number(pl.first));
        }
    }
    m_playlistDao.deletePlaylists(plsToDelete);

    // Create empty placeholder playlist for YEAR items
    m_yearNodeId = m_playlistDao.createUniquePlaylist(&placeholderName,
            PlaylistDAO::PLHT_UNKNOWN);
    DEBUG_ASSERT(m_yearNodeId != kInvalidPlaylistId);
    // just to be safe
    m_playlistDao.setPlaylistLocked(m_yearNodeId, true);

    //construct child model
    m_pSidebarModel->setRootItem(TreeItem::newRoot(this));
    constructChildModel(kInvalidPlaylistId);

    m_pJoinWithPreviousAction = new QAction(tr("Join with previous (below)"), this);
    connect(m_pJoinWithPreviousAction,
            &QAction::triggered,
            this,
            &SetlogFeature::slotJoinWithPrevious);

    m_pMarkTracksPlayedAction = new QAction(tr("Mark all tracks played"), this);
    connect(m_pMarkTracksPlayedAction,
            &QAction::triggered,
            this,
            &SetlogFeature::slotMarkAllTracksPlayed);

    m_pStartNewPlaylist = new QAction(tr("Finish current and start new"), this);
    connect(m_pStartNewPlaylist,
            &QAction::triggered,
            this,
            &SetlogFeature::slotGetNewPlaylist);

    m_pLockAllChildPlaylists = new QAction(tr("Lock all child playlists"), this);
    connect(m_pLockAllChildPlaylists,
            &QAction::triggered,
            this,
            &SetlogFeature::slotLockAllChildPlaylists);

    m_pUnlockAllChildPlaylists = new QAction(tr("Unlock all child playlists"), this);
    connect(m_pUnlockAllChildPlaylists,
            &QAction::triggered,
            this,
            &SetlogFeature::slotUnlockAllChildPlaylists);

    m_pDeleteAllChildPlaylists = new QAction(tr("Delete all unlocked child playlists"), this);
    connect(m_pDeleteAllChildPlaylists,
            &QAction::triggered,
            this,
            &SetlogFeature::slotDeleteAllUnlockedChildPlaylists);

    // initialized in a new generic slot(get new history playlist purpose)
    // TangoQ opens its session when it first plays a track instead, so a
    // launch without a set leaves no empty session behind.
    if (!isTangoHistory()) {
        slotGetNewPlaylist();
    }
}

SetlogFeature::~SetlogFeature() {
    // Clean up history when shutting down in case the track threshold changed,
    // incl. potentially empty current playlist
    deleteAllUnlockedPlaylistsWithFewerTracks();
    // Delete the placeholder
    m_playlistDao.deletePlaylist(m_yearNodeId);
}

QVariant SetlogFeature::title() {
    return tr("History");
}

void SetlogFeature::bindLibraryWidget(
        WLibrary* pLibraryWidget, KeyboardEventFilter* pKeyboard) {
    BasePlaylistFeature::bindLibraryWidget(pLibraryWidget, pKeyboard);
    connect(&PlayerInfo::instance(),
            &PlayerInfo::currentPlayingTrackChanged,
            this,
            &SetlogFeature::slotPlayingTrackChanged);
    m_pLibraryWidget = QPointer(pLibraryWidget);
}

void SetlogFeature::deleteAllUnlockedPlaylistsWithFewerTracks() {
    ScopedTransaction transaction(m_pLibrary->trackCollectionManager()
                                          ->internalCollection()
                                          ->database());
    int minTrackCount = m_pConfig->getValue(
            kHistoryMinTracksToKeepConfigKey,
            kHistoryMinTracksToKeepDefault);
    m_playlistDao.deleteAllUnlockedPlaylistsWithFewerTracks(PlaylistDAO::PLHT_SET_LOG,
            minTrackCount);
    transaction.commit();
}

void SetlogFeature::slotDeletePlaylist() {
    if (!m_lastRightClickedIndex.isValid()) {
        return;
    }
    int playlistId = playlistIdFromIndex(m_lastRightClickedIndex);
    if (playlistId == m_currentPlaylistId) {
        // the current setlog must not be deleted
        return;
    } else if (playlistId == m_yearNodeId) {
        // this is a YEAR node
        slotDeleteAllUnlockedChildPlaylists();
    } else {
        // regular setlog, call the base implementation
        BasePlaylistFeature::slotDeletePlaylist();
    }
}

void SetlogFeature::onRightClick(const QPoint& globalPos) {
    Q_UNUSED(globalPos);
    m_lastRightClickedIndex = QModelIndex();

    // Create the right-click menu
    // QMenu menu(NULL);
    // menu.addAction(m_pCreatePlaylistAction);
    // TODO(DASCHUER) add something like disable logging
    // menu.exec(globalPos);
}

void SetlogFeature::onRightClickChild(const QPoint& globalPos, const QModelIndex& index) {
    //Save the model index so we can get it in the action slots...
    m_lastRightClickedIndex = index;

    int playlistId = playlistIdFromIndex(index);
    // not a real entry
    if (playlistId == kInvalidPlaylistId) {
        return;
    }

    QMenu menu(m_pSidebarWidget);
    if (playlistId == m_yearNodeId) {
        // this is a YEAR item
        menu.addAction(m_pLockAllChildPlaylists);
        menu.addAction(m_pUnlockAllChildPlaylists);
        menu.addSeparator();
        menu.addAction(m_pDeleteAllChildPlaylists);
    } else {
        // this is a playlist
        bool locked = m_playlistDao.isPlaylistLocked(playlistId);
        m_pDeletePlaylistAction->setEnabled(!locked);
        m_pRenamePlaylistAction->setEnabled(!locked);
        m_pJoinWithPreviousAction->setEnabled(!locked);
        m_pLockPlaylistAction->setText(locked ? tr("Unlock") : tr("Lock"));

        menu.addAction(m_pAddToAutoDJAction);
        // Tango: adding to the top of the pre-arranged queue would disrupt the
        // planned milonga, so offer it only when Tango mode is off.
        if (ControlObject::get(ConfigKey(QStringLiteral("[AutoDJ]"),
                    QStringLiteral("keep_queue"))) <= 0.0) {
            menu.addAction(m_pAddToAutoDJTopAction);
        }
        menu.addSeparator();
        menu.addAction(m_pRenamePlaylistAction);
        if (playlistId != m_currentPlaylistId) {
            // Todays playlist should not be locked or deleted
            menu.addAction(m_pDeletePlaylistAction);
            menu.addAction(m_pLockPlaylistAction);
            menu.addAction(m_pMarkTracksPlayedAction);
        }
        if (index.sibling(index.row() + 1, index.column()).isValid()) {
            // The very first (oldest) setlog cannot be joint
            menu.addAction(m_pJoinWithPreviousAction);
        }
        if (playlistId == sessionShownAsCurrent()) {
            // Todays playlists can change ! After a restart this is the
            // session the next track would continue, so the DJ can start a
            // new one on purpose before playing.
            m_pStartNewPlaylist->setEnabled(
                    m_playlistDao.tracksInPlaylist(playlistId) > 0);
            menu.addAction(m_pStartNewPlaylist);
        }
        menu.addSeparator();
        menu.addAction(m_pExportPlaylistAction);
        menu.addAction(m_pExportTrackFilesAction);
    }

    menu.exec(globalPos);
}

/// Purpose: When inserting or removing playlists,
/// we require the sidebar model not to reset.
/// This method queries the database and does dynamic insertion
/// Use a custom model in the history for grouping by year
/// @param selectedId row which should be selected
QModelIndex SetlogFeature::constructChildModel(int selectedId) {
    // qDebug() << "SetlogFeature::constructChildModel() selected:" << selectedId;
    // Setup the sidebar playlist model
    QSqlDatabase database =
            m_pLibrary->trackCollectionManager()->internalCollection()->database();

    QString queryString = QStringLiteral(
            "CREATE TEMPORARY VIEW IF NOT EXISTS %1 "
            "AS SELECT "
            "  Playlists.id AS id, "
            "  Playlists.name AS name, "
            "  Playlists.date_created AS date_created, "
            "  LOWER(Playlists.name) AS sort_name, "
            "  max(PlaylistTracks.position) AS count,"
            "  SUM(library.duration) AS durationSeconds "
            "FROM Playlists "
            "LEFT JOIN PlaylistTracks "
            "  ON PlaylistTracks.playlist_id = Playlists.id "
            "LEFT JOIN library "
            "  ON PlaylistTracks.track_id = library.id "
            "  WHERE Playlists.hidden = %2 "
            "  GROUP BY Playlists.id")
                                  .arg(m_countsDurationTableName,
                                          QString::number(PlaylistDAO::PLHT_SET_LOG));
    ;
    queryString.append(
            mixxx::DbConnection::collateLexicographically(
                    " ORDER BY sort_name"));
    QSqlQuery query(database);
    if (!query.exec(queryString)) {
        LOG_FAILED_QUERY(query);
    }

    // Setup the sidebar playlist model
    QSqlTableModel playlistTableModel(this, database);
    playlistTableModel.setTable(m_countsDurationTableName);
    playlistTableModel.setSort(playlistTableModel.fieldIndex("id"), Qt::DescendingOrder);
    playlistTableModel.select();
    while (playlistTableModel.canFetchMore()) {
        playlistTableModel.fetchMore();
    }
    QSqlRecord record = playlistTableModel.record();
    int nameColumn = record.indexOf("name");
    int idColumn = record.indexOf("id");
    int createdColumn = record.indexOf("date_created");
    int countColumn = record.indexOf("count");
    int durationColumn = record.indexOf("durationSeconds");

    // Nice to have: restore previous expanded/collapsed state of YEAR items
    clearChildModel();
    QMap<int, TreeItem*> groups;
    std::vector<std::unique_ptr<TreeItem>> itemList;
    // Generous estimate (number of years the db is used ;))
    itemList.reserve(kNumToplevelHistoryEntries + 15);

    for (int row = 0; row < playlistTableModel.rowCount(); ++row) {
        int id =
                playlistTableModel
                        .data(playlistTableModel.index(row, idColumn))
                        .toInt();
        QString name =
                playlistTableModel
                        .data(playlistTableModel.index(row, nameColumn))
                        .toString();
        QDateTime dateCreated =
                playlistTableModel
                        .data(playlistTableModel.index(row, createdColumn))
                        .toDateTime();
        int count = playlistTableModel
                            .data(playlistTableModel.index(row, countColumn))
                            .toInt();
        int duration =
                playlistTableModel
                        .data(playlistTableModel.index(row, durationColumn))
                        .toInt();
        QString label = createPlaylistLabel(name, count, duration);

        // Create the TreeItem whose parent is the invisible root item.
        // Show only [kNumToplevelHistoryEntries] recent playlists at the top level
        // before grouping them by year.
        if (row >= kNumToplevelHistoryEntries) {
            // group by year
            int yearCreated = dateCreated.date().year();

            auto i = groups.find(yearCreated);
            TreeItem* pGroupItem;
            if (i != groups.end() && i.key() == yearCreated) {
                // get YEAR item the playlist will sorted into
                pGroupItem = i.value();
            } else {
                // create YEAR item the playlist will sorted into
                // store id of empty placeholder playlist
                auto pNewGroupItem = std::make_unique<TreeItem>(
                        QString::number(yearCreated), m_yearNodeId);
                pGroupItem = pNewGroupItem.get();
                groups.insert(yearCreated, pGroupItem);
                itemList.push_back(std::move(pNewGroupItem));
            }

            TreeItem* pItem = pGroupItem->appendChild(label, id);
            pItem->setBold(m_playlistIdsOfSelectedTrack.contains(id));
            decorateChild(pItem, id);
        } else {
            // add most recent top-level playlist
            auto pItem = std::make_unique<TreeItem>(label, id);
            pItem->setBold(m_playlistIdsOfSelectedTrack.contains(id));
            decorateChild(pItem.get(), id);

            itemList.push_back(std::move(pItem));
        }
    }

    // Append all the newly created TreeItems in a dynamic way to the childmodel
    m_pSidebarModel->insertTreeItemRows(std::move(itemList), 0);

    return indexFromPlaylistId(selectedId);
}

void SetlogFeature::decorateChild(TreeItem* item, int playlistId) {
    // After a restart, the session the next track would continue is shown as
    // current before anything plays.
    if (playlistId == sessionShownAsCurrent()) {
        item->setIcon(QIcon(":/images/library/ic_library_history_current.svg"));
    } else if (m_playlistDao.isPlaylistLocked(playlistId)) {
        item->setIcon(QIcon(":/images/library/ic_library_locked.svg"));
    } else {
        item->setIcon(QIcon());
    }
}

/// Invoked on startup to create new current playlist and by "Finish current and start new"
void SetlogFeature::slotGetNewPlaylist() {
    //qDebug() << "slotGetNewPlaylist() successfully triggered !";

    if (isTangoHistory()) {
        // The next track TangoQ plays opens the new session, named after the
        // time it starts.
        const int endedPlaylistId = sessionShownAsCurrent();
        markTangoSessionEnded(
                m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                endedPlaylistId);
        emit tangoSessionEnded();
        m_shownAsCurrentCheckedMs = 0;
        if (m_currentPlaylistId != kInvalidPlaylistId) {
            closeTangoSession();
        } else if (endedPlaylistId != kInvalidPlaylistId) {
            // Not open yet: just redraw it without the current mark.
            updateChildModel(QSet<int>{endedPlaylistId});
        }
        return;
    }

    // create a new playlist for today
    QString set_log_name_format;
    QString set_log_name;

    set_log_name = QDate::currentDate().toString(Qt::ISODate);
    set_log_name_format = set_log_name + " #%1";
    int i = 1;

    // calculate name of the todays setlog
    while (m_playlistDao.getPlaylistIdFromName(set_log_name) != kInvalidPlaylistId) {
        set_log_name = set_log_name_format.arg(++i);
    }

    //qDebug() << "Creating session history playlist name:" << set_log_name;
    m_currentPlaylistId = m_playlistDao.createPlaylist(
            set_log_name, PlaylistDAO::PLHT_SET_LOG);

    if (m_currentPlaylistId == kInvalidPlaylistId) {
        qDebug() << "Setlog playlist Creation Failed";
        qDebug() << "An unknown error occurred while creating playlist: "
                 << set_log_name;
    } else {
        m_recentTracks.clear();
        m_playlistDao.setCurrentHistoryPlaylistId(m_currentPlaylistId);
    }

    // reload child model again because the 'added' signal fired by PlaylistDAO
    // might have triggered slotPlaylistTableChanged() before m_currentPlaylistId was set,
    // which causes the wrong playlist being decorated as 'current'
    slotPlaylistTableChanged(m_currentPlaylistId);
}

void SetlogFeature::slotJoinWithPrevious() {
    // qDebug() << "SetlogFeature::slotJoinWithPrevious() row:" << m_lastRightClickedIndex.data();
    if (!m_lastRightClickedIndex.isValid()) {
        return;
    }

    int clickedPlaylistId = playlistIdFromIndex(m_lastRightClickedIndex);
    if (clickedPlaylistId == kInvalidPlaylistId) {
        return;
    }

    if (m_playlistDao.isPlaylistLocked(clickedPlaylistId)) {
        qDebug() << "Aborting playlist join because playlist"
                 << clickedPlaylistId << "is locked.";
        return;
    }

    // Add every track from right-clicked playlist to that with the next smaller ID
    int previousPlaylistId = m_playlistDao.getPreviousPlaylist(
            clickedPlaylistId, PlaylistDAO::PLHT_SET_LOG);
    if (previousPlaylistId == kInvalidPlaylistId) {
        qDebug() << "Aborting playlist join because there's no previous playlist"
                    " for playlist"
                 << clickedPlaylistId;
        return;
    }
    if (m_playlistDao.isPlaylistLocked(previousPlaylistId)) {
        qDebug() << "Aborting playlist join because previous playlist"
                 << previousPlaylistId << "is locked.";
        return;
    }

    // Right-clicked playlist may not be loaded. Use a temporary model to
    // keep sidebar selection and table view in sync
    std::unique_ptr<PlaylistTableModel> pPlaylistTableModel =
            std::make_unique<PlaylistTableModel>(this,
                    m_pLibrary->trackCollectionManager(),
                    "mixxx.db.model.playlist_export");
    pPlaylistTableModel->selectPlaylist(previousPlaylistId);

    if (clickedPlaylistId == m_currentPlaylistId) {
        // mark all the Tracks in the previous Playlist as played
        pPlaylistTableModel->select();
        int rows = pPlaylistTableModel->rowCount();
        for (int i = 0; i < rows; ++i) {
            QModelIndex index = pPlaylistTableModel->index(i, 0);
            if (index.isValid()) {
                TrackPointer pTrack = pPlaylistTableModel->getTrack(index);
                DEBUG_ASSERT(pTrack != nullptr);
                // Do not update the play count, just set played status.
                pTrack->updatePlayedStatusKeepPlayCount(true);
            }
        }

        // Change current setlog
        m_currentPlaylistId = previousPlaylistId;
        m_playlistDao.setCurrentHistoryPlaylistId(m_currentPlaylistId);
    }
    qDebug() << "slotJoinWithPrevious() current:"
             << clickedPlaylistId
             << " previous:" << previousPlaylistId;
    if (m_playlistDao.copyPlaylistTracks(clickedPlaylistId, previousPlaylistId)) {
        // TangoQ: move the plays and played tandas along before the joined
        // session is deleted, and join a tanda the two sessions split. A
        // failure is logged; the repair at the next startup finishes it.
        playedtandas::moveSession(
                m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                clickedPlaylistId,
                previousPlaylistId);
        tangoSessionJoined(
                m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                previousPlaylistId);
        m_playlistDao.deletePlaylist(clickedPlaylistId);
    }
}

void SetlogFeature::slotMarkAllTracksPlayed() {
    // qDebug() << "SetlogFeature::slotMarkAllTracksPlayed()";
    if (!m_lastRightClickedIndex.isValid()) {
        return;
    }

    int clickedPlaylistId = playlistIdFromIndex(m_lastRightClickedIndex);
    if (clickedPlaylistId == kInvalidPlaylistId) {
        return;
    }

    if (clickedPlaylistId == m_currentPlaylistId) {
        return;
    }

    // Right-clicked playlist may not be loaded. Use a temporary model to
    // keep sidebar selection and table view in sync
    std::unique_ptr<PlaylistTableModel> pPlaylistTableModel =
            std::make_unique<PlaylistTableModel>(this,
                    m_pLibrary->trackCollectionManager(),
                    "mixxx.db.model.playlist_export");
    pPlaylistTableModel->selectPlaylist(clickedPlaylistId);
    // mark all the Tracks in the previous Playlist as played
    pPlaylistTableModel->select();
    int rows = pPlaylistTableModel->rowCount();
    for (int i = 0; i < rows; ++i) {
        QModelIndex index = pPlaylistTableModel->index(i, 0);
        if (index.isValid()) {
            TrackPointer pTrack = pPlaylistTableModel->getTrack(index);
            DEBUG_ASSERT(pTrack != nullptr);
            // Do not update the play count, just set played status.
            pTrack->updatePlayedStatusKeepPlayCount(true);
        }
    }
}

void SetlogFeature::slotLockAllChildPlaylists() {
    lockOrUnlockAllChildPlaylists(true);
}

void SetlogFeature::slotUnlockAllChildPlaylists() {
    lockOrUnlockAllChildPlaylists(false);
}

void SetlogFeature::lockOrUnlockAllChildPlaylists(bool lock) {
    if (!m_lastRightClickedIndex.isValid()) {
        return;
    }
    if (lock) {
        qWarning() << "lock all child playlists of" << m_lastRightClickedIndex.data().toString();
    } else {
        qWarning() << "unlock all child playlists of" << m_lastRightClickedIndex.data().toString();
    }
    TreeItem* item = static_cast<TreeItem*>(m_lastRightClickedIndex.internalPointer());
    if (!item) {
        return;
    }
    const QList<TreeItem*> yearChildren = item->children();
    if (yearChildren.isEmpty()) {
        return;
    }

    QSet<int> ids;
    for (const auto& pChild : yearChildren) {
        bool ok = false;
        int childId = pChild->getData().toInt(&ok);
        if (ok && childId != kInvalidPlaylistId) {
            ids.insert(childId);
        }
    }
    m_playlistDao.setPlaylistsLocked(ids, lock);
}

void SetlogFeature::slotDeleteAllUnlockedChildPlaylists() {
    if (!m_lastRightClickedIndex.isValid()) {
        return;
    }
    TreeItem* item = static_cast<TreeItem*>(m_lastRightClickedIndex.internalPointer());
    if (!item) {
        return;
    }
    const QList<TreeItem*> yearChildren = item->children();
    if (yearChildren.isEmpty()) {
        return;
    }
    QString year = m_lastRightClickedIndex.data().toString();

    QMessageBox::StandardButton btn = QMessageBox::question(nullptr,
            tr("Confirm Deletion"),
            //: %1 is the year
            //: <b> + </b> are used to make the text in between bold in the popup
            //: <br> is a linebreak
            tr("Do you really want to delete all unlocked playlist from <b>%1</b>?<br><br>")
                    .arg(year),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
    if (btn != QMessageBox::Yes) {
        return;
    }

    QStringList ids;
    int count = 0;
    for (const auto& pChild : yearChildren) {
        bool ok = false;
        int childId = pChild->getData().toInt(&ok);
        if (ok && childId != kInvalidPlaylistId) {
            ids.append(pChild->getData().toString());
            count++;
        }
    }
    // Double-check, this is a weighty decision
    btn = QMessageBox::warning(nullptr,
            tr("Confirm Deletion"),
            //: %1 is the number of playlists to be deleted
            //: %2 is the year
            //: <b> + </b> are used to make the text in between bold in the popup
            //: <br> is a linebreak
            tr("Deleting %1 playlists from <b>%2</b>.<br><br>")
                    .arg(QString::number(count), year),
            QMessageBox::Ok | QMessageBox::Cancel,
            QMessageBox::Cancel);
    if (btn != QMessageBox::Ok) {
        return;
    }
    qDebug() << "History: deleting all unlocked playlists of" << year;
    m_playlistDao.deleteUnlockedPlaylists(std::move(ids));
}

void SetlogFeature::slotPlayingTrackChanged(TrackPointer currentPlayingTrack) {
    if (!currentPlayingTrack) {
        return;
    }
    // TangoQ logs the tracks it starts itself (slotTangoTrackStarted), so the
    // stock "loudest deck" rule, which also logs tracks played by hand and
    // drops a track repeated within a few plays, stays out of it.
    if (isTangoHistory()) {
        return;
    }

    TrackId currentPlayingTrackId(currentPlayingTrack->getId());
    bool track_played_recently = false;
    if (currentPlayingTrackId.isValid()) {
        // Remove the track from the recent tracks list if it's present and put
        // at the front of the list.
        const auto it = std::find(
                m_recentTracks.cbegin(),
                m_recentTracks.cend(),
                currentPlayingTrackId);
        if (it == m_recentTracks.cend()) {
            track_played_recently = false;
        } else {
            track_played_recently = true;
            constErase(&m_recentTracks, it);
        }
        m_recentTracks.push_front(currentPlayingTrackId);

        // Keep a window of 6 tracks (inspired by 2 decks, 4 samplers)
        const unsigned int recentTrackWindow = m_pConfig->getValue(
                kHistoryTrackDuplicateDistanceConfigKey,
                kHistoryTrackDuplicateDistanceDefault);
        while (m_recentTracks.size() > recentTrackWindow) {
            m_recentTracks.pop_back();
        }
    }

    // If the track was recently played, don't increment the playcount or
    // add it to the history.
    if (track_played_recently) {
        return;
    }

    // If the track is not present in the recent tracks list, mark it
    // played and update its playcount.
    logPlayedTrack(currentPlayingTrack);
}

void SetlogFeature::logPlayedTrack(const TrackPointer& pTrack) {
    pTrack->updatePlayCounter();

    // We can only add tracks that are Mixxx library tracks, not external
    // sources.
    const TrackId currentPlayingTrackId = pTrack->getId();
    if (!currentPlayingTrackId.isValid()) {
        return;
    }

    if (m_pPlaylistTableModel->getPlaylist() == m_currentPlaylistId) {
        // View needs a refresh

        bool hasActiveView = false;
        if (m_pLibraryWidget) {
            WTrackTableView* view = dynamic_cast<WTrackTableView*>(
                    m_pLibraryWidget->getActiveView());
            if (view != nullptr) {
                // We have a active view on the history. The user may have some
                // important active selection. For example putting track into crates
                // while the song changes through autodj. The selection is then lost
                // and dataloss occurs
                hasActiveView = true;
                const QList<TrackId> trackIds = view->getSelectedTrackIds();
                m_pPlaylistTableModel->appendTrack(currentPlayingTrackId);
                view->setSelectedTracks(trackIds);
            }
        }

        if (!hasActiveView) {
            m_pPlaylistTableModel->appendTrack(currentPlayingTrackId);
        }
    } else {
        // TODO(XXX): Care whether the append succeeded.
        m_playlistDao.appendTrackToPlaylist(
                currentPlayingTrackId, m_currentPlaylistId);
    }
}

bool SetlogFeature::isTangoHistory() const {
    return ControlObject::get(ConfigKey(QStringLiteral("[AutoDJ]"),
                   QStringLiteral("keep_queue"))) > 0.0;
}

// static
bool SetlogFeature::keepEveryHistorySession(const UserSettingsPointer& pConfig) {
    if (pConfig->getValue(kHistoryMinTracksToKeepConfigKey,
                kHistoryMinTracksToKeepDefault) <= 1) {
        return false;
    }
    pConfig->setValue(kHistoryMinTracksToKeepConfigKey, 1);
    return true;
}

namespace {

// The session the DJ last ended on purpose, as "<id> <date_created>": ids are
// reused, so the id alone could match a later session.
const QString kEndedSessionKey = QStringLiteral("tangoq.history.ended_session");
constexpr qint64 kContinueWithinSecs = 60 * 60;

} // namespace

// static
QString SetlogFeature::sessionKey(const QSqlDatabase& database, int playlistId) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT date_created FROM Playlists WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"), playlistId);
    if (!query.exec() || !query.next()) {
        return QString();
    }
    return QStringLiteral("%1 %2").arg(QString::number(playlistId),
            query.value(0).toString());
}

// static
int SetlogFeature::tangoSessionToContinue(
        const QSqlDatabase& database, const QDateTime& nowUtc) {
    // The History session with the most recent play. Play times are UTC.
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT Playlists.id, Playlists.locked, "
            "MAX(PlaylistTracks.pl_datetime_added) AS last_play "
            "FROM Playlists JOIN PlaylistTracks "
            "ON PlaylistTracks.playlist_id = Playlists.id "
            "WHERE Playlists.hidden = :hidden "
            "GROUP BY Playlists.id ORDER BY last_play DESC LIMIT 1"));
    query.bindValue(QStringLiteral(":hidden"), static_cast<int>(PlaylistDAO::PLHT_SET_LOG));
    if (!query.exec() || !query.next()) {
        return kInvalidPlaylistId;
    }
    const int playlistId = query.value(0).toInt();
    if (query.value(1).toBool()) {
        return kInvalidPlaylistId;
    }
    const QDateTime parsed = QDateTime::fromString(
            query.value(2).toString(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!parsed.isValid()) {
        return kInvalidPlaylistId;
    }
    const QDateTime lastPlay(parsed.date(), parsed.time(), QTimeZone::utc());
    const qint64 secs = lastPlay.secsTo(nowUtc);
    if (secs < 0 || secs >= kContinueWithinSecs) {
        return kInvalidPlaylistId;
    }
    const QString ended = SettingsDAO(database).getValue(kEndedSessionKey);
    if (!ended.isEmpty() && ended == sessionKey(database, playlistId)) {
        return kInvalidPlaylistId;
    }
    return playlistId;
}

// static
int SetlogFeature::tangoSessionShownAsCurrent(const QSqlDatabase& database,
        int openPlaylistId,
        const QDateTime& nowUtc) {
    if (openPlaylistId != kInvalidPlaylistId) {
        return openPlaylistId;
    }
    return tangoSessionToContinue(database, nowUtc);
}

// static
void SetlogFeature::markTangoSessionEnded(const QSqlDatabase& database, int playlistId) {
    if (playlistId == kInvalidPlaylistId) {
        return;
    }
    const QString key = sessionKey(database, playlistId);
    if (!key.isEmpty()) {
        SettingsDAO(database).setValue(kEndedSessionKey, key);
    }
}

// static
void SetlogFeature::tangoSessionJoined(const QSqlDatabase& database, int playlistId) {
    SettingsDAO settings(database);
    const QString ended = settings.getValue(kEndedSessionKey);
    if (!ended.isEmpty() && ended == sessionKey(database, playlistId)) {
        settings.setValue(kEndedSessionKey, QString());
    }
}

// static
int SetlogFeature::createTangoSessionPlaylist(
        PlaylistDAO* pPlaylistDao, const QDateTime& startTime) {
    // Named after the minute the set started, e.g. "2026-09-26 15:16". A
    // second session in the same minute gets a number, as stock history does.
    const QString baseName = startTime.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    QString name = baseName;
    int i = 1;
    while (pPlaylistDao->getPlaylistIdFromName(name) != kInvalidPlaylistId) {
        name = QStringLiteral("%1 #%2").arg(baseName, QString::number(++i));
    }
    return pPlaylistDao->createPlaylist(name, PlaylistDAO::PLHT_SET_LOG);
}

int SetlogFeature::openTangoSession() {
    if (!isTangoHistory()) {
        return kInvalidPlaylistId;
    }
    // One session per night: it opens with the first track TangoQ plays and
    // stays open through stops and pause marks until the queue is reset.
    // After a restart in the middle of a milonga, the night's session goes on.
    if (m_currentPlaylistId == kInvalidPlaylistId) {
        int playlistId = tangoSessionToContinue(
                m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                QDateTime::currentDateTimeUtc());
        if (playlistId == kInvalidPlaylistId) {
            playlistId = createTangoSessionPlaylist(
                    &m_playlistDao, QDateTime::currentDateTime());
        }
        if (playlistId == kInvalidPlaylistId) {
            qWarning() << "Could not create the TangoQ history session";
            return kInvalidPlaylistId;
        }
        m_currentPlaylistId = playlistId;
        m_playlistDao.setCurrentHistoryPlaylistId(m_currentPlaylistId);
        // Refresh after setting the id, so the new session is decorated as
        // current (see slotGetNewPlaylist()).
        slotPlaylistTableChanged(m_currentPlaylistId);
    }
    return m_currentPlaylistId;
}

void SetlogFeature::slotTangoTrackStarted(const TangoPlay& play) {
    const TrackPointer& pTrack = play.track;
    if (!pTrack || m_currentPlaylistId == kInvalidPlaylistId) {
        return;
    }
    logPlayedTrack(pTrack);
    // Save how it was played next to its row, so the history keeps its role
    // and tanda even after the marks or tandas change.
    if (pTrack->getId().isValid()) {
        tangoplay::save(m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                m_currentPlaylistId,
                play);
        // The row may already be on screen: show how it was played.
        if (m_pPlaylistTableModel->getPlaylist() == m_currentPlaylistId) {
            m_pPlaylistTableModel->reloadTangoPlays();
            refreshShownTandas();
        }
    }
}

QAbstractItemModel* SetlogFeature::modelForSession(int playlistId) {
    m_showingTandas = false;
    if (!isTangoHistory() || playlistId == m_yearNodeId) {
        return m_pPlaylistTableModel;
    }
    QVector<TandaSpan> spans = playedtandas::historySpans(
            m_pLibrary->trackCollectionManager()->internalCollection()->database(),
            playlistId);
    if (spans.isEmpty()) {
        return m_pPlaylistTableModel;
    }
    // Tandas only make sense in the order the tracks were played.
    m_pPlaylistTableModel->sort(m_pPlaylistTableModel->fieldIndex(
                                        ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION),
            Qt::AscendingOrder);
    m_pHistoryTandaState->showSpans(
            m_playlistDao.getTrackIdsInPlaylistOrder(playlistId), std::move(spans));
    m_showingTandas = true;
    return m_pHistoryTandaModel;
}

void SetlogFeature::refreshShownTandas() {
    // Only while the session is shown with its tandas: switching the view
    // here would pull the DJ away from what they are looking at.
    if (!m_showingTandas) {
        return;
    }
    const int playlistId = m_pPlaylistTableModel->getPlaylist();
    m_pHistoryTandaState->showSpans(m_playlistDao.getTrackIdsInPlaylistOrder(playlistId),
            playedtandas::historySpans(
                    m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                    playlistId));
}

void SetlogFeature::slotTangoSetReset() {
    if (isTangoHistory()) {
        markTangoSessionEnded(
                m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                m_currentPlaylistId);
        closeTangoSession();
    }
}

int SetlogFeature::sessionShownAsCurrent() const {
    if (!isTangoHistory()) {
        return m_currentPlaylistId;
    }
    if (m_currentPlaylistId != kInvalidPlaylistId) {
        return m_currentPlaylistId;
    }
    // The sidebar asks once per session while it redraws, so look it up at
    // most once a second.
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - m_shownAsCurrentCheckedMs > 1000) {
        m_shownAsCurrentCheckedMs = nowMs;
        m_shownAsCurrentId = tangoSessionShownAsCurrent(
                m_pLibrary->trackCollectionManager()->internalCollection()->database(),
                kInvalidPlaylistId,
                QDateTime::currentDateTimeUtc());
    }
    return m_shownAsCurrentId;
}

void SetlogFeature::closeTangoSession() {
    const int closedPlaylistId = m_currentPlaylistId;
    if (closedPlaylistId == kInvalidPlaylistId) {
        return;
    }
    m_currentPlaylistId = kInvalidPlaylistId;
    m_playlistDao.setCurrentHistoryPlaylistId(kInvalidPlaylistId);
    // Redraw the closed session, which is no longer marked as current.
    updateChildModel(QSet<int>{closedPlaylistId});
}

void SetlogFeature::slotPlaylistTableChanged(int playlistId) {
    // qDebug() << "SetlogFeature::slotPlaylistTableChanged() id:" << playlistId;
    PlaylistDAO::HiddenType type = m_playlistDao.getHiddenType(playlistId);
    if (type != PlaylistDAO::PLHT_SET_LOG &&
            type != PlaylistDAO::PLHT_UNKNOWN) { // deleted Playlist
        return;
    }

    // save currently selected History sidebar item (if any)
    int selectedYearIndexRow = -1;
    int selectedPlaylistId = kInvalidPlaylistId;
    bool rootWasSelected = false;
    if (isChildIndexSelectedInSidebar(m_lastClickedIndex)) {
        // a child index was selected (actual playlist or YEAR item)
        int lastClickedPlaylistId = playlistIdFromIndex(m_lastClickedIndex);
        if (lastClickedPlaylistId == m_yearNodeId) {
            // a YEAR item was selected
            selectedYearIndexRow = m_lastClickedIndex.row();
        } else if (playlistId == lastClickedPlaylistId &&
                type == PlaylistDAO::PLHT_UNKNOWN) {
            // selected playlist was deleted, find a sibling.
            // prev/next works here because history playlists are always
            // sorted by date of creation.
            selectedPlaylistId = m_playlistDao.getPreviousPlaylist(
                    lastClickedPlaylistId,
                    PlaylistDAO::PLHT_SET_LOG);
            if (selectedPlaylistId == kInvalidPlaylistId) {
                // no previous playlist, try to get the next playlist
                selectedPlaylistId = m_playlistDao.getNextPlaylist(
                        lastClickedPlaylistId,
                        PlaylistDAO::PLHT_SET_LOG);
            }
        } else {
            selectedPlaylistId = lastClickedPlaylistId;
        }
    } else {
        rootWasSelected = m_pSidebarWidget &&
                m_pSidebarWidget->isFeatureRootIndexSelected(this);
    }

    QModelIndex newIndex = constructChildModel(selectedPlaylistId);

    // restore selection
    if (selectedYearIndexRow != -1) {
        // if row is valid this means newIndex is invalid anyway
        newIndex = m_pSidebarModel->index(selectedYearIndexRow, 0);
        if (!newIndex.isValid()) {
            // seems like we deleted the oldest (bottom) YEAR node while it was
            // selected. Try to pick the row above
            newIndex = m_pSidebarModel->index(selectedYearIndexRow - 1, 0);
        }
    }
    if (newIndex.isValid()) {
        emit featureSelect(this, newIndex);
        activateChild(newIndex);
    } else if (rootWasSelected) {
        // calling featureSelect with invalid index will select the root item
        emit featureSelect(this, newIndex);
        activate(); // to reload the new current playlist
    }
}

void SetlogFeature::slotPlaylistContentOrLockChanged(const QSet<int>& playlistIds) {
    // qDebug() << "SetlogFeature::slotPlaylistContentOrLockChanged() for"
    //          << playlistIds.count() << "playlist(s)";
    QSet<int> idsToBeUpdated;
    for (const auto playlistId : std::as_const(playlistIds)) {
        if (m_playlistDao.getHiddenType(playlistId) == PlaylistDAO::PLHT_SET_LOG) {
            idsToBeUpdated.insert(playlistId);
        }
    }
    updateChildModel(idsToBeUpdated);
}

void SetlogFeature::slotPlaylistTableRenamed(int playlistId, const QString& newName) {
    Q_UNUSED(newName);
    // qDebug() << "SetlogFeature::slotPlaylistTableRenamed() Id:" << playlistId;
    if (m_playlistDao.getHiddenType(playlistId) == PlaylistDAO::PLHT_SET_LOG) {
        updateChildModel(QSet<int>{playlistId});
    }
}

void SetlogFeature::activate() {
    // The root item was clicked, so activate the current playlist.
    m_lastClickedIndex = m_pSidebarModel->getRootIndex();
    m_lastRightClickedIndex = QModelIndex();
    if (m_currentPlaylistId == kInvalidPlaylistId) {
        // No TangoQ session is open yet: show the most recent one instead.
        int latestId = kInvalidPlaylistId;
        const QList<QPair<int, QString>> sessions =
                m_playlistDao.getPlaylists(PlaylistDAO::PLHT_SET_LOG);
        for (const QPair<int, QString>& session : sessions) {
            latestId = std::max(latestId, session.first);
        }
        activatePlaylist(latestId);
        return;
    }
    activatePlaylist(m_currentPlaylistId);
}

void SetlogFeature::activateChild(const QModelIndex& index) {
    // qDebug() << "SetlogFeature::activateChild()" << index;
    int playlistId = playlistIdFromIndex(index);
    if (playlistId == kInvalidPlaylistId) {
        // may happen during initialization
        return;
    }
    m_lastClickedIndex = index;
    m_lastRightClickedIndex = QModelIndex();
    emit saveModelState();
    m_pPlaylistTableModel->selectPlaylist(playlistId);
    emit showTrackModel(modelForSession(playlistId));
    if (playlistId == m_yearNodeId) {
        // Disable search and cover art for YEAR items
        emit disableSearch();
        emit enableCoverArtDisplay(false);
    } else {
        emit enableCoverArtDisplay(true);
    }
}

void SetlogFeature::activatePlaylist(int playlistId) {
    // qDebug() << "SetlogFeature::activatePlaylist()" << playlistId;
    if (playlistId == kInvalidPlaylistId) {
        return;
    }
    QModelIndex index = indexFromPlaylistId(playlistId);
    VERIFY_OR_DEBUG_ASSERT(index.isValid()) {
        return;
    }
    emit saveModelState();
    m_pPlaylistTableModel->selectPlaylist(playlistId);
    emit showTrackModel(modelForSession(playlistId));
    // Update sidebar selection only if this is a child, incl. current playlist
    // and YEAR nodes.
    // indexFromPlaylistId() can't be used because, in case the root item was
    // selected, that would switch to the 'current' child.
    if (m_lastClickedIndex != m_pSidebarModel->getRootIndex()) {
        m_lastClickedIndex = index;
        m_lastRightClickedIndex = QModelIndex();
        emit featureSelect(this, index);

        if (playlistId == m_yearNodeId) {
            // Disable search and cover art for YEAR items
            emit disableSearch();
            emit enableCoverArtDisplay(false);
            return;
        }
    }
    emit enableCoverArtDisplay(true);
}

QString SetlogFeature::getRootViewHtml() const {
    // Instead of the help text, the history shows the current playlist
    return QString();
}
