// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/tangoplay.h"

#include <gtest/gtest.h>

#include <QColor>
#include <QPointer>
#include <QSqlQuery>

#include "control/controlobject.h"
#include "control/controlpotmeter.h"
#include "library/autodj/cortinaregistry.h"
#include "library/autodj/performanceregistry.h"
#include "library/autodj/playedtandas.h"
#include "library/autodj/queueresume.h"
#include "library/autodj/tandaqueuemodel.h"
#include "library/autodj/tandaqueuestate.h"
#include "library/dao/playlistdao.h"
#include "library/playlisttablemodel.h"
#include "library/trackset/setlogfeature.h"
#include "mixer/playerinfo.h"
#include "test/librarytest.h"
#include "track/track.h"
#include "widget/recoverytoast.h"

TEST(RecoveryToastTest, RisesFromBottomAndDismissesWithoutInput) {
    QWidget window;
    window.resize(900, 600);
    QPointer<RecoveryToast> toast = new RecoveryToast(&window, QStringLiteral("Recovered"), 100);
    const int start = toast->y();
    EXPECT_GE(start, window.height());
    EXPECT_TRUE(toast->testAttribute(Qt::WA_TransparentForMouseEvents));
    EXPECT_EQ(Qt::NoFocus, toast->focusPolicy());
    auto* sequence = toast->findChild<QSequentialAnimationGroup*>();
    ASSERT_TRUE(sequence);
    sequence->setCurrentTime(280);
    ASSERT_TRUE(toast);
    EXPECT_LT(toast->y(), start);
    EXPECT_GT(toast->y(), window.height() / 2);
    sequence->setCurrentTime(sequence->duration());
    QCoreApplication::sendPostedEvents(toast, QEvent::DeferredDelete);
    EXPECT_FALSE(toast);
}

// Each play TangoQ logs to history is saved as it happened: its role, LIVE,
// and its tanda. The history then shows it that way even after the marks or
// the tandas change.

namespace {

const QString kFirstTrack = QStringLiteral("id3-test-data/cover-test-png.mp3");
const QString kSecondTrack = QStringLiteral("id3-test-data/cover-test-jpg.mp3");
const QString kMasterGroup = QStringLiteral("[Master]");
const QString kAppGroup = QStringLiteral("[App]");

} // namespace

class TangoPlayTest : public LibraryTest {
  protected:
    // The history view test builds a PlaylistTableModel, which needs PlayerInfo
    // and the controls its timer polls. Without them a Debug build trips a
    // DEBUG_ASSERT (a ctest INTERRUPT in the coverage job). See
    // TandaQueueDaoTest for the full explanation.
    TangoPlayTest()
            : m_crossfader(ConfigKey(kMasterGroup, QStringLiteral("crossfader")),
                      -1.0,
                      1.0),
              m_numDecks(ConfigKey(kAppGroup, QStringLiteral("num_decks"))),
              m_numSamplers(ConfigKey(kAppGroup, QStringLiteral("num_samplers"))),
              m_numPreviewDecks(
                      ConfigKey(kAppGroup, QStringLiteral("num_preview_decks"))) {
        m_numDecks.set(0.0);
        PlayerInfo::create();
    }
    ~TangoPlayTest() override {
        PlayerInfo::destroy();
    }

    void TearDown() override {
        // The registries are process-wide singletons: leave them as found.
        for (const TrackPointer& pTrack : {m_pFirst, m_pSecond}) {
            if (pTrack) {
                CortinaRegistry::instance().unmark(pTrack->getId());
                PerformanceRegistry::instance().unmarkTrack(pTrack->getId());
            }
        }
    }

    void SetUp() override {
        m_pFirst = getOrAddTrackByLocation(getTestDir().filePath(kFirstTrack));
        m_pSecond = getOrAddTrackByLocation(getTestDir().filePath(kSecondTrack));
        ASSERT_TRUE(m_pFirst && m_pSecond);
    }

    PlaylistDAO& playlistDao() {
        return internalCollection()->getPlaylistDAO();
    }

    QSqlDatabase database() const {
        return internalCollection()->database();
    }

    int newSession(const QDateTime& start) {
        return SetlogFeature::createTangoSessionPlaylist(&playlistDao(), start);
    }

