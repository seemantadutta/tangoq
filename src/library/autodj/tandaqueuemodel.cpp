// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/autodj/tandaqueuemodel.h"

#include <QApplication>
#include <QBrush>
#include <QFont>
#include <QFontMetrics>
#include <QMimeData>
#include <QPainter>
#include <QSet>
#include <QSqlDatabase>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QWidget>
#include <algorithm>

#include "library/autodj/autodjprocessor.h"
#include "library/autodj/cortinaregistry.h"
#include "library/autodj/performanceregistry.h"
#include "library/autodj/playingtitledelegate.h"
#include "library/autodj/tandacolorpalette.h"
#include "library/autodj/tandaqueuestate.h"
#include "library/autodj/tangoplay.h"
#include "library/dao/trackschema.h"
#include "library/playlisttablemodel.h"
#include "library/tabledelegates/defaultdelegate.h"
#include "moc_tandaqueuemodel.cpp"
#include "util/duration.h"

namespace {
// Single-letter designation shown in the "Item Type" column.
QString tandaTypeLetter(TandaType type) {
    switch (type) {
    case TandaType::Tango:
        return QStringLiteral("T");
    case TandaType::Vals:
        return QStringLiteral("V");
    case TandaType::Milonga:
        return QStringLiteral("M");
    case TandaType::NuevoAlternative:
        return QStringLiteral("N");
    }
    return {};
}

TandaColorCategory colorCategory(TandaType type) {
    switch (type) {
    case TandaType::Tango:
        return TandaColorCategory::Tango;
    case TandaType::Vals:
        return TandaColorCategory::Vals;
    case TandaType::Milonga:
        return TandaColorCategory::Milonga;
    case TandaType::NuevoAlternative:
        return TandaColorCategory::NuevoAlternative;
    }
    return TandaColorCategory::Regular;
}

/// Paints the marker and type as two fixed sub-slots in one Item Type cell.
/// This keeps T/V/M/N/c/p stationary without adding a persisted table column.
class TandaItemTypeDelegate final : public QStyledItemDelegate {
  public:
    explicit TandaItemTypeDelegate(QObject* pParent)
            : QStyledItemDelegate(pParent) {
    }

    void paint(QPainter* pPainter,
            const QStyleOptionViewItem& option,
            const QModelIndex& index) const override {
        QStyleOptionViewItem itemOption(option);
        initStyleOption(&itemOption, index);
        const QString typeMark = itemOption.text;
        const bool isCurrent =
                index.data(TandaQueueModel::CurrentItemRole).toBool();

        // Let the active style paint selection, background and focus, but draw
        // the two text slots ourselves below.
        itemOption.text.clear();
        const QWidget* pWidget = itemOption.widget;
        QStyle* pStyle = pWidget ? pWidget->style() : QApplication::style();
        pStyle->drawControl(
                QStyle::CE_ItemViewItem, &itemOption, pPainter, pWidget);

        if (!isCurrent && typeMark.isEmpty()) {
            return;
        }

        const QFontMetrics fontMetrics(itemOption.font);
        const int markerWidth = fontMetrics.horizontalAdvance(QStringLiteral("▶"));
        const int typeWidth = std::max({
                fontMetrics.horizontalAdvance(QStringLiteral("T")),
                fontMetrics.horizontalAdvance(QStringLiteral("V")),
                fontMetrics.horizontalAdvance(QStringLiteral("M")),
                fontMetrics.horizontalAdvance(QStringLiteral("N")),
                fontMetrics.horizontalAdvance(QStringLiteral("c")),
                fontMetrics.horizontalAdvance(QStringLiteral("p")),
                fontMetrics.horizontalAdvance(QStringLiteral("!")),
        });
        constexpr int kSlotGap = 4;
        const int contentWidth = markerWidth + kSlotGap + typeWidth;
        const QRect textRect = pStyle->subElementRect(
                QStyle::SE_ItemViewItemText, &itemOption, pWidget);
        const int contentLeft = textRect.center().x() - contentWidth / 2;
        const QRect markerRect(
                contentLeft, textRect.top(), markerWidth, textRect.height());
        const QRect typeRect(contentLeft + markerWidth + kSlotGap,
                textRect.top(),
                typeWidth,
                textRect.height());

        pPainter->save();
        pPainter->setFont(itemOption.font);
        const bool isSelected = itemOption.state.testFlag(QStyle::State_Selected);
        pPainter->setPen(itemOption.palette.color(
                isSelected ? QPalette::HighlightedText : QPalette::Text));
        if (isCurrent) {
            pPainter->drawText(markerRect, Qt::AlignCenter, QStringLiteral("▶"));
        }
        if (index.data(TandaQueueModel::ProblemRole).toBool()) {
            // A failed queue check: a red "!" in place of the type letter.
            QFont font = itemOption.font;
            font.setBold(true);
            pPainter->setFont(font);
            pPainter->setPen(QColor(0xff, 0x44, 0x44));
        }
        pPainter->drawText(typeRect, Qt::AlignCenter, typeMark);
        pPainter->restore();
    }
};

// A header without a tanda color.
constexpr QColor kPlainHeaderTextColor(225, 230, 236);
// The brightness of the header's color while it breathes.
constexpr double kDimHeaderPercent = 75.0;
constexpr double kBrightHeaderPercent = 135.0;

} // namespace

TandaQueueModel::TandaQueueModel(PlaylistTableModel* pSourceModel,
        TandaQueueState* pState,
        AutoDJProcessor* pProcessor,
        QObject* pParent,
        TandaColorPalette* pColorPalette)
        : QAbstractProxyModel(pParent),
          TrackModel(QSqlDatabase(), "autodj_tanda_queue"),
          m_pPlaylistModel(pSourceModel),
          m_pState(pState),
          m_pProcessor(pProcessor),
          m_pColorPalette(pColorPalette
                          ? pColorPalette
                          : new TandaColorPalette(UserSettingsPointer(), this)) {
    setSourceModel(pSourceModel);
    m_playingFont.setBold(true);

    connect(m_pState,
            &TandaQueueState::spansChanged,
            this,
            &TandaQueueModel::rebuild);
    connect(m_pPlaylistModel,
            &QAbstractItemModel::modelReset,
            this,
            &TandaQueueModel::rebuild);
    connect(m_pPlaylistModel,
            &QAbstractItemModel::layoutChanged,
            this,
            &TandaQueueModel::rebuild);
    connect(m_pPlaylistModel,
            &QAbstractItemModel::rowsInserted,
            this,
            &TandaQueueModel::rebuild);
    connect(m_pPlaylistModel,
            &QAbstractItemModel::rowsRemoved,
            this,
            &TandaQueueModel::rebuild);
    connect(m_pPlaylistModel,
            &QAbstractItemModel::dataChanged,
            this,
            &TandaQueueModel::sourceDataChanged);
    if (m_pProcessor) {
        connect(m_pProcessor,
                &AutoDJProcessor::playingQueuePositionChanged,
                this,
                &TandaQueueModel::playingRowChanged);
        // The pips show no playing track once TangoQ is off.
        connect(m_pProcessor,
                &AutoDJProcessor::autoDJStateChanged,
                this,
                &TandaQueueModel::playingRowChanged);
    }
    // Cortina and performance marks select the whole row's category color as
    // well as its type-column label, so refresh every role across the row.
    const auto refreshTrackCategories = [this]() {
        if (recomputeChecks()) {
            refreshCheckMarks();
        }
        if (rowCount() > 0) {
            emit dataChanged(index(0, 0),
                    index(rowCount() - 1, columnCount() - 1),
                    {Qt::DisplayRole, Qt::BackgroundRole, Qt::ForegroundRole});
        }
    };
    connect(&CortinaRegistry::instance(),
            &CortinaRegistry::cortinaMarksChanged,
            this,
            refreshTrackCategories);
    connect(&PerformanceRegistry::instance(),
            &PerformanceRegistry::performanceMarksChanged,
            this,
            refreshTrackCategories);
    connect(m_pColorPalette,
            &TandaColorPalette::changed,
            this,
            [this]() {
                if (rowCount() > 0) {
                    emit dataChanged(index(0, 0),
                            index(rowCount() - 1, columnCount() - 1),
                            {Qt::BackgroundRole, Qt::ForegroundRole});
                }
            });
    rebuild();
}

