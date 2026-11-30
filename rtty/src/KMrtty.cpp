#include <KMrtty/KMrtty.hpp>

#include "udp.hpp"
#include "modem.hpp"

#include <lwkit/ModuleEvent.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <deque>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace kmrtty {
namespace {

using detail::UdpSocket;
using lwkit::EventKind;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr std::size_t maxPendingTextBytes = 8192;

struct Ports {
    int rxAudio = RttyInterface::defaultRxAudioPort;
    int txAudio = RttyInterface::defaultTxAudioPort;
    int txText = RttyInterface::defaultTxTextPort;
    int rxText = RttyInterface::defaultRxTextPort;
};

struct Session {
    Session(const Ports& ports, int eventPort, std::uint32_t session,
            const UdpSocket* guiSocket = nullptr)
        : rxAudio(ports.rxAudio, UdpSocket::Mode::listen),
          txAudio(ports.txAudio, UdpSocket::Mode::send),
          gui(guiSocket), sessionId(session)
    {
        if (gui) {
            textPrefix = wire::textPrefix + std::to_string(sessionId) + '\n';
        } else {
            txText.emplace(ports.txText, UdpSocket::Mode::listen);
            rxText.emplace(ports.rxText, UdpSocket::Mode::send);
            if (eventPort) {
                events.emplace(eventPort, UdpSocket::Mode::send);
            }
        }
    }

    bool explicitTx() const { return gui || events.has_value(); }

    void report(EventKind kind, std::string_view text = {}) const
    {
        if (gui) {
            lwkit::sendEvent(*gui, {kind, sessionId, 0, text});
        } else if (events) {
            lwkit::sendEvent(*events, {kind, sessionId, 0, text});
        }
    }

    void markPlayback(EventKind kind) const
    {
        if (explicitTx()) {
            lwkit::sendEvent(txAudio, {kind, sessionId});
        }
    }

    void sendText(std::string_view text) const
    {
        if (gui) {
            auto packet = textPrefix;
            packet.append(text);
            gui->send(packet.data(), static_cast<int>(packet.size()));
        } else {
            rxText->send(text.data(), static_cast<int>(text.size()));
        }
    }

    detail::SocketRuntime network;
    UdpSocket rxAudio, txAudio;
    std::optional<UdpSocket> txText, rxText, events;
    const UdpSocket* gui;
    const std::uint32_t sessionId;
    std::string textPrefix;
    detail::Modulator modulator;
    detail::Demodulator demodulator;
    std::mutex txMutex;
    bool txRequested = false;
    bool txActive = false;
    bool abortRequested = false;
};

struct Transmission {
    std::deque<std::string> pending;
    std::size_t pendingBytes = 0;
    Clock::time_point due = Clock::now();
};

void beginTransmission(Session& session)
{
    const std::lock_guard lock(session.txMutex);
    if (session.txRequested || session.txActive || session.abortRequested) {
        throw std::logic_error("RTTY transmission already active");
    }
    session.txRequested = true;
}

void abortTransmission(Session& session)
{
    const std::lock_guard lock(session.txMutex);
    session.abortRequested = session.txRequested || session.txActive || session.abortRequested;
    session.txRequested = false;
}

void queueText(Session& session, Transmission& tx, std::string_view text)
{
    if (text.empty() || text.size() > wire::maxTextBytes) {
        return;
    }
    if (tx.pendingBytes + text.size() > maxPendingTextBytes) {
        session.report(EventKind::notice, "RTTY-Sendepuffer voll.");
    } else {
        tx.pending.emplace_back(text);
        tx.pendingBytes += text.size();
    }
}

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

bool startsWith(std::string_view text, std::string_view prefix)
{
    return text.substr(0, prefix.size()) == prefix;
}

} // namespace

class RttyInterface::Impl {
public:
    void setUdpPorts(const Ports& ports)
    {
        std::lock_guard lock(control_);
        const std::array values{ports.rxAudio, ports.txAudio, ports.txText, ports.rxText};
        if (std::any_of(values.begin(), values.end(), [](int port) {
                return port < 1 || port > 65535;
            })) {
            throw std::invalid_argument("UDP ports must be between 1 and 65535");
        }

        if (ports.rxAudio == ports.txText) {
            throw std::invalid_argument("RX audio and TX text require different UDP listen ports");
        }
        if (udpControl_ || running_) {
            throw std::logic_error("Stop RTTY before changing the UDP ports");
        }
        ports_ = ports;
    }

