// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/tandaqueuestate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QtDebug>
#include <algorithm>
#include <utility>

#include "library/dao/settingsdao.h"
#include "moc_tandaqueuestate.cpp"

namespace {

const ConfigKey kTandaStateConfigKey(
        QStringLiteral("[TangoMode]"), QStringLiteral("AutoDjTandasV1"));
constexpr int kSerializationVersion = 1;
// Set once the 1.0.3 settings value has been taken into the database.
const QString kImportedKey = QStringLiteral("tangoq.queue_tandas.imported");

void setError(QString* pError, const QString& error) {
    if (pError) {
        *pError = error;
    }
}

} // namespace

TandaQueueState::TandaQueueState(UserSettingsPointer pConfig, QObject* pParent)
        : QObject(pParent),
          m_pConfig(std::move(pConfig)) {
}

QString TandaQueueState::typeToString(TandaType type) {
    switch (type) {
    case TandaType::Tango:
        return QStringLiteral("tango");
    case TandaType::Vals:
        return QStringLiteral("vals");
    case TandaType::Milonga:
        return QStringLiteral("milonga");
    case TandaType::NuevoAlternative:
        return QStringLiteral("nuevoAlternative");
    }
    DEBUG_ASSERT(false);
    return QStringLiteral("tango");
}

bool TandaQueueState::typeFromString(const QString& value, TandaType* pType) {
    if (value == QStringLiteral("tango")) {
        *pType = TandaType::Tango;
    } else if (value == QStringLiteral("vals")) {
        *pType = TandaType::Vals;
    } else if (value == QStringLiteral("milonga")) {
        *pType = TandaType::Milonga;
    } else if (value == QStringLiteral("nuevoAlternative")) {
        *pType = TandaType::NuevoAlternative;
    } else {
        return false;
    }
    return true;
}

bool TandaQueueState::sequenceMatches(const QVector<TrackId>& queue,
        int zeroBasedStart,
        const QVector<TrackId>& members) {
    if (zeroBasedStart < 0 || members.isEmpty() ||
            zeroBasedStart + members.size() > queue.size()) {
        return false;
    }
    for (int index = 0; index < members.size(); ++index) {
        if (queue.at(zeroBasedStart + index) != members.at(index)) {
            return false;
        }
    }
    return true;
}

QVector<int> TandaQueueState::matchingStarts(
        const QVector<TrackId>& queue, const QVector<TrackId>& members) {
    QVector<int> matches;
    for (int start = 0; start + members.size() <= queue.size(); ++start) {
        if (sequenceMatches(queue, start, members)) {
            matches.append(start);
        }
    }
    return matches;
}

bool TandaQueueState::rangesOverlap(int firstStart,
        int firstLength,
        int secondStart,
        int secondLength) {
    return firstStart < secondStart + secondLength &&
            secondStart < firstStart + firstLength;
}

void TandaQueueState::attachDatabase(const QSqlDatabase& database, int playlistId) {
    m_database = database;
    m_playlistId = playlistId;
}

bool TandaQueueState::usesDatabase() const {
    return m_database.isValid() && m_playlistId > 0;
}

QVector<TandaSpan> TandaQueueState::readSettings() const {
    if (!m_pConfig) {
        return {};
    }
    const QString serialized =
            m_pConfig->getValue(kTandaStateConfigKey, QString());
    if (serialized.isEmpty()) {
        return {};
    }
    QJsonParseError parseError;
    const QJsonDocument document =
            QJsonDocument::fromJson(serialized.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject() ||
            document.object().value(QStringLiteral("version")).toInt() !=
                    kSerializationVersion) {
        qWarning() << "Discarding malformed Auto DJ tanda state:" << parseError.errorString();
        return {};
    }
    QVector<TandaSpan> spans;
    const QJsonArray serializedSpans =
            document.object().value(QStringLiteral("spans")).toArray();
    for (const QJsonValue& value : serializedSpans) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject object = value.toObject();
        TandaSpan span;
        span.id = QUuid(object.value(QStringLiteral("id")).toString());
        span.name = object.value(QStringLiteral("name")).toString();
        span.anchorPosition = object.value(QStringLiteral("anchor")).toInt();
        span.collapsed = object.value(QStringLiteral("collapsed")).toBool();
        if (!typeFromString(object.value(QStringLiteral("type")).toString(),
                    &span.type)) {
            continue;
        }
        const QJsonArray members = object.value(QStringLiteral("members")).toArray();
        for (const QJsonValue& member : members) {
            span.members.append(TrackId(member.toVariant()));
        }
        spans.append(std::move(span));
    }
    return spans;
}