    // Logs a play the way history does: append the row, then save the play.
    void logPlay(int playlistId, const TangoPlay& play) {
        ASSERT_TRUE(playlistDao().appendTrackToPlaylist(play.track->getId(), playlistId));
        ASSERT_TRUE(tangoplay::save(database(), playlistId, play));
    }

    ControlPotmeter m_crossfader;
    ControlObject m_numDecks;
    ControlObject m_numSamplers;
    ControlObject m_numPreviewDecks;
    TrackPointer m_pFirst;
    TrackPointer m_pSecond;
};

TEST_F(TangoPlayTest, DescribesTheRoleFromTheCurrentMarks) {
    EXPECT_EQ(TangoPlayRole::Regular,
            tangoplay::describe(m_pFirst, 1, nullptr, false).role);

    CortinaRegistry::instance().mark(m_pFirst->getId());
    EXPECT_EQ(TangoPlayRole::Cortina,
            tangoplay::describe(m_pFirst, 1, nullptr, false).role);

    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), queue));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pSecond->getId(), queue));
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
    model.selectPlaylist(queue);
    model.select();
    model.togglePerformanceRows({1});
    const TangoPlay play = tangoplay::describe(m_pSecond, 2, nullptr, true);
    EXPECT_EQ(TangoPlayRole::Performance, play.role);
    EXPECT_TRUE(play.live);
    EXPECT_FALSE(play.inTanda());
}

TEST_F(TangoPlayTest, DescribesTheTandaTheTrackIsPartOf) {
    // Queue: a cortina, then a named three-track vals tanda.
    const TrackId cortina(QVariant(90));
    const TrackId a(QVariant(91));
    const TrackId b(QVariant(92));
    const TrackId c(QVariant(93));
    TandaQueueState state(config());
    state.restore({cortina, a, b, c});
    const QUuid tandaId = state.classify({2, 3, 4}, TandaType::Vals);
    ASSERT_FALSE(tandaId.isNull());
    ASSERT_TRUE(state.setName(tandaId, QStringLiteral("Biagi valses")));

    const TangoPlay second = tangoplay::describe(m_pFirst, 3, &state, false);
    EXPECT_EQ(tandaId, second.tandaId);
    EXPECT_EQ(static_cast<int>(TandaType::Vals), second.tandaType);
    EXPECT_EQ(QStringLiteral("Biagi valses"), second.tandaName);
    EXPECT_EQ(2, second.tandaPosition);
    EXPECT_EQ(3, second.tandaSize);

    EXPECT_FALSE(tangoplay::describe(m_pFirst, 1, &state, false).inTanda());
}

TEST_F(TangoPlayTest, TheHistoryKeepsThePlayAsItHappened) {
    const int session = newSession(QDateTime(QDate(2026, 9, 27), QTime(21, 0)));
    ASSERT_NE(kInvalidPlaylistId, session);

    TangoPlay tanda;
    tanda.track = m_pFirst;
    tanda.live = true;
    tanda.tandaId = QUuid::createUuid();
    tanda.tandaType = static_cast<int>(TandaType::Tango);
    tanda.tandaName = QStringLiteral("Di Sarli");
    tanda.tandaPosition = 1;
    tanda.tandaSize = 4;
    logPlay(session, tanda);
    TangoPlay cortina;
    cortina.track = m_pSecond;
    cortina.role = TangoPlayRole::Cortina;
    logPlay(session, cortina);

    // Unmarking or regrouping later does not rewrite what was played.
    const QHash<int, TangoPlay> plays = tangoplay::load(database(), session);
    ASSERT_EQ(2, plays.size());
    EXPECT_EQ(TangoPlayRole::Regular, plays.value(1).role);
    EXPECT_TRUE(plays.value(1).live);
    EXPECT_EQ(tanda.tandaId, plays.value(1).tandaId);
    EXPECT_EQ(QStringLiteral("Di Sarli"), plays.value(1).tandaName);
    EXPECT_EQ(1, plays.value(1).tandaPosition);
    EXPECT_EQ(4, plays.value(1).tandaSize);
    EXPECT_EQ(TangoPlayRole::Cortina, plays.value(2).role);
    EXPECT_FALSE(plays.value(2).live);
    EXPECT_FALSE(plays.value(2).inTanda());
}

