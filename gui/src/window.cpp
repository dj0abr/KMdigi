#include "window.hpp"
#include "image_view.hpp"
#include "language.hpp"
#include "sat_map_page.hpp"
#include "sat_tracker_page.hpp"
#include "settings.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenuBar>
#include <QPalette>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QStyleFactory>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

namespace kmdigi {
namespace {

QString receivedImageDirectory()
{
    const auto base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return base.isEmpty() ? QString{} : QDir(base).filePath(QStringLiteral("Empfangsbilder"));
}

bool saveReceivedImage(const QString& directory, const QString& mode, const QImage& image)
{
    if (directory.isEmpty() || !QDir().mkpath(directory)) {
        return false;
    }
    const auto timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz"));
    const auto filename = QStringLiteral("%1_%2_%3.png")
        .arg(mode, timestamp, QUuid::createUuid().toString(QUuid::Id128));
    QSaveFile file(QDir(directory).filePath(filename));
    return file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit();
}

void populateDevices(QComboBox& box, const QStringList& devices, const QString& selection)
{
    box.clear();
    box.addItem(QCoreApplication::translate("kmdigi::AudioSetup", "Systemstandard"), defaultDeviceKey);
    box.addItem(QCoreApplication::translate("kmdigi::AudioSetup", "Deaktiviert"), disabledDeviceKey);

    for (const auto& name : devices) {
        const auto key = deviceNamePrefix + name;
        if (devices.count(name) == 1) {
            box.addItem(name, key);
        }
    }
    auto index = box.findData(selection);
    if (index < 0) {
        box.addItem(QCoreApplication::translate("kmdigi::AudioSetup", "%1 · nicht eindeutig verfügbar")
                        .arg(selection.mid(deviceNamePrefix.size())), selection);
        index = box.count() - 1;
    }
    box.setCurrentIndex(index);
}

} // namespace

class AudioSetup final : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::AudioSetup)

public:
    explicit AudioSetup(QWidget* parent) : QDialog(parent), capture_(new QComboBox),
        playback_(new QComboBox), refresh_(new QPushButton)
    {
        setMinimumWidth(450);
        auto* layout = new QVBoxLayout(this);
        auto* form = new QFormLayout;
        capture_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        playback_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        auto* captureLabel = new QLabel;
        auto* playbackLabel = new QLabel;
        form->addRow(captureLabel, capture_);
        form->addRow(playbackLabel, playback_);
        layout->addLayout(form);
        layout->addWidget(refresh_, 0, Qt::AlignLeft);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
        retranslateOnLanguageChange(this, [this, captureLabel, playbackLabel] {
            setWindowTitle(tr("Audio-Einstellungen"));
            captureLabel->setText(tr("Aufnahme"));
            playbackLabel->setText(tr("Wiedergabe"));
            refresh_->setText(tr("Geräte aktualisieren"));
            if (isVisible()) {
                captureKey_ = captureKey();
                playbackKey_ = playbackKey();
            }
            updateChoices();
        });
    }

    void showChoices(const QString& capture, const QString& playback)
    {
        captureKey_ = capture;
        playbackKey_ = playback;
        updateChoices();
        open();
    }

    void setDevices(const QStringList& capture, const QStringList& playback)
    {
        if (isVisible()) {
            captureKey_ = captureKey();
            playbackKey_ = playbackKey();
        }
        captureNames_ = capture;
        playbackNames_ = playback;
        updateChoices();
    }

    auto refreshButton() const { return refresh_; }
    QString captureKey() const { return capture_->currentData().toString(); }
    QString playbackKey() const { return playback_->currentData().toString(); }