bool TandaQueueState::readDatabase(QVector<TandaSpan>* pSpans) const {
    QSqlQuery tandas(m_database);
    tandas.prepare(QStringLiteral(
            "SELECT id, type, name, anchor_position, collapsed "
            "FROM tangoq_list_tanda WHERE playlist_id = :playlist_id "
            "ORDER BY anchor_position"));
    tandas.bindValue(QStringLiteral(":playlist_id"), m_playlistId);
    if (!tandas.exec()) {
        qWarning() << "Cannot read the Auto DJ tandas:" << tandas.lastError().text();
        return false;
    }
    while (tandas.next()) {
        TandaSpan span;
        span.id = QUuid(tandas.value(0).toString());
        const int type = tandas.value(1).toInt();
        if (type < static_cast<int>(TandaType::Tango) ||
                type > static_cast<int>(TandaType::NuevoAlternative)) {
            continue;
        }
        span.type = static_cast<TandaType>(type);
        span.name = tandas.value(2).toString();
        span.anchorPosition = tandas.value(3).toInt();
        span.collapsed = tandas.value(4).toBool();
        QSqlQuery members(m_database);
        members.prepare(QStringLiteral(
                "SELECT track_id FROM tangoq_list_tanda_track "
                "WHERE tanda_id = :tanda_id ORDER BY member_index"));
        members.bindValue(QStringLiteral(":tanda_id"),
                span.id.toString(QUuid::WithoutBraces));
        if (!members.exec()) {
            qWarning() << "Cannot read the Auto DJ tandas:" << members.lastError().text();
            return false;
        }
        while (members.next()) {
            span.members.append(TrackId(members.value(0)));
        }
        pSpans->append(std::move(span));
    }
    return true;
}

void TandaQueueState::restore(const QVector<TrackId>& queue) {
    m_queueSnapshot = queue;
    m_spans.clear();

    // The tandas live in the database. The first time, they are taken from
    // the settings file, where TangoQ 1.0.3 kept them; that value is then
    // left as it is, for a DJ who goes back to 1.0.3.
    QVector<TandaSpan> candidates;
    bool importFromSettings = false;
    if (usesDatabase()) {
        // Only the queue has a settings file to import from: a playlist's
        // tandas must not use up the queue's one-time import.
        importFromSettings = m_pConfig &&
                SettingsDAO(m_database).getValue(kImportedKey) != QStringLiteral("1");
        if (!readDatabase(&candidates)) {
            // E.g. the TangoQ tables do not exist: keep using the settings.
            m_database = QSqlDatabase();
            importFromSettings = false;
            candidates = readSettings();
        } else if (importFromSettings && candidates.isEmpty()) {
            candidates = readSettings();
        }
    } else {
        candidates = readSettings();
    }

    for (TandaSpan& span : candidates) {
        if (span.id.isNull() || span.anchorPosition <= 0 || span.members.isEmpty() ||
                std::any_of(span.members.cbegin(),
                        span.members.cend(),
                        [](TrackId trackId) { return !trackId.isValid(); })) {
            continue;
        }

        int restoredStart = span.anchorPosition - 1;
        if (!sequenceMatches(queue, restoredStart, span.members)) {
            const QVector<int> matches = matchingStarts(queue, span.members);
            if (matches.size() != 1) {
                qWarning() << "Discarding ambiguous or unmatched Auto DJ tanda" << span.id;
                continue;
            }
            restoredStart = matches.first();
        }

        bool overlaps = false;
        for (const TandaSpan& accepted : std::as_const(m_spans)) {
            if (rangesOverlap(restoredStart,
                        span.members.size(),
                        accepted.anchorPosition - 1,
                        accepted.members.size())) {
                overlaps = true;
                break;
            }
        }
        if (overlaps) {
            qWarning() << "Discarding overlapping Auto DJ tanda" << span.id;
            continue;
        }
        span.anchorPosition = restoredStart + 1;
        m_spans.append(std::move(span));
    }
    sortSpans();
    save();
    if (importFromSettings && usesDatabase()) {
        SettingsDAO(m_database).setValue(kImportedKey, QStringLiteral("1"));
    }
    emit spansChanged();
}

