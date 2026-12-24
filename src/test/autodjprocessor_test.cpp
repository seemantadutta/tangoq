#include "library/autodj/autodjprocessor.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QBrush>
#include <QElapsedTimer>
#include <QFont>
#include <QHeaderView>
#include <QImage>
#include <QMetaObject>
#include <QPaintEvent>
#include <QScopedPointer>
#include <QSignalSpy>
#include <QString>
#include <QStyleOptionViewItem>
#include <QTest>
#include <memory>
#include <vector>

#include "control/controllinpotmeter.h"
#include "control/controlobject.h"
#include "control/controlpotmeter.h"
#include "control/controlproxy.h"
#include "control/controlpushbutton.h"
#include "engine/engine.h"
#include "library/autodj/cortinaregistry.h"
#include "library/autodj/performanceregistry.h"
#include "library/autodj/playingrowstyle.h"
#include "library/autodj/playingtitledelegate.h"
#include "library/autodj/tandaqueuemodel.h"
#include "library/autodj/tandaqueuestate.h"
#include "library/autodj/wtandaqueueview.h"
#include "library/dao/trackschema.h"
#include "library/playlisttablemodel.h"
#include "library/selectionstyle.h"
#include "library/tabledelegates/defaultdelegate.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "sources/soundsourceproxy.h"
#include "test/librarytest.h"
#include "test/trackviewcontrols.h"
#include "track/track.h"

using ::testing::_;
using ::testing::Return;

namespace {
const int kDefaultTransitionTime = 10;
const mixxx::audio::ChannelCount kChannelCount = mixxx::kEngineChannelCount;
const QString kTrackLocationTest = QStringLiteral("id3-test-data/cover-test-png.mp3");
// A second file, so a type boundary can be built: types belong to tracks, so
// the same file on two rows cannot sit either side of one.
const QString kTrackLocationTest2 = QStringLiteral("id3-test-data/cover-test-jpg.mp3");
const QString kAppGroup = QStringLiteral("[App]");
} // namespace

class FakeMixer {
  public:
    FakeMixer()
            : crossfader(ConfigKey("[Master]", "crossfader"), -1.0, 1.0),
              crossfaderReverse(ConfigKey("[Mixer Profile]", "xFaderReverse")) {
        crossfaderReverse.setButtonMode(ControlPushButton::TOGGLE);
    }

    ControlPotmeter crossfader;
    ControlPushButton crossfaderReverse;
};

class FakeDeck : public BaseTrackPlayer {
  public:
    FakeDeck(const QString& group, EngineChannel::ChannelOrientation orient)
            : BaseTrackPlayer(NULL, group),
              trackSamples(ConfigKey(group, "track_samples")),
              samplerate(ConfigKey(group, "track_samplerate")),
              rateratio(ConfigKey(group, "rate_ratio"), true, false, false, 1.0),
              playposition(ConfigKey(group, "playposition"), 0.0, 1.0, 0, 0, true),
              play(ConfigKey(group, "play")),
              repeat(ConfigKey(group, "repeat")),
              introStartPos(ConfigKey(group, "intro_start_position")),
              introEndPos(ConfigKey(group, "intro_end_position")),
              outroStartPos(ConfigKey(group, "outro_start_position")),
              outroEndPos(ConfigKey(group, "outro_end_position")),
              orientation(ConfigKey(group, "orientation")),
              autodjFadeGain(ConfigKey(group, "autodj_fade_gain")) {
        play.setButtonMode(ControlPushButton::TOGGLE);
        repeat.setButtonMode(ControlPushButton::TOGGLE);
        outroStartPos.set(Cue::kNoPosition);
        outroEndPos.set(Cue::kNoPosition);
        orientation.set(orient);
        autodjFadeGain.set(1.0);
    }

    void fakeTrackLoadedEvent(TrackPointer pTrack) {
        loadedTrack = pTrack;
        trackSamples.set(pTrack->getDuration() * pTrack->getSampleRate() * 2);
        samplerate.set(pTrack->getSampleRate());
        emit newTrackLoaded(pTrack);
    }

    void fakeTrackLoadFailedEvent(TrackPointer pTrack) {
        // The real EngineBuffer ejects the track first which clears a variety
        // of controls (play, track_samples, track_samplerate, playposition,
        // etc.).
        fakeUnloadingTrackEvent(pTrack);
    }

    void fakeUnloadingTrackEvent(TrackPointer pTrack) {
        play.set(0.0);
        emit loadingTrack(TrackPointer(), pTrack);
        loadedTrack.reset();
        emit playerEmpty();
    }

    TrackPointer getLoadedTrack() const override {
        return loadedTrack;
    }

    void setupEqControls() override{};

    // This method emulates requesting a track load to a player and emits no
    // signals. Normally, the reader thread attempts to load the file and emits
    // a success or failure signal. To simulate a load success, call
    // fakeTrackLoadedEvent. To simulate a failure, call
    // fakeTrackLoadFailedEvent.
    void slotLoadTrack(TrackPointer pTrack, bool bPlay) override {
        loadedTrack = pTrack;
        samplerate.set(pTrack->getSampleRate());
        play.set(bPlay);
    }

    void slotEjectTrack(double val) override {
        if (val > 0) {
            loadedTrack = nullptr;
        }
    }

    MOCK_METHOD1(slotCloneFromGroup, void(const QString& group));
    MOCK_METHOD0(slotCloneDeck, void());

    TrackPointer loadedTrack;
    ControlObject trackSamples;
    ControlObject samplerate;
    ControlObject rateratio;
    ControlLinPotmeter playposition;
    ControlPushButton play;
    ControlPushButton repeat;
    ControlObject introStartPos;
    ControlObject introEndPos;
    ControlObject outroStartPos;
    ControlObject outroEndPos;
    ControlObject orientation;
    ControlObject autodjFadeGain;
};

class MockPlayerManager : public PlayerManagerInterface {
  public:
    MockPlayerManager()
            : numDecks(ConfigKey(kAppGroup, QStringLiteral("num_decks")), true),
              numSamplers(ConfigKey(kAppGroup, QStringLiteral("num_samplers")), true),
              numPreviewDecks(ConfigKey(kAppGroup, QStringLiteral("num_preview_decks")),
                      true) {
    }

    virtual ~MockPlayerManager() {
    }

    MOCK_CONST_METHOD1(getPlayer, BaseTrackPlayer*(const QString&));
    MOCK_CONST_METHOD1(getPlayer, BaseTrackPlayer*(const ChannelHandle&));
    MOCK_CONST_METHOD1(getDeckBase, BaseTrackPlayer*(int));
    MOCK_CONST_METHOD1(getPreviewDeck, PreviewDeck*(int));
    MOCK_CONST_METHOD1(getSampler, Sampler*(int));

    int numberOfDecks() const {
        return static_cast<int>(numDecks.get());
    }

    int numberOfSamplers() const {
        return static_cast<int>(numSamplers.get());
    }

    int numberOfPreviewDecks() const {
        return static_cast<int>(numPreviewDecks.get());
    }

    ControlObject numDecks;
    ControlObject numSamplers;
    ControlObject numPreviewDecks;
};

class MockAutoDJProcessor : public AutoDJProcessor {
  public:
    MockAutoDJProcessor(QObject* pParent,
                        UserSettingsPointer pConfig,
                        PlayerManagerInterface* pPlayerManager,
                        TrackCollectionManager* pTrackCollectionManager,
                        int iAutoDJPlaylistId)
            : AutoDJProcessor(pParent, pConfig, pPlayerManager,
                              pTrackCollectionManager, iAutoDJPlaylistId) {
    }

    virtual ~MockAutoDJProcessor() {
    }

    MOCK_METHOD3(emitLoadTrackToPlayer, void(TrackPointer, const QString&, bool));
    MOCK_METHOD1(emitAutoDJStateChanged, void(AutoDJProcessor::AutoDJState));
};

class AutoDJProcessorTest : public LibraryTest {
  protected:
    TrackPointer newTestTrack(TrackId trackId = {}) const {
        TrackPointer pTrack(
                Track::newDummy(getTestDir().filePath(kTrackLocationTest), trackId));
        EXPECT_EQ(
                SoundSourceProxy::UpdateTrackFromSourceResult::MetadataImportedAndUpdated,
                SoundSourceProxy(pTrack).updateTrackFromSource(
                        SoundSourceProxy::UpdateTrackFromSourceMode::Once,
                        SyncTrackMetadataParams{}));
        return pTrack;
    }

    AutoDJProcessorTest()
            : deck1("[Channel1]", EngineChannel::LEFT),
              deck2("[Channel2]", EngineChannel::RIGHT),
              deck3("[Channel3]", EngineChannel::LEFT),
              deck4("[Channel4]", EngineChannel::RIGHT) {
        qRegisterMetaType<TrackPointer>("TrackPointer");

        PlaylistDAO& playlistDao = internalCollection()->getPlaylistDAO();
        m_iAutoDJPlaylistId = playlistDao.getPlaylistIdFromName(AUTODJ_TABLE);
        // If the AutoDJ playlist does not exist yet then create it.
        if (m_iAutoDJPlaylistId < 0) {
            m_iAutoDJPlaylistId = playlistDao.createPlaylist(
                    AUTODJ_TABLE, PlaylistDAO::PLHT_AUTO_DJ);
        }

        pPlayerManager.reset(new MockPlayerManager());
        PlayerInfo::create();

        // Setup 4 fake decks.
        ON_CALL(*pPlayerManager, getDeckBase(0))
                .WillByDefault(Return(&deck1));
        ON_CALL(*pPlayerManager, getDeckBase(1))
                .WillByDefault(Return(&deck2));
        ON_CALL(*pPlayerManager, getDeckBase(2))
                .WillByDefault(Return(&deck3));
        ON_CALL(*pPlayerManager, getDeckBase(3))
                .WillByDefault(Return(&deck4));
        pPlayerManager->numDecks.set(4);

        EXPECT_CALL(*pPlayerManager, getDeckBase(0)).Times(1);
        EXPECT_CALL(*pPlayerManager, getDeckBase(1)).Times(1);
        EXPECT_CALL(*pPlayerManager, getDeckBase(2)).Times(1);
        EXPECT_CALL(*pPlayerManager, getDeckBase(3)).Times(1);

        pProcessor.reset(new MockAutoDJProcessor(nullptr,
                config(),
                pPlayerManager.data(),
                trackCollectionManager(),
                m_iAutoDJPlaylistId));
    }

    virtual ~AutoDJProcessorTest() {
        PlayerInfo::destroy();
    }

    TrackId addTrackToCollection(const QString& trackLocation) {
        TrackPointer pTrack =
                getOrAddTrackByLocation(getTestDir().filePath(trackLocation));
        return pTrack ? pTrack->getId() : TrackId();
    }

    FakeMixer mixer;
    FakeDeck deck1;
    FakeDeck deck2;
    FakeDeck deck3;
    FakeDeck deck4;
    QScopedPointer<MockPlayerManager> pPlayerManager;
    int m_iAutoDJPlaylistId;
    QScopedPointer<MockAutoDJProcessor> pProcessor;
};

TEST_F(AutoDJProcessorTest, TangoSessionStartBelongsToProcessorLifetime) {
    EXPECT_FALSE(pProcessor->autoDJSessionStartDateTime().isValid());
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);

    const TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());
    pProcessor->getTableModel()->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), true));
    EXPECT_CALL(*pProcessor,
            emitAutoDJStateChanged(AutoDJProcessor::ADJ_ENABLE_P1LOADED));
    const QDateTime beforeEnable = QDateTime::currentDateTime();
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    const QDateTime afterEnable = QDateTime::currentDateTime();

    const QDateTime sessionStart = pProcessor->autoDJSessionStartDateTime();
    EXPECT_TRUE(sessionStart.isValid());
    EXPECT_GE(sessionStart, beforeEnable);
    EXPECT_LE(sessionStart, afterEnable);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    EXPECT_FALSE(pProcessor->autoDJSessionStartDateTime().isValid());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, FullIntroOutro_LongerIntro) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Pretend that track is 1 minute and 40 seconds long.
    pTrack->setDuration(100);
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);

    // Set intro + outro cues. Outro is 10 seconds long; intro is 30 seconds.
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);

    // AutoDJProcessor calculates the transition when the newTrackLoaded signal
    // is emitted.
    deck2.fakeTrackLoadedEvent(pTrack);
    // The incoming track should seek to the intro start
    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Seek the outgoing track to where outro start cue is placed. It should
    // start fading.
    deck1.playposition.set(0.6);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    deck1.playposition.set(0.7);
    deck1.play.set(0.0);

    // Expect that we will transition into IDLE mode and request a track load on deck1.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Advance track to the point where crossfading should be over (intro end)
    deck2.playposition.set(0.4);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
}

