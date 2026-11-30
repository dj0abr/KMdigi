#include "KMkgstv/KMkgstv.hpp"

#include "image_packet.hpp"
#include "receiver.hpp"
#include "tile.hpp"
#include "udp.hpp"

#ifdef KMKGSTV_HAS_TX
#include "transmitter.hpp"
#endif

#include <lwkit/ModuleEvent.hpp>

#include <atomic>
#include <bitset>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace kmkgstv {
namespace {

using namespace std::chrono_literals;
using detail::Bits;
using detail::Command;
using detail::Header;
using detail::UdpSocket;
using lwkit::EventKind;
using Clock = std::chrono::steady_clock;
constexpr auto audioGap = 300ms;
constexpr auto imageIdle = 10s;
constexpr auto pollInterval = 25ms;

void checkPorts(int input, int output)
{
    if (input < 1 || input > 65535 || output < 1 || output > 65535 || input == output) {
        throw std::invalid_argument("KG-STV needs two distinct UDP ports in 1..65535");
    }
}

class ImageSession {
public:
    ImageSession(Mode mode, const UdpSocket& output, std::uint32_t& nextId)
        : mode_(mode), output_(output), nextId_(nextId) {}

    void setMode(Mode mode)
    {
        if (mode != Mode::automatic && mode != currentMode_) {
            finish(false, true);
        }
        mode_ = mode;
    }

    void accept(const Header& header, const Bits& payload)
    {
        switch (header.command) {
        case Command::callsign:
            acceptCallsign(payload);
            return;
        case Command::end:
        case Command::abort:
            finish(header.command == Command::abort, false);
            return;
        case Command::image:
        case Command::repair:
            acceptTile(header, payload);
            return;
        default:
            return;
        }
    }

    void expire(Clock::time_point now)
    {
        if ((open_ || repairing_) && now - lastTile_ >= imageIdle) {
            finish(false, true);
        }
    }

    void finish(bool aborted, bool interrupted)
    {
        if (!open_ && !repairing_) {
            return;
        }

        auto message = messageFor(ImageMessageType::end);
        message.aborted = aborted;
        message.interrupted = interrupted;
        send(message);
        open_ = false;
        repairing_ = false;
    }

private:
    void acceptCallsign(const Bits& payload)
    {
        std::string callsign;
        for (std::size_t offset = 0; offset < payload.size(); offset += 8) {
            unsigned character = 0;
            for (std::size_t bit = 0; bit < 8; ++bit) {
                character = (character << 1) | payload[offset + bit];
            }
            callsign.push_back(static_cast<char>(character));
        }
        while (!callsign.empty() && (callsign.back() == '\0' || callsign.back() == ' ' ||
                                     callsign.back() == '\r' || callsign.back() == '\n')) {
            callsign.pop_back();
        }
        if (callsign.empty()) {
            return;
        }
        if ((open_ || repairing_) && !imageCallsign_.empty() && callsign != imageCallsign_) {
            finish(false, true);
        }
        if (open_ && imageCallsign_.empty()) {
            imageCallsign_ = callsign;
        }
        callsign_ = std::move(callsign);
    }

    void acceptTile(const Header& header, const Bits& payload)
    {
        if (mode_ != Mode::automatic && mode_ != header.mode) {
            return;
        }
        const bool repair = header.command == Command::repair;
        if (repair && (id_ == 0 || callsign_.empty() || callsign_ != imageCallsign_)) {
            return;
        }
        ImageMessage tile;
        if (!detail::decodeTile(payload, header.scale, tile.rgb)) {
            return;
        }

        currentMode_ = header.mode;
        convolution_ = header.convolution;
        if (!repair && !open_) {
            if (repairing_) {
                finish(false, true);
            }
            if (++nextId_ == 0) {
                ++nextId_;
            }
            id_ = nextId_;
            imageCallsign_ = callsign_;
            seen_.reset();
            open_ = true;
            send(messageFor(ImageMessageType::begin));
        } else if (repair && !open_) {
            repairing_ = true;
        }
        lastTile_ = Clock::now();
        seen_.set(static_cast<std::size_t>(header.y * tileColumns + header.x));
        tile.type = ImageMessageType::tile;
        tile.mode = currentMode_;
        tile.imageId = id_;
        tile.x = static_cast<std::uint8_t>(header.x);
        tile.y = static_cast<std::uint8_t>(header.y);
        tile.receivedTiles = static_cast<std::uint16_t>(seen_.count());
        tile.convolution = convolution_;
        tile.repair = repair;
        send(tile);
    }