    void setEventUdpPort(int destination, std::uint32_t session)
    {
        std::lock_guard lock(control_);
        if (udpControl_ || running_) {
            throw std::logic_error("Stop RTTY before changing the event port");
        }
        if (destination < 0 || destination > 65535 || (destination && !session)) {
            throw std::invalid_argument("Invalid RTTY event destination or session");
        }
        eventPort_ = destination;
        sessionId_ = session;
    }

    void startTransmission()
    {
        std::lock_guard lock(control_);
        if (udpControl_ || !running_ || !session_ || !session_->explicitTx()) {
            throw std::logic_error("Enable RTTY with a UDP event port before transmitting");
        }
        beginTransmission(*session_);
    }

    void stopTransmission() noexcept
    {
        std::lock_guard lock(control_);
        if (!udpControl_ && session_ && session_->explicitTx()) {
            abortTransmission(*session_);
        }
    }

    void start()
    {
        std::lock_guard lock(control_);
        if (udpControl_) {
            throw std::logic_error("Enable RTTY with UDP ENABLE in UDP control mode");
        }
        if (running_) {
            return;
        }
        stopWorkers();
        clearError();
        session_ = std::make_unique<Session>(ports_, eventPort_, sessionId_);
        running_ = true;
        try {
            rxThread_ = std::thread(&Impl::run, this, &Impl::receiveAudio, "RX");
            txThread_ = std::thread(&Impl::run, this, &Impl::transmitAudio, "TX");
            session_->report(EventKind::ready);
        } catch (...) {
            stopWorkers();
            throw;
        }
    }

    void startUdpControl()
    {
        std::lock_guard lock(control_);
        if (udpControl_) {
            return;
        }
        if (running_) {
            throw std::logic_error("Stop RTTY before starting UDP control");
        }
        stopWorkers();
        clearError();
        stopControl_ = false;
        std::promise<void> ready;
        auto startup = ready.get_future();
        txThread_ = std::thread(&Impl::runUdp, this, std::move(ready));
        try {
            startup.get();
        } catch (...) {
            txThread_.join();
            throw;
        }
        udpControl_ = true;
    }

    void stop() noexcept
    {
        std::lock_guard lock(control_);
        if (udpControl_) {
            stopControl_ = true;
            txThread_.join();
            udpControl_ = false;
        } else {
            stopWorkers();
        }
    }

    bool isRunning() const noexcept { return running_; }

    std::string lastError() const
    {
        std::lock_guard lock(errorMutex_);
        return error_;
    }

private:
    void clearError()
    {
        std::lock_guard lock(errorMutex_);
        error_.clear();
    }

    void stopReceive() noexcept
    {
        running_ = false;
        if (rxThread_.joinable()) {
            rxThread_.join();
        }
    }

    void stopWorkers() noexcept
    {
        stopReceive();
        if (txThread_.joinable()) {
            txThread_.join();
        }
        session_.reset();
    }

    void run(void (Impl::*worker)(Session&), const char* direction)
    {
        try {
            (this->*worker)(*session_);
        } catch (const std::exception& error) {
            if (worker == &Impl::transmitAudio) {
                session_->markPlayback(EventKind::txAborted);
            }
            std::lock_guard lock(errorMutex_);
            if (error_.empty()) {
                error_ = std::string(direction) + " RTTY: " + error.what();
                session_->report(EventKind::failed, error_);
            }
            running_ = false;
        }
    }

    void receiveAudio(Session& session)
    {
        constexpr int maxSamples = 600;
        std::array<std::uint8_t, maxSamples * 2 + 1> pcm;
        std::array<char, maxSamples> text;
        std::optional<Clock::time_point> lastPacket;
        while (running_) {
            if (!session.rxAudio.waitReadable(20ms)) {
                continue;
            }
            const int size = session.rxAudio.receive(pcm.data(), pcm.size());
            if (size <= 0 || size % 2 != 0) {
                continue;
            }

            const auto now = Clock::now();
            if (lastPacket && now - *lastPacket >= 100ms) {
                session.demodulator.reset();
            }
            lastPacket = now;
            int length = 0;
            for (int i = 0; i < size; i += 2) {
                const int value = pcm[i] | (pcm[i + 1] << 8);
                const auto sample = static_cast<std::int16_t>(value < 32768 ? value : value - 65536);
                if (const auto character = session.demodulator.consume(sample)) {
                    text[length++] = *character;
                }
            }
            if (length > 0) {
                session.sendText({text.data(), static_cast<std::size_t>(length)});
            }
        }
    }

