// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playedtandas.h"

#include <gtest/gtest.h>

#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

#include "database/mixxxdb.h"
#include "library/dao/playlistdao.h"
#include "test/mixxxdbtest.h"

// A played tanda is one tanda as it was played in one history session. These
// tests build sessions and plays directly in the database, with exact times,
// the way History and the play records store them.

namespace {

const QString kTango = QStringLiteral("0");
const QString kVals = QStringLiteral("1");

} // namespace

class PlayedTandasTest : public MixxxDbTest {
  protected:
    PlayedTandasTest()
            : MixxxDbTest(/*inMemoryDbConnection*/ true) {
    }

    void SetUp() override {
        ASSERT_TRUE(MixxxDb::initDatabaseSchema(db()));
        ASSERT_TRUE(MixxxDb::initTangoQSchema(db(), QString()));
    }

    QSqlDatabase db() const {
        return dbConnection();
    }

    int newSession() {
        QSqlQuery query(db());
        query.prepare(QStringLiteral(
                "INSERT INTO Playlists (name, hidden) VALUES (:name, :hidden)"));
        query.bindValue(QStringLiteral(":name"), QUuid::createUuid().toString());
        query.bindValue(QStringLiteral(":hidden"),
                static_cast<int>(PlaylistDAO::PLHT_SET_LOG));
        EXPECT_TRUE(query.exec());
        return query.lastInsertId().toInt();
    }

    // A history row and its play record. tandaId empty means outside a tanda.
    qint64 play(int session,
            int trackId,
            const QString& time,
            const QString& tandaId = QString(),
            const QString& type = kTango,
            const QString& name = QString()) {
        const QString playedAt = QStringLiteral("2026-10-10 ") + time;
        QSqlQuery row(db());
        row.prepare(QStringLiteral(
                "INSERT INTO PlaylistTracks (playlist_id, track_id, position, "
                "pl_datetime_added) VALUES (:session, :track, "
                "(SELECT COUNT(*) + 1 FROM PlaylistTracks WHERE playlist_id = "
                ":session2), :at)"));
        row.bindValue(QStringLiteral(":session"), session);
        row.bindValue(QStringLiteral(":session2"), session);
        row.bindValue(QStringLiteral(":track"), trackId);
        row.bindValue(QStringLiteral(":at"), playedAt);
        EXPECT_TRUE(row.exec());
        QSqlQuery insert(db());
        insert.prepare(QStringLiteral(
                "INSERT INTO tangoq_play (playlist_id, track_id, played_at, "
                "tanda_id, tanda_type, tanda_name) VALUES "
                "(:session, :track, :at, :tanda, :type, :name)"));
        insert.bindValue(QStringLiteral(":session"), session);
        insert.bindValue(QStringLiteral(":track"), trackId);
        insert.bindValue(QStringLiteral(":at"), playedAt);
        insert.bindValue(QStringLiteral(":tanda"),
                tandaId.isEmpty() ? QVariant() : QVariant(tandaId));
        insert.bindValue(QStringLiteral(":type"),
                tandaId.isEmpty() ? QVariant() : QVariant(type.toInt()));
        insert.bindValue(QStringLiteral(":name"),
                name.isEmpty() ? QVariant() : QVariant(name));
        EXPECT_TRUE(insert.exec());
        return insert.lastInsertId().toLongLong();
    }

    QVariant value(const QString& sql) const {
        QSqlQuery query(db());
        if (!query.exec(sql) || !query.next()) {
            return QVariant();
        }
        return query.value(0);
    }

    int count(const QString& sql) const {
        return value(sql).toInt();
    }

    qint64 tandaOf(qint64 playId) const {
        return value(QStringLiteral("SELECT played_tanda_id FROM tangoq_play WHERE id = %1")
                             .arg(playId))
                .toLongLong();
    }

    int sessionOfTanda(qint64 tandaId) const {
        return value(QStringLiteral(
                             "SELECT playlist_id FROM tangoq_played_tanda WHERE id = %1")
                             .arg(tandaId))
                .toInt();
    }
};