TEST_F(AutoDJProcessorTest, PauseAfter_MarkAppliesToACortinaLikeAnyOtherRow) {
    // A cortina is just a track as far as stopping goes: it stops when the DJ
    // marked it and not otherwise. Worth pinning because a cortina hands over
    // through its own gap timer rather than the fade trigger, so it is a second
    // place the decision gets made - the two once drifted apart and a cortina
    // played straight on through a stop it should have honoured. Both now go
    // through shouldStopAfterRow().
    //
    // The full hand-off is not reachable here: the after-gap is driven by a real
    // QTimer, so the fake decks cannot walk the envelope. The rule is exercised
    // directly and the hand-off itself stays a manual check.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);

    TrackId cortinaId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(cortinaId);

    // Being a cortina is not by itself a reason to stop - that would break every
    // tanda boundary in the set.
    EXPECT_FALSE(pProcessor->shouldStopAfterRowForTest(0));

    // Marked, it stops like any other row.
    pAutoDJTableModel->togglePauseAfterRow(0);
    EXPECT_TRUE(pProcessor->shouldStopAfterRowForTest(0));
    // ...and only that row.
    EXPECT_FALSE(pProcessor->shouldStopAfterRowForTest(1));

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// #74: several tracks can be marked as performances at once. Each one gets a
// pause before it (after the row above) and a pause after it.
class PerformanceRowsTest : public AutoDJProcessorTest {
  protected:
    void SetUp() override {
        AutoDJProcessorTest::SetUp();
        const QStringList locations = {kTrackLocationTest,
                kTrackLocationTest2,
                QStringLiteral("id3-test-data/cover-test-vbr.mp3"),
                QStringLiteral("id3-test-data/artist.mp3"),
                QStringLiteral("id3-test-data/empty.mp3")};
        m_pModel = pProcessor->getTableModel();
        for (const QString& location : locations) {
            const TrackId id = addTrackToCollection(location);
            ASSERT_TRUE(id.isValid());
            m_ids.append(id);
            m_pModel->appendTrack(id);
        }
        ASSERT_EQ(5, m_pModel->rowCount());
    }
    void TearDown() override {
        for (const TrackId& id : std::as_const(m_ids)) {
            PerformanceRegistry::instance().unmarkTrack(id);
            CortinaRegistry::instance().unmark(id);
        }
        AutoDJProcessorTest::TearDown();
    }
    bool isPerformance(int row) const {
        return m_pModel->isPerformanceRow(row);
    }
    QList<int> pauses() const {
        QList<int> rows;
        for (int row = 0; row < m_pModel->rowCount(); ++row) {
            if (m_pModel->isPauseAfterRow(row)) {
                rows.append(row);
            }
        }
        return rows;
    }
    PlaylistTableModel* m_pModel{};
    QList<TrackId> m_ids;
};

TEST_F(PerformanceRowsTest, PerformanceBelongsToOneEntryAndKeepsIndependentPause) {
    m_pModel->appendTrack(m_ids[2]);
    m_pModel->togglePauseAfterRow(1);
    m_pModel->togglePerformanceRows({2});
    EXPECT_TRUE(m_pModel->isPerformanceRow(2));
    EXPECT_FALSE(m_pModel->isPerformanceRow(5));
    m_pModel->togglePerformanceRows({2});
    EXPECT_EQ(QList<int>({1}), pauses());
    m_pModel->togglePerformanceRows({2});
    m_pModel->removeTrack(m_pModel->index(2, 0));
    EXPECT_FALSE(m_pModel->isPerformanceRow(4));
    EXPECT_EQ(QList<int>({1}), pauses());
}

TEST_F(PerformanceRowsTest, MarksAndUnmarksRowsApart) {
    m_pModel->togglePerformanceRows({1, 3});
    EXPECT_TRUE(isPerformance(1));
    EXPECT_TRUE(isPerformance(3));
    EXPECT_FALSE(isPerformance(2));
    EXPECT_EQ(QList<int>({0, 1, 2, 3}), pauses());

    m_pModel->togglePerformanceRows({1, 3});
    EXPECT_FALSE(isPerformance(1));
    EXPECT_FALSE(isPerformance(3));
    EXPECT_EQ(QList<int>(), pauses());
}

TEST_F(PerformanceRowsTest, MarksAndUnmarksAdjacentRows) {
    m_pModel->togglePerformanceRows({1, 2, 3});
    EXPECT_EQ(QList<int>({0, 1, 2, 3}), pauses());
    m_pModel->togglePerformanceRows({1, 2, 3});
    EXPECT_EQ(QList<int>(), pauses());
}

TEST_F(PerformanceRowsTest, TheFirstRowHasNoPauseBefore) {
    m_pModel->togglePerformanceRows({0, 1});
    EXPECT_EQ(QList<int>({0, 1}), pauses());
}

TEST_F(PerformanceRowsTest, AMixedSelectionMarksAll) {
    m_pModel->togglePerformanceRows({1});
    CortinaRegistry::instance().mark(m_ids[3]);
    m_pModel->togglePerformanceRows({1, 3});
    EXPECT_TRUE(isPerformance(1));
    EXPECT_TRUE(isPerformance(3));
    EXPECT_FALSE(CortinaRegistry::instance().contains(m_ids[3]));
    EXPECT_EQ(QList<int>({0, 1, 2, 3}), pauses());
}

TEST_F(PerformanceRowsTest, UnmarkingOneKeepsTheNeighboursPauses) {
    m_pModel->togglePerformanceRows({1, 2});
    m_pModel->togglePerformanceRows({2});
    EXPECT_TRUE(isPerformance(1));
    EXPECT_FALSE(isPerformance(2));
    // Row 1 still needs its pause before (after row 0) and after (after row 1).
    EXPECT_EQ(QList<int>({0, 1}), pauses());
}

TEST_F(PerformanceRowsTest, SettingAPerformanceAsCortinaDropsItsPauses) {
    // A performance has a pause before and after it. Set as a cortina, it is
    // no longer a performance, so those pauses go too.
    m_pModel->togglePerformanceRows({2});
    ASSERT_EQ(QList<int>({1, 2}), pauses());
    m_pModel->toggleCortinaRows({2});
    EXPECT_TRUE(CortinaRegistry::instance().contains(m_ids[2]));
    EXPECT_FALSE(isPerformance(2));
    EXPECT_EQ(QList<int>(), pauses());

    // And back: a cortina set as a performance gets its pauses again.
    m_pModel->togglePerformanceRows({2});
    EXPECT_FALSE(CortinaRegistry::instance().contains(m_ids[2]));
    EXPECT_EQ(QList<int>({1, 2}), pauses());
}

TEST_F(PerformanceRowsTest, CortinaTogglesASelectionLikePerformances) {
    m_pModel->toggleCortinaRows({1, 3});
    EXPECT_TRUE(CortinaRegistry::instance().contains(m_ids[1]));
    EXPECT_TRUE(CortinaRegistry::instance().contains(m_ids[3]));
    // All are cortinas: set them all back.
    m_pModel->toggleCortinaRows({1, 3});
    EXPECT_FALSE(CortinaRegistry::instance().contains(m_ids[1]));
    EXPECT_FALSE(CortinaRegistry::instance().contains(m_ids[3]));
}

TEST_F(AutoDJProcessorTest, PauseAfter_EveryDeckHoldingAMarkedRowIsNamed) {
    // A performance track is marked with a pause before it (on the row before)
    // and after it. Both tracks can be on the decks at once, and each deck's
    // title shows PAUSE AFTER, so the control names every such deck, not the
    // first one found.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);
    ControlProxy pauseAfterDecks(ConfigKey("[AutoDJ]", "pause_after_decks"));

    const TrackId beforeId = addTrackToCollection(kTrackLocationTest);
    const TrackId performanceId = addTrackToCollection(
            QStringLiteral("id3-test-data/cover-test-jpg.mp3"));
    ASSERT_TRUE(beforeId.isValid());
    ASSERT_TRUE(performanceId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(beforeId);
    pAutoDJTableModel->appendTrack(performanceId);

    // The track before plays on deck 1; the performance is cued on deck 2.
    mixer.crossfader.set(-1.0);
    TrackPointer pBefore = newTestTrack(beforeId);
    pBefore->setDuration(100);
    deck1.slotLoadTrack(pBefore, false);
    deck1.fakeTrackLoadedEvent(pBefore);
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    TrackPointer pPerformance = newTestTrack(performanceId);
    pPerformance->setDuration(100);
    deck2.slotLoadTrack(pPerformance, false);
    deck2.fakeTrackLoadedEvent(pPerformance);

    pAutoDJTableModel->togglePauseAfterRow(0);
    pAutoDJTableModel->togglePauseAfterRow(1);
    EXPECT_EQ(0b11, static_cast<int>(pauseAfterDecks.get()));

    pAutoDJTableModel->clearPauseAfterRow(0);
    EXPECT_EQ(0b10, static_cast<int>(pauseAfterDecks.get()));

    pAutoDJTableModel->clearPauseAfterRow(1);
    EXPECT_EQ(0, static_cast<int>(pauseAfterDecks.get()));

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// [AutoDJ],keep_queue_off exists so skins can hide things *while* Tango mode is
// on - a waveform <VisibilityControl> takes a single bare ConfigKey and cannot
// negate. It is only useful if it tracks keep_queue exactly, and a skin that
// reads a stale value fails silently (the marker just keeps drawing), so pin it.
TEST_F(AutoDJProcessorTest, TangoMode_KeepQueueOffIsTheInverseOfKeepQueue) {
    auto keepQueue = std::make_unique<ControlProxy>("[AutoDJ]", "keep_queue");
    auto keepQueueOff = std::make_unique<ControlProxy>("[AutoDJ]", "keep_queue_off");

    // The mirror must exist; a ControlProxy to a missing control would read 0
    // and silently mean "Tango is on", hiding the main cue marker for ever.
    ASSERT_TRUE(keepQueueOff->valid());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    EXPECT_TRUE(keepQueue->toBool());
    EXPECT_FALSE(keepQueueOff->toBool());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
    EXPECT_FALSE(keepQueue->toBool());
    EXPECT_TRUE(keepQueueOff->toBool());
}

TEST_F(AutoDJProcessorTest, TangoMode_EnableSelectsTandaTransitionAndRestoresStockMode) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FixedFullTrack);
    EXPECT_EQ(AutoDJProcessor::TransitionMode::FixedFullTrack,
            pProcessor->getTransitionMode());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    EXPECT_EQ(AutoDJProcessor::TransitionMode::TandaTransition,
            pProcessor->getTransitionMode());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
    EXPECT_EQ(AutoDJProcessor::TransitionMode::FixedFullTrack,
            pProcessor->getTransitionMode());
}

// TangoQ ships tango-only: the running application locks Tango DJ mode on at
// startup (AutoDJFeature calls lockTangoModeOn()), after which keep_queue can
// never be turned off - the preferences checkbox and keyboard shortcut that used
// to toggle it are gone. The lock stays off in every other test so the stock
// Auto DJ path is still exercised; here we pin it and prove a disable is refused.
TEST_F(AutoDJProcessorTest, TangoMode_LockPinsItOnAndRefusesDisable) {
    auto keepQueue = std::make_unique<ControlProxy>("[AutoDJ]", "keep_queue");
    auto keepQueueOff = std::make_unique<ControlProxy>("[AutoDJ]", "keep_queue_off");

    pProcessor->lockTangoModeOn();
    EXPECT_TRUE(keepQueue->toBool());
    EXPECT_FALSE(keepQueueOff->toBool());
    // Locking selects the Tanda transition, exactly as enabling Tango normally does.
    EXPECT_EQ(AutoDJProcessor::TransitionMode::TandaTransition,
            pProcessor->getTransitionMode());

    // A later disable request - a stray controller binding, say - is refused and
    // the mode (and its mirror) snap back on.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
    EXPECT_TRUE(keepQueue->toBool());
    EXPECT_FALSE(keepQueueOff->toBool());

    // Leave the shared config as the other tests expect (Tango off) so the next
    // fixture's processor starts in stock mode; its constructor reads this value
    // before the change-request guard exists, resetting the control too.
    config()->setValue(ConfigKey("[Auto DJ]", "KeepQueue"), false);
}

TEST_F(AutoDJProcessorTest, TangoMode_LockRepairsPersistedStockTransitionMode) {
    // Recreate the processor from a configuration written by an older TangoQ
    // session that selected a stock transition while Tango mode was enabled.
    pProcessor.reset();
    config()->setValue(ConfigKey("[Auto DJ]", "TransitionMode"),
            static_cast<int>(AutoDJProcessor::TransitionMode::FullIntroOutro));
    config()->setValue(ConfigKey("[Auto DJ]", "KeepQueue"), true);

    EXPECT_CALL(*pPlayerManager, getDeckBase(0)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(1)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(2)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(3)).Times(1);
    pProcessor.reset(new MockAutoDJProcessor(nullptr,
            config(),
            pPlayerManager.data(),
            trackCollectionManager(),
            m_iAutoDJPlaylistId));

    pProcessor->lockTangoModeOn();

    EXPECT_EQ(AutoDJProcessor::TransitionMode::TandaTransition,
            pProcessor->getTransitionMode());

    config()->setValue(ConfigKey("[Auto DJ]", "KeepQueue"), false);
}

TEST_F(AutoDJProcessorTest, TandaTransition_ZeroGapStartsIncomingAtStartMarker) {
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack(testId);
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->setShowCortinaMarks(true);
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    deck2.slotLoadTrack(pTrack, false);
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck2.introStartPos.set(15 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pTrack);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    deck1.playposition.set(1.0);

    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.15, deck2.playposition.get());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}
