// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

#include "library/autodj/tandaqueuestate.h"

/// Tandas as they were played, and the consistency of the play records.
///
/// A played tanda is one row in tangoq_played_tanda per tanda per history
/// session. The plays of that tanda (tangoq_play rows) point to it through
/// played_tanda_id. It is built from the plays' raw tanda columns by one rule:
/// a play joins the session's current played tanda if both come from the same
/// queue tanda and no track of another tanda was played in between. Cortinas
/// and tracks outside a tanda do not interrupt it. Otherwise the play starts a
/// new played tanda. The name and type are those of the tanda's latest play.
///
/// None of these functions opens a transaction, so callers can run them inside
/// their own.
namespace playedtandas {

/// What repair() changed.
struct RepairResult {
    int relinkedPlays = 0; // moved to the session that holds their history row
    int removedPlays = 0;  // no history row left
    int linkedPlays = 0;   // given a played tanda
    int removedTandas = 0; // played tandas left without plays

    bool changed() const {
        return relinkedPlays > 0 || removedPlays > 0 || linkedPlays > 0 ||
                removedTandas > 0;
    }
};

/// Brings the play records and played tandas in line with History. Run at
/// every startup: it is cheap when nothing is wrong, and it also repairs a
/// database changed outside TangoQ (an outside tool, a restored backup) or by
/// an older TangoQ that does not know about played tandas.
///
/// - A play whose session no longer holds its history row is moved to the
///   history session that does (matched by track and time). A play with no
///   such row, or more than one, is deleted.
/// - A play that points to a played tanda of another session is unlinked.
/// - Unlinked plays are linked to played tandas (see linkPlays()).
/// - Played tandas without plays are deleted.
RepairResult repair(const QSqlDatabase& database);

/// Links the unlinked plays of one history session (or of every session, for
/// kAllSessions) to played tandas, creating them as needed. Returns how many
/// plays were linked, or -1 on a database error.
constexpr int kAllSessions = -1;
int linkPlays(const QSqlDatabase& database, int playlistId = kAllSessions);

/// Deletes played tandas that have no plays. Returns how many, or -1 on a
/// database error.
int removeEmptyTandas(const QSqlDatabase& database);

/// Forgets what TangoQ keeps for these playlists, which are being deleted:
/// their plays and played tandas (History sessions) and their tandas (any
/// playlist). Ids are playlist ids as strings, as PlaylistDAO keeps them.
/// Returns false on a database error.
bool removePlaylists(const QSqlDatabase& database, const QStringList& playlistIds);

/// "Join with previous" copied the History rows of fromPlaylistId to
/// toPlaylistId. Moves the plays and played tandas along, and joins a tanda
/// that the two sessions split (see mergeSplitTandas()). Call it before the
/// joined session is deleted. Returns false on a database error.
bool moveSession(const QSqlDatabase& database, int fromPlaylistId, int toPlaylistId);

/// Joins played tandas of one session that the rule in the header would have
/// made one: consecutive tanda plays from the same queue tanda that point to
/// different played tandas, e.g. after two sessions were joined. Returns how
/// many plays were moved to another played tanda, or -1 on a database error.
int mergeSplitTandas(const QSqlDatabase& database, int playlistId);

/// Forgets the plays of tracks purged from the library, whose History rows
/// were removed with them, and the played tandas left empty. Track ids are
/// given as their database values. Returns false on a database error.
bool removeTrackPlays(const QSqlDatabase& database, const QVariantList& trackIds);

/// The played tandas of a History session as spans for the tanda view, by
/// History position. A played tanda whose tracks are not next to each other
/// (a track of no tanda between them) shows as one span per run, with the
/// same name and type. Span ids are derived from the played tanda and the run,
/// so they stay the same when the session is shown again.
QVector<TandaSpan> historySpans(const QSqlDatabase& database, int playlistId);

/// Saves whether a tanda of the shown History session is collapsed. The runs
/// of one played tanda (see historySpans()) are expanded and collapsed together.
void saveCollapsed(const QSqlDatabase& database,
        TandaQueueState* pState,
        const QUuid& spanId,
        bool collapsed);

/// This library's id: a UUID created once and kept in the settings table, so
/// data copied out of the library (a gig) can tell which library its track
/// ids belong to. Empty if it cannot be read or saved.
QString libraryId(const QSqlDatabase& database);

} // namespace playedtandas
