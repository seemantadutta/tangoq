#include "library/browse/browsefeature.h"

#include <gtest/gtest.h>

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>

#include "test/mixxxtest.h"
#include "util/desktophelper.h"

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

/// Receives the folders that would open in Finder or Explorer.
class OpenFolderTest : public QObject, public testing::Test {
    Q_OBJECT
  public slots:
    void open(const QUrl& url) {
        m_opened.append(url);
    }

  protected:
    void SetUp() override {
        ASSERT_TRUE(m_dir.isValid());
        QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "open");
    }
    void TearDown() override {
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
    }

    /// A new folder. Paths in the folder tree end with a slash.
    QString makeFolder(const QString& name) {
        EXPECT_TRUE(QDir(m_dir.path()).mkpath(name));
        return m_dir.filePath(name) + QLatin1Char('/');
    }

    QTemporaryDir m_dir;
    QList<QUrl> m_opened;
};

TEST_F(OpenFolderTest, OpensTheFolderItselfNotItsParent) {
    const QString folder = makeFolder(QStringLiteral("Di Sarli/1940 #1 & 50% ñandú"));
    EXPECT_TRUE(mixxx::DesktopHelper::openFolder(folder));
    ASSERT_EQ(1, m_opened.size());
    EXPECT_EQ(QDir(folder), QDir(m_opened.first().toLocalFile()));
}

TEST_F(OpenFolderTest, AMissingFolderOpensNothing) {
    // For example a Quick Link to a disk that is not connected.
    EXPECT_FALSE(mixxx::DesktopHelper::openFolder(m_dir.filePath(QStringLiteral("gone/"))));
    EXPECT_FALSE(mixxx::DesktopHelper::openFolder(QString()));
    EXPECT_TRUE(m_opened.isEmpty());
}

TEST_F(OpenFolderTest, AnAppIsNotOpenedAsAFolder) {
    EXPECT_TRUE(mixxx::DesktopHelper::isPlainFolder(makeFolder(QStringLiteral("Music"))));
#ifdef Q_OS_MACOS
    EXPECT_FALSE(mixxx::DesktopHelper::isPlainFolder(makeFolder(QStringLiteral("Player.app"))));
#endif
}

#include "browsefeature_test.moc"