    ImageMessage messageFor(ImageMessageType type) const
    {
        ImageMessage message;
        message.type = type;
        message.mode = currentMode_;
        message.convolution = convolution_;
        message.imageId = id_;
        message.receivedTiles = static_cast<std::uint16_t>(seen_.count());
        return message;
    }

    void send(const ImageMessage& message) const
    {
        const auto datagram = detail::makeImageDatagram(message);
        output_.write(datagram.bytes.data(), datagram.size);
    }

    Mode mode_;
    const UdpSocket& output_;
    std::uint32_t& nextId_;
    std::uint32_t id_ = 0;
    Mode currentMode_ = Mode::msk;
    bool convolution_ = false;
    bool open_ = false;
    bool repairing_ = false;
    std::string callsign_;
    std::string imageCallsign_;
    std::bitset<tileCount> seen_;
    Clock::time_point lastTile_;
};

class Reception {
public:
    Reception(int port, Mode mode, const UdpSocket& output, std::uint32_t& nextId)
        : input_(port, UdpSocket::Direction::listen), image_(mode, output, nextId),
          decoder_([this](const Header& header, const Bits& data) { image_.accept(header, data); }) {}

    void process()
    {
        if (input_.wait(pollInterval)) {
            std::array<std::uint8_t, 1200> pcm;
            // Limit each batch so buffered PCM cannot delay control commands indefinitely.
            for (int packet = 0; packet < 32; ++packet) {
                const int bytes = input_.read(pcm.data(), static_cast<int>(pcm.size()));
                if (bytes < 0) {
                    break;
                }
                if (bytes > 0 && bytes % 2 == 0) {
                    const auto now = Clock::now();
                    if (lastAudio_ && now - *lastAudio_ >= audioGap) {
                        decoder_.reset();
                    }
                    lastAudio_ = now;
                    decoder_.push(pcm.data(), static_cast<std::size_t>(bytes));
                }
            }
        }
        image_.expire(Clock::now());
    }

    void setMode(Mode mode) { image_.setMode(mode); }

    void finish() { image_.finish(false, true); }

private:
    UdpSocket input_;
    ImageSession image_;
    detail::Receiver decoder_;
    std::optional<Clock::time_point> lastAudio_;
};

std::string_view takeWord(std::string_view& text)
{
    const auto end = text.find(' ');
    const auto word = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return word;
}

std::optional<std::uint32_t> parseNumber(std::string_view word)
{
    if (word.empty()) {
        return {};
    }
    std::uint32_t result;
    const auto end = word.data() + word.size();
    const auto parsed = std::from_chars(word.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        return {};
    }
    return result;
}

void report(const UdpSocket& socket, EventKind kind, std::uint32_t session,
            std::string_view message = {}) noexcept
{
    std::array<std::uint8_t, lwkit::maxEventBytes> packet;
    const auto size = lwkit::encodeEvent({kind, session, 0, message}, packet);
    try {
        socket.write(packet.data(), static_cast<std::size_t>(size));
    } catch (const std::exception&) {
        // The GUI can close before the receiver does.
    }
}

#ifdef KMKGSTV_HAS_TX

class TxWorker {
public:
    TxWorker(int port, const UdpSocket& gui, std::uint32_t session)
        : playback_(port, UdpSocket::Direction::send), gui_(gui), session_(session),
          worker_(&TxWorker::run, this) {}

    ~TxWorker()
    {
        {
            const std::lock_guard lock(mutex_);
            abort();
            closing_ = true;
        }
        changed_.notify_one();
        worker_.join();
    }

    void start(std::filesystem::path path, std::string_view callsign, Mode mode)
    {
        const std::lock_guard lock(mutex_);
        if (active_) {
            throw std::logic_error("KG-STV transmission already in progress");
        }
        pending_.emplace(Request{std::move(path), std::string(callsign), mode, ++revision_});
        active_ = true;
        changed_.notify_one();
    }

    void stop()
    {
        const std::lock_guard lock(mutex_);
        abort();
        changed_.notify_one();
    }

private:
    struct Request {
        std::filesystem::path path;
        std::string callsign;
        Mode mode;
        std::uint64_t revision;
    };

