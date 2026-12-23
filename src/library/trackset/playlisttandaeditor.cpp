// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/trackset/playlisttandaeditor.h"

#include "library/autodj/tandaqueuestate.h"
#include "library/dao/playlistdao.h"
#include "moc_playlisttandaeditor.cpp"

PlaylistTandaEditor::PlaylistTandaEditor(PlaylistDAO& playlistDao,
        const QSqlDatabase& database,
        QObject* pParent)
        : QObject(pParent),
          m_playlistDao(playlistDao),
          m_database(database),
          // No settings file: a playlist's tandas live only in the database.
          m_pState(std::make_unique<TandaQueueState>(UserSettingsPointer())) {
    connect(&m_playlistDao,
            &PlaylistDAO::tracksAdded,
            this,
            &PlaylistTandaEditor::reconcile);
    connect(&m_playlistDao,
            &PlaylistDAO::tracksMoved,
            this,
            &PlaylistTandaEditor::reconcile);
    connect(&m_playlistDao,
            &PlaylistDAO::tracksRemoved,
            this,
            &PlaylistTandaEditor::reconcile);
}

PlaylistTandaEditor::~PlaylistTandaEditor() = default;

void PlaylistTandaEditor::showPlaylist(int playlistId) {
    m_playlistId = playlistId;
    m_pState->attachDatabase(m_database, playlistId);
    m_pState->restore(m_playlistDao.getTrackIdsInPlaylistOrder(playlistId));
}

void PlaylistTandaEditor::reconcile(const QSet<int>& playlistIds) {
    if (!m_moveInProgress && m_playlistId > 0 && playlistIds.contains(m_playlistId)) {
        m_pState->reconcileQueue(m_playlistDao.getTrackIdsInPlaylistOrder(m_playlistId));
    }
}

bool PlaylistTandaEditor::refuseIfLocked(QString* pError) const {
    if (!m_playlistDao.isPlaylistLocked(m_playlistId)) {
        return false;
    }
    if (pError) {
        *pError = tr("This playlist is locked. Unlock it to change its tandas.");
    }
    return true;
}

QUuid PlaylistTandaEditor::makeTanda(
        const QVector<int>& oneBasedPositions, TandaType type, QString* pError) {
    if (refuseIfLocked(pError)) {
        return {};
    }
    return TandaEditor::makeTanda(oneBasedPositions, type, pError);
}

bool PlaylistTandaEditor::ungroupTanda(const QUuid& id) {
    return !refuseIfLocked(nullptr) && TandaEditor::ungroupTanda(id);
}

bool PlaylistTandaEditor::changeTandaType(const QUuid& id, TandaType type) {
    return !refuseIfLocked(nullptr) && TandaEditor::changeTandaType(id, type);
}

bool PlaylistTandaEditor::moveTanda(
        const QUuid& id, int newAnchorPosition, QString* pError) {
    if (refuseIfLocked(pError)) {
        return false;
    }
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (!pSpan) {
        if (pError) {
            *pError = tr("That tanda is no longer in the playlist.");
        }
        return false;
    }
    const int oldAnchor = pSpan->anchorPosition;
    const int length = static_cast<int>(pSpan->members.size());
    const int size = static_cast<int>(m_pState->queueSnapshot().size());
    if (newAnchorPosition <= 0 || newAnchorPosition + length - 1 > size) {
        if (pError) {
            *pError = tr("The tanda cannot move beyond the playlist.");
        }
        return false;
    }
    if (newAnchorPosition == oldAnchor) {
        return true;
    }
    // Moving the block fires tracksMoved; the tanda is moved as a whole
    // below, so do not reconcile it as an ordinary edit in between.
    m_moveInProgress = true;
    const bool moved = m_playlistDao.moveTrackRange(
            m_playlistId, oldAnchor, oldAnchor + length - 1, newAnchorPosition);
    m_moveInProgress = false;
    if (!moved) {
        m_pState->reconcileQueue(m_playlistDao.getTrackIdsInPlaylistOrder(m_playlistId));
        if (pError) {
            *pError = tr("The tanda could not be moved.");
        }
        return false;
    }
    return m_pState->applyWholeTandaMove(id, newAnchorPosition);
}

bool PlaylistTandaEditor::insertTracks(
        const QVector<TrackId>& tracks, int oneBasedPosition, QString* pError) {
    if (refuseIfLocked(pError)) {
        return false;
    }
    const QList<TrackId> trackIds(tracks.cbegin(), tracks.cend());
    m_pState->expectInsertionAt(oneBasedPosition);
    const int added = m_playlistDao.insertTracksIntoPlaylist(
            trackIds, m_playlistId, oneBasedPosition);
    m_pState->reconcileQueue(m_playlistDao.getTrackIdsInPlaylistOrder(m_playlistId));
    if (added != trackIds.size()) {
        if (pError) {
            *pError = tr("The tanda could not be added to the playlist.");
        }
        return false;
    }
    return true;
}

QVector<QUuid> PlaylistTandaEditor::addTandasTo(
        int playlistId, const QVector<TandaCopy>& tandas, QString* pError) {
    if (playlistId == m_playlistId) {
        return addTandas(tandas, 0, pError);
    }
    PlaylistTandaEditor other(m_playlistDao, m_database);
    other.showPlaylist(playlistId);
    return other.addTandas(tandas, 0, pError);
}
