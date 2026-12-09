#include "radio.hpp"
#include "udp_modem.hpp"

#include <KMhsmodem/HsmodemProtocol.hpp>
#include <KMkgstv/KMkgstv.hpp>
#include <KMrtty/KMrtty.hpp>
#include <KMsstv/KMsstv.hpp>
#include <KMwaterfalltext/WaterfallTextProtocol.hpp>

#include <lwkit/ModuleEvent.hpp>

#include <QDebug>
#include <QPointer>

#include <stdexcept>
#include <utility>

namespace kmdigi {
namespace {

constexpr auto modemInputPort = kmrtty::RttyInterface::defaultRxAudioPort;
constexpr auto playbackPort = kmaudio::wire::defaultPlaybackPort;
static_assert(kmaudio::wire::sampleRate == kmrtty::RttyInterface::sampleRate &&
              kmaudio::wire::sampleRate == kmsstv::SstvInterface::sampleRate &&
              kmaudio::wire::sampleRate == kmkgstv::KgstvInterface::sampleRate &&
              kmaudio::wire::sampleRate == kmhsmodem::wire::sampleRate);

} // namespace

Radio::Radio(QObject* parent)
    : QObject(parent), audio_(this), selection_(&modes().front())
{
    qRegisterMetaType<UiText>("kmdigi::UiText");
    qRegisterMetaType<FtStation>("kmdigi::FtStation");
    qRegisterMetaType<FtUpdate>("kmdigi::FtUpdate");
    connect(&audio_, &AudioInterface::spectrumReady, this, [this](const auto& trace, const auto& row) {
        if (modem_) {
            emit spectrumReady(trace, row);
        }
    });
    connect(&audio_, &AudioInterface::failed, this,
            [this](std::uint32_t session, const UiText& message) {
        if (audioStarted_ && session == audioSession_) {
            stopAudioSession();
            const auto error = [message] { return tr("Audiothread · libKMaudio · %1").arg(message()); };
            qWarning().noquote() << error();
            emit statusChanged(error);
            publishState();
        }
    });
    connect(&audio_, &AudioInterface::captureGainChanged, this,
            [this](int percent, const QByteArray& message) {
        if (canRecordAudio()) {
            emit captureGainChanged(captureKey_, percent, [percent, message] {
                if (percent < 0) {
                    return translateModuleMessage(message);
                }
                auto note = QString::fromUtf8(message);
                if (!note.isEmpty()) {
                    note += QLatin1Char('\n');
                }
                return note + tr("Systempegel des Aufnahmegeräts. Die Änderung gilt auch für andere Anwendungen.");
            });
        }
    });
    connect(&audio_, &AudioInterface::recordingFailed, this, [this](const QByteArray& message) {
        if (std::exchange(recording_, false)) {
            emit statusChanged([message] { return tr("WAV-Aufnahme: %1").arg(translateModuleMessage(message)); });
            publishState();
        }
    });
    connect(&audio_, &AudioInterface::replayFinished, this, [this](const QByteArray& message) {
        if (replaying_) {
            emit statusChanged([message] {
                return message.isEmpty() ? tr("WAV-Wiedergabe beendet")
                                         : tr("WAV-Wiedergabe: %1").arg(translateModuleMessage(message));
            });
        }
    });
}

void Radio::selectMode(const QString& id, bool averaging)
{
    const auto* next = findMode(id);
    if (!next) {
        return;
    }
    if (next == selection_) {
        setSpectrumAveraging(id, averaging);
        return;
    }

    deactivateMode();
    selection_ = next;
    spectrumAveraging_ = averaging;
    if (audioStarted_) {
        try {
            activateMode();
            emit statusChanged([mode = selection_] { return tr("%1 bereit").arg(mode->displayName()); });
        } catch (const std::exception& error) {
            deactivateMode();
            emit statusChanged([mode = selection_, detail = errorText(error)] {
                return tr("%1: %2").arg(mode->displayName(), detail());
            });
        }
    }
    publishState();
}

void Radio::setSpectrumAveraging(const QString& id, bool averaging)
{
    if (id != selection_->id || averaging == spectrumAveraging_) {
        return;
    }
    try {
        if (audioStarted_) {
            audio_.setSpectrum(selection_->waterfall.resolution, averaging);
        }
        spectrumAveraging_ = averaging;
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("FFT-Mittelung: %1").arg(detail()); });
    }
}

