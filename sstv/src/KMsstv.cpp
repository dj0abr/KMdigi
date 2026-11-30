#include <KMsstv/KMsstv.hpp>

#include "core/sstv.hpp"
#include "image_file.hpp"
#include "image_packet.hpp"
#include "udp.hpp"

#include <lwkit/ModuleEvent.hpp>

#include <array>
#include <future>
#include <optional>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace kmsstv {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using CoreMode = qo100::sstv::Mode;
using detail::UdpSocket;

constexpr auto txPacketPeriod = 10ms;
constexpr std::size_t txPacketSamples = SstvInterface::sampleRate / 100;
constexpr std::size_t maxRxPacketSamples = 600;
constexpr unsigned txSilencePackets = 20;
static_assert(SstvInterface::sampleRate == qo100::sstv::sample_rate);
static_assert(imageWidth == qo100::sstv::width && imageHeight == qo100::sstv::height);

CoreMode coreMode(Mode mode)
{
    switch (mode) {
    case Mode::martin1: return CoreMode::martin_m1;
    case Mode::martin2: return CoreMode::martin_m2;
    case Mode::scottie1: return CoreMode::scottie_1;
    case Mode::scottie2: return CoreMode::scottie_2;
    }
    throw std::invalid_argument("Unsupported SSTV mode");
}

Mode publicMode(CoreMode mode)
{
    switch (mode) {
    case CoreMode::martin_m1: return Mode::martin1;
    case CoreMode::martin_m2: return Mode::martin2;
    case CoreMode::scottie_1: return Mode::scottie1;
    case CoreMode::scottie_2: return Mode::scottie2;
    }
    throw std::logic_error("Unsupported decoder mode");
}

using lwkit::EventKind;

struct PortNumbers {
    int capture = SstvInterface::defaultCapturePort;
    int playback = SstvInterface::defaultPlaybackPort;
    int image = SstvInterface::defaultImagePort;
    int event = 0;
    std::uint32_t session = 0;
};

struct Ports {
    detail::SocketRuntime runtime;
    UdpSocket capture;
    UdpSocket playback;
    std::optional<UdpSocket> image, events;
    const UdpSocket* gui;
    std::uint32_t session;

    explicit Ports(PortNumbers numbers, const UdpSocket* guiSocket)
        : capture(numbers.capture, UdpSocket::Direction::receive),
          playback(numbers.playback, UdpSocket::Direction::send),
          gui(guiSocket), session(numbers.session)
    {
        if (!gui) {
            image.emplace(numbers.image, UdpSocket::Direction::send);
            if (numbers.event) {
                events.emplace(numbers.event, UdpSocket::Direction::send);
            }
        }
    }

    void sendImage(const void* data, int size) const
    {
        (gui ? *gui : *image).send(data, size);
    }

    void report(EventKind kind, std::string_view text = {}) const noexcept
    {
        if (gui || events) {
            try {
                lwkit::sendEvent(gui ? *gui : *events, {kind, session, 0, text});
            } catch (...) {
                // A status receiver can disappear independently of the worker.
            }
        }
    }

    void markPlayback(EventKind kind) const noexcept
    {
        if (gui || events) {
            try {
                lwkit::sendEvent(playback, {kind, session});
            } catch (...) {
                // A playback receiver can stop before the modem.
            }
        }
    }
};

struct ImageRequest {
    std::filesystem::path file;
    CoreMode mode;
    std::uint64_t revision;
};

struct Transmission {
    qo100::sstv::Encoder encoder;
    Clock::time_point nextPacket = Clock::now();
    unsigned silencePackets = 0;
    bool announced = false;

    Transmission(CoreMode mode, const qo100::sstv::Image& image) : encoder(mode, image) {}
};

std::string_view takeWord(std::string_view& text)
{
    const auto end = text.find(' ');
    const auto word = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return word;
}

std::uint32_t parseNumber(std::string_view text)
{
    if (text.empty()) {
        return 0;
    }
    std::uint32_t number = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end ? number : 0;
}

} // namespace