TEST_F(AutoDJProcessorTest, History_AnEditDuringTheTandaGapKeepsTheNextPlay) {
    // #89: between two tracks of a Tango set there is a short gap. A queue
    // edit in that moment, even appending a track at the end, must not lose
    // the start of the waiting track, which is what History records.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(1);

    const TrackId firstId = addTrackToCollection(kTrackLocationTest);
    const TrackId secondId = addTrackToCollection(
            QStringLiteral("id3-test-data/cover-test-jpg.mp3"));
    ASSERT_TRUE(firstId.isValid());
    ASSERT_TRUE(secondId.isValid());
    ASSERT_NE(firstId, secondId);

    mixer.crossfader.set(-1.0);
    TrackPointer pFirst = newTestTrack(firstId);
    pFirst->setDuration(100);
    TrackPointer pSecond = newTestTrack(secondId);
    pSecond->setDuration(100);
    deck1.slotLoadTrack(pFirst, true);
    deck1.fakeTrackLoadedEvent(pFirst);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(firstId);
    pAutoDJTableModel->appendTrack(secondId);

    QSignalSpy started(pProcessor.data(), &AutoDJProcessor::keepQueueTrackStarted);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    deck2.slotLoadTrack(pSecond, false);
    deck2.fakeTrackLoadedEvent(pSecond);
    ASSERT_EQ(1, started.count());

    QSignalSpy waiting(pProcessor.data(), &AutoDJProcessor::keepQueueWaiting);
    // The first track ends: the gap starts and the second track waits.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false))
            .Times(testing::AnyNumber());
    deck1.playposition.set(1.0);
    ASSERT_DOUBLE_EQ(0.0, deck1.play.get());
    ASSERT_DOUBLE_EQ(0.0, deck2.play.get());

    ASSERT_EQ(1, waiting.count());
    EXPECT_EQ(1, waiting.first().first().toInt());
    // An edit during the gap.
    pAutoDJTableModel->appendTrack(firstId);

    QElapsedTimer waited;
    waited.start();
    while (deck2.play.get() == 0.0 && waited.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    ASSERT_DOUBLE_EQ(1.0, deck2.play.get());

    ASSERT_EQ(2, started.count());
    EXPECT_EQ(secondId, started.at(1).at(0).value<TrackPointer>()->getId());
    EXPECT_EQ(2, started.at(1).at(1).toInt());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, TandaTransition_MarkedCortinaFadeStartsEnvelopeAtMarker) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    const double kSamplesPerSecond = kChannelCount * pCortina->getSampleRate();
    deck2.introStartPos.set(56 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pCortina);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    deck1.playposition.set(1.0);

    ASSERT_TRUE(deck2.play.toBool());
    EXPECT_DOUBLE_EQ(0.0, deck2.autodjFadeGain.get());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    ASSERT_DOUBLE_EQ(0.56, deck2.playposition.get());

    // This callback is just after the marker. The cortina envelope must treat
    // the marker as elapsed=0, not subtract first sound and conclude that the
    // cortina budget has already expired.
    deck2.playposition.set(0.561);
    EXPECT_GT(deck2.autodjFadeGain.get(), 0.0);
    EXPECT_LT(deck2.autodjFadeGain.get(), 1.0);
    EXPECT_TRUE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// The waveform fade-envelope overlay reads per-deck tango_fade_* controls. A
// cortina loaded on the standby deck (not yet playing) must already publish a
// well-formed envelope: gain ramps 0 -> 1, holds, then 1 -> 0, so the four knee
// playpositions are strictly ordered inside the track and the two ramps are
// symmetric for equal fade-in/out times. A regular (non-cortina) track on the
// playing deck must publish nothing.
TEST_F(AutoDJProcessorTest, CortinaFadeEnvelope_StandbyCortinaPublishesKnees) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    deck2.fakeTrackLoadedEvent(pCortina);

    // The cortina is loaded on the standby deck and is not playing.
    EXPECT_FALSE(deck2.play.toBool());
    EXPECT_DOUBLE_EQ(1.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));

    const double start = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_start_position"));
    const double plateauStart = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_plateau_start_position"));
    const double plateauEnd = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_plateau_end_position"));
    const double end = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_end_position"));

    // Strictly ordered knees inside the track.
    EXPECT_GE(start, 0.0);
    EXPECT_LT(start, plateauStart);
    EXPECT_LT(plateauStart, plateauEnd);
    EXPECT_LT(plateauEnd, end);
    EXPECT_LE(end, 1.0);
    // Default fade-in equals fade-out, so the ramps are symmetric.
    EXPECT_NEAR(plateauStart - start, end - plateauEnd, 1e-9);

    // The playing tanda track is not a cortina, so it publishes no envelope.
    EXPECT_DOUBLE_EQ(0.0,
            ControlObject::get(ConfigKey("[Channel1]", "tango_fade_active")));

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// The fade-in and fade-out durations must map to the two ramp widths. With an
// asymmetric 8 s / 4 s pair, the ramp-up must be twice the ramp-down.
TEST_F(AutoDJProcessorTest, CortinaFadeEnvelope_RampWidthsFollowFadeTimes) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeIn"), QString("8"));
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeOut"), QString("4"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    deck2.fakeTrackLoadedEvent(pCortina);

    const double start = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_start_position"));
    const double plateauStart = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_plateau_start_position"));
    const double plateauEnd = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_plateau_end_position"));
    const double end = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_end_position"));

    const double rampUp = plateauStart - start;
    const double rampDown = end - plateauEnd;
    EXPECT_GT(rampUp, 0.0);
    EXPECT_GT(rampDown, 0.0);
    EXPECT_NEAR(rampUp, 2.0 * rampDown, 1e-9);

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// With cortinas in hard-cut mode (Cortina Fade off) a loaded cortina must
// publish no envelope, so stock cortina handling shows nothing on the waveform.
TEST_F(AutoDJProcessorTest, CortinaFadeEnvelope_HardCutPublishesNothing) {
    // CortinaFadeMode left at its default (0 = hard cut).
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    deck2.fakeTrackLoadedEvent(pCortina);

    EXPECT_DOUBLE_EQ(0.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// Toggling a loaded track's cortina type must refresh its envelope live:
// marking it publishes the envelope, unmarking clears it.
TEST_F(AutoDJProcessorTest, CortinaFadeEnvelope_MarkToggleRefreshesLoadedDeck) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId nextId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(nextId.isValid());

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(nextId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    // Standby deck holds a track that is not (yet) a cortina.
    TrackPointer pNext = newTestTrack(nextId);
    pNext->setDuration(100);
    deck2.slotLoadTrack(pNext, false);
    deck2.fakeTrackLoadedEvent(pNext);
    EXPECT_DOUBLE_EQ(0.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));

    // Marking it a cortina publishes the envelope on that deck.
    CortinaRegistry::instance().mark(nextId);
    EXPECT_DOUBLE_EQ(1.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));

    // Unmarking clears it again.
    CortinaRegistry::instance().unmark(nextId);
    EXPECT_DOUBLE_EQ(0.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// Nudging the cortina length live (the - / + buttons write [AutoDJ],cortina_length)
// must redraw the envelope of a loaded-but-not-playing cortina on the standby deck,
// with no playback and no reload. The end knee moves in as the budget shrinks.
TEST_F(AutoDJProcessorTest, CortinaFadeEnvelope_LengthNudgeRefreshesStandbyEnvelope) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    deck2.fakeTrackLoadedEvent(pCortina);

    // Standby cortina at the default 45 s budget.
    ControlObject::set(ConfigKey("[AutoDJ]", "cortina_length"), 45.0);
    ASSERT_FALSE(deck2.play.toBool());
    ASSERT_DOUBLE_EQ(1.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));
    const double endBefore = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_end_position"));

    // Nudge the length down. With no playback and no reload, the standby envelope
    // must shrink to match immediately.
    ControlObject::set(ConfigKey("[AutoDJ]", "cortina_length"), 20.0);
    ASSERT_DOUBLE_EQ(1.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));
    const double endAfter = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_end_position"));

    EXPECT_LT(endAfter, endBefore);

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// While a cortina is actually playing, the live handler redraws its envelope every
// frame, so a length nudge is reflected as playback advances.
TEST_F(AutoDJProcessorTest, CortinaFadeEnvelope_LengthNudgeFollowsPlayingCortina) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    const double kSamplesPerSecond = kChannelCount * pCortina->getSampleRate();
    deck2.introStartPos.set(56 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pCortina);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    deck1.playposition.set(1.0);
    ASSERT_TRUE(deck2.play.toBool());

    // Cortina playing just past its start marker, envelope active.
    ControlObject::set(ConfigKey("[AutoDJ]", "cortina_length"), 45.0);
    deck2.playposition.set(0.60);
    ASSERT_DOUBLE_EQ(1.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));
    const double endBefore = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_end_position"));

    // Nudge the length down, then let playback advance one callback.
    ControlObject::set(ConfigKey("[AutoDJ]", "cortina_length"), 8.0);
    deck2.playposition.set(0.601);
    ASSERT_DOUBLE_EQ(1.0,
            ControlObject::get(ConfigKey("[Channel2]", "tango_fade_active")));
    const double endAfter = ControlObject::get(
            ConfigKey("[Channel2]", "tango_fade_end_position"));

    EXPECT_LT(endAfter, endBefore);

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, FadePlayingCortinaNowStartsFadeOutImmediately) {
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    ASSERT_TRUE(tandaId.isValid());
    ASSERT_TRUE(cortinaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);
    const double kSamplesPerSecond = kChannelCount * pCortina->getSampleRate();
    deck2.introStartPos.set(56 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pCortina);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    QSignalSpy started(pProcessor.data(), &AutoDJProcessor::keepQueueTrackStarted);
    deck1.playposition.set(1.0);
    ASSERT_EQ(1, started.count());
    EXPECT_EQ(cortinaId, started.first().first().value<TrackPointer>()->getId());
    ASSERT_TRUE(deck2.play.toBool());

    // The cortina is in its normal hold section here.
    deck2.playposition.set(0.70);
    EXPECT_DOUBLE_EQ(1.0, deck2.autodjFadeGain.get());
    ASSERT_TRUE(pProcessor->canFadePlayingCortinaNow());

    EXPECT_TRUE(pProcessor->fadePlayingCortinaNow());
    EXPECT_FALSE(pProcessor->canFadePlayingCortinaNow());
    EXPECT_DOUBLE_EQ(1.0, deck2.autodjFadeGain.get());
    deck2.playposition.set(0.72);
    EXPECT_LT(deck2.autodjFadeGain.get(), 0.7);
    EXPECT_GT(deck2.autodjFadeGain.get(), 0.0);
    EXPECT_TRUE(deck2.play.toBool());

    // The silent tail still belongs to this cortina for crash recovery.
    QSignalSpy waiting(pProcessor.data(), &AutoDJProcessor::keepQueueWaiting);
    pProcessor->setTandaGapSeconds(5);
    deck2.playposition.set(0.85);
    EXPECT_FALSE(deck2.play.toBool());
    EXPECT_TRUE(waiting.isEmpty());
    EXPECT_EQ(1, started.count());

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, FadePlayingCortinaNowDoesNotRequireAutomaticCortinaFadeMode) {
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(0);

    TrackId cortinaId = addTrackToCollection(kTrackLocationTest2);
    TrackId tandaId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(cortinaId.isValid());
    ASSERT_TRUE(tandaId.isValid());
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck1.slotLoadTrack(pCortina, true);
    deck1.fakeTrackLoadedEvent(pCortina);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(tandaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    TrackPointer pTanda = newTestTrack(tandaId);
    pTanda->setDuration(100);
    deck2.slotLoadTrack(pTanda, false);
    deck2.fakeTrackLoadedEvent(pTanda);

    deck1.playposition.set(0.20);
    deck1.autodjFadeGain.set(0.4);
    ASSERT_TRUE(pProcessor->canFadePlayingCortinaNow());

    EXPECT_TRUE(pProcessor->fadePlayingCortinaNow());
    EXPECT_FALSE(pProcessor->canFadePlayingCortinaNow());
    EXPECT_DOUBLE_EQ(0.4, deck1.autodjFadeGain.get());
    deck1.playposition.set(0.22);
    EXPECT_LT(deck1.autodjFadeGain.get(), 0.3);
    EXPECT_GT(deck1.autodjFadeGain.get(), 0.0);
    EXPECT_TRUE(deck1.play.toBool());

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

// #87: dragging the crossfader across is a manual "go to the next track now".
// On a track with a pause after it, the drag is the pause arriving early: the
// track stops, the next one stays cued, and TangoQ waits for the DJ.
class CrossfaderPauseTest : public AutoDJProcessorTest {
  protected:
    void startTwoTracks() {
        ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
        pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);
        m_id = addTrackToCollection(kTrackLocationTest);
        ASSERT_TRUE(m_id.isValid());

        mixer.crossfader.set(-1.0);
        m_pTrack = newTestTrack(m_id);
        m_pTrack->setDuration(100);
        deck1.slotLoadTrack(m_pTrack, true);
        deck1.fakeTrackLoadedEvent(m_pTrack);

        // Two different tracks, as in a real set: which deck plays on resume
        // is decided by the track at the cursor.
        m_nextId = addTrackToCollection(kTrackLocationTest2);
        ASSERT_TRUE(m_nextId.isValid());
        m_pNextTrack = newTestTrack(m_nextId);
        m_pNextTrack->setDuration(100);

        m_pModel = pProcessor->getTableModel();
        m_pModel->appendTrack(m_id);
        m_pModel->appendTrack(m_nextId);

        EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
        EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
        ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

        deck2.slotLoadTrack(m_pNextTrack, false);
        const double kSamplesPerSecond = kChannelCount * m_pTrack->getSampleRate();
        deck1.outroStartPos.set(60 * kSamplesPerSecond);
        deck1.outroEndPos.set(70 * kSamplesPerSecond);
        deck2.introStartPos.set(10 * kSamplesPerSecond);
        deck2.introEndPos.set(40 * kSamplesPerSecond);
        deck2.fakeTrackLoadedEvent(m_pNextTrack);
        deck1.playposition.set(0.2);
        ASSERT_TRUE(deck1.play.toBool());
        ASSERT_FALSE(deck2.play.toBool());
    }
    void TearDown() override {
        ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
        AutoDJProcessorTest::TearDown();
    }
    TrackId m_id;
    TrackId m_nextId;
    TrackPointer m_pTrack;
    TrackPointer m_pNextTrack;
    PlaylistTableModel* m_pModel{};
};

TEST_F(CrossfaderPauseTest, DraggingAcrossAMarkedTrackHolds) {
    startTwoTracks();
    // The playing track sits on row 0; the cursor points at row 1.
    m_pModel->togglePauseAfterRow(0);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    mixer.crossfader.set(1.0);

    // The playing track stops and the next one stays cued without starting.
    EXPECT_FALSE(deck1.play.toBool());
    EXPECT_FALSE(deck2.play.toBool());
    EXPECT_TRUE(deck2.getLoadedTrack() != nullptr);
    // TangoQ waits for the DJ, as at a normal pause, and the pause is used up.
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_FALSE(m_pModel->isPauseAfterRow(0));
    EXPECT_TRUE(m_pModel->isActivePauseAfterRow(0));
}

TEST_F(CrossfaderPauseTest, DraggingAcrossAfterThePauseWasClaimedHolds) {
    startTwoTracks();
    m_pModel->togglePauseAfterRow(0);
    // Past the transition point the pause is already claimed.
    deck1.playposition.set(0.6);
    ASSERT_TRUE(m_pModel->isActivePauseAfterRow(0));

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    mixer.crossfader.set(1.0);

    EXPECT_FALSE(deck1.play.toBool());
    EXPECT_FALSE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
}

TEST_F(CrossfaderPauseTest, InLiveTheHoldNeedsNoConfirmation) {
    startTwoTracks();
    ControlObject::set(ConfigKey("[AutoDJ]", "live_mode"), 1.0);
    m_pModel->togglePauseAfterRow(0);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    mixer.crossfader.set(1.0);

    // Not held back by "Confirm Stop?": the DJ asked for this pause.
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_FALSE(deck2.play.toBool());
    ControlObject::set(ConfigKey("[AutoDJ]", "live_mode"), 0.0);
}

TEST_F(CrossfaderPauseTest, AfterTheHoldTheNextTrackPlays) {
    startTwoTracks();
    m_pModel->togglePauseAfterRow(0);
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    mixer.crossfader.set(1.0);
    ASSERT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    // Turning TangoQ back on starts the cued next track, not the one the drag
    // cut off.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, _, _)).Times(testing::AnyNumber());
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_TRUE(deck2.play.toBool());
    EXPECT_FALSE(deck1.play.toBool());
    EXPECT_FALSE(m_pModel->isActivePauseAfterRow(0));
}

TEST_F(CrossfaderPauseTest, AfterTheHoldDraggingBackDoesNotChangeWhatPlaysNext) {
    startTwoTracks();
    const TrackId thirdId = addTrackToCollection(
            QStringLiteral("id3-test-data/cover-test-vbr.mp3"));
    ASSERT_TRUE(thirdId.isValid());
    // Adding a track rebuilds the queue, which re-cues the idle deck. It must
    // stay on the next track.
    EXPECT_CALL(*pProcessor,
            emitLoadTrackToPlayer(
                    testing::Property(&TrackPointer::get,
                            testing::Property(&Track::getId, m_nextId)),
                    QString("[Channel2]"),
                    false))
            .Times(testing::AnyNumber());
    m_pModel->appendTrack(thirdId);
    m_pModel->togglePauseAfterRow(0);
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    mixer.crossfader.set(1.0);
    ASSERT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    // While TangoQ is off the crossfader is the DJ's: dragging it back to the
    // deck that holds the cut-off track starts nothing and loads nothing.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, _, _)).Times(0);
    mixer.crossfader.set(-1.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_FALSE(deck1.play.toBool());
    EXPECT_FALSE(deck2.play.toBool());
    testing::Mock::VerifyAndClearExpectations(pProcessor.data());

    // Turning TangoQ on still starts the cued next track, brings the
    // crossfader over to it so it is heard, and cues the third track into the
    // deck that held the cut-off one.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor,
            emitLoadTrackToPlayer(
                    testing::Property(&TrackPointer::get,
                            testing::Property(&Track::getId, thirdId)),
                    QString("[Channel1]"),
                    false));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_TRUE(deck2.play.toBool());
    EXPECT_FALSE(deck1.play.toBool());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
}

TEST_F(CrossfaderPauseTest, DraggingAcrossAnUnmarkedTrackStartsTheNextOne) {
    startTwoTracks();

    // The drag also cues what follows into the deck it left. The queue ends
    // here, so that deck is cleared.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    mixer.crossfader.set(1.0);

    // Unchanged: the drag is "go to the next track now".
    EXPECT_FALSE(deck1.play.toBool());
    EXPECT_TRUE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
}

TEST_F(AutoDJProcessorTest, PauseAfter_StopsInsteadOfStartingNextTanda) {
    // A row marked "pause after" hands the floor over for an announcement. The
    // stop has to preempt the transition: waiting for the track to end would be
    // too late, because the next tanda is already playing by then.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack(testId);
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    deck2.slotLoadTrack(pTrack, false);
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pTrack);
    deck1.playposition.set(0.2);

    // Mark the row the playing track sits on. The cursor points at the next
    // track, so the playing one is just behind it.
    // A future-row mark must not change what the HUD says about this track.
    pAutoDJTableModel->togglePauseAfterRow(1);
    pProcessor->publishHudTimingForTest();
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_next_kind")));
    EXPECT_DOUBLE_EQ(
            70.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_countdown_seconds")));
    pAutoDJTableModel->togglePauseAfterRow(1);

    pAutoDJTableModel->togglePauseAfterRow(0);
    ASSERT_TRUE(pAutoDJTableModel->isPauseAfterRow(0));

    // Pause After counts to the actual stop at the end of this file. It must not
    // subtract the normal ten-second crossfade or imply that the next track will
    // start there.
    pProcessor->publishHudTimingForTest();
    EXPECT_DOUBLE_EQ(4.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_next_kind")));
    EXPECT_DOUBLE_EQ(
            80.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_countdown_seconds")));

    // Reaching the transition point must not start deck 2 or enter a fade.
    deck1.playposition.set(0.6);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_FALSE(deck2.play.toBool());
    // The next track stays cued, unlike the end-of-queue case which ejects it,
    // so continuing after the announcement is immediate.
    EXPECT_TRUE(deck2.getLoadedTrack() != nullptr);
    // One-shot: consumed as soon as it is claimed.
    EXPECT_FALSE(pAutoDJTableModel->isPauseAfterRow(0));
    EXPECT_TRUE(pAutoDJTableModel->isActivePauseAfterRow(0));
    pProcessor->publishHudTimingForTest();
    EXPECT_DOUBLE_EQ(4.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_next_kind")));
    EXPECT_DOUBLE_EQ(
            40.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_countdown_seconds")));

    QSignalSpy waiting(pProcessor.data(), &AutoDJProcessor::keepQueueWaiting);
    // The marked track plays out, and only then does Auto DJ stop.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    deck1.playposition.set(1.0);
    deck1.play.set(0.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    ASSERT_EQ(1, waiting.count());
    EXPECT_EQ(1, waiting.first().first().toInt());
    EXPECT_TRUE(pAutoDJTableModel->isActivePauseAfterRow(0));
    EXPECT_DOUBLE_EQ(3.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_next_kind")));
    EXPECT_DOUBLE_EQ(
            -1.0, ControlObject::get(ConfigKey("[AutoDJ]", "hud_countdown_seconds")));

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndTimeDelta_OverUnderAndOnTime) {
    const QDateTime start(QDate(2026, 9, 23), QTime(20, 0));
    const QTime target(23, 0);
    const QDate day(2026, 9, 23);

    EXPECT_EQ(252,
            AutoDJProcessor::endTimeDeltaSeconds(
                    start, target, QDateTime(day, QTime(23, 4, 12))));
    EXPECT_EQ(-180,
            AutoDJProcessor::endTimeDeltaSeconds(
                    start, target, QDateTime(day, QTime(22, 57))));
    EXPECT_EQ(0,
            AutoDJProcessor::endTimeDeltaSeconds(
                    start, target, QDateTime(day, QTime(23, 0))));
}

TEST_F(AutoDJProcessorTest, EndTimeDelta_TargetAfterMidnightIsTheComingOne) {
    // A 00:30 target set for a 21:00 start means the coming 00:30, whether the
    // projected end is still before midnight or already past it.
    const QDateTime start(QDate(2026, 9, 23), QTime(21, 0));
    const QTime target(0, 30);

    EXPECT_EQ(-1860,
            AutoDJProcessor::endTimeDeltaSeconds(start,
                    target,
                    QDateTime(QDate(2026, 9, 23), QTime(23, 59))));
    EXPECT_EQ(-1200,
            AutoDJProcessor::endTimeDeltaSeconds(start,
                    target,
                    QDateTime(QDate(2026, 9, 24), QTime(0, 10))));
    EXPECT_EQ(600,
            AutoDJProcessor::endTimeDeltaSeconds(start,
                    target,
                    QDateTime(QDate(2026, 9, 24), QTime(0, 40))));
}

TEST_F(AutoDJProcessorTest, EndTimeDelta_TargetBeforeStartMeansNextDay) {
    // A target earlier in the day than the start cannot be tonight's, so it is
    // tomorrow's. The set then reads as far under rather than hours over.
    const QDateTime start(QDate(2026, 9, 23), QTime(21, 0));
    EXPECT_EQ(-21 * 3600,
            AutoDJProcessor::endTimeDeltaSeconds(start,
                    QTime(20, 0),
                    QDateTime(QDate(2026, 9, 23), QTime(23, 0))));
}

TEST_F(AutoDJProcessorTest, PublishSetTiming_LengthAlwaysEndOnlyWhileRunning) {
    const ConfigKey lengthKey("[AutoDJ]", "hud_set_length_seconds");
    const ConfigKey endKey("[AutoDJ]", "hud_set_end_epoch_seconds");
    const ConfigKey deltaKey("[AutoDJ]", "hud_set_end_delta_seconds");
    const QTime target(23, 0);
    const QDateTime now(QDate(2026, 9, 23), QTime(21, 0));

    // Outside Tango mode there is nothing to show.
    pProcessor->publishSetTiming(target, now);
    EXPECT_DOUBLE_EQ(-1.0, ControlObject::get(lengthKey));
    EXPECT_DOUBLE_EQ(-1.0, ControlObject::get(endKey));

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());
    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack(testId);
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);
    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    // Stopped: the set length shows, the projected end does not.
    const mixxx::Duration total = pProcessor->getTotalSetDuration();
    ASSERT_GT(total.toIntegerMillis(), 0);
    pProcessor->publishSetTiming(target, now);
    EXPECT_DOUBLE_EQ(total.toDoubleSeconds(), ControlObject::get(lengthKey));
    EXPECT_DOUBLE_EQ(-1.0, ControlObject::get(endKey));

    // Running: the projected end is now plus the remaining set, and the delta
    // is measured against the target anchored to the session start.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    const QDateTime end = now.addMSecs(
            pProcessor->getRemainingSetDuration().toIntegerMillis());
    pProcessor->publishSetTiming(target, now);
    EXPECT_DOUBLE_EQ(end.toMSecsSinceEpoch() / 1000.0, ControlObject::get(endKey));
    EXPECT_DOUBLE_EQ(static_cast<double>(AutoDJProcessor::endTimeDeltaSeconds(
                             pProcessor->autoDJSessionStartDateTime(), target, end)),
            ControlObject::get(deltaKey));
    EXPECT_DOUBLE_EQ(total.toDoubleSeconds(), ControlObject::get(lengthKey));

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndOfQueue_StaysEnabledUntilLastTrackEnds) {
    // When the queue runs dry, Auto DJ looks for a successor at the moment the
    // last track *starts*. Stopping there would report the set as over while the
    // floor is still dancing, so it must stay enabled until that track ends.
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack();
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    deck2.slotLoadTrack(pTrack, false);

    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);

    deck2.fakeTrackLoadedEvent(pTrack);

    // Fade deck1 out and deck2 in.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));
    deck1.playposition.set(0.6);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());
    deck1.playposition.set(0.7);
    deck1.play.set(0.0);

    // Empty the queue, so the track now playing on deck2 is the last one. The
    // fade tests above leave a track in the queue because they load a different
    // track object onto the deck than the one they queued.
    pAutoDJTableModel->removeTrack(pAutoDJTableModel->index(0, 0));
    ASSERT_EQ(0, pAutoDJTableModel->rowCount());

    // Completing the fade asks for a successor for the freed deck. There is
    // none, so deck1 is ejected - but Auto DJ must stay enabled and idle,
    // because deck2 is still playing the last track.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    deck2.playposition.set(0.2);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Only when that last track actually finishes does Auto DJ stop.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));

    deck2.playposition.set(1.0);
    deck2.play.set(0.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
}

TEST_F(AutoDJProcessorTest, EndOfQueue_ManualPauseDoesNotStopAutoDJ) {
    // The final track can be paused and resumed by the DJ any number of times.
    // That must not be mistaken for the automatic end-of-set stop; only a real
    // end position should spend the pending stop and disable Auto DJ.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack(testId);
    pTrack->setDuration(100);
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_TRUE(ControlObject::get(ConfigKey("[AutoDJ]", "enabled")) > 0.0);
    EXPECT_TRUE(deck2.play.toBool());

    ::testing::Mock::VerifyAndClearExpectations(pProcessor.get());
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(_)).Times(::testing::AnyNumber());

    deck2.playposition.set(0.2);
    for (int i = 0; i < 3; ++i) {
        deck2.play.set(0.0);
        EXPECT_NE(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
        EXPECT_TRUE(ControlObject::get(ConfigKey("[AutoDJ]", "enabled")) > 0.0);
        deck2.play.set(1.0);
        EXPECT_TRUE(ControlObject::get(ConfigKey("[AutoDJ]", "enabled")) > 0.0);
    }

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndOfQueue_ResumesWhenTracksAreAppended) {
    // Tandas are built during a running set, so the queue legitimately runs dry
    // while a track is still playing and is refilled moments later. Staying
    // enabled lets the idle deck be reloaded, and the pending end-of-set stop
    // must be dropped - otherwise it fires the next time both decks are stopped
    // together, ending the set with tracks still queued.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack();
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    deck2.slotLoadTrack(pTrack, false);
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pTrack);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));
    deck1.playposition.set(0.6);
    deck1.playposition.set(0.7);
    deck1.play.set(0.0);

    // The queue runs dry while deck 2 plays on.
    pAutoDJTableModel->removeTrack(pAutoDJTableModel->index(0, 0));
    ASSERT_EQ(0, pAutoDJTableModel->rowCount());

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    deck2.playposition.set(0.4);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // The DJ appends the next tanda. Because Auto DJ is still enabled, the idle
    // deck is reloaded from the queue rather than the set being over.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    pAutoDJTableModel->appendTrack(testId);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Both decks stopped at once must no longer end the set: there is something
    // queued again, so the earlier end-of-set stop is spent.
    deck2.play.set(0.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndOfQueue_ResumingOntoTheLastTrackStaysEnabled) {
    // Resuming after an announcement pause routinely starts the very last track
    // in the queue: the DJ appends one track, the type boundary stops the set,
    // and pressing Auto DJ again picks that track up. The enable path used to
    // start it and then refuse with "queue is empty", because it looked for a
    // successor after the cursor had already moved past it. Auto DJ went dark
    // while the track played, and the crossfader was left on the other deck
    // because the bail-out happened before it was moved.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    // The state a pause leaves behind: the crossfader still favours the deck
    // that just finished, and the only queued track is cued on the other one.
    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack(testId);
    pTrack->setDuration(100);
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // The idle deck is ejected as the "end of Auto DJ" warning, exactly as the
    // mid-set dry-queue path does.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    // Enabled and audible, rather than switched off the moment it started.
    EXPECT_TRUE(ControlObject::get(ConfigKey("[AutoDJ]", "enabled")) > 0.0);
    EXPECT_TRUE(deck2.play.toBool());
    // And heard: the crossfader follows the deck that actually plays.
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());

    // The set ends when that track ends, not before.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    deck2.playposition.set(1.0);
    deck2.play.set(0.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndOfQueue_EnablingWithAnEmptyQueueStillRefuses) {
    // The counterpart to the test above: a deck the DJ started by hand does not
    // make an empty queue playable. Refusing is what tells them there is nothing
    // queued, and going ahead would eject the other deck under them.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);

    TrackPointer pTrack = newTestTrack();
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    ASSERT_EQ(0, pProcessor->getTableModel()->rowCount());

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    EXPECT_EQ(AutoDJProcessor::ADJ_QUEUE_EMPTY, pProcessor->toggleAutoDJ(true));
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, History_EachTrackTangoQStartsIsReportedOnce) {
    // The history logs every track TangoQ starts, so the processor reports
    // each one exactly once: when it starts, and not again when the DJ stops
    // and resumes the set while it keeps playing.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    const TrackId firstId = addTrackToCollection(kTrackLocationTest);
    const TrackId secondId = addTrackToCollection(
            QStringLiteral("id3-test-data/cover-test-jpg.mp3"));
    ASSERT_TRUE(firstId.isValid());
    ASSERT_TRUE(secondId.isValid());
    ASSERT_NE(firstId, secondId);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(firstId);
    pAutoDJTableModel->appendTrack(secondId);

    // The first track is cued on deck 2, as the queue leaves it.
    mixer.crossfader.set(-1.0);
    TrackPointer pFirst = newTestTrack(firstId);
    pFirst->setDuration(100);
    deck2.slotLoadTrack(pFirst, false);
    deck2.fakeTrackLoadedEvent(pFirst);

    QSignalSpy started(pProcessor.data(), &AutoDJProcessor::keepQueueTrackStarted);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    ASSERT_TRUE(deck2.play.toBool());

    ASSERT_EQ(1, started.count());
    EXPECT_EQ(firstId, started.at(0).at(0).value<TrackPointer>()->getId());

    // Stopping and resuming while the track plays on is the same play.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_EQ(1, started.count());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, History_ARepeatedTrackIsReportedEachTime) {
    // A cortina reused after every tanda is played again and again. Each play
    // is reported, unlike the stock history, which drops a track it logged
    // within the last few tracks.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    const TrackId repeatedId = addTrackToCollection(kTrackLocationTest);
    const TrackId otherId = addTrackToCollection(
            QStringLiteral("id3-test-data/cover-test-jpg.mp3"));
    ASSERT_TRUE(repeatedId.isValid());
    ASSERT_TRUE(otherId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(repeatedId);
    pAutoDJTableModel->appendTrack(otherId);
    pAutoDJTableModel->appendTrack(repeatedId);

    mixer.crossfader.set(-1.0);
    TrackPointer pRepeated = newTestTrack(repeatedId);
    pRepeated->setDuration(100);
    TrackPointer pOther = newTestTrack(otherId);
    pOther->setDuration(100);
    const double kSamplesPerSecond = kChannelCount * pRepeated->getSampleRate();

    // Start the repeated track on deck 1.
    deck1.slotLoadTrack(pRepeated, false);
    deck1.fakeTrackLoadedEvent(pRepeated);

    QSignalSpy started(pProcessor.data(), &AutoDJProcessor::keepQueueTrackStarted);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    ASSERT_TRUE(deck1.play.toBool());

    // The other track arrives on deck 2 and is faded in.
    deck2.slotLoadTrack(pOther, false);
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pOther);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));
    deck1.playposition.set(0.6);
    ASSERT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    deck1.playposition.set(0.7);
    deck1.play.set(0.0);
    deck2.playposition.set(0.2);
    ASSERT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // The repeated track comes back on deck 1 and is faded in again.
    deck1.slotLoadTrack(pRepeated, false);
    deck2.outroStartPos.set(60 * kSamplesPerSecond);
    deck2.outroEndPos.set(70 * kSamplesPerSecond);
    deck1.introStartPos.set(10 * kSamplesPerSecond);
    deck1.introEndPos.set(40 * kSamplesPerSecond);
    deck1.fakeTrackLoadedEvent(pRepeated);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_RIGHT_FADING));
    deck2.playposition.set(0.6);
    ASSERT_EQ(AutoDJProcessor::ADJ_RIGHT_FADING, pProcessor->getState());

    ASSERT_EQ(3, started.count());
    EXPECT_EQ(repeatedId, started.at(0).at(0).value<TrackPointer>()->getId());
    EXPECT_EQ(otherId, started.at(1).at(0).value<TrackPointer>()->getId());
    EXPECT_EQ(repeatedId, started.at(2).at(0).value<TrackPointer>()->getId());
    // Each play carries its own queue position, so a repeated track is
    // described with the tanda it was played in each time.
    EXPECT_EQ(1, started.at(0).at(1).toInt());
    EXPECT_EQ(2, started.at(1).at(1).toInt());
    EXPECT_EQ(3, started.at(2).at(1).toInt());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, History_ResettingTheSetIsReported) {
    // The history session lasts until the DJ resets the queue, so the reset
    // is reported. It only applies to a stopped Tango set.
    QSignalSpy reset(pProcessor.data(), &AutoDJProcessor::keepQueueSetReset);

    ControlObject::set(ConfigKey("[AutoDJ]", "reset_queue_state"), 1.0);
    EXPECT_EQ(0, reset.count()) << "not in Tango mode";

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    ControlObject::set(ConfigKey("[AutoDJ]", "reset_queue_state"), 1.0);
    EXPECT_EQ(1, reset.count());

    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndOfQueue_StopsEvenInLiveMode) {
    // LIVE mode holds a manual stop behind a confirmation so a stray button
    // press can't kill a running set. The end-of-set stop is not a stray press:
    // the queue has genuinely run out. Arming the guard here would leave Auto DJ
    // on after the set, because the DJ has no reason to confirm anything.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    ControlObject::set(ConfigKey("[AutoDJ]", "live_mode"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    mixer.crossfader.set(-1.0);
    TrackPointer pTrack = newTestTrack();
    pTrack->setDuration(100);
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));

    deck2.slotLoadTrack(pTrack, false);
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pTrack);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));
    deck1.playposition.set(0.6);
    deck1.playposition.set(0.7);
    deck1.play.set(0.0);

    pAutoDJTableModel->removeTrack(pAutoDJTableModel->index(0, 0));
    ASSERT_EQ(0, pAutoDJTableModel->rowCount());

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));
    deck2.playposition.set(0.4);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // The last track ends. Auto DJ must actually stop rather than arm the guard
    // and sit there waiting for a confirmation.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    deck2.playposition.set(1.0);
    deck2.play.set(0.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    ControlObject::set(ConfigKey("[AutoDJ]", "live_mode"), 0.0);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, EndOfQueue_LastCortinaKeepsFading) {
    // A set ending *on a cortina* is where the end-of-queue handling and Cortina
    // Fade meet. The cortina is only audible because maybeHandleCortinaFade()
    // ramps the crossfader in, and that only runs while Auto DJ is still enabled.
    // Its before-gap also stops the cortina deck on purpose and resumes it when
    // the gap elapses - a pause that must not be mistaken for the end of the set.
    config()->set(ConfigKey("[Auto DJ]", "CortinaFadeMode"), QString("1"));

    // Creating a new MockAutoDJProcessor will get each player from player
    // manager. Reset first so the new instance can recreate its COs.
    EXPECT_CALL(*pPlayerManager, getDeckBase(0)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(1)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(2)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(3)).Times(1);
    pProcessor.reset();
    pProcessor.reset(new MockAutoDJProcessor(nullptr,
            config(),
            pPlayerManager.data(),
            trackCollectionManager(),
            m_iAutoDJPlaylistId));

    // Cortina Fade is gated behind Tango (Keep Queue) mode.
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId cortinaId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(cortinaId.isValid());
    // The registry is a process-wide singleton, so undo this before returning.
    CortinaRegistry::instance().mark(cortinaId);

    mixer.crossfader.set(-1.0);
    // The last tanda track, playing on deck 1.
    TrackPointer pTanda = newTestTrack();
    pTanda->setDuration(100);
    deck1.slotLoadTrack(pTanda, true);
    deck1.fakeTrackLoadedEvent(pTanda);

    // The cortina is the only thing left in the queue.
    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(cortinaId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    EXPECT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Put the cortina on deck 2, carrying the id the registry knows about so
    // isCortina() recognises it.
    TrackPointer pCortina = newTestTrack(cortinaId);
    pCortina->setDuration(100);
    deck2.slotLoadTrack(pCortina, false);

    const double kSamplesPerSecond = kChannelCount * pTanda->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(70 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(40 * kSamplesPerSecond);
    deck2.fakeTrackLoadedEvent(pCortina);

    // Reaching the transition point hands off to the cortina. This takes the
    // no-flick path rather than a normal crossfade: the cortina starts, the
    // crossfader stays on the outgoing (silent) side, and the freed deck is
    // asked for a successor. The Keep Queue cursor has already advanced past the
    // cortina, so there is nothing left - the freed deck is ejected instead.
    // With a cortina incoming, calculateTransition() schedules the hand-off at
    // the outgoing track's last audible moment rather than at its outro cue, so
    // the tanda track plays out in full. Drive it to the end, not to the point a
    // normal crossfade would start.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    deck1.playposition.set(1.0);

    // The cortina is playing and Auto DJ must still be enabled. If it stopped
    // here, maybeHandleCortinaFade() could not run and the crossfader would stay
    // parked on the silent side - the last cortina would never be heard.
    EXPECT_TRUE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // The envelope's before-gap stops the cortina deck on purpose and resumes it
    // when the gap elapses. Auto DJ must survive that pause; treating it as the
    // end of the set would cancel the fade and strand the cortina silent.
    deck2.playposition.set(0.0);
    EXPECT_FALSE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    ASSERT_TRUE(QMetaObject::invokeMethod(
            pProcessor.get(), "slotCortinaGapElapsed", Qt::DirectConnection));
    EXPECT_TRUE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    ::testing::Mock::VerifyAndClearExpectations(pProcessor.get());
    deck1.fakeUnloadingTrackEvent(pTanda);

    // Once the final cortina has completed its audible window and after-gap,
    // there is no next tanda track to start, so Auto DJ should end the set.
    deck2.playposition.set(1.0);
    EXPECT_FALSE(deck2.play.toBool());
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_DISABLED));
    ASSERT_TRUE(QMetaObject::invokeMethod(
            pProcessor.get(), "slotCortinaGapElapsed", Qt::DirectConnection));
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());

    CortinaRegistry::instance().unmark(cortinaId);
    ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
}