    void processTransmission(Session& session, Transmission& tx)
    {
        constexpr auto packetInterval = 10ms;
        const std::lock_guard lock(session.txMutex);
        std::array<std::uint8_t, wire::maxTextBytes + 1> text;
        if (session.abortRequested) {
            if (session.txActive) {
                session.markPlayback(EventKind::txAborted);
            }
            session.txActive = false;
            tx.pending.clear();
            tx.pendingBytes = 0;
            if (session.txText) {
                // Discard datagrams queued by the standalone text transport.
                for (int i = 0; i < 1024 && session.txText->receive(text.data(), text.size()) >= 0; ++i) {
                }
            }
            session.abortRequested = false;
            session.report(EventKind::txAborted);
        }
        if (session.txRequested && !session.txActive) {
            session.modulator = detail::Modulator();
            session.txActive = true;
            tx.due = Clock::now();
            session.markPlayback(EventKind::txStarted);
            session.report(EventKind::txStarted);
        }

        const bool active = !session.explicitTx() || session.txActive;
        if (session.txText) {
            for (int datagram = 0; datagram < 8; ++datagram) {
                const int size = session.txText->receive(text.data(), text.size());
                if (size < 0) {
                    break;
                }
                if (active && size > 0) {
                    queueText(session, tx, {reinterpret_cast<const char*>(text.data()),
                                            static_cast<std::size_t>(size)});
                }
            }
        }

        while (!tx.pending.empty() && session.modulator.append(tx.pending.front())) {
            tx.pendingBytes -= tx.pending.front().size();
            tx.pending.pop_front();
        }
        const auto now = Clock::now();
        if (now >= tx.due) {
            if (active) {
                const auto audio = session.modulator.render();
                session.txAudio.send(audio.data(), audio.size());
            }
            // Allow a bounded catch-up after a scheduling delay.
            tx.due = std::max(tx.due + packetInterval, now - packetInterval);
        }
    }