class SstvInterface::Impl {
public:
    ~Impl() { stop(); }

    void setUdpPorts(PortNumbers numbers)
    {
        if (control_.joinable() || ports_) {
            throw std::logic_error("Stop SSTV before changing UDP ports");
        }
        const auto valid = [](int port) { return port >= 1 && port <= 65535; };
        if (!valid(numbers.capture) || !valid(numbers.playback) || !valid(numbers.image) ||
            numbers.capture == numbers.playback || numbers.capture == numbers.image ||
            numbers.playback == numbers.image || numbers.event < 0 || numbers.event > 65535 ||
            (numbers.event && !numbers.session)) {
            throw std::invalid_argument("SSTV requires three distinct UDP ports in the range 1 to 65535");
        }
        portNumbers = numbers;
    }

    void start()
    {
        if (control_.joinable()) {
            throw std::logic_error("Enable SSTV with UDP ENABLE in UDP control mode");
        }
        if (!running) {
            startWorkers(portNumbers);
        }
    }

    void startUdpControl()
    {
        if (control_.joinable()) {
            return;
        }
        if (running) {
            throw std::logic_error("Stop SSTV before starting UDP control");
        }
        stopWorkers();
        stopControl_ = false;
        std::promise<void> ready;
        auto startup = ready.get_future();
        control_ = std::thread(&Impl::runControl, this, std::move(ready));
        try {
            startup.get();
        } catch (...) {
            control_.join();
            throw;
        }
    }

    void stop() noexcept
    {
        if (control_.joinable()) {
            stopControl_ = true;
            control_.join();
        } else {
            stopWorkers();
        }
    }

    void startTransmission()
    {
        std::lock_guard lock(stateMutex);
        if (!running || !image) {
            throw std::logic_error("Enable SSTV and load an image before transmitting");
        }
        if (transmission_ || preparing_) {
            throw std::logic_error("SSTV transmission already in progress");
        }
        transmission_ = std::make_unique<Transmission>(mode, *image);
        txChanged_.notify_one();
    }

    void startTransmission(const std::filesystem::path& file, Mode mode)
    {
        const std::lock_guard lock(stateMutex);
        if (!running || transmission_ || preparing_) {
            throw std::logic_error("SSTV is stopped or already transmitting");
        }
        imageRequest_ = ImageRequest{file, coreMode(mode), ++revision_};
        preparing_ = true;
        txChanged_.notify_one();
    }

    void stopTransmission() noexcept
    {
        {
            std::lock_guard lock(stateMutex);
            abortTransmission();
        }
        txChanged_.notify_one();
    }

    bool isTransmitting() const
    {
        std::lock_guard lock(stateMutex);
        return preparing_ || bool(transmission_);
    }

    PortNumbers portNumbers;
    CoreMode mode = CoreMode::martin_m1;
    std::unique_ptr<qo100::sstv::Image> image;
    std::atomic<bool> running{false};
    mutable std::mutex stateMutex;
    std::string error;

private:
    void startWorkers(PortNumbers numbers, const UdpSocket* gui = nullptr)
    {
        stopWorkers();
        {
            std::lock_guard lock(stateMutex);
            error.clear();
        }
        ports_ = std::make_unique<Ports>(numbers, gui);
        running = true;
        ports_->report(EventKind::ready);
        try {
            receiver_ = std::thread(&Impl::runWorker, this, &Impl::receive);
            transmitter_ = std::thread(&Impl::runWorker, this, &Impl::transmit);
        } catch (...) {
            stopWorkers();
            throw;
        }
    }

    void stopWorkers() noexcept
    {
        {
            std::lock_guard lock(stateMutex);
            running = false;
            abortTransmission();
        }
        txChanged_.notify_all();
        if (receiver_.joinable()) {
            receiver_.join();
        }
        if (transmitter_.joinable()) {
            transmitter_.join();
        }
        ports_.reset();
    }