void TandaQueueState::showSpans(const QVector<TrackId>& list, QVector<TandaSpan> spans) {
    m_queueSnapshot = list;
    m_spans = std::move(spans);
    sortSpans();
    emit spansChanged();
}

void TandaQueueState::expectInsertionAt(int oneBasedPosition) {
    m_expectedInsertion = oneBasedPosition;
}

int TandaQueueState::insertionStart(
        const QVector<TrackId>& queue, int expectedPosition) const {
    const int oldSize = static_cast<int>(m_queueSnapshot.size());
    const int added = static_cast<int>(queue.size()) - oldSize;
    if (added <= 0) {
        return -1;
    }
    const auto fits = [&](int start) {
        return std::equal(m_queueSnapshot.cbegin(),
                       m_queueSnapshot.cbegin() + start,
                       queue.cbegin()) &&
                std::equal(m_queueSnapshot.cbegin() + start,
                        m_queueSnapshot.cend(),
                        queue.cbegin() + start + added);
    };
    const int expected = expectedPosition - 1;
    if (expected >= 0 && expected <= oldSize && fits(expected)) {
        return expected;
    }
    // The last place where the tracks can have been added.
    int last = 0;
    while (last < oldSize && m_queueSnapshot.at(last) == queue.at(last)) {
        ++last;
    }
    if (!fits(last)) {
        return -1;
    }
    // Next to the same tracks, an earlier place gives the same list. Take the
    // nearest one that is not inside a tanda.
    for (int start = last;; --start) {
        if (std::none_of(m_spans.cbegin(), m_spans.cend(), [start](const TandaSpan& span) {
                return span.anchorPosition - 1 < start &&
                        start < span.anchorPosition - 1 + span.members.size();
            })) {
            return start;
        }
        if (start == 0 || m_queueSnapshot.at(start - 1) != queue.at(start - 1 + added)) {
            return last;
        }
    }
}