QModelIndex TandaQueueModel::mapToSource(const QModelIndex& proxyIndex) const {
    if (!proxyIndex.isValid() || proxyIndex.model() != this) {
        return {};
    }
    const VisibleRow* pRow = visibleRow(proxyIndex.row());
    if (!pRow || pRow->kind != RowKind::Track) {
        return {};
    }
    // The appended "Tanda Type" column has no source counterpart.
    if (proxyIndex.column() >= m_pPlaylistModel->columnCount()) {
        return {};
    }
    return m_pPlaylistModel->index(pRow->sourceRow, proxyIndex.column());
}

QModelIndex TandaQueueModel::mapFromSource(const QModelIndex& sourceIndex) const {
    if (!sourceIndex.isValid() || sourceIndex.model() != m_pPlaylistModel ||
            sourceIndex.row() < 0 ||
            sourceIndex.row() >= m_proxyRowBySourceRow.size()) {
        return {};
    }
    const int proxyRow = m_proxyRowBySourceRow.at(sourceIndex.row());
    return proxyRow >= 0 ? index(proxyRow, sourceIndex.column()) : QModelIndex();
}

QModelIndex TandaQueueModel::index(
        int row, int column, const QModelIndex& parent) const {
    if (parent.isValid() || row < 0 || row >= rowCount() || column < 0 ||
            column >= columnCount()) {
        return {};
    }
    return createIndex(row, column);
}

QModelIndex TandaQueueModel::parent(const QModelIndex& child) const {
    Q_UNUSED(child);
    return {};
}

int TandaQueueModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_visibleRows.size();
}

int TandaQueueModel::columnCount(const QModelIndex& parent) const {
    // One virtual Item Type column follows the source columns.
    return parent.isValid() ? 0 : m_pPlaylistModel->columnCount() + 1;
}

int TandaQueueModel::tandaTypeColumn() const {
    return m_pPlaylistModel->columnCount();
}

QVariant TandaQueueModel::data(const QModelIndex& proxyIndex, int role) const {
    const VisibleRow* pRow = visibleRow(proxyIndex.row());
    if (!pRow || !proxyIndex.isValid()) {
        return {};
    }
    if (pRow->kind == RowKind::Track) {
        if (role == RowKindRole) {
            return static_cast<int>(RowKind::Track);
        }
        if (role == TandaIdRole) {
            return pRow->tandaId;
        }
        const bool isCurrent = m_pProcessor &&
                m_pProcessor->playingQueuePosition() == pRow->sourceRow + 1;
        const TrackId trackId = m_pPlaylistModel->getTrackId(
                m_pPlaylistModel->index(pRow->sourceRow, 0));
        // A read-only list (History) shows the role each track was played
        // with; the queue shows the current marks.
        bool cortina = false;
        bool performance = false;
        if (m_readOnly) {
            const std::optional<TangoPlayRole> played = m_pPlaylistModel->playedTangoRole(
                    m_pPlaylistModel->index(pRow->sourceRow, 0));
            cortina = played == TangoPlayRole::Cortina;
            performance = played == TangoPlayRole::Performance;
        } else {
            cortina = CortinaRegistry::instance().contains(trackId);
            // A performance mark is a queue matter: playlists show cortinas
            // only (2026-12-06).
            performance = !cortina && !m_playlistMode &&
                    m_pPlaylistModel->isPerformanceRow(pRow->sourceRow);
        }
        if (isCurrent) {
            // The playing row's look wins over every category and track color.
            switch (role) {
            case Qt::BackgroundRole:
                return QBrush(playingBandColor());
            case Qt::ForegroundRole:
                return proxyIndex.column() == summaryColumn()
                        ? breathingTitleColor(playingrow::kTextColor)
                        : playingrow::kTextColor;
            case Qt::FontRole:
                return m_playingFont;
            default:
                break;
            }
        }
        if (role == Qt::FontRole && isInPlayingTanda(proxyIndex.row())) {
            QFont font = m_playingFont;
            font.setBold(false);
            return font;
        }
        QColor background;
        if (m_pColorPalette->colorCodingEnabled()) {
            if (cortina) {
                background = m_pColorPalette->base(TandaColorCategory::Cortina);
            } else if (performance) {
                background = m_pColorPalette->base(TandaColorCategory::Performance);
            }
        }
        if (role == Qt::BackgroundRole && background.isValid()) {
            return QBrush(background);
        }
        if (proxyIndex.column() == tandaTypeColumn()) {
            if (role == CurrentItemRole) {
                return isCurrent;
            }
            if (role == Qt::TextAlignmentRole) {
                return QVariant::fromValue(Qt::AlignCenter);
            }
            const auto problems = m_checks.rows.value(pRow->sourceRow);
            if (role == ProblemRole) {
                return !problems.isEmpty();
            }
            if (role == Qt::ToolTipRole && !problems.isEmpty()) {
                return problemsText(problems, pRow->tandaId, pRow->sourceRow);
            }
            if (role == Qt::DisplayRole && !problems.isEmpty()) {
                return QStringLiteral("!");
            }
            if (role == Qt::DisplayRole) {
                if (m_pPlaylistModel->showCortinaMarks() || m_readOnly ||
                        m_playlistMode) {
                    if (cortina) {
                        return QStringLiteral("c");
                    }
                    if (performance) {
                        return QStringLiteral("p");
                    }
                }
                return {};
            }
            if (role == Qt::ForegroundRole) {
                if (background.isValid()) {
                    return QBrush(TandaColorPalette::autoTextColor(background));
                }
            }
            return {};
        }
        if (role == Qt::ForegroundRole && background.isValid()) {
            return QBrush(TandaColorPalette::autoTextColor(background));
        }
        if (role == Qt::DisplayRole && !pRow->tandaId.isNull() &&
                proxyIndex.column() == summaryColumn()) {
            const QVariant value =
                    m_pPlaylistModel->data(mapToSource(proxyIndex), role);
            return value.toString().isEmpty()
                    ? value
                    : QVariant(QStringLiteral("    %1").arg(value.toString()));
        }
        return m_pPlaylistModel->data(mapToSource(proxyIndex), role);
    }

    if (role == RowKindRole) {
        return static_cast<int>(RowKind::TandaHeader);
    }
    if (role == TandaIdRole) {
        return pRow->tandaId;
    }
    const TandaSpan* pSpan = m_pState->spanById(pRow->tandaId);
    if (!pSpan) {
        return {};
    }
    if (role == DisclosureActionRole) {
        if (isSearchingReadOnly()) {
            return {};
        }
        return showsCollapsed(*pSpan) ? tr("Expand tanda") : tr("Collapse tanda");
    }
    const auto problems = m_checks.tandas.value(pRow->tandaId);
    if (proxyIndex.column() == tandaTypeColumn() && !problems.isEmpty()) {
        if (role == ProblemRole) {
            return true;
        }
        if (role == Qt::ToolTipRole) {
            return problemsText(problems, pRow->tandaId, -1);
        }
        if (role == Qt::DisplayRole) {
            return QStringLiteral("!");
        }
    }
    if (role == Qt::AccessibleTextRole) {
        return QStringLiteral("%1, %2")
                .arg(tandaSummary(pRow->tandaId),
                        showsCollapsed(*pSpan) ? tr("collapsed") : tr("expanded"));
    }
    if (role == Qt::ToolTipRole) {
        if (isSearchingReadOnly()) {
            return tandaSummary(pRow->tandaId);
        }
        return QStringLiteral("%1\n%2")
                .arg(tandaSummary(pRow->tandaId),
                        showsCollapsed(*pSpan) ? tr("Click to expand") : tr("Click to collapse"));
    }
    if (role == Qt::FontRole) {
        if (isInPlayingTanda(proxyIndex.row())) {
            return m_playingFont;
        }
        QFont font;
        font.setBold(true);
        return font;
    }
    const QColor background = m_pColorPalette->colorCodingEnabled()
            ? m_pColorPalette->base(colorCategory(pSpan->type))
            : QColor();
    if (m_playingBreath && proxyIndex.row() == m_playingVisibleRow) {
        // A collapsed tanda breathes in its own color.
        if (role == Qt::BackgroundRole && background.isValid()) {
            return QBrush(background.lighter(
                    qRound(kDimHeaderPercent +
                            (kBrightHeaderPercent - kDimHeaderPercent) * *m_playingBreath)));
        }
        if (role == Qt::ForegroundRole) {
            return QBrush(breathingTitleColor(background.isValid()
                            ? TandaColorPalette::autoTextColor(background)
                            : kPlainHeaderTextColor));
        }
    }
    if (role == Qt::BackgroundRole) {
        return background.isValid() ? QVariant::fromValue(QBrush(background)) : QVariant();
    }
    if (role == Qt::ForegroundRole) {
        return background.isValid()
                ? QVariant::fromValue(
                          QBrush(TandaColorPalette::autoTextColor(background)))
                : QVariant();
    }
    const int cursor = m_pProcessor
            ? m_pProcessor->playingQueuePosition()
            : 0;
    const bool isCurrent = cursor >= pSpan->anchorPosition &&
            cursor < pSpan->anchorPosition + pSpan->members.size();
    if (role == CurrentItemRole &&
            proxyIndex.column() == tandaTypeColumn()) {
        return isCurrent;
    }
    if (role == Qt::TextAlignmentRole) {
        return (proxyIndex.column() == disclosureColumn() ||
                       proxyIndex.column() == tandaTypeColumn())
                ? QVariant::fromValue(Qt::AlignCenter)
                : QVariant::fromValue(Qt::AlignVCenter | Qt::AlignLeft);
    }
    if (role != Qt::DisplayRole) {
        return {};
    }

    if (proxyIndex.column() == tandaTypeColumn()) {
        return tandaTypeLetter(pSpan->type);
    }
    if (proxyIndex.column() == summaryColumn()) {
        return QStringLiteral("      %1").arg(tandaSummary(pRow->tandaId));
    }
    if (proxyIndex.column() == m_pPlaylistModel->fieldIndex(LIBRARYTABLE_DURATION)) {
        return tandaDuration(pRow->tandaId);
    }
    return {};
}

