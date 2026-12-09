#include "audio_interface.hpp"

#include <KMaudio/SpectrumPacket.hpp>
#include <lwkit/ModuleEvent.hpp>

#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QScopedValueRollback>
#include <QVariant>

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace kmdigi {
namespace {

using namespace kmaudio::wire;
constexpr int requestTimeout = 5000;
constexpr int retryInterval = 350;

bool fromAudio(const QNetworkDatagram& packet)
{
    return packet.senderAddress() == QHostAddress::LocalHost && packet.senderPort() == controlPort;
}

} // namespace

AudioInterface::AudioInterface(QObject* parent)
    : QObject(parent), udp_(this)
{
    // Synchronous commands on the Radio thread read replies before processing asynchronous events.
    connect(&udp_, &QUdpSocket::readyRead, this, [this] { readPending(true); });
}

AudioInterface::~AudioInterface() = default;

void AudioInterface::openWorker()
{
    if (worker_) {
        return;
    }
    udp_.bindLoopback(guiPort);
    udp_.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 256 * 1024);
    try {
        worker_.emplace().startUdpControl();
    } catch (...) {
        resetWorker();
        throw;
    }
}

void AudioInterface::resetWorker(const UiText& error)
{
    const auto session = std::exchange(session_, 0);
    nextRequest_ = 0;
    pendingEvents_.clear();
    worker_.reset();
    udp_.close();
    if (session && error) {
        QMetaObject::invokeMethod(this, [this, session, error] { emit failed(session, error); },
                                  Qt::QueuedConnection);
    }
}

QByteArray AudioInterface::request(const QByteArray& command)
{
    const QScopedValueRollback<bool> waiting(waitingForReply_, true);
    openWorker();
    const QByteArray prefix = controlPrefix + QByteArray::number(++nextRequest_) + ' ';
    const auto message = prefix + command;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < requestTimeout) {
        try {
            udp_.send(message, controlPort);
        } catch (const std::exception& error) {
            resetWorker(errorText(error));
            throw;
        }
        const auto retryAt = std::min<qint64>(timer.elapsed() + retryInterval, requestTimeout);
        while (timer.elapsed() < retryAt) {
            if (!udp_.hasPendingDatagrams() &&
                !udp_.waitForReadyRead(std::max<qint64>(0, retryAt - timer.elapsed()))) {
                break;
            }
            const auto datagram = udp_.receiveDatagram(maxReplyBytes + 1);
            const auto packet = datagram.data();
            if (!fromAudio(datagram) || packet.size() > maxReplyBytes) {
                continue;
            }
            if (packet.startsWith("KME1") && packet.size() <= int(lwkit::maxEventBytes)) {
                pendingEvents_.append(packet);
            }
            if (!packet.startsWith(prefix)) {
                continue;
            }
            const auto newline = packet.indexOf('\n');
            const auto status = packet.mid(prefix.size(), newline < 0 ? -1 : newline - prefix.size());
            const auto payload = newline < 0 ? QByteArray{} : packet.mid(newline + 1);
            if (!pendingEvents_.isEmpty() || udp_.hasPendingDatagrams()) {
                QMetaObject::invokeMethod(this, [this] { readPending(); }, Qt::QueuedConnection);
            }
            if (status == "OK") {
                return payload;
            }
            if (status == "ERR") {
                throw std::runtime_error(payload.constData());
            }
        }
    }
    const auto error = [] { return tr("Zeitüberschreitung bei der UDP-Antwort von libKMaudio."); };
    resetWorker(error);
    throw UiError(error);
}

QStringList AudioInterface::names(const DeviceList& devices)
{
    QStringList result;
    for (const auto& device : devices) {
        result.append(device.second);
    }
    return result;
}

