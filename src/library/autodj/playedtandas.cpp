// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/playedtandas.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <QVector>

#include "library/dao/playlistdao.h"
#include "library/dao/settingsdao.h"

namespace playedtandas {

namespace {

const QString kLibraryIdKey = QStringLiteral("tangoq.library.id");

bool exec(QSqlQuery& query, const char* what) {
    if (query.exec()) {
        return true;
    }
    qWarning() << "Played tandas:" << what << "failed:" << query.lastError().text();
    return false;
}

struct UnmatchedPlay {
    qint64 id;
    QVariant trackId;
    QVariant playedAt;
};

// Moves each play to the history session that holds its row, or deletes it
// if there is none or more than one. Returns false on a database error.
bool relinkPlays(const QSqlDatabase& database, RepairResult* pResult) {
    QSqlQuery unmatched(database);
    unmatched.prepare(QStringLiteral(
            "SELECT id, track_id, played_at FROM tangoq_play WHERE NOT EXISTS ("
            "SELECT 1 FROM PlaylistTracks "
            "WHERE PlaylistTracks.playlist_id = tangoq_play.playlist_id "
            "AND PlaylistTracks.track_id = tangoq_play.track_id "
            "AND PlaylistTracks.pl_datetime_added = tangoq_play.played_at)"));
    if (!exec(unmatched, "finding plays without a history row")) {
        return false;
    }
    QVector<UnmatchedPlay> plays;
    while (unmatched.next()) {
        plays.append({unmatched.value(0).toLongLong(),
                unmatched.value(1),
                unmatched.value(2)});
    }
    for (const UnmatchedPlay& play : std::as_const(plays)) {
        QSqlQuery sessions(database);
        sessions.prepare(QStringLiteral(
                "SELECT DISTINCT PlaylistTracks.playlist_id FROM PlaylistTracks "
                "JOIN Playlists ON Playlists.id = PlaylistTracks.playlist_id "
                "WHERE Playlists.hidden = :hidden "
                "AND PlaylistTracks.track_id = :track_id "
                "AND PlaylistTracks.pl_datetime_added = :played_at"));
        sessions.bindValue(QStringLiteral(":hidden"),
                static_cast<int>(PlaylistDAO::PLHT_SET_LOG));
        sessions.bindValue(QStringLiteral(":track_id"), play.trackId);
        sessions.bindValue(QStringLiteral(":played_at"), play.playedAt);
        if (!exec(sessions, "finding the session of a play")) {
            return false;
        }
        int playlistId = 0;
        int sessionCount = 0;
        while (sessions.next()) {
            playlistId = sessions.value(0).toInt();
            ++sessionCount;
        }
        QSqlQuery change(database);
        if (sessionCount == 1) {
            change.prepare(QStringLiteral(
                    "UPDATE tangoq_play SET playlist_id = :playlist_id WHERE id = :id"));
            change.bindValue(QStringLiteral(":playlist_id"), playlistId);
        } else {
            change.prepare(QStringLiteral("DELETE FROM tangoq_play WHERE id = :id"));
        }
        change.bindValue(QStringLiteral(":id"), play.id);
        if (!exec(change, "moving or deleting a play")) {
            return false;
        }
        if (sessionCount == 1) {
            ++pResult->relinkedPlays;
        } else {
            ++pResult->removedPlays;
        }
    }
    return true;
}

// Unlinks plays whose played tanda is missing or belongs to another session,
// e.g. after the play was moved by relinkPlays().
bool unlinkForeignPlays(const QSqlDatabase& database) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "UPDATE tangoq_play SET played_tanda_id = NULL "
            "WHERE played_tanda_id IS NOT NULL AND NOT EXISTS ("
            "SELECT 1 FROM tangoq_played_tanda "
            "WHERE tangoq_played_tanda.id = tangoq_play.played_tanda_id "
            "AND tangoq_played_tanda.playlist_id = tangoq_play.playlist_id)"));
    return exec(query, "unlinking plays of another session");
}

struct SessionPlay {
    qint64 id;
    QString queueTandaId;
    QVariant type;
    QVariant name;
    QVariant playedAt;
    qint64 playedTandaId; // 0 if unlinked
};

