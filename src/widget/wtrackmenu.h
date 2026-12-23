#pragma once

#include <QMenu>
#include <QModelIndex>
#include <QPointer>
#include <functional>
#include <memory>

#include "analyzer/analyzertrack.h"
#include "control/pollingcontrolproxy.h"
#include "library/coverart.h"
#include "library/dao/playlistdao.h"
#include "library/trackprocessing.h"
#include "preferences/usersettings.h"
#include "track/beats.h"
#include "track/trackref.h"
#include "util/color/rgbcolor.h"
#include "util/parented_ptr.h"

class DlgTagFetcher;
class DlgTrackInfo;
class DlgTrackInfoMulti;
//class DlgDeleteFilesConfirmation;
class ExternalTrackCollection;
class Library;
class TrackModel;
class WColorPickerAction;
class WCoverArtMenu;
class WFindOnWebMenu;
class WSearchRelatedTracksMenu;
class WStarRatingAction;

/// A context menu for track(s).
/// Can be used with individual track type widgets based on TrackPointer
/// or list/table type track widgets based on QModelIndexList and TrackModel.
/// Desired menu features can be selected by passing Feature enum flags
/// in constructor.
class WTrackMenu : public QMenu {
    Q_OBJECT
  public:
    enum Feature {
        AutoDJ = 1 << 0,
        // The loadTrackToPlayer signal emitted from this class must be handled to make LoadTo work.
        LoadTo = 1 << 1,
        Playlist = 1 << 2,
        Crate = 1 << 3,
        Remove = 1 << 4,
        Metadata = 1 << 5,
        Reset = 1 << 6,
        BPM = 1 << 7,
        Color = 1 << 8,
        HideUnhidePurge = 1 << 9,
        RemoveFromDisk = 1 << 10,
        FileBrowser = 1 << 11,
        Properties = 1 << 12,
        SearchRelated = 1 << 13,
        UpdateReplayGainFromPregain = 1 << 14,
        SelectInLibrary = 1 << 15,
        Analyze = 1 << 16,
        FindOnWeb = 1 << 17,
        TrackModelFeatures = Remove | HideUnhidePurge,
        All = AutoDJ | LoadTo | Playlist | Crate | Remove | Metadata | Reset | Analyze |
                BPM | Color | HideUnhidePurge | RemoveFromDisk | FileBrowser |
                Properties | SearchRelated | UpdateReplayGainFromPregain | SelectInLibrary |
                FindOnWeb
    };
    Q_DECLARE_FLAGS(Features, Feature)

    // Make all deck track widgets provide the same features.
    // Used by WTrackProperty, WTrackText & WTrackWidgetGroup.
    static constexpr WTrackMenu::Features kDeckTrackMenuFeatures{
            WTrackMenu::Feature::SearchRelated |
            WTrackMenu::Feature::Playlist |
            WTrackMenu::Feature::Crate |
            WTrackMenu::Feature::Metadata |
            WTrackMenu::Feature::Reset |
            WTrackMenu::Feature::Analyze |
            WTrackMenu::Feature::BPM |
            WTrackMenu::Feature::Color |
            WTrackMenu::Feature::RemoveFromDisk |
            WTrackMenu::Feature::FileBrowser |
            WTrackMenu::Feature::Properties |
            WTrackMenu::Feature::UpdateReplayGainFromPregain |
            WTrackMenu::Feature::FindOnWeb |
            WTrackMenu::Feature::SelectInLibrary};

    static int visibleDeckCount(int configuredDecks);

    WTrackMenu(QWidget* parent,
            UserSettingsPointer pConfig,
            Library* pLibrary,
            Features flags = Feature::All,
            TrackModel* trackModel = nullptr);
    ~WTrackMenu() override;

    void loadTrackModelIndex(
            const QModelIndex& trackIndex) {
        loadTrackModelIndices(QModelIndexList{trackIndex});
    }
    void loadTrackModelIndices(
            const QModelIndexList& trackIndexList);
    /// The "Add to Playlist" submenu for the loaded tracks, or null when this
    /// menu has none. The tanda header's own menu shows it too.
    QMenu* playlistMenu() const {
        return m_pPlaylistMenu.get();
    }
    /// While set, choosing a playlist (or creating one) in that submenu calls
    /// this with its id instead of adding the loaded tracks. A tanda header
    /// menu uses it to add whole tandas. Pass an empty function to clear it.
    void setPlaylistSender(std::function<void(int)> sender) {
        m_playlistSender = std::move(sender);
    }

    void loadTrack(
            const TrackPointer& pTrack, const QString& deckGroup);
    /// Set the track property string which can be used to tell DlgTrackInfo/~Multi
    /// to focus a specific metadata editor widget
    void setTrackPropertyName(const QString& property = QString()) {
        m_trackProperty = property;
    }
    void setCortinaToggleAllowed(bool allowed);

