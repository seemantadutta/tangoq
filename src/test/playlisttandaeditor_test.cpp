// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#include "library/trackset/playlisttandaeditor.h"

#include <gtest/gtest.h>

#include <QApplication>
#include <QCursor>
#include <QDrag>
#include <QDropEvent>
#include <QHeaderView>
#include <QMimeData>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTest>

#include "control/controlobject.h"
#include "control/controlpotmeter.h"
#include "library/autodj/cortinaregistry.h"
#include "library/autodj/performanceregistry.h"
#include "library/autodj/tandaqueuemodel.h"
#include "library/autodj/tandaqueuestate.h"
#include "library/autodj/wtandaqueueview.h"
#include "library/baseexternalplaylistmodel.h"
#include "library/baseexternaltrackmodel.h"
#include "library/basetrackcache.h"
#include "library/browse/browsetablemodel.h"
#include "library/browse/browsethread.h"
#include "library/dao/playlistdao.h"
#include "library/dao/settingsdao.h"
#include "library/dao/trackschema.h"
#include "library/librarytablemodel.h"
#include "library/playlisttablemodel.h"
#include "library/proxytrackmodel.h"
#include "library/sidebarmodel.h"
#include "library/trackcollection.h"
#include "library/trackset/crate/crate.h"
#include "library/trackset/crate/cratetablemodel.h"
#include "library/treeitem.h"
#include "library/treeitemmodel.h"
#include "mixer/playerinfo.h"
#include "test/librarytest.h"
#include "test/trackviewcontrols.h"
#include "track/track.h"
#include "util/dnd.h"
#include "widget/wtrackmenu.h"

// Tandas in playlists, stage 1: a playlist keeps its own tandas in the
// database and edits them as the queue does.

namespace {

const QString kMasterGroup = QStringLiteral("[Master]");
const QString kAppGroup = QStringLiteral("[App]");

} // namespace

class PlaylistTandaEditorTest : public LibraryTest {
  protected:
    // PlaylistTableModel needs PlayerInfo, and PlayerInfo polls these
    // controls (see TandaQueueDaoTest).
    PlaylistTandaEditorTest()
            : m_crossfader(ConfigKey(kMasterGroup, QStringLiteral("crossfader")),
                      -1.0,
                      1.0),
              m_numDecks(ConfigKey(kAppGroup, QStringLiteral("num_decks"))),
              m_numSamplers(ConfigKey(kAppGroup, QStringLiteral("num_samplers"))),
              m_numPreviewDecks(
                      ConfigKey(kAppGroup, QStringLiteral("num_preview_decks"))) {
        m_numDecks.set(0.0);
        PlayerInfo::create();
    }
    ~PlaylistTandaEditorTest() override {
        PlayerInfo::destroy();
    }

    void SetUp() override {
        m_a = addTrack(QStringLiteral("artist.mp3"));
        m_b = addTrack(QStringLiteral("cover-test-jpg.mp3"));
        m_c = addTrack(QStringLiteral("cover-test-png.mp3"));
        m_d = addTrack(QStringLiteral("cover-test-vbr.mp3"));
        ASSERT_TRUE(m_a.isValid() && m_b.isValid() && m_c.isValid() && m_d.isValid());
    }

    PlaylistDAO& dao() {
        return internalCollection()->getPlaylistDAO();
    }
    QSqlDatabase db() {
        return internalCollection()->database();
    }

    TrackId addTrack(const QString& name) {
        TrackPointer pTrack = getOrAddTrackByLocation(
                getTestDir().filePath(QStringLiteral("id3-test-data/") + name));
        EXPECT_TRUE(pTrack);
        return pTrack ? pTrack->getId() : TrackId();
    }

    int newPlaylist(const QString& name, const QList<TrackId>& tracks) {
        const int id = dao().createPlaylist(name);
        EXPECT_GT(id, 0);
        EXPECT_TRUE(dao().appendTracksToPlaylist(tracks, id));
        return id;
    }

    int tandaRowsOf(int playlistId) {
        QSqlQuery query(db());
        query.prepare(QStringLiteral(
                "SELECT COUNT(*) FROM tangoq_list_tanda WHERE playlist_id = :id"));
        query.bindValue(QStringLiteral(":id"), playlistId);
        EXPECT_TRUE(query.exec());
        return query.next() ? query.value(0).toInt() : -1;
    }

    TrackId m_a;
    TrackId m_b;
    TrackId m_c;
    TrackId m_d;

  private:
    ControlPotmeter m_crossfader;
    ControlObject m_numDecks;
    ControlObject m_numSamplers;
    ControlObject m_numPreviewDecks;
};

TEST_F(PlaylistTandaEditorTest, TandasAreSavedWithThePlaylistAndComeBack) {
    const int playlist = newPlaylist(QStringLiteral("Di Sarli tandas"), {m_a, m_b, m_c, m_d});
    QUuid id;
    {
        PlaylistTandaEditor editor(dao(), db());
        editor.showPlaylist(playlist);
        id = editor.makeTanda({2, 3, 4}, TandaType::Vals);
        ASSERT_FALSE(id.isNull());
        ASSERT_TRUE(editor.tandaState()->setName(id, QStringLiteral("Valses 1")));
    }
    EXPECT_EQ(1, tandaRowsOf(playlist));

    // A new editor, as after a restart, finds it again.
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    const TandaSpan* pSpan = editor.tandaState()->spanById(id);
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(TandaType::Vals, pSpan->type);
    EXPECT_EQ(QStringLiteral("Valses 1"), pSpan->name);
    EXPECT_EQ(2, pSpan->anchorPosition);
    EXPECT_EQ(QVector<TrackId>({m_b, m_c, m_d}), pSpan->members);
}

TEST_F(PlaylistTandaEditorTest, EachPlaylistKeepsItsOwnTandas) {
    const int first = newPlaylist(QStringLiteral("First"), {m_a, m_b, m_c});
    const int second = newPlaylist(QStringLiteral("Second"), {m_a, m_b, m_c});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(first);
    ASSERT_FALSE(editor.makeTanda({1, 2, 3}, TandaType::Tango).isNull());

    editor.showPlaylist(second);
    EXPECT_TRUE(editor.tandaState()->spans().isEmpty());
    EXPECT_EQ(0, tandaRowsOf(second));

    editor.showPlaylist(first);
    EXPECT_EQ(1, editor.tandaState()->spans().size());
}

TEST_F(PlaylistTandaEditorTest, AnyTandaMovesAsAWhole) {
    // Nothing plays in a playlist, so no tanda is fixed.
    const int playlist = newPlaylist(QStringLiteral("Move"), {m_a, m_b, m_c, m_d});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    const QUuid id = editor.makeTanda({1, 2}, TandaType::Tango);
    ASSERT_FALSE(id.isNull());

    QString error;
    ASSERT_TRUE(editor.moveTandaDown(id, &error)) << error.toStdString();
    EXPECT_EQ(QVector<TrackId>({m_c, m_a, m_b, m_d}),
            dao().getTrackIdsInPlaylistOrder(playlist));
    const TandaSpan* pSpan = editor.tandaState()->spanById(id);
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(2, pSpan->anchorPosition);

    ASSERT_TRUE(editor.moveTanda(id, 3, &error)) << error.toStdString();
    EXPECT_EQ(QVector<TrackId>({m_c, m_d, m_a, m_b}),
            dao().getTrackIdsInPlaylistOrder(playlist));
    EXPECT_FALSE(editor.moveTandaDown(id, &error));
    EXPECT_FALSE(error.isEmpty());
}

TEST_F(PlaylistTandaEditorTest, RemovingATrackBreaksUpItsTandaAsInTheQueue) {
    const int playlist = newPlaylist(QStringLiteral("Remove"), {m_a, m_b, m_c, m_d});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel model(nullptr, trackCollectionManager(), "playlist_tanda_remove");
    model.selectPlaylist(playlist);
    model.select();
    model.setTandaQueueState(editor.tandaState());
    editor.showPlaylist(playlist);
    ASSERT_FALSE(editor.makeTanda({2, 3, 4}, TandaType::Tango).isNull());

    model.removeTracks({model.index(2, 0)});
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_d}), dao().getTrackIdsInPlaylistOrder(playlist));
    EXPECT_TRUE(editor.tandaState()->spans().isEmpty());
    EXPECT_EQ(0, tandaRowsOf(playlist));
}

TEST_F(PlaylistTandaEditorTest, AddingTracksAtTheEndKeepsTheTandas) {
    const int playlist = newPlaylist(QStringLiteral("Append"), {m_a, m_b});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    const QUuid id = editor.makeTanda({1, 2}, TandaType::Milonga);
    ASSERT_FALSE(id.isNull());

    ASSERT_TRUE(dao().appendTracksToPlaylist({m_c, m_d}, playlist));
    const TandaSpan* pSpan = editor.tandaState()->spanById(id);
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(QVector<TrackId>({m_a, m_b}), pSpan->members);
}

TEST_F(PlaylistTandaEditorTest, AnyNumberOfTracksMakesATanda) {
    // No size limit and no checks (decided 2026-12-04): a playlist tanda can
    // hold candidates the DJ picks from later.
    const TrackId e = addTrack(QStringLiteral("empty.mp3"));
    const TrackId f = addTrack(QStringLiteral("free_mode_garbage.mp3"));
    const int playlist = newPlaylist(QStringLiteral("Big"), {m_a, m_b, m_c, m_d, e, f, m_a});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    EXPECT_FALSE(editor.makeTanda({1, 2, 3, 4, 5, 6, 7}, TandaType::Tango).isNull());
    PlaylistTandaEditor other(dao(), db());
    const int single = newPlaylist(QStringLiteral("Single"), {m_a});
    other.showPlaylist(single);
    EXPECT_FALSE(other.makeTanda({1}, TandaType::Vals).isNull());
}

TEST_F(PlaylistTandaEditorTest, ALockedPlaylistKeepsItsTandas) {
    const int playlist = newPlaylist(QStringLiteral("Locked"), {m_a, m_b, m_c});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    const QUuid id = editor.makeTanda({1, 2}, TandaType::Tango);
    ASSERT_FALSE(id.isNull());
    ASSERT_TRUE(dao().setPlaylistLocked(playlist, true));

    QString error;
    EXPECT_TRUE(editor.makeTanda({3}, TandaType::Vals, &error).isNull());
    EXPECT_FALSE(error.isEmpty());
    EXPECT_FALSE(editor.ungroupTanda(id));
    EXPECT_FALSE(editor.changeTandaType(id, TandaType::Vals));
    EXPECT_FALSE(editor.moveTandaDown(id));
    EXPECT_EQ(1, editor.tandaState()->spans().size());
}