    void executeCommand(const UdpSocket& control, std::string_view command, std::string_view args)
    {
        if (command == "ENABLE") {
            if (running) {
                throw std::logic_error("Disable SSTV before configuring it again");
            }
            const auto capture = parseNumber(takeWord(args));
            const auto playback = parseNumber(takeWord(args));
            const auto session = parseNumber(takeWord(args));
            if (!args.empty() || !session || !capture || !playback || capture > 65535 ||
                playback > 65535 || capture == playback || capture == wire::controlPort ||
                capture == wire::guiPort || playback == wire::controlPort || playback == wire::guiPort) {
                throw std::invalid_argument("Invalid SSTV PCM ports or session");
            }
            PortNumbers numbers;
            numbers.capture = static_cast<int>(capture);
            numbers.playback = static_cast<int>(playback);
            numbers.session = session;
            startWorkers(numbers, &control);
            return;
        }
        if (command == "TX_START") {
            const auto newline = args.find('\n');
            const auto vis = parseNumber(args.substr(0, newline));
            if (newline == args.npos || newline + 1 == args.size() || vis > 255) {
                throw std::invalid_argument("SSTV TX_START requires a VIS code and UTF-8 file path");
            }
            const auto path = args.substr(newline + 1);
            if (path.find('\0') != path.npos) {
                throw std::invalid_argument("Invalid SSTV file path");
            }
            startTransmission(std::filesystem::u8path(path.begin(), path.end()), static_cast<Mode>(vis));
            return;
        }
        if (!args.empty()) {
            throw std::invalid_argument("Unexpected SSTV command arguments");
        }
        if (command == "TX_STOP") {
            if (!running) {
                throw std::logic_error("Enable SSTV before controlling transmission");
            }
            stopTransmission();
        } else if (command == "DISABLE") {
            stopWorkers();
        } else {
            throw std::invalid_argument("Unknown SSTV command");
        }
    }

    void runControl(std::promise<void> ready)
    {
        std::optional<detail::SocketRuntime> network;
        std::optional<UdpSocket> control;
        bool initialized = false;
        try {
            network.emplace();
            control.emplace(wire::controlPort, UdpSocket::Direction::receive, wire::guiPort);
            ready.set_value();
            initialized = true;
            std::array<std::uint8_t, wire::maxCommandBytes> packet;
            std::uint32_t lastId = 0;
            std::string reply;
            while (!stopControl_) {
                if (ports_ && !running) {
                    stopWorkers();
                }
                if (!control->waitReadable(20ms)) {
                    continue;
                }
                const int size = control->receive(packet.data(), packet.size(), wire::guiPort);
                if (size <= 0) {
                    continue;
                }
                std::string_view data(reinterpret_cast<const char*>(packet.data()), size);
                if (takeWord(data) != "KMS1") {
                    continue;
                }
                const auto id = parseNumber(takeWord(data));
                if (!id || id < lastId) {
                    continue;
                }
                if (id != lastId) {
                    const auto command = takeWord(data);
                    const auto prefix = wire::controlPrefix + std::to_string(id);
                    try {
                        executeCommand(*control, command, data);
                        reply = prefix + " OK";
                    } catch (const std::exception& error) {
                        reply = prefix + " ERR\n" + error.what();
                        if (reply.size() > lwkit::maxEventBytes) {
                            reply.resize(lwkit::maxEventBytes);
                        }
                    }
                    lastId = id;
                }
                control->send(reply.data(), static_cast<int>(reply.size()));
            }
        } catch (const std::exception& exception) {
            if (initialized) {
                workerFailed(exception.what());
            } else {
                ready.set_exception(std::current_exception());
            }
        }
        stopWorkers();
    }

    void abortTransmission() noexcept
    {
        if (preparing_ || transmission_) {
            if (transmission_ && transmission_->announced) {
                ports_->markPlayback(EventKind::txAborted);
            }
            ports_->report(EventKind::txAborted);
        }
        ++revision_;
        imageRequest_.reset();
        preparing_ = false;
        transmission_.reset();
    }