void Radio::setReceiveMode(const QString& id, int mode)
{
    const auto previous = receiveModes_.value(id);
    receiveModes_.insert(id, mode);
    if (id != selection_->id || !audioStarted_) {
        return;
    }

    const bool switchBackend = id == QStringLiteral("kgstv") &&
        isHsmodemMode(previous) != isHsmodemMode(mode);
    if (switchBackend || !modem_) {
        deactivateMode();
        try {
            activateMode();
            emit statusChanged([mode = selection_] { return tr("%1 bereit").arg(mode->displayName()); });
        } catch (const std::exception& error) {
            deactivateMode();
            emit statusChanged([detail = errorText(error)] { return tr("RX-Modulation: %1").arg(detail()); });
        }
        publishState();
        return;
    }

    try {
        modem_->setReceiveMode(mode);
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("RX-Modulation: %1").arg(detail()); });
    }
}

void Radio::setFtStation(const FtStation& station)
{
    ftStation_ = station;
    if (selection_->id == QStringLiteral("ft4-8") && modem_) {
        try {
            static_cast<FtModem&>(*modem_).setStation(station);
        } catch (const std::exception& error) {
            deactivateMode();
            emit statusChanged([detail = errorText(error)] { return tr("FT4/8: %1").arg(detail()); });
            publishState();
        }
    }
}

void Radio::setQrzApiKey(const QString& key)
{
    qrzApiKey_ = key.trimmed();
    if (selection_->id == QStringLiteral("ft4-8") && modem_) {
        static_cast<FtModem&>(*modem_).setQrzApiKey(qrzApiKey_);
    }
}

void Radio::ftCommand(const ft8::Command& command)
{
    if (selection_->id == QStringLiteral("ft4-8") && modemReady_ && audioStarted_ && !replaying_ &&
        playbackKey_ != disabledDeviceKey) {
        static_cast<FtModem&>(*modem_).command(command);
    }
}

void Radio::enumerateDevices()
{
    audio_.refreshDevices();
    emit devicesChanged(audio_.captureNames(), audio_.playbackNames());
}

void Radio::listDevices()
{
    try {
        if (!audioStarted_) {
            enumerateDevices();
        } else {
            emit devicesChanged(audio_.captureNames(), audio_.playbackNames());
        }
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("Audiogeräte: %1").arg(detail()); });
    }
}

void Radio::startAudioSession(const QString& captureKey, const QString& playbackKey, bool replay)
{
    if (!replay) {
        enumerateDevices();
    }
    audioSession_ = ++nextSession_;
    const bool hsmodem = selection_->id == QStringLiteral("kgstv") &&
                         isHsmodemMode(receiveModes_.value(selection_->id));
    try {
        activateMode();
    } catch (const std::exception& error) {
        throw UiError([mode = selection_, hsmodem, detail = errorText(error)] {
            return tr("%1 · %2").arg(hsmodem ? QStringLiteral("HSmodem") : mode->displayName(), detail());
        });
    }
    try {
        audio_.start(captureKey, playbackKey, modemInputPort, playbackPort, audioSession_,
                     modemSession_, selection_->waterfall.resolution, spectrumAveraging_, replay);
    } catch (const std::exception& error) {
        throw UiError([detail = errorText(error)] { return tr("libKMaudio · %1").arg(detail()); });
    }

    audioStarted_ = true;
    replaying_ = replay;
    if (!replay) {
        captureKey_ = captureKey;
        playbackKey_ = playbackKey;
        if (captureKey_ != disabledDeviceKey) {
            emit captureChanged(captureKey_);
        }
    }
}

