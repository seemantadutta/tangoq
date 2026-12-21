#pragma once

#include "library/autodj/tangoplay.h"
#include "library/trackset/tracksettablemodel.h"
#include "util/duration.h"

class TandaQueueState;

class PlaylistTableModel final : public TrackSetTableModel {
    Q_OBJECT

  public:
    PlaylistTableModel(QObject* parent,
            TrackCollectionManager* pTrackCollectionManager,
            const char* settingsNamespace,
            bool keepHiddenTracks = false);
    ~PlaylistTableModel() final = default;

    void search(const QString& searchText) override;
    QString searchForPlaylist(int playlistId) const;
    void selectPlaylist(int playlistId = -1 /* kInvalidPlaylistId */);
    int getPlaylist() const {
        return m_iPlaylistId;
    }

    bool appendTrack(TrackId trackId);
    void setTandaQueueState(TandaQueueState* pState) {
        m_pTandaQueueState = pState;
    }
    void moveTrack(const QModelIndex& sourceIndex, const QModelIndex& destIndex) override;
    void removeTrack(const QModelIndex& index);
    void shuffleTracks(const QModelIndexList& shuffle, const QModelIndex& exclude);

    bool isColumnInternal(int column) final;
    bool isColumnHiddenByDefault(int column) final;
    QList<int> defaultColumnOrder() const final;
    /// This function should only be used by AUTODJ
    void removeTracks(const QModelIndexList& indices) final;
    /// Returns the number of successful additions.
    int addTracksWithTrackIds(const QModelIndex& index,
            const QList<TrackId>& trackIds,
            int* pOutInsertionPos) final;
    bool isLocked() final;

    /// Get the total duration of all tracks referenced by the given model indices
    mixxx::Duration getTotalDuration(const QModelIndexList& indices);
    const QList<int> getSelectedPositions(const QModelIndexList& indices) const override;

    Capabilities getCapabilities() const final;

    QString modelKey(bool noSearch) const override;

    /// History: re-reads how each row was played, e.g. after TangoQ saved the
    /// play for a row it just logged.
    void reloadTangoPlays();
    void restoreQueuePauses();
    /// History: the role this row was played with, if TangoQ saved its play.
    /// Public so the History tanda view can show it.
    std::optional<TangoPlayRole> playedTangoRole(const QModelIndex& index) const override;

    /// The PlaylistTracks row id, which a queue entry keeps through every edit.
    int stableRowId(int row) const override;
    int rowForStableRowId(int rowId) const override;

  private slots:
    void playlistsChanged(const QSet<int>& playlistIds);

  signals:
    void playlistSearchChanged(int playlistId);
    void firstTrackChanged();

  private:
    void initSortColumnMapping() override;
    void loadTangoPlays();

    int m_iPlaylistId;
    bool m_keepHiddenTracks;
    QHash<int, QString> m_searchTexts;
    // Non-owning; AutoDJFeature owns this and clears it after the processor.
    TandaQueueState* m_pTandaQueueState{nullptr};
    // History only: how each row was played, by 1-based position.
    bool m_isHistory{false};
    QHash<int, TangoPlay> m_tangoPlays;
};
