// SPDX-License-Identifier: GPL-3.0-or-later
#include "udp.hpp"

#include <KMmmbake/KMmmbake.hpp>
#include <lwkit/ModuleEvent.hpp>

#include "beacon_messages.hpp"
#include "bulletin.hpp"
#include "receiver.hpp"

#include <QtEndian>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <deque>
#include <exception>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace kmmmbake {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using kmsstv::detail::SocketRuntime;
using kmsstv::detail::UdpSocket;
using lwkit::EventKind;

std::string_view takeWord(std::string_view& text)
{
    const auto end = text.find(' ');
    const auto word = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return word;
}

std::uint32_t number(std::string_view word)
{
    if (word.empty()) {
        return 0;
    }
    std::uint32_t value = 0;
    const auto end = word.data() + word.size();
    const auto parsed = std::from_chars(word.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end ? value : 0;
}

struct BulletinOutput {
    QByteArray text;
    unsigned id;
    unsigned nextPart = 0;
};

class Reception {
public:
    Reception(int capturePort, std::uint32_t session)
        : capture_(capturePort, UdpSocket::Direction::receive), session_(session),
          textPrefix_(wire::textPrefix + std::to_string(session) + ' ')
    {
    }

    std::uint32_t session() const { return session_; }

    void step(const UdpSocket& control)
    {
        if (capture_.waitReadable(pending_.empty() ? 10ms : 2ms)) {
            std::array<std::uint8_t, 2 * kmaudio::wire::sampleRate / 20> pcm;
            const int size = capture_.receive(pcm.data(), pcm.size());
            if (size > 0 && size % 2 == 0) {
                const auto now = Clock::now();
                if (now - lastAudio_ > 200ms) {
                    receiver_.resetStream();
                    bulletins_.resetStream();
                }
                lastAudio_ = now;
                if (const auto block = receiver_.push(pcm.data(), size / 2)) {
                    sendConstellation(control, *block);
                    for (const auto& frame : block->frames) {
                        publish(control, frame);
                    }
                }
            }
        }

        // Pace multi-part bulletins so a large document does not flood the
        // GUI's UDP receive buffer or hold up PCM and control processing.
        const auto now = Clock::now();
        if (!pending_.empty() && now >= nextBulletinPart_) {
            sendBulletinPart(control);
            nextBulletinPart_ = now + 2ms;
        }
    }

private:
    void publish(const UdpSocket& control, const detail::ReceivedFrame& frame)
    {
        if (frame.type == 8) {
            if (const auto message = messages_.accept(frame)) {
                const auto channel = message->channel == detail::BeaconChannel::CwSkimmer
                    ? wire::cwSkimmer : wire::dxCluster;
                const auto utf8 = message->text.toUtf8();
                auto packet = textPrefix_ + channel + '\n';
                packet.append(utf8.constData(), utf8.size());
                control.send(packet.data(), static_cast<int>(packet.size()));
            }
            return;
        }

        QString bulletin;
        try {
            bulletin = bulletins_.accept(frame);
        } catch (const std::runtime_error& error) {
            lwkit::sendEvent(control, {EventKind::notice, session_, 0, error.what()});
            return;
        }
        if (bulletin.isEmpty()) {
            return;
        }
        if (pending_.size() >= 4) {
            lwkit::sendEvent(control, {EventKind::notice, session_, 0, "Bulletin-Ausgabepuffer voll"});
            return;
        }
        auto utf8 = bulletin.toUtf8();
        if (utf8.size() > wire::maxBulletinTextBytes) {
            lwkit::sendEvent(control, {EventKind::notice, session_, 0, "Bulletin-Text ist zu groß"});
            return;
        }
        pending_.push_back({std::move(utf8), ++bulletinId_});
    }

    void sendConstellation(const UdpSocket& control, const detail::ReceiveBlock& block) const
    {
        std::array<char, wire::constellationHeaderBytes +
            wire::maxConstellationPoints * wire::constellationPointBytes> packet;
        std::copy_n(wire::constellationMagic, 4, packet.begin());
        qToLittleEndian<quint32>(session_, packet.data() + 4);
        packet[8] = block.locked;
        const auto quantize = [](float value) {
            return static_cast<qint16>(std::lround(std::clamp(value, -4.f, 4.f) * wire::constellationScale));
        };
        auto* next = packet.data() + wire::constellationHeaderBytes;
        for (unsigned i = 0; i < block.pointCount; ++i) {
            qToLittleEndian<qint16>(quantize(block.points[i].real), next);
            qToLittleEndian<qint16>(quantize(block.points[i].imag), next + 2);
            next += wire::constellationPointBytes;
        }
        control.send(packet.data(), static_cast<int>(next - packet.data()));
    }

    void sendBulletinPart(const UdpSocket& control)
    {
        constexpr int partBytes = wire::bulletinPartBytes;
        auto& bulletin = pending_.front();
        const auto parts = (static_cast<unsigned>(bulletin.text.size()) + partBytes - 1) / partBytes;
        auto packet = textPrefix_ + wire::bulletin + ' ' + std::to_string(bulletin.id) + ' ' +
            std::to_string(bulletin.nextPart + 1) + ' ' + std::to_string(parts) + '\n';
        const auto part = bulletin.text.mid(bulletin.nextPart * partBytes, partBytes);
        packet.append(part.constData(), part.size());
        control.send(packet.data(), static_cast<int>(packet.size()));
        if (++bulletin.nextPart == parts) {
            pending_.pop_front();
        }
    }

    UdpSocket capture_;
    detail::Receiver receiver_;
    detail::BeaconMessages messages_;
    detail::BulletinAssembler bulletins_;
    std::uint32_t session_;
    std::string textPrefix_;
    Clock::time_point lastAudio_{};
    Clock::time_point nextBulletinPart_{};
    std::deque<BulletinOutput> pending_;
    unsigned bulletinId_ = 0;
};

void runDecoder(const UdpSocket& control, const std::atomic_bool& stopping)
{
    std::optional<Reception> reception;
    std::array<std::uint8_t, wire::maxCommandBytes> buffer;
    std::uint32_t lastId = 0;
    std::string reply;
    while (!stopping) {
        if (!reception && !control.waitReadable(10ms)) {
            continue;
        }
        const int size = control.receive(buffer.data(), buffer.size(), wire::guiPort);
        if (size > 0) {
            std::string_view request(reinterpret_cast<const char*>(buffer.data()), size);
            if (takeWord(request) == "KMM1") {
                const auto id = number(takeWord(request));
                if (id > lastId) {
                    const auto prefix = wire::controlPrefix + std::to_string(id);
                    const auto command = takeWord(request);
                    try {
                        if (command == "ENABLE") {
                            const auto capture = number(takeWord(request));
                            const auto session = number(takeWord(request));
                            if (!request.empty() || !session || !capture || capture > 65535 ||
                                capture == wire::controlPort || capture == wire::guiPort) {
                                throw std::invalid_argument("Invalid multimedia beacon PCM port or session");
                            }
                            if (reception) {
                                throw std::logic_error("Disable multimedia beacon before configuring it again");
                            }
                            reception.emplace(static_cast<int>(capture), session);
                            lwkit::sendEvent(control, {EventKind::ready, session});
                        } else if (command == "DISABLE" && request.empty()) {
                            reception.reset();
                        } else {
                            throw std::invalid_argument("Unknown multimedia beacon command");
                        }
                        reply = prefix + " OK";
                    } catch (const std::exception& error) {
                        reply = prefix + " ERR\n" + error.what();
                    }
                    lastId = id;
                }
                if (id && id == lastId) {
                    control.send(reply.data(), static_cast<int>(reply.size()));
                }
            }
        }
        if (reception) {
            try {
                reception->step(control);
            } catch (const std::exception& error) {
                const auto session = reception->session();
                reception.reset();
                lwkit::sendEvent(control, {EventKind::failed, session, 0, error.what()});
            }
        }
    }
}

} // namespace

