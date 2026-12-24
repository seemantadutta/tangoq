#include "preferences/dialog/dlgprefautodj.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
#include <QTimeZone>
#include <algorithm>
#include <utility>
#endif

#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "library/autodj/playingrowstyle.h"
#include "library/autodj/tandacolorpalette.h"
#include "library/selectionstyle.h"
#include "moc_dlgprefautodj.cpp"

namespace {

constexpr std::array<TandaColorCategory, 6> kTandaColorCategories = {
        TandaColorCategory::Cortina,
        TandaColorCategory::Performance,
        TandaColorCategory::Tango,
        TandaColorCategory::Vals,
        TandaColorCategory::Milonga,
        TandaColorCategory::NuevoAlternative,
};
constexpr std::array<const char*, 6> kTandaColorObjectNames = {
        "Cortina",
        "Performance",
        "Tango",
        "Vals",
        "Milonga",
        "NuevoAlternative",
};

} // namespace

DlgPrefAutoDJ::DlgPrefAutoDJ(QWidget* pParent,
        UserSettingsPointer pConfig)
        : DlgPreferencePage(pParent),
          m_pConfig(pConfig),
          m_pCortinaLengthControl(nullptr),
          m_pAutoDJEnabledControl(nullptr),
          m_pPlayingRowStyle(PlayingRowStyle::shared(pConfig)),
          m_pSelectionStyle(SelectionStyle::shared(pConfig)),
          m_pTandaColorPalette(TandaColorPalette::shared(pConfig)) {
    setupUi(this);

    // The minimum available for randomly-selected tracks
    MinimumAvailableSpinBox->setValue(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "MinimumAvailable"), 20));
    connect(MinimumAvailableSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged),
            this,
            &DlgPrefAutoDJ::slotSetMinimumAvailable);

    // The auto-DJ replay-age for randomly-selected tracks
    RequeueIgnoreCheckBox->setChecked(m_pConfig->getValue(
            ConfigKey("[Auto DJ]", "UseIgnoreTime"), false));
    connect(RequeueIgnoreCheckBox,
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
            &QCheckBox::checkStateChanged,
#else
            &QCheckBox::stateChanged,
#endif
            this,
            &DlgPrefAutoDJ::slotToggleRequeueIgnore);
    /// TODO: Once we require at least Qt 6.7, remove this `setTimeZone` call
    /// and uncomment the corresponding declarations in the UI file instead.
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    RequeueIgnoreTimeEdit->setTimeZone(QTimeZone::LocalTime);
#else
    RequeueIgnoreTimeEdit->setTimeSpec(Qt::LocalTime);
