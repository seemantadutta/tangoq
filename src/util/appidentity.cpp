#include "util/appidentity.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

#include "config.h"

namespace {

/// Resolves symbolic links, also if the last parts of the path do not exist.
QString resolvedPath(const QString& path) {
    QString existing = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    QString missing;
    while (!QFileInfo::exists(existing)) {
        const QFileInfo info(existing);
        const QString parent = info.path();
        if (parent == existing) {
            return QDir::cleanPath(existing + missing);
        }
        missing = QChar('/') + info.fileName() + missing;
        existing = parent;
    }
    return QDir::cleanPath(QFileInfo(existing).canonicalFilePath() + missing);
}

} // namespace

namespace mixxx {
namespace appidentity {

bool isReleaseBuild() {
    return TANGOQ_RELEASE_BUILD != 0;
}

QString applicationName() {
    return QStringLiteral(TANGOQ_APP_NAME);
}

QString releaseSettingsPath() {
#if defined(Q_OS_MACOS) && defined(MACOS_RELEASE_SETTINGS_CONTAINER_ID)
    // Not QDir::homePath(), which is inside the container in a sandboxed build.
    const QString user = QString::fromLocal8Bit(qgetenv("USER"));
    const QString home = user.isEmpty() ? QDir::homePath() : QStringLiteral("/Users/") + user;
    return QDir(home).filePath(
            QStringLiteral("Library/Containers/" MACOS_RELEASE_SETTINGS_CONTAINER_ID
                           "/Data/Library/Application Support/" MACOS_RELEASE_SETTINGS_DIR_NAME));
#elif defined(MIXXX_RELEASE_SETTINGS_PATH)
    return QDir::home().filePath(QStringLiteral(MIXXX_RELEASE_SETTINGS_PATH));
#else
    // AppLocalDataLocation is this folder plus the application name.
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
            .filePath(QStringLiteral("TangoQ"));
#endif
}

bool isSameOrInside(const QString& path, const QString& folder) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    constexpr Qt::CaseSensitivity kCaseSensitivity = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity kCaseSensitivity = Qt::CaseSensitive;
#endif
    const QString resolved = resolvedPath(path);
    const QString resolvedFolder = resolvedPath(folder);
    return resolved.compare(resolvedFolder, kCaseSensitivity) == 0 ||
            resolved.startsWith(resolvedFolder + QChar('/'), kCaseSensitivity);
}

bool maySettingsPathBeUsed(bool releaseBuild,
        const QString& settingsPath,
        const QString& releaseSettingsPath) {
    return releaseBuild || !isSameOrInside(settingsPath, releaseSettingsPath);
}

bool offersMixxxImport(bool releaseBuild) {
    return releaseBuild;
}

QString styleWithLogos(const QString& styleSheet, bool releaseBuild) {
    if (releaseBuild) {
        return styleSheet;
    }
    static const QRegularExpression kLogo(
            QStringLiteral("/(tangoq_logo(?:_[a-z]+)*?)(?:_dev)?\\.svg"));
    QString result = styleSheet;
    return result.replace(kLogo, QStringLiteral("/\\1_dev.svg"));
}

QString keychainPrefix(bool releaseBuild) {
    return releaseBuild ? QStringLiteral("Mixxx - ") : QStringLiteral("TangoQ Dev - ");
}

} // namespace appidentity
} // namespace mixxx