private:
    void updateChoices()
    {
        populateDevices(*capture_, captureNames_, captureKey_);
        populateDevices(*playback_, playbackNames_, playbackKey_);
    }

    QComboBox* capture_;
    QComboBox* playback_;
    QPushButton* refresh_;
    QStringList captureNames_;
    QStringList playbackNames_;
    QString captureKey_ = defaultDeviceKey;
    QString playbackKey_ = defaultDeviceKey;
};

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), language_(uiLanguage(settings_)),
    radioStatus_([] { return tr("Audio wird gestartet …"); }),
    captureNote_([] { return tr("Der RX-Systempegel ist bei aktiver Audioaufnahme verfügbar."); }),
    radio_(new Radio),
    selector_(new QComboBox),
    waterfallId_(new QCheckBox), txControls_(new QWidget),
    digitalPage_(new QWidget), digitalLayout_(new QVBoxLayout(digitalPage_)),
    workspace_(new QStackedWidget), waterfallPanel_(new QFrame),
    waterfall_(new Waterfall(settings_)), state_(new QLabel), audioFileState_(new QLabel),
    setup_(new AudioSetup(this))
{
    setWindowTitle(QStringLiteral("KMdigi - Satellite Tracking & Digital Modes"));
    setMinimumSize(710, 540);
    resize(930, 670);
    const auto geometry = settings_.value(settings::windowGeometry).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }

    auto* imageMenu = menuBar()->addMenu(QString{});
    overlayAction_ = imageMenu->addAction(QString{});
    overlayAction_->setObjectName(QStringLiteral("editTextOverlay"));
    connect(overlayAction_, &QAction::triggered, this, [this] {
        auto* page = static_cast<ModePage*>(workspace_->currentWidget());
        if (auto* image = page->transmitImage(); image && !transmitting_) {
            image->editOverlay(this);
        }
    });
    auto* receivedImagesAction = imageMenu->addAction(QString{});
    receivedImagesAction->setObjectName(QStringLiteral("openReceivedImages"));
    connect(receivedImagesAction, &QAction::triggered, this, [this] {
        const auto directory = receivedImageDirectory();
        if (directory.isEmpty() || !QDir().mkpath(directory) ||
            !QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
            statusBar()->showMessage(tr("Empfangsordner konnte nicht geöffnet werden."), 10000);
        }
    });

    auto* audioMenu = menuBar()->addMenu(QString{});
    audioMenu->setObjectName(QStringLiteral("audioFileMenu"));
    recordAudioAction_ = audioMenu->addAction(QString{});
    recordAudioAction_->setObjectName(QStringLiteral("recordAudio"));
    stopRecordingAction_ = audioMenu->addAction(QString{});
    stopRecordingAction_->setObjectName(QStringLiteral("stopAudioRecording"));
    audioMenu->addSeparator();
    replayAudioAction_ = audioMenu->addAction(QString{});
    replayAudioAction_->setObjectName(QStringLiteral("replayAudio"));
    liveAudioAction_ = audioMenu->addAction(QString{});
    liveAudioAction_->setObjectName(QStringLiteral("returnToLiveAudio"));
    connect(recordAudioAction_, &QAction::triggered, this, [this] {
        QFileDialog dialog(this);
        dialog.setObjectName(QStringLiteral("audioRecordingDialog"));
        dialog.setWindowTitle(tr("WAV-Aufnahme speichern"));
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDirectory(QDir::homePath());
        dialog.setNameFilter(tr("WAV-Dateien (*.wav *.WAV)"));
        dialog.setDefaultSuffix(QStringLiteral("wav"));
        dialog.selectFile(QDateTime::currentDateTime().toString(QStringLiteral("'KMdigi_'yyyy-MM-dd_HH-mm-ss'.wav'")));
        if (dialog.exec() == QDialog::Accepted) {
            const auto path = dialog.selectedFiles().first();
            QMetaObject::invokeMethod(radio_, [radio = radio_, path] { radio->recordAudio(path); }, Qt::QueuedConnection);
        }
    });
    connect(stopRecordingAction_, &QAction::triggered, radio_, &Radio::stopAudioRecording, Qt::QueuedConnection);
    connect(replayAudioAction_, &QAction::triggered, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("WAV als RX-Quelle öffnen"),
            QDir::homePath(), tr("WAV-Dateien (*.wav *.WAV)"));
        if (!path.isEmpty()) {
            QMetaObject::invokeMethod(radio_, [radio = radio_, path] { radio->replayAudio(path); }, Qt::QueuedConnection);
        }
    });
    connect(liveAudioAction_, &QAction::triggered, radio_, &Radio::returnToLiveAudio, Qt::QueuedConnection);

    auto* setupMenu = menuBar()->addMenu(QString{});
    setupAction_ = setupMenu->addAction(QString{});
    setupAction_->setObjectName(QStringLiteral("audioSetup"));
    auto* observerSetupAction = setupMenu->addAction(QString{});
    observerSetupAction->setObjectName(QStringLiteral("satObserverSetup"));
    averagingAction_ = setupMenu->addAction(QString{});
    averagingAction_->setObjectName(QStringLiteral("spectrumAveraging"));
    averagingAction_->setCheckable(true);
    auto* languageMenu = setupMenu->addMenu(QString{});
    languageMenu->setObjectName(QStringLiteral("languageMenu"));
    auto* languages = new QActionGroup(languageMenu);
    const auto currentLanguage = uiLanguage(settings_);
    const auto addLanguage = [&](const QString& label, const QString& code) {
        auto* action = languageMenu->addAction(label);
        languages->addAction(action);
        action->setCheckable(true);
        action->setData(code);
        action->setChecked(code == currentLanguage);
    };
    addLanguage(QStringLiteral("Deutsch"), QStringLiteral("de"));
    addLanguage(QStringLiteral("English"), QStringLiteral("en"));
    connect(languages, &QActionGroup::triggered, this, [this](QAction* action) {
        const auto language = action->data().toString();
        settings_.setValue(settings::language, language);
        language_.setLanguage(language);
    });
    connect(averagingAction_, &QAction::toggled, this, [this](bool enabled) {
        const auto id = activeMode_;
        settings_.setValue(settings::waterfallAveraging + id, enabled);
        QMetaObject::invokeMethod(radio_, [radio = radio_, id, enabled] {
            radio->setSpectrumAveraging(id, enabled);
        }, Qt::QueuedConnection);
    });
    connect(setupAction_, &QAction::triggered, this, [this] {
        setup_->refreshButton()->setEnabled(!audioRunning_);
        setup_->showChoices(captureKey_, playbackKey_);
        QMetaObject::invokeMethod(radio_, &Radio::listDevices, Qt::QueuedConnection);
    });
    connect(setup_->refreshButton(), &QPushButton::clicked, radio_, &Radio::listDevices,
            Qt::QueuedConnection);
    connect(setup_, &QDialog::accepted, this, [this] {
        const auto capture = setup_->captureKey();
        const auto playback = setup_->playbackKey();
        QMetaObject::invokeMethod(radio_, [this, capture, playback] {
            radio_->applyDevices(capture, playback);
        }, Qt::QueuedConnection);
    });

    auto* helpMenu = menuBar()->addMenu(QString{});
    helpMenu->setObjectName(QStringLiteral("helpMenu"));
    auto* aboutAction = helpMenu->addAction(QString{});
    aboutAction->setObjectName(QStringLiteral("aboutKMdigi"));
    connect(aboutAction, &QAction::triggered, this, &MainWindow::showAbout);

    digitalPage_->setObjectName(QStringLiteral("digitalModesPage"));
    workspace_->setObjectName(QStringLiteral("modeWorkspace"));
    auto* layout = digitalLayout_;
    layout->setContentsMargins(9, 9, 9, 5);
    layout->setSpacing(8);
    auto* controls = new QFrame;
    controls->setObjectName(QStringLiteral("panel"));
    auto* controlsLayout = new QFormLayout(controls);
    controlsLayout->setRowWrapPolicy(QFormLayout::WrapLongRows);
    controlsLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    controlsLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto* moduleControls = new QWidget;
    auto* moduleLayout = new QHBoxLayout(moduleControls);
    moduleLayout->setContentsMargins(0, 0, 0, 0);
    auto* moduleLabel = new QLabel;
    moduleLabel->setBuddy(selector_);
    moduleLayout->addWidget(moduleLabel);
    selector_->setObjectName(QStringLiteral("modulSelector"));
    selector_->setMinimumWidth(95);
    moduleLayout->addWidget(selector_);
    waterfallId_->setObjectName(QStringLiteral("waterfallId"));
    waterfallId_->setChecked(settings_.value(settings::waterfallId, false).toBool());
    connect(waterfallId_, &QCheckBox::toggled, this, [this](bool enabled) {
        settings_.setValue(settings::waterfallId, enabled);
    });
    moduleLayout->addWidget(waterfallId_);

    auto* levelControls = new QWidget;
    auto* levelLayout = new QHBoxLayout(levelControls);
    levelLayout->setContentsMargins(0, 0, 0, 0);
    levelLayout->addStretch();

    auto* level = new QSlider(Qt::Horizontal);
    level->setObjectName(QStringLiteral("txLevel"));
    level->setMinimumWidth(105);
    level->setMaximumWidth(200);
    level->setRange(0, 100);
    auto* levelLabel = new QLabel;
    levelLabel->setBuddy(level);
    auto* levelValue = new QLabel(tr("%1 %").arg(level->maximum()), txControls_);
    levelValue->setObjectName(QStringLiteral("txValue"));
    levelValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    levelValue->setFixedWidth(levelValue->sizeHint().width());
    auto* txLayout = new QHBoxLayout(txControls_);
    txLayout->setContentsMargins(0, 0, 0, 0);
    txLayout->addWidget(levelLabel);
    txLayout->addWidget(level);
    txLayout->addWidget(levelValue);
    levelLayout->addWidget(txControls_);

    auto* rxControls = new QWidget;
    auto* rxLayout = new QHBoxLayout(rxControls);
    rxLayout->setContentsMargins(0, 0, 0, 0);
    auto* rxLabel = new QLabel;
    auto* rxLevel = new QSlider(Qt::Horizontal);
    rxLevel->setObjectName(QStringLiteral("rxLevel"));
    rxLevel->setRange(0, 100);
    rxLevel->setMinimumWidth(75);
    rxLevel->setMaximumWidth(105);
    rxLevel->setEnabled(false);
    rxLabel->setBuddy(rxLevel);
    auto* rxValue = new QLabel(QStringLiteral("–"));
    rxValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    rxLayout->addWidget(rxLabel);
    rxLayout->addWidget(rxLevel);
    rxLayout->addWidget(rxValue);
    levelLayout->addWidget(rxControls);
    controlsLayout->addRow(moduleControls, levelControls);
    layout->addWidget(controls);

    waterfallPanel_->setObjectName(QStringLiteral("panel"));
    waterfall_->setObjectName(QStringLiteral("audioWaterfall"));
    auto* waterfallLayout = new QHBoxLayout(waterfallPanel_);
    waterfallLayout->setContentsMargins(0, 0, 0, 0);
    waterfallLayout->setSpacing(0);
    waterfallLayout->addWidget(waterfall_, 1);

    radio_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, radio_, &QObject::deleteLater);
    for (const auto& mode : modes()) {
        auto* page = mode.makePage(workspace_);
        workspace_->addWidget(page);
        if (auto* sidePanel = page->spectrumSidePanel()) {
            waterfallLayout->addWidget(sidePanel);
            sidePanel->hide();
        }
        selector_->addItem(mode.displayName(), mode.id);
        auto* image = page->transmitImage();
        if (image) {
            image->bindOverlaySettings(settings_);
            connect(image, &TxImage::changed, this, &MainWindow::updateOverlayAction);
        }
        connect(page, &ModePage::startRequested, this,
                [this, radio = radio_, id = mode.id, image]
                (const QString& file, int submode, const QString& callsign) {
            const auto directory = image ? image->overlayDirectory() : nullptr;
            const bool announce = waterfallId_->isChecked();
            QMetaObject::invokeMethod(radio, [radio, id, file, submode, callsign, directory, announce] {
                radio->startTransmit(id, file, submode, callsign, directory, announce);
            }, Qt::QueuedConnection);
        });
        connect(page, &ModePage::waterfallTextRequested, radio_,
                [radio = radio_, id = mode.id](const QString& text, int rowMs, int level) {
            radio->startWaterfallText(id, text, rowMs, level);
        }, Qt::QueuedConnection);
        connect(page, &ModePage::stopRequested, radio_, [radio = radio_, id = mode.id] {
            radio->stopTransmit(id);
        }, Qt::QueuedConnection);
        connect(page, &ModePage::textEntered, radio_,
                [radio = radio_, id = mode.id](const QByteArray& text) {
            radio->sendText(id, text);
        }, Qt::QueuedConnection);
        connect(page, &ModePage::receiveModeRequested, radio_, [radio = radio_, id = mode.id](int value) {
            radio->setReceiveMode(id, value);
        }, Qt::QueuedConnection);
        connect(page, &ModePage::imageReceived, this,
                [this, name = QString::fromLatin1(mode.name)](const QImage& image) {
            const auto directory = receivedImageDirectory();
            if (!saveReceivedImage(directory, name, image)) {
                statusBar()->showMessage(tr("Empfangsbild konnte nicht gespeichert werden."), 10000);
            }
        });
        if (mode.id == QStringLiteral("kgstv")) {
            connect(page, &ModePage::receiveModeRequested, this, [this, page](int value) {
                const bool updateProfile = isHsmodemMode(value) || isHsmodemMode(kgstvReceiveMode_);
                kgstvReceiveMode_ = value;
                if (activeMode_ == QStringLiteral("kgstv")) {
                    page->spectrumSidePanel()->setVisible(isHsmodemMode(value));
                    if (updateProfile) {
                        waterfall_->setProfile(kgstvMode(value));
                    }
                    waterfall_->setRangeProfile(activeMode_, value);
                }
            });
        }
        if (auto* ft = qobject_cast<FtPage*>(page)) {
            connect(ft, &FtPage::stationChanged, radio_, &Radio::setFtStation, Qt::QueuedConnection);
            connect(ft, &FtPage::commandRequested, this, [radio = radio_](const ft8::Command& command) {
                QMetaObject::invokeMethod(radio, [radio, command] { radio->ftCommand(command); },
                                          Qt::QueuedConnection);
            });
            connect(radio_, &Radio::ftUpdated, ft, [this, ft](const FtUpdate& update) {
                if (activeMode_ == QStringLiteral("ft4-8")) ft->updateFt(update);
            });
        }
        page->bindSettings(settings_);
    }
    layout->addWidget(workspace_, 1);

    layout->addWidget(waterfallPanel_);
    auto* tabs = new QTabWidget;
    tabs->setObjectName(QStringLiteral("mainTabs"));
    const int digitalTab = tabs->addTab(digitalPage_, QString());
    auto* trackerPage = new SatTrackerPage(settings_);
    const int trackerTab = tabs->addTab(trackerPage, QString());
    auto* mapPage = new SatMapPage(settings_);
    const int mapTab = tabs->addTab(mapPage, QString());
    connect(trackerPage, &SatTrackerPage::mapChanged, mapPage, &SatMapPage::setSatellite);
    connect(mapPage, &SatMapPage::observerLocationSelected, trackerPage, &SatTrackerPage::setObserverCoordinates);
    connect(observerSetupAction, &QAction::triggered, trackerPage, &SatTrackerPage::editObserver);
    trackerPage->publishMap();
    setCentralWidget(tabs);

    state_->setObjectName(QStringLiteral("radioStatus"));
    statusBar()->addWidget(state_, 1);
    audioFileState_->setObjectName(QStringLiteral("audioFileState"));
    statusBar()->addPermanentWidget(audioFileState_);

    connect(radio_, &Radio::captureChanged, this, [this, rxLevel, rxValue](const QString& capture) {
        activeCapture_ = capture;
        rxLevel->setEnabled(false);
        rxValue->setText(QStringLiteral("–"));
        captureNote_ = [waiting = !capture.isEmpty()] {
            return waiting ? tr("RX-Systempegel wird gelesen …")
                           : tr("Der RX-Systempegel ist bei aktiver Audioaufnahme verfügbar.");
        };
        rxLevel->setToolTip(captureNote_());
    });
    connect(radio_, &Radio::captureGainChanged, this,
            [this, rxLevel, rxValue](const QString& capture, int percent, const UiText& note) {
        if (capture != activeCapture_ || rxLevel->isSliderDown()) {
            return;
        }
        const QSignalBlocker blocker(rxLevel);
        if (percent >= 0) {
            rxLevel->setValue(qMin(100, percent));
        }
        rxLevel->setEnabled(percent >= 0);
        captureNote_ = note;
        rxLevel->setToolTip(captureNote_());
        rxValue->setText(percent >= 0 ? tr("%1 %").arg(percent) : QStringLiteral("–"));
    });
    connect(rxLevel, &QSlider::valueChanged, this, [this, rxLevel, rxValue](int percent) {
        if (rxLevel->isEnabled()) {
            rxValue->setText(tr("%1 %").arg(percent));
            emit captureGainRequested(activeCapture_, percent);
        }
    });

    captureKey_ = settings_.value(settings::audioCapture, defaultDeviceKey).toString();
    playbackKey_ = settings_.value(settings::audioPlayback, defaultDeviceKey).toString();
    const auto previous = settings_.value(settings::mode).toString();
    const auto* startMode = findMode(previous);
    if (!startMode) {
        startMode = &modes().front();
    }
    if (!settings_.contains(settings::txLevel)) {
        const auto limit = playbackLevelAtFullScale(startMode->id, kgstvReceiveMode_);
        const auto legacy = qBound(0, settings_.value(settings::legacyTxLevel, 45).toInt(), limit);
        settings_.setValue(settings::txLevel, (legacy * 100 + limit / 2) / limit);
    }
    const auto levelPercent = qBound(0, settings_.value(settings::txLevel).toInt(), 100);
    level->setValue(levelPercent);
    levelValue->setText(tr("%1 %").arg(levelPercent));
    showMode(startMode->id, false, false, false, false);

    qRegisterMetaType<QVector<float>>("QVector<float>");
    connect(this, &MainWindow::audioStartRequested, radio_, &Radio::startAudio);
    connect(this, &MainWindow::modeRequested, radio_, &Radio::selectMode);
    connect(this, &MainWindow::levelRequested, radio_, &Radio::setLevel);
    connect(this, &MainWindow::captureGainRequested, radio_, &Radio::setCaptureGain);
    connect(radio_, &Radio::stateChanged, this, &MainWindow::showMode);
    connect(radio_, &Radio::audioFileStateChanged, this, [this](bool canRecord, bool recording, bool replaying) {
        canRecord_ = canRecord;
        recording_ = recording;
        replaying_ = replaying;
        updateAudioFileControls();
    });
    connect(radio_, &Radio::statusChanged, this, [this](const UiText& status) {
        radioStatus_ = status;
        state_->setText(radioStatus_());
    });
    connect(radio_, &Radio::devicesChanged, setup_, &AudioSetup::setDevices);
    connect(radio_, &Radio::devicesApplied, this, [this](const QString& capture, const QString& playback) {
        captureKey_ = capture;
        playbackKey_ = playback;
        settings_.setValue(settings::audioCapture, capture);
        settings_.setValue(settings::audioPlayback, playback);
    });
    connect(radio_, &Radio::receiveReset, this, [this](const QString& mode) {
        const auto index = selector_->findData(mode);
        if (index >= 0) {
            static_cast<ModePage*>(workspace_->widget(index))->resetReceive();
        }
    });
    connect(radio_, &Radio::payloadReceived, this, [this](const QString& mode, const QByteArray& bytes) {
        if (mode == activeMode_) {
            static_cast<ModePage*>(workspace_->currentWidget())->receive(bytes);
        }
    });
    connect(radio_, &Radio::spectrumReady, waterfall_, &Waterfall::addFrame);

    connect(selector_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (const auto* mode = findMode(selector_->itemData(index).toString())) {
            emit modeRequested(mode->id, spectrumAveraging(*mode));
        }
    });
    connect(level, &QSlider::valueChanged, this, [this, levelValue](int percent) {
        settings_.setValue(settings::txLevel, percent);
        levelValue->setText(tr("%1 %").arg(percent));
        emit levelRequested(percent);
    });

    retranslateOnLanguageChange(this, [this, imageMenu, receivedImagesAction, audioMenu, setupMenu, languageMenu, helpMenu,
                                       aboutAction, observerSetupAction, moduleLabel, tabs, digitalTab, trackerTab, mapTab,
                                       level, levelLabel, levelValue, rxLevel, rxLabel, rxValue] {
        setLocale(QLocale());
        tabs->setTabText(digitalTab, tr("Digitale Betriebsarten"));
        tabs->setTabText(trackerTab, tr("Sat-Tracker"));
        tabs->setTabText(mapTab, tr("Weltkarte"));
        imageMenu->setTitle(tr("&Bild"));
        overlayAction_->setText(tr("&Textoverlay …"));
        receivedImagesAction->setText(tr("&Empfangsordner öffnen"));
        audioMenu->setTitle(tr("&Audio"));
        recordAudioAction_->setText(tr("WAV aufnehmen …"));
        stopRecordingAction_->setText(tr("Aufnahme beenden"));
        replayAudioAction_->setText(tr("WAV als RX-Quelle öffnen …"));
        liveAudioAction_->setText(tr("Live-Empfang wiederherstellen"));
        updateAudioFileControls();
        setupMenu->setTitle(tr("&Setup"));
        helpMenu->setTitle(tr("&Hilfe"));
        aboutAction->setText(tr("Über KMdigi …"));
        setupAction_->setText(tr("Audio-Einstellungen …"));
        observerSetupAction->setText(tr("Beobachterstandort …"));
        averagingAction_->setText(tr("FFT-Mittelung"));
        languageMenu->setTitle(tr("&Sprache"));
        moduleLabel->setText(tr("&Modul"));
        waterfallId_->setText(tr("Wasserfall-ID"));
        waterfallId_->setToolTip(tr("Betriebsart und Sendemodus vor der Sendung als Wasserfalltext ankündigen."));
        levelLabel->setText(tr("Sende&pegel"));
        levelValue->setText(tr("%1 %").arg(level->value()));
        level->setToolTip(tr("Anteil am Sendepegel der gewählten Betriebsart."));
        rxLabel->setText(tr("R&X-Pegel"));
        rxLevel->setAccessibleName(tr("RX-Systempegel"));
        rxLevel->setToolTip(captureNote_());
        rxValue->setMinimumWidth(rxValue->fontMetrics().horizontalAdvance(tr("%1 %").arg(rxLevel->maximum())));
        state_->setText(radioStatus_());
        const QSignalBlocker block(selector_);
        for (const auto& mode : modes()) {
            selector_->setItemText(selector_->findData(mode.id), mode.displayName());
        }
        QMetaObject::invokeMethod(this, [this] {
            if (const auto* mode = findMode(activeMode_); mode && mode->expandWaterfall) {
                workspace_->setMaximumHeight(workspace_->currentWidget()->sizeHint().height());
            }
        }, Qt::QueuedConnection);
    });

    thread_.start();
    emit modeRequested(startMode->id, spectrumAveraging(*startMode));
    emit levelRequested(levelPercent);
    emit audioStartRequested(captureKey_, playbackKey_);
}