TEST_F(TangoPlayTest, EachPlayJoinsItsPlayedTanda) {
    // The same queue tanda, rehearsed and then played at the gig: each
    // session gets its own played tanda, and a cortina does not split one.
    const QUuid tandaId = QUuid::createUuid();
    auto inTanda = [&](const TrackPointer& pTrack) {
        TangoPlay play;
        play.track = pTrack;
        play.tandaId = tandaId;
        play.tandaType = static_cast<int>(TandaType::Tango);
        play.tandaName = QStringLiteral("Di Sarli");
        return play;
    };
    const int rehearsal = newSession(QDateTime(QDate(2026, 10, 9), QTime(18, 0)));
    const int gig = newSession(QDateTime(QDate(2026, 10, 10), QTime(21, 0)));
    logPlay(rehearsal, inTanda(m_pFirst));
    logPlay(gig, inTanda(m_pFirst));
    TangoPlay cortina;
    cortina.track = m_pSecond;
    cortina.role = TangoPlayRole::Cortina;
    logPlay(gig, cortina);
    logPlay(gig, inTanda(m_pSecond));

    auto count = [this](const QString& sql) {
        QSqlQuery query(database());
        return query.exec(sql) && query.next() ? query.value(0).toInt() : -1;
    };
    EXPECT_EQ(0,
            count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play WHERE "
                                 "tanda_id IS NOT NULL AND played_tanda_id IS NULL")));
    EXPECT_EQ(1,
            count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda "
                                 "WHERE playlist_id = %1")
                            .arg(rehearsal)));
    EXPECT_EQ(1,
            count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda "
                                 "WHERE playlist_id = %1")
                            .arg(gig)));
    EXPECT_EQ(2,
            count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play JOIN "
                                 "tangoq_played_tanda ON tangoq_played_tanda.id = "
                                 "tangoq_play.played_tanda_id WHERE "
                                 "tangoq_played_tanda.playlist_id = %1")
                            .arg(gig)));
}

TEST_F(TangoPlayTest, DeletingSessionsTakesTheirPlaysAlong) {
    // Session ids are reused, so plays left behind by a deleted session
    // would show up in the next one.
    TangoPlay play;
    play.track = m_pFirst;
    play.tandaId = QUuid::createUuid();
    play.tandaType = static_cast<int>(TandaType::Tango);
    const int first = newSession(QDateTime(QDate(2026, 10, 1), QTime(21, 0)));
    const int second = newSession(QDateTime(QDate(2026, 10, 2), QTime(21, 0)));
    const int third = newSession(QDateTime(QDate(2026, 10, 3), QTime(21, 0)));
    logPlay(first, play);
    logPlay(second, play);
    logPlay(third, play);
    auto count = [this](const QString& sql) {
        QSqlQuery query(database());
        return query.exec(sql) && query.next() ? query.value(0).toInt() : -1;
    };
    ASSERT_EQ(3, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));

    playlistDao().deletePlaylist(first);
    EXPECT_EQ(2, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play")));
    EXPECT_EQ(2, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));

    // Several at once, as "Delete all" on a year does.
    EXPECT_TRUE(playlistDao().deletePlaylists(
            {QString::number(second), QString::number(third)}));
    EXPECT_EQ(0, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play")));
    EXPECT_EQ(0, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
}

TEST_F(TangoPlayTest, PurgingATrackTakesItsPlaysAlong) {
    const int session = newSession(QDateTime(QDate(2026, 10, 1), QTime(21, 0)));
    TangoPlay first;
    first.track = m_pFirst;
    first.tandaId = QUuid::createUuid();
    first.tandaType = static_cast<int>(TandaType::Tango);
    logPlay(session, first);
    TangoPlay second;
    second.track = m_pSecond;
    second.role = TangoPlayRole::Cortina;
    logPlay(session, second);

    playlistDao().removeTracksFromPlaylists({m_pFirst->getId()}, /*purged*/ true);

    QSqlQuery query(database());
    ASSERT_TRUE(query.exec(QStringLiteral(
            "SELECT COUNT(*), (SELECT COUNT(*) FROM tangoq_played_tanda) "
            "FROM tangoq_play")));
    ASSERT_TRUE(query.next());
    EXPECT_EQ(1, query.value(0).toInt()); // the cortina
    EXPECT_EQ(0, query.value(1).toInt());
}

TEST_F(TangoPlayTest, JoiningSessionsKeepsTheirPlays) {
    // "Join with previous" copies the rows to the older session, at new
    // positions. Each play must still find its row.
    const int earlier = newSession(QDateTime(QDate(2026, 9, 27), QTime(20, 0)));
    const int later = newSession(QDateTime(QDate(2026, 9, 27), QTime(22, 0)));
    TangoPlay first;
    first.track = m_pFirst;
    logPlay(earlier, first);
    TangoPlay performance;
    performance.track = m_pSecond;
    performance.role = TangoPlayRole::Performance;
    logPlay(later, performance);

    ASSERT_TRUE(playlistDao().copyPlaylistTracks(later, earlier));

    const QHash<int, TangoPlay> plays = tangoplay::load(database(), earlier);
    ASSERT_EQ(2, plays.size());
    EXPECT_EQ(TangoPlayRole::Regular, plays.value(1).role);
    EXPECT_EQ(TangoPlayRole::Performance, plays.value(2).role);
}

TEST_F(TangoPlayTest, OlderHistoryHasNoSavedPlays) {
    // Rows logged before TangoQ saved plays simply have none.
    const int session = newSession(QDateTime(QDate(2026, 9, 20), QTime(21, 0)));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), session));

    EXPECT_TRUE(tangoplay::load(database(), session).isEmpty());
}