    void prepareTransmission(std::unique_lock<std::mutex>& lock)
    {
        auto request = std::move(*imageRequest_);
        imageRequest_.reset();
        lock.unlock();
        std::unique_ptr<Transmission> prepared;
        std::string failure;
        try {
            const auto pixels = detail::loadImage(request.file);
            prepared = std::make_unique<Transmission>(request.mode, *pixels);
        } catch (const std::exception& exception) {
            failure = exception.what();
        }
        lock.lock();
        if (!running || request.revision != revision_) {
            return;
        }
        preparing_ = false;
        if (prepared) {
            transmission_ = std::move(prepared);
        } else {
            ports_->report(EventKind::txFailed, failure);
        }
    }

    void runWorker(void (Impl::*work)()) noexcept
    {
        try {
            (this->*work)();
        } catch (const std::exception& exception) {
            workerFailed(exception.what());
        } catch (...) {
            workerFailed("Unknown SSTV worker error");
        }
    }

    void workerFailed(const char* message) noexcept
    {
        {
            std::lock_guard lock(stateMutex);
            if (error.empty()) {
                try {
                    error = message;
                } catch (...) {
                    // Stop the workers even if the error message cannot be allocated.
                }
            }
            running = false;
            if (transmission_ && transmission_->announced) {
                ports_->markPlayback(EventKind::txAborted);
            }
            transmission_.reset();
            imageRequest_.reset();
            preparing_ = false;
            if (ports_) {
                ports_->report(EventKind::failed, message);
            }
        }
        txChanged_.notify_all();
    }

    void receive()
    {
        std::array<std::uint8_t, maxRxPacketSamples * 2> bytes{};
        std::array<std::int16_t, maxRxPacketSamples> pcm{};
        std::array<std::uint8_t, maxImageDatagramBytes> packet{};
        Mode currentMode{};
        bool partial = false;

        const auto send = [&](const ImageMessage& message) {
            const auto size = detail::encodeImageDatagram(message, packet);
            ports_->sendImage(packet.data(), static_cast<int>(size));
        };
        qo100::sstv::Decoder decoder({
            [&](qo100::sstv::Frame frame) {
                currentMode = publicMode(frame.mode);
                partial = frame.partial;
                ++imageId_;
                send({ImageMessageType::begin, currentMode, imageId_, 0, partial});
            },
            [&](const qo100::sstv::Line& line) {
                send({ImageMessageType::line, currentMode, imageId_, static_cast<std::uint16_t>(line.index),
                      partial, line.synchronized, false, line.rgb});
            },
            [&](bool complete) {
                send({ImageMessageType::end, currentMode, imageId_, 0, partial, false, complete});
            }
        });

        auto lastAudio = Clock::time_point::min();
        while (running) {
            if (!ports_->capture.waitReadable(40ms)) {
                if (lastAudio != Clock::time_point::min() && Clock::now() - lastAudio >= 1s) {
                    decoder.finish();
                    lastAudio = Clock::time_point::min();
                }
                continue;
            }
            const int size = ports_->capture.receive(bytes.data(), static_cast<int>(bytes.size()));
            if (size <= 0 || size % 2 != 0) {
                continue;
            }
            const auto now = Clock::now();
            if (lastAudio != Clock::time_point::min() && now - lastAudio >= 1s) {
                decoder.finish();
            }
            lastAudio = now;
            const auto samples = static_cast<std::size_t>(size / 2);
            for (std::size_t i = 0; i < samples; ++i) {
                const int bits = bytes[2 * i] | (bytes[2 * i + 1] << 8);
                pcm[i] = static_cast<std::int16_t>(bits < 32768 ? bits : bits - 65536);
            }
            decoder.push(pcm.data(), samples);
        }
        if (lastAudio != Clock::time_point::min()) {
            decoder.finish();
        }
    }