int AudioInterface::deviceId(const DeviceList& devices, const QString& key)
{
    if (key == defaultDeviceKey) {
        return defaultDevice;
    }
    if (key == disabledDeviceKey) {
        return disabledDevice;
    }

    const auto name = key.mid(deviceNamePrefix.size());
    const auto matches = [&name](const auto& device) { return device.second == name; };
    const auto current = std::find_if(devices.cbegin(), devices.cend(), matches);
    if (!key.startsWith(deviceNamePrefix) || current == devices.cend()) {
        throw UiError([name] { return tr("Audiogerät „%1“ ist nicht verfügbar.").arg(name); });
    }
    if (std::find_if(std::next(current), devices.cend(), matches) != devices.cend()) {
        throw UiError([name] { return tr("Audiogerät „%1“ ist mehrdeutig.").arg(name); });
    }
    return current->first;
}

void AudioInterface::refreshDevices()
{
    DeviceList capture, playback;
    const auto reply = request("DEVICES");
    for (const auto& line : reply.split('\n')) {
        if (line.isEmpty()) {
            continue;
        }
        const auto fields = line.split('\t');
        bool validId = false;
        const int id = fields.value(1).toInt(&validId);
        if (fields.size() != 3 || (fields[0] != "C" && fields[0] != "P") || !validId || id < 1) {
            throw UiError([] { return tr("Ungültige UDP-Audiogeräteliste."); });
        }
        auto& devices = fields[0] == "C" ? capture : playback;
        devices.append({id, QString::fromUtf8(QByteArray::fromPercentEncoding(fields[2]))});
    }
    capture_.swap(capture);
    playback_.swap(playback);
}

QStringList AudioInterface::captureNames() const { return names(capture_); }
QStringList AudioInterface::playbackNames() const { return names(playback_); }

QByteArray AudioInterface::deviceArguments(const QString& capture, const QString& playback) const
{
    return QByteArray::number(deviceId(capture_, capture)) + ' ' +
           QByteArray::number(deviceId(playback_, playback));
}

void AudioInterface::updateSpectrum(const QByteArray& reply, kmaudio::SpectrumResolution resolution)
{
    bool valid = false;
    const auto generation = reply.toUInt(&valid);
    if (!valid) {
        const auto error = [] { return tr("Ungültige UDP-Spektrumgeneration."); };
        resetWorker(error);
        throw UiError(error);
    }
    spectrumGeneration_ = generation;
    resolution_ = resolution;
}

void AudioInterface::start(const QString& capture, const QString& playback, quint16 pcmOut, quint16 pcmIn,
                           std::uint32_t session, std::uint32_t modemSession,
                           kmaudio::SpectrumResolution resolution, bool averaging, bool replay)
{
    const auto reply = request((replay ? "START_FILE " : "START ") + deviceArguments(capture, playback) + ' ' +
                               QByteArray::number(pcmOut) + ' ' + QByteArray::number(pcmIn) + ' ' +
                               QByteArray::number(session) + ' ' + QByteArray::number(modemSession) + ' ' +
                               QByteArray::number(int(resolution)) + ' ' + QByteArray::number(playbackLevel_) +
                               ' ' + QByteArray::number(int(averaging)));
    updateSpectrum(reply, resolution);
    session_ = session;
}

void AudioInterface::stop()
{
    if (std::exchange(session_, 0) && worker_) {
        request("STOP");
    }
}

void AudioInterface::shutdown()
{
    resetWorker();
}

void AudioInterface::setMode(std::uint32_t modemSession, kmaudio::SpectrumResolution resolution,
                             bool averaging)
{
    updateSpectrum(request("MODE " + QByteArray::number(modemSession) + ' ' +
                           QByteArray::number(int(resolution)) + ' ' +
                           QByteArray::number(int(averaging))), resolution);
}

void AudioInterface::setSpectrum(kmaudio::SpectrumResolution resolution, bool averaging)
{
    updateSpectrum(request("SPECTRUM " + QByteArray::number(int(resolution)) + ' ' +
                           QByteArray::number(int(averaging))), resolution);
}

