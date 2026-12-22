#pragma once

#include <QDateTime>
#include <QPointer>
#include <QSqlDatabase>
#include <memory>

#include "library/autodj/tangoplay.h"
#include "library/trackset/baseplaylistfeature.h"
#include "preferences/usersettings.h"

class Library;
class QAction;
class TandaQueueModel;
class TandaQueueState;

class SetlogFeature : public BasePlaylistFeature {
    Q_OBJECT

  public:
    SetlogFeature(Library* pLibrary,
            UserSettingsPointer pConfig);
    virtual ~SetlogFeature();

    QVariant title() override;

    void bindLibraryWidget(WLibrary* libraryWidget,
            KeyboardEventFilter* keyboard) override;
    void activatePlaylist(int playlistId) override;

    /// Creates a TangoQ history session named after its start time, e.g.
    /// "2026-09-26 15:16" (with " #2" if that name is taken). Returns its id,
    /// or kInvalidPlaylistId on failure.
    static int createTangoSessionPlaylist(
            PlaylistDAO* pPlaylistDao, const QDateTime& startTime);

    /// History is TangoQ's record of what was played, and TangoQ hides the
    /// preference that deletes short sessions. Lowers a higher value carried
    /// over from an old Mixxx profile to 1, so only empty sessions are
    /// deleted. Returns true if it changed the setting.
    static bool keepEveryHistorySession(const UserSettingsPointer& pConfig);

    /// The History session to continue when TangoQ starts playing after a
    /// restart, or kInvalidPlaylistId to start a new one. A session is
    /// continued if its last play was less than an hour before nowUtc, it is
    /// not locked, and it was not ended on purpose (see
    /// markTangoSessionEnded()). So a crash or a quit in the middle of a
    /// milonga does not split the night, whatever the time of day.
    static int tangoSessionToContinue(
            const QSqlDatabase& database, const QDateTime& nowUtc);

    /// The session the History sidebar shows as current: the open one, or
    /// before the first play after a restart, the one the next track would
    /// continue. kInvalidPlaylistId when there is none.
    static int tangoSessionShownAsCurrent(const QSqlDatabase& database,
            int openPlaylistId,
            const QDateTime& nowUtc);

    /// Records that the DJ ended this session on purpose ("Eject decks and
    /// reset", or "Finish current and start new"), so it is not continued.
    static void markTangoSessionEnded(const QSqlDatabase& database, int playlistId);

    /// Called after a later session was joined into this one. Joining undoes a
    /// split, so if this session was ended on purpose, it no longer is.
    static void tangoSessionJoined(const QSqlDatabase& database, int playlistId);

    static QString sessionKey(const QSqlDatabase& database, int playlistId);
    // Open or continue History even when the first play is already logged.
    int openTangoSession();

  signals:
    void tangoSessionEnded();

  public slots:
    void onRightClick(const QPoint& globalPos) override;
    void onRightClickChild(const QPoint& globalPos, const QModelIndex& index) override;
    void slotJoinWithPrevious();
    void slotMarkAllTracksPlayed();
    void slotLockAllChildPlaylists();
    void slotUnlockAllChildPlaylists();
    void slotDeletePlaylist() override;
    void slotGetNewPlaylist();
    void activate() override;
    void activateChild(const QModelIndex& index) override;
    // Log a play in the open session, and end the session on queue reset.
    void slotTangoTrackStarted(const TangoPlay& play);
    void slotTangoSetReset();

  protected:
    QModelIndex constructChildModel(int selectedId);
    void decorateChild(TreeItem* pChild, int playlistId) override;

  private slots:
    void slotPlayingTrackChanged(TrackPointer currentPlayingTrack);
    void slotPlaylistTableChanged(int playlistId) override;
    void slotPlaylistContentOrLockChanged(const QSet<int>& playlistIds) override;
    void slotPlaylistTableRenamed(int playlistId, const QString& newName) override;
    void slotDeleteAllUnlockedChildPlaylists();

  private:
    void deleteAllUnlockedPlaylistsWithFewerTracks();
    // Marks the track played, updates its play count and appends it to the
    // current session.
    void logPlayedTrack(const TrackPointer& pTrack);
    // TangoQ history replaces the stock logging rule; see slotTangoTrackStarted().
    bool isTangoHistory() const;
    /// See tangoSessionShownAsCurrent().
    int sessionShownAsCurrent() const;
    mutable int m_shownAsCurrentId{-1};
    mutable qint64 m_shownAsCurrentCheckedMs{0};
    void closeTangoSession();
    // The model to show for a History session: with its tandas, as they
    // were played, or the plain list when it has none.
    QAbstractItemModel* modelForSession(int playlistId);
    // Updates the shown tandas after a play was logged to the shown session.
    void refreshShownTandas();
    void lockOrUnlockAllChildPlaylists(bool lock);
    QString getRootViewHtml() const override;

    std::list<TrackId> m_recentTracks;
    QAction* m_pJoinWithPreviousAction;
    QAction* m_pMarkTracksPlayedAction;
    QAction* m_pStartNewPlaylist;
    QAction* m_pLockAllChildPlaylists;
    QAction* m_pUnlockAllChildPlaylists;
    QAction* m_pDeleteAllChildPlaylists;

    int m_currentPlaylistId;
    int m_yearNodeId;
    Library* m_pLibrary;
    UserSettingsPointer m_pConfig;
    // A History session with its tandas: read-only, over m_pPlaylistTableModel.
    std::unique_ptr<TandaQueueState> m_pHistoryTandaState;
    TandaQueueModel* m_pHistoryTandaModel;
    bool m_showingTandas;
};
