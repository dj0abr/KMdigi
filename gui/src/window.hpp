#pragma once

#include "language.hpp"
#include "radio.hpp"
#include "waterfall.hpp"

#include <QMainWindow>
#include <QSettings>
#include <QThread>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QStackedWidget;
class QVBoxLayout;

namespace kmdigi {

class SetupDialog;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(quint16 sdrUdpPort, QWidget* parent = nullptr);
    ~MainWindow() override;

signals:
    void audioStartRequested(const QString& capture, const QString& playback);
    void modeRequested(const QString& id, bool averaging);
    void levelRequested(int percent);
    void captureGainRequested(const QString& capture, int percent);

private:
    void showMode(const QString& id, bool audioRunning, bool ready, bool canTransmit,
                  bool transmitting, bool waterfallIdActive = false);
    bool canChangeAudioSource() const;
    void updateAudioFileControls();
    void updateOverlayAction();
    void showAbout();
    bool spectrumAveraging(const ModeSpec& mode) const;

    QSettings settings_;
    UiLanguage language_;
    UiText radioStatus_;
    UiText captureNote_;
    UiText rigStatus_;
    QThread thread_;
    Radio* radio_;
    QComboBox* selector_;
    QCheckBox* waterfallId_;
    QWidget* txControls_;
    QAction* overlayAction_;
    QAction* recordAudioAction_;
    QAction* stopRecordingAction_;
    QAction* replayAudioAction_;
    QAction* liveAudioAction_;
    QWidget* digitalPage_;
    QVBoxLayout* digitalLayout_;
    QStackedWidget* workspace_;
    QWidget* waterfallPanel_;
    Waterfall* waterfall_;
    QLabel* state_;
    QLabel* audioFileState_;
    SetupDialog* setup_;
    QLabel* rigState_;
    QString activeMode_;
    QString setupMode_;
    QString captureKey_;
    QString activeCapture_;
    QString playbackKey_;
    int kgstvReceiveMode_ = 0;
    bool audioRunning_ = false;
    bool transmitting_ = false;
    bool canRecord_ = false;
    bool recording_ = false;
    bool replaying_ = false;
};

void applyDarkTheme();

} // namespace kmdigi