void AudioInterface::setPlaybackLevel(int percent)
{
    playbackLevel_ = std::clamp(percent, 0, kmaudio::wire::maxPlaybackLevel);
    if (session_) {
        request("LEVEL " + QByteArray::number(playbackLevel_));
    }
}

void AudioInterface::setCaptureGain(int percent)
{
    if (session_) {
        request("GAIN " + QByteArray::number(std::clamp(percent, 0, 100)));
    }
}

void AudioInterface::startRecording(const QString& file)
{
    openWorker();
    worker_->startRecording(std::filesystem::path(file.toStdU16String()));
}

void AudioInterface::stopRecording()
{
    if (worker_) {
        worker_->stopRecording();
    }
}

void AudioInterface::prepareReplay(const QString& file)
{
    if (!file.isEmpty()) {
        openWorker();
    }
    if (worker_) {
        worker_->prepareReplay(std::filesystem::path(file.toStdU16String()));
    }
}

void AudioInterface::setTimedAudio(kmaudio::TimedCapture handler)
{
    if (worker_) worker_->setTimedAudio(std::move(handler));
}

bool AudioInterface::schedulePlayback(kmaudio::PlaybackWindow window, const std::int16_t* samples, std::size_t count)
{
    return worker_ && worker_->schedulePlayback(window, samples, count);
}

kmaudio::PlaybackProgress AudioInterface::playbackProgress() const
{
    return worker_ ? worker_->playbackProgress() : kmaudio::PlaybackProgress{};
}

void AudioInterface::cancelScheduledPlayback()
{
    if (worker_) worker_->cancelScheduledPlayback();
}

void AudioInterface::finishPlayback()
{
    if (worker_) worker_->finishPlayback();
}

bool AudioInterface::playbackPending() const
{
    return worker_ && worker_->playbackPending();
}

void AudioInterface::readEvent(const QByteArray& packet)
{
    lwkit::ModuleEvent event{};
    if (!session_ || !lwkit::decodeEvent(packet.constData(), packet.size(), event) || event.session != session_) {
        return;
    }
    const QByteArray text(event.text.data(), int(event.text.size()));
    if (event.kind == lwkit::EventKind::failed) {
        emit failed(session_, [text] { return translateModuleMessage(text); });
    } else if (event.kind == lwkit::EventKind::captureGain) {
        emit captureGainChanged(static_cast<int>(event.value), text);
    } else if (event.kind == lwkit::EventKind::captureGainError) {
        emit captureGainChanged(-1, text);
    } else if (event.kind == lwkit::EventKind::recordingFailed) {
        emit recordingFailed(text);
    } else if (event.kind == lwkit::EventKind::replayFinished) {
        emit replayFinished(text);
    }
}

void AudioInterface::readPending(bool notified)
{
    if (waitingForReply_) {
        return;
    }
    const auto events = std::exchange(pendingEvents_, {});
    for (const auto& event : events) {
        readEvent(event);
    }
    // A readyRead notification can outlive the datagram read by request().
    // receiveDatagram() also rearms the socket when that notification arrives late.
    while (udp_.state() == QAbstractSocket::BoundState &&
           (std::exchange(notified, false) || udp_.hasPendingDatagrams())) {
        const auto datagram = udp_.receiveDatagram(maxReplyBytes + 1);
        if (!session_ || !fromAudio(datagram)) {
            continue;
        }
        const auto packet = datagram.data();
        if (packet.startsWith("KME1")) {
            readEvent(packet);
        } else {
            kmaudio::SpectrumFrame frame;
            if (!kmaudio::decodeSpectrumPacket(packet.constData(), packet.size(), frame) ||
                frame.generation != spectrumGeneration_ || frame.resolution != resolution_) {
                continue;
            }
            const QVector<float> trace(frame.spectrum.begin(), frame.spectrum.end());
            const auto row = resolution_ == kmaudio::SpectrumResolution::narrowband
                ? QVector<float>(frame.waterfall.begin(), frame.waterfall.end()) : trace;
            emit spectrumReady(trace, row);
        }
    }
}

} // namespace kmdigi