#endif
    RequeueIgnoreTimeEdit->setTime(
            QTime::fromString(
                    m_pConfig->getValue(
                            ConfigKey("[Auto DJ]", "IgnoreTime"), "23:59"),
                    RequeueIgnoreTimeEdit->displayFormat()));
    RequeueIgnoreTimeEdit->setEnabled(
            RequeueIgnoreCheckBox->checkState() == Qt::Checked);
    connect(RequeueIgnoreTimeEdit,
            &QTimeEdit::timeChanged,
            this,
            &DlgPrefAutoDJ::slotSetRequeueIgnoreTime);

    // Auto DJ random enqueue
    RandomQueueCheckBox->setChecked(m_pConfig->getValue(
            ConfigKey("[Auto DJ]", "EnableRandomQueue"), false));
    // 5-arbitrary
    RandomQueueMinimumSpinBox->setValue(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "RandomQueueMinimumAllowed"), 5));
    // "[Auto DJ], Requeue" is set by 'Repeat Playlist' toggle in DlgAutoDj GUI.
    // If it's checked un-check 'Random Queue'
    slotConsiderRepeatPlaylistState(
            m_pConfig->getValue<bool>(ConfigKey("[Auto DJ]", "Requeue")));
    slotToggleRandomQueue(
            m_pConfig->getValue<bool>(
                    ConfigKey("[Auto DJ]", "EnableRandomQueue"))
                    ? Qt::Checked
                    : Qt::Unchecked);
    // Be ready to enable and modify the minimum number and un/check the checkbox
    connect(RandomQueueCheckBox,
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
            &QCheckBox::checkStateChanged,
#else
            &QCheckBox::stateChanged,
#endif
            this,
            &DlgPrefAutoDJ::slotToggleRandomQueue);
    connect(RandomQueueMinimumSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged),
            this,
            &DlgPrefAutoDJ::slotSetRandomQueueMin);

    // Tango DJ mode is hardcoded on in this build (see AutoDJProcessor), so there
    // is no enable/disable control here. The cortina settings below still apply.

    // Re-queue and random-track addition are stock Auto DJ behaviours the Tango
    // cursor queue never uses: it plays in order and stops at the end. Hide those
    // sections in this tango-only build. The controls above are still wired up so
    // the stock logic is intact and cleanly revertible.
    RequeueOptions->hide();
    AddRandomOptions->hide();

    // Default cortina length, used only to estimate the Tango set length / end
    // time (cortinas are faded out manually, so only this budget is counted).
    int cortinaLength =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaLength"), 45);
    CortinaLengthSpinBox->setValue(cortinaLength);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaLengthBuff"), cortinaLength);
    connect(CortinaLengthSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged),
            this,
            &DlgPrefAutoDJ::slotSetCortinaLength);
    // The cortina length can also be nudged live from the Auto DJ toolbar. Mirror
    // those changes into this (stop-only) field so it always shows the current
    // value, even while greyed out during a running set.
    m_pCortinaLengthControl = new ControlProxy(
            ConfigKey("[AutoDJ]", "cortina_length"), this);
    m_pCortinaLengthControl->connectValueChanged(this, [this](double v) {
        const int seconds = static_cast<int>(v);
        if (CortinaLengthSpinBox->value() != seconds) {
            CortinaLengthSpinBox->setValue(seconds);
        }
    });
    // Lock the cortina timing controls the moment a set starts and unlock them
    // when it stops, even if the preferences dialog was already open. Without
    // this, the stop-only gating was applied only on dialog show.
    m_pAutoDJEnabledControl = new ControlProxy(
            ConfigKey("[AutoDJ]", "enabled"), this);
    m_pAutoDJEnabledControl->connectValueChanged(this, [this](double) {
        updateCortinaControlsEnabled();
    });

    // Cortina transition mode: 0 = hard cut (current; cortina starts at full and
    // is faded out manually), 1 = Cortina Fade (the engine fades the cortina in
    // and out automatically over the times below).
    int cortinaFadeMode =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaFadeMode"), 0);
    CortinaFadeModeComboBox->setCurrentIndex(cortinaFadeMode);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeModeBuff"), cortinaFadeMode);
    connect(CortinaFadeModeComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            &DlgPrefAutoDJ::slotSetCortinaFadeMode);

    // Cortina fade-in (X) and fade-out (Z); the hold time Y = cortina length - X
    // - Z is derived and shown read-only.
    int cortinaFadeIn =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaFadeIn"), 5);
    CortinaFadeInSpinBox->setValue(cortinaFadeIn);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeInBuff"), cortinaFadeIn);
    connect(CortinaFadeInSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged),
            this,
            &DlgPrefAutoDJ::slotSetCortinaFadeIn);

    int cortinaFadeOut =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaFadeOut"), 5);
    CortinaFadeOutSpinBox->setValue(cortinaFadeOut);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeOutBuff"), cortinaFadeOut);
    connect(CortinaFadeOutSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged),
            this,
            &DlgPrefAutoDJ::slotSetCortinaFadeOut);

    // Cortina fade-envelope overlay visibility (default on). Purely visual, so
    // unlike the other cortina fade settings it can be changed while running.
    bool showFadeEnvelope =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "ShowFadeEnvelope"), 1) == 1;
    ShowFadeEnvelopeCheckBox->setChecked(showFadeEnvelope);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "ShowFadeEnvelopeBuff"),
            showFadeEnvelope ? 1 : 0);
    connect(ShowFadeEnvelopeCheckBox,
            &QCheckBox::toggled,
            this,
            &DlgPrefAutoDJ::slotSetShowFadeEnvelope);

    updateCortinaHoldLabel();
    updateCortinaFadeEnabled();

    setupTandaColorEditors();
    loadTandaColors();
    setupSelectionEditors();
    loadSelectionStyle();
    setupPlayingRowEditors();
    loadPlayingRowStyle();
    alignForms({m_pSelectionModeComboBox->parentWidget(),
            m_pPlayingRowSizeSpinBox->parentWidget()});

    setScrollSafeGuardForAllInputWidgets(this);
}

void DlgPrefAutoDJ::alignForms(const QList<QWidget*>& groups) {
    // macOS aligns the labels to the right and centers each form.
    QList<QWidget*> labels;
    int width = 0;
    for (const QWidget* pGroup : groups) {
        auto* pForm = qobject_cast<QFormLayout*>(pGroup->layout());
        VERIFY_OR_DEBUG_ASSERT(pForm) {
            continue;
        }
        pForm->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        pForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        for (int row = 0; row < pForm->rowCount(); ++row) {
            const QLayoutItem* pItem = pForm->itemAt(row, QFormLayout::LabelRole);
            if (pItem && pItem->widget()) {
                labels.append(pItem->widget());
                width = std::max(width, pItem->widget()->sizeHint().width());
            }
        }
    }
    // The same label width everywhere, so the controls line up, too.
    for (QWidget* pLabel : std::as_const(labels)) {
        pLabel->setMinimumWidth(width);
    }
}