    void abort() noexcept
    {
        if (active_) {
            ++revision_;
            pending_.reset();
            finish(EventKind::txAborted);
        }
    }

    void finish(EventKind kind, std::string_view error = {}) noexcept
    {
        if (announced_) {
            const auto marker = kind == EventKind::txFinished ? kind : EventKind::txAborted;
            report(playback_, marker, session_);
        }
        announced_ = false;
        active_ = false;
        report(gui_, kind, session_, error);
    }

    void play(std::unique_lock<std::mutex>& lock, const Request& request, const detail::Pcm& pcm)
    {
        constexpr auto interval = 10ms;
        constexpr std::size_t packetBytes = KgstvInterface::sampleRate / 100 * 2;
        auto due = Clock::now();
        announced_ = true;
        report(playback_, EventKind::txStarted, session_);
        report(gui_, EventKind::txStarted, session_);
        for (std::size_t offset = 0; offset < pcm.size(); offset += packetBytes) {
            if (changed_.wait_until(lock, due, [&] { return request.revision != revision_; })) {
                return;
            }
            const auto now = Clock::now();
            if (now - due > 40ms) {
                due = now;
            }
            playback_.write(pcm.data() + offset, std::min(packetBytes, pcm.size() - offset));
            due += interval;
        }
        if (!changed_.wait_until(lock, due, [&] { return request.revision != revision_; })) {
            finish(EventKind::txFinished);
        }
    }

    void run()
    {
        std::unique_lock lock(mutex_);
        for (;;) {
            changed_.wait(lock, [&] { return closing_ || pending_.has_value(); });
            if (closing_) {
                return;
            }
            auto request = std::move(*pending_);
            pending_.reset();
            lock.unlock();

            detail::Pcm pcm;
            std::string failure;
            try {
                const auto image = detail::loadTxImage(request.path);
                // Leave headroom for intersample peaks when KMaudio resamples the tones.
                constexpr double udpAmplitude = 0.93;
                pcm = detail::encodeImagePcm(image, request.callsign, [&] {
                    return request.revision != revision_;
                }, request.mode, false, udpAmplitude);
            } catch (const std::exception& error) {
                failure = error.what();
            }

            lock.lock();
            if (request.revision != revision_) {
                continue;
            }
            if (!failure.empty()) {
                finish(EventKind::txFailed, failure);
                continue;
            }
            try {
                play(lock, request, pcm);
            } catch (const std::exception& error) {
                finish(EventKind::txFailed, error.what());
            }
        }
    }

    UdpSocket playback_;
    const UdpSocket& gui_;
    const std::uint32_t session_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<Request> pending_;
    std::atomic<std::uint64_t> revision_{0};
    bool active_ = false;
    bool announced_ = false;
    bool closing_ = false;
    std::thread worker_;
};

#endif

} // namespace

class KgstvInterface::Impl {
public:
    void requireStopped() const
    {
        if (udpControl_ || running) {
            throw std::logic_error("Stop KG-STV before changing its configuration");
        }
    }

    void start()
    {
        if (udpControl_) {
            throw std::logic_error("Enable KG-STV with UDP ENABLE in UDP control mode");
        }
        if (!running) {
            launch(&Impl::receive);
        }
    }

    void startUdpControl()
    {
        if (udpControl_) {
            return;
        }
        requireStopped();
        launch(&Impl::control);
        udpControl_ = true;
    }

    void stop() noexcept
    {
        stopRequested = true;
        if (worker.joinable()) {
            worker.join();
        }
        udpControl_ = false;
    }

    std::string lastError() const
    {
        const std::lock_guard<std::mutex> lock(errorMutex);
        return error;
    }

    Mode mode = Mode::automatic;
    int inputPort = defaultCapturePort;
    int outputPort = defaultImagePort;
    std::atomic<bool> running{false};

private:
    void launch(void (Impl::*run)(std::promise<void>))
    {
        stop();
        setError({});
        stopRequested = false;
        std::promise<void> ready;
        auto startup = ready.get_future();
        worker = std::thread(run, this, std::move(ready));
        try {
            startup.get();
        } catch (...) {
            worker.join();
            throw;
        }
    }

    void setError(std::string message)
    {
        const std::lock_guard<std::mutex> lock(errorMutex);
        error = std::move(message);
    }

