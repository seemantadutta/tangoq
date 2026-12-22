// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/performanceregistry.h"

#include <QSqlQuery>

#include "library/basetracktablemodel.h"
#include "moc_performanceregistry.cpp"

PerformanceRegistry& PerformanceRegistry::instance() {
    static PerformanceRegistry instance;
    return instance;
}

void PerformanceRegistry::bindQueue(BaseTrackTableModel* queue) {
    if (queue == m_queue) {
        return;
    }
    if (m_queue) {
        disconnect(m_queue, nullptr, this, nullptr);
    }
    m_rows.clear();
    m_queue = queue;
    if (queue) {
        connect(queue, &QAbstractItemModel::rowsInserted, this, &PerformanceRegistry::reanchor);
        connect(queue, &QAbstractItemModel::rowsRemoved, this, &PerformanceRegistry::reanchor);
        connect(queue, &QAbstractItemModel::modelReset, this, &PerformanceRegistry::reanchor);
    }
}

void PerformanceRegistry::attachDatabase(const QSqlDatabase& database, BaseTrackTableModel* queue) {
    bindQueue(queue);
    m_rows.clear();
    QSqlQuery query(database);
    // Entry ids can be reused after clearing the queue.
    if (!query.exec(QStringLiteral(
                "CREATE TRIGGER IF NOT EXISTS tangoq_performance_removed AFTER "
                "DELETE ON PlaylistTracks "
                "BEGIN DELETE FROM tangoq_performance WHERE entry_id=OLD.id; "
                "END")) ||
            !query.exec(
                    QStringLiteral("SELECT entry_id, pause_before, pause_after "
                                   "FROM tangoq_performance"))) {
        qWarning() << "Performance marks will only last for this run";
        return;
    }
    m_database = database;
    while (query.next()) {
        const int entry = query.value(0).toInt();
        const int row = queue->rowForStableRowId(entry);
        if (row >= 0) {
            m_rows.insert(row,
                    Mark{entry,
                            queue->getTrackId(queue->index(row, 0)),
                            query.value(1).toBool(),
                            query.value(2).toBool()});
        }
    }
    emit performanceMarksChanged();
}

void PerformanceRegistry::detachDatabase() {
    m_database = QSqlDatabase();
    bindQueue(nullptr);
    m_rows.clear();
    m_deckRows.clear();
}

void PerformanceRegistry::reanchor() {
    if (m_rows.isEmpty()) {
        return;
    }
    // A rebuild briefly empties the model. The deletion trigger tells us
    // which entries actually disappeared, including a clear followed by reuse.
    QHash<int, Mark> rows;
    for (auto it = m_rows.cbegin(); it != m_rows.cend(); ++it) {
        const auto& mark = it.value();
        if (m_database.isValid()) {
            QSqlQuery query(m_database);
            query.prepare(QStringLiteral("SELECT 1 FROM tangoq_performance WHERE entry_id=?"));
            query.addBindValue(mark.entry);
            if (query.exec() && !query.next()) {
                continue;
            }
        }
        const int row = m_queue->rowForStableRowId(mark.entry);
        if (row >= 0 && m_queue->getTrackId(m_queue->index(row, 0)) == mark.track) {
            rows.insert(row, mark);
        } else if (!m_queue->rowCount()) {
            rows.insert(it.key(), mark);
        }
    }
    m_rows = std::move(rows);
    emit performanceMarksChanged();
}

void PerformanceRegistry::clear() {
    if (m_database.isValid() &&
            !QSqlQuery(m_database).exec(QStringLiteral("DELETE FROM tangoq_performance"))) {
        qWarning() << "Could not clear session performances";
    }
    m_rows.clear();
    emit performanceMarksChanged();
}

void PerformanceRegistry::save(const Mark& mark) {
    if (!m_database.isValid()) {
        return;
    }
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO tangoq_performance "
            "(entry_id, pause_before, pause_after) VALUES (?, ?, ?)"));
    query.addBindValue(mark.entry);
    query.addBindValue(mark.before);
    query.addBindValue(mark.after);
    if (!query.exec()) {
        qWarning() << "Could not save performance" << mark.entry;
    }
}

void PerformanceRegistry::mark(BaseTrackTableModel* queue, int row) {
    bindQueue(queue);
    const int entry = queue->stableRowId(row);
    if (entry < 0 || m_rows.contains(row)) {
        return;
    }
    const Mark mark{entry, queue->getTrackId(queue->index(row, 0)), true, true};
    m_rows.insert(row, mark);
    save(mark);
    emit performanceMarksChanged();
}

void PerformanceRegistry::unmark(int row) {
    if (!m_rows.contains(row)) {
        return;
    }
    const auto mark = m_rows.take(row);
    if (m_database.isValid()) {
        QSqlQuery query(m_database);
        query.prepare(QStringLiteral("DELETE FROM tangoq_performance WHERE entry_id=?"));
        query.addBindValue(mark.entry);
        if (!query.exec()) {
            qWarning() << "Could not remove performance" << mark.entry;
        }
    }
    emit performanceMarksChanged();
}

void PerformanceRegistry::unmarkTrack(TrackId track) {
    const auto rows = m_rows.keys();
    for (int row : rows) {
        if (contains(row, track)) {
            unmark(row);
        }
    }
}

bool PerformanceRegistry::contains(const BaseTrackTableModel* queue, int row) const {
    return m_queue == queue && m_rows.contains(row);
}

bool PerformanceRegistry::contains(int row, TrackId track) const {
    const auto it = m_rows.constFind(row);
    return it != m_rows.cend() && it->track == track;
}

bool PerformanceRegistry::pausesAfter(const BaseTrackTableModel* queue, int row) const {
    if (queue != m_queue || row < 0) {
        return false;
    }
    const auto here = m_rows.constFind(row);
    const auto next = m_rows.constFind(row + 1);
    return (here != m_rows.cend() && here->after) || (next != m_rows.cend() && next->before);
}

void PerformanceRegistry::consumePause(const BaseTrackTableModel* queue, int row) {
    if (!pausesAfter(queue, row)) {
        return;
    }
    for (int owner : {row, row + 1}) {
        auto it = m_rows.find(owner);
        if (it != m_rows.end()) {
            (owner == row ? it->after : it->before) = false;
            save(it.value());
        }
    }
    emit performanceMarksChanged();
}

void PerformanceRegistry::setDeckRows(const QHash<QString, int>& rows) {
    if (m_deckRows != rows) {
        m_deckRows = rows;
        emit deckMarksChanged();
    }
}

bool PerformanceRegistry::onDeck(const QString& group, TrackId track) const {
    return contains(m_deckRows.value(group, -1), track);
}