TEST_F(AutoDJProcessorTest, FullIntroOutro_LongerOutro) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Pretend that track is 1 minute and 40 seconds long.
    pTrack->setDuration(100);
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);

    // Set intro + outro cues. Outro is 20 seconds long; intro is 10 seconds.
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(70 * kSamplesPerSecond);
    deck1.outroEndPos.set(90 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(20 * kSamplesPerSecond);

    // AutoDJProcessor calculates the transition when the newTrackLoaded signal
    // is emitted.
    deck2.fakeTrackLoadedEvent(pTrack);

    // The incoming track should be at intro start
    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Seek the outgoing track to where outro start cue is placed. It should not
    // be fading yet.
    deck1.playposition.set(0.7);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Seek the outgoing track to where the transition should start
    // outro end (90 s) - intro length (10 s)
    deck1.playposition.set(0.8);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    deck1.playposition.set(0.9);
    deck1.play.set(0.0);

    // Expect that we will transition into IDLE mode and request a track load on deck1.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Advance track to the point where crossfading should be over.
    deck2.playposition.set(0.2);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
}

TEST_F(AutoDJProcessorTest, FadeAtOutroStart_LongerIntro) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FadeAtOutroStart);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Pretend that track is 1 minute and 40 seconds long.
    pTrack->setDuration(100);
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);

    // Set intro + outro cues. Outro is 10 seconds long; intro is 20 seconds.
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(80 * kSamplesPerSecond);
    deck1.outroEndPos.set(90 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(30 * kSamplesPerSecond);

    // AutoDJProcessor calculates the transition when the newTrackLoaded signal
    // is emitted.
    deck2.fakeTrackLoadedEvent(pTrack);

    // The incoming track should be at intro start
    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Seek the outgoing track to where outro start cue is placed. It should
    // start fading.
    deck1.playposition.set(0.8);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Seek the outgoing track to where fading should end
    deck1.playposition.set(0.90);
    deck1.play.set(0.0);

    // Expect that we will transition into IDLE mode and request a track load on deck1.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Advance track to the point where crossfading should be over.
    deck2.playposition.set(0.3);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
}

TEST_F(AutoDJProcessorTest, FadeAtOutroStart_LongerOutro) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FadeAtOutroStart);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Pretend that track is 1 minute and 40 seconds long.
    pTrack->setDuration(100);
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);

    // Set intro + outro cues. Outro is 20 seconds long; intro is 10 seconds.
    const double kSamplesPerSecond = kChannelCount * pTrack->getSampleRate();
    deck1.outroStartPos.set(60 * kSamplesPerSecond);
    deck1.outroEndPos.set(80 * kSamplesPerSecond);
    deck2.introStartPos.set(10 * kSamplesPerSecond);
    deck2.introEndPos.set(20 * kSamplesPerSecond);

    // AutoDJProcessor calculates the transition when the newTrackLoaded signal
    // is emitted.
    deck2.fakeTrackLoadedEvent(pTrack);

    // The incoming track should be at intro start
    EXPECT_DOUBLE_EQ(0.1, deck2.playposition.get());

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Seek the outgoing track to where outro start cue is placed. It should
    // start fading.
    deck1.playposition.set(0.6);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Seek the outgoing track to where fading should end. The rest of the outro
    // should be cut off.
    deck1.playposition.set(0.7);
    deck1.play.set(0.0);

    // Expect that we will transition into IDLE mode and request a track load on deck1.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Advance track to the point where crossfading should be over.
    deck2.playposition.set(0.2);

    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
}

