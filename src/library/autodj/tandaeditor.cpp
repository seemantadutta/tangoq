// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/tandaeditor.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("TandaEditor", text);
}

} // namespace

const char* const TandaEditor::kTandaMimeType = "application/x-tangoq-tandas";

QUuid TandaEditor::makeTanda(
        const QVector<int>& oneBasedPositions, TandaType type, QString* pError) {
    return tandaState()->classify(oneBasedPositions, type, pError);
}

bool TandaEditor::ungroupTanda(const QUuid& id) {
    return tandaState()->ungroup(id);
}

bool TandaEditor::changeTandaType(const QUuid& id, TandaType type) {
    return tandaState()->changeType(id, type);
}

bool TandaEditor::moveTandaUp(const QUuid& id, QString* pError) {
    const TandaQueueState* pState = tandaState();
    const TandaSpan* pSpan = pState->spanById(id);
    if (!pSpan || pSpan->anchorPosition <= 1) {
        if (pError) {
            *pError = isAutoDJQueue()
                    ? tr("The tanda is already at the top of the queue.")
                    : tr("The tanda is already at the top of the playlist.");
        }
        return false;
    }
    int destination = pSpan->anchorPosition - 1;
    if (const TandaSpan* pPrevious = pState->spanAtPosition(destination)) {
        destination = pPrevious->anchorPosition;
    }
    return moveTanda(id, destination, pError);
}

bool TandaEditor::moveTandaDown(const QUuid& id, QString* pError) {
    const TandaQueueState* pState = tandaState();
    const TandaSpan* pSpan = pState->spanById(id);
    if (!pSpan) {
        if (pError) {
            *pError = tr("That tanda is no longer there.");
        }
        return false;
    }
    const int after = pSpan->anchorPosition + static_cast<int>(pSpan->members.size());
    if (after > pState->queueSnapshot().size()) {
        if (pError) {
            *pError = isAutoDJQueue()
                    ? tr("The tanda is already at the bottom of the queue.")
                    : tr("The tanda is already at the bottom of the playlist.");
        }
        return false;
    }
    int destination = pSpan->anchorPosition + 1;
    if (const TandaSpan* pNext = pState->spanAtPosition(after)) {
        destination = pSpan->anchorPosition + static_cast<int>(pNext->members.size());
    }
    return moveTanda(id, destination, pError);
}

QVector<QUuid> TandaEditor::addTandas(
        const QVector<TandaCopy>& tandas, int oneBasedPosition, QString* pError) {
    QVector<QUuid> added;
    TandaQueueState* pState = tandaState();
    int position = oneBasedPosition;
    QVector<int> positions;
    for (const TandaCopy& tanda : tandas) {
        if (tanda.tracks.isEmpty()) {
            continue;
        }
        const int size = static_cast<int>(pState->queueSnapshot().size());
        if (position <= 0 || position > size) {
            position = size + 1;
        } else if (const TandaSpan* pSpan = pState->spanAtPosition(position)) {
            if (pSpan->anchorPosition < position) {
                position = pSpan->anchorPosition + static_cast<int>(pSpan->members.size());
            }
        }
        if (!insertTracks(tanda.tracks, position, pError)) {
            break;
        }
        positions.clear();
        positions.reserve(tanda.tracks.size());
        for (int offset = 0; offset < tanda.tracks.size(); ++offset) {
            positions.append(position + offset);
        }
        const QUuid id = pState->classify(positions, tanda.type, pError);
        if (id.isNull()) {
            break;
        }
        if (!tanda.name.isEmpty()) {
            pState->setName(id, tanda.name);
        }
        added.append(id);
        position += static_cast<int>(tanda.tracks.size());
    }
    return added;
}

TandaEditor::TandaCopy TandaEditor::copyOf(const TandaSpan& span) {
    TandaCopy copy;
    copy.type = span.type;
    copy.name = span.name;
    copy.tracks = span.members;
    return copy;
}

QByteArray TandaEditor::encodeTandas(const QVector<TandaCopy>& tandas) {
    QJsonArray array;
    for (const TandaCopy& tanda : tandas) {
        QJsonArray tracks;
        for (const TrackId& trackId : tanda.tracks) {
            tracks.append(trackId.toVariant().toLongLong());
        }
        QJsonObject object;
        object.insert(QStringLiteral("type"), TandaQueueState::typeToString(tanda.type));
        object.insert(QStringLiteral("name"), tanda.name);
        object.insert(QStringLiteral("tracks"), tracks);
        array.append(object);
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QVector<TandaEditor::TandaCopy> TandaEditor::decodeTandas(const QByteArray& data) {
    QVector<TandaCopy> tandas;
    const QJsonDocument document = QJsonDocument::fromJson(data);
    if (!document.isArray()) {
        return tandas;
    }
    const QJsonArray array = document.array();
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        TandaCopy tanda;
        if (!TandaQueueState::typeFromString(
                    object.value(QStringLiteral("type")).toString(), &tanda.type)) {
            tanda.type = TandaType::Tango;
        }
        tanda.name = object.value(QStringLiteral("name")).toString();
        const QJsonArray tracks = object.value(QStringLiteral("tracks")).toArray();
        for (const QJsonValue& track : tracks) {
            const TrackId trackId(QVariant(track.toVariant().toLongLong()));
            if (trackId.isValid()) {
                tanda.tracks.append(trackId);
            }
        }
        if (!tanda.tracks.isEmpty()) {
            tandas.append(tanda);
        }
    }
    return tandas;
}
