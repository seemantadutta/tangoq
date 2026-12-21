#pragma once

#include <QModelIndex>
#include <QObject>
#include <QUrl>
#include <QVariant>

#include "library/autodj/tandaeditor.h"
#include "library/trackset/baseplaylistfeature.h"
#include "preferences/usersettings.h"

class PlaylistTandaEditor;
class TandaQueueModel;
class TreeItem;
class QPoint;

class PlaylistFeature : public BasePlaylistFeature {
    Q_OBJECT

  public:
    PlaylistFeature(
            Library* pLibrary,
            UserSettingsPointer pConfig);
    ~PlaylistFeature() override = default;

    QVariant title() override;

    bool dropTandasOnChild(const QModelIndex& index, const QByteArray& encodedTandas) override;
    bool dropAcceptChild(const QModelIndex& index,
            const QList<QUrl>& urls,
            QObject* pSource) override;
    bool dragMoveAcceptChild(const QModelIndex& index, const QUrl& url) override;

  public slots:
    void onRightClick(const QPoint& globalPos) override;
    void onRightClickChild(const QPoint& globalPos, const QModelIndex& index) override;

    /// TangoQ: adds the tandas at the bottom of a playlist, as tandas.
    QVector<QUuid> addTandasToPlaylist(int playlistId,
            const QVector<TandaEditor::TandaCopy>& tandas,
            QString* pError = nullptr);

  private slots:
    void slotPlaylistTableChanged(int playlistId) override;
    void slotPlaylistContentOrLockChanged(const QSet<int>& playlistIds) override;
    void slotPlaylistTableRenamed(int playlistId, const QString& newName) override;
    void slotShufflePlaylist();

  protected:
    QAbstractItemModel* trackModelForPlaylist(int playlistId) override;
    void decorateChild(TreeItem* pChild, int playlistId) override;
    QList<IdAndLabel> createPlaylistLabels();
    QModelIndex constructChildModel(int selectedId);

  private:
    QString getRootViewHtml() const override;

    QAction* m_pShufflePlaylistAction;
    // TangoQ: the shown playlist's tandas, and the model that shows them.
    PlaylistTandaEditor* m_pTandaEditor;
    TandaQueueModel* m_pTandaModel;
};