    void transmitAudio(Session& session)
    {
        Transmission tx;
        while (running_) {
            processTransmission(session, tx);
            const auto wait = std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(tx.due - Clock::now()));
            session.txText->waitReadable(wait);
        }
        if (session.txActive) {
            session.markPlayback(EventKind::txAborted);
        }
    }

    void disableUdp(Transmission& tx) noexcept
    {
        if (session_ && session_->txActive) {
            session_->markPlayback(EventKind::txAborted);
        }
        stopReceive();
        session_.reset();
        tx.pending.clear();
        tx.pendingBytes = 0;
    }

    void executeCommand(const UdpSocket& control, Transmission& tx, std::string_view command,
                        std::string_view args)
    {
        if (command == "ENABLE") {
            if (session_) {
                throw std::logic_error("Disable RTTY before configuring it again");
            }
            const auto rx = parseNumber(takeWord(args));
            const auto txPort = parseNumber(takeWord(args));
            const auto session = parseNumber(takeWord(args));
            if (!args.empty() || !session || !rx || !txPort || rx > 65535 || txPort > 65535 ||
                rx == txPort || rx == wire::controlPort || rx == wire::guiPort ||
                txPort == wire::controlPort || txPort == wire::guiPort) {
                throw std::invalid_argument("Invalid RTTY PCM ports or session");
            }
            clearError();
            session_ = std::make_unique<Session>(Ports{static_cast<int>(rx), static_cast<int>(txPort)},
                                                 0, session, &control);
            running_ = true;
            try {
                rxThread_ = std::thread(&Impl::run, this, &Impl::receiveAudio, "RX");
            } catch (...) {
                disableUdp(tx);
                throw;
            }
            session_->report(EventKind::ready);
            return;
        }
        if (!args.empty()) {
            throw std::invalid_argument("Unexpected RTTY command arguments");
        }
        if (command == "DISABLE") {
            disableUdp(tx);
        } else if (command == "TX_START" || command == "TX_STOP") {
            if (!running_ || !session_) {
                throw std::logic_error("Enable RTTY before controlling transmission");
            }
            if (command == "TX_START") {
                beginTransmission(*session_);
            } else {
                abortTransmission(*session_);
                processTransmission(*session_, tx);
            }
        } else {
            throw std::invalid_argument("Unknown RTTY command");
        }
    }

    void processCommands(const UdpSocket& control, Transmission& tx, std::uint32_t& lastId,
                         std::string& reply)
    {
        std::array<std::uint8_t, lwkit::maxEventBytes + 1> packet;
        for (int i = 0; i < 16; ++i) {
            const int size = control.receive(packet.data(), packet.size(), wire::guiPort);
            if (size < 0) {
                return;
            }
            if (size == 0 || size > int(lwkit::maxEventBytes)) {
                continue;
            }
            std::string_view data(reinterpret_cast<const char*>(packet.data()), size);
            if (startsWith(data, wire::textPrefix)) {
                if (session_ && running_ && session_->txRequested && !session_->abortRequested &&
                    startsWith(data, session_->textPrefix)) {
                    data.remove_prefix(session_->textPrefix.size());
                    queueText(*session_, tx, data);
                }
                continue;
            }
            if (takeWord(data) != "KMR1") {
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
                    executeCommand(control, tx, command, data);
                    reply = prefix + " OK";
                } catch (const std::exception& error) {
                    reply = prefix + " ERR\n" + error.what();
                    if (reply.size() > lwkit::maxEventBytes) {
                        reply.resize(lwkit::maxEventBytes);
                    }
                }
                lastId = id;
            }
            control.send(reply.data(), static_cast<int>(reply.size()));
        }
    }

    void runUdp(std::promise<void> ready)
    {
        std::optional<detail::SocketRuntime> network;
        std::optional<UdpSocket> control;
        Transmission tx;
        bool initialized = false;
        try {
            network.emplace();
            control.emplace(wire::controlPort, UdpSocket::Mode::listen, wire::guiPort);
            ready.set_value();
            initialized = true;
            std::uint32_t lastId = 0;
            std::string reply;
            while (!stopControl_) {
                if (session_ && !running_) {
                    disableUdp(tx);
                }
                processCommands(*control, tx, lastId, reply);
                auto wait = 20ms;
                if (session_ && running_) {
                    processTransmission(*session_, tx);
                    if (session_->txActive) {
                        wait = std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(tx.due - Clock::now()));
                    }
                }
                control->waitReadable(wait);
            }
        } catch (const std::exception& error) {
            if (!initialized) {
                ready.set_exception(std::current_exception());
            } else {
                const std::lock_guard lock(errorMutex_);
                if (error_.empty()) {
                    error_ = std::string("UDP RTTY: ") + error.what();
                    if (session_) {
                        session_->report(EventKind::failed, error_);
                    }
                }
            }
        }
        disableUdp(tx);
    }

    std::mutex control_;
    bool udpControl_ = false;
    std::atomic_bool stopControl_{false};
    mutable std::mutex errorMutex_;
    std::atomic_bool running_{false};
    Ports ports_;
    int eventPort_ = 0;
    std::uint32_t sessionId_ = 0;
    std::unique_ptr<Session> session_;
    std::thread rxThread_, txThread_;
    std::string error_;
};

RttyInterface::RttyInterface() : impl_(std::make_unique<Impl>()) {}

RttyInterface::~RttyInterface()
{
    stop();
}

void RttyInterface::setUdpPorts(int rxAudioListen, int txAudioDestination,
                               int txTextListen, int rxTextDestination)
{
    impl_->setUdpPorts({rxAudioListen, txAudioDestination, txTextListen, rxTextDestination});
}

void RttyInterface::setEventUdpPort(int destination, std::uint32_t session)
{
    impl_->setEventUdpPort(destination, session);
}

void RttyInterface::startTransmission() { impl_->startTransmission(); }
void RttyInterface::stopTransmission() noexcept { impl_->stopTransmission(); }

void RttyInterface::setEnabled(bool enabled)
{
    if (enabled) {
        start();
    } else {
        stop();
    }
}

void RttyInterface::start() { impl_->start(); }
void RttyInterface::startUdpControl() { impl_->startUdpControl(); }
void RttyInterface::stop() noexcept { impl_->stop(); }
bool RttyInterface::isRunning() const noexcept { return impl_->isRunning(); }
std::string RttyInterface::lastError() const { return impl_->lastError(); }

} // namespace kmrtty