bool TandaQueueModel::setData(
        const QModelIndex& proxyIndex, const QVariant& value, int role) {
    const QModelIndex sourceIndex = mapToSource(proxyIndex);
    return !isSearchedPlaylist() && sourceIndex.isValid() &&
            m_pPlaylistModel->setData(sourceIndex, value, role);
}

QVariant TandaQueueModel::headerData(
        int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Horizontal && section == tandaTypeColumn()) {
        return role == Qt::DisplayRole ? QVariant(tr("Item Type")) : QVariant();
    }
    return m_pPlaylistModel->headerData(section, orientation, role);
}

Qt::ItemFlags TandaQueueModel::flags(const QModelIndex& proxyIndex) const {
    const QModelIndex sourceIndex = mapToSource(proxyIndex);
    if (sourceIndex.isValid()) {
        auto flags = m_pPlaylistModel->flags(sourceIndex);
        if (isSearchedPlaylist()) {
            flags &= ~(Qt::ItemIsEditable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled |
                    Qt::ItemIsUserCheckable);
        }
        return flags;
    }
    if (!proxyIndex.isValid()) {
        return Qt::NoItemFlags;
    }
    // Header rows have no source track. They stay enabled and selectable, but the
    // Preview cell is disabled: the preview button previews a single track, and a
    // tanda header is not one. The delegate paints a disabled preview cell dimmed
    // and ignores clicks, so the icon stays visible - a track or cortina row still
    // has a working one - but does nothing on a header.
    Qt::ItemFlags headerFlags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (proxyIndex.column() == m_pPlaylistModel->fieldIndex(LIBRARYTABLE_PREVIEW)) {
        headerFlags &= ~Qt::ItemIsEnabled;
    }
    return headerFlags;
}

QMimeData* TandaQueueModel::mimeData(const QModelIndexList& indexes) const {
    return m_pPlaylistModel->mimeData(mapSelectionToSource(indexes));
}

bool TandaQueueModel::isHeaderRow(int proxyRow) const {
    const VisibleRow* pRow = visibleRow(proxyRow);
    return pRow && pRow->kind == RowKind::TandaHeader;
}

QUuid TandaQueueModel::tandaIdForRow(int proxyRow) const {
    const VisibleRow* pRow = visibleRow(proxyRow);
    return pRow ? pRow->tandaId : QUuid();
}

int TandaQueueModel::sourceRowForVisibleRow(int proxyRow) const {
    const VisibleRow* pRow = visibleRow(proxyRow);
    return pRow && pRow->kind == RowKind::Track ? pRow->sourceRow : -1;
}

int TandaQueueModel::pauseSourceRowForVisibleRow(int proxyRow) const {
    const VisibleRow* pRow = visibleRow(proxyRow);
    if (!pRow) {
        return -1;
    }
    if (pRow->kind == RowKind::Track) {
        return pRow->sourceRow;
    }
    const TandaSpan* pSpan = m_pState->spanById(pRow->tandaId);
    if (!pSpan || !showsCollapsed(*pSpan)) {
        return -1;
    }
    const QList<int> rows = sourceRowsOf(*pSpan);
    return rows.isEmpty() ? -1 : *std::max_element(rows.cbegin(), rows.cend());
}