void TandaQueueState::reconcileQueue(const QVector<TrackId>& queue) {
    const int expectedInsertion = std::exchange(m_expectedInsertion, 0);
    if (queue == m_queueSnapshot) {
        m_preserveUnchangedSpansOnNextReconcile = false;
        return;
    }

    if (m_preserveUnchangedSpansOnNextReconcile) {
        m_preserveUnchangedSpansOnNextReconcile = false;
        QVector<TandaSpan> surviving;
        for (const TandaSpan& span : std::as_const(m_spans)) {
            if (sequenceMatches(queue, span.anchorPosition - 1, span.members)) {
                surviving.append(span);
            }
        }
        const bool changed = surviving.size() != m_spans.size();
        m_spans = std::move(surviving);
        m_queueSnapshot = queue;
        if (changed) {
            save();
            emit spansChanged();
        }
        return;
    }

    const int insertedAt = insertionStart(queue, expectedInsertion);
    // The common queue operation is an append. It cannot alter membership of
    // an existing span and must not accidentally reclassify anything.
    if ((insertedAt < 0 || insertedAt == m_queueSnapshot.size()) &&
            queue.size() >= m_queueSnapshot.size() &&
            std::equal(m_queueSnapshot.cbegin(),
                    m_queueSnapshot.cend(),
                    queue.cbegin())) {
        m_queueSnapshot = queue;
        return;
    }

    int prefix = 0;
    while (prefix < m_queueSnapshot.size() && prefix < queue.size() &&
            m_queueSnapshot.at(prefix) == queue.at(prefix)) {
        ++prefix;
    }
    int suffix = 0;
    while (suffix < m_queueSnapshot.size() - prefix &&
            suffix < queue.size() - prefix &&
            m_queueSnapshot.at(m_queueSnapshot.size() - 1 - suffix) ==
                    queue.at(queue.size() - 1 - suffix)) {
        ++suffix;
    }
    if (insertedAt >= 0) {
        prefix = insertedAt;
        suffix = m_queueSnapshot.size() - insertedAt;
    }
    const int oldChangeStart = prefix;
    const int oldChangeEnd = m_queueSnapshot.size() - suffix;
    const int newChangeEnd = queue.size() - suffix;
    const int sizeDelta = queue.size() - m_queueSnapshot.size();

    QVector<TandaSpan> surviving;
    for (TandaSpan span : std::as_const(m_spans)) {
        const int oldStart = span.anchorPosition - 1;
        const int oldEnd = oldStart + span.members.size();
        bool affected = false;
        if (oldChangeStart < oldChangeEnd) {
            affected = oldStart < oldChangeEnd && oldChangeStart < oldEnd;
        } else if (newChangeEnd > oldChangeStart) {
            // Pure insertion: only insertion between existing members changes
            // membership. Insertion exactly before/after merely shifts a span.
            affected = oldStart < oldChangeStart && oldChangeStart < oldEnd;
        }
        if (affected) {
            continue;
        }

        const int expectedStart = oldStart >= oldChangeEnd ? oldStart + sizeDelta : oldStart;
        if (!sequenceMatches(queue, expectedStart, span.members)) {
            continue;
        }
        span.anchorPosition = expectedStart + 1;
        surviving.append(std::move(span));
    }

    const bool changed = surviving.size() != m_spans.size() ||
            !std::equal(surviving.cbegin(),
                    surviving.cend(),
                    m_spans.cbegin(),
                    [](const TandaSpan& left, const TandaSpan& right) {
                        return left.id == right.id &&
                                left.anchorPosition == right.anchorPosition;
                    });
    m_spans = std::move(surviving);
    m_queueSnapshot = queue;
    sortSpans();
    if (changed) {
        save();
        emit spansChanged();
    }
}

QUuid TandaQueueState::classify(const QVector<int>& oneBasedPositions,
        TandaType type,
        QString* pError) {
    if (oneBasedPositions.isEmpty()) {
        setError(pError, tr("Select one or more consecutive queue tracks."));
        return {};
    }
    QVector<int> positions = oneBasedPositions;
    std::sort(positions.begin(), positions.end());
    QVector<int>::iterator uniqueEnd = std::unique(positions.begin(), positions.end());
    const qsizetype uniqueOffset = std::distance(positions.begin(), uniqueEnd);
    positions.erase(positions.cbegin() + uniqueOffset, positions.cend());
    if (positions.size() != oneBasedPositions.size() || positions.first() <= 0 ||
            positions.last() > m_queueSnapshot.size()) {
        setError(pError, tr("The selection is not a valid queue range."));
        return {};
    }
    for (int index = 1; index < positions.size(); ++index) {
        if (positions.at(index) != positions.at(index - 1) + 1) {
            setError(pError, tr("Select consecutive queue tracks to make a tanda."));
            return {};
        }
    }
    for (const TandaSpan& span : std::as_const(m_spans)) {
        if (rangesOverlap(positions.first() - 1,
                    positions.size(),
                    span.anchorPosition - 1,
                    span.members.size())) {
            setError(pError, tr("The selection overlaps an existing tanda."));
            return {};
        }
    }

    TandaSpan span;
    span.id = QUuid::createUuid();
    span.type = type;
    span.anchorPosition = positions.first();
    span.members.reserve(positions.size());
    for (int position : std::as_const(positions)) {
        span.members.append(m_queueSnapshot.at(position - 1));
    }
    const QUuid id = span.id;
    m_spans.append(std::move(span));
    sortSpans();
    save();
    emit spansChanged();
    return id;
}

