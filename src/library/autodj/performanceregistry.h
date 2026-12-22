// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSqlDatabase>

#include "track/trackid.h"

class BaseTrackTableModel;

// Performance pauses belong to the performance entry. An announcement at
// the same boundary has its own lifetime in the queue's explicit pause map.
class PerformanceRegistry : public QObject {
    Q_OBJECT
  public:
    static PerformanceRegistry& instance();
    void attachDatabase(const QSqlDatabase& database, BaseTrackTableModel* queue);
    void detachDatabase();
    void clear();
    void mark(BaseTrackTableModel* queue, int row);
    void unmark(int row);
    void unmarkTrack(TrackId track);
    bool contains(const BaseTrackTableModel* queue, int row) const;
    bool contains(int row, TrackId track) const;
    bool pausesAfter(const BaseTrackTableModel* queue, int row) const;
    void consumePause(const BaseTrackTableModel* queue, int row);
    void setDeckRows(const QHash<QString, int>& rows);
    bool onDeck(const QString& group, TrackId track) const;

  signals:
    void performanceMarksChanged();
    void deckMarksChanged();

  private:
    PerformanceRegistry() = default;
    struct Mark {
        int entry;
        TrackId track;
        bool before;
        bool after;
    };
    void bindQueue(BaseTrackTableModel* queue);
    void reanchor();
    void save(const Mark& mark);
    QPointer<BaseTrackTableModel> m_queue;
    QHash<int, Mark> m_rows;
    QHash<QString, int> m_deckRows;
    QSqlDatabase m_database;
};
