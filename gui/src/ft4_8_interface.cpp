#include "ft4_8.hpp"

#include "audio_interface.hpp"

#include <lwkit/ModuleEvent.hpp>

#include <QDir>
#include <QStandardPaths>

#include <array>
#include <filesystem>
#include <utility>

namespace kmdigi {
namespace {
using ft8::Command;
using Type = Command::Type;
using lwkit::EventKind;

static_assert(ft8::sample_rate == kmaudio::wire::sampleRate);
} // namespace

FtModem::FtModem(AudioInterface& audio, FtStation station)
    : audio_(audio), station_(std::move(station))
{
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.setInterval(8);
    connect(&timer_, &QTimer::timeout, this, &FtModem::poll);
}

FtModem::~FtModem() { disable(); }

void FtModem::enable(ModemPorts ports)
{
    session_ = ports.session;
    mode_ = ports.receiveMode == int(ft8::Mode::FT4) ? ft8::Mode::FT4 : ft8::Mode::FT8;
    if (pendingStation_) {
        station_ = std::move(*pendingStation_);
        pendingStation_.reset();
    }
    startReceiver();
    timer_.start();
    report(EventKind::ready);
}

void FtModem::startReceiver()
{
    ft8::Config config;
    config.mode = mode_;
    config.callsign = station_.callsign.toStdString();
    config.locator = station_.locator.toStdString();
    config.tx_hz = station_.audioHz;
    config.qrz_api_key = qrzApiKey_.toStdString();
    config.dial_frequency_hz = station_.dial.txHz;
    config.rx_dial_frequency_hz = station_.dial.rxHz;
    if (!station_.dial.satellite.isEmpty()) {
        config.prop_mode = "SAT";
        config.sat_name = station_.dial.satellite.toStdString();
    }
    config.adif_log_path.clear();
    const auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!data.isEmpty() && QDir().mkpath(data)) {
        const auto path = QDir(data).filePath(QStringLiteral("ft4-8.adi"));
        config.adif_log_path = std::filesystem::path(path.toStdU16String());
    }

    std::shared_ptr<ft8::Transceiver> receiver;
    try {
        receiver = std::make_shared<ft8::Transceiver>(config);
    } catch (const std::invalid_argument&) {
        if (config.callsign.empty() && config.locator.empty()) throw;
        config.callsign.clear();
        config.locator.clear();
        receiver = std::make_shared<ft8::Transceiver>(config);
        report(EventKind::notice, tr("FT4/8: Rufzeichen und Locator prüfen.").toUtf8());
    }
    if (receiver_) {
        audio_.setTimedAudio({});
        receiver_->stop();
    }
    receiver_ = std::move(receiver);
    abortRequest_ = transmitRequest_ = 0;
    timing_.reset();
    dialLocked_ = false;
    stationConfigured_ = !config.callsign.empty();
    audio_.setTimedAudio([receiver = std::weak_ptr(receiver_)](
                             kmaudio::AudioTime first, const std::int16_t* samples, std::size_t count) {
        if (const auto active = receiver.lock()) {
            active->submit_audio(ft8::sample_index(first), {samples, count});
        }
    });
}

void FtModem::disable() noexcept
{
    timer_.stop();
    if (receiver_) {
        audio_.setTimedAudio({});
        receiver_->stop();
        receiver_.reset();
    }
    playbackId_ = 0;
    session_ = 0;
}

void FtModem::setStation(FtStation station)
{
    const bool dialChanged = station.dial != station_.dial;
    // Keep an active exchange on its original dial frequencies. Satellite metadata
    // is part of libft8's logbook configuration, so a change opens a fresh receiver.
    if (dialChanged && (playbackId_ || timing_ || dialLocked_ || abortRequest_ || transmitRequest_)) {
        pendingStation_ = std::move(station);
        return;
    }
    pendingStation_.reset();
    if (playbackId_ || timing_) return;
    if (!dialChanged && station_.callsign == station.callsign && station_.locator == station.locator) {
        if (station_.audioHz != station.audioHz) {
            Command command(Type::SetTxFrequency);
            command.tx_hz = station.audioHz;
            this->command(std::move(command));
        }
        station_ = std::move(station);
        return;
    }
    auto previous = std::exchange(station_, std::move(station));
    try {
        startReceiver();
    } catch (...) {
        station_ = std::move(previous);
        throw;
    }
}

void FtModem::setQrzApiKey(const QString& key)
{
    // libft8 takes the key at construction. Leave any active exchange running.
    qrzApiKey_ = key;
}

void FtModem::setReceiveMode(int mode)
{
    const auto selected = mode == int(ft8::Mode::FT4) ? ft8::Mode::FT4 : ft8::Mode::FT8;
    if (selected == mode_) return;
    stopTransmit();
    mode_ = selected;
    Command change(Type::SetMode);
    change.mode = mode_;
    command(std::move(change));
}

void FtModem::stopTransmit()
{
    if (!receiver_) return;
    cancelPlayback();
    Command abort(Type::Abort);
    // Ignore handed-off transmissions until libft8 has applied this abort.
    abort.request_id = abortRequest_ = ++commandSequence_;
    receiver_->command(std::move(abort));
}