void Radio::startAudio(const QString& captureKey, const QString& playbackKey)
{
    if (!audioStarted_) {
        captureKey_ = captureKey;
        playbackKey_ = playbackKey;
        try {
            startAudioSession(captureKey, playbackKey);
            emit statusChanged([mode = selection_] { return tr("%1 bereit").arg(mode->displayName()); });
        } catch (const std::exception& error) {
            stopAudioSession();
            const auto message = [detail = errorText(error)] { return tr("Audiostart · %1").arg(detail()); };
            qWarning().noquote() << message();
            emit statusChanged(message);
        }
    }
    publishState();
}

UiText Radio::stopAudioSession()
{
    UiText recordingError;
    if (std::exchange(recording_, false)) {
        try {
            audio_.stopRecording();
        } catch (const std::exception& error) {
            recordingError = errorText(error);
        }
    }
    if (canRecordAudio()) {
        emit captureChanged({});
    }
    deactivateMode();
    audioSession_ = 0;
    audioStarted_ = false;
    replaying_ = false;
    try {
        audio_.stop();
        return recordingError;
    } catch (const std::exception& error) {
        return errorText(error);
    }
}

void Radio::applyDevices(const QString& captureKey, const QString& playbackKey)
{
    if (recording_ || replaying_ || transmitting_) {
        return;
    }
    const bool restart = audioStarted_;
    const auto previousCapture = captureKey_;
    const auto previousPlayback = playbackKey_;
    try {
        if (restart) {
            const auto error = stopAudioSession();
            if (error) {
                throw UiError(error);
            }
        }
        startAudioSession(captureKey, playbackKey);
        emit devicesApplied(captureKey, playbackKey);
        emit statusChanged([mode = selection_] { return tr("%1 bereit").arg(mode->displayName()); });
    } catch (const std::exception& error) {
        stopAudioSession();
        UiText recovery;
        if (restart) {
            try {
                startAudioSession(previousCapture, previousPlayback);
                recovery = [] { return tr(" · Bisherige Geräte wieder aktiv"); };
            } catch (const std::exception& recoveryError) {
                stopAudioSession();
                recovery = [detail = errorText(recoveryError)] {
                    return tr(" · Neustart fehlgeschlagen: %1").arg(detail());
                };
            }
        }
        emit statusChanged([detail = errorText(error), recovery = std::move(recovery)] {
            const auto message = tr("Audiogeräte: %1").arg(detail());
            return recovery ? message + recovery() : message;
        });
    }
    publishState();
}

bool Radio::canRecordAudio() const
{
    return audioStarted_ && !replaying_ && captureKey_ != disabledDeviceKey;
}

void Radio::recordAudio(const QString& file)
{
    if (!canRecordAudio() || recording_ || transmitting_ || file.isEmpty()) {
        return;
    }
    try {
        audio_.startRecording(file);
        recording_ = true;
        emit statusChanged([] { return tr("WAV-Aufnahme läuft"); });
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("WAV-Aufnahme: %1").arg(detail()); });
    }
    publishState();
}

void Radio::stopAudioRecording()
{
    if (!std::exchange(recording_, false)) {
        return;
    }
    try {
        audio_.stopRecording();
        emit statusChanged([] { return tr("WAV-Aufnahme gespeichert"); });
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("WAV-Aufnahme: %1").arg(detail()); });
    }
    publishState();
}