int TandaQueueModel::disclosureColumn() const {
    const int positionColumn =
            m_pPlaylistModel->fieldIndex(PLAYLISTTRACKSTABLE_POSITION);
    return positionColumn >= 0 ? positionColumn : 0;
}

int TandaQueueModel::summaryColumn() const {
    const int titleColumn = m_pPlaylistModel->fieldIndex(LIBRARYTABLE_TITLE);
    if (titleColumn >= 0) {
        return titleColumn;
    }
    for (int column = 0; column < columnCount(); ++column) {
        if (column != disclosureColumn() &&
                !m_pPlaylistModel->isColumnInternal(column)) {
            return column;
        }
    }
    return disclosureColumn();
}

QString TandaQueueModel::tandaProgressStatesForRow(int proxyRow) const {
    const VisibleRow* pRow = visibleRow(proxyRow);
    if (!pRow || pRow->kind != RowKind::TandaHeader) {
        return {};
    }
    const TandaSpan* pSpan = m_pState->spanById(pRow->tandaId);
    return pSpan ? tandaProgressStates(*pSpan) : QString();
}

QModelIndexList TandaQueueModel::mapSelectionToSource(
        const QModelIndexList& indices) const {
    QSet<int> sourceRows;
    for (const QModelIndex& index : indices) {
        const VisibleRow* pRow = visibleRow(index.row());
        if (!pRow || !index.isValid()) {
            continue;
        }
        if (pRow->kind == RowKind::Track) {
            if (pRow->sourceRow >= 0) {
                sourceRows.insert(pRow->sourceRow);
            }
            continue;
        }
        const TandaSpan* pSpan = m_pState->spanById(pRow->tandaId);
        if (!pSpan) {
            continue;
        }
        const QList<int> rowsOfSpan = sourceRowsOf(*pSpan);
        for (const int sourceRow : rowsOfSpan) {
            sourceRows.insert(sourceRow);
        }
    }
    QVector<int> sortedRows;
    sortedRows.reserve(sourceRows.size());
    for (int sourceRow : sourceRows) {
        sortedRows.append(sourceRow);
    }
    std::sort(sortedRows.begin(), sortedRows.end());

    QModelIndexList sourceIndices;
    sourceIndices.reserve(sortedRows.size());
    for (int sourceRow : sortedRows) {
        sourceIndices.append(m_pPlaylistModel->index(sourceRow, 0));
    }
    return sourceIndices;
}

TrackIdList TandaQueueModel::trackIdsForSelection(const QModelIndexList& indices) const {
    TrackIdList trackIds;
    const QModelIndexList sourceIndices = mapSelectionToSource(indices);
    for (const QModelIndex& sourceIndex : sourceIndices) {
        const TrackId trackId = m_pPlaylistModel->getTrackId(sourceIndex);
        if (trackId.isValid()) {
            trackIds.push_back(trackId);
        }
    }
    return trackIds;
}

TrackPointer TandaQueueModel::getTrack(const QModelIndex& index) const {
    return m_pPlaylistModel->getTrack(mapToSource(index));
}

TrackPointer TandaQueueModel::getTrackByRef(const TrackRef& trackRef) const {
    return m_pPlaylistModel->getTrackByRef(trackRef);
}

QUrl TandaQueueModel::getTrackUrl(const QModelIndex& index) const {
    return m_pPlaylistModel->getTrackUrl(mapToSource(index));
}

QString TandaQueueModel::getTrackLocation(const QModelIndex& index) const {
    return m_pPlaylistModel->getTrackLocation(mapToSource(index));
}

TrackId TandaQueueModel::getTrackId(const QModelIndex& index) const {
    return m_pPlaylistModel->getTrackId(mapToSource(index));
}

CoverInfo TandaQueueModel::getCoverInfo(const QModelIndex& index) const {
    return m_pPlaylistModel->getCoverInfo(mapToSource(index));
}

const QVector<int> TandaQueueModel::getTrackRows(TrackId trackId) const {
    QVector<int> proxyRows;
    for (int sourceRow : m_pPlaylistModel->getTrackRows(trackId)) {
        if (sourceRow >= 0 && sourceRow < m_proxyRowBySourceRow.size()) {
            const int proxyRow = m_proxyRowBySourceRow.at(sourceRow);
            if (proxyRow >= 0) {
                proxyRows.append(proxyRow);
            }
        }
    }
    return proxyRows;
}

int TandaQueueModel::getTrackRowByPosition(int position) const {
    const int sourceRow = m_pPlaylistModel->getTrackRowByPosition(position);
    return sourceRow >= 0 && sourceRow < m_proxyRowBySourceRow.size()
            ? m_proxyRowBySourceRow.at(sourceRow)
            : -1;
}

const QList<int> TandaQueueModel::getSelectedPositions(
        const QModelIndexList& indices) const {
    return m_pPlaylistModel->getSelectedPositions(mapSelectionToSource(indices));
}

void TandaQueueModel::search(const QString& searchText) {
    m_pPlaylistModel->search(searchText);
}

const QString TandaQueueModel::currentSearch() const {
    return m_pPlaylistModel->currentSearch();
}

bool TandaQueueModel::isColumnInternal(int column) {
    if (column == tandaTypeColumn()) {
        return false; // a real, user-selectable column
    }
    return m_pPlaylistModel->isColumnInternal(column);
}

bool TandaQueueModel::isColumnHiddenByDefault(int column) {
    if (column == tandaTypeColumn()) {
        return false; // Item Type is shown in Tango mode.
    }
    // TangoQ: a fresh install (no persisted header state) shows only #, Preview,
    // Item Type, Title, Artist and Album. Every other column is hidden by
    // default and can be re-enabled from the header's context menu.
    return !(column == m_pPlaylistModel->fieldIndex(PLAYLISTTRACKSTABLE_POSITION) ||
            column == m_pPlaylistModel->fieldIndex(LIBRARYTABLE_PREVIEW) ||
            column == m_pPlaylistModel->fieldIndex(LIBRARYTABLE_TITLE) ||
            column == m_pPlaylistModel->fieldIndex(LIBRARYTABLE_ARTIST) ||
            column == m_pPlaylistModel->fieldIndex(LIBRARYTABLE_ALBUM));
}

QList<int> TandaQueueModel::defaultColumnOrder() const {
    // Left-to-right order for a fresh install. Matches isColumnHiddenByDefault(),
    // with the appended Item Type column sitting after Preview.
    return {
            m_pPlaylistModel->fieldIndex(PLAYLISTTRACKSTABLE_POSITION),
            m_pPlaylistModel->fieldIndex(LIBRARYTABLE_PREVIEW),
            tandaTypeColumn(),
            m_pPlaylistModel->fieldIndex(LIBRARYTABLE_TITLE),
            m_pPlaylistModel->fieldIndex(LIBRARYTABLE_ARTIST),
            m_pPlaylistModel->fieldIndex(LIBRARYTABLE_ALBUM),
    };
}

const QList<int>& TandaQueueModel::searchColumns() const {
    return m_pPlaylistModel->searchColumns();
}