TEST_F(PlaylistTandaEditorTest, DuplicatingCopiesTheTandas) {
    const int original = newPlaylist(QStringLiteral("Original"), {m_a, m_b, m_c, m_d});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(original);
    const QUuid id = editor.makeTanda({2, 3}, TandaType::Vals);
    ASSERT_FALSE(id.isNull());
    ASSERT_TRUE(editor.tandaState()->setName(id, QStringLiteral("Valses")));

    const int copy = dao().createPlaylist(QStringLiteral("Copy"));
    ASSERT_TRUE(dao().copyPlaylistTracks(original, copy));
    ASSERT_TRUE(TandaQueueState::copyListTandas(db(), original, copy));

    editor.showPlaylist(copy);
    ASSERT_EQ(1, editor.tandaState()->spans().size());
    const TandaSpan& span = editor.tandaState()->spans().first();
    EXPECT_NE(id, span.id);
    EXPECT_EQ(QStringLiteral("Valses"), span.name);
    EXPECT_EQ(TandaType::Vals, span.type);
    EXPECT_EQ(2, span.anchorPosition);

    // Editing the copy leaves the original alone.
    ASSERT_TRUE(editor.ungroupTanda(span.id));
    editor.showPlaylist(original);
    EXPECT_EQ(1, editor.tandaState()->spans().size());
}

TEST_F(PlaylistTandaEditorTest, DeletingAPlaylistRemovesItsTandas) {
    const int playlist = newPlaylist(QStringLiteral("Delete"), {m_a, m_b});
    {
        PlaylistTandaEditor editor(dao(), db());
        editor.showPlaylist(playlist);
        ASSERT_FALSE(editor.makeTanda({1, 2}, TandaType::Tango).isNull());
    }
    ASSERT_EQ(1, tandaRowsOf(playlist));
    dao().deletePlaylist(playlist);
    EXPECT_EQ(0, tandaRowsOf(playlist));
}

TEST_F(PlaylistTandaEditorTest, APlaylistDoesNotUseUpTheQueueImport) {
    // The queue takes its 1.0.3 tandas from the settings file once. Showing a
    // playlist first must not mark that import as done.
    const int playlist = newPlaylist(QStringLiteral("Before the queue"), {m_a});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    EXPECT_NE(QStringLiteral("1"),
            SettingsDAO(db()).getValue(QStringLiteral("tangoq.queue_tandas.imported")));
}

TEST_F(PlaylistTandaEditorTest, ThePlaylistViewIsEditableAndUnsorted) {
    const int playlist = newPlaylist(QStringLiteral("View"), {m_a, m_b, m_c});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_view");
    source.selectPlaylist(playlist);
    source.select();
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    editor.showPlaylist(playlist);
    ASSERT_FALSE(editor.makeTanda({2, 3}, TandaType::Tango).isNull());

    EXPECT_EQ(&editor, model.editor());
    EXPECT_TRUE(model.canEditTandaPositions());
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::Sorting));
    for (int column = 0; column < model.columnCount(); ++column) {
        EXPECT_FALSE(model.isColumnSortable(column));
    }
}

namespace {

bool anyProblem(TandaQueueModel& model) {
    for (int row = 0; row < model.rowCount(); ++row) {
        for (int column = 0; column < model.columnCount(); ++column) {
            if (model.data(model.index(row, column), TandaQueueModel::ProblemRole).toBool()) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST_F(PlaylistTandaEditorTest, TandasNextToEachOtherAreFineInAPlaylist) {
    // A playlist of tandas is a collection: no cortina between its tandas is
    // normal there, unlike in the queue (decided 2026-12-05).
    const int playlist = newPlaylist(QStringLiteral("Collection"), {m_a, m_b, m_c, m_d});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_adjacent");
    source.selectPlaylist(playlist);
    source.select();
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    editor.showPlaylist(playlist);
    ASSERT_FALSE(editor.makeTanda({1, 2}, TandaType::Tango).isNull());
    ASSERT_FALSE(editor.makeTanda({3, 4}, TandaType::Vals).isNull());
    EXPECT_FALSE(anyProblem(model));
}

TEST_F(PlaylistTandaEditorTest, ACortinaInsideAPlaylistTandaIsFlagged) {
    const int playlist = newPlaylist(QStringLiteral("Mistake"), {m_a, m_b, m_c});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_mistake");
    source.selectPlaylist(playlist);
    source.select();
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    editor.showPlaylist(playlist);
    const QUuid id = editor.makeTanda({1, 2, 3}, TandaType::Tango);
    ASSERT_FALSE(id.isNull());
    ASSERT_TRUE(editor.tandaState()->setCollapsed(id, false));
    EXPECT_FALSE(anyProblem(model));

    CortinaRegistry::instance().mark(m_b);
    EXPECT_TRUE(anyProblem(model));
    CortinaRegistry::instance().unmark(m_b);
    EXPECT_FALSE(anyProblem(model));
}

TEST_F(PlaylistTandaEditorTest, APlaylistWithoutTandasIsNotChecked) {
    const int playlist = newPlaylist(QStringLiteral("Cortinas"), {m_a, m_b});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_plain");
    source.selectPlaylist(playlist);
    source.select();
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    editor.showPlaylist(playlist);
    // Two cortinas in a row would be flagged in the queue.
    CortinaRegistry::instance().mark(m_a);
    CortinaRegistry::instance().mark(m_b);
    EXPECT_FALSE(anyProblem(model));
    CortinaRegistry::instance().unmark(m_a);
    CortinaRegistry::instance().unmark(m_b);
}

TEST_F(PlaylistTandaEditorTest, ThePreviewColumnDoesNotSortTracks) {
    // Stock Mixxx shuffles Tracks when the Preview header is clicked; TangoQ
    // does not (decided 2026-12-05). Other columns still sort.
    LibraryTableModel tracks(nullptr, trackCollectionManager(), "preview_sort_test");
    const int preview = tracks.fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW);
    ASSERT_GE(preview, 0);
    EXPECT_EQ(TrackModel::SortColumnId::Invalid, tracks.sortColumnIdFromColumnIndex(preview));
    EXPECT_NE(TrackModel::SortColumnId::Invalid,
            tracks.sortColumnIdFromColumnIndex(
                    tracks.fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ARTIST)));
}

TEST_F(PlaylistTandaEditorTest, LoadMenuOffersOnlyDeckAndPreview) {
    ControlObject::set(ConfigKey(kAppGroup, QStringLiteral("num_preview_decks")), 1.0);
    ControlObject::set(ConfigKey(kAppGroup, QStringLiteral("num_samplers")), 4.0);
    WTrackMenu menu(nullptr, config(), nullptr, WTrackMenu::Feature::LoadTo);
    const auto actions = menu.actions();
    for (const auto* pAction : actions) {
        if (auto* pLoad = pAction->menu()) {
            const auto destinations = pLoad->actions();
            ASSERT_EQ(2, destinations.size());
            EXPECT_EQ(WTrackMenu::tr("Deck"), destinations.first()->text());
            EXPECT_EQ(WTrackMenu::tr("Preview Deck"), destinations.last()->text());
            return;
        }
    }
    FAIL() << "Missing Load to menu";
}

TEST_F(PlaylistTandaEditorTest, LoadMenuFollowsVisibleDecks) {
    ControlObject showFour(ConfigKey(QStringLiteral("[Skin]"), QStringLiteral("show_4decks")));
    showFour.set(0);
    EXPECT_EQ(2, WTrackMenu::visibleDeckCount(4));
    EXPECT_EQ(1, WTrackMenu::visibleDeckCount(1));
    showFour.set(1);
    EXPECT_EQ(4, WTrackMenu::visibleDeckCount(4));
    EXPECT_EQ(2, WTrackMenu::visibleDeckCount(2));
}

TEST_F(PlaylistTandaEditorTest, SearchIndicatorFollowsEachPlaylist) {
    const int first = newPlaylist(QStringLiteral("First"), {m_a});
    const int second = newPlaylist(QStringLiteral("Second"), {m_b});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_indicator");
    source.selectPlaylist(first);
    QSignalSpy changed(&source, &PlaylistTableModel::playlistSearchChanged);
    source.search(QStringLiteral("tango"));
    EXPECT_EQ(1, changed.size());
    EXPECT_EQ(QStringLiteral("tango"), source.searchForPlaylist(first));
    source.selectPlaylist(second);
    source.search(QStringLiteral("milonga"));
    EXPECT_EQ(QStringLiteral("tango"), source.searchForPlaylist(first));
    EXPECT_EQ(QStringLiteral("milonga"), source.searchForPlaylist(second));
    source.selectPlaylist(first);
    source.search(QStringLiteral("  "));
    EXPECT_TRUE(source.searchForPlaylist(first).isEmpty());
    EXPECT_EQ(QStringLiteral("milonga"), source.searchForPlaylist(second));
    EXPECT_EQ(3, changed.size());
}

TEST_F(PlaylistTandaEditorTest, SidebarShowsSearchWithoutChangingPlaylistName) {
    TreeItemModel items;
    const QString name = QStringLiteral("NNN");
    items.getRootItem()->insertChild(0, std::make_unique<TreeItem>(name, 42));
    const auto child = items.index(0, 0);
    TreeItem* item = items.getItem(child);
    SidebarModel sidebar;
    const auto index = sidebar.translateChildIndex(child);
    ASSERT_TRUE(index.isValid());
    item->setSearchText(QStringLiteral("genre:tango"));
    EXPECT_TRUE(index.data().toString().contains(QStringLiteral("\U0001F50D")));
    EXPECT_TRUE(index.data(Qt::ToolTipRole).toString().contains(QStringLiteral("genre:tango")));
    EXPECT_EQ(name, item->getLabel());
    item->setSearchText(QString());
    EXPECT_EQ(name, index.data().toString());
    EXPECT_EQ(name, index.data(Qt::ToolTipRole).toString());
}

TEST_F(PlaylistTandaEditorTest, ASearchedPlaylistShowsTandasButDoesNotMoveThem) {
    const int playlist = newPlaylist(QStringLiteral("Search"), {m_a, m_b, m_c, m_d});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_search");
    source.selectPlaylist(playlist);
    source.select();
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    editor.showPlaylist(playlist);
    const QUuid id = editor.makeTanda({3, 4}, TandaType::Vals);
    ASSERT_FALSE(id.isNull());
    ASSERT_TRUE(editor.tandaState()->setCollapsed(id, false));

    // A search that matches nothing in the first two rows' files is not
    // needed: any search switches to placing rows by position.
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::Reorder));
    model.search(QStringLiteral("cover"));
    EXPECT_FALSE(model.canEditTandaPositions());
    // Nothing moves in a searched playlist, by drag or keyboard (2026-12-05).
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::Reorder));
    EXPECT_FALSE(model.hasCapabilities(TrackModel::Capability::ReceiveDrops));
    QModelIndex header;
    for (int row = 0; row < model.rowCount(); ++row) {
        if (model.isHeaderRow(row)) {
            EXPECT_FALSE(header.isValid());
            EXPECT_EQ(id, model.tandaIdForRow(row));
            header = model.index(row, 0);
        }
    }
    ASSERT_TRUE(header.isValid());
    EXPECT_FALSE(header.data(TandaQueueModel::DisclosureActionRole).isValid());
    model.removeTracks({header});
    ASSERT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}),
            dao().getTrackIdsInPlaylistOrder(playlist));
    model.cutTracks({header});
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}),
            dao().getTrackIdsInPlaylistOrder(playlist));

    model.search(QString());
    ASSERT_TRUE(model.isHeaderRow(2));
    EXPECT_TRUE(model.index(2, 0).data(TandaQueueModel::DisclosureActionRole).isValid());
    EXPECT_TRUE(model.canEditTandaPositions());
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::Reorder));
}