TEST_F(TangoPlayTest, HistoryIsReadOnly) {
    // History is the record of what was played: no removing, reordering or
    // dropping tracks. A regular playlist keeps them.
    const int session = newSession(QDateTime(QDate(2026, 10, 1), QTime(21, 0)));
    const int playlist = playlistDao().createPlaylist(QStringLiteral("Tandas"));
    ASSERT_NE(kInvalidPlaylistId, playlist);
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.setlog", true);

    model.selectPlaylist(session);
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::RemovePlaylist));
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::Reorder));
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::ReceiveDrops));
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::LoadToDeck));

    model.selectPlaylist(playlist);
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::RemovePlaylist));
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::Reorder));
}

TEST_F(TangoPlayTest, HistoryShowsItsTandasReadOnly) {
    // A tanda of one track, then a cortina. The cortina mark is gone since,
    // but History shows the track as it was played.
    const int session = newSession(QDateTime(QDate(2026, 10, 10), QTime(21, 0)));
    TangoPlay tanda;
    tanda.track = m_pFirst;
    tanda.tandaId = QUuid::createUuid();
    tanda.tandaType = static_cast<int>(TandaType::Vals);
    tanda.tandaName = QStringLiteral("Canaro valses");
    logPlay(session, tanda);
    TangoPlay cortina;
    cortina.track = m_pSecond;
    cortina.role = TangoPlayRole::Cortina;
    logPlay(session, cortina);

    PlaylistTableModel history(nullptr, trackCollectionManager(), "mixxx.db.model.setlog", true);
    history.selectPlaylist(session);
    history.select();
    TandaQueueState state{UserSettingsPointer()};
    TandaQueueModel model(&history, &state);
    model.setReadOnly(true);
    state.showSpans(playlistDao().getTrackIdsInPlaylistOrder(session),
            playedtandas::historySpans(database(), session));

    // A header, its track, then the cortina outside any tanda.
    ASSERT_EQ(3, model.rowCount());
    EXPECT_TRUE(model.isHeaderRow(0));
    EXPECT_FALSE(model.isHeaderRow(1));
    EXPECT_FALSE(model.isHeaderRow(2));
    EXPECT_TRUE(model.tandaIdForRow(2).isNull());
    const int typeColumn = model.columnCount() - 1;
    EXPECT_EQ(QStringLiteral("c"), model.index(2, typeColumn).data().toString());

    // Nothing can be sorted, moved, dropped or removed.
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::Sorting));
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::Reorder));
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::ReceiveDrops));
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::RemovePlaylist));
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::LoadToDeck));
}