    // WARNING: This function hides non-virtual QMenu::popup().
    // This has been done on purpose to ensure menu doesn't popup without loaded track(s).
    void popup(const QPoint& pos, QAction* at = nullptr);
    void slotShowDlgTrackInfo();
    // Library management
    void slotRemoveFromDisk();
    const QString getDeckGroup() const;

  signals:
    void loadTrackToPlayer(TrackPointer pTrack, const QString& group, bool play = false);
    void trackMenuVisible(bool visible);
    void saveCurrentViewState();
    void restoreCurrentViewStateOrIndex();

  private slots:
    // File
    void slotOpenInFileBrowser();
    void slotSelectInLibrary();

    // Track rating
    void slotSetRating(int rating);

    // Row color
    void slotColorPicked(const mixxx::RgbColor::optional_t& color);

    // Reset
    void slotClearBeats();
    void slotClearPlayCount();
    void slotClearRating();
    void slotClearComment();
    void slotResetMainCue();
    void slotClearHotCues();
    void slotResetIntroCue();
    void slotStartAtBeginning();
    void slotResetOutroCue();
    void slotClearLoops();
    void slotClearKey();
    void slotClearReplayGain();
    void slotClearWaveform();
    void slotClearAllMetadata();

    // Analysis
    void slotAnalyze();
    void slotReanalyze();
    void slotReanalyzeWithFixedTempo();
    void slotReanalyzeWithVariableTempo();

    // BPM
    void slotLockBpm();
    void slotUnlockBpm();
    void slotScaleBpm(mixxx::Beats::BpmScale scale);
    void slotUndoBeatsChange();

    // Info and metadata
    void slotUpdateReplayGainFromPregain();
    void slotShowDlgTagFetcher();
    void slotImportMetadataFromFileTags();
    void slotExportMetadataIntoFileTags();
    void slotUpdateExternalTrackCollection(ExternalTrackCollection* externalTrackCollection);

    // Playlist and crate
    void slotPopulatePlaylistMenu();
    void slotPopulateCrateMenu();
    void addSelectionToNewCrate();

    // Auto DJ
    void slotAddToAutoDJBottom();
    void slotAddToAutoDJTop();
    void slotAddToAutoDJReplace();
    void slotAddToAutoDJCortina();
    void slotToggleCortina();
    void slotTogglePerformance();
    void slotTogglePauseAfter();
    void slotSetDisplayName();
    void slotSetStartPoint();
    void slotSetStartPointHere();
    void slotResetAutoDJQueueState();

    // Cover
    void slotCoverInfoSelected(CoverInfoRelative coverInfo);
    void slotReloadCoverArt();

    // Library management
    void slotRemove();
    void slotHide();
    void slotUnhide();
    void slotPurge();

  private:
    void closeEvent(QCloseEvent* event) override;
    // This getter verifies that m_pTrackModel is set when
    // invoked.
    const QModelIndexList& getTrackIndices() const;

    TrackIdList getTrackIds() const;
    /// To show the menu: without adding external tracks to the library. Those
    /// that are not in the library are left out.
    TrackIdList findTrackIds() const;
    TrackPointer findFirstTrackPointer() const;
    /// To put the tracks somewhere. Tells the DJ if some files are missing.
    TrackIdList getTrackIdsToAdd();
    void showTracksNotFound(int count);
    QList<TrackRef> getTrackRefs() const;

    TrackPointer getFirstTrackPointer() const;
    TrackPointerList getTrackPointers() const;

    std::unique_ptr<mixxx::TrackPointerIterator> newTrackPointerIterator() const;

    /// WARNING: The provided pTrackPointerOperation must ensure NOT
    /// TO MODIFY the underlying m_pTrackModel during the iteration!!!
    /// This might happen not only directly but also indirectly by
    /// handling signals, e.g. TrackDAO::enforceModelUpdate().
    int applyTrackPointerOperation(
            const QString& progressLabelText,
            const mixxx::TrackPointerOperation* pTrackPointerOperation,
            mixxx::ModalTrackBatchOperationProcessor::Mode operationMode =
                    mixxx::ModalTrackBatchOperationProcessor::Mode::Apply) const;

    bool isEmpty() const {
        return getTrackCount() == 0;
    }
    int getTrackCount() const;

    void createMenus();
    void createActions();
    void setupActions();
    void updateMenus();