MainWindow::~MainWindow()
{
    settings_.setValue(settings::windowGeometry, saveGeometry());
    QMetaObject::invokeMethod(radio_, &Radio::shutdown, Qt::BlockingQueuedConnection);
    thread_.quit();
    thread_.wait();
}

void MainWindow::showMode(const QString& id, bool audioRunning, bool ready, bool canTransmit,
                          bool transmitting, bool waterfallIdActive)
{
    const auto index = selector_->findData(id);
    if (index < 0) {
        return;
    }

    const auto* mode = findMode(id);
    const QSignalBlocker block(selector_);
    selector_->setCurrentIndex(index);
    if (activeMode_ != id) {
        if (auto* oldPage = static_cast<ModePage*>(workspace_->currentWidget())) {
            oldPage->setRadioState(false, false);
            if (auto* sidePanel = oldPage->spectrumSidePanel()) {
                sidePanel->hide();
            }
        }
        activeMode_ = id;
        const QSignalBlocker blockAveraging(averagingAction_);
        averagingAction_->setChecked(spectrumAveraging(*mode));
        workspace_->setCurrentIndex(index);
        auto* page = static_cast<ModePage*>(workspace_->currentWidget());
        const bool kgstv = id == QStringLiteral("kgstv");
        const bool hsmodem = kgstv && isHsmodemMode(kgstvReceiveMode_);
        if (auto* sidePanel = page->spectrumSidePanel()) {
            sidePanel->setVisible(!kgstv || hsmodem);
        }
        workspace_->setMaximumHeight(mode->expandWaterfall ? page->sizeHint().height() : QWIDGETSIZE_MAX);
        if (auto* host = page->waterfallHost()) {
            host->layout()->addWidget(waterfallPanel_);
        } else if (waterfallPanel_->parentWidget() != digitalPage_) {
            digitalLayout_->addWidget(waterfallPanel_);
        }
        digitalLayout_->setStretchFactor(workspace_, mode->expandWaterfall ? 0 : 1);
        if (!page->waterfallHost()) {
            digitalLayout_->setStretchFactor(waterfallPanel_, mode->expandWaterfall ? 1 : 0);
        }
        if (auto* image = page->transmitImage()) {
            image->refreshOverlay();
        }
        waterfall_->setProfile(hsmodem ? kgstvMode(kgstvReceiveMode_) : *mode, page->waterfallHost());
        waterfall_->setRangeProfile(id, kgstvReceiveMode_);
        settings_.setValue(settings::mode, id);
    }
    auto* page = static_cast<ModePage*>(workspace_->currentWidget());
    page->setWaterfallIdActive(waterfallIdActive);
    page->setRadioState(ready && canTransmit, transmitting);
    txControls_->setVisible(mode->supportsTransmit);
    waterfallId_->setVisible(id != QStringLiteral("ft4-8"));
    if (!audioRunning) {
        waterfall_->clear();
    }

    audioRunning_ = audioRunning;
    transmitting_ = transmitting;
    updateAudioFileControls();
    updateOverlayAction();
}