TEST_F(PlaylistTandaEditorTest, SearchAllowsCopiesAndIncomingAppendsButNoEdits) {
    const int playlist = newPlaylist(QStringLiteral("Filtered"), {m_a, m_b, m_c});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_filtered");
    source.selectPlaylist(playlist);
    source.select();
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    const QUuid id = editor.makeTanda({2, 3}, TandaType::Vals);
    ASSERT_FALSE(id.isNull());

    model.search(QStringLiteral("cover"));
    EXPECT_TRUE(model.isLocked());
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::Locked));
    EXPECT_EQ(nullptr, model.editor());
    EXPECT_TRUE(model.canAddTandaToQueue());
    EXPECT_TRUE(model.hasCapabilities(TrackModel::Capability::AddToTrackSet |
            TrackModel::Capability::AddToAutoDJ | TrackModel::Capability::LoadToDeck |
            TrackModel::Capability::LoadToPreviewDeck));
    EXPECT_FALSE(model.renameTandaFromDisplayText(id, QStringLiteral("Changed")));
    const QModelIndex track = model.index(model.rowCount() - 1, 0);
    ASSERT_TRUE(track.isValid());
    ASSERT_FALSE(model.isHeaderRow(track.row()));
    EXPECT_FALSE(model.canMoveVisibleRow(track.row()));
    model.removeTracks({track});
    ASSERT_EQ(QVector<TrackId>({m_a, m_b, m_c}), dao().getTrackIdsInPlaylistOrder(playlist));
    model.cutTracks({track});
    model.moveTrack(track, model.index(0, 0));
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c}), dao().getTrackIdsInPlaylistOrder(playlist));

    // Other views append directly to the playlist, outside the filtered view.
    TandaEditor::TandaCopy copy;
    copy.tracks = {m_d, m_a};
    ASSERT_EQ(1, editor.addTandasTo(playlist, {copy}, nullptr).size());
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d, m_a}),
            dao().getTrackIdsInPlaylistOrder(playlist));
    EXPECT_TRUE(model.isLocked());
    model.search(QString());
    EXPECT_FALSE(model.isLocked());
    EXPECT_EQ(&editor, model.editor());
    EXPECT_TRUE(model.renameTandaFromDisplayText(id, QStringLiteral("Changed")));
}

TEST_F(PlaylistTandaEditorTest, PlaylistMarksBothCopiesUntilOneIsRemoved) {
    const int playlist = newPlaylist(QStringLiteral("Repeats"), {m_a, m_b, m_a});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_repeats");
    source.enablePlaylistMarks();
    source.selectPlaylist(playlist);
    source.select();
    ASSERT_EQ(3, source.rowCount());
    const QColor duplicate(0xff, 0xaa, 0x33);
    const auto color = [&source](int row) {
        return source.index(row, 0).data(Qt::ForegroundRole).value<QColor>();
    };
    EXPECT_EQ(duplicate, color(0));
    EXPECT_NE(duplicate, color(1));
    EXPECT_EQ(duplicate, color(2));
    CortinaRegistry::instance().mark(m_a);
    EXPECT_NE(duplicate, color(0));
    EXPECT_NE(duplicate, color(2));
    CortinaRegistry::instance().unmark(m_a);
    EXPECT_EQ(duplicate, color(0));
    source.removeTracks({source.index(2, 0)});
    source.select();
    ASSERT_EQ(2, source.rowCount());
    EXPECT_NE(duplicate, color(0));
}

TEST_F(PlaylistTandaEditorTest, HistoryStaysReadOnly) {
    const int playlist = newPlaylist(QStringLiteral("History-like"), {m_a, m_b});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_history");
    source.selectPlaylist(playlist);
    source.select();
    PlaylistTandaEditor editor(dao(), db());
    TandaQueueModel model(&source, editor.tandaState());
    model.setEditor(&editor);
    model.setReadOnly(true);
    EXPECT_EQ(nullptr, model.editor());
    EXPECT_FALSE(model.canEditTandaPositions());
}

// Stage 2: a tanda goes from one list to another as a whole. The queue is a
// playlist too, so two playlist editors stand in for a playlist and the queue.

TEST_F(PlaylistTandaEditorTest, ATandaArrivesGroupedWithItsNameAndType) {
    const int source = newPlaylist(QStringLiteral("Valses"), {m_a, m_b, m_c, m_d});
    const int target = newPlaylist(QStringLiteral("Queue"), {m_a});
    PlaylistTandaEditor from(dao(), db());
    from.showPlaylist(source);
    const QUuid id = from.makeTanda({2, 3, 4}, TandaType::Vals);
    ASSERT_FALSE(id.isNull());
    ASSERT_TRUE(from.tandaState()->setName(id, QStringLiteral("Valses 1")));

    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    QString error;
    const QVector<QUuid> added = to.addTandas(
            {TandaEditor::copyOf(*from.tandaState()->spanById(id))}, 0, &error);
    ASSERT_EQ(1, added.size()) << error.toStdString();

    // At the bottom, grouped, with the same name and type.
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}),
            dao().getTrackIdsInPlaylistOrder(target));
    const TandaSpan* pSpan = to.tandaState()->spanById(added.first());
    ASSERT_NE(nullptr, pSpan);
    EXPECT_NE(id, pSpan->id);
    EXPECT_EQ(2, pSpan->anchorPosition);
    EXPECT_EQ(TandaType::Vals, pSpan->type);
    EXPECT_EQ(QStringLiteral("Valses 1"), pSpan->name);
    EXPECT_EQ(QVector<TrackId>({m_b, m_c, m_d}), pSpan->members);
    EXPECT_EQ(1, tandaRowsOf(target));

    // The playlist keeps its own tanda.
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}),
            dao().getTrackIdsInPlaylistOrder(source));
    from.showPlaylist(source);
    ASSERT_NE(nullptr, from.tandaState()->spanById(id));
    EXPECT_EQ(1, tandaRowsOf(source));
}

TEST_F(PlaylistTandaEditorTest, ATandaDropsWhereItIsPut) {
    const int target = newPlaylist(QStringLiteral("Queue"), {m_a, m_d});
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    TandaEditor::TandaCopy copy;
    copy.type = TandaType::Milonga;
    copy.tracks = {m_b, m_c};
    QString error;
    const QVector<QUuid> added = to.addTandas({copy}, 2, &error);
    ASSERT_EQ(1, added.size()) << error.toStdString();
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}),
            dao().getTrackIdsInPlaylistOrder(target));
    const TandaSpan* pSpan = to.tandaState()->spanById(added.first());
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(2, pSpan->anchorPosition);
    EXPECT_EQ(TandaType::Milonga, pSpan->type);
    EXPECT_TRUE(pSpan->name.isEmpty());
}

TEST_F(PlaylistTandaEditorTest, ATandaDroppedInsideAnotherLandsAfterIt) {
    const int target = newPlaylist(QStringLiteral("Queue"), {m_a, m_b, m_c});
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    const QUuid existing = to.makeTanda({1, 2}, TandaType::Tango);
    ASSERT_FALSE(existing.isNull());
    TandaEditor::TandaCopy copy;
    copy.tracks = {m_d};
    QString error;
    const QVector<QUuid> added = to.addTandas({copy}, 2, &error);
    ASSERT_EQ(1, added.size()) << error.toStdString();
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_d, m_c}),
            dao().getTrackIdsInPlaylistOrder(target));
    const TandaSpan* pExisting = to.tandaState()->spanById(existing);
    ASSERT_NE(nullptr, pExisting);
    EXPECT_EQ(QVector<TrackId>({m_a, m_b}), pExisting->members);
    EXPECT_EQ(3, to.tandaState()->spanById(added.first())->anchorPosition);
}

TEST_F(PlaylistTandaEditorTest, ASevenTrackTandaArrivesWhole) {
    const int target = newPlaylist(QStringLiteral("Queue"), {m_a});
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    TandaEditor::TandaCopy copy;
    copy.tracks = {m_b, m_c, m_d, m_a, m_b, m_c, m_d};
    QString error;
    const QVector<QUuid> added = to.addTandas({copy}, 0, &error);
    ASSERT_EQ(1, added.size()) << error.toStdString();
    EXPECT_EQ(7, to.tandaState()->spanById(added.first())->members.size());
}

TEST_F(PlaylistTandaEditorTest, SeveralTandasArriveInOrder) {
    const int target = newPlaylist(QStringLiteral("Queue"), {m_a});
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    TandaEditor::TandaCopy first;
    first.tracks = {m_b, m_c};
    first.name = QStringLiteral("First");
    TandaEditor::TandaCopy second;
    second.tracks = {m_d};
    second.type = TandaType::Vals;
    second.name = QStringLiteral("Second");
    QString error;
    const QVector<QUuid> added = to.addTandas({first, second}, 1, &error);
    ASSERT_EQ(2, added.size()) << error.toStdString();
    EXPECT_EQ(QVector<TrackId>({m_b, m_c, m_d, m_a}),
            dao().getTrackIdsInPlaylistOrder(target));
    EXPECT_EQ(QStringLiteral("First"), to.tandaState()->spanById(added.at(0))->name);
    EXPECT_EQ(1, to.tandaState()->spanById(added.at(0))->anchorPosition);
    EXPECT_EQ(QStringLiteral("Second"), to.tandaState()->spanById(added.at(1))->name);
    EXPECT_EQ(3, to.tandaState()->spanById(added.at(1))->anchorPosition);
}

TEST_F(PlaylistTandaEditorTest, ALockedPlaylistTakesNoTanda) {
    const int target = newPlaylist(QStringLiteral("Locked"), {m_a});
    ASSERT_TRUE(dao().setPlaylistLocked(target, true));
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    TandaEditor::TandaCopy copy;
    copy.tracks = {m_b, m_c};
    QString error;
    EXPECT_TRUE(to.addTandas({copy}, 0, &error).isEmpty());
    EXPECT_FALSE(error.isEmpty());
    EXPECT_EQ(QVector<TrackId>({m_a}), dao().getTrackIdsInPlaylistOrder(target));
}

TEST_F(PlaylistTandaEditorTest, TheDragCarriesTheTandas) {
    TandaEditor::TandaCopy first;
    first.type = TandaType::Vals;
    first.name = QStringLiteral("Valses 1");
    first.tracks = {m_b, m_c};
    TandaEditor::TandaCopy second;
    second.tracks = {m_d};
    const QVector<TandaEditor::TandaCopy> decoded =
            TandaEditor::decodeTandas(TandaEditor::encodeTandas({first, second}));
    ASSERT_EQ(2, decoded.size());
    EXPECT_EQ(TandaType::Vals, decoded.at(0).type);
    EXPECT_EQ(QStringLiteral("Valses 1"), decoded.at(0).name);
    EXPECT_EQ(QVector<TrackId>({m_b, m_c}), decoded.at(0).tracks);
    EXPECT_EQ(TandaType::Tango, decoded.at(1).type);
    EXPECT_EQ(QVector<TrackId>({m_d}), decoded.at(1).tracks);
    EXPECT_TRUE(TandaEditor::decodeTandas(QByteArray("not json")).isEmpty());
}