// Applies the rule in the header to one session. Returns the number of plays
// linked, or -1 on a database error.
int linkSessionPlays(const QSqlDatabase& database, int playlistId) {
    QSqlQuery select(database);
    select.prepare(QStringLiteral(
            "SELECT id, tanda_id, tanda_type, tanda_name, played_at, "
            "played_tanda_id FROM tangoq_play "
            "WHERE playlist_id = :playlist_id AND tanda_id IS NOT NULL "
            "ORDER BY played_at, id"));
    select.bindValue(QStringLiteral(":playlist_id"), playlistId);
    if (!exec(select, "reading the plays of a session")) {
        return -1;
    }
    QVector<SessionPlay> plays;
    while (select.next()) {
        plays.append({select.value(0).toLongLong(),
                select.value(1).toString(),
                select.value(2),
                select.value(3),
                select.value(4),
                select.value(5).isNull() ? 0 : select.value(5).toLongLong()});
    }

    int linked = 0;
    qint64 currentTandaId = 0;
    QString currentQueueTandaId;
    for (const SessionPlay& play : std::as_const(plays)) {
        if (play.playedTandaId != 0) {
            currentTandaId = play.playedTandaId;
            currentQueueTandaId = play.queueTandaId;
            continue;
        }
        if (currentTandaId == 0 || currentQueueTandaId != play.queueTandaId) {
            QSqlQuery insert(database);
            insert.prepare(QStringLiteral(
                    "INSERT INTO tangoq_played_tanda (playlist_id, "
                    "queue_tanda_id, type, name, first_played_at) VALUES "
                    "(:playlist_id, :queue_tanda_id, :type, :name, :played_at)"));
            insert.bindValue(QStringLiteral(":playlist_id"), playlistId);
            insert.bindValue(QStringLiteral(":queue_tanda_id"), play.queueTandaId);
            insert.bindValue(QStringLiteral(":type"),
                    play.type.isNull() ? QVariant(0) : play.type);
            insert.bindValue(QStringLiteral(":name"), play.name);
            insert.bindValue(QStringLiteral(":played_at"), play.playedAt);
            if (!exec(insert, "creating a played tanda")) {
                return -1;
            }
            currentTandaId = insert.lastInsertId().toLongLong();
            currentQueueTandaId = play.queueTandaId;
        } else {
            // The latest play's name and type win.
            QSqlQuery update(database);
            update.prepare(QStringLiteral(
                    "UPDATE tangoq_played_tanda SET type = :type, name = :name "
                    "WHERE id = :id"));
            update.bindValue(QStringLiteral(":type"),
                    play.type.isNull() ? QVariant(0) : play.type);
            update.bindValue(QStringLiteral(":name"), play.name);
            update.bindValue(QStringLiteral(":id"), currentTandaId);
            if (!exec(update, "updating a played tanda")) {
                return -1;
            }
        }
        QSqlQuery link(database);
        link.prepare(QStringLiteral(
                "UPDATE tangoq_play SET played_tanda_id = :tanda WHERE id = :id"));
        link.bindValue(QStringLiteral(":tanda"), currentTandaId);
        link.bindValue(QStringLiteral(":id"), play.id);
        if (!exec(link, "linking a play")) {
            return -1;
        }
        ++linked;
    }
    return linked;
}

} // namespace

int linkPlays(const QSqlDatabase& database, int playlistId) {
    QSqlQuery sessions(database);
    if (playlistId == kAllSessions) {
        sessions.prepare(QStringLiteral(
                "SELECT DISTINCT playlist_id FROM tangoq_play "
                "WHERE tanda_id IS NOT NULL AND played_tanda_id IS NULL"));
    } else {
        sessions.prepare(QStringLiteral(
                "SELECT DISTINCT playlist_id FROM tangoq_play "
                "WHERE tanda_id IS NOT NULL AND played_tanda_id IS NULL "
                "AND playlist_id = :playlist_id"));
        sessions.bindValue(QStringLiteral(":playlist_id"), playlistId);
    }
    if (!exec(sessions, "finding sessions with unlinked plays")) {
        return -1;
    }
    QVector<int> playlistIds;
    while (sessions.next()) {
        playlistIds.append(sessions.value(0).toInt());
    }
    int linked = 0;
    for (int id : std::as_const(playlistIds)) {
        const int linkedInSession = linkSessionPlays(database, id);
        if (linkedInSession < 0) {
            return -1;
        }
        linked += linkedInSession;
    }
    return linked;
}

int removeEmptyTandas(const QSqlDatabase& database) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "DELETE FROM tangoq_played_tanda WHERE NOT EXISTS ("
            "SELECT 1 FROM tangoq_play "
            "WHERE tangoq_play.played_tanda_id = tangoq_played_tanda.id)"));
    if (!exec(query, "deleting empty played tandas")) {
        return -1;
    }
    return query.numRowsAffected();
}