TEST_F(AutoDJProcessorTest, TransitionTimeLoadedFromConfig) {
    EXPECT_EQ(kDefaultTransitionTime, pProcessor->getTransitionTime());
    config()->set(ConfigKey("[Auto DJ]", "Transition"), QString("25"));
    // Creating a new MockAutoDJProcessor will get each player from player
    // manager.
    EXPECT_CALL(*pPlayerManager, getDeckBase(0)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(1)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(2)).Times(1);
    EXPECT_CALL(*pPlayerManager, getDeckBase(3)).Times(1);

    // We need to call reset *before* constructing a new MockAutoDJProcessor,
    // because otherwise the new object will try to create COs that already
    // exist because they were created by the previous instance.
    pProcessor.reset();
    pProcessor.reset(new MockAutoDJProcessor(nullptr,
            config(),
            pPlayerManager.data(),
            trackCollectionManager(),
            m_iAutoDJPlaylistId));
    EXPECT_EQ(25, pProcessor->getTransitionTime());
}

TEST_F(AutoDJProcessorTest, DecksPlayingWarning) {
    deck1.play.set(1);
    deck2.play.set(1);
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_BOTH_DECKS_PLAYING, err);
}

TEST_F(AutoDJProcessorTest, Decks34PlayingWarning) {
    deck3.play.set(1);
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_UNUSED_DECK_PLAYING, err);

    deck3.play.set(0);
    deck4.play.set(1);
    err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_UNUSED_DECK_PLAYING, err);
}

TEST_F(AutoDJProcessorTest, QueueEmpty) {
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_QUEUE_EMPTY, err);
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_DecksStopped) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // Need two tracks -- one to be loaded in the left deck and one to load in
    // the right deck.
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    // Expect that we switch into ADJ_ENABLE_P1LOADED first.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_ENABLE_P1LOADED));
    // Expect that we get a load-and-play signal for [Channel1].
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), true));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_ENABLE_P1LOADED, pProcessor->getState());
    // Sets crossfader left and deck 1 playing.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    // ADJ_ENABLE_P1LOADED logic does not set play directly. It waits for the
    // engine to load the track and set the deck playing.
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect that we transition to ADJ_IDLE.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    // Expect that we will receive a load call for [Channel2] after we get the
    // first playposition update from deck 1.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Pretend a track loaded successfully and that it is now playing. This
    // triggers a call to AutoDJProcessor::playerPlayChanged and
    // AutoDJProcessor::playerPlaypositionChanged. We should switch to ADJ_IDLE
    // and queue a track to deck 2.

    // Load the track and mark it playing (as the loadTrackToPlayer signal would
    // have connected to this eventually).
    TrackPointer pTrack = trackCollectionManager()->getTrackById(testId);
    deck1.slotLoadTrack(pTrack, true);

    // Signal that the request to load pTrack succeeded.
    deck1.fakeTrackLoadedEvent(pTrack);

    // Pretend the engine moved forward on the deck.
    deck1.playposition.set(0.1);

    // By now we will have transitioned to idle and requested a load to deck 2.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_DecksStopped_TrackLoadFails) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // Need three tracks -- one to be loaded in the left deck (failing to load),
    // one to load in the left deck (succeeding) and one to load in the right
    // deck (succeeding).
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    // Expect that we switch into ADJ_ENABLE_P1LOADED first.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_ENABLE_P1LOADED));
    // Expect that we get a load-and-play signal for [Channel1].
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), true));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_ENABLE_P1LOADED, pProcessor->getState());
    // Sets crossfader left.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    // ADJ_ENABLE_P1LOADED logic does not set play directly. It waits for the
    // engine to load the track and set the deck playing.
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Once the track load fails, we should get another load-and-play request
    // for Deck 1.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), true));

    // Load the track and mark it playing (as the loadTrackToPlayer signal would
    // have connected to this eventually).
    TrackPointer pTrack(newTestTrack(testId));
    deck1.slotLoadTrack(pTrack, true);

    // Signal that the request to load pTrack failed.
    deck1.fakeTrackLoadFailedEvent(pTrack);

    // Check that we are still in ADJ_ENABLE_P1LOADED mode since we haven't
    // received a playposition update from a successfully loaded track yet.
    EXPECT_EQ(AutoDJProcessor::ADJ_ENABLE_P1LOADED, pProcessor->getState());

    // Check the crossfader is the same.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());

    // The deck1 play state was cleared by the engine after the failure to
    // load. Check that the AutoDJProcessor didn't set either deck to playing.
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Now pretend that the follow-up load request succeeded.
    deck1.slotLoadTrack(pTrack, true);
    deck1.fakeTrackLoadedEvent(pTrack);

    // Expect that we will receive a load call for [Channel2] after we get the
    // first playposition update from deck 1.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Expect that we will switch into ADJ_IDLE.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    // Pretend the engine moved forward on the deck. This will request a track
    // load on deck 2 and put us in IDLE mode.
    deck1.playposition.set(0.1);

    // By now we will have transitioned to idle and requested a load to deck 2.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_DecksStopped_TrackLoadFailsRightDeck) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // Need three tracks -- one to be loaded in the left deck (succeeding), one
    // to load in the right deck (failing) and one to load in the right deck
    // (succeeding).
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    // Expect that we switch into ADJ_ENABLE_P1LOADED first.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_ENABLE_P1LOADED));
    // Expect that we get a load-and-play signal for [Channel1].
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), true));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_ENABLE_P1LOADED, pProcessor->getState());
    // Sets crossfader left.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    // ADJ_ENABLE_P1LOADED logic does not set play directly. It waits for the
    // engine to load the track and set the deck playing.
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Load the track and mark it playing (as the loadTrackToPlayer signal would
    // have connected to this eventually).
    TrackPointer pTrack(newTestTrack(testId));
    deck1.slotLoadTrack(pTrack, true);

    // Signal that the request to load pTrack to deck1 succeeded.
    deck1.fakeTrackLoadedEvent(pTrack);

    // Expect that we will switch into ADJ_IDLE.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));

    // Expect that we will receive a load call for [Channel2] after we get the
    // first playposition update from deck 1.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Pretend the engine moved forward on the deck. This will request a track
    // load on deck 2 and put us in IDLE mode.
    deck1.playposition.set(0.1);

    // Check that we are now in ADJ_IDLE mode.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Expect that we will receive another load call for [Channel2] after we get
    // the track load failed signal.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Now pretend that the deck2 load request failed.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadFailedEvent(pTrack);

    // Check that we are still in ADJ_IDLE mode.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the deck2 load request succeeded.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // Check that we are still in ADJ_IDLE mode and the left deck is playing.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_PlayingDeck1) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    // Arbitrary to check that it was unchanged.
    mixer.crossfader.set(0.2447);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    EXPECT_DOUBLE_EQ(-1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_PlayingDeck1_TrackLoadFailed) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    // Arbitrary to check that it was unchanged.
    mixer.crossfader.set(0.2447);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // The first track will fail to load and the second will succeed.
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(-1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // After the load failed signal we will receive another track load signal
    // for deck 2.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Pretend the track load fails.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadFailedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_PlayingDeck2) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Pretend a track is playing on deck 2.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck2.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck2.fakeTrackLoadedEvent(pTrack);

    // Arbitrary to check that it was unchanged.
    mixer.crossfader.set(0.2447);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, EnabledSuccess_PlayingDeck2_TrackLoadFailed) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Pretend a track is playing on deck 2.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck2.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck2.fakeTrackLoadedEvent(pTrack);

    // Arbitrary to check that it was unchanged.
    mixer.crossfader.set(0.2447);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // The first track will fail to load and the second will succeed.
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // After the load failed signal we will receive another track load signal
    // for deck 1.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Pretend the track load fails.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadFailedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, EnabledDisabledSuccess) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_ENABLE_P1LOADED, pProcessor->getState());

    err = pProcessor->toggleAutoDJ(false);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
}

TEST_F(AutoDJProcessorTest, FadeToDeck1_LoadOnDeck2_TrackLoadSuccess) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the right.
    mixer.crossfader.set(1.0);
    // Pretend a track is playing on deck 2.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck2.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck2.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // The first track is loaded into deck 1 and the second track is loaded into
    // deck 2 after we fade to deck 1.
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck1.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Expect that we will transition into RIGHT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_RIGHT_FADING));

    // Pretend the track is over (should trigger an instant-fade).
    deck2.playposition.set(1.0);

    EXPECT_EQ(AutoDJProcessor::ADJ_RIGHT_FADING, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    // Deck is still playing, because the crossfader is processed in the next audio
    // callback.
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Fake a final callback, normally in this case the engine
    // stops the deck
    deck2.playposition.set(9.9999);
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect that we will transition into IDLE mode and receive a track-load
    // request for deck 2 after deck 1 starts playing.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Now start deck1 playing.
    deck1.playposition.set(0.1);

    // Check we are in IDLE mode, the crossfader is fully left, and deck 1 is
    // playing.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend the track load request succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, FadeToDeck1_LoadOnDeck2_TrackLoadFailed) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the right.
    mixer.crossfader.set(1.0);
    // Pretend a track is playing on deck 2.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck2.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck2.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // The first track is loaded into deck 1, the second track is loaded into
    // deck 2 (fails) after we fade to deck 1, and the third is loaded into deck
    // 2 (succeeds).
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck1.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Expect that we will transition into RIGHT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_RIGHT_FADING));

    // Pretend the track is over (should trigger an instant-fade).
    deck2.playposition.set(1.0);

    EXPECT_EQ(AutoDJProcessor::ADJ_RIGHT_FADING, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    // Deck is still playing, because the crossfader is processed in the next audio
    // callback.
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Fake a final callback, normally in this case the engine
    // stops the deck
    deck2.playposition.set(9.9999);
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect that we will transition into IDLE mode and receive a track-load
    // request for deck 2 after deck 1 starts playing.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Now start deck1 playing.
    deck1.playposition.set(0.1);

    // Check we are in IDLE mode, the crossfader is fully left, and deck 1 is
    // playing.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect we will receive another track load request for deck 2 after we
    // fail the first request.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Pretend the track load request fails.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadFailedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend the second track load request succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, FadeToDeck2_LoadOnDeck1_TrackLoadSuccess) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // The first track is loaded into deck 2 and the second track is loaded into
    // deck 1 after we fade to deck 2.
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect that we will transition into LEFT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Pretend the track is over (should trigger an instant-fade).
    deck1.playposition.set(1.0);

    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    // Deck is still playing, because the crossfader is processed in the next audio
    // callback.
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Fake a final callback, normally in this case the engine
    // stops the deck
    deck1.playposition.set(9.9999);
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());

    // Expect that we will transition into IDLE mode and receive a track-load
    // request for deck 1 after deck 2 starts playing.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Now start deck2 playing.
    deck2.playposition.set(0.1);

    // Check we are in IDLE mode, the crossfader is fully right, and deck 2 is
    // playing.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Pretend the track load request succeeds.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, FadeToDeck2_LoadOnDeck1_TrackLoadFailed) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // The first track is loaded into deck 2, the second track is loaded into
    // deck 1 (fails) after we fade to deck 2, and the third is loaded into deck
    // 1 (succeeds).
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // No change to the crossfader or play states.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect that we will transition into LEFT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Pretend the track is over (should trigger an instant-fade).
    deck1.playposition.set(1.0);

    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    // Deck is still playing, because the crossfader is processed in the next audio
    // callback.
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Fake a final callback, normally in this case the engine
    // stops the deck
    deck1.playposition.set(9.9999);
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());

    // Expect that we will transition into IDLE mode and receive a track-load
    // request for deck 1 after deck 2 starts playing.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Now start deck2 playing.
    deck2.playposition.set(0.1);

    // Check we are in IDLE mode, the crossfader is fully right, and deck 2 is
    // playing.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Expect we will receive another track load request for deck 1 after we
    // fail the first request.
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Pretend the track load request fails.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadFailedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Pretend the track load request succeeds.
    deck1.slotLoadTrack(pTrack, false);
    deck1.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader, or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());
}


TEST_F(AutoDJProcessorTest, FadeToDeck2_Long_Transition) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FixedFullTrack);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // Set a long transition time
    // The test tracks are only 30s
    pProcessor->setTransitionTime(60);

    // We expect that fading starts at the middle of the track
    // And Auto-DJ should keep running

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Seek track to 45 % it should not fade
    deck1.playposition.set(0.45);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());

    // Expect that we will transition into LEFT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Seek track to 55 % it should fade
    deck1.playposition.set(0.55);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_LT(-1.0, mixer.crossfader.get());

    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Now start deck2 playing.
    deck2.playposition.set(0.1);

    // Seek track to End
    deck1.playposition.set(1.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
    // Deck is still playing, because the crossfader is processed in the next audio
    // callback.
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Fake a final callback, normally in this case the engine
    // stops the deck
    deck1.playposition.set(9.9999);
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());

    // Expect that we will transition into IDLE mode and receive a track-load
    // request for deck 1 after deck 2 starts playing.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    deck2.playposition.set(0.5);
}

TEST_F(AutoDJProcessorTest, FadeToDeck2_Pause_Transition) {
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FixedFullTrack);

    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Pretend that track is 2 minutes long.
    pTrack->setDuration(120);
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // The track should have been cued at 0.0.
    EXPECT_DOUBLE_EQ(0.0, deck2.playposition.get());

    // Pause transition. Set a negative transition time.
    pProcessor->setTransitionTime(-12);

    // changing the transition time does not re-cue the track
    // The user may has adjusted the cue-ing of the track manually in the mean time
    EXPECT_DOUBLE_EQ(0.0, deck2.playposition.get());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // The newly loaded track should have been seeked back by the trackSamples of transition.
    EXPECT_DOUBLE_EQ(-0.1, deck2.playposition.get());

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Expect that we will transition into LEFT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Seek track in deck1 to its end.
    deck1.playposition.set(1.0);

    // We should have transitioned into LEFT_FADING.
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    // Deck is still playing, because the crossfader is processed in the next audio
    // callback.
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());

    // Fake a final callback, normally in this case the engine
    // stops the deck
    deck1.play.set(0.0);

    // Expect that we will transition into IDLE mode and request a track load
    // on deck1.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false));

    // Advance track to the point where crossfading should be over.
    deck2.playposition.set(0.0);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(1.0, mixer.crossfader.get());
}

TEST_F(AutoDJProcessorTest, FadeToDeck2_SeekEnd) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Seek deck 2 to the very end 99 %
    deck2.playposition.set(0.99);

    // Expect that we will transition into LEFT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Seek track to 99.9 % it should fade
    // not 100 % because the final step is done by deck2
    deck1.playposition.set(0.999);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_LT(-1.0, mixer.crossfader.get());

    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(1.0, deck2.play.get());
}

TEST_F(AutoDJProcessorTest, FadeToDeck2_SeekBeforeTransition) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    // Crossfader starts on the left.
    mixer.crossfader.set(-1.0);
    // Pretend a track is playing on deck 1.
    TrackPointer pTrack = newTestTrack();
    // Load track and mark it playing.
    deck1.slotLoadTrack(pTrack, true);
    // Indicate the track loaded successfully.
    deck1.fakeTrackLoadedEvent(pTrack);

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    pAutoDJTableModel->appendTrack(testId);

    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_IDLE));
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel2]"), false));

    // Enable AutoDJ, we immediately transition into IDLE and request a track
    // load on deck2.
    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());

    // Pretend the track load succeeds.
    deck2.slotLoadTrack(pTrack, false);
    deck2.fakeTrackLoadedEvent(pTrack);

    // No change to the mode, crossfader or play states.
    EXPECT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    EXPECT_DOUBLE_EQ(1.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Play "to deck" near end
    deck2.play.set(1.0);
    deck2.playposition.set(0.95);

    // Expect that we will transition into LEFT_FADING mode.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_LEFT_FADING));

    // Seek track to 99.9 % it should fade
    // not 100 % because the final step is done by deck2
    deck1.playposition.set(0.999);
    EXPECT_EQ(AutoDJProcessor::ADJ_LEFT_FADING, pProcessor->getState());

    EXPECT_LT(-1.0, mixer.crossfader.get());

    EXPECT_DOUBLE_EQ(0.999, deck1.playposition.get());
    // We expect that the "to Deck" has been seeked to the beginning"
    EXPECT_DOUBLE_EQ(0, deck2.playposition.get());
}

TEST_F(AutoDJProcessorTest, TrackZeroLength) {
    TrackId testId = addTrackToCollection(kTrackLocationTest);
    ASSERT_TRUE(testId.isValid());

    PlaylistTableModel* pAutoDJTableModel = pProcessor->getTableModel();
    // Need two tracks -- one to be loaded in the left deck and one to load in
    // the right deck.
    pAutoDJTableModel->appendTrack(testId);
    pAutoDJTableModel->appendTrack(testId);

    // Expect that we switch into ADJ_ENABLE_P1LOADED first.
    EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(AutoDJProcessor::ADJ_ENABLE_P1LOADED));
    // Expect that we get a load-and-play signal for [Channel1].
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), true)).Times(2);

    AutoDJProcessor::AutoDJError err = pProcessor->toggleAutoDJ(true);
    EXPECT_EQ(AutoDJProcessor::ADJ_OK, err);
    EXPECT_EQ(AutoDJProcessor::ADJ_ENABLE_P1LOADED, pProcessor->getState());
    // Sets crossfader left and deck 1 playing.
    EXPECT_DOUBLE_EQ(-1.0, mixer.crossfader.get());
    // ADJ_ENABLE_P1LOADED logic does not set play directly. It waits for the
    // engine to load the track and set the deck playing.
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());

    // Pretend to load a faulty track with Duration = 0

    // Load the track and mark it playing (as the loadTrackToPlayer signal would
    // have connected to this eventually).
    TrackPointer pTrack(newTestTrack(testId));
    pTrack->setDuration(0);
    deck1.slotLoadTrack(pTrack, true);

    // Expect that the track is rejected an a new one is loaded
    // Signal that the request to load pTrack succeeded.
    deck1.fakeTrackLoadedEvent(pTrack);
}

