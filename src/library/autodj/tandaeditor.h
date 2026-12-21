// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include <QByteArray>
#include <QString>
#include <QUuid>
#include <QVector>

#include "library/autodj/tandaqueuestate.h"
#include "track/trackid.h"

/// Edits the tandas of one list: the Auto DJ queue (AutoDJFeature) or a
/// playlist (PlaylistTandaEditor). WTandaQueueView edits through this, so the
/// same menus work in both.
class TandaEditor {
  public:
    /// A tanda on its way from one list to another: what it holds and is
    /// called, without its place in the old list.
    struct TandaCopy {
        TandaType type{TandaType::Tango};
        QString name;
        QVector<TrackId> tracks;
    };

    /// The MIME type of a tanda header drag that carries TandaCopy values.
    static const char* const kTandaMimeType;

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

    /// Adds the tandas, in order, as tandas of this list, starting at this
    /// one-based position. 0, or a position past the end, adds them at the
    /// bottom. A position inside a tanda moves to just after it, so no tanda
    /// is broken up. Returns the ids of the new tandas.
    QVector<QUuid> addTandas(const QVector<TandaCopy>& tandas,
            int oneBasedPosition,
            QString* pError = nullptr);

    static TandaCopy copyOf(const TandaSpan& span);
    static QByteArray encodeTandas(const QVector<TandaCopy>& tandas);
    /// Empty for anything that is not a list of tandas.
    static QVector<TandaCopy> decodeTandas(const QByteArray& data);

  protected:
    /// Inserts the tracks at this one-based position of the list, and brings
    /// the tanda state up to date with the list.
    virtual bool insertTracks(const QVector<TrackId>& tracks,
            int oneBasedPosition,
            QString* pError) = 0;
};