void TandaQueueModel::removeTracks(const QModelIndexList& indices) {
    if (!isSearchedPlaylist()) {
        m_pPlaylistModel->removeTracks(mapSelectionToSource(indices));
    }
}

void TandaQueueModel::cutTracks(const QModelIndexList& indices) {
    if (!isSearchedPlaylist()) {
        m_pPlaylistModel->cutTracks(mapSelectionToSource(indices));
    }
}

void TandaQueueModel::copyTracks(const QModelIndexList& indices) const {
    m_pPlaylistModel->copyTracks(mapSelectionToSource(indices));
}

QList<int> TandaQueueModel::pasteTracks(const QModelIndex& index) {
    if (isSearchedPlaylist()) {
        return {};
    }
    const QList<int> sourceRows =
            m_pPlaylistModel->pasteTracks(sourceIndexForInsertion(index));
    QList<int> proxyRows;
    for (int sourceRow : sourceRows) {
        if (sourceRow >= 0 && sourceRow < m_proxyRowBySourceRow.size()) {
            const int proxyRow = m_proxyRowBySourceRow.at(sourceRow);
            if (proxyRow >= 0) {
                proxyRows.append(proxyRow);
            }
        }
    }
    return proxyRows;
}

int TandaQueueModel::addTracks(
        const QModelIndex& index, const QList<QString>& locations) {
    if (isSearchedPlaylist()) {
        return 0;
    }
    return m_pPlaylistModel->addTracks(sourceIndexForInsertion(index), locations);
}

int TandaQueueModel::addTracksWithTrackIds(const QModelIndex& index,
        const QList<TrackId>& tracks,
        int* pOutInsertionPos) {
    if (isSearchedPlaylist()) {
        return 0;
    }
    return m_pPlaylistModel->addTracksWithTrackIds(
            sourceIndexForInsertion(index), tracks, pOutInsertionPos);
}

bool TandaQueueModel::canMoveVisibleRow(int proxyRow) const {
    if (isSearchedPlaylist()) {
        return false;
    }
    const int sourceRow = sourceRowForVisibleRow(proxyRow);
    return sourceRow < 0 || !m_pProcessor || m_pProcessor->canMoveQueueRow(sourceRow);
}

bool TandaQueueModel::canMoveTanda(const QUuid& id) const {
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (!pSpan || isSearchedPlaylist()) {
        return false;
    }
    const QList<int> sourceRows = sourceRowsOf(*pSpan);
    return !m_pProcessor ||
            std::all_of(sourceRows.cbegin(), sourceRows.cend(), [this](int sourceRow) {
                return m_pProcessor->canMoveQueueRow(sourceRow);
            });
}

void TandaQueueModel::moveTrack(
        const QModelIndex& sourceIndex, const QModelIndex& destIndex) {
    if (isSearchedPlaylist()) {
        return;
    }
    const QModelIndex mappedSource = mapToSource(sourceIndex);
    if (!mappedSource.isValid()) {
        return;
    }
    m_pPlaylistModel->moveTrack(
            mappedSource, sourceIndexForInsertion(destIndex));
}

bool TandaQueueModel::isLocked() {
    return isSearchedPlaylist() || m_pPlaylistModel->isLocked();
}

QAbstractItemDelegate* TandaQueueModel::delegateForColumn(
        int column, QObject* pParent) {
    if (column == tandaTypeColumn()) {
        return new TandaItemTypeDelegate(pParent);
    }
    auto* pTableView = qobject_cast<QTableView*>(pParent);
    if (showsPlayingRow() && pTableView && column == summaryColumn()) {
        return new PlayingTitleDelegate(pTableView);
    }
    return m_pPlaylistModel->delegateForColumn(column, pParent);
}

TrackModel::Capabilities TandaQueueModel::getCapabilities() const {
    TrackModel::Capabilities caps = m_pPlaylistModel->getCapabilities();
    if (m_readOnly) {
        // Rows are placed by position, so sorting would break up the tandas.
        caps &= ~(Capability::ReceiveDrops | Capability::Reorder | Capability::Hide |
                Capability::Remove | Capability::RemoveCrate | Capability::Sorting);
        caps.setFlag(Capability::RemovePlaylist, false);
    }
    if (m_playlistMode) {
        // A playlist keeps its order: sorting would break up its tandas, and
        // nothing would say that # brings the order back (decided 2026-12-04).
        caps.setFlag(Capability::Sorting, false);
        if (isSearching()) {
            // Keep the menu's normal capabilities for when search clears.
            caps |= Capability::Locked;
            caps &= ~(Capability::Reorder | Capability::ReceiveDrops);
        }
    }
    return caps;
}

void TandaQueueModel::setPlaylistMode(bool playlistMode) {
    if (m_playlistMode == playlistMode) {
        return;
    }
    m_playlistMode = playlistMode;
    rebuild();
}

bool TandaQueueModel::isSearching() const {
    return !m_pPlaylistModel->currentSearch().trimmed().isEmpty();
}

bool TandaQueueModel::canEditTandaPositions() const {
    return editor() && !placesByPosition();
}

bool TandaQueueModel::canAddTandaToQueue() const {
    return m_readOnly || m_playlistMode;
}

bool TandaQueueModel::placesByPosition() const {
    return m_readOnly || isSearchedPlaylist();
}

void TandaQueueModel::setReadOnly(bool readOnly) {
    if (m_readOnly == readOnly) {
        return;
    }
    m_readOnly = readOnly;
    rebuild();
}

QString TandaQueueModel::getModelSetting(const QString& name) {
    return m_pPlaylistModel->getModelSetting(mapModelSettingName(name));
}

bool TandaQueueModel::setModelSetting(
        const QString& name, const QVariant& value) {
    return m_pPlaylistModel->setModelSetting(mapModelSettingName(name), value);
}

QString TandaQueueModel::mapModelSettingName(const QString& name) const {
    // A playlist keeps the layout it had before it showed tandas. The header
    // state is matched by column name, so the added Item Type column simply
    // starts hidden there.
    if (m_playlistMode) {
        return name;
    }
    // The tango queue keeps its own column layout, separate from the plain Auto
    // DJ playlist model it wraps (both share one model-settings namespace).
    // DlgAutoDJ loads the plain model first, then switches to this proxy; that
    // switch saves the plain model's header state under the shared
    // "header_state_pb" key, and without a distinct key the proxy would restore
    // that stock layout instead of applying the tango column defaults.
    if (name == QStringLiteral("header_state_pb")) {
        return QStringLiteral("tanda_header_state_pb");
    }
    return name;
}

int TandaQueueModel::defaultSortColumn() const {
    return m_pPlaylistModel->defaultSortColumn();
}

Qt::SortOrder TandaQueueModel::defaultSortOrder() const {
    return m_pPlaylistModel->defaultSortOrder();
}

void TandaQueueModel::setDefaultSort(
        int sortColumn, Qt::SortOrder sortOrder) {
    m_pPlaylistModel->setDefaultSort(sortColumn, sortOrder);
}

bool TandaQueueModel::isColumnSortable(int column) const {
    if (column == tandaTypeColumn() || m_playlistMode) {
        return false;
    }
    return m_pPlaylistModel->isColumnSortable(column);
}

