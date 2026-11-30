// SPDX-License-Identifier: GPL-3.0-or-later
#include <KMwaterfalltext/KMwaterfalltext.hpp>

#include <lwkit/ModuleEvent.hpp>

#include "udp.hpp"
#include "waterfall_pcm.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <exception>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace kmwaterfalltext {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using kmsstv::detail::UdpSocket;
using lwkit::EventKind;
using lwkit::ModuleEvent;
constexpr auto packetPeriod = std::chrono::milliseconds(detail::audioPacketMs);

std::string_view takeWord(std::string_view& data)
{
    const auto space = data.find(' ');
    const auto word = data.substr(0, space);
    data.remove_prefix(space == data.npos ? data.size() : space + 1);
    return word;
}

std::optional<std::uint32_t> parseNumber(std::string_view word)
{
    if (word.empty()) {
        return {};
    }
    std::uint32_t number = 0;
    const auto end = word.data() + word.size();
    const auto result = std::from_chars(word.data(), end, number);
    if (result.ec != std::errc{} || result.ptr != end) {
        return {};
    }
    return number;
}

class Worker {
public:
    void run(const std::atomic<bool>& stop)
    {
        try {
            while (!stop) {
                auto timeout = 20ms;
                if (!pcm_.empty()) {
                    timeout = std::clamp(
                        std::chrono::ceil<std::chrono::milliseconds>(nextPacket_ - Clock::now()),
                        0ms, timeout);
                }
                if (control_.waitReadable(timeout) && !stop) {
                    receiveCommand();
                }
                if (!stop && !pcm_.empty() && Clock::now() >= nextPacket_) {
                    sendAudioPacket();
                }
            }
            report(finish(EventKind::txAborted));
        } catch (const std::exception& error) {
            try {
                report(finish(EventKind::txAborted));
            } catch (const std::exception&) {
                // The playback socket may already have failed.
            }
            try {
                report(ModuleEvent{EventKind::failed, session_, 0, error.what()});
            } catch (const std::exception&) {
                // A failed control socket cannot report its own failure.
            }
        }
    }

private:
    void report(std::optional<ModuleEvent> event) const
    {
        if (event) {
            lwkit::sendEvent(control_, *event);
        }
    }

    std::optional<ModuleEvent> finish(EventKind kind)
    {
        if (pcm_.empty()) {
            return {};
        }
        const ModuleEvent event{kind, session_};
        lwkit::sendEvent(*playback_, event);
        pcm_.clear();
        return event;
    }

    void sendAudioPacket()
    {
        if (offset_ == pcm_.size()) {
            report(finish(EventKind::txFinished));
            return;
        }

        const auto now = Clock::now();
        if (now - nextPacket_ > 40ms) {
            nextPacket_ = now; // Rebase after a stall instead of flooding the playback buffer.
        }
        if (offset_ == 0) {
            const ModuleEvent event{EventKind::txStarted, session_};
            lwkit::sendEvent(*playback_, event);
            report(event);
        }
        playback_->send(pcm_.data() + offset_, detail::audioPacketBytes);
        offset_ += detail::audioPacketBytes;
        nextPacket_ += packetPeriod;
    }