bool removePlaylists(const QSqlDatabase& database, const QStringList& playlistIds) {
    if (playlistIds.isEmpty()) {
        return true;
    }
    // The ids are integers read from the database, so they can be joined
    // into the statement as PlaylistDAO does.
    const QString ids = playlistIds.join(QChar(','));
    const QStringList statements = {
            QStringLiteral("DELETE FROM tangoq_play WHERE playlist_id IN (%1)"),
            QStringLiteral("DELETE FROM tangoq_played_tanda WHERE playlist_id IN (%1)"),
            QStringLiteral(
                    "DELETE FROM tangoq_list_tanda_track WHERE tanda_id IN ("
                    "SELECT id FROM tangoq_list_tanda WHERE playlist_id IN (%1))"),
            QStringLiteral("DELETE FROM tangoq_list_tanda WHERE playlist_id IN (%1)"),
    };
    for (const QString& statement : statements) {
        QSqlQuery query(database);
        query.prepare(statement.arg(ids));
        if (!exec(query, "forgetting deleted playlists")) {
            return false;
        }
    }
    return true;
}

bool moveSession(const QSqlDatabase& database, int fromPlaylistId, int toPlaylistId) {
    for (const QString& table :
            {QStringLiteral("tangoq_play"), QStringLiteral("tangoq_played_tanda")}) {
        QSqlQuery query(database);
        query.prepare(QStringLiteral(
                "UPDATE %1 SET playlist_id = :to WHERE playlist_id = :from")
                        .arg(table));
        query.bindValue(QStringLiteral(":to"), toPlaylistId);
        query.bindValue(QStringLiteral(":from"), fromPlaylistId);
        if (!exec(query, "moving a joined session")) {
            return false;
        }
    }
    return mergeSplitTandas(database, toPlaylistId) >= 0;
}

int mergeSplitTandas(const QSqlDatabase& database, int playlistId) {
    QSqlQuery select(database);
    select.prepare(QStringLiteral(
            "SELECT id, tanda_id, tanda_type, tanda_name, played_tanda_id "
            "FROM tangoq_play WHERE playlist_id = :playlist_id "
            "AND tanda_id IS NOT NULL ORDER BY played_at, id"));
    select.bindValue(QStringLiteral(":playlist_id"), playlistId);
    if (!exec(select, "reading the plays of a session")) {
        return -1;
    }
    struct Play {
        qint64 id;
        QString queueTandaId;
        QVariant type;
        QVariant name;
        qint64 playedTandaId; // 0 if unlinked
    };
    QVector<Play> plays;
    while (select.next()) {
        plays.append({select.value(0).toLongLong(),
                select.value(1).toString(),
                select.value(2),
                select.value(3),
                select.value(4).isNull() ? 0 : select.value(4).toLongLong()});
    }
    int moved = 0;
    qint64 currentTandaId = 0;
    QString currentQueueTandaId;
    for (const Play& play : std::as_const(plays)) {
        if (play.playedTandaId == 0) {
            // Unlinked: linkPlays() places it. It does not interrupt a run.
            continue;
        }
        if (currentTandaId == 0 || play.queueTandaId != currentQueueTandaId ||
                play.playedTandaId == currentTandaId) {
            currentTandaId = play.playedTandaId;
            currentQueueTandaId = play.queueTandaId;
            continue;
        }
        QSqlQuery link(database);
        link.prepare(QStringLiteral(
                "UPDATE tangoq_play SET played_tanda_id = :tanda WHERE id = :id"));
        link.bindValue(QStringLiteral(":tanda"), currentTandaId);
        link.bindValue(QStringLiteral(":id"), play.id);
        QSqlQuery update(database);
        update.prepare(QStringLiteral(
                "UPDATE tangoq_played_tanda SET type = :type, name = :name "
                "WHERE id = :id"));
        update.bindValue(QStringLiteral(":type"),
                play.type.isNull() ? QVariant(0) : play.type);
        update.bindValue(QStringLiteral(":name"), play.name);
        update.bindValue(QStringLiteral(":id"), currentTandaId);
        if (!exec(link, "joining a split tanda") ||
                !exec(update, "updating a joined tanda")) {
            return -1;
        }
        ++moved;
    }
    if (moved > 0 && removeEmptyTandas(database) < 0) {
        return -1;
    }
    return moved;
}