    void receive(std::promise<void> ready)
    {
        bool started = false;
        try {
            detail::SocketRuntime runtime;
            UdpSocket output(outputPort, UdpSocket::Direction::send);
            Reception reception(inputPort, mode, output, lastImageId);
            running = true;
            ready.set_value();
            started = true;
            while (!stopRequested) {
                reception.process();
            }
            reception.finish();
        } catch (const std::exception& failure) {
            setError(failure.what());
            if (!started) {
                ready.set_exception(std::current_exception());
            }
        }
        running = false;
    }

    void disable(std::optional<Reception>& reception) noexcept
    {
        if (reception) {
            try {
                reception->finish();
            } catch (const std::exception&) {
                // Release the PCM port even if the last image event could not be sent.
            }
            reception.reset();
        }
        running = false;
    }

    struct ControlState {
        std::optional<Reception> reception;
#ifdef KMKGSTV_HAS_TX
        std::optional<TxWorker> transmitter;
#endif
        int playbackPort = 0;
        std::uint32_t session = 0;
        std::uint32_t lastId = 0;
        std::string reply;
    };

    void disable(ControlState& state) noexcept
    {
#ifdef KMKGSTV_HAS_TX
        state.transmitter.reset();
#endif
        disable(state.reception);
        state.session = 0;
        state.playbackPort = 0;
    }

    void startTransmit(ControlState& state, const UdpSocket& socket, std::string_view args)
    {
#ifdef KMKGSTV_HAS_TX
        if (!state.reception || !state.playbackPort) {
            throw std::logic_error("Enable KG-STV with a TX PCM port before transmitting");
        }
        const auto newline = args.find('\n');
        auto callsign = args.substr(0, newline);
        auto mode = Mode::msk;
        if (callsign.find(' ') != callsign.npos) {
            const auto modulation = parseNumber(takeWord(callsign)).value_or(0);
            if (modulation != std::uint32_t(Mode::msk) && modulation != std::uint32_t(Mode::fsk4)) {
                throw std::invalid_argument("TX_START mode must be 1 (MSK) or 2 (4L-FSK)");
            }
            mode = static_cast<Mode>(modulation);
        }
        if (newline == args.npos || !wire::validCallsign(callsign)) {
            throw std::invalid_argument("TX_START requires a visible ASCII callsign");
        }
        const auto path = args.substr(newline + 1);
        if (path.empty() || path.find('\0') != path.npos) {
            throw std::invalid_argument("TX_START requires a UTF-8 image path");
        }
        if (!state.transmitter) {
            state.transmitter.emplace(state.playbackPort, socket, state.session);
        }
        state.transmitter->start(std::filesystem::u8path(path.begin(), path.end()), callsign, mode);
#else
        (void)state;
        (void)socket;
        (void)args;
        throw std::logic_error("This libKMkgstv build has the encoder disabled");
#endif
    }

    void execute(ControlState& state, const UdpSocket& socket, std::string_view command,
                 std::string_view args)
    {
        if (command == "DISABLE" && args.empty()) {
            disable(state);
            return;
        }
        if (command == "RX_MODE") {
            const auto mode = parseNumber(args);
            if (!mode || *mode > std::uint32_t(Mode::fsk4)) {
                throw std::invalid_argument("RX_MODE requires 0 (Automatic), 1 (MSK) or 2 (4L-FSK)");
            }
            if (!state.reception) {
                throw std::logic_error("Enable KG-STV before changing the receive mode");
            }
            state.reception->setMode(static_cast<Mode>(*mode));
            return;
        }
        if (command == "TX_START") {
            startTransmit(state, socket, args);
            return;
        }
        if (command == "TX_STOP" && args.empty()) {
#ifdef KMKGSTV_HAS_TX
            if (state.transmitter) {
                state.transmitter->stop();
            }
#endif
            return;
        }
        if (command != "ENABLE") {
            throw std::invalid_argument("Unknown KG-STV command or arguments");
        }
        if (state.reception) {
            throw std::logic_error("Disable KG-STV before configuring it again");
        }
        const auto port = parseNumber(takeWord(args)).value_or(0);
        const auto session = parseNumber(takeWord(args)).value_or(0);
        const auto modulation = parseNumber(takeWord(args));
        const auto playback = args.empty() ? std::optional<std::uint32_t>{0}
                                           : parseNumber(takeWord(args));
        if (!args.empty() || !port || port > 65'535 || !session || port == wire::guiPort ||
            port == wire::controlPort || !modulation || *modulation > std::uint32_t(Mode::fsk4) ||
            !playback || *playback > 65'535 || *playback == port ||
            *playback == wire::guiPort || *playback == wire::controlPort) {
            throw std::invalid_argument("Invalid KG-STV PCM port, session or modulation");
        }
        setError({});
        state.reception.emplace(static_cast<int>(port), static_cast<Mode>(*modulation), socket, lastImageId);
        state.session = session;
        state.playbackPort = static_cast<int>(*playback);
        running = true;
        report(socket, EventKind::ready, state.session);
    }