TrackModel::SortColumnId TandaQueueModel::sortColumnIdFromColumnIndex(
        int index) const {
    if (index == tandaTypeColumn()) {
        return SortColumnId::Invalid;
    }
    return m_pPlaylistModel->sortColumnIdFromColumnIndex(index);
}

int TandaQueueModel::columnIndexFromSortColumnId(
        SortColumnId sortColumn) const {
    return m_pPlaylistModel->columnIndexFromSortColumnId(sortColumn);
}

int TandaQueueModel::fieldIndex(const QString& fieldName) const {
    return m_pPlaylistModel->fieldIndex(fieldName);
}

void TandaQueueModel::select() {
    m_pPlaylistModel->select();
}

void TandaQueueModel::removeTrackRows(const QSet<TrackId>& trackIds) {
    m_pPlaylistModel->removeTrackRows(trackIds);
}

void TandaQueueModel::maybeStopModelPopulation() {
    m_pPlaylistModel->maybeStopModelPopulation();
}

QString TandaQueueModel::modelKey(bool noSearch) const {
    return m_pPlaylistModel->modelKey(noSearch) + QStringLiteral(":tandas");
}

bool TandaQueueModel::getRequireConfirmationToHideRemoveTracks() {
    return m_pPlaylistModel->getRequireConfirmationToHideRemoveTracks();
}

void TandaQueueModel::setRequireConfirmationToHideRemoveTracks(bool require) {
    m_pPlaylistModel->setRequireConfirmationToHideRemoveTracks(require);
}

bool TandaQueueModel::updateTrackGenre(
        Track* pTrack, const QString& genre) const {
    return m_pPlaylistModel->updateTrackGenre(pTrack, genre);
}

#if defined(__EXTRA_METADATA__)
bool TandaQueueModel::updateTrackMood(
        Track* pTrack, const QString& mood) const {
    return m_pPlaylistModel->updateTrackMood(pTrack, mood);
}
#endif

void TandaQueueModel::rebuild() {
    beginResetModel();
    m_visibleRows.clear();
    m_proxyRowBySourceRow.fill(-1, m_pPlaylistModel->rowCount());

    if (placesByPosition()) {
        // Place rows by their stored position, so a search that hides some
        // rows still shows the others under their tanda. The list is shown in
        // position order (see SetlogFeature).
        QUuid currentTanda;
        for (int sourceRow = 0; sourceRow < m_pPlaylistModel->rowCount(); ++sourceRow) {
            const int position = positionOfSourceRow(sourceRow);
            const TandaSpan* pSpan = m_pState->spanAtPosition(position);
            const QUuid tandaId = pSpan ? pSpan->id : QUuid();
            if (pSpan && tandaId != currentTanda) {
                m_visibleRows.append({RowKind::TandaHeader, -1, tandaId});
            }
            currentTanda = tandaId;
            if (pSpan && showsCollapsed(*pSpan)) {
                continue;
            }
            m_proxyRowBySourceRow[sourceRow] = m_visibleRows.size();
            m_visibleRows.append({RowKind::Track, sourceRow, tandaId});
        }
        m_checks = {};
        m_playingVisibleRow = findPlayingVisibleRow();
        endResetModel();
        return;
    }

    int sourceRow = 0;
    while (sourceRow < m_pPlaylistModel->rowCount()) {
        const int position = sourceRow + 1;
        const TandaSpan* pSpan = m_pState->spanAtPosition(position);
        if (pSpan && pSpan->anchorPosition == position) {
            m_visibleRows.append(
                    {RowKind::TandaHeader, -1, pSpan->id});
            if (!pSpan->collapsed) {
                for (int offset = 0;
                        offset < pSpan->members.size() &&
                        sourceRow + offset < m_pPlaylistModel->rowCount();
                        ++offset) {
                    m_proxyRowBySourceRow[sourceRow + offset] =
                            m_visibleRows.size();
                    m_visibleRows.append(
                            {RowKind::Track, sourceRow + offset, pSpan->id});
                }
            }
            sourceRow += pSpan->members.size();
            continue;
        }
        m_proxyRowBySourceRow[sourceRow] = m_visibleRows.size();
        m_visibleRows.append({RowKind::Track, sourceRow, {}});
        ++sourceRow;
    }
    recomputeChecks();
    m_playingVisibleRow = findPlayingVisibleRow();
    endResetModel();
    publishHudTandaState();
}

QString TandaQueueModel::genreForSourceRow(int sourceRow) const {
    const int genreColumn = m_pPlaylistModel->fieldIndex(
            ColumnCache::COLUMN_LIBRARYTABLE_GENRE);
    if (genreColumn < 0) {
        return {};
    }
    return m_pPlaylistModel->index(sourceRow, genreColumn).data().toString();
}

bool TandaQueueModel::recomputeChecks() {
    if (m_readOnly) {
        return false;
    }
    if (m_playlistMode && m_pState->spans().isEmpty()) {
        // A plain playlist of tracks: nothing to check.
        const bool changed = !m_checks.isEmpty();
        m_checks = {};
        return changed;
    }
    QVector<tandaqueuechecks::Row> rows;
    rows.reserve(m_pPlaylistModel->rowCount());
    for (int sourceRow = 0; sourceRow < m_pPlaylistModel->rowCount(); ++sourceRow) {
        tandaqueuechecks::Row row;
        row.cortina = CortinaRegistry::instance().contains(m_pPlaylistModel->getTrackId(
                m_pPlaylistModel->index(sourceRow, 0)));
        if (row.cortina) {
            row.genre = genreForSourceRow(sourceRow);
        }
        if (const TandaSpan* pSpan = m_pState->spanAtPosition(sourceRow + 1)) {
            row.tandaId = pSpan->id;
        }
        rows.append(row);
    }
    tandaqueuechecks::Result checks = tandaqueuechecks::check(rows);
    if (m_playlistMode) {
        // A playlist of tandas is a collection, not a night: tandas next to
        // each other with no cortina between them are normal there, and so
        // are cortinas next to each other. The other checks still catch
        // mistakes (decided 2026-12-05 and 12-06).
        const auto dropOrderProblems = [](auto& problemsByKey) {
            for (auto it = problemsByKey.begin(); it != problemsByKey.end();) {
                it.value().removeAll(tandaqueuechecks::Problem::NoCortinaBeforeTanda);
                it.value().removeAll(tandaqueuechecks::Problem::CortinaAfterCortina);
                it = it.value().isEmpty() ? problemsByKey.erase(it) : std::next(it);
            }
        };
        dropOrderProblems(checks.rows);
        dropOrderProblems(checks.tandas);
    }
    if (checks == m_checks) {
        return false;
    }
    m_checks = std::move(checks);
    return true;
}

void TandaQueueModel::refreshCheckMarks() {
    if (rowCount() > 0) {
        emit dataChanged(index(0, tandaTypeColumn()),
                index(rowCount() - 1, tandaTypeColumn()),
                {Qt::DisplayRole, Qt::ToolTipRole, ProblemRole});
    }
}

