#pragma once

#include "audio_interface.hpp"
#include "ft4_8.hpp"
#include "language.hpp"
#include "modes.hpp"

#include <QHash>

#include <functional>

class QTemporaryDir;

namespace kmdigi {

class Radio final : public QObject {
    Q_OBJECT

public:
    explicit Radio(QObject* parent = nullptr);
    void startTransmit(const QString& modeId, const QString& file, int mode,
                       const QString& callsign = QString(),
                       std::shared_ptr<const QTemporaryDir> imageDirectory = {}, bool announce = false);

    void ftCommand(const ft8::Command& command);

public slots:
    void selectMode(const QString& id, bool averaging);
    void setSpectrumAveraging(const QString& id, bool averaging);
    void setReceiveMode(const QString& id, int mode);
    void setFtStation(const kmdigi::FtStation& station);
    void setQrzApiKey(const QString& key);
    void startAudio(const QString& captureKey, const QString& playbackKey);
    void listDevices();
    void applyDevices(const QString& captureKey, const QString& playbackKey);
    void recordAudio(const QString& file);
    void stopAudioRecording();
    void replayAudio(const QString& file);
    void returnToLiveAudio();
    void startWaterfallText(const QString& modeId, const QString& text, int rowMs, int level);
    void stopTransmit(const QString& modeId);
    void sendText(const QString& modeId, const QByteArray& text);
    void setLevel(int percent);
    void setCaptureGain(const QString& capture, int percent);
    void shutdown();

signals:
    void stateChanged(const QString& modeId, bool audioRunning, bool ready, bool canTransmit,
                      bool transmitting, bool waterfallIdActive);
    void audioFileStateChanged(bool canRecord, bool recording, bool replaying);
    void statusChanged(const kmdigi::UiText& message);
    void captureChanged(const QString& capture);
    void captureGainChanged(const QString& capture, int percent, const kmdigi::UiText& note);
    void devicesChanged(const QStringList& capture, const QStringList& playback);
    void devicesApplied(const QString& captureKey, const QString& playbackKey);
    void receiveReset(const QString& modeId);
    void payloadReceived(const QString& modeId, const QByteArray& bytes);
    void spectrumReady(const QVector<float>& spectrum, const QVector<float>& waterfall);
    void ftUpdated(const kmdigi::FtUpdate& update);

private:
    void enumerateDevices();
    void startAudioSession(const QString& captureKey, const QString& playbackKey, bool replay = false);
    UiText stopAudioSession();
    void activateMode();
    void updatePlaybackLevel();
    void deactivateMode();
    void publishState();
    bool canRecordAudio() const;
    void handleModemEvent(const QByteArray& packet);
    void startTransmission(const QString& modeId, std::function<void(Modem&)> start,
                           std::shared_ptr<const QTemporaryDir> imageDirectory = {}, const QString& idText = {});
    void startModemTransmission(const std::function<void(Modem&)>& start);
    void handleWaterfallIdEvent(const QByteArray& packet);
    void clearWaterfallId();

    AudioInterface audio_;
    std::unique_ptr<Modem> modem_;
    std::unique_ptr<Modem> waterfallId_;
    std::function<void(Modem&)> startAfterWaterfallId_;
    std::shared_ptr<const QTemporaryDir> transmitImageDirectory_;
    const ModeSpec* selection_ = nullptr;
    QHash<QString, int> receiveModes_;
    FtStation ftStation_;
    QString qrzApiKey_;
    QString captureKey_ = defaultDeviceKey;
    QString playbackKey_ = defaultDeviceKey;
    std::uint32_t nextSession_ = 0;
    std::uint32_t audioSession_ = 0;
    std::uint32_t modemSession_ = 0;
    int levelPercent_ = 100;
    bool spectrumAveraging_ = true;
    bool audioStarted_ = false;
    bool recording_ = false;
    bool replaying_ = false;
    bool modemReady_ = false;
    bool stoppingTransmission_ = false;
    bool transmitting_ = false;
};

} // namespace kmdigi