    void transmit()
    {
        std::unique_lock lock(stateMutex);
        while (running) {
            if (imageRequest_) {
                prepareTransmission(lock);
                continue;
            }
            if (!transmission_) {
                txChanged_.wait(lock, [&] { return transmission_ || imageRequest_ || !running; });
                continue;
            }
            if (!transmission_->announced) {
                transmission_->announced = true;
                transmission_->nextPacket = Clock::now();
                ports_->markPlayback(EventKind::txStarted);
                ports_->report(EventKind::txStarted);
            }
            const auto now = Clock::now();
            const auto deadline = transmission_->nextPacket;
            if (now < deadline) {
                txChanged_.wait_until(lock, deadline);
                continue;
            }

            auto& tx = *transmission_;
            // Rebase after a long scheduler stall to avoid a burst to the playback jitter buffer.
            if (now - tx.nextPacket > 40ms) {
                tx.nextPacket = now;
            }
            tx.nextPacket += txPacketPeriod;

            std::array<std::int16_t, txPacketSamples> pcm{};
            if (tx.encoder.read(pcm.data(), pcm.size()) < pcm.size()) {
                ++tx.silencePackets;
            }
            std::array<std::uint8_t, txPacketSamples * 2> bytes{};
            for (std::size_t i = 0; i < pcm.size(); ++i) {
                const auto bits = static_cast<std::uint16_t>(pcm[i]);
                bytes[2 * i] = static_cast<std::uint8_t>(bits);
                bytes[2 * i + 1] = static_cast<std::uint8_t>(bits >> 8);
            }
            ports_->playback.send(bytes.data(), static_cast<int>(bytes.size()));
            if (tx.silencePackets == txSilencePackets) {
                ports_->markPlayback(EventKind::txFinished);
                ports_->report(EventKind::txFinished);
                transmission_.reset();
            }
        }
    }

    std::atomic<bool> stopControl_{false};
    std::thread control_;
    std::unique_ptr<Ports> ports_;
    std::thread receiver_;
    std::thread transmitter_;
    std::condition_variable txChanged_;
    std::unique_ptr<Transmission> transmission_;
    std::optional<ImageRequest> imageRequest_;
    std::uint64_t revision_ = 0;
    bool preparing_ = false;
    std::uint64_t imageId_ = 0; // RX worker only. Kept across activations.
};

SstvInterface::SstvInterface() : impl_(std::make_unique<Impl>()) {}
SstvInterface::~SstvInterface() = default;

void SstvInterface::setUdpPorts(int captureListen, int playbackDestination, int imageDestination)
{
    auto ports = impl_->portNumbers;
    ports.capture = captureListen;
    ports.playback = playbackDestination;
    ports.image = imageDestination;
    impl_->setUdpPorts(ports);
}

void SstvInterface::setImageUdpPort(int imageDestination)
{
    auto ports = impl_->portNumbers;
    ports.image = imageDestination;
    impl_->setUdpPorts(ports);
}

void SstvInterface::setEventUdpPort(int destination, std::uint32_t session)
{
    auto ports = impl_->portNumbers;
    ports.event = destination;
    ports.session = session;
    impl_->setUdpPorts(ports);
}

void SstvInterface::start() { impl_->start(); }
void SstvInterface::startUdpControl() { impl_->startUdpControl(); }
void SstvInterface::stop() noexcept { impl_->stop(); }

void SstvInterface::setEnabled(bool enabled)
{
    if (enabled) {
        start();
    } else {
        stop();
    }
}

bool SstvInterface::isRunning() const noexcept { return impl_->running; }

std::string SstvInterface::lastError() const
{
    std::lock_guard lock(impl_->stateMutex);
    return impl_->error;
}

void SstvInterface::setImageFile(const std::filesystem::path& file)
{
    impl_->image = std::async(std::launch::async, [&file] { return detail::loadImage(file); }).get();
}
void SstvInterface::setTxMode(Mode mode) { impl_->mode = coreMode(mode); }
void SstvInterface::startTransmission() { impl_->startTransmission(); }

void SstvInterface::startTransmission(const std::filesystem::path& file, Mode mode)
{
    impl_->startTransmission(file, mode);
}
void SstvInterface::stopTransmission() noexcept { impl_->stopTransmission(); }
bool SstvInterface::isTransmitting() const { return impl_->isTransmitting(); }

} // namespace kmsstv