void Radio::replayAudio(const QString& file)
{
    if (recording_ || transmitting_ || file.isEmpty()) {
        return;
    }
    try {
        audio_.prepareReplay(file);
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("WAV-Wiedergabe: %1").arg(detail()); });
        return;
    }
    const bool resumeLive = audioStarted_ && !replaying_;
    try {
        if (const auto error = stopAudioSession()) {
            throw UiError(error);
        }
        startAudioSession(disabledDeviceKey, disabledDeviceKey, true);
        emit statusChanged([] { return tr("WAV-Wiedergabe läuft"); });
    } catch (const std::exception& error) {
        stopAudioSession();
        audio_.prepareReplay({});
        if (resumeLive) {
            startAudio(captureKey_, playbackKey_);
        }
        emit statusChanged([detail = errorText(error)] { return tr("WAV-Wiedergabe: %1").arg(detail()); });
    }
    publishState();
}

void Radio::returnToLiveAudio()
{
    if (!replaying_) {
        return;
    }
    stopAudioSession();
    if (captureKey_ == disabledDeviceKey && playbackKey_ == disabledDeviceKey) {
        emit statusChanged([] { return tr("Live-Empfang deaktiviert"); });
        publishState();
    } else {
        startAudio(captureKey_, playbackKey_);
    }
}

void Radio::activateMode()
{
    const int mode = receiveModes_.value(selection_->id);
    if (selection_->id == QStringLiteral("ft4-8")) {
        auto ft = std::make_unique<FtModem>(audio_, ftStation_);
        ft->setQrzApiKey(qrzApiKey_);
        connect(ft.get(), &FtModem::updated, this, &Radio::ftUpdated);
        modem_ = std::move(ft);
    } else {
        modem_ = selection_->id == QStringLiteral("kgstv") && isHsmodemMode(mode) ?
            makeHsmodemInterface() : selection_->makeModem();
    }
    modemSession_ = ++nextSession_;
    connect(modem_.get(), &Modem::eventReceived, this, &Radio::handleModemEvent, Qt::QueuedConnection);
    connect(modem_.get(), &Modem::payloadReceived, this, [this](const QByteArray& bytes) {
        emit payloadReceived(selection_->id, bytes);
    });
    if (audioStarted_) {
        audio_.setMode(modemSession_, selection_->waterfall.resolution, spectrumAveraging_);
    }
    updatePlaybackLevel();
    modem_->enable({modemInputPort, playbackPort, modemSession_, mode});
    emit receiveReset(selection_->id);
}

void Radio::deactivateMode()
{
    modemReady_ = false;
    modemSession_ = 0;
    stoppingTransmission_ = false;
    clearWaterfallId();
    if (modem_) {
        modem_->disable();
        modem_.reset();
        emit receiveReset(selection_->id);
    }
    transmitting_ = false;
    transmitImageDirectory_.reset();
}

void Radio::publishState()
{
    const bool ready = audioStarted_ && modemReady_;
    emit stateChanged(selection_->id, audioStarted_, ready,
                      ready && !replaying_ && selection_->supportsTransmit && playbackKey_ != disabledDeviceKey,
                      transmitting_, bool(waterfallId_));
    emit audioFileStateChanged(canRecordAudio(), recording_, replaying_);
}

void Radio::startTransmit(const QString& modeId, const QString& file, int mode,
                          const QString& callsign,
                          std::shared_ptr<const QTemporaryDir> imageDirectory, bool announce)
{
    const auto label = announce && modeId == selection_->id && selection_->waterfallIdLabel ?
        selection_->waterfallIdLabel(mode) : QString{};
    const auto idText = label.isEmpty() ? QString{} : QStringLiteral("KMDIGI ") + label;
    startTransmission(modeId, [file, mode, callsign](Modem& modem) {
        modem.startTransmit(file, mode, callsign);
    }, std::move(imageDirectory), idText);
}

void Radio::startWaterfallText(const QString& modeId, const QString& text, int rowMs, int level)
{
    startTransmission(modeId, [text, rowMs, level](Modem& modem) { modem.startWaterfallText(text, rowMs, level); });
}