int TandaQueueState::indexById(const QUuid& id) const {
    for (int index = 0; index < m_spans.size(); ++index) {
        if (m_spans.at(index).id == id) {
            return index;
        }
    }
    return -1;
}

const TandaSpan* TandaQueueState::spanById(const QUuid& id) const {
    const int index = indexById(id);
    return index >= 0 ? &m_spans.at(index) : nullptr;
}

const TandaSpan* TandaQueueState::spanAtPosition(int oneBasedPosition) const {
    for (const TandaSpan& span : m_spans) {
        if (span.anchorPosition <= oneBasedPosition &&
                oneBasedPosition < span.anchorPosition + span.members.size()) {
            return &span;
        }
    }
    return nullptr;
}

bool TandaQueueState::ungroup(const QUuid& id) {
    const int index = indexById(id);
    if (index < 0) {
        return false;
    }
    m_spans.removeAt(index);
    save();
    emit spansChanged();
    return true;
}

bool TandaQueueState::changeType(const QUuid& id, TandaType type) {
    const int index = indexById(id);
    if (index < 0 || m_spans.at(index).type == type) {
        return false;
    }
    m_spans[index].type = type;
    save();
    emit spansChanged();
    return true;
}

bool TandaQueueState::setName(const QUuid& id, const QString& name) {
    const int index = indexById(id);
    if (index < 0 || m_spans.at(index).name == name) {
        return false;
    }
    // An empty name reverts the tanda to its automatic type label; the display
    // side (TandaQueueModel::tandaSummary) already falls back to it.
    m_spans[index].name = name;
    save();
    emit spansChanged();
    return true;
}

bool TandaQueueState::setCollapsed(const QUuid& id, bool collapsed) {
    const int index = indexById(id);
    if (index < 0 || m_spans.at(index).collapsed == collapsed) {
        return false;
    }
    m_spans[index].collapsed = collapsed;
    save();
    emit spansChanged();
    emit collapsedChanged(id, collapsed);
    return true;
}

bool TandaQueueState::setCollapsedByTangoQ(const QUuid& id, bool collapsed) {
    const TandaSpan* pSpan = spanById(id);
    if (!pSpan || pSpan->collapsed == collapsed) {
        return false;
    }
    emit aboutToCollapseByTangoQ();
    setCollapsed(id, collapsed);
    emit collapsedByTangoQ(id, collapsed);
    return true;
}

int TandaQueueState::dissolveIf(
        const std::function<bool(const TandaSpan&)>& predicate) {
    const int oldSize = m_spans.size();
    QVector<TandaSpan>::iterator removeEnd =
            std::remove_if(m_spans.begin(), m_spans.end(), predicate);
    const qsizetype removeOffset = std::distance(m_spans.begin(), removeEnd);
    m_spans.erase(m_spans.cbegin() + removeOffset, m_spans.cend());
    const int removed = oldSize - m_spans.size();
    if (removed > 0) {
        save();
        emit spansChanged();
    }
    return removed;
}