    bool featureIsEnabled(Feature flag) const;
    // True when this menu is operating on the Auto DJ queue list (the only model
    // that shows cortina marks). Scopes the cortina toggle to that list.
    bool isCortinaList() const;
    /// A playlist shown with its tandas. Tracks can be set as cortinas there,
    /// but not as performances: those come on the day (decided 2026-12-05).
    bool isPlaylistTandaList() const;
    bool isLibraryCortinaList() const;
    /// True if there is a selection and all its tracks are cortinas.
    bool selectionIsAllCortinas() const;
    bool selectionContainsPlayingTrack() const;
    // Group of the preview deck currently holding the selected track, empty if
    // none is. "Set start here" needs a playhead, and an unloaded track has none.
    QString previewDeckGroupForSelectedTrack() const;
    // Writes the start point of the selected track, in seconds from 0:00. This
    // is the stock intro cue, so it persists exactly like one set on a deck.
    void applyStartPointSeconds(double seconds);

    void addSelectionToPlaylist(int iPlaylistId);
    void updateSelectionCrates(QWidget* pWidget);

    void addToAutoDJ(PlaylistDAO::AutoDJSendLoc loc);
    void addToAnalysis(AnalyzerTrack::Options options = AnalyzerTrack::Options());

    void clearBeats();
    void lockBpm(bool lock);

    void loadSelectionToGroup(const QString& group, bool play = false);
    void clearTrackSelection();

    std::pair<bool, bool> getTrackBpmLockStates() const;
    bool canUndoBeatsChange() const;

    /// Get the common rating of all selected tracks.
    /// Return 0 if ratings differ.
    int getCommonTrackRating() const;

    /// Get the common track color of all tracks this menu is shown for, or
    /// return `nullopt` if there is no common color. Tracks may have no color
    /// assigned to them. In that case the inner optional is set to `nullopt`.
    std::optional<std::optional<mixxx::RgbColor>> getCommonTrackColor() const;
    CoverInfo getCoverInfoOfLastTrack() const;

    TrackModel* const m_pTrackModel;
    QModelIndexList m_trackIndexList;

    /// Track being referenced when TrackModel is not set.
    TrackPointer m_pTrack;
    /// If the user right clicked on a track in a deck, this will record which
    /// deck made the request.
    QString m_deckGroup;

    // Submenus
    parented_ptr<QMenu> m_pLoadToMenu;
    parented_ptr<QMenu> m_pDeckMenu;
    parented_ptr<QMenu> m_pPlaylistMenu;
    parented_ptr<QMenu> m_pCrateMenu;
    parented_ptr<QMenu> m_pMetadataMenu;
    parented_ptr<QMenu> m_pMetadataUpdateExternalCollectionsMenu;
    parented_ptr<QMenu> m_pClearMetadataMenu;
    parented_ptr<QMenu> m_pAnalyzeMenu;
    parented_ptr<QMenu> m_pBPMMenu;
    parented_ptr<QMenu> m_pColorMenu;
    parented_ptr<WCoverArtMenu> m_pCoverMenu;
    parented_ptr<WSearchRelatedTracksMenu> m_pSearchRelatedMenu;
    parented_ptr<WFindOnWebMenu> m_pFindOnWebMenu;
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
    QMenu* m_pRemoveFromDiskMenu{};
#endif

    // Update ReplayGain from Track
    parented_ptr<QAction> m_pUpdateReplayGainAct;

    // Reload Track Metadata Action:
    parented_ptr<QAction> m_pImportMetadataFromFileAct;
    parented_ptr<QAction> m_pImportMetadataFromMusicBrainzAct;

    // Save Track Metadata Action:
    parented_ptr<QAction> m_pExportMetadataAct;

    // Load Track to PreviewDeck
    parented_ptr<QAction> m_pAddToPreviewDeck;

    // Send to Auto-DJ Action
    parented_ptr<QAction> m_pAutoDJBottomAct;
    parented_ptr<QAction> m_pAutoDJTopAct;
    parented_ptr<QAction> m_pAutoDJReplaceAct;
    parented_ptr<QAction> m_pAutoDJCortinaAct;
    // Tango DJ mode only: checkable toggle to mark/unmark the selected Auto DJ
    // track(s) as cortinas in place (without re-adding them).
    parented_ptr<QAction> m_pCortinaToggleAct;
    // Toggles the selected track between a performance track (a one-off outside
    // the tanda structure, with pauses before and after it) and an ordinary
    // track.
    parented_ptr<QAction> m_pPerformanceToggleAct;
    parented_ptr<QAction> m_pPauseAfterToggleAct;
    parented_ptr<QAction> m_pDisplayNameAct;
    // Tango DJ mode: set a track's start point without loading it on a deck.
    // Both are single-track only - a start point is a per-track judgement, so
    // applying one value across a selection would be wrong rather than useful.
    parented_ptr<QAction> m_pSetStartPointAct;
    parented_ptr<QAction> m_pSetStartPointHereAct;
    parented_ptr<QAction> m_pStartAtBeginningAct;
    // Tango DJ mode only: greyed, non-clickable info line above the Auto DJ /
    // cortina actions showing the total duration of the selected tracks, plus its
    // trailing separator (owned by the menu).
    parented_ptr<QAction> m_pSelectionDurationAct;
    QAction* m_pSelectionDurationSeparator{};
    // Tango DJ mode only, Auto DJ queue list, and only while Auto DJ is stopped
    // and not in LIVE mode: restarts the set from the top by marking every queued
    // track unplayed and resetting the play cursor. Guarded by a confirmation so
    // it can't wipe the set state by accident. Preceded by its own separator.
    parented_ptr<QAction> m_pResetAutoDJQueueStateAct;
    QAction* m_pResetAutoDJQueueStateSeparator{};
    QAction* m_pPauseAfterSeparator{};

