// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/trackset/setlogfeature.h"

#include <gtest/gtest.h>

#include <QSignalSpy>
#include <QSqlQuery>
#include <QTimeZone>

#include "library/dao/playlistdao.h"
#include "library/library_prefs.h"
#include "test/librarytest.h"
#include "track/track.h"

namespace {

const QString kTrackLocationTest = QStringLiteral("id3-test-data/cover-test-png.mp3");

} // namespace

class SetlogFeatureTest : public LibraryTest {
  protected:
    QSqlDatabase database() const {
        return internalCollection()->database();
    }

    // A History session whose only play was at lastPlayUtc.
    int sessionPlayedAt(const QString& lastPlayUtc, const QString& created) {
        const int id = SetlogFeature::createTangoSessionPlaylist(&playlistDao(),
                QDateTime::fromString(lastPlayUtc, QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        QSqlQuery(database())
                .exec(QStringLiteral("UPDATE Playlists SET date_created = '%1' "
                                     "WHERE id = %2")
                                .arg(created, QString::number(id)));
        QSqlQuery(database()).exec(QStringLiteral(
                "INSERT INTO PlaylistTracks (playlist_id, track_id, position, "
                "pl_datetime_added) VALUES (%1, 1, 1, '%2')")
                        .arg(QString::number(id), lastPlayUtc));
        return id;
    }

    static QDateTime utc(const QString& time) {
        const QDateTime parsed =
                QDateTime::fromString(time, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        return QDateTime(parsed.date(), parsed.time(), QTimeZone::utc());
    }

    PlaylistDAO& playlistDao() {
        return internalCollection()->getPlaylistDAO();
    }

    TrackId addTrackToCollection() {
        TrackPointer pTrack =
                getOrAddTrackByLocation(getTestDir().filePath(kTrackLocationTest));
        return pTrack ? pTrack->getId() : TrackId();
    }
};

TEST_F(SetlogFeatureTest, ARestartWithinAnHourContinuesTheSession) {
    const int session = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:40:00"), QStringLiteral("2026-10-11 01:00:00"));

    EXPECT_EQ(session,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 04:20:00"))));
    // An hour or more later, it is another night.
    EXPECT_EQ(kInvalidPlaylistId,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 04:40:00"))));
}

TEST_F(SetlogFeatureTest, MidnightDoesNotEndTheNight) {
    const int session = sessionPlayedAt(
            QStringLiteral("2026-10-10 23:40:00"), QStringLiteral("2026-10-10 21:00:00"));

    EXPECT_EQ(session,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 00:20:00"))));
}

TEST_F(SetlogFeatureTest, ASessionEndedOnPurposeIsNotContinued) {
    const int ended = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:40:00"), QStringLiteral("2026-10-11 01:00:00"));
    SetlogFeature::markTangoSessionEnded(database(), ended);

    EXPECT_EQ(kInvalidPlaylistId,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 03:50:00"))));

    // The ended session is deleted and its id reused: the new session is
    // a different one, so it is continued.
    playlistDao().deletePlaylist(ended);
    const int reused = sessionPlayedAt(
            QStringLiteral("2026-10-11 04:00:00"), QStringLiteral("2026-10-11 03:55:00"));
    ASSERT_EQ(ended, reused);
    EXPECT_EQ(reused,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 04:10:00"))));
}

TEST_F(SetlogFeatureTest, BeforeTheFirstPlayTheSessionToContinueIsShownAsCurrent) {
    // After a restart within the hour, no session is open yet. The one that
    // the next track would continue is shown as current, so the DJ can finish
    // it and start a new one.
    const int session = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:40:00"), QStringLiteral("2026-10-11 01:00:00"));
    const QDateTime now = utc(QStringLiteral("2026-10-11 03:50:00"));
    EXPECT_EQ(session,
            SetlogFeature::tangoSessionShownAsCurrent(database(), kInvalidPlaylistId, now));

    // An open session is always the current one.
    EXPECT_EQ(session + 100,
            SetlogFeature::tangoSessionShownAsCurrent(database(), session + 100, now));

    // Finished on purpose: nothing is current, and the next track opens a
    // new session.
    SetlogFeature::markTangoSessionEnded(database(), session);
    EXPECT_EQ(kInvalidPlaylistId,
            SetlogFeature::tangoSessionShownAsCurrent(database(), kInvalidPlaylistId, now));
    EXPECT_EQ(kInvalidPlaylistId, SetlogFeature::tangoSessionToContinue(database(), now));
}

TEST_F(SetlogFeatureTest, JoiningASessionEndedOnPurposeContinuesIt) {
    // "Finish current and start new" ends the first session on purpose, and
    // the rest of the tanda plays in a second one.
    const int first = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:30:00"), QStringLiteral("2026-10-11 01:00:00"));
    SetlogFeature::markTangoSessionEnded(database(), first);
    const int second = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:40:00"), QStringLiteral("2026-10-11 03:35:00"));

    // "Join with previous" moves the second session into the first.
    ASSERT_TRUE(playlistDao().copyPlaylistTracks(second, first));
    SetlogFeature::tangoSessionJoined(database(), first);
    playlistDao().deletePlaylist(second);

    // The join undid the split, so a restart continues the joined session.
    EXPECT_EQ(first,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 03:50:00"))));
}

TEST_F(SetlogFeatureTest, JoiningAnotherSessionKeepsTheEndedOne) {
    // Only the session the join keeps loses its mark.
    const int older = sessionPlayedAt(
            QStringLiteral("2026-10-11 01:30:00"), QStringLiteral("2026-10-11 01:00:00"));
    const int ended = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:40:00"), QStringLiteral("2026-10-11 02:00:00"));
    SetlogFeature::markTangoSessionEnded(database(), ended);

    SetlogFeature::tangoSessionJoined(database(), older);

    EXPECT_EQ(kInvalidPlaylistId,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 03:50:00"))));
}

TEST_F(SetlogFeatureTest, ALockedSessionIsNotContinued) {
    const int session = sessionPlayedAt(
            QStringLiteral("2026-10-11 03:40:00"), QStringLiteral("2026-10-11 01:00:00"));
    ASSERT_TRUE(playlistDao().setPlaylistLocked(session, true));

    EXPECT_EQ(kInvalidPlaylistId,
            SetlogFeature::tangoSessionToContinue(
                    database(), utc(QStringLiteral("2026-10-11 03:50:00"))));
}

TEST_F(SetlogFeatureTest, ShortSessionsAreKept) {
    // A higher value from an old Mixxx profile would delete short History
    // sessions, with the preference hidden in TangoQ.
    config()->setValue(mixxx::library::prefs::kHistoryMinTracksToKeepConfigKey, 5);

    EXPECT_TRUE(SetlogFeature::keepEveryHistorySession(config()));

    EXPECT_EQ(1,
            config()->getValue(mixxx::library::prefs::kHistoryMinTracksToKeepConfigKey,
                    0));
    EXPECT_FALSE(SetlogFeature::keepEveryHistorySession(config()));
}

TEST_F(SetlogFeatureTest, TangoSessionIsNamedByItsStartDateAndTime) {
    // A session is named when TangoQ first plays a track, so the name says
    // when the set started rather than only which day it was.
    const QDateTime start(QDate(2026, 9, 26), QTime(15, 16, 42));
    const int id = SetlogFeature::createTangoSessionPlaylist(&playlistDao(), start);

    ASSERT_NE(kInvalidPlaylistId, id);
    EXPECT_EQ(QStringLiteral("2026-09-26 15:16"), playlistDao().getPlaylistName(id));
    EXPECT_EQ(PlaylistDAO::PLHT_SET_LOG, playlistDao().getHiddenType(id));
}

TEST_F(SetlogFeatureTest, TangoSessionsStartedInTheSameMinuteGetANumber) {
    const QDateTime start(QDate(2026, 9, 26), QTime(15, 16));
    const int first = SetlogFeature::createTangoSessionPlaylist(&playlistDao(), start);
    const int second = SetlogFeature::createTangoSessionPlaylist(
            &playlistDao(), start.addSecs(20));

    ASSERT_NE(kInvalidPlaylistId, first);
    ASSERT_NE(kInvalidPlaylistId, second);
    EXPECT_NE(first, second);
    EXPECT_EQ(QStringLiteral("2026-09-26 15:16 #2"),
            playlistDao().getPlaylistName(second));
}

TEST_F(SetlogFeatureTest, DeletingSeveralSessionsRecalculatesPlayCounts) {
    // Deleting one session already asks the track DAO to recalculate play
    // counts from the history that is left. Deleting several at once (a year
    // node, or the startup cleanup) must do the same, or the counts keep plays
    // whose history is gone.
    const TrackId trackId = addTrackToCollection();
    ASSERT_TRUE(trackId.isValid());
    const QDateTime start(QDate(2026, 9, 26), QTime(15, 16));
    const int first = SetlogFeature::createTangoSessionPlaylist(&playlistDao(), start);
    const int second = SetlogFeature::createTangoSessionPlaylist(
            &playlistDao(), start.addDays(7));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(trackId, first));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(trackId, second));
    // A regular playlist is not history, so deleting it changes no counts.
    const int regular = playlistDao().createPlaylist(QStringLiteral("Tandas"));
    ASSERT_TRUE(playlistDao().appendTrackToPlaylist(trackId, regular));

    QSignalSpy spy(&playlistDao(), &PlaylistDAO::tracksRemovedFromPlayedHistory);
    ASSERT_TRUE(playlistDao().deletePlaylists(
            {QString::number(first), QString::number(second)}));

    ASSERT_EQ(1, spy.count());
    const auto trackIds = spy.at(0).at(0).value<QSet<TrackId>>();
    EXPECT_EQ(QSet<TrackId>{trackId}, trackIds);

    spy.clear();
    ASSERT_TRUE(playlistDao().deletePlaylists({QString::number(regular)}));
    EXPECT_EQ(0, spy.count());
}