void MainWindow::updateAudioFileControls()
{
    const bool canChangeSource = !replaying_ && !recording_ && !transmitting_;
    recordAudioAction_->setEnabled(canChangeSource && canRecord_);
    stopRecordingAction_->setEnabled(recording_);
    replayAudioAction_->setEnabled(!recording_ && !transmitting_);
    liveAudioAction_->setEnabled(replaying_);
    setupAction_->setEnabled(canChangeSource);
    txControls_->setEnabled(!replaying_);
    if (const auto* mode = findMode(activeMode_)) {
        waterfallId_->setEnabled(mode->waterfallIdLabel && !replaying_ && !transmitting_);
    }
    audioFileState_->setText(recording_ ? tr("WAV-Aufnahme läuft") : tr("RX-Quelle: WAV-Datei"));
    audioFileState_->setVisible(recording_ || replaying_);
}

bool MainWindow::spectrumAveraging(const ModeSpec& mode) const
{
    return settings_.value(settings::waterfallAveraging + mode.id,
                           kmaudio::defaultSpectrumAveraging(mode.waterfall.resolution)).toBool();
}

void MainWindow::showAbout()
{
    auto* dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("aboutKMdigiDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(520, 390);
    auto* layout = new QVBoxLayout(dialog);
    auto* details = new QTextBrowser;
    details->setOpenLinks(false);
    connect(details, &QTextBrowser::anchorClicked, dialog, [](const QUrl& link) {
        QDesktopServices::openUrl(link);
    });
    layout->addWidget(details);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);

    retranslateOnLanguageChange(dialog, [this, dialog, details] {
        dialog->setWindowTitle(tr("Über KMdigi"));
        auto html = QStringLiteral(
            "<h2>KMdigi %1</h2><p>Qt %2 · libft8 %3</p>"
            "<p><b>%4</b><br>Kurt Moraw (DJ0ABR)</p>"
            "<h3>%5</h3><ul>"
            "<li>MIT – KG-STV, Liquid DSP</li>"
            "<li>Apache-2.0 – libsgp4</li>"
            "<li>GPL-3.0-or-later – SSTV, Wasserfalltext, HS-Modem, MM-Bake</li>"
            "<li>GPL-3.0-only – PSK-Bake, libft8 / WSJT-X</li>"
            "<li>Unlicense / MIT No Attribution – miniaudio</li>"
            "<li>Qt – <a href='https://www.qt.io/development/open-source-lgpl-obligations'>GPL / LGPL</a></li>"
            "</ul><p><a href='https://github.com/dj0abr/KMdigi'>KMdigi · GitHub</a>"
            " · <a href='https://github.com/dj0abr/libft8/blob/main/COPYING'>libft8 GPLv3</a></p>")
            .arg(QStringLiteral(KMDIGI_VERSION), QString::fromLatin1(qVersion()),
                 QStringLiteral(KMDIGI_LIBFT8_VERSION), tr("Autor"), tr("Lizenzen"));
        const QDir licenses(QCoreApplication::applicationDirPath() + QStringLiteral("/../licenses"));
        if (licenses.exists()) {
            html += QStringLiteral("<p><a href='%1'>%2</a></p>")
                .arg(QUrl::fromLocalFile(licenses.absolutePath()).toString().toHtmlEscaped(),
                     tr("Mitgelieferte Lizenztexte öffnen"));
        }
        details->setHtml(html);
    });
    dialog->open();
}