QString TandaQueueModel::problemText(tandaqueuechecks::Problem problem,
        const QUuid& tandaId,
        int sourceRow) const {
    using tandaqueuechecks::Problem;
    switch (problem) {
    case Problem::CortinaInsideTanda:
        return sourceRow >= 0 ? tr("This cortina is inside a tanda.")
                              : tr("A cortina is inside this tanda.");
    case Problem::CortinaWithTandaGenre:
        return tr("This cortina's genre is \"%1\", a tanda genre.")
                .arg(genreForSourceRow(sourceRow));
    case Problem::CortinaAfterCortina:
        return tr("Two cortinas in a row.");
    case Problem::NoCortinaBeforeTanda:
        return tr("%1: no cortina before it.").arg(tandaTypeLabel(tandaId));
    }
    return {};
}

QString TandaQueueModel::problemsText(const QList<tandaqueuechecks::Problem>& problems,
        const QUuid& tandaId,
        int sourceRow) const {
    QStringList lines;
    for (const auto problem : problems) {
        lines << problemText(problem, tandaId, sourceRow);
    }
    if (sourceRow >= 0) {
        // Every row problem is about a cortina mark.
        lines << tr("If it is not a cortina, right-click it and choose \"Set as Track\".");
    }
    return lines.join(QChar('\n'));
}

void TandaQueueModel::publishHudTandaState() {
    if (!m_pProcessor) {
        return;
    }
    const int activePosition = m_pProcessor->activeKeepQueuePosition(); // 1-based
    int trackCount = 0;
    int playingIndex = -1; // -1 also means "preview" (dimmed) to the HUD
    // Walk the tanda spans in order. Find the span containing the active position
    // (a tanda is playing), else the first span after it (a cortina or loose
    // track is active - preview the upcoming tanda dimmed).
    const TandaSpan* pActive = nullptr;
    const TandaSpan* pUpcoming = nullptr;
    int pos = 1;
    const int rowCount = m_pPlaylistModel->rowCount();
    while (pos <= rowCount) {
        const TandaSpan* pSpan = m_pState->spanAtPosition(pos);
        if (pSpan && pSpan->anchorPosition == pos) {
            const int spanEnd = pSpan->anchorPosition + pSpan->members.size();
            if (activePosition > 0 &&
                    activePosition >= pSpan->anchorPosition &&
                    activePosition < spanEnd) {
                pActive = pSpan;
            } else if (activePosition > 0 && !pUpcoming &&
                    pSpan->anchorPosition > activePosition) {
                pUpcoming = pSpan;
            }
            pos += pSpan->members.size();
        } else {
            ++pos;
        }
    }
    if (pActive) {
        trackCount = pActive->members.size();
        playingIndex = activePosition - pActive->anchorPosition; // 0-based
    } else if (pUpcoming) {
        // Preview the coming tanda: full track count, nothing playing yet
        // (playingIndex -1 -> dimmed).
        trackCount = pUpcoming->members.size();
        playingIndex = -1;
    }
    m_pProcessor->setHudTandaState(trackCount, playingIndex);
    // Drives the skin's "Progress Pips" toggle visibility: the option is inert
    // with no groupings, so the row is hidden until at least one span exists.
    m_pProcessor->setHudHasTandaGroupings(!m_pState->spans().isEmpty());
}

void TandaQueueModel::sourceDataChanged(const QModelIndex& topLeft,
        const QModelIndex& bottomRight,
        const QVector<int>& roles) {
    // A genre edit can add or clear a cortina check. Most updates change
    // none, so only repaint the "!" column when one did.
    if (recomputeChecks()) {
        refreshCheckMarks();
    }
    QSet<QUuid> changedTandas;
    for (int sourceRow = topLeft.row(); sourceRow <= bottomRight.row(); ++sourceRow) {
        if (const TandaSpan* pSpan = m_pState->spanAtPosition(sourceRow + 1)) {
            changedTandas.insert(pSpan->id);
        }
        if (sourceRow < 0 || sourceRow >= m_proxyRowBySourceRow.size()) {
            continue;
        }
        const int proxyRow = m_proxyRowBySourceRow.at(sourceRow);
        if (proxyRow >= 0) {
            const VisibleRow* pRow = visibleRow(proxyRow);
            if (pRow && !pRow->tandaId.isNull()) {
                changedTandas.insert(pRow->tandaId);
            }
            emit dataChanged(index(proxyRow, topLeft.column()),
                    index(proxyRow, bottomRight.column()),
                    roles);
        }
    }
    for (int proxyRow = 0; proxyRow < m_visibleRows.size(); ++proxyRow) {
        const VisibleRow& row = m_visibleRows.at(proxyRow);
        if (row.kind == RowKind::TandaHeader &&
                changedTandas.contains(row.tandaId)) {
            emit dataChanged(index(proxyRow, 0),
                    index(proxyRow, columnCount() - 1));
        }
    }
    publishHudTandaState();
}

int TandaQueueModel::findPlayingVisibleRow() const {
    const int position = m_pProcessor ? m_pProcessor->playingQueuePosition() : 0;
    if (position <= 0 || position > m_proxyRowBySourceRow.size()) {
        return -1;
    }
    const int proxyRow = m_proxyRowBySourceRow.at(position - 1);
    if (proxyRow >= 0) {
        return proxyRow;
    }
    const TandaSpan* pSpan = m_pState->spanAtPosition(position);
    if (!pSpan) {
        return -1;
    }
    for (int row = 0; row < m_visibleRows.size(); ++row) {
        if (m_visibleRows.at(row).kind == RowKind::TandaHeader &&
                m_visibleRows.at(row).tandaId == pSpan->id) {
            return row;
        }
    }
    return -1;
}

bool TandaQueueModel::isInPlayingTanda(int proxyRow) const {
    if (m_playingVisibleRow < 0 || proxyRow < 0) {
        return false;
    }
    const QUuid tandaId = tandaIdForRow(proxyRow);
    return proxyRow == m_playingVisibleRow ||
            (!tandaId.isNull() && tandaId == tandaIdForRow(m_playingVisibleRow));
}

std::pair<int, int> TandaQueueModel::playingGroupRows() const {
    if (m_playingVisibleRow < 0) {
        return {-1, -1};
    }
    int first = m_playingVisibleRow;
    int last = m_playingVisibleRow;
    const bool inTanda = !tandaIdForRow(last).isNull();
    if (!inTanda && last + 1 < rowCount()) {
        ++last;
    }
    const QUuid tandaId = tandaIdForRow(last);
    if (tandaId.isNull()) {
        return {first, last};
    }
    while (last + 1 < rowCount() && tandaIdForRow(last + 1) == tandaId) {
        ++last;
    }
    if (inTanda) {
        while (first > 0 && tandaIdForRow(first - 1) == tandaId) {
            --first;
        }
        const QModelIndex next = mapToSource(index(last + 1, 0));
        if (next.isValid() &&
                CortinaRegistry::instance().contains(m_pPlaylistModel->getTrackId(next))) {
            ++last;
        }
    }
    return {first, last};
}

bool TandaQueueModel::isPlayingRowAudible() const {
    return m_pProcessor && m_pProcessor->isPlayingRowAudible();
}

QColor TandaQueueModel::playingBandColor() const {
    if (!m_playingBreath) {
        return playingrow::kBandColor;
    }
    const auto between = [this](int dim, int bright) {
        return qRound(dim + (bright - dim) * *m_playingBreath);
    };
    const QColor dim = playingrow::kDimBandColor;
    const QColor bright = playingrow::kBrightBandColor;
    return QColor(between(dim.red(), bright.red()),
            between(dim.green(), bright.green()),
            between(dim.blue(), bright.blue()));
}

