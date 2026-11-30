// SPDX-License-Identifier: GPL-3.0-only
#include <KMpskbake/KMpskbake.hpp>

#include <KMaudio/AudioProtocol.hpp>
#include <lwkit/ModuleEvent.hpp>

#include "beacon_dsp.hpp"
#include "udp.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <exception>
#include <future>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace kmpskbake {
namespace {

using namespace std::chrono_literals;
using kmsstv::detail::SocketRuntime;
using kmsstv::detail::UdpSocket;

constexpr int sampleRate = kmaudio::wire::sampleRate;
constexpr int capturePacketBytes = 240;
constexpr std::size_t firstWindow = 20 * sampleRate;
constexpr std::size_t maxWindow = 40 * sampleRate;
constexpr std::size_t windowStep = 10 * sampleRate;
constexpr std::uint64_t dialHz = 10'489'748'500ULL; // Nominal 1500 Hz USB audio.

void decodeStream(const UdpSocket& socket, const std::atomic_bool& stop)
{
    std::array<std::uint8_t, capturePacketBytes> packet;
    std::vector<std::int16_t> pcm;
    pcm.reserve(maxWindow);
    std::deque<qo100::beacon::Frame> recent;
    std::uint64_t windowStart = 0;
    auto decodeAt = firstWindow;

    while (!stop) {
        if (!socket.waitReadable(100ms)) {
            // A stopped capture stream must not be joined to the next one.
            pcm.clear();
            recent.clear();
            windowStart = 0;
            decodeAt = firstWindow;
            continue;
        }
        if (socket.receive(packet.data(), packet.size()) != capturePacketBytes) {
            continue;
        }
        for (int i = 0; i < capturePacketBytes; i += 2) {
            const int bits = packet[i] | (packet[i + 1] << 8);
            pcm.push_back(static_cast<std::int16_t>(bits < 32768 ? bits : bits - 65536));
        }
        if (pcm.size() < decodeAt || stop) {
            continue;
        }

        auto result = qo100::beacon::decode(pcm, sampleRate, dialHz);
        for (auto& frame : result.frames) {
            if (stop) {
                return;
            }
            frame.sample += windowStart;
            const auto duplicate = std::any_of(recent.begin(), recent.end(), [&](const auto& seen) {
                return seen.fec == frame.fec && seen.payload == frame.payload &&
                       std::abs(std::int64_t(seen.sample) - std::int64_t(frame.sample)) < sampleRate / 2;
            });
            if (duplicate) {
                continue;
            }

            const auto text = wire::textPrefix + qo100::beacon::format(frame, result.carrier);
            socket.send(text.data(), static_cast<int>(text.size()));
            recent.push_back(std::move(frame));
            if (recent.size() > 64) {
                recent.pop_front();
            }
        }

        if (pcm.size() == maxWindow) {
            pcm.erase(pcm.begin(), pcm.begin() + windowStep);
            windowStart += windowStep;
        } else {
            decodeAt += windowStep;
        }
    }
}

} // namespace

class PskBakeInterface::Impl {
public:
    ~Impl() { stop(); }

    void start()
    {
        if (thread_.joinable()) {
            throw std::logic_error("PSK beacon decoder already started");
        }
        stop_ = false;
        std::promise<void> ready;
        auto started = ready.get_future();
        thread_ = std::thread([this, ready = std::move(ready)]() mutable {
            std::optional<SocketRuntime> network;
            std::optional<UdpSocket> socket;
            try {
                network.emplace();
                socket.emplace(wire::capturePort, UdpSocket::Direction::receive, wire::guiPort);
            } catch (...) {
                ready.set_exception(std::current_exception());
                return;
            }
            ready.set_value();
            try {
                decodeStream(*socket, stop_);
            } catch (const std::exception& error) {
                try {
                    lwkit::sendEvent(*socket, {lwkit::EventKind::failed, 0, 0, error.what()});
                } catch (const std::exception&) {
                    // The socket may have caused the original failure.
                }
            }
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
    std::atomic_bool stop_{false};
    std::thread thread_;
};

PskBakeInterface::PskBakeInterface() : impl_(std::make_unique<Impl>()) {}
PskBakeInterface::~PskBakeInterface() = default;
void PskBakeInterface::start() { impl_->start(); }
void PskBakeInterface::stop() noexcept { impl_->stop(); }

} // namespace kmpskbake