void MainWindow::updateOverlayAction()
{
    auto* page = static_cast<ModePage*>(workspace_->currentWidget());
    const auto* image = page->transmitImage();
    overlayAction_->setEnabled(image && image->ready() && !transmitting_);
}

void applyDarkTheme()
{
    qApp->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(17, 23, 32));
    palette.setColor(QPalette::WindowText, QColor(227, 237, 248));
    palette.setColor(QPalette::Base, QColor(13, 21, 31));
    palette.setColor(QPalette::AlternateBase, QColor(24, 34, 46));
    palette.setColor(QPalette::Text, QColor(227, 237, 248));
    palette.setColor(QPalette::Button, QColor(32, 45, 59));
    palette.setColor(QPalette::ButtonText, QColor(227, 237, 248));
    palette.setColor(QPalette::PlaceholderText, QColor(145, 171, 195));
    palette.setColor(QPalette::Highlight, QColor(71, 180, 218));
    palette.setColor(QPalette::HighlightedText, QColor(7, 22, 28));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(124, 144, 161));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(124, 144, 161));
    qApp->setPalette(palette);

    qApp->setStyleSheet(QStringLiteral(R"(
        QMainWindow, QDialog { background: #111720; }
        QMenuBar, QMenu { background: #141c27; }
        QMenuBar::item:selected, QMenu::item:selected { background: #2a4458; }
        QFrame#panel { background: #19232f; border: 1px solid #2d3e50; border-radius: 8px; }
        QFrame#imageView, QPlainTextEdit {
            background: #101923; border: 1px solid #334a60; border-radius: 5px;
        }
        QPlainTextEdit { padding: 4px; }
        QPushButton {
            background: #233344; border: 1px solid #416079; border-radius: 5px;
            min-height: 21px; padding: 3px 10px;
        }
        QPushButton:hover { background: #2e475e; border-color: #78c8e7; }
        QPushButton:disabled { background: #202935; border-color: #324252; }
        QPushButton#sendButton:enabled { border-color: #a7803f; color: #ffd48d; }
        QProgressBar {
            background: #111a24; border: 1px solid #334a60; border-radius: 4px;
            text-align: center; min-height: 15px;
        }
        QProgressBar::chunk { background: #2a6682; border-radius: 3px; }
        QSlider::groove:horizontal { height: 5px; border-radius: 2px; background: #293c4e; }
        QSlider::sub-page:horizontal { border-radius: 2px; background: #c99a49; }
        QSlider::handle:horizontal {
            width: 12px; margin: -4px 0; border: 1px solid #d6a759;
            border-radius: 6px; background: #ffdb9d;
        }
        QSlider::groove:vertical { width: 5px; border-radius: 2px; background: #293c4e; }
        QSlider::add-page:vertical { border-radius: 2px; background: #58b9db; }
        QSlider::handle:vertical {
            height: 12px; margin: 0 -4px; border: 1px solid #77c3dc;
            border-radius: 6px; background: #c9ecfa;
        }
        QLabel#txValue { color: #ffd48d; font-weight: bold; }
        QStatusBar { color: #a2bad0; }
    )"));
}

} // namespace kmdigi