void DlgPrefAutoDJ::setupSelectionEditors() {
    auto* pGroup = new QGroupBox(tr("Selected Tracks"), this);
    pGroup->setObjectName(QStringLiteral("SelectionGroup"));
    auto* pForm = new QFormLayout(pGroup);

    m_pSelectionModeComboBox = new QComboBox(pGroup);
    m_pSelectionModeComboBox->setObjectName(QStringLiteral("SelectionModeComboBox"));
    m_pSelectionModeComboBox->addItem(
            tr("Outline"), static_cast<int>(SelectionStyle::Mode::Outline));
    m_pSelectionModeComboBox->addItem(
            tr("Filled with a color"), static_cast<int>(SelectionStyle::Mode::Filled));
    m_pSelectionModeComboBox->setToolTip(
            tr("How selected tracks look in the TangoQ queue, playlists and the "
               "library. The playing track always has an outline."));
    pForm->addRow(tr("Highlight"), m_pSelectionModeComboBox);

    m_pSelectionColorButton = new QPushButton(pGroup);
    m_pSelectionColorButton->setObjectName(QStringLiteral("SelectionColorButton"));
    m_pSelectionColorButton->setMinimumWidth(86);
    pForm->addRow(tr("Highlight color"), m_pSelectionColorButton);

    connect(m_pSelectionModeComboBox,
            &QComboBox::currentIndexChanged,
            this,
            &DlgPrefAutoDJ::updateSelectionEditors);
    connect(m_pSelectionColorButton, &QPushButton::clicked, this, [this]() {
        const QColor selected = QColorDialog::getColor(
                m_selectionColor, this, tr("Choose highlight color"));
        if (selected.isValid()) {
            m_selectionColor = selected;
            updateSelectionEditors();
        }
    });

    AutoDJGridLayout->insertWidget(1, pGroup);
}

void DlgPrefAutoDJ::loadSelectionStyle() {
    m_selectionColor = m_pSelectionStyle->color();
    m_pSelectionModeComboBox->setCurrentIndex(m_pSelectionModeComboBox->findData(
            static_cast<int>(m_pSelectionStyle->mode())));
    updateSelectionEditors();
}

void DlgPrefAutoDJ::updateSelectionEditors() {
    m_pSelectionColorButton->setEnabled(
            m_pSelectionModeComboBox->currentData().toInt() ==
            static_cast<int>(SelectionStyle::Mode::Filled));
    showColorOnButton(m_pSelectionColorButton, m_selectionColor);
}

void DlgPrefAutoDJ::setupPlayingRowEditors() {
    auto* pGroup = new QGroupBox(tr("Playing Track"), this);
    pGroup->setObjectName(QStringLiteral("PlayingRowGroup"));
    auto* pForm = new QFormLayout(pGroup);

    m_pPlayingRowSizeSpinBox = new QSpinBox(pGroup);
    m_pPlayingRowSizeSpinBox->setObjectName(QStringLiteral("PlayingRowSizeSpinBox"));
    m_pPlayingRowSizeSpinBox->setRange(0, PlayingRowStyle::kMaxEnlargePercent);
    m_pPlayingRowSizeSpinBox->setSingleStep(5);
    m_pPlayingRowSizeSpinBox->setSuffix(tr("% larger"));
    m_pPlayingRowSizeSpinBox->setToolTip(
            tr("How much larger the tanda that plays is than the rest of the "
               "TangoQ queue."));
    pForm->addRow(tr("Playing tanda size"), m_pPlayingRowSizeSpinBox);

    m_pExpandPlayingTandaCheckBox =
            new QCheckBox(tr("Expand a collapsed tanda while it plays"), pGroup);
    m_pExpandPlayingTandaCheckBox->setObjectName(
            QStringLiteral("ExpandPlayingTandaCheckBox"));
    m_pExpandPlayingTandaCheckBox->setToolTip(
            tr("TangoQ collapses the tanda again when it ends. A tanda that "
               "you expand or collapse yourself stays that way."));
    pForm->addRow(m_pExpandPlayingTandaCheckBox);

    m_pPlayingRowAnimationComboBox = new QComboBox(pGroup);
    m_pPlayingRowAnimationComboBox->setObjectName(
            QStringLiteral("PlayingRowAnimationComboBox"));
    m_pPlayingRowAnimationComboBox->addItem(
            tr("None"), static_cast<int>(PlayingRowAnimation::None));
    m_pPlayingRowAnimationComboBox->addItem(
            tr("Glide back and forth"), static_cast<int>(PlayingRowAnimation::Glide));
    m_pPlayingRowAnimationComboBox->addItem(
            tr("Scroll in one direction"), static_cast<int>(PlayingRowAnimation::Scroll));
    m_pPlayingRowAnimationComboBox->addItem(
            tr("Breathe"), static_cast<int>(PlayingRowAnimation::Breathe));
    pForm->addRow(tr("Playing track animation"), m_pPlayingRowAnimationComboBox);

    m_pPlayingRowSpeedComboBox = new QComboBox(pGroup);
    m_pPlayingRowSpeedComboBox->setObjectName(
            QStringLiteral("PlayingRowSpeedComboBox"));
    for (const int speed : {1, 2, 4, 8}) {
        m_pPlayingRowSpeedComboBox->addItem(tr("%1x").arg(speed), speed);
    }
    pForm->addRow(tr("Animation speed"), m_pPlayingRowSpeedComboBox);

    m_pPlayingRowHeaderCheckBox =
            new QCheckBox(tr("Animate the header of a collapsed tanda too"), pGroup);
    m_pPlayingRowHeaderCheckBox->setObjectName(
            QStringLiteral("PlayingRowHeaderCheckBox"));
    pForm->addRow(m_pPlayingRowHeaderCheckBox);
    connect(m_pPlayingRowAnimationComboBox,
            &QComboBox::currentIndexChanged,
            this,
            &DlgPrefAutoDJ::updatePlayingRowEditorsEnabled);
    updatePlayingRowEditorsEnabled();

    auto* pHelpLabel = new QLabel(
            tr("Glide and Scroll move the title of the playing track. "
               "Nothing moves when your system is set to reduce motion."),
            pGroup);
    pHelpLabel->setWordWrap(true);
    pForm->addRow(pHelpLabel);

    // Below the cortina controls, above the colors.
    AutoDJGridLayout->insertWidget(1, pGroup);
}