void Radio::startTransmission(const QString& modeId, std::function<void(Modem&)> start,
                              std::shared_ptr<const QTemporaryDir> imageDirectory, const QString& idText)
{
    if (modeId != selection_->id || !selection_->supportsTransmit || !audioStarted_ || !modemReady_ ||
        transmitting_ || replaying_ ||
        playbackKey_ == disabledDeviceKey) {
        publishState();
        return;
    }
    // Keep prepared images alive through the ID and the asynchronous image transfer.
    transmitImageDirectory_ = std::move(imageDirectory);
    if (idText.isEmpty()) {
        startModemTransmission(start);
        return;
    }

    try {
        waterfallId_ = makeWaterfallTextInterface();
        const QPointer<Modem> sender(waterfallId_.get());
        connect(waterfallId_.get(), &Modem::eventReceived, this, [this, sender](const QByteArray& packet) {
            if (sender && sender == waterfallId_.get()) {
                handleWaterfallIdEvent(packet);
            }
        }, Qt::QueuedConnection);
        // Both senders share the playback session. The ID's end marker releases
        // its PCM socket before the main modem sends its own start marker.
        waterfallId_->enable({0, playbackPort, modemSession_});
        waterfallId_->startWaterfallText(idText, kmwaterfalltext::wire::defaultRowMs,
                                        kmwaterfalltext::wire::defaultLevel);
        startAfterWaterfallId_ = std::move(start);
        transmitting_ = true;
        emit statusChanged([idText] { return tr("Wasserfall-ID: %1").arg(idText); });
    } catch (const std::exception& error) {
        clearWaterfallId();
        transmitImageDirectory_.reset();
        emit statusChanged([detail = errorText(error)] { return tr("Wasserfall-ID: %1").arg(detail()); });
    }
    publishState();
}

void Radio::startModemTransmission(const std::function<void(Modem&)>& start)
{
    try {
        start(*modem_);
        transmitting_ = true;
        emit statusChanged([mode = selection_] { return tr("%1 bereitet die Sendung vor").arg(mode->displayName()); });
    } catch (const std::exception& error) {
        if (dynamic_cast<const ModemTransportError*>(&error)) {
            deactivateMode();
        }
        transmitting_ = false;
        transmitImageDirectory_.reset();
        emit statusChanged([detail = errorText(error)] { return tr("Sendestart: %1").arg(detail()); });
    }
    publishState();
}

void Radio::clearWaterfallId()
{
    startAfterWaterfallId_ = {};
    waterfallId_.reset(); // Joins the worker and emits an abort marker if still transmitting.
}

void Radio::handleWaterfallIdEvent(const QByteArray& packet)
{
    using lwkit::EventKind;
    lwkit::ModuleEvent event{};
    if (!lwkit::decodeEvent(packet.constData(), packet.size(), event) || event.session != modemSession_) {
        return;
    }
    if (event.kind == EventKind::txFinished) {
        auto start = std::move(startAfterWaterfallId_);
        clearWaterfallId();
        startModemTransmission(start);
    } else if (event.kind == EventKind::txAborted || event.kind == EventKind::failed ||
               event.kind == EventKind::txFailed) {
        clearWaterfallId();
        transmitting_ = false;
        transmitImageDirectory_.reset();
        emit statusChanged([message = QByteArray(event.text.data(), int(event.text.size()))] {
            return message.isEmpty() ? tr("Wasserfall-ID wurde abgebrochen")
                                     : tr("Wasserfall-ID: %1").arg(translateModuleMessage(message));
        });
        publishState();
    }
}