TEST_F(TangoPlayTest, HistoryTandasCollapseAndKeepTheirState) {
    const int session = newSession(QDateTime(QDate(2026, 11, 30), QTime(21, 0)));
    TangoPlay tanda;
    tanda.track = m_pFirst;
    tanda.tandaId = QUuid::createUuid();
    tanda.tandaType = static_cast<int>(TandaType::Tango);
    logPlay(session, tanda);
    TangoPlay cortina;
    cortina.track = m_pSecond;
    cortina.role = TangoPlayRole::Cortina;
    logPlay(session, cortina);

    PlaylistTableModel history(nullptr, trackCollectionManager(), "mixxx.db.model.setlog", true);
    history.selectPlaylist(session);
    history.select();
    TandaQueueState state{UserSettingsPointer()};
    TandaQueueModel model(&history, &state);
    model.setReadOnly(true);
    // As SetlogFeature does.
    QObject::connect(&state,
            &TandaQueueState::collapsedChanged,
            &state,
            [this, &state](const QUuid& id, bool collapsed) {
                playedtandas::saveCollapsed(database(), &state, id, collapsed);
            });
    const auto showSession = [&] {
        state.showSpans(playlistDao().getTrackIdsInPlaylistOrder(session),
                playedtandas::historySpans(database(), session));
    };
    showSession();

    // Expanded by default.
    ASSERT_EQ(3, model.rowCount());
    ASSERT_TRUE(model.isHeaderRow(0));
    const QUuid id = model.tandaIdForRow(0);
    EXPECT_FALSE(model.isTandaCollapsed(id));

    model.toggleTanda(id);
    EXPECT_TRUE(model.isTandaCollapsed(id));
    ASSERT_EQ(2, model.rowCount());
    // The header stands for its tracks.
    EXPECT_EQ(1, model.mapSelectionToSource({model.index(0, 0)}).size());

    // A play that is logged, or opening the session again, keeps it collapsed.
    // The plays so far were a while ago: a play is found by its track and time.
    for (const QString& update :
            {QStringLiteral("UPDATE PlaylistTracks SET pl_datetime_added = "
                            "datetime(pl_datetime_added, '-10 minutes')"),
                    QStringLiteral("UPDATE tangoq_play SET played_at = "
                                   "datetime(played_at, '-10 minutes')")}) {
        ASSERT_TRUE(QSqlQuery(database()).exec(update));
    }
    TangoPlay another;
    another.track = m_pSecond;
    another.tandaId = QUuid::createUuid();
    another.tandaType = static_cast<int>(TandaType::Vals);
    logPlay(session, another);
    history.select();
    showSession();
    EXPECT_TRUE(model.isTandaCollapsed(id));
    // The new tanda is expanded: header, cortina, header, track.
    EXPECT_EQ(4, model.rowCount());

    // A search shows every tanda expanded, and cannot collapse one.
    model.search(QStringLiteral("no such track"));
    EXPECT_FALSE(model.isTandaCollapsed(id));
    model.toggleTanda(id);
    model.search(QString());
    EXPECT_TRUE(model.isTandaCollapsed(id));

    model.toggleTanda(id);
    showSession();
    EXPECT_FALSE(model.isTandaCollapsed(id));
    EXPECT_EQ(5, model.rowCount());
}

TEST_F(TangoPlayTest, APauseAfterATandaShowsOnItsHeaderWhenCollapsed) {
    // #84: a performance right after a tanda puts its "pause before" on the
    // tanda's last track. When the tanda is collapsed that track has no row,
    // so the header must carry the line instead.
    const int session = newSession(QDateTime(QDate(2026, 12, 3), QTime(21, 0)));
    TangoPlay tanda;
    tanda.track = m_pFirst;
    tanda.tandaId = QUuid::createUuid();
    tanda.tandaType = static_cast<int>(TandaType::Tango);
    logPlay(session, tanda);
    TangoPlay after;
    after.track = m_pSecond;
    logPlay(session, after);

    PlaylistTableModel history(nullptr, trackCollectionManager(), "mixxx.db.model.setlog", true);
    history.selectPlaylist(session);
    history.select();
    TandaQueueState state{UserSettingsPointer()};
    TandaQueueModel model(&history, &state);
    model.setReadOnly(true);
    state.showSpans(playlistDao().getTrackIdsInPlaylistOrder(session),
            playedtandas::historySpans(database(), session));
    ASSERT_EQ(3, model.rowCount());
    ASSERT_TRUE(model.isHeaderRow(0));
    const int tandaLastRow = model.sourceRowForVisibleRow(1);
    ASSERT_GE(tandaLastRow, 0);
    history.togglePauseAfterRow(tandaLastRow);

    // Expanded: the line is under the tanda's last track, not its header.
    EXPECT_EQ(-1, model.pauseSourceRowForVisibleRow(0));
    EXPECT_EQ(tandaLastRow, model.pauseSourceRowForVisibleRow(1));
    EXPECT_EQ(model.sourceRowForVisibleRow(2), model.pauseSourceRowForVisibleRow(2));

    // Collapsed: the header stands for the tanda's last track.
    model.toggleTanda(model.tandaIdForRow(0));
    ASSERT_EQ(2, model.rowCount());
    EXPECT_EQ(tandaLastRow, model.pauseSourceRowForVisibleRow(0));
}

