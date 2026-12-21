// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/tandaeditor.h"

#include <QCoreApplication>

#include "library/autodj/tandaqueuestate.h"

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("TandaEditor", text);
}

} // namespace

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