void Radio::stopTransmit(const QString& modeId)
{
    if (modeId != selection_->id || !modem_ || !transmitting_ || stoppingTransmission_) {
        return;
    }
    if (waterfallId_) {
        clearWaterfallId();
        transmitting_ = false;
        transmitImageDirectory_.reset();
        emit statusChanged([mode = selection_] { return tr("Sendung gestoppt · %1 bereit").arg(mode->displayName()); });
        publishState();
        return;
    }
    stoppingTransmission_ = true;
    try {
        modem_->stopTransmit();
    } catch (const std::exception& error) {
        deactivateMode();
        emit statusChanged([detail = errorText(error)] { return tr("Sendestopp: %1").arg(detail()); });
    }
    publishState();
}

void Radio::sendText(const QString& modeId, const QByteArray& text)
{
    if (modeId == QStringLiteral("ft4-8") && modeId == selection_->id && modemReady_ &&
        audioStarted_ && !replaying_ && playbackKey_ != disabledDeviceKey) {
        modem_->sendText(text);
        return;
    }
    if (modeId != QStringLiteral("rtty") || modeId != selection_->id ||
        !modem_ || !transmitting_ || stoppingTransmission_ || waterfallId_) {
        return;
    }
    try {
        modem_->sendText(text);
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("RTTY-Sendetext: %1").arg(detail()); });
    }
}

void Radio::updatePlaybackLevel()
{
    const auto limit = playbackLevelAtFullScale(selection_->id, receiveModes_.value(selection_->id));
    audio_.setPlaybackLevel((levelPercent_ * limit + 50) / 100);
}

void Radio::setLevel(int percent)
{
    levelPercent_ = qBound(0, percent, 100);
    try {
        updatePlaybackLevel();
    } catch (const std::exception& error) {
        emit statusChanged([detail = errorText(error)] { return tr("Sendepegel: %1").arg(detail()); });
    }
}

void Radio::setCaptureGain(const QString& capture, int percent)
{
    if (canRecordAudio() && capture == captureKey_) {
        try {
            audio_.setCaptureGain(percent);
        } catch (const std::exception& error) {
            emit statusChanged([detail = errorText(error)] { return tr("RX-Pegel: %1").arg(detail()); });
        }
    }
}

void Radio::shutdown()
{
    stopAudioSession();
    audio_.shutdown();
}

void Radio::handleModemEvent(const QByteArray& packet)
{
    using lwkit::EventKind;
    lwkit::ModuleEvent event{};
    if (!lwkit::decodeEvent(packet.constData(), packet.size(), event)) {
        return;
    }
    const QByteArray message(event.text.data(), int(event.text.size()));
    if (!modem_ || event.session != modemSession_) {
        return;
    }
    switch (event.kind) {
    case EventKind::ready:
        modemReady_ = true;
        publishState();
        break;
    case EventKind::failed:
        deactivateMode();
        emit statusChanged([mode = selection_, message] {
            return tr("%1: %2").arg(mode->displayName(), translateModuleMessage(message));
        });
        publishState();
        break;
    case EventKind::notice:
        emit statusChanged([message] { return translateModuleMessage(message); });
        break;
    case EventKind::txStarted:
        if (selection_->id == QStringLiteral("ft4-8") && !transmitting_) {
            transmitting_ = true;
            publishState();
        }
        if (!stoppingTransmission_) {
            emit statusChanged([mode = selection_] { return tr("%1 sendet").arg(mode->displayName()); });
        }
        break;
    case EventKind::txFinished:
    case EventKind::txAborted:
    case EventKind::txFailed:
        transmitting_ = stoppingTransmission_ = false;
        transmitImageDirectory_.reset();
        if (event.kind == EventKind::txFailed) {
            emit statusChanged([message] { return tr("Senden: %1").arg(translateModuleMessage(message)); });
        } else if (event.kind == EventKind::txAborted) {
            emit statusChanged([mode = selection_] { return tr("Sendung gestoppt · %1 bereit").arg(mode->displayName()); });
        } else {
            emit statusChanged([mode = selection_] { return tr("Sendung beendet · %1 bereit").arg(mode->displayName()); });
        }
        publishState();
        break;
    default:
        break;
    }
}

} // namespace kmdigi