// The skin's "Progress Pips" toggle is greyed out while the set has no tanda
// groupings, driven by [AutoDJ],hud_has_tanda_groupings. TandaQueueModel
// publishes it from the real span count via setHudHasTandaGroupings(); here we
// verify the control the skin binds to defaults to "no groupings" and flips
// 0<->1 as that setter is called.
TEST_F(AutoDJProcessorTest, HudHasTandaGroupingsControlReflectsGroupingState) {
    const ConfigKey key("[AutoDJ]", "hud_has_tanda_groupings");
    // No groupings exist at construction, so the pips option starts greyed.
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(key));

    // A grouping appears: the control goes true so the skin ungreys the option.
    pProcessor->setHudHasTandaGroupings(true);
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(key));

    // The last grouping is dissolved: the control goes false again.
    pProcessor->setHudHasTandaGroupings(false);
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(key));
}

// Moving tracks while a set runs (#76). The playing track is the one thing
// that cannot move; everything else can, and the cursor and pause marks must
// stay with the exact rows they belong to, even when a track is in the queue
// more than once (a reused cortina).

namespace {
const QStringList kQueueEditFiles = {
        QStringLiteral("id3-test-data/cover-test-png.mp3"),
        QStringLiteral("id3-test-data/cover-test-jpg.mp3"),
        QStringLiteral("id3-test-data/cover-test-vbr.mp3"),
        QStringLiteral("id3-test-data/artist.mp3"),
        QStringLiteral("id3-test-data/TOAL_TPE2.mp3"),
};
} // namespace

class QueueEditTest : public AutoDJProcessorTest {
  protected:
    // Queues `layout` (one letter per track, A..E, repeats allowed), plays the
    // first row on deck 1 and cues the second on deck 2.
    void startSet(const QString& layout) {
        ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 1.0);
        pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::FullIntroOutro);
        for (int i = 0; i < kQueueEditFiles.size(); ++i) {
            const TrackId id = addTrackToCollection(kQueueEditFiles[i]);
            ASSERT_TRUE(id.isValid());
            const QChar letter = QChar('A' + i);
            m_ids[letter] = id;
            m_names[id] = letter;
            m_tracks[letter] = newTestTrack(id);
            m_tracks[letter]->setDuration(100);
        }
        // As in TangoQ, where the queue shows its tango marks; pause marks
        // follow their rows only then.
        model()->setShowCortinaMarks(true);
        for (QChar c : layout) {
            model()->appendTrack(m_ids[c]);
        }
        EXPECT_CALL(*pProcessor, emitAutoDJStateChanged(_)).Times(::testing::AnyNumber());
        EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, _, _))
                .Times(::testing::AnyNumber())
                .WillRepeatedly([this](TrackPointer pTrack, const QString& group, bool) {
                    if (pTrack) {
                        m_loads << group + QStringLiteral(" <- ") +
                                        m_names.value(pTrack->getId(), '?');
                    }
                });
        mixer.crossfader.set(-1.0);
        deck1.slotLoadTrack(m_tracks[layout[0]], false);
        deck1.fakeTrackLoadedEvent(m_tracks[layout[0]]);
        ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
        deck2.slotLoadTrack(m_tracks[layout[1]], false);
        deck2.fakeTrackLoadedEvent(m_tracks[layout[1]]);
        m_loads.clear();
    }

    void TearDown() override {
        ControlObject::set(ConfigKey("[AutoDJ]", "keep_queue"), 0.0);
    }

    PlaylistTableModel* model() {
        return pProcessor->getTableModel();
    }

    QString queue() {
        QString letters;
        for (int row = 0; row < model()->rowCount(); ++row) {
            letters += m_names.value(model()->getTrackId(model()->index(row, 0)), '?');
        }
        return letters;
    }

    // Moves `fromRow` to just before `beforeRow`, or to the end for -1.
    void move(int fromRow, int beforeRow) {
        model()->moveTrack(model()->index(fromRow, 0),
                beforeRow < 0 ? QModelIndex() : model()->index(beforeRow, 0));
    }

    // The deck-2 load TangoQ asked for last, e.g. "B"; empty for none.
    QString lastCueRequest() const {
        for (auto it = m_loads.crbegin(); it != m_loads.crend(); ++it) {
            if (it->startsWith(QStringLiteral("[Channel2]"))) {
                return it->right(1);
            }
        }
        return {};
    }

    QHash<QChar, TrackId> m_ids;
    QHash<TrackId, QChar> m_names;
    QHash<QChar, TrackPointer> m_tracks;
    QStringList m_loads;
};

TEST_F(QueueEditTest, ACopyOfThePlayingTrackMovedAboveItDoesNotTakeTheCursor) {
    startSet(QStringLiteral("ABA"));
    move(2, 0); // the second A to the top
    ASSERT_EQ(QStringLiteral("AAB"), queue());
    // The playing A is now the second row; B is still next.
    EXPECT_EQ(2, pProcessor->activeKeepQueuePosition());
    EXPECT_NE(QStringLiteral("A"), lastCueRequest()) << "the playing track would repeat";
}

TEST_F(QueueEditTest, ACopyOfThePlayingTrackAddedAboveItDoesNotTakeTheCursor) {
    startSet(QStringLiteral("AB"));
    int insertedAt = -1;
    model()->addTracksWithTrackIds(model()->index(0, 0), {m_ids['A']}, &insertedAt);
    ASSERT_EQ(QStringLiteral("AAB"), queue());
    EXPECT_EQ(2, pProcessor->activeKeepQueuePosition());
    EXPECT_NE(QStringLiteral("A"), lastCueRequest()) << "the playing track would repeat";
}

TEST_F(QueueEditTest, APauseMarkStaysOnItsRowWhenACopyMovesAboveIt) {
    startSet(QStringLiteral("ABA"));
    model()->togglePauseAfterRow(0); // pause after the playing A
    move(2, 0);
    ASSERT_EQ(QStringLiteral("AAB"), queue());
    EXPECT_TRUE(model()->isPauseAfterRow(1));
    EXPECT_FALSE(model()->isPauseAfterRow(0));
}

TEST_F(QueueEditTest, ATrackDroppedBetweenThePlayingAndCuedTrackIsCuedInstead) {
    startSet(QStringLiteral("ABCD"));
    move(3, 1); // D before B
    ASSERT_EQ(QStringLiteral("ADBC"), queue());
    EXPECT_EQ(1, pProcessor->activeKeepQueuePosition());
    EXPECT_EQ(QStringLiteral("D"), lastCueRequest());
}

TEST_F(QueueEditTest, MovingTheCuedTrackCuesTheNewNextTrack) {
    startSet(QStringLiteral("ABCD"));
    move(1, -1); // B to the end
    ASSERT_EQ(QStringLiteral("ACDB"), queue());
    EXPECT_EQ(QStringLiteral("C"), lastCueRequest());
}

TEST_F(QueueEditTest, OnlyThePlayingRowIsFixed) {
    startSet(QStringLiteral("ABCD"));
    EXPECT_FALSE(pProcessor->canMoveQueueRow(0)) << "playing";
    EXPECT_TRUE(pProcessor->canMoveQueueRow(1)) << "cued";
    EXPECT_TRUE(pProcessor->canMoveQueueRow(3));

    // A stopped set has nothing playing, so everything moves.
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    EXPECT_TRUE(pProcessor->canMoveQueueRow(0));
}

// The playing track's row in the queue (#75, #104). It is one exact row, also
// when the track is in the queue more than once.
class PlayingRowTest : public QueueEditTest {
  protected:
    void showQueue() {
        m_pState = std::make_unique<TandaQueueState>(UserSettingsPointer());
        TrackIdList ids;
        for (int row = 0; row < model()->rowCount(); ++row) {
            ids << model()->getTrackId(model()->index(row, 0));
        }
        m_pState->restore(ids);
        m_pView = std::make_unique<TandaQueueModel>(
                model(), m_pState.get(), pProcessor.data());
    }

    void play(const QString& layout) {
        startSet(layout);
        ASSERT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
        ASSERT_DOUBLE_EQ(1.0, deck1.play.get());
        showQueue();
    }

    // Drags the crossfader over, which starts the cued track, and cues the
    // track TangoQ would load next on the deck that stopped.
    void dragTo(double crossfader, QChar nextCued) {
        FakeDeck& stopped = crossfader > 0 ? deck1 : deck2;
        mixer.crossfader.set(crossfader);
        stopped.slotLoadTrack(m_tracks[nextCued], false);
        stopped.fakeTrackLoadedEvent(m_tracks[nextCued]);
    }

    // The visible rows with the playing track's text color.
    QList<int> redRows() const {
        QList<int> rows;
        for (int row = 0; row < m_pView->rowCount(); ++row) {
            const auto brush = m_pView->index(row, 0)
                                       .data(Qt::ForegroundRole)
                                       .value<QBrush>();
            if (brush.color() == QColor(0xee, 0x44, 0x44)) {
                rows << row;
            }
        }
        return rows;
    }

    // The visible rows with the play marker.
    QList<int> markedRows() const {
        QList<int> rows;
        for (int row = 0; row < m_pView->rowCount(); ++row) {
            if (m_pView->index(row, m_pView->columnCount() - 1)
                            .data(TandaQueueModel::CurrentItemRole)
                            .toBool()) {
                rows << row;
            }
        }
        return rows;
    }

    void expectPlayingRows(const QList<int>& rows) {
        EXPECT_EQ(rows, redRows());
        EXPECT_EQ(rows, markedRows());
    }

    std::unique_ptr<TandaQueueState> m_pState;
    std::unique_ptr<TandaQueueModel> m_pView;
};

TEST_F(PlayingRowTest, OnlyThePlayingCopyIsHighlighted) {
    play(QStringLiteral("ABA"));
    expectPlayingRows({0});
}

TEST_F(PlayingRowTest, TheSecondCopyIsHighlightedWhenItPlays) {
    play(QStringLiteral("ABA"));
    dragTo(1.0, 'A');
    expectPlayingRows({1});
    dragTo(-1.0, 'B');
    expectPlayingRows({2});
}

TEST_F(PlayingRowTest, ATrackFollowedByItselfMovesTheHighlightAndRepaints) {
    play(QStringLiteral("AAB"));
    expectPlayingRows({0});
    QSignalSpy repaints(m_pView.get(), &QAbstractItemModel::dataChanged);
    dragTo(1.0, 'B');
    expectPlayingRows({1});
    bool oldRow = false;
    bool newRow = false;
    for (const auto& change : repaints) {
        if (!change.at(2).value<QVector<int>>().contains(Qt::ForegroundRole)) {
            continue;
        }
        const int top = change.at(0).toModelIndex().row();
        const int bottom = change.at(1).toModelIndex().row();
        oldRow = oldRow || (top <= 0 && bottom >= 0);
        newRow = newRow || (top <= 1 && bottom >= 1);
    }
    EXPECT_TRUE(oldRow);
    EXPECT_TRUE(newRow);
}

TEST_F(PlayingRowTest, CopiesInARowAreHighlightedInTurnAcrossTheSilentGap) {
    // While the test waits, PlayerInfo looks for the deck that is heard.
    std::vector<std::unique_ptr<ControlObject>> deckControls;
    for (int deck = 0; deck < 4; ++deck) {
        for (const auto& item : {QStringLiteral("pregain"), QStringLiteral("volume")}) {
            deckControls.push_back(std::make_unique<ControlObject>(
                    ConfigKey(PlayerManager::groupForDeck(deck), item)));
        }
    }
    play(QStringLiteral("AAAB"));
    pProcessor->setTransitionMode(AutoDJProcessor::TransitionMode::TandaTransition);
    pProcessor->setTandaGapSeconds(1);
    expectPlayingRows({0});

    const auto playToTheNextTrack = [this](FakeDeck& ending, FakeDeck& next, int row) {
        ending.playposition.set(1.0);
        ASSERT_DOUBLE_EQ(0.0, ending.play.get());
        ASSERT_DOUBLE_EQ(0.0, next.play.get());
        // In the gap, the track that just ended is still the current one.
        expectPlayingRows({row});
        QElapsedTimer waited;
        waited.start();
        while (next.play.get() == 0.0 && waited.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
        ASSERT_DOUBLE_EQ(1.0, next.play.get());
        expectPlayingRows({row + 1});
    };
    playToTheNextTrack(deck1, deck2, 0);
    // TangoQ cues the third copy on the deck that ended.
    deck1.playposition.set(0.0);
    deck1.slotLoadTrack(m_tracks['A'], false);
    deck1.fakeTrackLoadedEvent(m_tracks['A']);
    expectPlayingRows({1});
    playToTheNextTrack(deck2, deck1, 1);
}

TEST_F(PlayingRowTest, TheHighlightFollowsItsRowWhenACopyMovesAboveIt) {
    play(QStringLiteral("ABA"));
    move(2, 0);
    ASSERT_EQ(QStringLiteral("AAB"), queue());
    expectPlayingRows({1});
}

TEST_F(PlayingRowTest, APausedDeckKeepsTheHighlight) {
    play(QStringLiteral("ABA"));
    deck1.play.set(0.0);
    ASSERT_EQ(AutoDJProcessor::ADJ_IDLE, pProcessor->getState());
    expectPlayingRows({0});
}

TEST_F(PlayingRowTest, TurningTangoQOffKeepsTheHighlightUntilTheTrackStops) {
    play(QStringLiteral("ABA"));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    ASSERT_DOUBLE_EQ(1.0, deck1.play.get());
    expectPlayingRows({0});
    // A queue edit while it plays on.
    move(2, 0);
    expectPlayingRows({1});

    deck1.play.set(0.0);
    expectPlayingRows({});
    // Played again by hand: TangoQ did not start it.
    deck1.play.set(1.0);
    expectPlayingRows({});
}

TEST_F(PlayingRowTest, LoadingAnotherTrackAfterTurningOffEndsTheHighlight) {
    play(QStringLiteral("ABA"));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    deck1.slotLoadTrack(m_tracks['B'], true);
    deck1.fakeTrackLoadedEvent(m_tracks['B']);
    expectPlayingRows({});
}

TEST_F(PlayingRowTest, AnAnnouncementPauseKeepsTheHighlight) {
    play(QStringLiteral("ABA"));
    model()->togglePauseAfterRow(0);
    mixer.crossfader.set(1.0);
    ASSERT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    ASSERT_DOUBLE_EQ(0.0, deck1.play.get());
    expectPlayingRows({0});
    // The blinking pause line stays with it.
    EXPECT_TRUE(model()->isActivePauseAfterRow(0));
    // Also when the queue is edited during the announcement.
    move(2, 0);
    expectPlayingRows({1});
    EXPECT_TRUE(model()->isActivePauseAfterRow(1));

    // Continuing plays the cued track.
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    ASSERT_DOUBLE_EQ(1.0, deck2.play.get());
    expectPlayingRows({2});
}

TEST_F(PlayingRowTest, ATrackPlayedByHandIsNotHighlighted) {
    startSet(QStringLiteral("ABA"));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    deck1.play.set(0.0);
    ControlObject::set(ConfigKey("[AutoDJ]", "reset_queue_state"), 1.0);
    showQueue();
    deck2.play.set(1.0); // B
    expectPlayingRows({});
}

TEST_F(PlayingRowTest, ARecoveredSetIsNotHighlightedUntilItPlays) {
    startSet(QStringLiteral("ABA"));
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    deck1.play.set(0.0);
    deck1.slotEjectTrack(1.0);
    ASSERT_TRUE(pProcessor->restoreQueueEntry(2, false));
    showQueue();
    expectPlayingRows({});

    deck1.slotLoadTrack(m_tracks['A'], false);
    deck1.fakeTrackLoadedEvent(m_tracks['A']);
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(true));
    expectPlayingRows({2});
}

TEST_F(PlayingRowTest, ACollapsedTandaMarksItsHeader) {
    play(QStringLiteral("ABCD"));
    const QUuid tanda = m_pState->classify({1, 2}, TandaType::Tango);
    ASSERT_FALSE(tanda.isNull());
    // A new tanda is collapsed.
    ASSERT_TRUE(m_pView->isHeaderRow(0));
    EXPECT_EQ(QList<int>{0}, markedRows());
    ASSERT_TRUE(m_pState->setCollapsed(tanda, false));
    // The header and the track itself.
    EXPECT_EQ((QList<int>{0, 1}), markedRows());
}

TEST_F(PlayingRowTest, TheTandaOfThePlayingTrackStays) {
    play(QStringLiteral("ABCD"));
    const QUuid playing = m_pState->classify({1, 2}, TandaType::Tango);
    const QUuid next = m_pState->classify({3, 4}, TandaType::Vals);
    // Also collapsed, when its tracks have no rows.
    EXPECT_FALSE(m_pView->canMoveTanda(playing));
    EXPECT_TRUE(m_pView->canMoveTanda(next));
    ASSERT_TRUE(m_pState->setCollapsed(playing, false));
    EXPECT_FALSE(m_pView->canMoveTanda(playing));
    EXPECT_FALSE(m_pView->canMoveTanda(QUuid::createUuid()));
}