QColor TandaQueueModel::breathingTitleColor(QColor color) const {
    if (m_playingBreath) {
        color.setAlphaF(static_cast<float>(playingrow::kDimTitleOpacity +
                (1.0 - playingrow::kDimTitleOpacity) * *m_playingBreath));
    }
    return color;
}

void TandaQueueModel::setPlayingFont(const QFont& font) {
    m_playingFont = font;
    if (m_playingVisibleRow >= 0) {
        emit dataChanged(index(m_playingVisibleRow, 0),
                index(m_playingVisibleRow, columnCount() - 1),
                {Qt::FontRole});
    }
}

void TandaQueueModel::playingRowChanged() {
    m_playingVisibleRow = findPlayingVisibleRow();
    emit playingVisibleRowChanged();
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0),
                index(rowCount() - 1, columnCount() - 1),
                {Qt::BackgroundRole, Qt::ForegroundRole, Qt::FontRole, CurrentItemRole});
    }
    // The playing track advances without a structural rebuild.
    publishHudTandaState();
}

const TandaQueueModel::VisibleRow* TandaQueueModel::visibleRow(
        int proxyRow) const {
    return proxyRow >= 0 && proxyRow < m_visibleRows.size()
            ? &m_visibleRows.at(proxyRow)
            : nullptr;
}

QModelIndex TandaQueueModel::sourceIndexForInsertion(
        const QModelIndex& proxyIndex) const {
    const QModelIndex mapped = mapToSource(proxyIndex);
    if (mapped.isValid()) {
        return mapped;
    }
    const VisibleRow* pRow = visibleRow(proxyIndex.row());
    if (pRow && pRow->kind == RowKind::TandaHeader) {
        const TandaSpan* pSpan = m_pState->spanById(pRow->tandaId);
        if (pSpan) {
            return m_pPlaylistModel->index(
                    pSpan->anchorPosition - 1, proxyIndex.column());
        }
    }
    return {};
}

QString TandaQueueModel::tandaTypeLabel(const QUuid& id) const {
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (!pSpan) {
        return {};
    }
    switch (pSpan->type) {
    case TandaType::Tango:
        return tr("Tango tanda");
    case TandaType::Vals:
        return tr("Vals tanda");
    case TandaType::Milonga:
        return tr("Milonga tanda");
    case TandaType::NuevoAlternative:
        return tr("Nuevo / Alternative tanda");
    }
    return tr("Tanda");
}

QString TandaQueueModel::tandaLabel(const QUuid& id) const {
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (!pSpan) {
        return {};
    }
    return pSpan->name.isEmpty() ? tandaTypeLabel(id) : pSpan->name;
}

QString TandaQueueModel::tandaSummary(const QUuid& id) const {
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (!pSpan) {
        return {};
    }
    return tr("%1 - %n track(s)", nullptr, pSpan->members.size()).arg(tandaLabel(id));
}

bool TandaQueueModel::renameTandaFromDisplayText(const QUuid& id, const QString& text) {
    if (isSearchedPlaylist()) {
        return false;
    }
    // The dialog prefills the full "label - N track(s)" summary with only the
    // label selected, so a normal edit changes just the label. Strip the known
    // count suffix to recover the new label; if the user did edit into the
    // suffix, fall back to storing the whole entry. An empty result or a match
    // with the auto type label reverts the tanda to its automatic name.
    const QString label = tandaLabel(id);
    const QString suffix = tandaSummary(id).mid(label.length());
    QString newLabel = text.endsWith(suffix)
            ? text.left(text.length() - suffix.length())
            : text;
    newLabel = newLabel.trimmed();
    if (newLabel == tandaTypeLabel(id)) {
        newLabel.clear();
    }
    return m_pState->setName(id, newLabel);
}

QString TandaQueueModel::tandaProgressStates(const TandaSpan& span) const {
    if (!m_pProcessor || span.members.isEmpty()) {
        return {};
    }
    const int activePosition = m_pProcessor->activeKeepQueuePosition();
    QString states;
    states.reserve(span.members.size());
    for (int offset = 0; offset < span.members.size(); ++offset) {
        const int position = span.anchorPosition + offset;
        if (activePosition <= 0 || position > activePosition) {
            states.append(QLatin1Char('0')); // unplayed
        } else if (position == activePosition) {
            states.append(QLatin1Char('h')); // currently playing
        } else {
            states.append(QLatin1Char('1')); // played
        }
    }
    return states;
}

bool TandaQueueModel::isSearchingReadOnly() const {
    return placesByPosition() && isSearching();
}

bool TandaQueueModel::showsCollapsed(const TandaSpan& span) const {
    return span.collapsed && !isSearchingReadOnly();
}

bool TandaQueueModel::isTandaCollapsed(const QUuid& id) const {
    const TandaSpan* pSpan = m_pState->spanById(id);
    return pSpan && showsCollapsed(*pSpan);
}

void TandaQueueModel::toggleTanda(const QUuid& id) {
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (pSpan && !isSearchingReadOnly()) {
        m_pState->setCollapsed(id, !pSpan->collapsed);
    }
}

QColor TandaQueueModel::headerTextColor(int proxyRow) const {
    const QVariant foreground =
            data(index(proxyRow, summaryColumn()), Qt::ForegroundRole);
    if (foreground.canConvert<QBrush>()) {
        return foreground.value<QBrush>().color();
    }
    return kPlainHeaderTextColor;
}

int TandaQueueModel::positionOfSourceRow(int sourceRow) const {
    const int column = m_pPlaylistModel->fieldIndex(PLAYLISTTRACKSTABLE_POSITION);
    return placesByPosition() && column >= 0
            ? m_pPlaylistModel->index(sourceRow, column).data().toInt()
            : sourceRow + 1;
}

QList<int> TandaQueueModel::sourceRowsOf(const TandaSpan& span) const {
    // When placed by position a search can hide rows, so positions are not rows.
    const bool byPosition = placesByPosition();
    const int first = byPosition ? 0 : qMax(0, span.anchorPosition - 1);
    const int end = byPosition
            ? m_pPlaylistModel->rowCount()
            : qMin<int>(m_pPlaylistModel->rowCount(),
                      span.anchorPosition - 1 + span.members.size());
    QList<int> rows;
    for (int sourceRow = first; sourceRow < end; ++sourceRow) {
        const int position = positionOfSourceRow(sourceRow);
        if (position >= span.anchorPosition &&
                position < span.anchorPosition + span.members.size()) {
            rows.append(sourceRow);
        }
    }
    return rows;
}

QString TandaQueueModel::tandaDuration(const QUuid& id) const {
    const TandaSpan* pSpan = m_pState->spanById(id);
    if (!pSpan) {
        return {};
    }
    double seconds = 0.0;
    const QList<int> rowsOfSpan = sourceRowsOf(*pSpan);
    for (const int sourceRow : rowsOfSpan) {
        seconds += m_pPlaylistModel->durationSecondsForRow(sourceRow);
    }
    return mixxx::DurationBase::formatTime(seconds);
}