int TandaQueueState::dissolveForRemoval(
        const QVector<int>& oneBasedPositions) {
    QVector<int> positions = oneBasedPositions;
    QVector<int>::iterator validEnd =
            std::remove_if(positions.begin(),
                    positions.end(),
                    [this](int position) {
                        return position <= 0 || position > m_queueSnapshot.size();
                    });
    const qsizetype validOffset = std::distance(positions.begin(), validEnd);
    positions.erase(positions.cbegin() + validOffset, positions.cend());
    std::sort(positions.begin(), positions.end());
    QVector<int>::iterator uniqueEnd = std::unique(positions.begin(), positions.end());
    const qsizetype uniqueOffset = std::distance(positions.begin(), uniqueEnd);
    positions.erase(positions.cbegin() + uniqueOffset, positions.cend());
    if (positions.isEmpty()) {
        return 0;
    }

    const int oldSize = m_spans.size();
    QVector<TandaSpan>::iterator removeEnd =
            std::remove_if(m_spans.begin(),
                    m_spans.end(),
                    [&positions](const TandaSpan& span) {
                        for (int position : positions) {
                            if (span.anchorPosition <= position &&
                                    position < span.anchorPosition +
                                                    span.members.size()) {
                                return true;
                            }
                        }
                        return false;
                    });
    const qsizetype removeOffset = std::distance(m_spans.begin(), removeEnd);
    m_spans.erase(m_spans.cbegin() + removeOffset, m_spans.cend());
    for (TandaSpan& span : m_spans) {
        span.anchorPosition -= static_cast<int>(std::count_if(positions.cbegin(),
                positions.cend(),
                [&span](int position) {
                    return position < span.anchorPosition;
                }));
    }
    for (auto it = positions.crbegin(); it != positions.crend(); ++it) {
        m_queueSnapshot.removeAt(*it - 1);
    }

    const int removed = oldSize - m_spans.size();
    save();
    emit spansChanged();
    return removed;
}

int TandaQueueState::dissolveForInsertion(int oneBasedPosition) {
    expectInsertionAt(oneBasedPosition);
    return dissolveIf([oneBasedPosition](const TandaSpan& span) {
        return span.anchorPosition < oneBasedPosition &&
                oneBasedPosition < span.anchorPosition + span.members.size();
    });
}

int TandaQueueState::dissolveForIndividualMove(
        int oldPosition, int newPosition) {
    if (oldPosition <= 0 || oldPosition > m_queueSnapshot.size() ||
            newPosition <= 0 || newPosition > m_queueSnapshot.size() ||
            oldPosition == newPosition) {
        return 0;
    }

    // Reordering inside one tanda keeps it: its tracks stay together, so only
    // their order changes. Nothing outside the tanda shifts.
    for (TandaSpan& span : m_spans) {
        const int start = span.anchorPosition;
        const int end = start + span.members.size() - 1;
        if (start <= oldPosition && oldPosition <= end &&
                start <= newPosition && newPosition <= end) {
            span.members.move(oldPosition - start, newPosition - start);
            m_queueSnapshot.move(oldPosition - 1, newPosition - 1);
            save();
            emit spansChanged();
            return 0;
        }
    }

    const auto mappedPosition = [oldPosition, newPosition](int position) {
        if (position == oldPosition) {
            return newPosition;
        }
        if (oldPosition < newPosition && oldPosition < position &&
                position <= newPosition) {
            return position - 1;
        }
        if (newPosition < oldPosition && newPosition <= position &&
                position < oldPosition) {
            return position + 1;
        }
        return position;
    };

    const int oldSize = m_spans.size();
    QVector<TandaSpan> surviving;
    for (TandaSpan span : std::as_const(m_spans)) {
        const int start = span.anchorPosition;
        const int end = start + span.members.size() - 1;
        if (start <= oldPosition && oldPosition <= end) {
            continue;
        }
        const int mappedStart = mappedPosition(start);
        bool stillConsecutive = true;
        for (int position = start + 1; position <= end; ++position) {
            if (mappedPosition(position) != mappedStart + position - start) {
                stillConsecutive = false;
                break;
            }
        }
        if (!stillConsecutive) {
            continue;
        }
        span.anchorPosition = mappedStart;
        surviving.append(std::move(span));
    }
    m_spans = std::move(surviving);

    const TrackId movedTrack = m_queueSnapshot.at(oldPosition - 1);
    m_queueSnapshot.removeAt(oldPosition - 1);
    m_queueSnapshot.insert(newPosition - 1, movedTrack);
    sortSpans();
    save();
    emit spansChanged();
    return oldSize - m_spans.size();
}

