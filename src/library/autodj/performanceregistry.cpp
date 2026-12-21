// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/performanceregistry.h"

#include <QSqlError>
#include <QSqlQuery>

#include "moc_performanceregistry.cpp"

// static
PerformanceRegistry& PerformanceRegistry::instance() {
    static PerformanceRegistry s_instance;
    return s_instance;
}

void PerformanceRegistry::mark(TrackId trackId) {
    if (!trackId.isValid() || m_trackIds.contains(trackId)) {
        return;
    }
    m_trackIds.insert(trackId);
    save(trackId, true);
    emit performanceMarksChanged();
}

void PerformanceRegistry::unmark(TrackId trackId) {
    if (m_trackIds.remove(trackId)) {
        save(trackId, false);
        emit performanceMarksChanged();
    }
}

void PerformanceRegistry::attachDatabase(const QSqlDatabase& database) {
    m_database = database;
    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral("SELECT track_id FROM tangoq_performance"))) {
        qWarning() << "Performance marks will not be saved:" << query.lastError().text();
        m_database = QSqlDatabase();
        return;
    }
    QSet<TrackId> trackIds;
    while (query.next()) {
        const TrackId trackId(query.value(0));
        if (trackId.isValid()) {
            trackIds.insert(trackId);
        }
    }
    m_trackIds = std::move(trackIds);
    emit performanceMarksChanged();
}

void PerformanceRegistry::detachDatabase() {
    m_database = QSqlDatabase();
}

void PerformanceRegistry::save(TrackId trackId, bool marked) {
    if (!m_database.isValid()) {
        return;
    }
    QSqlQuery query(m_database);
    query.prepare(marked
                    ? QStringLiteral(
                              "INSERT OR IGNORE INTO tangoq_performance (track_id) VALUES (:id)")
                    : QStringLiteral("DELETE FROM tangoq_performance WHERE track_id = :id"));
    query.bindValue(QStringLiteral(":id"), trackId.toVariant());
    if (!query.exec()) {
        // The mark still applies for this session.
        qWarning() << "Could not save the performance mark for track" << trackId
                   << query.lastError().text();
    }
}
