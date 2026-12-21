// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QString>
#include <QUuid>
#include <QVector>

class TandaQueueState;
enum class TandaType;

/// Edits the tandas of one list: the Auto DJ queue (AutoDJFeature) or a
/// playlist (PlaylistTandaEditor). WTandaQueueView edits through this, so the
/// same menus work in both.
class TandaEditor {
  public:
    virtual ~TandaEditor() = default;

    virtual TandaQueueState* tandaState() const = 0;
    /// Whether this is the Auto DJ queue rather than a playlist.
    virtual bool isAutoDJQueue() const {
        return false;
    }

    virtual QUuid makeTanda(const QVector<int>& oneBasedPositions,
            TandaType type,
            QString* pError = nullptr);
    virtual bool ungroupTanda(const QUuid& id);
    virtual bool changeTandaType(const QUuid& id, TandaType type);
    /// Moves the whole tanda so that it starts at this one-based position.
    virtual bool moveTanda(const QUuid& id,
            int newAnchorPosition,
            QString* pError = nullptr) = 0;
    /// Moves the tanda past the track or tanda above it.
    bool moveTandaUp(const QUuid& id, QString* pError = nullptr);
    /// Moves the tanda past the track or tanda below it.
    bool moveTandaDown(const QUuid& id, QString* pError = nullptr);
};
