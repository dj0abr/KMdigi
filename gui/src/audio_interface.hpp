#pragma once

#include "language.hpp"
#include "udp_rxtx.hpp"

#include <KMaudio/KMaudio.hpp>

#include <QStringList>
#include <QVector>

#include <cstdint>
#include <optional>
#include <utility>

namespace kmdigi {

inline const QString defaultDeviceKey = QStringLiteral("default");
inline const QString disabledDeviceKey = QStringLiteral("disabled");
inline const QString deviceNamePrefix = QStringLiteral("name:");

class AudioInterface final : public QObject {
    Q_OBJECT

public:
    explicit AudioInterface(QObject* parent);
    ~AudioInterface() override;

    void refreshDevices();
    QStringList captureNames() const;
    QStringList playbackNames() const;
    void start(const QString& capture, const QString& playback, quint16 pcmOut, quint16 pcmIn,
               std::uint32_t session, std::uint32_t modemSession,
               kmaudio::SpectrumResolution resolution, bool averaging, bool replay = false);
    void stop();
    void shutdown();
    void setMode(std::uint32_t modemSession, kmaudio::SpectrumResolution resolution, bool averaging);
    void setSpectrum(kmaudio::SpectrumResolution resolution, bool averaging);
    void setPlaybackLevel(int percent);
    void setCaptureGain(int percent);
    void startRecording(const QString& file);
    void stopRecording();
    void prepareReplay(const QString& file);
    void setTimedAudio(kmaudio::TimedCapture handler);
    bool schedulePlayback(kmaudio::PlaybackWindow window, const std::int16_t* samples, std::size_t count);
    kmaudio::PlaybackProgress playbackProgress() const;
    void cancelScheduledPlayback();
    void finishPlayback();
    bool playbackPending() const;

signals:
    void failed(std::uint32_t session, const kmdigi::UiText& message);
    void captureGainChanged(int percent, const QByteArray& message);
    void recordingFailed(const QByteArray& message);
    void replayFinished(const QByteArray& message);
    void spectrumReady(const QVector<float>& spectrum, const QVector<float>& waterfall);

private:
    using DeviceList = QVector<std::pair<int, QString>>;

    static QStringList names(const DeviceList& devices);
    static int deviceId(const DeviceList& devices, const QString& key);
    QByteArray deviceArguments(const QString& capture, const QString& playback) const;
    void updateSpectrum(const QByteArray& reply, kmaudio::SpectrumResolution resolution);
    void openWorker();
    void resetWorker(const UiText& error = {});
    void readPending(bool notified = false);
    void readEvent(const QByteArray& packet);
    QByteArray request(const QByteArray& command);

    UdpRxTx udp_;
    std::optional<kmaudio::AudioInterface> worker_;
    std::uint32_t nextRequest_ = 0;
    std::uint32_t session_ = 0;
    std::uint32_t spectrumGeneration_ = 0;
    kmaudio::SpectrumResolution resolution_ = kmaudio::SpectrumResolution::standard;
    int playbackLevel_ = 100;
    bool waitingForReply_ = false;
    DeviceList capture_;
    DeviceList playback_;
    QList<QByteArray> pendingEvents_;
};

} // namespace kmdigi