TEST_F(PlaylistTandaEditorTest, ASingleTrackFromATandaGoesInPlain) {
    const int target = newPlaylist(QStringLiteral("Queue"), {m_a, m_d});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_single");
    source.selectPlaylist(target);
    source.select();
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(target);
    source.setTandaQueueState(to.tandaState());
    TandaQueueModel model(&source, to.tandaState());
    model.setEditor(&to);
    model.setPlaylistMode(true);
    ASSERT_EQ(1, model.addTracksWithTrackIds(QModelIndex(), {m_b}, nullptr));
    EXPECT_EQ(QVector<TrackId>({m_a, m_d, m_b}), dao().getTrackIdsInPlaylistOrder(target));
    EXPECT_TRUE(to.tandaState()->spans().isEmpty());
}

// Stage 3: tandas from the queue or History go into any playlist, also one
// that is not the playlist on screen.

TEST_F(PlaylistTandaEditorTest, TandasGoIntoAPlaylistThatIsNotShown) {
    const int shown = newPlaylist(QStringLiteral("Shown"), {m_a});
    const int other = newPlaylist(QStringLiteral("Other"), {m_a});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(shown);
    TandaEditor::TandaCopy copy;
    copy.type = TandaType::Vals;
    copy.name = QStringLiteral("Valses 1");
    copy.tracks = {m_b, m_c};
    QString error;
    ASSERT_EQ(1, editor.addTandasTo(other, {copy}, &error).size()) << error.toStdString();

    // The shown playlist is untouched and still shown.
    EXPECT_EQ(shown, editor.playlistId());
    EXPECT_EQ(QVector<TrackId>({m_a}), dao().getTrackIdsInPlaylistOrder(shown));
    EXPECT_TRUE(editor.tandaState()->spans().isEmpty());

    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c}), dao().getTrackIdsInPlaylistOrder(other));
    editor.showPlaylist(other);
    ASSERT_EQ(1, editor.tandaState()->spans().size());
    const TandaSpan& span = editor.tandaState()->spans().first();
    EXPECT_EQ(2, span.anchorPosition);
    EXPECT_EQ(TandaType::Vals, span.type);
    EXPECT_EQ(QStringLiteral("Valses 1"), span.name);
}

TEST_F(PlaylistTandaEditorTest, TandasGoIntoTheShownPlaylistThroughItsEditor) {
    const int shown = newPlaylist(QStringLiteral("Shown"), {m_a});
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(shown);
    const QUuid existing = editor.makeTanda({1}, TandaType::Tango);
    ASSERT_FALSE(existing.isNull());
    TandaEditor::TandaCopy copy;
    copy.tracks = {m_b, m_c};
    QString error;
    ASSERT_EQ(1, editor.addTandasTo(shown, {copy}, &error).size()) << error.toStdString();
    // Seen at once, and the existing tanda is kept.
    EXPECT_EQ(2, editor.tandaState()->spans().size());
    EXPECT_EQ(2, tandaRowsOf(shown));
}

TEST_F(PlaylistTandaEditorTest, HistoryTandasCanBeCopied) {
    const int playlist = newPlaylist(QStringLiteral("History-like"), {m_a, m_b, m_c});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_history_copy");
    source.selectPlaylist(playlist);
    source.select();
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    const QUuid id = editor.makeTanda({2, 3}, TandaType::Milonga);
    ASSERT_FALSE(id.isNull());
    TandaQueueModel model(&source, editor.tandaState());
    model.setReadOnly(true);
    EXPECT_TRUE(model.canAddTandaToQueue());
    // Read-only, yet its tandas are there to copy.
    ASSERT_NE(nullptr, model.tandaState());
    ASSERT_NE(nullptr, model.tandaState()->spanById(id));
    const int queue = newPlaylist(QStringLiteral("Queue"), {m_d});
    PlaylistTandaEditor to(dao(), db());
    to.showPlaylist(queue);
    const auto added = to.addTandas(
            {TandaEditor::copyOf(*model.tandaState()->spanById(id))}, 0, nullptr);
    ASSERT_EQ(1, added.size());
    const auto* pCopy = to.tandaState()->spanById(added.first());
    ASSERT_NE(nullptr, pCopy);
    EXPECT_EQ(TandaType::Milonga, pCopy->type);
    EXPECT_EQ(QVector<TrackId>({m_b, m_c}), pCopy->members);
    EXPECT_EQ(QVector<TrackId>({m_d, m_b, m_c}), dao().getTrackIdsInPlaylistOrder(queue));
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c}), dao().getTrackIdsInPlaylistOrder(playlist));
    EXPECT_NE(nullptr, model.tandaState()->spanById(id));
}

// A performance mark is a queue matter (2026-12-06): a playlist shows the
// cortina marks only.
TEST_F(PlaylistTandaEditorTest, APlaylistShowsCortinasButNotPerformances) {
    const int playlist = newPlaylist(QStringLiteral("Marks"), {m_a, m_b, m_c});
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_marks");
    source.selectPlaylist(playlist);
    source.select();
    PlaylistTandaEditor editor(dao(), db());
    editor.showPlaylist(playlist);
    TandaQueueModel model(&source, editor.tandaState());
    model.setEditor(&editor);
    model.setPlaylistMode(true);
    CortinaRegistry::instance().mark(m_a);
    PerformanceRegistry::instance().mark(&source, 1);
    // The type column is the one where the cortina shows its "c".
    int column = -1;
    for (int candidate = 0; candidate < model.columnCount(); ++candidate) {
        if (model.index(0, candidate).data(Qt::DisplayRole).toString() ==
                QStringLiteral("c")) {
            column = candidate;
            break;
        }
    }
    ASSERT_GE(column, 0);
    const QString first = model.index(0, column).data(Qt::DisplayRole).toString();
    const QString second = model.index(1, column).data(Qt::DisplayRole).toString();
    const QVariant secondBackground = model.index(1, column).data(Qt::BackgroundRole);
    CortinaRegistry::instance().unmark(m_a);
    PerformanceRegistry::instance().unmark(1);
    EXPECT_EQ(QStringLiteral("c"), first);
    EXPECT_TRUE(second.isEmpty());
    EXPECT_FALSE(secondBackground.isValid());
}

// Cortinas next to each other are normal in a playlist too, e.g. a playlist
// of cortinas next to a tanda (decided 2026-12-06).
TEST_F(PlaylistTandaEditorTest, CortinasNextToEachOtherAreFineInAPlaylist) {
    const int playlist = newPlaylist(QStringLiteral("Cortinas"), {m_a, m_b, m_c, m_d});
    PlaylistTandaEditor editor(dao(), db());
    PlaylistTableModel source(nullptr, trackCollectionManager(), "playlist_tanda_cortinas");
    source.selectPlaylist(playlist);
    source.select();
    TandaQueueModel model(&source, editor.tandaState());
    model.setPlaylistMode(true);
    model.setEditor(&editor);
    editor.showPlaylist(playlist);
    ASSERT_FALSE(editor.makeTanda({1, 2}, TandaType::Tango).isNull());
    CortinaRegistry::instance().mark(m_c);
    CortinaRegistry::instance().mark(m_d);
    const bool problem = anyProblem(model);
    CortinaRegistry::instance().unmark(m_c);
    CortinaRegistry::instance().unmark(m_d);
    EXPECT_FALSE(problem);
}

// The cortina mark belongs to the track, so the library shows it, too.

class LibraryCortinaTest : public PlaylistTandaEditorTest {
  protected:
    LibraryCortinaTest()
            : m_keepQueue(ConfigKey(QStringLiteral("[AutoDJ]"),
                      QStringLiteral("keep_queue"))) {
        m_keepQueue.set(1.0);
    }

    void SetUp() override {
        PlaylistTandaEditorTest::SetUp();
        // The library gets its titles from this cache.
        const QString view = QStringLiteral("cortina_test_view");
        QSqlQuery query(db());
        ASSERT_TRUE(query.exec(QStringLiteral(
                "CREATE TEMPORARY VIEW %1 AS SELECT library.id, library.artist, "
                "library.title FROM library")
                        .arg(view)));
        m_pCache = QSharedPointer<BaseTrackCache>::create(internalCollection(),
                view,
                LIBRARYTABLE_ID,
                QStringList{LIBRARYTABLE_ID, LIBRARYTABLE_ARTIST, LIBRARYTABLE_TITLE},
                QStringList{LIBRARYTABLE_TITLE},
                false);
        internalCollection()->connectTrackSource(m_pCache);
    }

    void TearDown() override {
        for (const TrackId& trackId : {m_a, m_b, m_c, m_d}) {
            CortinaRegistry::instance().unmark(trackId);
        }
        internalCollection()->disconnectTrackSource();
        PlaylistTandaEditorTest::TearDown();
    }

    static int rowOf(const BaseSqlTableModel& model, TrackId trackId) {
        const QVector<int> rows = model.getTrackRows(trackId);
        EXPECT_EQ(1, rows.size());
        return rows.value(0, -1);
    }

    static QModelIndex titleOf(const BaseSqlTableModel& model, TrackId trackId) {
        const int column = model.fieldIndex(LIBRARYTABLE_TITLE);
        EXPECT_GE(column, 0);
        return model.index(rowOf(model, trackId), column);
    }

    static void expectMarked(const BaseSqlTableModel& model, TrackId trackId) {
        expectMarkedRow(titleOf(model, trackId));
    }

    static void expectMarkedRow(const QModelIndex& title) {
        EXPECT_EQ(QColor(0x33, 0x88, 0xff),
                title.data(Qt::ForegroundRole).value<QColor>());
        const QString plain = title.data(Qt::EditRole).toString();
        EXPECT_FALSE(plain.contains(QStringLiteral("CORTINA")))
                << "the stored title is untouched";
        EXPECT_EQ(QStringLiteral("[-- CORTINA --] ") + plain, title.data().toString());
    }

    static void expectPlain(const BaseSqlTableModel& model, TrackId trackId) {
        expectPlainRow(titleOf(model, trackId));
    }

    static void expectPlainRow(const QModelIndex& title) {
        EXPECT_NE(QColor(0x33, 0x88, 0xff),
                title.data(Qt::ForegroundRole).value<QColor>());
        EXPECT_EQ(title.data(Qt::EditRole).toString(), title.data().toString());
    }

    /// The menu for these tracks. Finds an action by its text.
    std::unique_ptr<WTrackMenu> menuFor(
            LibraryTableModel* pModel, const QList<TrackId>& trackIds) {
        auto pMenu = std::make_unique<WTrackMenu>(
                nullptr, config(), nullptr, WTrackMenu::Feature::AutoDJ, pModel);
        QModelIndexList indexes;
        for (const TrackId& trackId : trackIds) {
            indexes.append(titleOf(*pModel, trackId));
        }
        pMenu->loadTrackModelIndices(indexes);
        return pMenu;
    }

    static QAction* visibleAction(const WTrackMenu& menu, const char* pText) {
        const QList<QAction*> actions = menu.actions();
        for (QAction* pAction : actions) {
            if (pAction->isVisible() && pAction->text() == WTrackMenu::tr(pText)) {
                return pAction;
            }
        }
        return nullptr;
    }

