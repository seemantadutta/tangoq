// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QUuid>
#include <QVector>
#include <functional>

#include "preferences/usersettings.h"
#include "track/trackid.h"

enum class TandaType {
    Tango,
    Vals,
    Milonga,
    NuevoAlternative,
};

struct TandaSpan {
    QUuid id;
    TandaType type{TandaType::Tango};
    QString name;
    QVector<TrackId> members;
    // One-based position in the underlying Auto DJ playlist.
    int anchorPosition{0};
    bool collapsed{true};
    // In History: the row id of the played tanda. 0 elsewhere.
    qint64 playedTandaId{0};
};

/// Optional grouping metadata for the otherwise-flat Auto DJ queue.
///
/// Track IDs are intentionally stored as an ordered occurrence sequence. The
/// anchor disambiguates repeated tracks while the queue is unchanged; restore
/// refuses to guess when the same sequence occurs more than once.
class TandaQueueState : public QObject {
    Q_OBJECT

  public:
    explicit TandaQueueState(UserSettingsPointer pConfig, QObject* pParent = nullptr);

    const QVector<TandaSpan>& spans() const {
        return m_spans;
    }
    const QVector<TrackId>& queueSnapshot() const {
        return m_queueSnapshot;
    }

    /// Keeps the tandas in the database, as the tandas of this playlist (the
    /// Auto DJ queue), rather than in the settings file. Call before restore().
    void attachDatabase(const QSqlDatabase& database, int playlistId);

    /// Loads persisted spans and validates them against queue. With a
    /// database attached, the first restore takes the tandas TangoQ 1.0.3
    /// kept in the settings file.
    void restore(const QVector<TrackId>& queue);
    /// Shows these spans over a list that is not edited here, such as a
    /// History session. Nothing is saved.
    void showSpans(const QVector<TrackId>& list, QVector<TandaSpan> spans);
    /// Reconciles an ordinary (not an explicit whole-tanda move) queue edit.
    void reconcileQueue(const QVector<TrackId>& queue);

    QUuid classify(const QVector<int>& oneBasedPositions,
            TandaType type,
            QString* pError = nullptr);
    bool ungroup(const QUuid& id);
    bool changeType(const QUuid& id, TandaType type);
    /// Sets a custom display name; an empty name reverts to the auto type label.
    bool setName(const QUuid& id, const QString& name);
    bool setCollapsed(const QUuid& id, bool collapsed);
    /// As setCollapsed(), when TangoQ does it rather than the DJ. The lists then
    /// keep their selection and the rows they show.
    bool setCollapsedByTangoQ(const QUuid& id, bool collapsed);

    const TandaSpan* spanById(const QUuid& id) const;
    const TandaSpan* spanAtPosition(int oneBasedPosition) const;

    /// Dissolution hooks used before ordinary queue operations.
    int dissolveForRemoval(const QVector<int>& oneBasedPositions);
    int dissolveForInsertion(int oneBasedPosition);
    /// Call before tracks are added at a known position. Beside the same track,
    /// the list alone does not tell which one is new.
    void expectInsertionAt(int oneBasedPosition);
    int dissolveForIndividualMove(int oldPosition, int newPosition);
    int dissolveForReorder(const QVector<int>& oneBasedPositions);

    /// Updates the snapshot and span anchors after the DAO atomically moved the
    /// complete block. This is the sole move path that preserves a tanda.
    bool applyWholeTandaMove(const QUuid& id, int newAnchorPosition);

    static QString typeToString(TandaType type);
    static bool typeFromString(const QString& value, TandaType* pType);

    /// Copies the tandas of one playlist to another that holds the same tracks
    /// in the same order, e.g. a duplicated playlist. Each copy gets a new id.
    static bool copyListTandas(const QSqlDatabase& database,
            int fromPlaylistId,
            int toPlaylistId);

  signals:
    void spansChanged();
    void collapsedChanged(const QUuid& id, bool collapsed);
    /// Around a change by setCollapsedByTangoQ().
    void aboutToCollapseByTangoQ();
    void collapsedByTangoQ(const QUuid& id, bool collapsed);

  private:
    static bool sequenceMatches(const QVector<TrackId>& queue,
            int zeroBasedStart,
            const QVector<TrackId>& members);
    static QVector<int> matchingStarts(
            const QVector<TrackId>& queue, const QVector<TrackId>& members);
    static bool rangesOverlap(int firstStart,
            int firstLength,
            int secondStart,
            int secondLength);

    bool usesDatabase() const;
    QVector<TandaSpan> readSettings() const;
    bool readDatabase(QVector<TandaSpan>* pSpans) const;
    void save();
    void saveToDatabase();
    void sortSpans();
    int indexById(const QUuid& id) const;
    int dissolveIf(const std::function<bool(const TandaSpan&)>& predicate);
    /// The zero-based place where tracks were added to get this queue, or -1
    /// when something else changed too.
    int insertionStart(const QVector<TrackId>& queue, int expectedPosition) const;

    UserSettingsPointer m_pConfig;
    QSqlDatabase m_database;
    int m_playlistId{-1};
    QVector<TandaSpan> m_spans;
    QVector<TrackId> m_queueSnapshot;
    bool m_preserveUnchangedSpansOnNextReconcile{false};
    // Where the next tracks are added, or 0 when that is not known.
    int m_expectedInsertion{0};
};