TEST_F(PlayedTandasTest, ATandaPlayedInTwoSessionsIsTwoPlayedTandas) {
    // The same queue tanda, rehearsed at home and then played at the gig.
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int rehearsal = newSession();
    const int gig = newSession();
    const qint64 a = play(rehearsal, 1, QStringLiteral("18:00:00"), tanda);
    const qint64 b = play(rehearsal, 2, QStringLiteral("18:03:00"), tanda);
    const qint64 c = play(gig, 1, QStringLiteral("21:00:00"), tanda);
    const qint64 d = play(gig, 2, QStringLiteral("21:03:00"), tanda);

    EXPECT_EQ(4, playedtandas::linkPlays(db()));

    EXPECT_EQ(2, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
    EXPECT_EQ(tandaOf(a), tandaOf(b));
    EXPECT_EQ(tandaOf(c), tandaOf(d));
    EXPECT_NE(tandaOf(a), tandaOf(c));
    EXPECT_EQ(rehearsal, sessionOfTanda(tandaOf(a)));
    EXPECT_EQ(gig, sessionOfTanda(tandaOf(c)));
}

TEST_F(PlayedTandasTest, ACortinaInBetweenDoesNotSplitATanda) {
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    const qint64 a = play(session, 1, QStringLiteral("21:00:00"), tanda);
    play(session, 9, QStringLiteral("21:03:00")); // a cortina, outside the tanda
    const qint64 b = play(session, 2, QStringLiteral("21:04:00"), tanda);

    EXPECT_EQ(2, playedtandas::linkPlays(db()));

    EXPECT_EQ(tandaOf(a), tandaOf(b));
    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
}

TEST_F(PlayedTandasTest, AnotherTandaInBetweenStartsANewOne) {
    const QString first = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString second = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    const qint64 a = play(session, 1, QStringLiteral("21:00:00"), first);
    const qint64 b = play(session, 2, QStringLiteral("21:10:00"), second);
    const qint64 c = play(session, 3, QStringLiteral("21:20:00"), first);

    EXPECT_EQ(3, playedtandas::linkPlays(db()));

    EXPECT_EQ(3, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
    EXPECT_NE(tandaOf(a), tandaOf(c));
    EXPECT_NE(tandaOf(a), tandaOf(b));
}

TEST_F(PlayedTandasTest, TheLatestNameAndTypeWin) {
    // Renamed and retyped while it played.
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    const qint64 a = play(session,
            1,
            QStringLiteral("21:00:00"),
            tanda,
            kTango,
            QStringLiteral("Canaro"));
    play(session, 2, QStringLiteral("21:03:00"), tanda, kVals, QStringLiteral("Canaro valses"));

    ASSERT_EQ(2, playedtandas::linkPlays(db()));

    const qint64 id = tandaOf(a);
    EXPECT_EQ(QStringLiteral("Canaro valses"),
            value(QStringLiteral("SELECT name FROM tangoq_played_tanda WHERE id = %1")
                            .arg(id))
                    .toString());
    EXPECT_EQ(1,
            value(QStringLiteral("SELECT type FROM tangoq_played_tanda WHERE id = %1")
                            .arg(id))
                    .toInt());
    EXPECT_EQ(QStringLiteral("2026-10-10 21:00:00"),
            value(QStringLiteral("SELECT first_played_at FROM tangoq_played_tanda "
                                 "WHERE id = %1")
                            .arg(id))
                    .toString());
}

TEST_F(PlayedTandasTest, PlaysSavedByAnOlderTangoQJoinTheirTanda) {
    // Two plays linked, then two more saved by 1.0.3, which does not link.
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    const qint64 a = play(session, 1, QStringLiteral("21:00:00"), tanda);
    play(session, 2, QStringLiteral("21:03:00"), tanda);
    ASSERT_EQ(2, playedtandas::linkPlays(db(), session));
    const qint64 c = play(session, 3, QStringLiteral("21:06:00"), tanda);

    EXPECT_EQ(1, playedtandas::linkPlays(db(), session));

    EXPECT_EQ(tandaOf(a), tandaOf(c));
    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
}

TEST_F(PlayedTandasTest, LinkingOneSessionLeavesTheOthers) {
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int first = newSession();
    const int second = newSession();
    play(first, 1, QStringLiteral("18:00:00"), tanda);
    const qint64 other = play(second, 1, QStringLiteral("21:00:00"), tanda);

    EXPECT_EQ(1, playedtandas::linkPlays(db(), first));

    EXPECT_EQ(0, tandaOf(other));
}

TEST_F(PlayedTandasTest, RepairFollowsRowsJoinedIntoTheEarlierSession) {
    // A restart split one tanda across two sessions. "Join with previous"
    // copied the later session's rows to the earlier one and deleted the
    // later session, leaving its play records behind.
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int earlier = newSession();
    const int later = newSession();
    const qint64 a = play(earlier, 1, QStringLiteral("21:00:00"), tanda);
    const qint64 b = play(later, 2, QStringLiteral("21:05:00"), tanda);
    ASSERT_EQ(2, playedtandas::linkPlays(db()));
    ASSERT_NE(tandaOf(a), tandaOf(b));
    QSqlQuery(db()).exec(QStringLiteral(
            "INSERT INTO PlaylistTracks (playlist_id, track_id, position, "
            "pl_datetime_added) SELECT %1, track_id, position + 1, "
            "pl_datetime_added FROM PlaylistTracks WHERE playlist_id = %2")
                    .arg(earlier)
                    .arg(later));
    QSqlQuery(db()).exec(
            QStringLiteral("DELETE FROM PlaylistTracks WHERE playlist_id = %1").arg(later));
    QSqlQuery(db()).exec(QStringLiteral("DELETE FROM Playlists WHERE id = %1").arg(later));

    const playedtandas::RepairResult result = playedtandas::repair(db());

    EXPECT_EQ(1, result.relinkedPlays);
    EXPECT_EQ(0, result.removedPlays);
    EXPECT_EQ(1, result.linkedPlays);
    EXPECT_EQ(1, result.removedTandas);
    // One tanda again, in the earlier session.
    EXPECT_EQ(tandaOf(a), tandaOf(b));
    EXPECT_EQ(earlier, sessionOfTanda(tandaOf(b)));
    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
}

TEST_F(PlayedTandasTest, RepairDeletesPlaysWithoutAHistoryRow) {
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    play(session, 1, QStringLiteral("21:00:00"), tanda);
    ASSERT_EQ(1, playedtandas::linkPlays(db()));
    // The session was deleted the way stock Mixxx does it.
    QSqlQuery(db()).exec(
            QStringLiteral("DELETE FROM PlaylistTracks WHERE playlist_id = %1").arg(session));
    QSqlQuery(db()).exec(QStringLiteral("DELETE FROM Playlists WHERE id = %1").arg(session));

    const playedtandas::RepairResult result = playedtandas::repair(db());

    EXPECT_EQ(1, result.removedPlays);
    EXPECT_EQ(1, result.removedTandas);
    EXPECT_EQ(0, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play")));
    EXPECT_EQ(0, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
}

TEST_F(PlayedTandasTest, ANewSessionDoesNotInheritStalePlays) {
    // Session ids are reused: the newest session is deleted, and the next
    // one gets its id. The old plays must not show up in it.
    const int session = newSession();
    play(session, 1, QStringLiteral("21:00:00"));
    QSqlQuery(db()).exec(
            QStringLiteral("DELETE FROM PlaylistTracks WHERE playlist_id = %1").arg(session));
    QSqlQuery(db()).exec(QStringLiteral("DELETE FROM Playlists WHERE id = %1").arg(session));
    const int reused = newSession();
    ASSERT_EQ(session, reused);

    playedtandas::repair(db());

    EXPECT_EQ(0,
            count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play WHERE playlist_id = %1")
                            .arg(reused)));
}

TEST_F(PlayedTandasTest, RepairOnAConsistentDatabaseChangesNothing) {
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    play(session, 1, QStringLiteral("21:00:00"), tanda);
    play(session, 9, QStringLiteral("21:03:00"));
    ASSERT_TRUE(playedtandas::repair(db()).changed());

    EXPECT_FALSE(playedtandas::repair(db()).changed());
}

TEST_F(PlayedTandasTest, MovingAJoinedSessionJoinsTheTandaItSplit) {
    // A restart split one tanda: its first track in one session, the rest in
    // the next. "Join with previous" copies the later rows to the earlier
    // session, then moveSession() runs before the later one is deleted.
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int earlier = newSession();
    const int later = newSession();
    const qint64 a = play(earlier, 1, QStringLiteral("21:00:00"), tanda);
    const qint64 b = play(later, 2, QStringLiteral("21:05:00"), tanda);
    const qint64 c = play(later, 3, QStringLiteral("21:08:00"), tanda);
    ASSERT_EQ(3, playedtandas::linkPlays(db()));
    ASSERT_NE(tandaOf(a), tandaOf(b));
    QSqlQuery(db()).exec(QStringLiteral(
            "INSERT INTO PlaylistTracks (playlist_id, track_id, position, "
            "pl_datetime_added) SELECT %1, track_id, position + 1, "
            "pl_datetime_added FROM PlaylistTracks WHERE playlist_id = %2")
                    .arg(earlier)
                    .arg(later));

    EXPECT_TRUE(playedtandas::moveSession(db(), later, earlier));

    EXPECT_EQ(tandaOf(a), tandaOf(b));
    EXPECT_EQ(tandaOf(a), tandaOf(c));
    EXPECT_EQ(earlier, sessionOfTanda(tandaOf(c)));
    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
    EXPECT_EQ(0,
            count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play WHERE playlist_id = %1")
                            .arg(later)));
}

TEST_F(PlayedTandasTest, MergingLeavesSeparateTandasApart) {
    // The same queue tanda twice in one night, with another tanda between.
    const QString first = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString second = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    const qint64 a = play(session, 1, QStringLiteral("21:00:00"), first);
    play(session, 2, QStringLiteral("21:10:00"), second);
    const qint64 c = play(session, 3, QStringLiteral("21:20:00"), first);
    ASSERT_EQ(3, playedtandas::linkPlays(db()));

    EXPECT_EQ(0, playedtandas::mergeSplitTandas(db(), session));

    EXPECT_NE(tandaOf(a), tandaOf(c));
}

TEST_F(PlayedTandasTest, ADeletedPlaylistTakesItsDataAlong) {
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int deleted = newSession();
    const int kept = newSession();
    play(deleted, 1, QStringLiteral("21:00:00"), tanda);
    play(kept, 2, QStringLiteral("22:00:00"), tanda);
    ASSERT_EQ(2, playedtandas::linkPlays(db()));
    // A tanda in a playlist, as the queue and playlists will keep them.
    QSqlQuery(db()).exec(QStringLiteral(
            "INSERT INTO tangoq_list_tanda (id, playlist_id, type, "
            "anchor_position) VALUES ('t1', %1, 0, 1)")
                    .arg(deleted));
    QSqlQuery(db()).exec(QStringLiteral(
            "INSERT INTO tangoq_list_tanda_track (tanda_id, member_index, "
            "track_id) VALUES ('t1', 0, 1)"));

    EXPECT_TRUE(playedtandas::removePlaylists(db(), {QString::number(deleted)}));

    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play")));
    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
    EXPECT_EQ(0, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_list_tanda")));
    EXPECT_EQ(0, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_list_tanda_track")));
    EXPECT_EQ(kept,
            value(QStringLiteral("SELECT playlist_id FROM tangoq_play")).toInt());
}

TEST_F(PlayedTandasTest, APurgedTrackTakesItsPlaysAlong) {
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString alone = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    play(session, 1, QStringLiteral("21:00:00"), tanda);
    const qint64 kept = play(session, 2, QStringLiteral("21:03:00"), tanda);
    play(session, 1, QStringLiteral("21:10:00"), alone);
    ASSERT_EQ(3, playedtandas::linkPlays(db()));

    EXPECT_TRUE(playedtandas::removeTrackPlays(db(), {QVariant(1)}));

    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_play")));
    // The tanda keeps its other track; the one left empty is gone.
    EXPECT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));
    EXPECT_NE(0, tandaOf(kept));
}

TEST_F(PlayedTandasTest, HistoryShowsEachPlayedTandaAsASpan) {
    const QString first = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString second = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    play(session, 9, QStringLiteral("20:55:00")); // a sound check
    play(session, 1, QStringLiteral("21:00:00"), first, kTango, QStringLiteral("Di Sarli"));
    play(session, 2, QStringLiteral("21:03:00"), first, kTango, QStringLiteral("Di Sarli"));
    play(session, 8, QStringLiteral("21:06:00")); // a cortina
    play(session, 3, QStringLiteral("21:07:00"), second, kVals, QStringLiteral("Canaro"));
    ASSERT_EQ(3, playedtandas::linkPlays(db()));

    const QVector<TandaSpan> spans = playedtandas::historySpans(db(), session);

    ASSERT_EQ(2, spans.size());
    EXPECT_EQ(2, spans.at(0).anchorPosition);
    EXPECT_EQ(2, spans.at(0).members.size());
    EXPECT_EQ(TandaType::Tango, spans.at(0).type);
    EXPECT_EQ(QStringLiteral("Di Sarli"), spans.at(0).name);
    EXPECT_FALSE(spans.at(0).collapsed);
    EXPECT_EQ(5, spans.at(1).anchorPosition);
    EXPECT_EQ(TandaType::Vals, spans.at(1).type);
    // The same ids every time, so the view can keep its state.
    const QVector<TandaSpan> again = playedtandas::historySpans(db(), session);
    EXPECT_EQ(spans.at(0).id, again.at(0).id);
}

TEST_F(PlayedTandasTest, ATandaInterruptedByAnotherTrackShowsAsTwoSpans) {
    // A track marked as a cortina while inside its tanda was played between
    // the tanda's tracks. The data keeps one played tanda; History shows two
    // blocks with the same name.
    const QString tanda = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int session = newSession();
    play(session, 1, QStringLiteral("21:00:00"), tanda, kTango, QStringLiteral("Di Sarli"));
    play(session, 8, QStringLiteral("21:03:00"));
    play(session, 2, QStringLiteral("21:04:00"), tanda, kTango, QStringLiteral("Di Sarli"));
    ASSERT_EQ(2, playedtandas::linkPlays(db()));
    ASSERT_EQ(1, count(QStringLiteral("SELECT COUNT(*) FROM tangoq_played_tanda")));

    const QVector<TandaSpan> spans = playedtandas::historySpans(db(), session);

    ASSERT_EQ(2, spans.size());
    EXPECT_EQ(1, spans.at(0).anchorPosition);
    EXPECT_EQ(3, spans.at(1).anchorPosition);
    EXPECT_EQ(spans.at(0).name, spans.at(1).name);
    EXPECT_NE(spans.at(0).id, spans.at(1).id);

    // They are one played tanda, and collapse together.
    TandaQueueState state{UserSettingsPointer()};
    state.showSpans({}, spans);
    ASSERT_TRUE(state.setCollapsed(spans.at(1).id, true));
    playedtandas::saveCollapsed(db(), &state, spans.at(1).id, true);
    EXPECT_TRUE(state.spanById(spans.at(0).id)->collapsed);
    const QVector<TandaSpan> saved = playedtandas::historySpans(db(), session);
    EXPECT_TRUE(saved.at(0).collapsed);
    EXPECT_TRUE(saved.at(1).collapsed);
}

TEST_F(PlayedTandasTest, TheLibraryIdIsCreatedOnceAndKept) {
    const QString id = playedtandas::libraryId(db());

    EXPECT_FALSE(QUuid(id).isNull());
    EXPECT_EQ(id, playedtandas::libraryId(db()));
}