class MmBakeInterface::Impl {
public:
    ~Impl() { stop(); }

    void start()
    {
        if (worker_.joinable()) {
            throw std::logic_error("Multimedia beacon decoder already started");
        }
        stopping_ = false;
        std::promise<void> ready;
        auto started = ready.get_future();
        worker_ = std::thread([this, ready = std::move(ready)]() mutable {
            std::optional<SocketRuntime> network;
            std::optional<UdpSocket> control;
            try {
                network.emplace();
                control.emplace(wire::controlPort, UdpSocket::Direction::receive, wire::guiPort);
            } catch (...) {
                ready.set_exception(std::current_exception());
                return;
            }
            ready.set_value();
            try {
                runDecoder(*control, stopping_);
            } catch (const std::exception& error) {
                try {
                    lwkit::sendEvent(*control, {EventKind::failed, 0, 0, error.what()});
                } catch (const std::exception&) {
                    // The socket may have caused the original failure.
                }
            }
        });
        try {
            started.get();
        } catch (...) {
            worker_.join();
            throw;
        }
    }

    void stop() noexcept
    {
        stopping_ = true;
        if (worker_.joinable()) {
            worker_.join();
        }
    }

private:
    std::atomic_bool stopping_{false};
    std::thread worker_;
};

MmBakeInterface::MmBakeInterface() : impl_(std::make_unique<Impl>()) {}
MmBakeInterface::~MmBakeInterface() = default;
void MmBakeInterface::start() { impl_->start(); }
void MmBakeInterface::stop() noexcept { impl_->stop(); }

} // namespace kmmmbake
