// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/queueresume.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>
#include <utility>

#include "library/playlisttablemodel.h"
#include "library/trackset/setlogfeature.h"

namespace {
const QString kRunning = QStringLiteral("tangoq.running");
const QString kPoint = QStringLiteral("tangoq.queue.resume_point");

void writePoint(const SettingsDAO& settings, const QJsonObject& point) {
    if (!settings.setValue(kPoint,
                QString::fromUtf8(
                        QJsonDocument(point).toJson(QJsonDocument::Compact)))) {
        qWarning() << "Could not save the TangoQ resume point";
    }
}
} // namespace

void QueueResume::begin() {
    m_replayEntry = -1;
    const bool crashed = m_settings.getValue(kRunning) == QStringLiteral("1");
    m_settings.setValue(kRunning, 1);
    const auto saved = QJsonDocument::fromJson(m_settings.getValue(kPoint).toUtf8()).object();
    m_session = SetlogFeature::tangoSessionToContinue(
            m_settings.database(), QDateTime::currentDateTimeUtc());
    const QString key = m_session < 0 ? QString()
                                      : SetlogFeature::sessionKey(m_settings.database(), m_session);
    if (key.isEmpty() || saved.value(QStringLiteral("session")).toString() != key) {
        clear();
        QSqlQuery query(m_settings.database());
        if (!query.exec(QStringLiteral("DELETE FROM tangoq_performance"))) {
            qWarning() << "Could not clear previous session performances";
        }
        if (!query.exec(QStringLiteral("UPDATE library SET played=0 WHERE played>0"))) {
            qWarning() << "Could not clear played flags";
        }
        return;
    }
    m_restoreLive = crashed && saved.value(QStringLiteral("live")).toBool();
    if (!crashed) {
        setLive(false);
    }
}

QueueResume::Point QueueResume::resolve(const PlaylistTableModel& model) {
    if (m_session < 0) {
        return {};
    }
    const auto saved = QJsonDocument::fromJson(m_settings.getValue(kPoint).toUtf8()).object();
    const int entry = saved.value(QStringLiteral("entry")).toInt(-1);
    const int guess = saved.value(QStringLiteral("row")).toInt(-1);
    const int trackId = saved.value(QStringLiteral("track")).toInt(-1);
    if (entry < 0 || guess < 0 || trackId < 0 ||
            !saved.value(QStringLiteral("waiting")).isBool()) {
        clear();
        return {};
    }
    const TrackId track{QVariant(trackId)};
    int row = model.rowForStableRowId(entry);
    if (row < 0 || model.getTrackId(model.index(row, 0)) != track) {
        // If the entry was removed, prefer the nearest remaining copy.
        row = -1;
        for (int i = 0; i < model.rowCount(); ++i) {
            if (model.getTrackId(model.index(i, 0)) == track &&
                    (row < 0 || std::abs(i - guess) < std::abs(row - guess))) {
                row = i;
            }
        }
    }
    if (row < 0) {
        clear();
        return {};
    }
    if (!saved.value(QStringLiteral("waiting")).toBool() && model.stableRowId(row) == entry) {
        m_replayEntry = entry;
    }
    return {row, m_restoreLive};
}

bool QueueResume::consumeReplay(const PlaylistTableModel& model, int row, int session) {
    const int entry = std::exchange(m_replayEntry, -1);
    if (entry < 0 || session != m_session || model.stableRowId(row) != entry) {
        return false;
    }
    // History may have changed since the deck was restored. Only continue
    // a play if it still occupies the last row of the same session.
    QSqlQuery last(m_settings.database());
    last.prepare(QStringLiteral(
            "SELECT track_id FROM PlaylistTracks "
            "WHERE playlist_id=? ORDER BY position DESC LIMIT 1"));
    last.addBindValue(session);
    return last.exec() && last.next() &&
            TrackId(last.value(0)) == model.getTrackId(model.index(row, 0));
}

void QueueResume::finish() const {
    m_settings.setValue(kRunning, 0);
}

void QueueResume::clear() {
    m_replayEntry = -1;
    m_session = -1;
    m_settings.setValue(kPoint, QStringLiteral("{}"));
}

void QueueResume::save(const PlaylistTableModel& model,
        int row,
        int session,
        bool live,
        bool waiting) {
    const int entry = model.stableRowId(row);
    const TrackId track = model.getTrackId(model.index(row, 0));
    if (entry < 0 || !track.isValid() || session < 0) {
        clear();
        return;
    }
    m_session = session;
    if (!waiting) {
        // History already updated the in-memory play counter. Flush its flag
        // now, even if a crash prevents the usual save on deck unload.
        QSqlQuery query(m_settings.database());
        query.prepare(QStringLiteral("UPDATE library SET played=1 WHERE id=?"));
        query.addBindValue(track.toVariant());
        if (!query.exec()) {
            qWarning() << "Could not save the played flag";
        }
    }
    const QString key = SetlogFeature::sessionKey(m_settings.database(), session);
    writePoint(m_settings,
            {{QStringLiteral("session"), key},
                    {QStringLiteral("entry"), entry},
                    {QStringLiteral("track"), track.toVariant().toInt()},
                    {QStringLiteral("row"), row},
                    {QStringLiteral("waiting"), waiting},
                    {QStringLiteral("live"), live}});
}

void QueueResume::waitFor(const PlaylistTableModel& model, int row, bool live) {
    if (m_session >= 0) {
        save(model, row, m_session, live, true);
    }
}

void QueueResume::setLive(bool live) const {
    if (m_session >= 0) {
        auto point = QJsonDocument::fromJson(m_settings.getValue(kPoint).toUtf8()).object();
        point.insert(QStringLiteral("live"), live);
        writePoint(m_settings, point);
    }
}