TEST_F(TangoPlayTest, ACollapsedTandaHeaderStandsForItsTracks) {
    // Adding a selection to a playlist adds a collapsed tanda's tracks too,
    // in their order, and a track selected along with its header once.
    const int session = newSession(QDateTime(QDate(2026, 12, 3), QTime(22, 0)));
    TangoPlay first;
    first.track = m_pFirst;
    first.tandaId = QUuid::createUuid();
    first.tandaType = static_cast<int>(TandaType::Tango);
    logPlay(session, first);
    TangoPlay second = first;
    second.track = m_pSecond;
    logPlay(session, second);

    PlaylistTableModel history(nullptr, trackCollectionManager(), "mixxx.db.model.setlog", true);
    history.selectPlaylist(session);
    history.select();
    TandaQueueState state{UserSettingsPointer()};
    TandaQueueModel model(&history, &state);
    model.setReadOnly(true);
    state.showSpans(playlistDao().getTrackIdsInPlaylistOrder(session),
            playedtandas::historySpans(database(), session));
    ASSERT_EQ(3, model.rowCount());
    ASSERT_TRUE(model.isHeaderRow(0));
    const TrackIdList both = {m_pFirst->getId(), m_pSecond->getId()};

    // Expanded: the header and one of its tracks.
    EXPECT_EQ(both, model.trackIdsForSelection({model.index(0, 0), model.index(1, 0)}));

    model.toggleTanda(model.tandaIdForRow(0));
    ASSERT_EQ(1, model.rowCount());
    EXPECT_EQ(both, model.trackIdsForSelection({model.index(0, 0)}));
}

TEST_F(TangoPlayTest, TheHistoryViewShowsHowEachRowWasPlayed) {
    const int session = newSession(QDateTime(QDate(2026, 9, 27), QTime(21, 0)));
    TangoPlay regular;
    regular.track = m_pFirst;
    logPlay(session, regular);
    TangoPlay cortina;
    cortina.track = m_pSecond;
    cortina.role = TangoPlayRole::Cortina;
    logPlay(session, cortina);
    // The cortina has since been unmarked: the history still shows it.
    CortinaRegistry::instance().unmark(m_pSecond->getId());

    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.setlog", true);
    model.selectPlaylist(session);
    model.select();
    ASSERT_EQ(2, model.rowCount());

    // Unit tests have no library track source, so the model has only its own
    // columns here (no Title, so the title tag is checked by hand). The colour
    // applies to every column of the row.
    const int positionColumn =
            model.fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    ASSERT_GE(positionColumn, 0);
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex cell = model.index(row, positionColumn);
        const QVariant color = cell.data(Qt::ForegroundRole);
        if (cell.data().toInt() == 2) {
            EXPECT_EQ(QColor(0x33, 0x88, 0xff), color.value<QColor>());
        } else {
            EXPECT_FALSE(color.isValid());
        }
    }
}