    std::optional<ModuleEvent> execute(std::string_view header, std::optional<std::string_view> payload)
    {
        if (header.empty() || header.back() == ' ' || header.find("  ") != header.npos) {
            throw std::invalid_argument("Invalid command header");
        }
        const auto command = takeWord(header);
        if (command == "TX_START") {
            if (!header.empty() || !payload) {
                throw std::invalid_argument("TX_START requires LF followed by text");
            }
            if (!playback_) {
                throw std::logic_error("Enable waterfall text before transmitting");
            }
            if (!pcm_.empty()) {
                throw std::logic_error("A transmission is already active");
            }
            pcm_ = detail::renderPcm(*payload, rowMs_, level_);
            offset_ = 0;
            nextPacket_ = Clock::now();
            return {};
        }
        if (payload) {
            throw std::invalid_argument("Unexpected command payload");
        }

        if (command == "ENABLE") {
            if (playback_) {
                throw std::logic_error("Disable waterfall text before enabling it again");
            }
            const auto port = parseNumber(takeWord(header)).value_or(0);
            const auto session = parseNumber(takeWord(header)).value_or(0);
            if (!header.empty() || port == 0 || port > 65535 || port == wire::controlPort ||
                port == wire::guiPort || session == 0) {
                throw std::invalid_argument("Invalid playback port or session");
            }
            playback_.emplace(static_cast<int>(port), UdpSocket::Direction::send);
            session_ = session;
            rowMs_ = wire::defaultRowMs;
            level_ = wire::defaultLevel;
            return ModuleEvent{EventKind::ready, session_};
        }
        if (command == "DISABLE" && header.empty()) {
            const auto event = finish(EventKind::txAborted);
            playback_.reset();
            session_ = 0;
            return event;
        }
        if (!playback_) {
            throw std::logic_error("Enable waterfall text before configuring or stopping TX");
        }
        if (command == "CONFIG") {
            const auto row = parseNumber(takeWord(header)).value_or(0);
            const auto level = parseNumber(takeWord(header));
            if (!header.empty() || row < wire::minRowMs || row > wire::maxRowMs ||
                (row - wire::minRowMs) % wire::rowStepMs != 0 || !level || *level > 100) {
                throw std::invalid_argument("CONFIG requires 100 to 400 ms in 20 ms steps and level 0 to 100");
            }
            rowMs_ = row;
            level_ = *level;
            return {};
        }
        if (command == "TX_STOP" && header.empty()) {
            return finish(EventKind::txAborted);
        }
        throw std::invalid_argument("Unknown command or unexpected arguments");
    }

    void receiveCommand()
    {
        std::array<std::uint8_t, wire::maxCommandBytes> packet;
        const auto size = control_.receive(packet.data(), packet.size(), wire::guiPort);
        if (size <= 0) {
            return;
        }
        std::string_view data(reinterpret_cast<const char*>(packet.data()), size);
        constexpr std::string_view protocolPrefix = wire::controlPrefix;
        if (data.substr(0, protocolPrefix.size()) != protocolPrefix) {
            return;
        }
        data.remove_prefix(protocolPrefix.size());
        const auto newline = data.find('\n');
        auto header = data.substr(0, newline);
        const auto id = parseNumber(takeWord(header)).value_or(0);
        if (id == 0 || id < lastId_) {
            return;
        }

        std::optional<ModuleEvent> event;
        if (id != lastId_) {
            const auto prefix = wire::controlPrefix + std::to_string(id);
            std::optional<std::string_view> payload;
            if (newline != data.npos) {
                payload = data.substr(newline + 1);
            }
            try {
                event = execute(header, payload);
                reply_ = prefix + " OK";
            } catch (const std::exception& error) {
                reply_ = prefix + " ERR\n" + error.what();
                reply_.resize(std::min(reply_.size(), lwkit::maxEventBytes));
            }
            lastId_ = id;
        }
        control_.send(reply_.data(), static_cast<int>(reply_.size()));
        report(event);
    }

    kmsstv::detail::SocketRuntime network_;
    UdpSocket control_{wire::controlPort, UdpSocket::Direction::receive, wire::guiPort};
    std::optional<UdpSocket> playback_;
    std::uint32_t session_ = 0;
    unsigned rowMs_ = wire::defaultRowMs;
    unsigned level_ = wire::defaultLevel;
    std::uint32_t lastId_ = 0;
    std::string reply_;
    std::vector<std::uint8_t> pcm_;
    std::size_t offset_ = 0;
    Clock::time_point nextPacket_;
};

} // namespace

class WaterfallTextInterface::Impl {
public:
    ~Impl() { stop(); }

    void start()
    {
        if (thread_.joinable()) {
            throw std::logic_error("Waterfall text UDP control already started");
        }
        stop_ = false;
        std::promise<void> ready;
        auto started = ready.get_future();
        thread_ = std::thread([this, ready = std::move(ready)]() mutable {
            std::optional<Worker> worker;
            try {
                worker.emplace();
            } catch (...) {
                ready.set_exception(std::current_exception());
                return;
            }
            ready.set_value();
            worker->run(stop_);
        });
        try {
            started.get();
        } catch (...) {
            thread_.join();
            throw;
        }
    }

    void stop() noexcept
    {
        stop_ = true;
        if (thread_.joinable()) {
            thread_.join();
        }
    }

private:
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

WaterfallTextInterface::WaterfallTextInterface() : impl_(std::make_unique<Impl>()) {}
WaterfallTextInterface::~WaterfallTextInterface() = default;
void WaterfallTextInterface::startUdpControl() { impl_->start(); }
void WaterfallTextInterface::stop() noexcept { impl_->stop(); }

} // namespace kmwaterfalltext