bool removeTrackPlays(const QSqlDatabase& database, const QVariantList& trackIds) {
    for (const QVariant& trackId : trackIds) {
        QSqlQuery query(database);
        query.prepare(QStringLiteral("DELETE FROM tangoq_play WHERE track_id = :track_id"));
        query.bindValue(QStringLiteral(":track_id"), trackId);
        if (!exec(query, "forgetting the plays of a purged track")) {
            return false;
        }
    }
    return removeEmptyTandas(database) >= 0;
}

RepairResult repair(const QSqlDatabase& database) {
    RepairResult result;
    if (!relinkPlays(database, &result) || !unlinkForeignPlays(database)) {
        return result;
    }
    const int linked = linkPlays(database);
    if (linked > 0) {
        result.linkedPlays = linked;
    }
    const int removed = removeEmptyTandas(database);
    if (removed > 0) {
        result.removedTandas = removed;
    }
    return result;
}

QVector<TandaSpan> historySpans(const QSqlDatabase& database, int playlistId) {
    QVector<TandaSpan> spans;
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT PlaylistTracks.position, PlaylistTracks.track_id, "
            "tangoq_play.played_tanda_id, tangoq_played_tanda.type, "
            "tangoq_played_tanda.name, tangoq_played_tanda.collapsed "
            "FROM PlaylistTracks "
            "LEFT JOIN tangoq_play ON tangoq_play.playlist_id = "
            "PlaylistTracks.playlist_id AND tangoq_play.track_id = "
            "PlaylistTracks.track_id AND tangoq_play.played_at = "
            "PlaylistTracks.pl_datetime_added "
            "LEFT JOIN tangoq_played_tanda ON tangoq_played_tanda.id = "
            "tangoq_play.played_tanda_id "
            "WHERE PlaylistTracks.playlist_id = :playlist_id "
            "ORDER BY PlaylistTracks.position"));
    query.bindValue(QStringLiteral(":playlist_id"), playlistId);
    if (!exec(query, "reading the tandas of a session")) {
        return spans;
    }
    // Ids in a namespace of their own, from the played tanda and its run.
    static const QUuid kNamespace(QStringLiteral("{6d1f3b52-5c4a-4f0e-9a51-0f3d2e8c7b10}"));
    qint64 runTanda = 0;
    int lastPosition = 0;
    while (query.next()) {
        const int position = query.value(0).toInt();
        const qint64 playedTanda = query.value(2).isNull() ? 0 : query.value(2).toLongLong();
        if (playedTanda != 0 && playedTanda == runTanda && position == lastPosition + 1) {
            spans.last().members.append(TrackId(query.value(1)));
        } else if (playedTanda != 0) {
            TandaSpan span;
            span.id = QUuid::createUuidV5(kNamespace,
                    QStringLiteral("%1:%2").arg(QString::number(playedTanda),
                            QString::number(position)));
            const int type = query.value(3).toInt();
            span.type = type >= static_cast<int>(TandaType::Tango) &&
                            type <= static_cast<int>(TandaType::NuevoAlternative)
                    ? static_cast<TandaType>(type)
                    : TandaType::Tango;
            span.name = query.value(4).toString();
            span.anchorPosition = position;
            span.collapsed = query.value(5).toBool();
            span.playedTandaId = playedTanda;
            span.members.append(TrackId(query.value(1)));
            spans.append(std::move(span));
        }
        runTanda = playedTanda;
        lastPosition = position;
    }
    return spans;
}

void saveCollapsed(const QSqlDatabase& database,
        TandaQueueState* pState,
        const QUuid& spanId,
        bool collapsed) {
    const TandaSpan* pSpan = pState->spanById(spanId);
    if (!pSpan || pSpan->playedTandaId == 0) {
        return;
    }
    const qint64 playedTandaId = pSpan->playedTandaId;
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "UPDATE tangoq_played_tanda SET collapsed = :collapsed WHERE id = :id"));
    query.bindValue(QStringLiteral(":collapsed"), collapsed ? 1 : 0);
    query.bindValue(QStringLiteral(":id"), playedTandaId);
    exec(query, "saving whether a tanda is collapsed");
    const QVector<TandaSpan> spans = pState->spans();
    for (const TandaSpan& span : spans) {
        if (span.playedTandaId == playedTandaId) {
            pState->setCollapsed(span.id, collapsed);
        }
    }
}

QString libraryId(const QSqlDatabase& database) {
    const SettingsDAO settings(database);
    QString id = settings.getValue(kLibraryIdKey);
    if (!id.isEmpty()) {
        return id;
    }
    id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!settings.setValue(kLibraryIdKey, id)) {
        qWarning() << "Played tandas: could not save the library id";
        return QString();
    }
    return id;
}

} // namespace playedtandas