void DlgPrefAutoDJ::updatePlayingRowEditorsEnabled() {
    const bool animated = m_pPlayingRowAnimationComboBox->currentData().toInt() !=
            static_cast<int>(PlayingRowAnimation::None);
    m_pPlayingRowSpeedComboBox->setEnabled(animated);
    m_pPlayingRowHeaderCheckBox->setEnabled(animated);
}

void DlgPrefAutoDJ::loadPlayingRowStyle() {
    m_pPlayingRowSpeedComboBox->setCurrentIndex(
            m_pPlayingRowSpeedComboBox->findData(m_pPlayingRowStyle->animationSpeed()));
    m_pPlayingRowSizeSpinBox->setValue(m_pPlayingRowStyle->enlargePercent());
    m_pPlayingRowHeaderCheckBox->setChecked(m_pPlayingRowStyle->animateTandaHeader());
    m_pExpandPlayingTandaCheckBox->setChecked(m_pPlayingRowStyle->expandPlayingTanda());
    m_pPlayingRowAnimationComboBox->setCurrentIndex(
            m_pPlayingRowAnimationComboBox->findData(
                    static_cast<int>(m_pPlayingRowStyle->animation())));
}

void DlgPrefAutoDJ::setupTandaColorEditors() {
    auto* pColorGroup = new QGroupBox(tr("Tanda Colors"), this);
    pColorGroup->setObjectName(QStringLiteral("TandaColorsGroup"));
    auto* pColorGroupLayout = new QVBoxLayout(pColorGroup);
    auto* pHelpLabel = new QLabel(
            tr("Choose the fixed colors used for tanda headers and special "
               "tracks. Ordinary track rows retain the normal queue styling; "
               "progress pips show playback position."),
            pColorGroup);
    pHelpLabel->setWordWrap(true);
    pColorGroupLayout->addWidget(pHelpLabel);

    m_pUseTandaColorCodingCheckBox = new QCheckBox(
            tr("Use color coding in the Tango queue"), pColorGroup);
    m_pUseTandaColorCodingCheckBox->setObjectName(
            QStringLiteral("UseTandaColorCodingCheckBox"));
    pColorGroupLayout->addWidget(m_pUseTandaColorCodingCheckBox);

    m_pTandaColorEditors = new QWidget(pColorGroup);
    auto* pEditorsLayout = new QVBoxLayout(m_pTandaColorEditors);
    pEditorsLayout->setContentsMargins(0, 0, 0, 0);
    auto* pTypeGroupsLayout = new QHBoxLayout();
    pEditorsLayout->addLayout(pTypeGroupsLayout);

    const auto addEditorGroup = [this, pTypeGroupsLayout](
                                        const QString& title,
                                        const std::initializer_list<int>& indices,
                                        const std::initializer_list<QString>& labels) {
        auto* pGroup = new QGroupBox(title, this);
        auto* pGrid = new QGridLayout(pGroup);
        pGrid->addWidget(new QLabel(tr("Color"), pGroup), 0, 1);

        auto labelIt = labels.begin();
        int row = 1;
        for (int index : indices) {
            pGrid->addWidget(new QLabel(*labelIt, pGroup), row, 0);
            auto* pButton = new QPushButton(pGroup);
            pButton->setObjectName(
                    QStringLiteral("TandaColor%1Button")
                            .arg(QString::fromLatin1(
                                    kTandaColorObjectNames.at(index))));
            pButton->setMinimumWidth(86);
            pButton->setToolTip(tr("Choose the base color"));
            connect(pButton,
                    &QPushButton::clicked,
                    this,
                    [this, index]() {
                        chooseTandaColor(index);
                    });
            m_pTandaColorButtons.at(index) = pButton;
            pGrid->addWidget(pButton, row, 1);
            ++labelIt;
            ++row;
        }
        pGrid->setColumnStretch(1, 1);
        pTypeGroupsLayout->addWidget(pGroup);
    };

    addEditorGroup(tr("Special tracks"),
            {0, 1},
            {tr("Cortina"), tr("Performance")});
    addEditorGroup(tr("Tanda types"),
            {2, 3, 4, 5},
            {tr("Tango"), tr("Vals"), tr("Milonga"), tr("Alt / Nuevo")});

    auto* pButtonRow = new QHBoxLayout();
    pButtonRow->addStretch();
    auto* pRestoreButton = new QPushButton(tr("Restore Color Defaults"), pColorGroup);
    pRestoreButton->setObjectName(QStringLiteral("TandaColorsRestoreDefaultsButton"));
    connect(pRestoreButton,
            &QPushButton::clicked,
            this,
            &DlgPrefAutoDJ::resetTandaColorsToDefaults);
    pButtonRow->addWidget(pRestoreButton);
    pEditorsLayout->addLayout(pButtonRow);
    pColorGroupLayout->addWidget(m_pTandaColorEditors);

    connect(m_pUseTandaColorCodingCheckBox,
            &QCheckBox::toggled,
            this,
            [this](bool enabled) {
                m_tandaColorCodingEnabled = enabled;
                updateTandaColorEditorsEnabled();
            });

    // Keep the existing cortina controls first, then the color section. The two
    // hidden stock Auto DJ groups remain below it in the generated form.
    AutoDJGridLayout->insertWidget(1, pColorGroup);
}

