#include "util/appidentity.h"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "config.h"
#include "defs_urls.h"
#include "test/mixxxtest.h"
#include "util/cmdlineargs.h"
#ifdef Q_OS_MACOS
#include "util/sandbox.h"
#endif
#include "util/versionstore.h"

using namespace mixxx;

namespace {

TEST(AppIdentityTest, NameFollowsTheBuild) {
    EXPECT_QSTRING_EQ(appidentity::isReleaseBuild() ? QStringLiteral("TangoQ")
                                                    : QStringLiteral("TangoQ Dev"),
            appidentity::applicationName());
    EXPECT_QSTRING_EQ(appidentity::applicationName(), VersionStore::applicationName());
}

TEST(AppIdentityTest, ReleaseFolderDoesNotDependOnTheBuild) {
#if defined(Q_OS_MACOS)
    EXPECT_TRUE(appidentity::releaseSettingsPath().endsWith(
            QStringLiteral("/Library/Containers/io.github.seemantadutta.tangoq/Data/"
                           "Library/Application Support/TangoQ")));
#elif defined(Q_OS_LINUX)
    EXPECT_QSTRING_EQ(QDir::home().filePath(QStringLiteral(".tangoq")),
            QDir::cleanPath(appidentity::releaseSettingsPath()));
#elif defined(Q_OS_WIN)
    EXPECT_TRUE(appidentity::releaseSettingsPath().endsWith(QStringLiteral("/TangoQ")));
#endif
}

// The default settings folder is the release's in a release build, and another
// one in TangoQ Dev.
TEST(AppIdentityTest, DefaultSettingsFolderFollowsTheBuild) {
#if defined(Q_OS_MACOS)
    const QString defaultPath = Sandbox::settingsPath();
#elif defined(MIXXX_SETTINGS_PATH)
    const QString defaultPath = QDir::home().filePath(QStringLiteral(MIXXX_SETTINGS_PATH));
#else
    const QString oldName = QCoreApplication::applicationName();
    QCoreApplication::setApplicationName(VersionStore::applicationName());
    const QString defaultPath =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QCoreApplication::setApplicationName(oldName);
#endif
    ASSERT_FALSE(defaultPath.isEmpty());
    EXPECT_EQ(appidentity::isReleaseBuild(),
            appidentity::isSameOrInside(defaultPath, appidentity::releaseSettingsPath()));
    EXPECT_TRUE(appidentity::maySettingsPathBeUsed(appidentity::isReleaseBuild(),
            defaultPath,
            appidentity::releaseSettingsPath()));
}

TEST(AppIdentityTest, DevMayNotUseTheReleaseFolder) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString release = dir.filePath(QStringLiteral("TangoQ"));
    ASSERT_TRUE(QDir().mkpath(release));

    EXPECT_TRUE(appidentity::maySettingsPathBeUsed(true, release, release));

    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, release, release));
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, release + "/", release));
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, release + "/../TangoQ", release));
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, release + "/sub/new", release));
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(
            false, dir.filePath(QStringLiteral("tangoq")), release));
#endif

    EXPECT_TRUE(appidentity::maySettingsPathBeUsed(
            false, dir.filePath(QStringLiteral("TangoQ Dev")), release));
    EXPECT_TRUE(appidentity::maySettingsPathBeUsed(
            false, dir.filePath(QStringLiteral("TangoQ-test")), release));
}

// The release may not have been started on this computer yet.
TEST(AppIdentityTest, DevMayNotUseAReleaseFolderThatDoesNotExistYet) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString release = dir.filePath(QStringLiteral("a/TangoQ"));
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, release, release));
    EXPECT_TRUE(appidentity::maySettingsPathBeUsed(
            false, dir.filePath(QStringLiteral("a/TangoQ Dev")), release));
}

#ifndef Q_OS_WIN
TEST(AppIdentityTest, DevMayNotReachTheReleaseFolderThroughALink) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString release = dir.filePath(QStringLiteral("TangoQ"));
    ASSERT_TRUE(QDir().mkpath(release));
    const QString link = dir.filePath(QStringLiteral("link"));
    ASSERT_TRUE(QFile::link(release, link));
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, link, release));
    EXPECT_FALSE(appidentity::maySettingsPathBeUsed(false, link + "/new", release));
}
#endif

TEST(AppIdentityTest, OnlyTheReleaseOffersTheMixxxImport) {
    EXPECT_TRUE(appidentity::offersMixxxImport(true));
    EXPECT_FALSE(appidentity::offersMixxxImport(false));
}

TEST(AppIdentityTest, DevShowsItsOwnLogos) {
    const QString style = QStringLiteral(
            "image: url(skins:TangoQ/palemoon/style/tangoq_logo.svg); "
            "image: url(skins:TangoQ/classic/style/tangoq_logo_small_macos.svg); "
            "image: url(skins:TangoQ/palemoon/style/progressbar.svg);");
    EXPECT_QSTRING_EQ(style, appidentity::styleWithLogos(style, true));

    const QString devStyle = appidentity::styleWithLogos(style, false);
    EXPECT_QSTRING_EQ(
            QStringLiteral("image: url(skins:TangoQ/palemoon/style/tangoq_logo_dev.svg); "
                           "image: url(skins:TangoQ/classic/style/"
                           "tangoq_logo_small_macos_dev.svg); "
                           "image: url(skins:TangoQ/palemoon/style/progressbar.svg);"),
            devStyle);
    // A style can pass through more than once.
    EXPECT_QSTRING_EQ(devStyle, appidentity::styleWithLogos(devStyle, false));
}

class AppIdentityResourceTest : public MixxxTest {};

// A missing image leaves the logo empty without an error.
TEST_F(AppIdentityResourceTest, EveryLogoHasADevVariant) {
    int logos = 0;
    QDirIterator it(QDir(config()->getResourcePath()).filePath(QStringLiteral("skins/TangoQ")),
            {QStringLiteral("tangoq_logo*.svg")},
            QDir::Files,
            QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString logo = it.next();
        if (logo.endsWith(QStringLiteral("_dev.svg"))) {
            continue;
        }
        ++logos;
        EXPECT_TRUE(QFile::exists(appidentity::styleWithLogos(logo, false))) << logo.toStdString();
    }
    EXPECT_EQ(7, logos);
}

TEST_F(AppIdentityResourceTest, IconsAndLogosOfTheBuildExist) {
    for (const char* path : {MIXXX_ICON_PATH,
                 TANGOQ_TOOLBAR_LOGO_PATH,
                 TANGOQ_TOOLBAR_LOGO_DARK_PATH,
                 TANGOQ_TOOLBAR_LOGO_MACOS_PATH}) {
        EXPECT_TRUE(QFile::exists(QString::fromLatin1(path))) << path;
        EXPECT_EQ(!appidentity::isReleaseBuild(),
                QString::fromLatin1(path).endsWith(QStringLiteral("_dev.svg")))
                << path;
    }
}

TEST(AppIdentityTest, DevKeepsItsPasswordsApart) {
    EXPECT_QSTRING_EQ(QStringLiteral("Mixxx - "), appidentity::keychainPrefix(true));
    EXPECT_QSTRING_EQ(QStringLiteral("TangoQ Dev - "), appidentity::keychainPrefix(false));
}

} // namespace