bool FtModem::prepareTransmit()
{
    if (abortRequest_ || pendingStation_) return false;
    if (!stationConfigured_) {
        report(EventKind::notice, tr("FT4/8: Rufzeichen und Locator prüfen.").toUtf8());
        return false;
    }
    return receiver_->command(Command(Type::ArmTx));
}

void FtModem::command(Command command)
{
    if (!receiver_) return;
    if (command.type == Type::Abort) {
        stopTransmit();
        return;
    }
    const bool transmit = command.type == Type::CallCQ || command.type == Type::StartQso ||
        (command.type == Type::SetAuto && command.automatic != ft8::AutoMode::Off);
    if (transmit && !prepareTransmit()) return;
    const auto request = transmit ? ++commandSequence_ : 0;
    if (request) command.request_id = request;
    if (!receiver_->command(std::move(command))) {
        report(EventKind::notice, tr("FT4/8: Befehl konnte nicht übernommen werden.").toUtf8());
    } else if (request) {
        transmitRequest_ = request;
    }
}

void FtModem::sendText(const QByteArray& text)
{
    if (receiver_ && prepareTransmit() && !receiver_->send_free_text({text.constData(), std::size_t(text.size())})) {
        report(EventKind::notice, tr("FT4/8: Freitext konnte nicht übernommen werden.").toUtf8());
    }
}

void FtModem::cancelPlayback()
{
    if (!playbackId_) return;
    audio_.cancelScheduledPlayback();
    playbackId_ = 0;
    started_ = false;
    report(EventKind::txAborted);
}

void FtModem::pollPlayback()
{
    if (!playbackId_) return;
    const auto status = audio_.playbackProgress();
    if (status.id != playbackId_) return;
    using State = kmaudio::PlaybackProgress::State;
    using Result = ft8::RadioReport::Status;
    if (!started_ && status.firstSample != kmaudio::AudioTime{}) {
        started_ = true;
        receiver_->report_radio({playbackId_, Result::Started, status.firstSample, {}});
        report(EventKind::txStarted);
    }
    if (status.state == State::completed || status.state == State::failed) {
        const bool ok = status.state == State::completed;
        const auto message = ok ? QString{} : tr("Das UTC-Sendefenster wurde verpasst.");
        receiver_->report_radio({playbackId_, ok ? Result::Completed : Result::Failed,
                                 {}, message.toStdString()});
        playbackId_ = 0;
        started_ = false;
        report(ok ? EventKind::txFinished : EventKind::txFailed, message.toUtf8());
    }
}

void FtModem::poll()
{
    pollPlayback();
    for (const auto& action : receiver_->take_radio_actions()) {
        const auto& tx = action.tx;
        if (action.type == ft8::RadioAction::Type::Cancel) {
            if (tx.id == playbackId_) cancelPlayback();
            continue;
        }
        if (abortRequest_ || tx.mode != mode_) continue;
        const auto failure = [&](const QString& message) {
            receiver_->report_radio({tx.id, ft8::RadioReport::Status::Failed, {}, message.toStdString()});
            report(EventKind::txFailed, message.toUtf8());
        };
        try {
            if (!audio_.schedulePlayback({tx.id, tx.audio_start, tx.latest_audio_start, tx.ptt_deadline},
                                         tx.frame->samples.data(), tx.frame->samples.size())) {
                failure(tr("FT4/8-Audio konnte nicht rechtzeitig eingeplant werden."));
                continue;
            }
        } catch (const std::exception& error) {
            failure(QString::fromUtf8(error.what()));
            continue;
        }
        playbackId_ = tx.id;
        started_ = false;
    }

    auto [events, timing] = receiver_->take_events_with_timing();
    using Event = ft8::Event::Type;
    for (const auto& event : events) {
        if (event.type == Event::CommandApplied || event.type == Event::CommandRejected) {
            if (event.request_id == abortRequest_) abortRequest_ = 0;
            if (event.request_id == transmitRequest_) transmitRequest_ = 0;
        }
        if (event.type != Event::LogSaved && event.type != Event::LogError &&
            event.type != Event::QrzUploaded && event.type != Event::QrzError) {
            dialLocked_ = event.state != ft8::State::Receiving || event.automatic != ft8::AutoMode::Off;
        }
    }
    if (!events.empty() || timing != timing_) {
        timing_ = timing;
        emit updated({std::move(events), timing});
    }
    if (pendingStation_ && !playbackId_ && !timing_ && !dialLocked_ && !abortRequest_ && !transmitRequest_) {
        auto station = std::move(*pendingStation_);
        pendingStation_.reset();
        try {
            setStation(std::move(station));
        } catch (const std::exception& error) {
            report(EventKind::notice, tr("FT4/8: Frequenz konnte nicht übernommen werden (%1).")
                                         .arg(QString::fromUtf8(error.what())).toUtf8());
        }
    }
}

void FtModem::report(EventKind kind, const QByteArray& text)
{
    std::array<std::uint8_t, lwkit::maxEventBytes> buffer{};
    const auto size = lwkit::encodeEvent({kind, session_, 0,
                                         {text.constData(), std::size_t(text.size())}}, buffer);
    emit eventReceived(QByteArray(reinterpret_cast<const char*>(buffer.data()), size));
}

} // namespace kmdigi