int TandaQueueState::dissolveForReorder(
        const QVector<int>& oneBasedPositions) {
    const int removed = dissolveIf([&oneBasedPositions](const TandaSpan& span) {
        for (int position : oneBasedPositions) {
            if (span.anchorPosition <= position &&
                    position < span.anchorPosition + span.members.size()) {
                return true;
            }
        }
        return false;
    });
    // PlaylistDAO emits tracksMoved synchronously after the shuffle. Spans not
    // selected by the shuffle remain at the same positions and may survive;
    // never infer a moved tanda at a different anchor from matching IDs.
    m_preserveUnchangedSpansOnNextReconcile = true;
    return removed;
}

bool TandaQueueState::applyWholeTandaMove(
        const QUuid& id, int newAnchorPosition) {
    const int index = indexById(id);
    if (index < 0) {
        return false;
    }
    const int oldStart = m_spans.at(index).anchorPosition - 1;
    const int length = m_spans.at(index).members.size();
    const int newStart = newAnchorPosition - 1;
    if (newStart < 0 || newStart + length > m_queueSnapshot.size()) {
        return false;
    }
    if (newStart == oldStart) {
        return true;
    }

    const QVector<TrackId> moved = m_queueSnapshot.mid(oldStart, length);
    m_queueSnapshot.remove(oldStart, length);
    for (int offset = 0; offset < moved.size(); ++offset) {
        m_queueSnapshot.insert(newStart + offset, moved.at(offset));
    }

    for (TandaSpan& span : m_spans) {
        const int start = span.anchorPosition - 1;
        if (span.id == id) {
            span.anchorPosition = newAnchorPosition;
        } else if (newStart < oldStart && newStart <= start && start < oldStart) {
            span.anchorPosition += length;
        } else if (oldStart < newStart && oldStart + length <= start &&
                start < newStart + length) {
            span.anchorPosition -= length;
        }
    }
    sortSpans();
    save();
    emit spansChanged();
    return true;
}

void TandaQueueState::sortSpans() {
    std::sort(m_spans.begin(), m_spans.end(), [](const TandaSpan& left, const TandaSpan& right) {
        return left.anchorPosition < right.anchorPosition;
    });
}

void TandaQueueState::save() {
    if (usesDatabase()) {
        saveToDatabase();
        return;
    }
    if (!m_pConfig) {
        return;
    }
    QJsonArray serializedSpans;
    for (const TandaSpan& span : std::as_const(m_spans)) {
        QJsonArray members;
        for (TrackId member : span.members) {
            members.append(member.toVariant().toInt());
        }
        QJsonObject object;
        object.insert(QStringLiteral("id"), span.id.toString(QUuid::WithoutBraces));
        object.insert(QStringLiteral("type"), typeToString(span.type));
        object.insert(QStringLiteral("name"), span.name);
        object.insert(QStringLiteral("members"), members);
        object.insert(QStringLiteral("anchor"), span.anchorPosition);
        object.insert(QStringLiteral("collapsed"), span.collapsed);
        serializedSpans.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), kSerializationVersion);
    root.insert(QStringLiteral("spans"), serializedSpans);
    m_pConfig->setValue(kTandaStateConfigKey,
            QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
}