void DlgPrefAutoDJ::loadTandaColors() {
    m_tandaColorCodingEnabled = m_pTandaColorPalette->colorCodingEnabled();
    m_pUseTandaColorCodingCheckBox->setChecked(m_tandaColorCodingEnabled);
    for (int index = 0; index < kTandaColorCount; ++index) {
        m_tandaColors.at(index) =
                m_pTandaColorPalette->base(kTandaColorCategories.at(index));
        updateTandaColorEditor(index);
    }
    updateTandaColorEditorsEnabled();
}

void DlgPrefAutoDJ::updateTandaColorEditorsEnabled() {
    m_pTandaColorEditors->setEnabled(m_tandaColorCodingEnabled);
}

void DlgPrefAutoDJ::updateTandaColorEditor(int index) {
    showColorOnButton(m_pTandaColorButtons.at(index), m_tandaColors.at(index));
}

void DlgPrefAutoDJ::showColorOnButton(QPushButton* pButton, const QColor& color) const {
    pButton->setText(color.name(QColor::HexRgb));
    const QPalette palette = m_pTandaColorEditors->palette();
    // Keep border and padding in the base rule for both states. Swapping the
    // whole stylesheet on toggle changes sizeHint() and makes the groups jump.
    pButton->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: %1; color: %2; "
            "border: 1px solid #707070; padding: 3px; } "
            "QPushButton:disabled { background-color: %3; color: %4; "
            "border-color: %5; }")
                    .arg(color.name(QColor::HexRgb),
                            TandaColorPalette::autoTextColor(color)
                                    .name(QColor::HexRgb),
                            palette.color(QPalette::Disabled, QPalette::Button)
                                    .name(QColor::HexRgb),
                            palette.color(QPalette::Disabled, QPalette::ButtonText)
                                    .name(QColor::HexRgb),
                            palette.color(QPalette::Disabled, QPalette::Mid)
                                    .name(QColor::HexRgb)));
}

void DlgPrefAutoDJ::chooseTandaColor(int index) {
    const QColor selected = QColorDialog::getColor(m_tandaColors.at(index),
            this,
            tr("Choose TangoQ queue color"));
    if (!selected.isValid()) {
        return;
    }
    m_tandaColors.at(index) = selected;
    updateTandaColorEditor(index);
}

void DlgPrefAutoDJ::resetTandaColorsToDefaults() {
    for (int index = 0; index < kTandaColorCount; ++index) {
        m_tandaColors.at(index) = TandaColorPalette::defaultBase(
                kTandaColorCategories.at(index));
        updateTandaColorEditor(index);
    }
}