  private:
    ControlObject m_keepQueue;
    QSharedPointer<BaseTrackCache> m_pCache;
};

TEST_F(LibraryCortinaTest, TheLibraryShowsWhichTracksAreCortinas) {
    CortinaRegistry::instance().mark(m_a);
    LibraryTableModel library(nullptr, trackCollectionManager(), "cortina_library");
    library.select();
    expectMarked(library, m_a);
    expectPlain(library, m_b);

    // A change shows at once, without loading the list again.
    QSignalSpy changed(&library, &QAbstractItemModel::dataChanged);
    CortinaRegistry::instance().mark(m_b);
    EXPECT_GE(changed.count(), 1);
    expectMarked(library, m_b);
    CortinaRegistry::instance().unmark(m_a);
    expectPlain(library, m_a);
}

TEST_F(LibraryCortinaTest, ACrateShowsWhichTracksAreCortinas) {
    Crate crate;
    crate.setName(QStringLiteral("Cortinas"));
    CrateId crateId;
    ASSERT_TRUE(internalCollection()->insertCrate(crate, &crateId));
    ASSERT_TRUE(internalCollection()->addCrateTracks(crateId, {m_a, m_b}));
    CortinaRegistry::instance().mark(m_a);
    CrateTableModel model(nullptr, trackCollectionManager());
    model.selectCrate(crateId);
    model.select();
    expectMarked(model, m_a);
    expectPlain(model, m_b);
}

TEST_F(LibraryCortinaTest, AddAsCortinaIsOffWhenAllTracksAreCortinas) {
    CortinaRegistry::instance().mark(m_a);
    CortinaRegistry::instance().mark(m_b);
    LibraryTableModel library(nullptr, trackCollectionManager(), "cortina_menu");
    library.select();

    auto pMenu = menuFor(&library, {m_a});
    QAction* pAdd = visibleAction(*pMenu, "Add to TangoQ as Cortina");
    ASSERT_NE(nullptr, pAdd);
    EXPECT_FALSE(pAdd->isEnabled());

    pMenu = menuFor(&library, {m_a, m_b});
    pAdd = visibleAction(*pMenu, "Add to TangoQ as Cortinas");
    ASSERT_NE(nullptr, pAdd);
    EXPECT_FALSE(pAdd->isEnabled());

    // A mixed selection still has tracks to mark.
    pMenu = menuFor(&library, {m_a, m_c});
    pAdd = visibleAction(*pMenu, "Add to TangoQ as Cortinas");
    ASSERT_NE(nullptr, pAdd);
    EXPECT_TRUE(pAdd->isEnabled());

    pMenu = menuFor(&library, {m_c});
    pAdd = visibleAction(*pMenu, "Add to TangoQ as Cortina");
    ASSERT_NE(nullptr, pAdd);
    EXPECT_TRUE(pAdd->isEnabled());
}

TEST_F(LibraryCortinaTest, TheLibraryMenuSetsAndClearsTheMark) {
    LibraryTableModel library(nullptr, trackCollectionManager(), "cortina_toggle");
    library.select();

    auto pMenu = menuFor(&library, {m_a, m_b});
    EXPECT_EQ(nullptr, visibleAction(*pMenu, "Set as Performance Tracks"))
            << "performances belong to the queue";
    QAction* pSet = visibleAction(*pMenu, "Set as Cortinas");
    ASSERT_NE(nullptr, pSet);
    pSet->trigger();
    EXPECT_TRUE(CortinaRegistry::instance().contains(m_a));
    EXPECT_TRUE(CortinaRegistry::instance().contains(m_b));
    EXPECT_FALSE(CortinaRegistry::instance().contains(m_c));

    pMenu = menuFor(&library, {m_a});
    QAction* pClear = visibleAction(*pMenu, "Set as Track");
    ASSERT_NE(nullptr, pClear);
    pClear->trigger();
    EXPECT_FALSE(CortinaRegistry::instance().contains(m_a));
    EXPECT_TRUE(CortinaRegistry::instance().contains(m_b));
}

// The lists of iTunes and other programs. Looking at a track there must not
// add it to the library.

class ExternalListTest : public LibraryCortinaTest {
  protected:
    void SetUp() override {
        LibraryCortinaTest::SetUp();
        // The numbers in iTunes have nothing to do with the ones in TangoQ.
        addToITunes(kNew, getTestDir().filePath(QStringLiteral("id3-test-data/TOAL_TPE2.mp3")));
        addToITunes(kMissing, QStringLiteral("/no/such/folder/Lost.mp3"));
        addToITunes(kKnown,
                internalCollection()->getTrackDAO().getTrackLocation(m_a));
        QSqlQuery query(db());
        ASSERT_TRUE(query.exec(QStringLiteral(
                "INSERT INTO itunes_playlists (id, name) VALUES (1, 'Set')")));
        ASSERT_TRUE(query.exec(QStringLiteral(
                "INSERT INTO itunes_playlist_tracks (playlist_id, track_id, position) "
                "SELECT 1, id, id FROM itunes_library")));

        m_pITunesCache = QSharedPointer<BaseTrackCache>::create(internalCollection(),
                QStringLiteral("itunes_library"),
                LIBRARYTABLE_ID,
                QStringList{LIBRARYTABLE_ID,
                        LIBRARYTABLE_ARTIST,
                        LIBRARYTABLE_TITLE,
                        TRACKLOCATIONSTABLE_LOCATION},
                QStringList{LIBRARYTABLE_TITLE},
                false);
        m_pLibraryList = std::make_unique<BaseExternalTrackModel>(nullptr,
                trackCollectionManager(),
                "itunes_test",
                QStringLiteral("itunes_library"),
                m_pITunesCache);
        m_pLibraryList->setSearch(QString());
        m_pLibraryList->select();
        m_pPlaylist = std::make_unique<BaseExternalPlaylistModel>(nullptr,
                trackCollectionManager(),
                "itunes_playlist_test",
                QStringLiteral("itunes_playlists"),
                QStringLiteral("itunes_playlist_tracks"),
                m_pITunesCache);
        m_pPlaylist->setPlaylistById(1);
        m_pPlaylist->select();
        ASSERT_EQ(3, m_pLibraryList->rowCount());
        ASSERT_EQ(3, m_pPlaylist->rowCount());
    }

    void addToITunes(int id, const QString& location) {
        QSqlQuery query(db());
        query.prepare(QStringLiteral(
                "INSERT INTO itunes_library (id, artist, title, location) "
                "VALUES (:id, 'iTunes artist', 'iTunes title', :location)"));
        query.bindValue(QStringLiteral(":id"), id);
        query.bindValue(QStringLiteral(":location"), location);
        ASSERT_TRUE(query.exec());
    }

    int tracksInLibrary() {
        QSqlQuery query(db());
        EXPECT_TRUE(query.exec(QStringLiteral("SELECT COUNT(*) FROM library")));
        return query.next() ? query.value(0).toInt() : -1;
    }

    QList<BaseSqlTableModel*> lists() const {
        return {m_pLibraryList.get(), m_pPlaylist.get()};
    }

    static QModelIndex indexOf(const BaseSqlTableModel& list, int iTunesId) {
        for (int row = 0; row < list.rowCount(); ++row) {
            const QModelIndex index = list.index(row, 0);
            if (index.data(Qt::EditRole).toInt() == iTunesId) {
                return index;
            }
        }
        ADD_FAILURE() << "not in the list: " << iTunesId;
        return {};
    }

    static QModelIndex titleIn(const BaseSqlTableModel& list, int iTunesId) {
        const int column = list.fieldIndex(LIBRARYTABLE_TITLE);
        EXPECT_GE(column, 0);
        return indexOf(list, iTunesId).siblingAtColumn(column);
    }

    static constexpr int kNew = 901;
    static constexpr int kMissing = 902;
    static constexpr int kKnown = 903;

    std::unique_ptr<BaseExternalTrackModel> m_pLibraryList;
    std::unique_ptr<BaseExternalPlaylistModel> m_pPlaylist;

  private:
    QSharedPointer<BaseTrackCache> m_pITunesCache;
};

TEST_F(ExternalListTest, LookingATrackUpDoesNotAddIt) {
    const int before = tracksInLibrary();
    const auto pLists = lists();
    for (const BaseSqlTableModel* pList : pLists) {
        EXPECT_EQ(nullptr, pList->findTrack(indexOf(*pList, kNew)));
        EXPECT_FALSE(pList->findTrackId(indexOf(*pList, kNew)).isValid());
        // A track that is in the library is found.
        EXPECT_EQ(m_a, pList->findTrackId(indexOf(*pList, kKnown)));
        const TrackPointer pKnown = pList->findTrack(indexOf(*pList, kKnown));
        ASSERT_TRUE(pKnown);
        EXPECT_EQ(m_a, pKnown->getId());
    }
    EXPECT_EQ(before, tracksInLibrary());
}

TEST_F(ExternalListTest, UsingATrackStillAddsIt) {
    const int before = tracksInLibrary();
    const TrackPointer pTrack = m_pPlaylist->getTrack(indexOf(*m_pPlaylist, kNew));
    ASSERT_TRUE(pTrack);
    EXPECT_EQ(QStringLiteral("iTunes title"), pTrack->getTitle());
    EXPECT_EQ(before + 1, tracksInLibrary());
    EXPECT_EQ(pTrack->getId(), m_pPlaylist->findTrackId(indexOf(*m_pPlaylist, kNew)));
}

TEST_F(ExternalListTest, AMissingFileIsNeverAdded) {
    const int before = tracksInLibrary();
    const auto pLists = lists();
    for (const BaseSqlTableModel* pList : pLists) {
        EXPECT_EQ(nullptr, pList->getTrack(indexOf(*pList, kMissing)));
        EXPECT_FALSE(pList->getTrackId(indexOf(*pList, kMissing)).isValid());
    }
    EXPECT_EQ(before, tracksInLibrary());
}

TEST_F(ExternalListTest, OpeningTheMenuDoesNotAddTracks) {
    CortinaRegistry::instance().mark(m_a);
    const int before = tracksInLibrary();
    const auto pLists = lists();
    for (BaseSqlTableModel* pList : pLists) {
        WTrackMenu menu(nullptr,
                config(),
                nullptr,
                WTrackMenu::Feature::AutoDJ | WTrackMenu::Feature::SearchRelated |
                        WTrackMenu::Feature::FindOnWeb,
                pList);
        menu.loadTrackModelIndices({indexOf(*pList, kNew)});
        QAction* pAdd = visibleAction(menu, "Add to TangoQ as Cortina");
        ASSERT_NE(nullptr, pAdd);
        EXPECT_TRUE(pAdd->isEnabled());

        // The one that is in the library is a cortina already.
        menu.loadTrackModelIndices({indexOf(*pList, kKnown)});
        pAdd = visibleAction(menu, "Add to TangoQ as Cortina");
        ASSERT_NE(nullptr, pAdd);
        EXPECT_FALSE(pAdd->isEnabled());

        // A track that is not in the library cannot be a cortina yet.
        menu.loadTrackModelIndices({indexOf(*pList, kKnown), indexOf(*pList, kNew)});
        pAdd = visibleAction(menu, "Add to TangoQ as Cortinas");
        ASSERT_NE(nullptr, pAdd);
        EXPECT_TRUE(pAdd->isEnabled());
    }
    EXPECT_EQ(before, tracksInLibrary());
}

