#pragma once

#include <QUrl>
#include <QtGlobal>

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
QT_FORWARD_DECLARE_CLASS(QStringList);
#endif

namespace mixxx {

class DesktopHelper {
public:
   static void openInFileBrowser(const QStringList& paths);

   static bool openUrl(const QUrl& url);

   /// Opens the folder itself in Finder, Explorer or the file manager, unlike
   /// openInFileBrowser(), which selects it in its parent folder. Returns
   /// false if the folder does not exist or cannot be opened.
   static bool openFolder(const QString& path);

   /// Whether opening this path shows a folder. On macOS an app is a folder,
   /// too, but opening it would start the app.
   static bool isPlainFolder(const QString& path);
};

} // namespace mixxx