void DlgPrefAutoDJ::slotSetCortinaLength(int seconds) {
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaLengthBuff"), seconds);
    // The hold time depends on the cortina length, so keep its readout current.
    updateCortinaHoldLabel();
}

void DlgPrefAutoDJ::slotSetCortinaFadeMode(int index) {
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeModeBuff"), index);
    updateCortinaFadeEnabled();
}

void DlgPrefAutoDJ::slotSetCortinaFadeIn(int seconds) {
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeInBuff"), seconds);
    updateCortinaHoldLabel();
}

void DlgPrefAutoDJ::slotSetShowFadeEnvelope(bool checked) {
    m_pConfig->setValue(
            ConfigKey("[Auto DJ]", "ShowFadeEnvelopeBuff"), checked ? 1 : 0);
}

void DlgPrefAutoDJ::slotSetCortinaFadeOut(int seconds) {
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeOutBuff"), seconds);
    updateCortinaHoldLabel();
}

void DlgPrefAutoDJ::updateCortinaHoldLabel() {
    const int cortinaLength = CortinaLengthSpinBox->value();
    const int hold = cortinaLength -
            CortinaFadeInSpinBox->value() - CortinaFadeOutSpinBox->value();
    if (hold >= 0) {
        CortinaHoldLabel->setText(tr("Cortina hold time: %1 s").arg(hold));
    } else {
        // Fade-in + fade-out exceed the cortina length. The engine clamps at
        // runtime, but surface it so the user can correct the values.
        CortinaHoldLabel->setText(
                tr("Cortina hold time: 0 s. Fade-in and fade-out are longer "
                   "than the cortina (%1 s).")
                        .arg(cortinaLength));
    }
}

void DlgPrefAutoDJ::updateCortinaFadeEnabled() {
    // The fade-in/out inputs only apply in Cortina Fade mode, and (like the
    // other Tango set-timing inputs) only while Auto DJ is stopped.
    const bool autoDJRunning =
            ControlObject::get(ConfigKey("[AutoDJ]", "enabled")) > 0.0;
    const bool enabled =
            CortinaFadeModeComboBox->currentIndex() == 1 && !autoDJRunning;
    CortinaFadeInLabel->setEnabled(enabled);
    CortinaFadeInSpinBox->setEnabled(enabled);
    CortinaFadeOutLabel->setEnabled(enabled);
    CortinaFadeOutSpinBox->setEnabled(enabled);
    CortinaHoldLabel->setEnabled(enabled);
}

bool DlgPrefAutoDJ::cortinaFadeBudgetValid() const {
    // Only the Cortina Fade transition uses the fade-in/out times, so a hard-cut
    // cortina is never blocked by them.
    if (CortinaFadeModeComboBox->currentIndex() != 1) {
        return true;
    }
    return CortinaFadeInSpinBox->value() + CortinaFadeOutSpinBox->value() <=
            CortinaLengthSpinBox->value();
}

bool DlgPrefAutoDJ::okayToClose() const {
    // Refuse OK/Apply while fade-in + fade-out exceed the cortina length. The
    // engine would scale the fades to fit, but blocking here forces the user to
    // pick values they can actually see, and the "Cortina hold time" warning
    // label already explains why.
    return cortinaFadeBudgetValid();
}

void DlgPrefAutoDJ::updateCortinaControlsEnabled() {
    const bool autoDJRunning =
            ControlObject::get(ConfigKey("[AutoDJ]", "enabled")) > 0.0;
    // The cortina length feeds the set-length estimate, which is only recomputed
    // when Auto DJ is stopped; lock it while a set is running.
    CortinaLengthSpinBox->setEnabled(!autoDJRunning);
    // Cortina transition mode and its fade inputs likewise change behavior that
    // is only safe to alter while Auto DJ is stopped.
    CortinaFadeModeComboBox->setEnabled(!autoDJRunning);
    updateCortinaFadeEnabled();
}

void DlgPrefAutoDJ::slotUpdate() {
    loadTandaColors();
    loadSelectionStyle();
    loadPlayingRowStyle();
    updateCortinaControlsEnabled();
}