TEST_F(ExternalListTest, ShowsWhichTracksAreCortinas) {
    CortinaRegistry::instance().mark(m_a);
    // This number belongs to another track in iTunes.
    CortinaRegistry::instance().mark(TrackId(QVariant(kNew)));
    const int before = tracksInLibrary();
    const auto pLists = lists();
    for (const BaseSqlTableModel* pList : pLists) {
        expectMarkedRow(titleIn(*pList, kKnown));
        expectPlainRow(titleIn(*pList, kNew));
        expectPlainRow(titleIn(*pList, kMissing));
        EXPECT_FALSE(pList->showsLibraryCortinaMarks())
                << "the menu to set cortinas is for the library";
    }

    // A change shows at once, without loading the list again.
    for (BaseSqlTableModel* pList : pLists) {
        QSignalSpy changed(pList, &QAbstractItemModel::dataChanged);
        CortinaRegistry::instance().unmark(m_a);
        EXPECT_GE(changed.count(), 1);
        expectPlainRow(titleIn(*pList, kKnown));
        CortinaRegistry::instance().mark(m_a);
        expectMarkedRow(titleIn(*pList, kKnown));
    }
    EXPECT_EQ(before, tracksInLibrary());
    CortinaRegistry::instance().unmark(TrackId(QVariant(kNew)));
}

TEST_F(ExternalListTest, ATrackAddedAsACortinaShowsAsOne) {
    const auto pLists = lists();
    expectPlainRow(titleIn(*m_pPlaylist, kNew));
    const TrackId trackId = m_pPlaylist->getTrackId(indexOf(*m_pPlaylist, kNew));
    ASSERT_TRUE(trackId.isValid());
    CortinaRegistry::instance().mark(trackId);
    for (const BaseSqlTableModel* pList : pLists) {
        expectMarkedRow(titleIn(*pList, kNew));
        expectPlainRow(titleIn(*pList, kKnown));
    }
    CortinaRegistry::instance().unmark(trackId);
}

TEST_F(ExternalListTest, LookingAtAFileInTheComputerViewDoesNotAddIt) {
    BrowseTableModel files(nullptr, trackCollectionManager(), nullptr);
    const auto addFile = [&files](const QString& location) {
        QList<QStandardItem*> row;
        for (int column = 0; column < files.columnCount(); ++column) {
            row.append(new QStandardItem(
                    column == COLUMN_NATIVELOCATION ? location : QString()));
        }
        files.appendRow(row);
    };
    addFile(getTestDir().filePath(QStringLiteral("id3-test-data/TOAL_TPE2.mp3")));
    addFile(internalCollection()->getTrackDAO().getTrackLocation(m_a));
    ASSERT_EQ(2, files.rowCount());
    const int before = tracksInLibrary();

    // The Computer view shows its files through this proxy.
    ProxyTrackModel proxy(&files, true);
    ASSERT_EQ(2, proxy.rowCount());
    int found = 0;
    for (int row = 0; row < proxy.rowCount(); ++row) {
        const TrackId trackId = proxy.findTrackId(proxy.index(row, 0));
        const TrackPointer pTrack = proxy.findTrack(proxy.index(row, 0));
        EXPECT_EQ(trackId.isValid(), pTrack != nullptr);
        if (trackId.isValid()) {
            EXPECT_EQ(m_a, trackId);
            ++found;
        }
    }
    EXPECT_EQ(1, found);
    EXPECT_EQ(before, tracksInLibrary());
}

// Where a drop lands, in the view that shows playlists and the queue.
class DropTest : public PlaylistTandaEditorTest {
  protected:
    void showPlaylist(const QList<TrackId>& trackIds) {
        m_playlistId = newPlaylist(QStringLiteral("Drops"), trackIds);
        m_pSource = std::make_unique<PlaylistTableModel>(
                nullptr, trackCollectionManager(), "playlist_drops");
        m_pSource->selectPlaylist(m_playlistId);
        m_pSource->select();
        m_pEditor = std::make_unique<PlaylistTandaEditor>(dao(), db());
        m_pEditor->showPlaylist(m_playlistId);
        m_pSource->setTandaQueueState(m_pEditor->tandaState());
        m_pModel = std::make_unique<TandaQueueModel>(
                m_pSource.get(), m_pEditor->tandaState());
        m_pModel->setEditor(m_pEditor.get());
        m_pModel->setPlaylistMode(true);
        m_pView = std::make_unique<WTandaQueueView>(nullptr, config(), nullptr, 1.0);
        m_pView->setModel(m_pModel.get());
        m_pView->setAcceptDrops(true);
        m_pView->resize(600, 600);
    }

    void TearDown() override {
        m_pView.reset();
        m_pModel.reset();
        m_pEditor.reset();
        m_pSource.reset();
        PlaylistTandaEditorTest::TearDown();
    }

    // An expanded tanda.
    QUuid makeTanda(const QVector<int>& positions) {
        const QUuid id = m_pEditor->makeTanda(positions, TandaType::Tango);
        EXPECT_FALSE(id.isNull());
        if (m_pModel->isTandaCollapsed(id)) {
            m_pModel->toggleTanda(id);
        }
        return id;
    }

    QPoint upperHalf(int row) const {
        return QPoint(20, m_pView->rowViewportPosition(row) + 2);
    }
    QPoint lowerHalf(int row) const {
        return QPoint(20,
                m_pView->rowViewportPosition(row) + m_pView->rowHeight(row) - 2);
    }
    QPoint belowTheLastRow() const {
        return lowerHalf(m_pModel->rowCount() - 1) + QPoint(0, 20);
    }

    // A drag from another list. Qt sends the drop where the drag entered.
    void enter(const QMimeData& mimeData, const QPoint& point) {
        QDragEnterEvent event(
                point, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(m_pView->viewport(), &event);
        EXPECT_TRUE(event.isAccepted());
    }
    void move(const QMimeData& mimeData, const QPoint& point) {
        QDragMoveEvent event(
                point, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(m_pView->viewport(), &event);
    }
    void drop(const QMimeData& mimeData, const QPoint& point) {
        QDropEvent event(
                point, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(m_pView->viewport(), &event);
    }

    // Whether a light line goes all the way across at this height.
    bool lineAt(int y) const {
        const QImage image = m_pView->viewport()->grab().toImage();
        const int imageY = static_cast<int>(y * image.devicePixelRatio());
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, imageY) != QColor(0xf0, 0xf0, 0xf0)) {
                return false;
            }
        }
        return true;
    }

    void setTrack(QMimeData* pMimeData, TrackId trackId) {
        pMimeData->setUrls({QUrl::fromLocalFile(
                internalCollection()->getTrackDAO().getTrackLocation(trackId))});
    }

    // Moves the tanda as a drop at this point does.
    QVector<TrackId> dropTanda(const QUuid& id, const QPoint& point) {
        QString error;
        EXPECT_TRUE(m_pEditor->moveTanda(
                id, m_pView->destinationAnchorForDrop(point, id), &error))
                << error.toStdString();
        return tracks();
    }

    QVector<TrackId> tracks() {
        return dao().getTrackIdsInPlaylistOrder(m_playlistId);
    }

    TrackViewControls m_viewControls;
    int m_playlistId{-1};
    std::unique_ptr<PlaylistTableModel> m_pSource;
    std::unique_ptr<PlaylistTandaEditor> m_pEditor;
    std::unique_ptr<TandaQueueModel> m_pModel;
    std::unique_ptr<WTandaQueueView> m_pView;
};

TEST_F(DropTest, ATandaDraggedDownLandsAtThePointer) {
    showPlaylist({m_a, m_b, m_c, m_d, m_c, m_d});
    const QUuid tanda = makeTanda({1, 2});
    // Rows: header, a, b, c, d, c, d.
    ASSERT_EQ(7, m_pModel->rowCount());

    // Right below itself, or on itself: it stays.
    const QVector<TrackId> before = tracks();
    for (const QPoint& point : {upperHalf(0),
                 lowerHalf(0),
                 upperHalf(1),
                 lowerHalf(1),
                 lowerHalf(2),
                 upperHalf(3)}) {
        EXPECT_EQ(1, m_pView->destinationAnchorForDrop(point, tanda)) << point.y();
    }
    EXPECT_EQ(before, dropTanda(tanda, upperHalf(3)));

    // Between the first c and d.
    EXPECT_EQ(2, m_pView->destinationAnchorForDrop(lowerHalf(3), tanda));
    EXPECT_EQ(2, m_pView->destinationAnchorForDrop(upperHalf(4), tanda));
    // Above the last track, and at the end.
    EXPECT_EQ(4, m_pView->destinationAnchorForDrop(upperHalf(6), tanda));
    EXPECT_EQ(5, m_pView->destinationAnchorForDrop(lowerHalf(6), tanda));
    EXPECT_EQ(5, m_pView->destinationAnchorForDrop(belowTheLastRow(), tanda));

    EXPECT_EQ(QVector<TrackId>({m_c, m_a, m_b, m_d, m_c, m_d}),
            dropTanda(tanda, upperHalf(4)));
    ASSERT_NE(nullptr, m_pEditor->tandaState()->spanById(tanda));
    EXPECT_EQ(2, m_pEditor->tandaState()->spanById(tanda)->anchorPosition);
}

TEST_F(DropTest, ATandaDraggedUpLandsAtThePointer) {
    showPlaylist({m_a, m_b, m_c, m_d});
    const QUuid tanda = makeTanda({3, 4});
    // Rows: a, b, header, c, d.
    EXPECT_EQ(QVector<TrackId>({m_a, m_c, m_d, m_b}), dropTanda(tanda, lowerHalf(0)));
    EXPECT_EQ(QVector<TrackId>({m_c, m_d, m_a, m_b}), dropTanda(tanda, upperHalf(0)));
}

TEST_F(DropTest, ATandaNeverLandsInsideAnother) {
    showPlaylist({m_a, m_b, m_c, m_d, m_a});
    const QUuid first = makeTanda({1, 2});
    const QUuid second = makeTanda({3, 4});
    // Rows: header, a, b, header, c, d, a.
    ASSERT_EQ(7, m_pModel->rowCount());
    EXPECT_EQ(QVector<TrackId>({m_c, m_d, m_a, m_b, m_a}),
            dropTanda(first, upperHalf(5)));
    EXPECT_NE(nullptr, m_pEditor->tandaState()->spanById(first));
    EXPECT_NE(nullptr, m_pEditor->tandaState()->spanById(second));
    // Rows: header, c, d, header, a, b, a. Up into the other: after it, where
    // it is now.
    EXPECT_EQ(3, m_pView->destinationAnchorForDrop(upperHalf(2), first));
}

TEST_F(DropTest, ATrackDroppedRightOfTheColumnsLandsAtTheRow) {
    showPlaylist({m_a, m_b, m_c});
    const int columnsEnd = m_pView->horizontalHeader()->length();
    m_pView->resize(columnsEnd + 200, 600);
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    const QPoint point(columnsEnd + 100, upperHalf(1).y());
    enter(mimeData, point);
    drop(mimeData, point);
    EXPECT_EQ(QVector<TrackId>({m_a, m_d, m_b, m_c}), tracks());
}

