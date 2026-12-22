// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include "library/dao/settingsdao.h"

class PlaylistTableModel;

/// Saved queue entries are scoped to a History session. The ordinary Auto DJ
/// cursor points past the playing track, so it cannot itself be the checkpoint.
class QueueResume {
  public:
    struct Point {
        int row = -1;
        bool live = false;
    };

    explicit QueueResume(const QSqlDatabase& database)
            : m_settings(database) {
    }
    // Decide before the library caches played flags. Resolve the entry once
    // the queue model and both decks are available.
    void begin();
    Point resolve(const PlaylistTableModel& model);
    // Only the first start of the exact interrupted entry continues a play.
    bool consumeReplay(const PlaylistTableModel& model, int row, int session);
    void finish() const;
    void save(const PlaylistTableModel& model, int row, int session, bool live, bool waiting);
    void waitFor(const PlaylistTableModel& model, int row, bool live);
    void setLive(bool live) const;
    void clear();

  private:
    SettingsDAO m_settings;
    int m_session = -1;
    int m_replayEntry = -1;
    bool m_restoreLive = false;
};