void DlgPrefAutoDJ::slotApply() {
    // Copy from Buffer to actual values
    //  Route cortina length through the live control so the AutoDJProcessor
    //  persists it to [Auto DJ],CortinaLength and the cockpit readout updates
    //  immediately.
    ControlObject::set(ConfigKey("[AutoDJ]", "cortina_length"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "CortinaLengthBuff"), 45));
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeMode"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "CortinaFadeModeBuff"), 0));
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeIn"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "CortinaFadeInBuff"), 5));
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeOut"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "CortinaFadeOutBuff"), 5));
    // Fade-envelope overlay toggle: persist and push to the live gate control so
    // the running waveform updates immediately.
    int showFadeEnvelope = m_pConfig->getValue(
            ConfigKey("[Auto DJ]", "ShowFadeEnvelopeBuff"), 1);
    m_pConfig->setValue(
            ConfigKey("[Auto DJ]", "ShowFadeEnvelope"), showFadeEnvelope);
    ControlObject::set(ConfigKey("[TangoQ]", "show_fade_envelope"),
            showFadeEnvelope == 1 ? 1.0 : 0.0);
    m_pConfig->setValue(ConfigKey("[Auto DJ]","MinimumAvailable"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "MinimumAvailableBuff"), 20));

    m_pConfig->setValue(ConfigKey("[Auto DJ]", "IgnoreTime"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "IgnoreTimeBuff"), "23:59"));
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "UseIgnoreTime"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "UseIgnoreTimeBuff"), false));

    m_pConfig->setValue(ConfigKey("[Auto DJ]", "RandomQueueMinimumAllowed"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "RandomQueueMinimumAllowedBuff"), 5));
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "EnableRandomQueue"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "EnableRandomQueueBuff"), false));

    for (int index = 0; index < kTandaColorCount; ++index) {
        m_pTandaColorPalette->setBase(
                kTandaColorCategories.at(index), m_tandaColors.at(index));
    }
    m_pTandaColorPalette->setColorCodingEnabled(m_tandaColorCodingEnabled);
    m_pSelectionStyle->setColor(m_selectionColor);
    m_pSelectionStyle->setMode(static_cast<SelectionStyle::Mode>(
            m_pSelectionModeComboBox->currentData().toInt()));
    m_pPlayingRowStyle->setEnlargePercent(m_pPlayingRowSizeSpinBox->value());
    m_pPlayingRowStyle->setAnimateTandaHeader(m_pPlayingRowHeaderCheckBox->isChecked());
    m_pPlayingRowStyle->setExpandPlayingTanda(m_pExpandPlayingTandaCheckBox->isChecked());
    m_pPlayingRowStyle->setAnimationSpeed(
            m_pPlayingRowSpeedComboBox->currentData().toInt());
    m_pPlayingRowStyle->setAnimation(static_cast<PlayingRowAnimation>(
            m_pPlayingRowAnimationComboBox->currentData().toInt()));
}

void DlgPrefAutoDJ::slotCancel() {
    // Load actual values and reset Buffer Values where ever needed
    int cortinaLength =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaLength"), 45);
    CortinaLengthSpinBox->setValue(cortinaLength);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaLengthBuff"), cortinaLength);

    int cortinaFadeMode =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaFadeMode"), 0);
    CortinaFadeModeComboBox->setCurrentIndex(cortinaFadeMode);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeModeBuff"), cortinaFadeMode);

    int cortinaFadeIn =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaFadeIn"), 5);
    CortinaFadeInSpinBox->setValue(cortinaFadeIn);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeInBuff"), cortinaFadeIn);

    int cortinaFadeOut =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "CortinaFadeOut"), 5);
    CortinaFadeOutSpinBox->setValue(cortinaFadeOut);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeOutBuff"), cortinaFadeOut);

    bool showFadeEnvelope =
            m_pConfig->getValue(ConfigKey("[Auto DJ]", "ShowFadeEnvelope"), 1) == 1;
    ShowFadeEnvelopeCheckBox->setChecked(showFadeEnvelope);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "ShowFadeEnvelopeBuff"),
            showFadeEnvelope ? 1 : 0);

    updateCortinaHoldLabel();
    updateCortinaFadeEnabled();

    MinimumAvailableSpinBox->setValue(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "MinimumAvailable"), 20));

    RequeueIgnoreTimeEdit->setTime(
            QTime::fromString(
                    m_pConfig->getValue(
                            ConfigKey("[Auto DJ]", "IgnoreTime"), "23:59"),
                    RequeueIgnoreTimeEdit->displayFormat()));
    RequeueIgnoreCheckBox->setChecked(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "UseIgnoreTime"), false));
    RequeueIgnoreTimeEdit->setEnabled(
            RequeueIgnoreCheckBox->checkState() == Qt::Checked);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "UseIgnoreTimeBuff"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "UseIgnoreTime"), false));

    RandomQueueMinimumSpinBox->setValue(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "RandomQueueMinimumAllowed"), 5));
    RandomQueueCheckBox->setChecked(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "EnableRandomQueue"), false));
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "EnableRandomQueueBuff"),
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "EnableRandomQueue"), false));
    slotToggleRandomQueue(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "EnableRandomQueue"), false)
                    ? Qt::Checked
                    : Qt::Unchecked);
    slotToggleRandomQueue(
            m_pConfig->getValue(
                    ConfigKey("[Auto DJ]", "Requeue"), false)
                    ? Qt::Checked
                    : Qt::Unchecked);
    loadTandaColors();
    loadSelectionStyle();
    loadPlayingRowStyle();
}