    void receiveCommand(const UdpSocket& socket, ControlState& state)
    {
        std::array<std::uint8_t, wire::maxCommandBytes + 1> packet;
        const int size = socket.read(packet.data(), packet.size(), wire::guiPort);
        if (size <= 0 || size > wire::maxCommandBytes) {
            return;
        }
        std::string_view data(reinterpret_cast<const char*>(packet.data()), size);
        if (takeWord(data) != "KMG1") {
            return;
        }
        const auto id = parseNumber(takeWord(data)).value_or(0);
        if (!id || id < state.lastId) {
            return;
        }
        if (id != state.lastId) {
            const auto command = takeWord(data);
            const auto prefix = wire::controlPrefix + std::to_string(id);
            try {
                execute(state, socket, command, data);
                state.reply = prefix + " OK";
            } catch (const std::exception& failure) {
                state.reply = prefix + " ERR\n" + failure.what();
                if (state.reply.size() > lwkit::maxEventBytes) {
                    state.reply.resize(lwkit::maxEventBytes);
                }
            }
            state.lastId = id;
        }
        socket.write(state.reply.data(), state.reply.size());
    }

    void control(std::promise<void> ready)
    {
        bool started = false;
        std::optional<detail::SocketRuntime> runtime;
        std::optional<UdpSocket> socket;
        ControlState state;
        try {
            runtime.emplace();
            socket.emplace(wire::controlPort, UdpSocket::Direction::listen, wire::guiPort);
            ready.set_value();
            started = true;
            while (!stopRequested) {
                if (!state.reception && !socket->wait(pollInterval)) {
                    continue;
                }
                receiveCommand(*socket, state);
                if (state.reception) {
                    try {
                        state.reception->process();
                    } catch (const std::exception& failure) {
                        setError(failure.what());
                        report(*socket, EventKind::failed, state.session, failure.what());
                        disable(state);
                    }
                }
            }
        } catch (const std::exception& failure) {
            setError(failure.what());
            if (!started) {
                ready.set_exception(std::current_exception());
            } else if (state.session) {
                report(*socket, EventKind::failed, state.session, failure.what());
            }
        }
        disable(state);
    }

    bool udpControl_ = false;
    std::atomic<bool> stopRequested{false};
    std::thread worker;
    mutable std::mutex errorMutex;
    std::string error;
    std::uint32_t lastImageId = 0;
};

KgstvInterface::KgstvInterface() : impl_(std::make_unique<Impl>()) {}
KgstvInterface::~KgstvInterface() { stop(); }

void KgstvInterface::setMode(Mode mode)
{
    impl_->requireStopped();
    if (mode != Mode::automatic && mode != Mode::msk && mode != Mode::fsk4) {
        throw std::invalid_argument("Unknown KG-STV receive mode");
    }
    impl_->mode = mode;
}

void KgstvInterface::setUdpPorts(int captureListen, int imageDestination)
{
    impl_->requireStopped();
    checkPorts(captureListen, imageDestination);
    impl_->inputPort = captureListen;
    impl_->outputPort = imageDestination;
}

void KgstvInterface::setImageUdpPort(int imageDestination)
{
    setUdpPorts(impl_->inputPort, imageDestination);
}

void KgstvInterface::start() { impl_->start(); }
void KgstvInterface::startUdpControl() { impl_->startUdpControl(); }
void KgstvInterface::stop() noexcept { impl_->stop(); }
void KgstvInterface::setEnabled(bool enabled)
{
    if (enabled) {
        start();
    } else {
        stop();
    }
}

bool KgstvInterface::isRunning() const noexcept { return impl_->running; }
std::string KgstvInterface::lastError() const { return impl_->lastError(); }

} // namespace kmkgstv