// The look of the playing row: a dark red band, a red bar, and larger bold text.
class PlayingRowLookTest : public PlayingRowTest {
  protected:
    const QColor kBand{0x4a, 0x14, 0x14};
    const QColor kRed{0xee, 0x44, 0x44};
    const QColor kOutline{0xf0, 0xf0, 0xf0};
    const QColor kSkinSelection{0x2c, 0x45, 0x4f};
    const QColor kSkinFocus{0x0c, 0x0c, 0x0c};

    // Puts the widget in a window with the rules the skins have.
    void wearSkin() {
        m_pWindow = std::make_unique<QWidget>();
        m_pWindow->setStyleSheet(QStringLiteral(
                "WTrackTableView { background-color: #0f0f0f; color: #d2d2d2;"
                " alternate-background-color: #0a0a0a;"
                " selection-color: #fff; selection-background-color: #2c454f; }"
                "WTrackTableView::item:selected { background-color: #2c454f; }"
                "WTrackTableView::item:!selected:focus { background-color: #0c0c0c;"
                " outline: 1px solid #fff; color: #fff; }"));
        m_pWindow->resize(700, 500);
        m_pWidget->setParent(m_pWindow.get());
        m_pWindow->show();
        m_pWidget->show();
        m_pWindow->activateWindow();
        ASSERT_TRUE(QTest::qWaitForWindowActive(m_pWindow.get()));
    }

    QColor background(int row, int column = 0) const {
        return m_pView->index(row, column)
                .data(Qt::BackgroundRole)
                .value<QBrush>()
                .color();
    }

    QFont fontOf(int row) const {
        return m_pView->index(row, 0).data(Qt::FontRole).value<QFont>();
    }

    void SetUp() override {
        PlayingRowTest::SetUp();
        resetStyle();
    }

    void TearDown() override {
        m_pWidget.reset();
        m_pWindow.reset();
        resetStyle();
        PlayingRowTest::TearDown();
    }

    PlayingRowStyle* style() {
        return PlayingRowStyle::shared(config());
    }

    // The style lives as long as the process.
    void resetStyle() {
        style()->setAnimation(PlayingRowAnimation::None);
        style()->setAnimationSpeed(1);
        style()->setDimPercent(0);
        style()->setAnimateTandaHeader(true);
        style()->setEnlargePercent(PlayingRowStyle::kDefaultEnlargePercent);
        style()->setReducedMotionForTest(false);
        SelectionStyle::shared(config())->setMode(SelectionStyle::Mode::Outline);
        SelectionStyle::shared(config())->setColor(SelectionStyle::defaultColor());
    }

    // Records which part of a widget is painted.
    class PaintedArea : public QObject {
      public:
        explicit PaintedArea(QWidget* pWidget)
                : m_pWidget(pWidget) {
            pWidget->installEventFilter(this);
        }
        bool eventFilter(QObject* pObject, QEvent* pEvent) override {
            if (pObject == m_pWidget && pEvent->type() == QEvent::Paint) {
                rect |= static_cast<QPaintEvent*>(pEvent)->rect();
            }
            return false;
        }
        QRect rect;

      private:
        QWidget* m_pWidget;
    };

    // Shows the queue in the widget the app uses.
    void showWidget() {
        m_pWidget = std::make_unique<WTandaQueueView>(nullptr, config(), nullptr, 1.0);
        QFont font = m_pWidget->font();
        font.setPointSizeF(20.0);
        m_pWidget->setTrackTableFont(font);
        m_pWidget->setTrackTableRowHeight(40);
        // loadTrackModel() needs a Library; this is what it calls.
        m_pWidget->setModel(m_pView.get());
        m_pWidget->resize(600, 400);
    }

    QList<int> rowHeights() const {
        QList<int> heights;
        for (int row = 0; row < m_pView->rowCount(); ++row) {
            heights << m_pWidget->rowHeight(row);
        }
        return heights;
    }

    // The color at the left edge of each row.
    QList<QColor> leftEdge() const {
        const QImage image = m_pWidget->viewport()->grab().toImage();
        const qreal scale = image.devicePixelRatio();
        QList<QColor> colors;
        for (int row = 0; row < m_pView->rowCount(); ++row) {
            const int y = m_pWidget->rowViewportPosition(row) + m_pWidget->rowHeight(row) / 2;
            colors << image.pixelColor(static_cast<int>(2 * scale), static_cast<int>(y * scale));
        }
        return colors;
    }

    // How much each row is dimmed, in percent.
    QList<int> dimming() const {
        QList<int> percents;
        for (int row = 0; row < m_pView->rowCount(); ++row) {
            percents << qRound(100 * m_pWidget->dimmingOfRow(row));
        }
        return percents;
    }

    // Whether the right edge of a row has the outline of the selection.
    bool isOutlined(int row) const {
        const int right = std::min(m_pWidget->viewport()->width(),
                                  m_pWidget->horizontalHeader()->length() -
                                          m_pWidget->horizontalHeader()->offset()) -
                1;
        const QImage image = m_pWidget->viewport()->grab().toImage();
        const qreal scale = image.devicePixelRatio();
        const int y = m_pWidget->rowViewportPosition(row) + m_pWidget->rowHeight(row) / 2;
        return image.pixelColor(static_cast<int>(right * scale),
                       static_cast<int>(y * scale)) == kOutline;
    }

    // How many pixels of a row have exactly this color.
    int pixels(int row, const QColor& color) const {
        const QImage image = m_pWidget->viewport()
                                     ->grab(QRect(0,
                                             m_pWidget->rowViewportPosition(row),
                                             m_pWidget->viewport()->width(),
                                             m_pWidget->rowHeight(row)))
                                     .toImage();
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                count += image.pixelColor(x, y) == color;
            }
        }
        return count;
    }

    TrackViewControls m_viewControls;
    std::unique_ptr<QWidget> m_pWindow;
    std::unique_ptr<WTandaQueueView> m_pWidget;
};

TEST_F(PlayingRowLookTest, TheBandCoversEveryCellOfThePlayingRowOnly) {
    play(QStringLiteral("ABA"));
    for (int column = 0; column < m_pView->columnCount(); ++column) {
        EXPECT_EQ(kBand, background(0, column)) << column;
        EXPECT_NE(kBand, background(1, column)) << column;
        EXPECT_NE(kBand, background(2, column)) << column;
    }
    EXPECT_TRUE(fontOf(0).bold());
    EXPECT_FALSE(fontOf(1).bold());
    EXPECT_FALSE(fontOf(2).bold());
}

TEST_F(PlayingRowLookTest, TheBandReplacesACortinasColorWhileItPlays) {
    play(QStringLiteral("ABC"));
    const int typeColumn = m_pView->columnCount() - 1;
    CortinaRegistry::instance().mark(m_ids['A']);
    CortinaRegistry::instance().mark(m_ids['C']);
    EXPECT_EQ(kBand, background(0));
    EXPECT_EQ(kRed, m_pView->index(0, 0).data(Qt::ForegroundRole).value<QBrush>().color());
    EXPECT_EQ(kRed, m_pView->index(0, typeColumn).data(Qt::ForegroundRole).value<QBrush>().color());
    EXPECT_EQ(QStringLiteral("c"), m_pView->index(0, typeColumn).data().toString());
    // One that waits keeps its color.
    EXPECT_TRUE(background(2).isValid());
    EXPECT_NE(kBand, background(2));
    CortinaRegistry::instance().unmark(m_ids['A']);
    CortinaRegistry::instance().unmark(m_ids['C']);
}

TEST_F(PlayingRowLookTest, TheRowIsTallerAndItsTextLarger) {
    play(QStringLiteral("AAB"));
    showWidget();
    EXPECT_EQ((QList<int>{46, 40, 40}), rowHeights());
    EXPECT_NEAR(23.0, fontOf(0).pointSizeF(), 0.01);

    dragTo(1.0, 'B');
    EXPECT_EQ((QList<int>{40, 46, 40}), rowHeights());

    // An edit rebuilds the list.
    model()->appendTrack(m_ids['C']);
    EXPECT_EQ((QList<int>{40, 46, 40, 40}), rowHeights());

    // The preferences change the size of every row.
    m_pWidget->setTrackTableRowHeight(60);
    EXPECT_EQ((QList<int>{60, 69, 60, 60}), rowHeights());
    QFont font = m_pWidget->font();
    font.setPointSizeF(10.0);
    m_pWidget->setTrackTableFont(font);
    EXPECT_NEAR(11.5, fontOf(1).pointSizeF(), 0.01);

    // Stopped: nothing stands out.
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    deck2.play.set(0.0);
    EXPECT_EQ((QList<int>{60, 60, 60, 60}), rowHeights());
}

TEST_F(PlayingRowLookTest, TheBarIsPaintedAtTheLeftEdge) {
    play(QStringLiteral("ABA"));
    showWidget();
    const QList<QColor> colors = leftEdge();
    EXPECT_EQ(kRed, colors.at(0));
    EXPECT_NE(kRed, colors.at(1));
    EXPECT_NE(kRed, colors.at(2));
}

TEST_F(PlayingRowLookTest, SelectedRowsKeepTheirColorsInAnOutline) {
    // A plays, B is a cortina, C and D are ordinary.
    play(QStringLiteral("ABCD"));
    CortinaRegistry::instance().mark(m_ids['B']);
    showWidget();
    wearSkin();
    const QColor cortina = background(1);
    EXPECT_GT(pixels(1, cortina), 1000);
    QList<int> nearBlack;
    for (const int row : {0, 1, 2}) {
        EXPECT_FALSE(isOutlined(row)) << row;
        nearBlack << pixels(row, kSkinFocus);
    }

    m_pWidget->selectAll();
    m_pWidget->setFocus();
    ASSERT_TRUE(m_pWidget->hasFocus());
    EXPECT_GT(pixels(0, kBand), 1000);
    EXPECT_GT(pixels(1, cortina), 1000);
    for (const int row : {0, 1, 2}) {
        EXPECT_TRUE(isOutlined(row)) << row;
        EXPECT_EQ(0, pixels(row, kSkinSelection)) << row;
        // The current cell, on screen.
        m_pWidget->selectionModel()->setCurrentIndex(
                m_pView->index(row, m_pWidget->columnAt(150)),
                QItemSelectionModel::NoUpdate);
        EXPECT_LE(pixels(row, kSkinFocus), nearBlack.at(row)) << row;
    }
    EXPECT_EQ(kRed, leftEdge().at(0));

    m_pWidget->selectRow(2);
    EXPECT_FALSE(isOutlined(1));
    EXPECT_TRUE(isOutlined(2));

    // The playing row breathes while it is selected.
    m_pWidget->selectRow(0);
    style()->setAnimation(PlayingRowAnimation::Breathe);
    ASSERT_TRUE(m_pWidget->showAnimationAt(1600));
    EXPECT_GT(pixels(0, QColor(0x7a, 0x1f, 0x1f)), 1000);
    CortinaRegistry::instance().unmark(m_ids['B']);
}

TEST_F(PlayingRowLookTest, SelectedRowsCanBeFilledWithAColor) {
    play(QStringLiteral("ABC"));
    showWidget();
    wearSkin();
    m_pWidget->selectAll();
    const QColor purple(0x40, 0x20, 0x90);
    SelectionStyle* pSelection = SelectionStyle::shared(config());
    pSelection->setColor(purple);
    pSelection->setMode(SelectionStyle::Mode::Filled);
    EXPECT_GT(pixels(1, purple), 1000);
    EXPECT_EQ(0, pixels(1, kSkinSelection));
    EXPECT_FALSE(isOutlined(1));
    // The playing row still keeps its band.
    EXPECT_GT(pixels(0, kBand), 1000);
    EXPECT_EQ(0, pixels(0, purple));
    EXPECT_TRUE(isOutlined(0));

    // The font size is set through the same style sheet.
    m_pWidget->setTrackTableFont(m_pWidget->font());
    EXPECT_GT(pixels(1, purple), 1000);

    pSelection->setMode(SelectionStyle::Mode::Outline);
    EXPECT_EQ(0, pixels(1, purple));
    EXPECT_TRUE(isOutlined(1));
}

TEST_F(PlayingRowLookTest, TheSpeedAppliesToEveryAnimation) {
    play(QStringLiteral("AB"));
    showWidget();
    m_pWidget->show();
    const int title = m_pView->summaryColumn();
    m_pWidget->setItemDelegateForColumn(
            title, m_pView->delegateForColumn(title, m_pWidget.get()));
    m_pWidget->setColumnWidth(title, 12);
    const auto titleAt = [&](qint64 elapsed) {
        EXPECT_TRUE(m_pWidget->showAnimationAt(elapsed));
        return m_pWidget->viewport()
                ->grab(m_pWidget->visualRect(m_pView->index(0, title)))
                .toImage();
    };
    for (const auto animation : {PlayingRowAnimation::Glide, PlayingRowAnimation::Scroll}) {
        style()->setAnimation(animation);
        style()->setAnimationSpeed(1);
        const QImage usual = titleAt(3200);
        const QImage start = titleAt(400);
        ASSERT_NE(start, usual);
        for (const int speed : {2, 4, 8}) {
            style()->setAnimationSpeed(speed);
            EXPECT_EQ(usual, titleAt(3200 / speed)) << speed;
        }
    }
    // One breath takes 3.2 seconds at 1x and is brightest halfway.
    style()->setAnimation(PlayingRowAnimation::Breathe);
    for (const int speed : {1, 2, 4, 8}) {
        style()->setAnimationSpeed(speed);
        ASSERT_TRUE(m_pWidget->showAnimationAt(1600 / speed));
        EXPECT_EQ(QColor(0x7a, 0x1f, 0x1f), background(0)) << speed;
    }
}

TEST_F(PlayingRowLookTest, TheSizeIsASetting) {
    play(QStringLiteral("AB"));
    showWidget();
    style()->setEnlargePercent(30);
    EXPECT_EQ((QList<int>{52, 40}), rowHeights());
    EXPECT_NEAR(26.0, fontOf(0).pointSizeF(), 0.01);
    style()->setEnlargePercent(0);
    EXPECT_EQ((QList<int>{40, 40}), rowHeights());
    EXPECT_NEAR(20.0, fontOf(0).pointSizeF(), 0.01);
    EXPECT_TRUE(fontOf(0).bold());
}

TEST_F(PlayingRowLookTest, WithoutAnAnimationNoTimerRuns) {
    play(QStringLiteral("AB"));
    showWidget();
    m_pWidget->show();
    EXPECT_FALSE(m_pWidget->isAnimationTimerActive());
    EXPECT_FALSE(m_pWidget->showAnimationAt(1600));
    style()->setAnimation(PlayingRowAnimation::Breathe);
    EXPECT_TRUE(m_pWidget->isAnimationTimerActive());
    style()->setAnimation(PlayingRowAnimation::None);
    EXPECT_FALSE(m_pWidget->isAnimationTimerActive());
}

TEST_F(PlayingRowLookTest, BreathingBrightensTheBandOfThePlayingRowOnly) {
    play(QStringLiteral("AB"));
    showWidget();
    m_pWidget->show();
    style()->setAnimation(PlayingRowAnimation::Breathe);
    const QColor other = background(1);
    ASSERT_TRUE(m_pWidget->showAnimationAt(0));
    EXPECT_EQ(QColor(0x3a, 0x10, 0x10), background(0));
    ASSERT_TRUE(m_pWidget->showAnimationAt(1600));
    EXPECT_EQ(QColor(0x7a, 0x1f, 0x1f), background(0));
    EXPECT_EQ(other, background(1));
}

TEST_F(PlayingRowLookTest, AnAnimationFrameRepaintsOnlyThePlayingRow) {
    play(QStringLiteral("ABC"));
    showWidget();
    m_pWidget->show();
    style()->setAnimation(PlayingRowAnimation::Breathe);
    QCoreApplication::processEvents();
    PaintedArea painted(m_pWidget->viewport());
    ASSERT_TRUE(m_pWidget->showAnimationAt(800));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
    ASSERT_FALSE(painted.rect.isEmpty());
    EXPECT_GE(painted.rect.top(), 0);
    EXPECT_LE(painted.rect.bottom(), m_pWidget->rowHeight(0) - 1);
}

TEST_F(PlayingRowLookTest, AnimationsStopWhenNothingShouldMove) {
    play(QStringLiteral("AB"));
    showWidget();
    m_pWidget->show();
    style()->setAnimation(PlayingRowAnimation::Breathe);
    ASSERT_TRUE(m_pWidget->showAnimationAt(1600));

    style()->setReducedMotionForTest(true);
    EXPECT_FALSE(m_pWidget->showAnimationAt(1600));
    EXPECT_EQ(kBand, background(0)) << "back to the still look";
    style()->setReducedMotionForTest(false);
    ASSERT_TRUE(m_pWidget->showAnimationAt(1600));

    m_pWidget->hide();
    EXPECT_FALSE(m_pWidget->showAnimationAt(1600));
    m_pWidget->show();
    ASSERT_TRUE(m_pWidget->showAnimationAt(1600));

    deck1.play.set(0.0);
    EXPECT_FALSE(m_pWidget->showAnimationAt(1600));
    EXPECT_EQ(kBand, background(0)) << "the band stays while the deck is paused";
}

TEST_F(PlayingRowLookTest, TheTitleMovesWhateverTheColumnWidth) {
    play(QStringLiteral("AB"));
    showWidget();
    m_pWidget->show();
    const int title = m_pView->summaryColumn();
    m_pWidget->setItemDelegateForColumn(
            title, m_pView->delegateForColumn(title, m_pWidget.get()));
    ASSERT_FALSE(m_pView->index(0, title).data().toString().isEmpty());
    for (const auto animation : {PlayingRowAnimation::Glide, PlayingRowAnimation::Scroll}) {
        style()->setAnimation(animation);
        m_pWidget->setColumnWidth(title, 500);
        EXPECT_TRUE(m_pWidget->showAnimationAt(3500));
        m_pWidget->setColumnWidth(title, 12);
        EXPECT_TRUE(m_pWidget->showAnimationAt(3500));
        EXPECT_EQ(kBand, background(0)) << "the band does not change";
    }
}