TEST_F(DropTest, TheLineShowsWhereATrackLands) {
    showPlaylist({m_a, m_b, m_c});
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    enter(mimeData, upperHalf(0));
    EXPECT_EQ(-1, m_pView->dropLineRow());

    move(mimeData, upperHalf(0));
    EXPECT_EQ(0, m_pView->dropLineRow());
    EXPECT_TRUE(lineAt(1)) << "whole at the top";
    move(mimeData, belowTheLastRow());
    EXPECT_EQ(3, m_pView->dropLineRow());
    EXPECT_TRUE(lineAt(m_pView->rowViewportPosition(2) + m_pView->rowHeight(2)));
    // The same edge from both sides.
    move(mimeData, lowerHalf(0));
    EXPECT_EQ(1, m_pView->dropLineRow());
    EXPECT_TRUE(lineAt(m_pView->rowViewportPosition(1)));
    move(mimeData, upperHalf(1));
    EXPECT_EQ(1, m_pView->dropLineRow());

    drop(mimeData, upperHalf(1));
    EXPECT_EQ(-1, m_pView->dropLineRow());
    // The new track is selected, and its outline has the color of the line.
    m_pView->clearSelection();
    EXPECT_FALSE(lineAt(m_pView->rowViewportPosition(1)));
    EXPECT_EQ(QVector<TrackId>({m_a, m_d, m_b, m_c}), tracks());
}

TEST_F(DropTest, TheLineGoesWhenTheDragLeaves) {
    showPlaylist({m_a, m_b});
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    enter(mimeData, upperHalf(1));
    move(mimeData, upperHalf(1));
    EXPECT_EQ(1, m_pView->dropLineRow());
    QDragLeaveEvent leave;
    QApplication::sendEvent(m_pView->viewport(), &leave);
    EXPECT_EQ(-1, m_pView->dropLineRow());
}

TEST_F(DropTest, AnEmptyListShowsTheLineAtTheTop) {
    showPlaylist({});
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    enter(mimeData, QPoint(20, 200));
    move(mimeData, QPoint(20, 200));
    EXPECT_EQ(0, m_pView->dropLineRow());
    EXPECT_TRUE(lineAt(1));
}

TEST_F(DropTest, ATandaFromAnotherListShowsTheLineOutsideOtherTandas) {
    showPlaylist({m_a, m_b, m_c});
    makeTanda({1, 2});
    // Rows: header, a, b, c.
    TandaEditor::TandaCopy copy;
    copy.tracks = {m_d};
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    mimeData.setData(TandaEditor::kTandaMimeType, TandaEditor::encodeTandas({copy}));
    enter(mimeData, upperHalf(0));
    move(mimeData, upperHalf(0));
    EXPECT_EQ(0, m_pView->dropLineRow());
    move(mimeData, lowerHalf(1));
    EXPECT_EQ(3, m_pView->dropLineRow()) << "after the tanda, where it lands";
    drop(mimeData, lowerHalf(1));
    EXPECT_EQ(-1, m_pView->dropLineRow());
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_d, m_c}), tracks());
}

TEST_F(DropTest, ATandaOfThisListShowsTheLineWhereItLands) {
    showPlaylist({m_a, m_b, m_c, m_d, m_a});
    const QUuid first = makeTanda({1, 2});
    makeTanda({3, 4});
    // Rows: header, a, b, header, c, d, a.
    ASSERT_EQ(7, m_pModel->rowCount());
    for (const QPoint& point :
            {upperHalf(0), upperHalf(1), lowerHalf(2), upperHalf(3)}) {
        EXPECT_EQ(-1, m_pView->tandaDropLineRow(point, first)) << "it stays";
    }
    EXPECT_EQ(6, m_pView->tandaDropLineRow(upperHalf(5), first));
    EXPECT_EQ(6, m_pView->tandaDropLineRow(upperHalf(6), first));
    EXPECT_EQ(7, m_pView->tandaDropLineRow(belowTheLastRow(), first));
}

TEST_F(DropTest, TracksThatStayInPlaceShowNoLineAndKeepTheirTanda) {
    showPlaylist({m_a, m_b, m_c, m_d});
    const QUuid tanda = makeTanda({1, 2});
    // Rows: header, a, b, c, d.
    EXPECT_TRUE(m_pView->staysInPlace({1}, 0)) << "above its own header";
    EXPECT_TRUE(m_pView->staysInPlace({1}, 1));
    EXPECT_TRUE(m_pView->staysInPlace({1}, 2));
    EXPECT_FALSE(m_pView->staysInPlace({1}, 3));
    EXPECT_FALSE(m_pView->staysInPlace({3}, 0));
    EXPECT_TRUE(m_pView->staysInPlace({4}, 5)) << "at the end";
    EXPECT_FALSE(m_pView->staysInPlace({1, 3}, 2)) << "the gap closes";

    // The end of the tanda and the track after it, dropped below themselves.
    EXPECT_TRUE(m_pView->staysInPlace({2, 3}, 4));
    static_cast<WTrackTableView*>(m_pView.get())->moveRows({2, 3}, 4);
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}), tracks());
    EXPECT_NE(nullptr, m_pEditor->tandaState()->spanById(tanda));
}

// Track numbers alone do not tell a new track from the same one beside it.
TEST_F(DropTest, ATrackAddedAboveATandaThatStartsWithItKeepsTheTanda) {
    showPlaylist({m_a, m_b, m_c, m_d});
    const QUuid tanda = makeTanda({1, 2, 3});
    QMimeData mimeData;
    setTrack(&mimeData, m_a);
    enter(mimeData, upperHalf(0));
    drop(mimeData, upperHalf(0));
    EXPECT_EQ(QVector<TrackId>({m_a, m_a, m_b, m_c, m_d}), tracks());
    const TandaSpan* pSpan = m_pEditor->tandaState()->spanById(tanda);
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(2, pSpan->anchorPosition);

    // All of its tracks: the new ones are not the tanda.
    ASSERT_EQ(3, m_pModel->addTracksWithTrackIds(m_pModel->index(1, 0), {m_a, m_b, m_c}, nullptr));
    pSpan = m_pEditor->tandaState()->spanById(tanda);
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(5, pSpan->anchorPosition);

    // Between its tracks: that still ends the tanda.
    const int secondTrack = m_pModel->rowCount() - 3;
    ASSERT_EQ(m_b, m_pModel->getTrackId(m_pModel->index(secondTrack, 0)));
    ASSERT_EQ(1, m_pModel->addTracksWithTrackIds(m_pModel->index(secondTrack, 0), {m_a}, nullptr));
    EXPECT_EQ(nullptr, m_pEditor->tandaState()->spanById(tanda));
}

TEST_F(DropTest, ACopyOfATandaAddedAboveItIsATandaToo) {
    showPlaylist({m_a, m_b, m_c});
    const QUuid tanda = makeTanda({1, 2});
    const TandaEditor::TandaCopy copy =
            TandaEditor::copyOf(*m_pEditor->tandaState()->spanById(tanda));
    QString error;
    const QVector<QUuid> added = m_pEditor->addTandas({copy}, 1, &error);
    ASSERT_EQ(1, added.size()) << error.toStdString();
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_a, m_b, m_c}), tracks());
    ASSERT_NE(nullptr, m_pEditor->tandaState()->spanById(tanda));
    EXPECT_EQ(3, m_pEditor->tandaState()->spanById(tanda)->anchorPosition);
    EXPECT_EQ(1, m_pEditor->tandaState()->spanById(added.first())->anchorPosition);
}

TEST_F(DropTest, ATrackAddedAboveATandaByOtherMeansKeepsTheTanda) {
    // As "Add to TangoQ (top)" does.
    showPlaylist({m_d, m_a, m_b});
    const QUuid tanda = makeTanda({2, 3});
    ASSERT_EQ(1, dao().insertTracksIntoPlaylist({m_a}, m_playlistId, 2));
    const TandaSpan* pSpan = m_pEditor->tandaState()->spanById(tanda);
    ASSERT_NE(nullptr, pSpan);
    EXPECT_EQ(3, pSpan->anchorPosition);
}

TEST_F(DropTest, TheDragIconStartsAtThePointer) {
    showPlaylist({m_a, m_b});
    // Takes ownership of the drags.
    QObject source;
    QList<QUrl> urls;
    for (const int files : {1, 2}) {
        auto* pMimeData = new QMimeData;
        urls.append(QUrl::fromLocalFile(QStringLiteral("/Music/%1.mp3").arg(files)));
        pMimeData->setUrls(urls);
        auto* pDrag = new QDrag(&source);
        pDrag->setMimeData(pMimeData);
        const QPoint usual = pDrag->hotSpot();
        DragAndDropHelper::setDragIcon(pDrag, m_pView.get());
        EXPECT_FALSE(pDrag->pixmap().isNull());
#ifdef Q_OS_MACOS
        // For several files Qt wants the place in the window instead.
        const QPoint expected = files > 1
                ? m_pView->window()->mapFromGlobal(QCursor::pos()) - usual
                : usual;
#else
        const QPoint expected = usual;
#endif
        EXPECT_EQ(expected, pDrag->hotSpot()) << files;
    }
}

TEST_F(DropTest, TheMainAndTheDockedQueueMoveTracksBetweenThem) {
    showPlaylist({m_a, m_b, m_c, m_d});
    makeTanda({1, 2});
    // Rows: header, a, b, c, d.
    TandaQueueModel dockedModel(m_pSource.get(), m_pEditor->tandaState());
    dockedModel.setEditor(m_pEditor.get());
    dockedModel.setPlaylistMode(true);
    WTandaQueueView docked(nullptr, config(), nullptr, 1.0);
    docked.setModel(&dockedModel);
    EXPECT_TRUE(m_pView->showsSameList(m_pView.get()));
    EXPECT_TRUE(m_pView->showsSameList(&docked));
    EXPECT_TRUE(docked.showsSameList(m_pView.get()));
    EXPECT_FALSE(m_pView->showsSameList(nullptr)) << "from another program";

    docked.selectRow(4);
    m_pView->selectRow(1);
    m_pView->moveSelectedTracksFrom(&docked, upperHalf(0));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c}), tracks()) << "moved, not added";
    EXPECT_EQ(1, m_pEditor->tandaState()->spans().size());
    EXPECT_TRUE(docked.selectionModel()->selectedRows().isEmpty());
    const QModelIndexList selected = m_pView->selectionModel()->selectedRows();
    ASSERT_EQ(1, selected.size());
    EXPECT_EQ(0, selected.first().row());

    // Another playlist is another list.
    PlaylistTableModel otherSource(nullptr, trackCollectionManager(), "playlist_other");
    TandaQueueModel otherModel(&otherSource, m_pEditor->tandaState());
    docked.setModel(&otherModel);
    EXPECT_FALSE(m_pView->showsSameList(&docked));
}

