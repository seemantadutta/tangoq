// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QObject>
#include <QSet>
#include <QSqlDatabase>

#include "track/trackid.h"

/// A performance belongs to the track, even across restarts. Without
/// the TangoQ schema the marks remain available for the current run.
class PerformanceRegistry : public QObject {
    Q_OBJECT
  public:
    static PerformanceRegistry& instance();

    bool contains(TrackId trackId) const {
        return m_trackIds.contains(trackId);
    }

    void mark(TrackId trackId);
    void unmark(TrackId trackId);

    /// Replaces the marks in memory with the ones saved in the database, and
    /// saves every change from now on.
    void attachDatabase(const QSqlDatabase& database);
    /// Stops saving changes, e.g. before the database closes. The marks in
    /// memory are kept.
    void detachDatabase();

  signals:
    // Emitted whenever the set of tagged tracks changes, so views showing the
    // performance styling can repaint.
    void performanceMarksChanged();

  private:
    PerformanceRegistry() = default;

    void save(TrackId trackId, bool marked);

    QSet<TrackId> m_trackIds;
    QSqlDatabase m_database;
};
