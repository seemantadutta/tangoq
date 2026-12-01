#pragma once

#include <QString>

/// Keeps TangoQ Dev apart from the released TangoQ.
///
/// Every build is TangoQ Dev unless it was configured with
/// TANGOQ_RELEASE_BUILD, which only the GitHub build of a version tag does.
/// Dev has its own name and settings folder, and never opens the settings
/// folder of the release. The helpers take what they decide on as arguments,
/// so that a test in either kind of build covers both.
namespace mixxx {
namespace appidentity {

/// Whether this build is the released TangoQ.
bool isReleaseBuild();

/// The name of this build: "TangoQ" or "TangoQ Dev". Qt derives the settings
/// folder on Windows from it.
QString applicationName();

/// The folder in which the released TangoQ keeps its settings and library on
/// this platform, whichever kind of build this is. Computes a path only.
QString releaseSettingsPath();

/// Whether both paths are the same folder, or path is inside the other one.
/// Follows symbolic links.
bool isSameOrInside(const QString& path, const QString& folder);

/// Whether a build may use this settings folder. TangoQ Dev may use any folder
/// but the one of the release.
bool maySettingsPathBeUsed(bool releaseBuild,
        const QString& settingsPath,
        const QString& releaseSettingsPath);

/// Whether a build offers to import the library of Mixxx at its first start.
/// TangoQ Dev always starts with an empty library.
bool offersMixxxImport(bool releaseBuild);

/// Replaces the TangoQ logos in a stylesheet with those that have the DEV
/// sticker, unless this is the release.
QString styleWithLogos(const QString& styleSheet, bool releaseBuild);

/// The prefix of the names under which passwords are saved in the system's
/// keychain.
QString keychainPrefix(bool releaseBuild);

} // namespace appidentity
} // namespace mixxx