void TandaQueueState::saveToDatabase() {
    // A savepoint works both on its own and inside a caller's transaction.
    QSqlQuery(m_database).exec(QStringLiteral("SAVEPOINT tangoq_list_tandas"));
    auto fail = [this](const QSqlQuery& query) {
        qWarning() << "Cannot save the Auto DJ tandas:" << query.lastError().text();
        QSqlQuery(m_database).exec(QStringLiteral("ROLLBACK TO tangoq_list_tandas"));
        QSqlQuery(m_database).exec(QStringLiteral("RELEASE tangoq_list_tandas"));
    };
    QSqlQuery clearTracks(m_database);
    clearTracks.prepare(QStringLiteral(
            "DELETE FROM tangoq_list_tanda_track WHERE tanda_id IN ("
            "SELECT id FROM tangoq_list_tanda WHERE playlist_id = :playlist_id)"));
    clearTracks.bindValue(QStringLiteral(":playlist_id"), m_playlistId);
    if (!clearTracks.exec()) {
        fail(clearTracks);
        return;
    }
    QSqlQuery clearTandas(m_database);
    clearTandas.prepare(QStringLiteral(
            "DELETE FROM tangoq_list_tanda WHERE playlist_id = :playlist_id"));
    clearTandas.bindValue(QStringLiteral(":playlist_id"), m_playlistId);
    if (!clearTandas.exec()) {
        fail(clearTandas);
        return;
    }
    for (const TandaSpan& span : std::as_const(m_spans)) {
        const QString id = span.id.toString(QUuid::WithoutBraces);
        QSqlQuery tanda(m_database);
        tanda.prepare(QStringLiteral(
                "INSERT INTO tangoq_list_tanda (id, playlist_id, type, name, "
                "anchor_position, collapsed) VALUES (:id, :playlist_id, :type, "
                ":name, :anchor, :collapsed)"));
        tanda.bindValue(QStringLiteral(":id"), id);
        tanda.bindValue(QStringLiteral(":playlist_id"), m_playlistId);
        tanda.bindValue(QStringLiteral(":type"), static_cast<int>(span.type));
        tanda.bindValue(QStringLiteral(":name"), span.name);
        tanda.bindValue(QStringLiteral(":anchor"), span.anchorPosition);
        tanda.bindValue(QStringLiteral(":collapsed"), span.collapsed ? 1 : 0);
        if (!tanda.exec()) {
            fail(tanda);
            return;
        }
        for (int index = 0; index < span.members.size(); ++index) {
            QSqlQuery member(m_database);
            member.prepare(QStringLiteral(
                    "INSERT INTO tangoq_list_tanda_track (tanda_id, "
                    "member_index, track_id) VALUES (:tanda_id, :index, :track_id)"));
            member.bindValue(QStringLiteral(":tanda_id"), id);
            member.bindValue(QStringLiteral(":index"), index);
            member.bindValue(QStringLiteral(":track_id"), span.members.at(index).toVariant());
            if (!member.exec()) {
                fail(member);
                return;
            }
        }
    }
    QSqlQuery(m_database).exec(QStringLiteral("RELEASE tangoq_list_tandas"));
}

// static
bool TandaQueueState::copyListTandas(
        const QSqlDatabase& database, int fromPlaylistId, int toPlaylistId) {
    TandaQueueState source((UserSettingsPointer()));
    source.attachDatabase(database, fromPlaylistId);
    QVector<TandaSpan> spans;
    if (!source.readDatabase(&spans)) {
        return false;
    }
    if (spans.isEmpty()) {
        return true;
    }
    TandaQueueState target((UserSettingsPointer()));
    target.attachDatabase(database, toPlaylistId);
    for (TandaSpan& span : spans) {
        // A tanda id is unique across all lists.
        span.id = QUuid::createUuid();
    }
    target.m_spans = std::move(spans);
    target.sortSpans();
    target.saveToDatabase();
    return true;
}