TEST_F(PlayingRowLookTest, TheOtherTandasAreDimmedMost) {
    // The tanda A B, the cortina C, and then the tanda D E.
    play(QStringLiteral("ABCDE"));
    showWidget();
    CortinaRegistry::instance().mark(m_ids['C']);
    const QUuid first = m_pState->classify({1, 2}, TandaType::Tango);
    const QUuid second = m_pState->classify({4, 5}, TandaType::Vals);
    ASSERT_TRUE(m_pState->setCollapsed(first, false));
    ASSERT_TRUE(m_pState->setCollapsed(second, false));
    // Header, A, B, C, header, D, E.
    ASSERT_EQ(7, m_pView->rowCount());
    EXPECT_EQ((QList<int>{0, 0, 0, 0, 0, 0, 0}), dimming()) << "off by default";

    style()->setDimPercent(60);
    EXPECT_EQ((QList<int>{21, 0, 21, 21, 60, 60, 60}), dimming());

    // The other tandas are painted darker, the playing row is not.
    const QImage dimmed = m_pWidget->viewport()->grab().toImage();
    EXPECT_GT(pixels(1, kBand), 1000);
    style()->setDimPercent(0);
    EXPECT_NE(dimmed, m_pWidget->viewport()->grab().toImage());
    style()->setDimPercent(60);

    m_pWidget->selectRow(5);
    EXPECT_EQ((QList<int>{21, 0, 21, 21, 60, 0, 60}), dimming()) << "selected";
    m_pWidget->clearSelection();

    // Collapsed, the header stands in for the playing track.
    ASSERT_TRUE(m_pState->setCollapsed(first, true));
    EXPECT_EQ((QList<int>{0, 21, 60, 60, 60}), dimming());

    // Nothing plays.
    ASSERT_EQ(AutoDJProcessor::ADJ_OK, pProcessor->toggleAutoDJ(false));
    deck1.play.set(0.0);
    EXPECT_EQ((QList<int>{0, 0, 0, 0, 0}), dimming());
    CortinaRegistry::instance().unmark(m_ids['C']);
}

TEST_F(PlayingRowLookTest, WhileACortinaPlaysTheNextTandaStaysClearer) {
    play(QStringLiteral("ABCD"));
    showWidget();
    CortinaRegistry::instance().mark(m_ids['A']);
    const QUuid tanda = m_pState->classify({2, 3}, TandaType::Tango);
    ASSERT_TRUE(m_pState->setCollapsed(tanda, false));
    style()->setDimPercent(60);
    // A plays, then the header, B and C, and D.
    EXPECT_EQ((QList<int>{0, 21, 21, 21, 60}), dimming());
    CortinaRegistry::instance().unmark(m_ids['A']);
}

TEST_F(PlayingRowLookTest, ACollapsedPlayingTandaMovesButItsArrowStays) {
    play(QStringLiteral("ABCD"));
    showWidget();
    m_pWidget->show();
    const int title = m_pView->summaryColumn();
    m_pWidget->setItemDelegateForColumn(
            title, m_pView->delegateForColumn(title, m_pWidget.get()));
    ASSERT_FALSE(m_pState->classify({1, 2}, TandaType::Tango).isNull());
    ASSERT_TRUE(m_pView->isHeaderRow(0));
    const auto cellAt = [&](qint64 elapsed) {
        EXPECT_TRUE(m_pWidget->showAnimationAt(elapsed));
        return m_pWidget->viewport()
                ->grab(m_pWidget->visualRect(m_pView->index(0, title)))
                .toImage();
    };
    // The arrow is painted in the first 18 pixels.
    const auto arrow = [](const QImage& cell) {
        return cell.copy(0, 0, static_cast<int>(18 * cell.devicePixelRatio()), cell.height());
    };
    // The font is a third larger on Windows, and the arrow needs room as well.
    for (const int width : {120, 500}) {
        m_pWidget->setColumnWidth(title, width);
        for (const auto animation : {PlayingRowAnimation::Glide, PlayingRowAnimation::Scroll}) {
            style()->setAnimation(animation);
            const QImage start = cellAt(0);
            const QImage later = cellAt(3500);
            EXPECT_NE(start, later) << width;
            EXPECT_EQ(arrow(start), arrow(later)) << width;
        }
    }
}

TEST_F(PlayingRowLookTest, TheWholePlayingTandaIsLarger) {
    // The tanda A B and the tanda C D.
    play(QStringLiteral("ABCD"));
    showWidget();
    const QUuid first = m_pState->classify({1, 2}, TandaType::Tango);
    const QUuid second = m_pState->classify({3, 4}, TandaType::Vals);
    ASSERT_TRUE(m_pState->setCollapsed(first, false));
    ASSERT_TRUE(m_pState->setCollapsed(second, false));
    // Header, A, B, header, C, D.
    EXPECT_EQ((QList<int>{46, 46, 46, 40, 40, 40}), rowHeights());
    for (const int row : {0, 1, 2}) {
        EXPECT_NEAR(23.0, fontOf(row).pointSizeF(), 0.01) << row;
    }
    // Only the playing track is bold and red.
    EXPECT_TRUE(fontOf(1).bold());
    EXPECT_FALSE(fontOf(2).bold());
    EXPECT_NE(kBand, background(2));

    // The next track of the tanda plays: A has played and stays large.
    dragTo(1.0, 'C');
    EXPECT_EQ((QList<int>{46, 46, 46, 40, 40, 40}), rowHeights());
    EXPECT_FALSE(fontOf(1).bold());
    EXPECT_NEAR(23.0, fontOf(1).pointSizeF(), 0.01);
    EXPECT_TRUE(fontOf(2).bold());

    // Then the next tanda.
    dragTo(-1.0, 'D');
    EXPECT_EQ((QList<int>{40, 40, 40, 46, 46, 46}), rowHeights());
    EXPECT_NEAR(23.0, fontOf(5).pointSizeF(), 0.01);
}

TEST_F(PlayingRowLookTest, TwoListsMoveTogether) {
    play(QStringLiteral("AB"));
    showWidget();
    m_pWidget->show();
    // The docked queue, which is opened later.
    WTandaQueueView docked(nullptr, config(), nullptr, 1.0);
    docked.setModel(m_pView.get());
    docked.resize(600, 400);
    const int title = m_pView->summaryColumn();
    const QList<WTandaQueueView*> views{m_pWidget.get(), &docked};
    for (WTandaQueueView* pView : views) {
        pView->setItemDelegateForColumn(title, m_pView->delegateForColumn(title, pView));
        pView->setColumnWidth(title, 1000);
    }
    const auto left = [&](const WTandaQueueView* pView) {
        const auto* pDelegate = qobject_cast<PlayingTitleDelegate*>(
                pView->itemDelegateForColumn(title));
        EXPECT_EQ(0, pDelegate->movingRow());
        const QList<double> lefts = pDelegate->movingLefts(
                m_pView->index(0, title), QRect(0, 0, 1000, 40));
        return lefts.first();
    };
    style()->setAnimation(PlayingRowAnimation::Scroll);
    style()->setAnimationSpeed(4);
    QTest::qWait(700);
    docked.show();
    QTest::qWait(500);
    // 200 pixels a second, and a frame may lie between the two.
    EXPECT_LT(left(m_pWidget.get()), -100.0);
    EXPECT_NEAR(left(m_pWidget.get()), left(&docked), 30.0);
}

TEST_F(PlayingRowLookTest, AnimatingTheTandaHeaderIsASetting) {
    play(QStringLiteral("ABCD"));
    showWidget();
    m_pWidget->show();
    const int title = m_pView->summaryColumn();
    m_pWidget->setItemDelegateForColumn(
            title, m_pView->delegateForColumn(title, m_pWidget.get()));
    const QUuid tanda = m_pState->classify({1, 2}, TandaType::Tango);
    ASSERT_TRUE(m_pView->isHeaderRow(0));
    for (const auto animation : {PlayingRowAnimation::Glide,
                 PlayingRowAnimation::Scroll,
                 PlayingRowAnimation::Breathe}) {
        style()->setAnimation(animation);
        style()->setAnimateTandaHeader(true);
        const QColor still = background(0);
        EXPECT_TRUE(m_pWidget->showAnimationAt(1600));
        style()->setAnimateTandaHeader(false);
        EXPECT_EQ(still, background(0));
        EXPECT_FALSE(m_pWidget->showAnimationAt(1600));
        EXPECT_EQ(still, background(0));

        // The track itself always is.
        ASSERT_TRUE(m_pState->setCollapsed(tanda, false));
        EXPECT_TRUE(m_pWidget->showAnimationAt(1600));
        ASSERT_TRUE(m_pState->setCollapsed(tanda, true));
    }
}

// Changes that TangoQ makes to a list that the DJ looks at.
class ExpandingListTest : public PlayingRowLookTest {
  protected:
    // Rows are 40 pixels high and the playing tanda is not larger. Seven rows
    // fit. The queue has 16 tracks.
    void showList() {
        style()->setEnlargePercent(0);
        play(QStringLiteral("ABCDABCDABCDABCD"));
        showWidget();
        m_pWidget->resize(600, 40 * 7 + 40);
        m_pWidget->show();
        m_pWidget->resize(600,
                m_pWidget->height() + 40 * 7 - m_pWidget->viewport()->height());
    }

    QUuid makeTanda(const QVector<int>& positions) {
        const QUuid id = m_pState->classify(positions, TandaType::Tango);
        EXPECT_FALSE(id.isNull());
        m_pState->setCollapsed(id, true);
        return id;
    }

    int top(int row) const {
        return m_pWidget->rowViewportPosition(row);
    }

    int bottom(int row) const {
        return top(row) + m_pWidget->rowHeight(row);
    }

    void showAtTop(int row) {
        m_pWidget->scrollTo(m_pView->index(row, 0), QAbstractItemView::PositionAtTop);
        ASSERT_EQ(0, top(row));
    }
};

TEST_F(ExpandingListTest, ATandaThatShowsExpandsWithoutScrolling) {
    showList();
    for (const auto mode : {QAbstractItemView::ScrollPerItem,
                 QAbstractItemView::ScrollPerPixel}) {
        m_pWidget->setVerticalScrollMode(mode);
        // At the lower edge, just below the list, and taller than the list.
        for (const QVector<int>& positions : {QVector<int>{7, 8, 9, 10},
                     QVector<int>{8, 9, 10},
                     QVector<int>{5, 6, 7, 8, 9, 10, 11, 12}}) {
            const QUuid tanda = makeTanda(positions);
            showAtTop(0);
            const int rows = m_pView->rowCount();
            m_pState->setCollapsedByTangoQ(tanda, false);
            EXPECT_EQ(rows + positions.size(), m_pView->rowCount());
            EXPECT_EQ(0, top(0));
            m_pState->ungroup(tanda);
        }
    }
}

TEST_F(ExpandingListTest, TheLastTandaExpandsWithoutScrolling) {
    showList();
    const QUuid tanda = makeTanda({13, 14, 15, 16});
    m_pWidget->scrollToBottom();
    ASSERT_TRUE(m_pView->isHeaderRow(12));
    ASSERT_EQ(m_pWidget->viewport()->height(), bottom(12));
    m_pState->setCollapsedByTangoQ(tanda, false);
    EXPECT_EQ(17, m_pView->rowCount());
    EXPECT_EQ(m_pWidget->viewport()->height(), bottom(12));
}

TEST_F(ExpandingListTest, TheRowsStayWhereTheDjLooksElsewhere) {
    showList();
    const QUuid tanda = makeTanda({1, 2, 3});
    // Row 5 is track 8.
    showAtTop(5);
    m_pState->setCollapsedByTangoQ(tanda, false);
    EXPECT_EQ(0, top(8));
    m_pState->setCollapsedByTangoQ(tanda, true);
    EXPECT_EQ(0, top(5));

    // A tanda far below.
    const QUuid farTanda = makeTanda({13, 14, 15, 16});
    showAtTop(0);
    m_pState->setCollapsedByTangoQ(farTanda, false);
    EXPECT_EQ(0, top(0));
}

TEST_F(ExpandingListTest, TheSelectionStays) {
    showList();
    const QUuid tanda = makeTanda({1, 2, 3});
    const QUuid other = makeTanda({4, 5});
    // Header, header, then track 6.
    m_pWidget->setCurrentIndex(m_pView->index(2, 1));
    m_pWidget->clearSelection();
    for (const int row : {1, 2}) {
        m_pWidget->selectionModel()->select(m_pView->index(row, 0),
                QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    m_pState->setCollapsedByTangoQ(tanda, false);
    QList<int> rows;
    const QModelIndexList selected = m_pWidget->selectionModel()->selectedRows();
    for (const QModelIndex& index : selected) {
        rows.append(index.row());
    }
    std::sort(rows.begin(), rows.end());
    EXPECT_EQ((QList<int>{4, 5}), rows);
    EXPECT_EQ(other, m_pView->tandaIdForRow(4));
    EXPECT_EQ(m_pView->index(5, 1), m_pWidget->currentIndex());

    // The tracks of a tanda that collapses are gone, and so is their selection.
    m_pWidget->clearSelection();
    m_pWidget->selectRow(1);
    m_pState->setCollapsedByTangoQ(tanda, true);
    EXPECT_TRUE(m_pWidget->selectionModel()->selectedRows().isEmpty());
}

TEST_F(PlayingRowLookTest, ACollapsedPlayingTandaBreathesInItsOwnColor) {
    play(QStringLiteral("ABCD"));
    showWidget();
    m_pWidget->show();
    ASSERT_FALSE(m_pState->classify({1, 2}, TandaType::Tango).isNull());
    const auto text = [this] {
        return m_pView->index(0, m_pView->summaryColumn())
                .data(Qt::ForegroundRole)
                .value<QBrush>()
                .color();
    };
    const QColor still = background(0);
    const QColor stillText = text();
    style()->setAnimation(PlayingRowAnimation::Breathe);
    ASSERT_TRUE(m_pWidget->showAnimationAt(0));
    const QColor dim = background(0);
    EXPECT_LT(dim.lightness(), still.lightness());
    EXPECT_LT(text().alphaF(), 0.7);
    ASSERT_TRUE(m_pWidget->showAnimationAt(1600));
    EXPECT_GT(background(0).lightness(), still.lightness());
    EXPECT_NEAR(still.hsvHueF(), background(0).hsvHueF(), 0.02);
    EXPECT_EQ(stillText, text());

    // Stopped, it looks as before.
    style()->setAnimation(PlayingRowAnimation::None);
    EXPECT_EQ(still, background(0));
    EXPECT_EQ(stillText, text());
}

TEST_F(PlayingRowLookTest, ACollapsedTandaStandsInForItsPlayingTrack) {
    play(QStringLiteral("ABCD"));
    showWidget();
    const QUuid tanda = m_pState->classify({1, 2}, TandaType::Tango);
    ASSERT_FALSE(tanda.isNull());
    // The header keeps its color, and gets the bar and the size.
    ASSERT_EQ(3, m_pView->rowCount());
    EXPECT_NE(kBand, background(0));
    EXPECT_EQ(kRed, leftEdge().at(0));
    EXPECT_EQ((QList<int>{46, 40, 40}), rowHeights());
    EXPECT_NEAR(23.0, fontOf(0).pointSizeF(), 0.01);

    // Expanded, the track itself has the bar and the whole tanda the size.
    ASSERT_TRUE(m_pState->setCollapsed(tanda, false));
    EXPECT_EQ((QList<int>{46, 46, 46, 40, 40}), rowHeights());
    EXPECT_NE(kRed, leftEdge().at(0));
    EXPECT_EQ(kRed, leftEdge().at(1));
    EXPECT_TRUE(fontOf(0).bold());
}

TEST_F(AutoDJProcessorTest, ResumeLoadsTheSelectedEntryWithoutPlaying) {
    pProcessor->lockTangoModeOn();
    const TrackId first = addTrackToCollection(kTrackLocationTest);
    const TrackId second = addTrackToCollection(kTrackLocationTest2);
    auto* model = pProcessor->getTableModel();
    model->appendTrack(first);
    model->appendTrack(second);
    EXPECT_CALL(*pProcessor, emitLoadTrackToPlayer(_, QString("[Channel1]"), false))
            .WillOnce(testing::Invoke([&](TrackPointer track, const QString&, bool) {
                EXPECT_EQ(second, track->getId());
                deck1.slotLoadTrack(track, false);
                deck1.playposition.set(0.52);
                deck1.fakeTrackLoadedEvent(track);
            }));
    QSignalSpy started(pProcessor.data(), &AutoDJProcessor::keepQueueTrackStarted);
    QSignalSpy restored(pProcessor.data(), &AutoDJProcessor::queueRestored);
    EXPECT_FALSE(pProcessor->restoreQueueEntry(2, true));
    EXPECT_TRUE(pProcessor->restoreQueueEntry(1, true));
    EXPECT_EQ(1, restored.count());
    EXPECT_EQ(AutoDJProcessor::ADJ_DISABLED, pProcessor->getState());
    EXPECT_DOUBLE_EQ(0.0, deck1.playposition.get());
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey("[AutoDJ]", "live_mode")));
    EXPECT_TRUE(started.isEmpty());
    EXPECT_DOUBLE_EQ(0.0, deck1.play.get());
    EXPECT_DOUBLE_EQ(0.0, deck2.play.get());
}