TEST_F(TangoPlayTest, ResumeUsesExactDuplicateAndOnlyRestoresLiveAfterCrash) {
    const int session = newSession(QDateTime::currentDateTimeUtc());
    logPlay(session, tangoplay::describe(m_pFirst, 3, nullptr, true));
    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    for (const auto& track : {m_pFirst, m_pSecond, m_pFirst}) {
        ASSERT_TRUE(playlistDao().appendTrackToPlaylist(track->getId(), queue));
    }
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
    model.selectPlaylist(queue);
    model.select();
    QueueResume resume(database());
    const auto restart = [&]() {
        resume.begin();
        return resume.resolve(model);
    };
    EXPECT_EQ(-1, restart().row);
    resume.save(model, 2, session, true, false);
    auto played = [this]() {
        QSqlQuery query(database());
        query.prepare(QStringLiteral("SELECT played FROM library WHERE id=?"));
        query.addBindValue(m_pFirst->getId().toVariant());
        return query.exec() && query.next() && query.value(0).toBool();
    };
    EXPECT_TRUE(played());
    const auto interrupted = restart();
    EXPECT_EQ(2, interrupted.row);
    EXPECT_TRUE(resume.consumeReplay(model, 2, session));
    EXPECT_FALSE(resume.consumeReplay(model, 2, session));
    restart();
    EXPECT_FALSE(resume.consumeReplay(model, 0, session));
    EXPECT_FALSE(resume.consumeReplay(model, 2, session));
    model.moveTrack(model.index(2, 0), model.index(0, 0));
    EXPECT_EQ(0, restart().row);
    model.moveTrack(model.index(0, 0), QModelIndex());
    EXPECT_TRUE(interrupted.live);
    resume.finish();
    const auto clean = restart();
    EXPECT_EQ(2, clean.row);
    EXPECT_TRUE(resume.consumeReplay(model, 2, session));
    EXPECT_FALSE(clean.live);
    EXPECT_TRUE(played());
    EXPECT_FALSE(restart().live);
    EXPECT_FALSE(resume.consumeReplay(model, 2, session + 1));
    resume.setLive(true);
    EXPECT_TRUE(restart().live);
    logPlay(session, tangoplay::describe(m_pSecond, 2, nullptr, true));
    EXPECT_FALSE(resume.consumeReplay(model, 2, session));
    resume.setLive(false);
    EXPECT_FALSE(restart().live);
    EXPECT_FALSE(resume.consumeReplay(model, 2, session + 1));
    resume.waitFor(model, 1, false);
    EXPECT_EQ(1, restart().row);
    EXPECT_FALSE(resume.consumeReplay(model, 1, session));
    SetlogFeature::markTangoSessionEnded(database(), session);
    EXPECT_EQ(-1, restart().row);
    EXPECT_FALSE(played());
}

TEST_F(TangoPlayTest, ResumeMarksSurviveReopeningAndCanBeRemoved) {
    auto& registry = PerformanceRegistry::instance();
    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), queue));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), queue));
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
    model.selectPlaylist(queue);
    model.select();
    model.restoreQueuePauses();
    registry.attachDatabase(database(), &model);
    model.togglePauseAfterRow(0);
    model.togglePerformanceRows({1});
    registry.detachDatabase();
    registry.attachDatabase(database(), &model);
    EXPECT_FALSE(model.isPerformanceRow(0));
    EXPECT_TRUE(model.isPerformanceRow(1));
    EXPECT_TRUE(model.isPauseAfterRow(1));
    model.togglePerformanceRows({1});
    registry.attachDatabase(database(), &model);
    EXPECT_FALSE(model.isPerformanceRow(1));
    EXPECT_TRUE(model.isPauseAfterRow(0));
    EXPECT_FALSE(model.isPauseAfterRow(1));
    model.togglePerformanceRows({1});
    model.removeTrack(model.index(1, 0));
    model.appendTrack(m_pFirst->getId());
    EXPECT_FALSE(model.isPerformanceRow(1));
    registry.attachDatabase(database(), &model);
    EXPECT_FALSE(model.isPerformanceRow(1));
    model.togglePerformanceRows({1});
    registry.detachDatabase();
    QueueResume resume(database());
    resume.begin();
    registry.attachDatabase(database(), &model);
    EXPECT_FALSE(model.isPerformanceRow(1));
    EXPECT_TRUE(model.isPauseAfterRow(0));
    registry.detachDatabase();
}

TEST_F(TangoPlayTest, PerformancePausesFollowTheEntryUntilExpiry) {
    const int session = newSession(QDateTime::currentDateTimeUtc());
    logPlay(session, tangoplay::describe(m_pFirst, 1, nullptr, true));
    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    for (const auto& track : {m_pFirst, m_pSecond, m_pFirst, m_pSecond}) {
        ASSERT_TRUE(playlistDao().appendTrackToPlaylist(track->getId(), queue));
    }
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
    model.selectPlaylist(queue);
    model.select();
    model.setShowCortinaMarks(true);
    QueueResume resume(database());
    resume.begin();
    resume.save(model, 0, session, true, false);
    auto& registry = PerformanceRegistry::instance();
    registry.attachDatabase(database(), &model);
    model.togglePauseAfterRow(0);
    model.togglePerformanceRows({2});
    model.moveTrack(model.index(2, 0), QModelIndex());
    EXPECT_TRUE(model.isPerformanceRow(3));
    EXPECT_FALSE(model.isPauseAfterRow(1));
    EXPECT_TRUE(model.isPauseAfterRow(2));
    model.clearPauseAfterRow(2);
    registry.detachDatabase();
    resume.begin();
    registry.attachDatabase(database(), &model);
    EXPECT_TRUE(model.isPerformanceRow(3));
    EXPECT_FALSE(model.isPauseAfterRow(2));
    EXPECT_TRUE(model.isPauseAfterRow(3));
    registry.detachDatabase();
    EXPECT_TRUE(QSqlQuery(database())
                    .exec(QStringLiteral("UPDATE PlaylistTracks SET "
                                         "pl_datetime_added=datetime('now','-"
                                         "61 minutes')")));
    resume.begin();
    registry.attachDatabase(database(), &model);
    EXPECT_FALSE(model.isPerformanceRow(3));
    EXPECT_FALSE(model.isPauseAfterRow(3));
    EXPECT_TRUE(model.isPauseAfterRow(0));
    registry.detachDatabase();
}

