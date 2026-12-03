#include "library/browse/browsefeature.h"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "test/mixxxtest.h"

// The Computer view shows playlist files as leaves in its folder tree, so
// they can be imported as playlists. The track list beside it stays tracks
// only.

namespace {

void touch(const QDir& dir, const QString& name) {
    QFile file(dir.filePath(name));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
}

class BrowseFeaturePlaylistFilesTest : public MixxxTest {};

TEST_F(BrowseFeaturePlaylistFilesTest, ListsOnlyPlaylistFilesByName) {
    QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const QDir dir(temp.path());
    touch(dir, QStringLiteral("b night.m3u8"));
    touch(dir, QStringLiteral("A night.M3U"));
    touch(dir, QStringLiteral("c.pls"));
    touch(dir, QStringLiteral("track.mp3"));
    touch(dir, QStringLiteral("notes.txt"));
    touch(dir, QStringLiteral("library.csv"));
    ASSERT_TRUE(dir.mkdir(QStringLiteral("sub.m3u")));

    const QFileInfoList files = BrowseFeature::playlistFilesIn(temp.path() + QStringLiteral("/"));
    QStringList names;
    for (const QFileInfo& file : files) {
        names.append(file.fileName());
    }
    EXPECT_EQ(QStringList({QStringLiteral("A night.M3U"),
                      QStringLiteral("b night.m3u8"),
                      QStringLiteral("c.pls")}),
            names);
}

TEST_F(BrowseFeaturePlaylistFilesTest, TellsAPlaylistNodeFromAFolder) {
    EXPECT_TRUE(BrowseFeature::isPlaylistFileNode(QStringLiteral("/music/night.m3u")));
    EXPECT_TRUE(BrowseFeature::isPlaylistFileNode(QStringLiteral("/music/night.PLS")));
    // Folders end with a slash, even one named like a playlist.
    EXPECT_FALSE(BrowseFeature::isPlaylistFileNode(QStringLiteral("/music/odd.m3u/")));
    EXPECT_FALSE(BrowseFeature::isPlaylistFileNode(QStringLiteral("/music/")));
    EXPECT_FALSE(BrowseFeature::isPlaylistFileNode(QStringLiteral("/music/track.mp3")));
}

} // namespace