    // Remove from table
    parented_ptr<QAction> m_pRemoveAct;
    parented_ptr<QAction> m_pRemovePlaylistAct;
    parented_ptr<QAction> m_pRemoveCrateAct;
    parented_ptr<QAction> m_pHideAct;
    parented_ptr<QAction> m_pUnhideAct;
    parented_ptr<QAction> m_pPurgeAct;
    parented_ptr<QAction> m_pRemoveFromDiskAct;

    // Show track-editor action
    parented_ptr<QAction> m_pPropertiesAct;

    // Open file in default file browser
    parented_ptr<QAction> m_pFileBrowserAct;

    // Select track in library
    parented_ptr<QAction> m_pSelectInLibraryAct;

    // BPM feature
    parented_ptr<QAction> m_pBpmLockAction;
    parented_ptr<QAction> m_pBpmUnlockAction;
    parented_ptr<QAction> m_pBpmDoubleAction;
    parented_ptr<QAction> m_pBpmHalveAction;
    parented_ptr<QAction> m_pBpmTwoThirdsAction;
    parented_ptr<QAction> m_pBpmThreeFourthsAction;
    parented_ptr<QAction> m_pBpmFourThirdsAction;
    parented_ptr<QAction> m_pBpmThreeHalvesAction;
    parented_ptr<QAction> m_pBpmResetAction;
    parented_ptr<QAction> m_pBpmUndoAction;

    // Track rating and color
    parented_ptr<WStarRatingAction> m_pStarRatingAction;
    parented_ptr<WColorPickerAction> m_pColorPickerAction;

    // Analysis actions
    parented_ptr<QAction> m_pAnalyzeAction;
    parented_ptr<QAction> m_pReanalyzeAction;
    parented_ptr<QAction> m_pReanalyzeConstBpmAction;
    parented_ptr<QAction> m_pReanalyzeVarBpmAction;

    // Clear track metadata actions
    parented_ptr<QAction> m_pClearBeatsAction;
    parented_ptr<QAction> m_pClearPlayCountAction;
    parented_ptr<QAction> m_pClearRatingAction;
    parented_ptr<QAction> m_pClearMainCueAction;
    parented_ptr<QAction> m_pClearHotCuesAction;
    parented_ptr<QAction> m_pClearIntroCueAction;
    parented_ptr<QAction> m_pClearOutroCueAction;
    parented_ptr<QAction> m_pClearLoopsAction;
    parented_ptr<QAction> m_pClearWaveformAction;
    parented_ptr<QAction> m_pClearCommentAction;
    parented_ptr<QAction> m_pClearKeyAction;
    parented_ptr<QAction> m_pClearReplayGainAction;
    parented_ptr<QAction> m_pClearAllMetadataAction;

    const UserSettingsPointer m_pConfig;
    Library* const m_pLibrary;

    PollingControlProxy m_pNumDecks;
    PollingControlProxy m_pNumPreviewDecks;

    std::unique_ptr<DlgTrackInfo> m_pDlgTrackInfo;
    std::unique_ptr<DlgTrackInfoMulti> m_pDlgTrackInfoMulti;
    std::unique_ptr<DlgTagFetcher> m_pDlgTagFetcher;

    struct UpdateExternalTrackCollection {
        QPointer<ExternalTrackCollection> pExternalTrackCollection;
        QAction* pAction{};
    };

    QList<UpdateExternalTrackCollection> m_updateInExternalTrackCollections;

    bool m_bPlaylistMenuLoaded;
    std::function<void(int)> m_playlistSender;
    bool m_bCrateMenuLoaded;

    Features m_eActiveFeatures;
    const Features m_eTrackModelFeatures;

    QString m_trackProperty;
    bool m_cortinaToggleAllowed{true};
    QList<QAction*> m_hiddenDuringSearch;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(WTrackMenu::Features)