TEST_F(DropTest, TheListScrollsNearItsEdges) {
    showPlaylist({m_a, m_b, m_c});
    const int height = m_pView->viewport()->height();
    ASSERT_GT(height, 300);
    EXPECT_EQ(-1, m_pView->dragScrollDirection(QPoint(20, 0)));
    EXPECT_EQ(-1, m_pView->dragScrollDirection(QPoint(20, 40)));
    EXPECT_EQ(0, m_pView->dragScrollDirection(QPoint(20, height / 2)));
    // The same at the bottom.
    EXPECT_EQ(1, m_pView->dragScrollDirection(QPoint(20, height - 41)));
    EXPECT_EQ(1, m_pView->dragScrollDirection(QPoint(20, height - 1)));
    // A short list keeps room for a drop.
    m_pView->resize(600, 140);
    EXPECT_EQ(0, m_pView->dragScrollDirection(QPoint(20, m_pView->viewport()->height() / 2)));
}

TEST_F(DropTest, HoldingADragAtTheBottomScrolls) {
    QList<TrackId> trackIds;
    for (int copy = 0; copy < 20; ++copy) {
        trackIds << m_a << m_b << m_c;
    }
    showPlaylist(trackIds);
    m_pView->resize(600, 300);
    m_pView->show();
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    const QPoint bottom(20, m_pView->viewport()->height() - 2);
    enter(mimeData, bottom);
    move(mimeData, bottom);
    const int line = m_pView->dropLineRow();
    // The pointer does not move.
    EXPECT_TRUE(QTest::qWaitFor([&] { return m_pView->dropLineRow() > line + 2; }, 2000));
    drop(mimeData, bottom);
    const int value = m_pView->verticalScrollBar()->value();
    QTest::qWait(200);
    EXPECT_EQ(value, m_pView->verticalScrollBar()->value()) << "the drop ends it";
}

TEST_F(DropTest, ALockedPlaylistShowsNoLine) {
    showPlaylist({m_a, m_b});
    QMimeData mimeData;
    setTrack(&mimeData, m_d);
    enter(mimeData, upperHalf(1));
    move(mimeData, upperHalf(1));
    EXPECT_EQ(1, m_pView->dropLineRow());
    ASSERT_TRUE(dao().setPlaylistLocked(m_playlistId, true));
    move(mimeData, upperHalf(1));
    EXPECT_EQ(-1, m_pView->dropLineRow());
}

// Taking tracks out of a tanda. At its edges the order of the list stays the
// same, so the pointer decides whether a drop is inside or outside.
class DragOutTest : public DropTest {
  protected:
    // Rows: d, header, a, b, c, d.
    void SetUp() override {
        DropTest::SetUp();
        showPlaylist({m_d, m_a, m_b, m_c, m_d});
        m_tanda = makeTanda({2, 3, 4});
        ASSERT_EQ(6, m_pModel->rowCount());
    }

    void select(const QList<int>& rows) {
        m_pView->setCurrentIndex(m_pModel->index(rows.first(), 0));
        m_pView->clearSelection();
        for (const int row : rows) {
            m_pView->selectionModel()->select(m_pModel->index(row, 0),
                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }

    // As a drag of these rows within the list.
    void dragRows(const QList<int>& rows, const QPoint& point) {
        select(rows);
        m_pView->moveSelectedTracksFrom(m_pView.get(), point);
    }

    void press(Qt::Key key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::AltModifier);
        QApplication::sendEvent(m_pView.get(), &event);
    }

    bool isGrouped(const QUuid& id) const {
        return m_pEditor->tandaState()->spanById(id) != nullptr;
    }

    QList<TrackId> selectedTracks() const {
        QList<TrackId> trackIds;
        const QModelIndexList rows = m_pView->selectionModel()->selectedRows();
        for (const QModelIndex& index : rows) {
            trackIds.append(m_pModel->getTrackId(index));
        }
        return trackIds;
    }

    QUuid m_tanda;
};

TEST_F(DragOutTest, TheFirstTrackAboveTheHeaderLeaves) {
    dragRows({2}, upperHalf(1));
    EXPECT_FALSE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c, m_d}), tracks());
    EXPECT_EQ(QList<TrackId>({m_a}), selectedTracks());
}

TEST_F(DragOutTest, TheLowerHalfOfThePreviousRowIsOutside) {
    dragRows({2}, lowerHalf(0));
    EXPECT_FALSE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c, m_d}), tracks());
}

TEST_F(DragOutTest, TheLastTrackBelowTheTandaLeaves) {
    dragRows({4}, upperHalf(5));
    EXPECT_FALSE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c, m_d}), tracks());
    EXPECT_EQ(QList<TrackId>({m_c}), selectedTracks());
}

TEST_F(DragOutTest, TheEmptySpaceBelowTheListIsOutside) {
    showPlaylist({m_a, m_b});
    const QUuid tanda = makeTanda({1, 2});
    dragRows({2}, belowTheLastRow());
    EXPECT_FALSE(isGrouped(tanda));
    EXPECT_EQ(QVector<TrackId>({m_a, m_b}), tracks());
}

TEST_F(DragOutTest, AnyTrackLeavesAtTheEdges) {
    dragRows({3}, upperHalf(1));
    EXPECT_FALSE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_b, m_a, m_c, m_d}), tracks());
    EXPECT_EQ(QList<TrackId>({m_b}), selectedTracks());

    const QUuid again = makeTanda({2, 3, 4});
    dragRows({2, 3}, upperHalf(5));
    EXPECT_FALSE(isGrouped(again));
    EXPECT_EQ(QVector<TrackId>({m_d, m_c, m_b, m_a, m_d}), tracks());
    EXPECT_EQ(QList<TrackId>({m_b, m_a}), selectedTracks());
}

TEST_F(DragOutTest, TracksStayInsideWithinTheTanda) {
    dragRows({4}, lowerHalf(1));
    EXPECT_TRUE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_c, m_a, m_b, m_d}), tracks());
    dragRows({2}, lowerHalf(4));
    EXPECT_TRUE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c, m_d}), tracks());
}

TEST_F(DragOutTest, ADropOnItsOwnRowDoesNothing) {
    for (const int row : {2, 3, 4}) {
        dragRows({row}, upperHalf(row));
        dragRows({row}, lowerHalf(row));
    }
    EXPECT_TRUE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c, m_d}), tracks());
}

TEST_F(DragOutTest, ThePointerDecidesWhatIsInside) {
    const QList<int> first{2};
    EXPECT_FALSE(m_pView->dropStaysInTanda(first, lowerHalf(0)));
    EXPECT_FALSE(m_pView->dropStaysInTanda(first, upperHalf(1)));
    EXPECT_TRUE(m_pView->dropStaysInTanda(first, lowerHalf(1)));
    EXPECT_TRUE(m_pView->dropStaysInTanda(first, upperHalf(3)));
    EXPECT_TRUE(m_pView->dropStaysInTanda(first, lowerHalf(4)));
    EXPECT_FALSE(m_pView->dropStaysInTanda(first, upperHalf(5)));
    EXPECT_FALSE(m_pView->dropStaysInTanda(first, belowTheLastRow()));
    EXPECT_FALSE(m_pView->dropStaysInTanda({5}, upperHalf(3))) << "not in a tanda";
    EXPECT_FALSE(m_pView->dropStaysInTanda({2, 5}, upperHalf(3)));
    // A drop that changes nothing has no line.
    EXPECT_FALSE(m_pView->dropChanges(first, lowerHalf(1)));
    EXPECT_TRUE(m_pView->dropChanges(first, upperHalf(1)));
    EXPECT_FALSE(m_pView->dropChanges({4}, lowerHalf(4)));
    EXPECT_TRUE(m_pView->dropChanges({4}, upperHalf(5)));
}

TEST_F(DragOutTest, TheLineForAnotherTrackIsAboveTheHeader) {
    // It lands there, not between the header and the first track.
    QMimeData mimeData;
    setTrack(&mimeData, m_b);
    enter(mimeData, lowerHalf(1));
    move(mimeData, lowerHalf(1));
    EXPECT_EQ(1, m_pView->dropLineRow());
    move(mimeData, lowerHalf(2));
    EXPECT_EQ(3, m_pView->dropLineRow());
    move(mimeData, lowerHalf(1));
    drop(mimeData, lowerHalf(1));
    EXPECT_EQ(QVector<TrackId>({m_d, m_b, m_a, m_b, m_c, m_d}), tracks());
    EXPECT_TRUE(isGrouped(m_tanda));
}

TEST_F(DragOutTest, OtherTandasStay) {
    showPlaylist({m_a, m_b, m_c, m_d});
    const QUuid first = makeTanda({1, 2});
    const QUuid second = makeTanda({3, 4});
    // Rows: header, a, b, header, c, d.
    dragRows({2}, upperHalf(3));
    EXPECT_FALSE(isGrouped(first));
    EXPECT_TRUE(isGrouped(second));
    // Rows: a, b, header, c, d. Not a track of the tanda.
    dragRows({1}, upperHalf(2));
    EXPECT_TRUE(isGrouped(second));
    EXPECT_EQ(QVector<TrackId>({m_a, m_b, m_c, m_d}), tracks());
}

TEST_F(DragOutTest, ATandaOfOneTrackGoes) {
    showPlaylist({m_a, m_b});
    const QUuid tanda = makeTanda({1});
    dragRows({1}, upperHalf(0));
    EXPECT_FALSE(isGrouped(tanda));
    EXPECT_EQ(QVector<TrackId>({m_a, m_b}), tracks());
}

TEST_F(DragOutTest, TheKeyboardTakesATrackOutAtTheTop) {
    select({3});
    press(Qt::Key_Up);
    EXPECT_TRUE(isGrouped(m_tanda)) << "within the tanda";
    EXPECT_EQ(QVector<TrackId>({m_d, m_b, m_a, m_c, m_d}), tracks());
    select({2});
    press(Qt::Key_Up);
    EXPECT_FALSE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_b, m_a, m_c, m_d}), tracks());
    EXPECT_EQ(QList<TrackId>({m_b}), selectedTracks());
    // The next press moves it on.
    press(Qt::Key_Up);
    EXPECT_EQ(QVector<TrackId>({m_b, m_d, m_a, m_c, m_d}), tracks());
}

TEST_F(DragOutTest, TheKeyboardTakesATrackOutAtTheBottom) {
    select({4});
    press(Qt::Key_Down);
    EXPECT_FALSE(isGrouped(m_tanda));
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_c, m_d}), tracks()) << "as at the top";
    EXPECT_EQ(QList<TrackId>({m_c}), selectedTracks());
    press(Qt::Key_Down);
    EXPECT_EQ(QVector<TrackId>({m_d, m_a, m_b, m_d, m_c}), tracks());

    // Also when nothing follows.
    showPlaylist({m_a, m_b});
    const QUuid tanda = makeTanda({1, 2});
    select({2});
    press(Qt::Key_Down);
    EXPECT_FALSE(isGrouped(tanda));
    EXPECT_EQ(QVector<TrackId>({m_a, m_b}), tracks());
}

TEST_F(DragOutTest, NothingLeavesInALockedPlaylist) {
    ASSERT_TRUE(dao().setPlaylistLocked(m_playlistId, true));
    select({2});
    press(Qt::Key_Up);
    EXPECT_TRUE(isGrouped(m_tanda));
}
