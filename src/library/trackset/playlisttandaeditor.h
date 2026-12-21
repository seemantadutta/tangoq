// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QObject>
#include <QSet>
#include <QSqlDatabase>
#include <memory>

#include "library/autodj/tandaeditor.h"

class PlaylistDAO;

/// The tandas of the playlist being shown. They are kept in the database with
/// the playlist (tangoq_list_tanda), like the queue's, and edited with the
/// same menus. Unlike the queue, any tanda may move: nothing here is playing.
class PlaylistTandaEditor : public QObject, public TandaEditor {
    Q_OBJECT
  public:
    PlaylistTandaEditor(PlaylistDAO& playlistDao,
            const QSqlDatabase& database,
            QObject* pParent = nullptr);
    ~PlaylistTandaEditor() override;

    /// Loads this playlist's tandas, checked against its tracks.
    void showPlaylist(int playlistId);
    int playlistId() const {
        return m_playlistId;
    }
    /// Adds the tandas at the bottom of any playlist: through this editor
    /// when it is the one shown, so the view follows, else directly.
    QVector<QUuid> addTandasTo(int playlistId,
            const QVector<TandaCopy>& tandas,
            QString* pError = nullptr);

    // TandaEditor
    TandaQueueState* tandaState() const override {
        return m_pState.get();
    }
    QUuid makeTanda(const QVector<int>& oneBasedPositions,
            TandaType type,
            QString* pError = nullptr) override;
    bool ungroupTanda(const QUuid& id) override;
    bool changeTandaType(const QUuid& id, TandaType type) override;
    bool moveTanda(const QUuid& id,
            int newAnchorPosition,
            QString* pError = nullptr) override;

  protected:
    bool insertTracks(const QVector<TrackId>& tracks,
            int oneBasedPosition,
            QString* pError) override;

  private:
    void reconcile(const QSet<int>& playlistIds);
    bool refuseIfLocked(QString* pError) const;

    PlaylistDAO& m_playlistDao;
    const QSqlDatabase m_database;
    int m_playlistId{-1};
    std::unique_ptr<TandaQueueState> m_pState;
    bool m_moveInProgress{false};
};