void DlgPrefAutoDJ::slotResetToDefaults() {
    CortinaLengthSpinBox->setValue(45);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaLengthBuff"), 45);

    // Cortina Fade (index 1) is the shipped default: applyFirstRunDefaults()
    // seeds CortinaFadeMode = 1, so Restore Defaults must match it rather than
    // silently reverting cortinas to hard cut.
    CortinaFadeModeComboBox->setCurrentIndex(1);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeModeBuff"), 1);
    CortinaFadeInSpinBox->setValue(5);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeInBuff"), 5);
    CortinaFadeOutSpinBox->setValue(5);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "CortinaFadeOutBuff"), 5);

    ShowFadeEnvelopeCheckBox->setChecked(true);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "ShowFadeEnvelopeBuff"), 1);

    updateCortinaHoldLabel();
    updateCortinaFadeEnabled();

    // Re-queue tracks in AutoDJ
    MinimumAvailableSpinBox->setValue(20);

    RequeueIgnoreTimeEdit->setTime(QTime::fromString(
            "23:59", RequeueIgnoreTimeEdit->displayFormat()));
    RequeueIgnoreCheckBox->setChecked(false);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "UseIgnoreTimeBuff"), false);
    RequeueIgnoreTimeEdit->setEnabled(false);

    RandomQueueMinimumSpinBox->setValue(5);
    RandomQueueCheckBox->setChecked(false);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "EnableRandomQueueBuff"), false);
    RandomQueueMinimumSpinBox->setEnabled(false);
    RandomQueueCheckBox->setEnabled(true);

    m_pUseTandaColorCodingCheckBox->setChecked(true);
    resetTandaColorsToDefaults();

    m_selectionColor = SelectionStyle::defaultColor();
    m_pSelectionModeComboBox->setCurrentIndex(0);
    updateSelectionEditors();

    m_pPlayingRowSizeSpinBox->setValue(PlayingRowStyle::kDefaultEnlargePercent);
    m_pPlayingRowHeaderCheckBox->setChecked(true);
    m_pExpandPlayingTandaCheckBox->setChecked(false);
    m_pPlayingRowSpeedComboBox->setCurrentIndex(0);
    m_pPlayingRowAnimationComboBox->setCurrentIndex(
            m_pPlayingRowAnimationComboBox->findData(
                    static_cast<int>(PlayingRowAnimation::None)));
}

void DlgPrefAutoDJ::slotSetMinimumAvailable(int a_iValue) {
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "MinimumAvailableBuff"), a_iValue);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
void DlgPrefAutoDJ::slotToggleRequeueIgnore(Qt::CheckState buttonState) {
#else
void DlgPrefAutoDJ::slotToggleRequeueIgnore(int buttonState) {
#endif
    bool checked = buttonState == Qt::Checked;
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "UseIgnoreTimeBuff"), checked);
    RequeueIgnoreTimeEdit->setEnabled(checked);
}

void DlgPrefAutoDJ::slotSetRequeueIgnoreTime(const QTime& a_rTime) {
    QString str = a_rTime.toString(RequeueIgnoreTimeEdit->displayFormat());
    m_pConfig->set(ConfigKey("[Auto DJ]", "IgnoreTimeBuff"), str);
}

void DlgPrefAutoDJ::slotSetRandomQueueMin(int a_iValue) {
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "RandomQueueMinimumAllowedBuff"), a_iValue);
}

void DlgPrefAutoDJ::slotConsiderRepeatPlaylistState(bool enable) {
    if (enable) {
        // Requeue is enabled
        RandomQueueCheckBox->setChecked(false);
        // ToDo(ronso0): Redundant? If programmatic checkbox change is signaled
        // to slotToggleRandomQueue
        RandomQueueMinimumSpinBox->setEnabled(false);
        m_pConfig->setValue(ConfigKey("[Auto DJ]", "EnableRandomQueueBuff"),
                false);
    } else {
        RandomQueueMinimumSpinBox->setEnabled(
                m_pConfig->getValue(
                        ConfigKey("[Auto DJ]", "EnableRandomQueueBuff"), false));
    }
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
void DlgPrefAutoDJ::slotToggleRandomQueue(Qt::CheckState buttonState) {
#else
void DlgPrefAutoDJ::slotToggleRandomQueue(int buttonState) {
#endif
    bool enable = buttonState == Qt::Checked;
    // Toggle the option to select minimum tracks
    RandomQueueMinimumSpinBox->setEnabled(enable);
    m_pConfig->setValue(ConfigKey("[Auto DJ]", "EnableRandomQueueBuff"),
            enable);
}