TEST_F(TangoPlayTest, ResumePauseBelongsToOneQueueEntry) {
    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), queue));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), queue));
    for (int run = 0; run < 3; ++run) {
        PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
        model.selectPlaylist(queue);
        model.select();
        model.setShowCortinaMarks(true);
        model.restoreQueuePauses();
        EXPECT_FALSE(model.isPauseAfterRow(0));
        EXPECT_EQ(run == 1, model.isPauseAfterRow(1));
        if (run < 2) {
            model.togglePauseAfterRow(1);
        }
    }
}

TEST_F(TangoPlayTest, ResumeAfterRemovingEntryUsesNearestCopyThenFallsBackSafely) {
    const int session = newSession(QDateTime::currentDateTimeUtc());
    logPlay(session, tangoplay::describe(m_pFirst, 3, nullptr, false));
    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    for (const auto& track : {m_pFirst, m_pSecond, m_pFirst, m_pFirst}) {
        ASSERT_TRUE(playlistDao().appendTrackToPlaylist(track->getId(), queue));
    }
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
    model.selectPlaylist(queue);
    model.select();
    QueueResume resume(database());
    const auto restart = [&]() {
        resume.begin();
        return resume.resolve(model);
    };
    resume.begin();
    resume.save(model, 2, session, false, false);
    model.removeTrack(model.index(2, 0));
    ASSERT_EQ(3, model.rowCount());
    EXPECT_EQ(2, restart().row);
    EXPECT_FALSE(resume.consumeReplay(model, 2, session));
    model.removeTrack(model.index(2, 0));
    model.removeTrack(model.index(0, 0));
    EXPECT_EQ(-1, restart().row);
    resume.save(model, 0, session, true, false);
    ASSERT_TRUE(playlistDao().setPlaylistLocked(session, true));
    EXPECT_EQ(-1, restart().row);
    ASSERT_TRUE(playlistDao().setPlaylistLocked(session, false));
    resume.save(model, 0, session, true, false);
    ASSERT_TRUE(QSqlQuery(database())
                    .exec(QStringLiteral("UPDATE PlaylistTracks SET "
                                         "pl_datetime_added=datetime('now','-"
                                         "61 minutes')")));
    EXPECT_EQ(-1, restart().row);
}

TEST_F(TangoPlayTest, ResumeRejectsDamagedRecordAndReusedHistoryId) {
    const int session = newSession(QDateTime::currentDateTimeUtc());
    logPlay(session, tangoplay::describe(m_pFirst, 1, nullptr, true));
    const int queue = playlistDao().createPlaylist(QStringLiteral("Queue"));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(m_pFirst->getId(), queue));
    PlaylistTableModel model(nullptr, trackCollectionManager(), "mixxx.db.model.queue", true);
    model.selectPlaylist(queue);
    model.select();
    QueueResume resume(database());
    const auto restart = [&]() {
        resume.begin();
        return resume.resolve(model);
    };
    resume.begin();
    resume.save(model, 0, session, true, false);
    SettingsDAO(database())
            .setValue(QStringLiteral("tangoq.queue.resume_point"),
                    QStringLiteral("{bad"));
    EXPECT_EQ(-1, restart().row);
    resume.save(model, 0, session, true, false);
    ASSERT_TRUE(QSqlQuery(database())
                    .exec(QStringLiteral(
                            "UPDATE Playlists SET date_created='2020-01-01 "
                            "00:00:00' WHERE id=%1")
                                    .arg(session)));
    EXPECT_EQ(-1, restart().row);
}
