// SPDX-License-Identifier: GPL-3.0-or-later
#include <KMhsmodem/KMhsmodem.hpp>
#include <KMhsmodem/ImagePacket.hpp>

#include "image_audio.hpp"
#include "receiver.hpp"
#include "udp.hpp"

#include <lwkit/ModuleEvent.hpp>

#include <algorithm>
#include <atomic>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

namespace kmhsmodem {
namespace {

using Clock = std::chrono::steady_clock;
using detail::UdpSocket;
using lwkit::EventKind;
using namespace std::chrono_literals;

constexpr unsigned pcmPacketSamples = wire::sampleRate / 100;
constexpr unsigned maxCaptureSamples = 600;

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
        throw std::invalid_argument("Missing numeric argument");
    }
    std::uint32_t value = 0;
    const auto end = word.data() + word.size();
    const auto parsed = std::from_chars(word.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        throw std::invalid_argument("Invalid numeric argument");
    }
    return value;
}

Mode parseMode(std::string_view value)
{
    if (value == "8") {
        return Mode::apsk8;
    }
    if (value == "4") {
        return Mode::qpsk4410;
    }
    throw std::invalid_argument("Mode must be 8 (8APSK.6000bps) or 4 (QPSK.4410bps)");
}

bool validPcmPort(std::uint32_t port, std::uint16_t guiPort, std::uint16_t controlPort)
{
    return port > 0 && port <= 65'535 && port != controlPort && port != guiPort;
}

void report(const UdpSocket& socket, EventKind kind, std::uint32_t session,
            std::string_view message = {}) noexcept
{
    std::array<std::uint8_t, lwkit::maxEventBytes> packet;
    const auto size = lwkit::encodeEvent({kind, session, 0, message}, packet);
    try {
        socket.write(packet.data(), size);
    } catch (const std::exception&) {
        // The destination may have closed before the worker.
    }
}

detail::ImageTransmission loadImage(Mode mode, std::string_view name)
{
    if (name.empty() || name.find('\0') != name.npos) {
        throw std::invalid_argument("TX_START requires a UTF-8 JPEG path");
    }
    const auto path = std::filesystem::u8path(name.begin(), name.end());
    if (!std::filesystem::is_regular_file(path)) {
        throw std::runtime_error("Cannot open JPEG file");
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Cannot open JPEG file");
    }
    std::vector<std::uint8_t> jpeg(wire::maxTxJpegBytes + 1);
    file.read(reinterpret_cast<char*>(jpeg.data()), jpeg.size());
    jpeg.resize(static_cast<std::size_t>(file.gcount()));
    if (file.bad() || (!file && !file.eof())) {
        throw std::runtime_error("Cannot read JPEG file");
    }
    if (jpeg.size() > wire::maxTxJpegBytes) {
        throw std::invalid_argument("JPEG exceeds 200000 bytes");
    }
    if (!detail::isJpeg(jpeg)) {
        throw std::invalid_argument("Input must be a complete JPEG file");
    }
    const auto filename = path.filename().u8string();
    return detail::prepareImage(jpeg, {filename.begin(), filename.end()}, mode);
}

class Transmission {
public:
    explicit Transmission(detail::ImageTransmission image)
    {
        detail::ImageAudio audio(std::move(image));
        const auto nativeSamples = audio.sampleRateHz() / 100;
        std::unique_ptr<std::remove_pointer_t<rresamp_rrrf>, decltype(&rresamp_rrrf_destroy)> resampler(
            rresamp_rrrf_create_kaiser(pcmPacketSamples, nativeSamples, 32, -1, 80),
            rresamp_rrrf_destroy);
        if (!resampler) {
            throw std::runtime_error("Cannot initialize HS-Modem transmit resampler");
        }
        rresamp_rrrf_set_scale(resampler.get(), float(pcmPacketSamples) / nativeSamples);
        const auto packets = (audio.frames() + nativeSamples - 1) / nativeSamples + 1;
        samples_.reserve(packets * pcmPacketSamples);

        // Measure the actual transmission so all symbols and the pilot receive
        // the same gain. Include the native-rate peaks for playback headroom.
        float peak = 0;
        for (std::size_t packet = 0; packet < packets; ++packet) {
            std::array<float, 480> native{};
            audio.render(native.data(), nativeSamples, 1.f);
            for (unsigned n = 0; n < nativeSamples; ++n) {
                peak = std::max(peak, std::abs(native[n]));
            }

            std::array<float, pcmPacketSamples> converted;
            if (rresamp_rrrf_execute(resampler.get(), native.data(), converted.data()) != LIQUID_OK) {
                throw std::runtime_error("Cannot resample HS-Modem transmit PCM");
            }
            for (const auto sample : converted) {
                peak = std::max(peak, std::abs(sample));
            }
            samples_.insert(samples_.end(), converted.begin(), converted.end());
        }
        if (!(peak > 0)) {
            throw std::runtime_error("HS-Modem transmit PCM is silent");
        }
        gain_ = 0.96f / peak;
        due_ = Clock::now();
    }

    bool tick(const UdpSocket& socket, const UdpSocket& gui, std::uint32_t session)
    {
        const auto now = Clock::now();
        if (now < due_) {
            return false;
        }
        if (offset_ == samples_.size()) {
            return true;
        }
        if (!started) {
            started = true;
            report(socket, EventKind::txStarted, session);
            report(gui, EventKind::txStarted, session);
        }
        if (now - due_ > 40ms) {
            due_ = now;
        }

        // A worker wakeup can cover more than one 10 ms PCM packet.
        // The deadline reset above bounds the catch-up burst to five packets.
        while (due_ <= now && offset_ < samples_.size()) {
            std::array<std::uint8_t, pcmPacketSamples * 2> pcm;
            for (unsigned n = 0; n < pcmPacketSamples; ++n) {
                const auto sample = static_cast<std::uint16_t>(
                    std::lround(samples_[offset_ + n] * gain_ * 32768));
                pcm[2 * n] = static_cast<std::uint8_t>(sample);
                pcm[2 * n + 1] = static_cast<std::uint8_t>(sample >> 8);
            }
            socket.write(pcm.data(), pcm.size());
            offset_ += pcmPacketSamples;
            due_ += 10ms;
        }
        return false;
    }

    bool started = false;

private:
    std::vector<float> samples_;
    std::size_t offset_ = 0;
    float gain_ = 1;
    Clock::time_point due_;
};

void encodeImageHeader(std::uint8_t* packet, ImageMessageType type, Mode mode, std::uint8_t flags,
                       std::uint32_t session, std::uint32_t id, std::uint32_t total,
                       std::uint32_t offset)
{
    std::copy(image_wire::signature.begin(), image_wire::signature.end(), packet);
    packet[4] = static_cast<std::uint8_t>(type);
    packet[5] = static_cast<std::uint8_t>(mode);
    packet[6] = flags;
    packet[7] = 0;
    lwkit::putEventWord(packet + 8, session);
    lwkit::putEventWord(packet + 12, id);
    lwkit::putEventWord(packet + 16, total);
    lwkit::putEventWord(packet + 20, offset);
}

std::uint32_t allocateImageId(std::uint32_t& nextId)
{
    if (++nextId == 0) {
        ++nextId;
    }
    return nextId;
}

struct OutgoingImage {
    detail::ImageUpdate image;
    Mode mode;
    std::uint32_t id;
    std::uint32_t offset = 0;
    bool begun = false;

    void write(const UdpSocket& socket, std::uint32_t session, ImageMessageType type,
               const void* payload, std::size_t size) const
    {
        std::array<std::uint8_t, maxImageDatagramBytes> packet;
        encodeImageHeader(packet.data(), type, mode, image.matchesId ? image_wire::matchesFileId : 0,
                          session, id, static_cast<std::uint32_t>(image.jpeg.size()), offset);
        if (size) {
            std::memcpy(packet.data() + imageHeaderBytes, payload, size);
        }
        socket.write(packet.data(), imageHeaderBytes + size);
    }

    bool tick(const UdpSocket& socket, std::uint32_t session)
    {
        if (!begun) {
            write(socket, session, ImageMessageType::begin, image.filename.data(), image.filename.size());
            begun = true;
        }
        for (unsigned i = 0; i < 4 && offset < image.jpeg.size(); ++i) {
            const auto count = std::min(imageChunkBytes, image.jpeg.size() - offset);
            write(socket, session, ImageMessageType::data, image.jpeg.data() + offset, count);
            offset += static_cast<std::uint32_t>(count);
        }
        if (offset == image.jpeg.size()) {
            write(socket, session, ImageMessageType::end, nullptr, 0);
            return true;
        }
        return false;
    }
};

class Session {
public:
    Session(const UdpSocket& gui, int rxPort, int txPort, std::uint32_t id, Mode mode, bool blocks, bool iq)
        : id(id), gui_(gui), capture_(rxPort, UdpSocket::Direction::listen),
          mode_(mode), receiver_(std::make_unique<detail::Receiver>(mode)), blocks_(blocks), iq_(iq)
    {
        if (txPort) {
            playback_.emplace(txPort, UdpSocket::Direction::send);
        }
    }

    ~Session() { finishTx(EventKind::txAborted); }

    void setMode(Mode mode)
    {
        if (mode != mode_) {
            receiver_ = std::make_unique<detail::Receiver>(mode);
            mode_ = mode;
            lastAudio_.reset();
            blockPackets_.clear();
            image_.reset();
        }
    }

    void startTx(Mode mode, std::string_view path)
    {
        if (!playback_) {
            throw std::logic_error("Enable a playback PCM port before transmitting");
        }
        if (tx_) {
            throw std::logic_error("HS-Modem transmission already in progress");
        }
        tx_ = std::make_unique<Transmission>(loadImage(mode, path));
    }

    void finishTx(EventKind kind, std::string_view error = {}) noexcept
    {
        if (!tx_) {
            return;
        }
        if (tx_->started) {
            report(*playback_, kind == EventKind::txFinished ? kind : EventKind::txAborted, id);
        }
        tx_.reset();
        report(gui_, kind, id, error);
    }

    void process(std::uint32_t& nextImageId)
    {
        if (tx_) {
            try {
                if (tx_->tick(*playback_, gui_, id)) {
                    finishTx(EventKind::txFinished);
                }
            } catch (const std::exception& failure) {
                finishTx(EventKind::txFailed, failure.what());
            }
        }
        const auto now = Clock::now();
        if (lastAudio_ && now - *lastAudio_ > 500ms) {
            finishImage(false, false);
            receiver_->resetStream();
            lastAudio_.reset();
        }

        for (int n = 0; n < 16; ++n) {
            std::array<std::uint8_t, maxCaptureSamples * 2> pcm;
            const auto size = capture_.read(pcm.data(), pcm.size());
            if (size < 0) {
                break;
            }
            if (!size || size % 2 != 0) {
                continue;
            }
            lastAudio_ = now;
            if (auto block = receiver_->push(pcm.data(), size / 2)) {
                if (iq_) {
                    sendConstellation(*block);
                }
                if (auto& update = block->image) {
                    if (blocks_) {
                        streamImage(*update, nextImageId);
                    } else if (!update->jpeg.empty()) {
                        if (delivery_.size() < 4) {
                            delivery_.push_back({std::move(*update), mode_, allocateImageId(nextImageId)});
                        } else {
                            report(gui_, EventKind::notice, id, "HS-Modem image output queue full");
                        }
                    }
                }
            }
        }

        if (now >= nextDelivery_) {
            if (!delivery_.empty() && delivery_.front().tick(gui_, id)) {
                delivery_.pop_front();
            }
            for (int n = 0; n < 8 && !blockPackets_.empty(); ++n) {
                const auto& packet = blockPackets_.front();
                gui_.write(packet.data(), packet.size());
                blockPackets_.pop_front();
            }
            nextDelivery_ = now + 10ms;
        }
    }

    const std::uint32_t id;

private:
    void sendConstellation(const detail::ReceiveBlock& block)
    {
        std::array<std::uint8_t, wire::constellationHeaderBytes +
            wire::maxConstellationPoints * wire::constellationPointBytes> packet;
        std::copy_n(wire::constellationMagic, 4, packet.begin());
        lwkit::putEventWord(packet.data() + 4, id);
        packet[8] = static_cast<std::uint8_t>(mode_);
        packet[9] = block.locked;
        auto* next = packet.data() + wire::constellationHeaderBytes;
        const auto writePoint = [](std::uint8_t* dest, float value) {
            const auto quantized = static_cast<std::uint16_t>(
                std::lround(std::clamp(value, -4.f, 4.f) * wire::constellationScale));
            dest[0] = static_cast<std::uint8_t>(quantized);
            dest[1] = static_cast<std::uint8_t>(quantized >> 8);
        };
        for (unsigned i = 0; i < block.pointCount; ++i) {
            writePoint(next, block.points[i].real);
            writePoint(next + 2, block.points[i].imag);
            next += wire::constellationPointBytes;
        }
        gui_.write(packet.data(), next - packet.data());
    }

    struct ImageStream {
        std::uint32_t id;
        std::uint32_t bytes;
        std::bitset<wire::maxImageBlocks> sent;
    };

    void queueBlockPacket(ImageMessageType type, std::size_t offset, const void* data,
                          std::size_t bytes, std::uint8_t flags = 0)
    {
        if (blockPackets_.size() == 2 * (wire::maxImageBlocks + 2)) {
            throw std::runtime_error("HS-Modem image block queue full");
        }
        auto& packet = blockPackets_.emplace_back(imageHeaderBytes + bytes);
        encodeImageHeader(packet.data(), type, mode_, image_wire::blockStream | flags,
                          id, image_->id, image_->bytes, static_cast<std::uint32_t>(offset));
        if (bytes) {
            std::memcpy(packet.data() + imageHeaderBytes, data, bytes);
        }
    }

    void finishImage(bool complete, bool matchesId)
    {
        if (image_) {
            const std::uint8_t flags =
                (complete ? image_wire::complete : 0) | (matchesId ? image_wire::matchesFileId : 0);
            queueBlockPacket(ImageMessageType::end, image_->bytes, nullptr, 0, flags);
            image_.reset();
        }
    }

    void streamImage(const detail::ImageUpdate& update, std::uint32_t& nextId)
    {
        if (update.begin) {
            finishImage(false, false);
            image_ = ImageStream{allocateImageId(nextId), static_cast<std::uint32_t>(update.jpegBytes), {}};
            queueBlockPacket(ImageMessageType::begin, 0, update.filename.data(), update.filename.size());
        }
        if (image_ && update.jpegBytes) {
            const auto index = update.blockIndex;
            const auto offset = wire::imageBlockOffset(index);
            const auto size = std::min(wire::imageBlockCapacity(index), update.jpegBytes - offset);
            queueBlockPacket(ImageMessageType::block, offset,
                             update.block.data() + (index == 0 ? 55 : 0), size);
            image_->sent.set(index);

            // Re-emit any missing blocks recovered from an earlier transmission.
            if (!update.jpeg.empty()) {
                for (std::size_t block = 0; block < wire::imageBlockCount(update.jpegBytes); ++block) {
                    if (!image_->sent.test(block)) {
                        const auto at = wire::imageBlockOffset(block);
                        queueBlockPacket(ImageMessageType::block, at, update.jpeg.data() + at,
                            std::min(wire::imageBlockCapacity(block), update.jpeg.size() - at));
                    }
                }
            }
        }
        if (update.end) {
            finishImage(!update.jpeg.empty(), update.matchesId);
        }
    }

    const UdpSocket& gui_;
    UdpSocket capture_;
    std::optional<UdpSocket> playback_;
    Mode mode_;
    std::unique_ptr<detail::Receiver> receiver_;
    std::unique_ptr<Transmission> tx_;
    std::optional<Clock::time_point> lastAudio_;
    Clock::time_point nextDelivery_{};
    std::deque<OutgoingImage> delivery_;
    const bool blocks_;
    const bool iq_;
    std::optional<ImageStream> image_;
    std::deque<std::vector<std::uint8_t>> blockPackets_;
};

} // namespace

class HsmodemInterface::Impl {
public:
    std::uint16_t start(std::uint16_t guiPort, std::uint16_t controlPort)
    {
        if (!guiPort || guiPort == controlPort) {
            throw std::invalid_argument("Invalid HS-Modem GUI port");
        }
        if (worker_.joinable() && listening_) {
            if (guiPort != guiPort_ || controlPort != requestedControlPort_) {
                throw std::logic_error("Stop HS-Modem before changing its UDP ports");
            }
            return controlPort_;
        }
        stop();
        setError({});
        guiPort_ = guiPort;
        requestedControlPort_ = controlPort;
        stopRequested_ = false;
        std::promise<void> ready;
        auto startup = ready.get_future();
        worker_ = std::thread(&Impl::run, this, std::move(ready));
        try {
            startup.get();
        } catch (...) {
            stop();
            throw;
        }
        return controlPort_;
    }

    void stop() noexcept
    {
        stopRequested_ = true;
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    std::string lastError() const
    {
        const std::lock_guard<std::mutex> lock(errorMutex_);
        return error_;
    }

    std::atomic<bool> enabled{false};

private:
    void setError(std::string message)
    {
        const std::lock_guard<std::mutex> lock(errorMutex_);
        error_ = std::move(message);
    }

    void disable(std::optional<Session>& session) noexcept
    {
        session.reset();
        enabled = false;
    }

    void execute(const UdpSocket& socket, std::optional<Session>& session,
                 std::string_view command, std::string_view args)
    {
        if (command == "DISABLE" && args.empty()) {
            disable(session);
        } else if (command == "ENABLE") {
            if (session) {
                throw std::logic_error("Disable HS-Modem before enabling a new session");
            }
            const auto rx = number(takeWord(args));
            const auto tx = number(takeWord(args));
            const auto id = number(takeWord(args));
            const auto mode = parseMode(takeWord(args));
            const bool blocks = args == "BLOCKS" || args == "BLOCKS IQ";
            const bool iq = args == "IQ" || args == "BLOCKS IQ";
            if (!args.empty() && !blocks && !iq) {
                throw std::invalid_argument("ENABLE accepts only BLOCKS and IQ options");
            }
            if (!id || !validPcmPort(rx, guiPort_, controlPort_) ||
                (tx && !validPcmPort(tx, guiPort_, controlPort_)) || rx == tx) {
                throw std::invalid_argument("Invalid HS-Modem PCM port or session");
            }
            session.emplace(socket, static_cast<int>(rx), static_cast<int>(tx), id, mode, blocks, iq);
            setError({});
            enabled = true;
            report(socket, EventKind::ready, id);
        } else if (!session) {
            throw std::logic_error("Enable HS-Modem before configuring or transmitting");
        } else if (command == "RX_MODE") {
            session->setMode(parseMode(args));
        } else if (command == "TX_START") {
            const auto newline = args.find('\n');
            if (newline == args.npos) {
                throw std::invalid_argument("TX_START requires a mode, LF and JPEG path");
            }
            session->startTx(parseMode(args.substr(0, newline)), args.substr(newline + 1));
        } else if (command == "TX_STOP" && args.empty()) {
            session->finishTx(EventKind::txAborted);
        } else {
            throw std::invalid_argument("Unknown HS-Modem command or arguments");
        }
    }

    void receiveCommand(const UdpSocket& socket, std::optional<Session>& session,
                        std::uint32_t& lastId, std::string& lastReply)
    {
        std::array<std::uint8_t, wire::maxCommandBytes> packet;
        const auto size = socket.read(packet.data(), packet.size(), guiPort_);
        if (size <= 0) {
            return;
        }
        std::string_view data(reinterpret_cast<const char*>(packet.data()), size);
        if (takeWord(data) != "KMH1") {
            return;
        }
        std::uint32_t id;
        try {
            id = number(takeWord(data));
        } catch (const std::invalid_argument&) {
            return;
        }
        if (!id || id < lastId) {
            return;
        }
        if (id != lastId) {
            const auto command = takeWord(data);
            const auto prefix = wire::controlPrefix + std::to_string(id);
            try {
                execute(socket, session, command, data);
                lastReply = prefix + " OK";
            } catch (const std::exception& failure) {
                lastReply = prefix + " ERR\n" + failure.what();
                if (lastReply.size() > lwkit::maxEventBytes) {
                    lastReply.resize(lwkit::maxEventBytes);
                }
            }
            lastId = id;
        }
        socket.write(lastReply.data(), lastReply.size());
    }

    void run(std::promise<void> ready)
    {
        bool started = false;
        try {
            detail::SocketRuntime runtime;
            UdpSocket socket(requestedControlPort_, UdpSocket::Direction::listen, guiPort_);
            controlPort_ = socket.localPort();
            std::optional<Session> session;
            std::uint32_t lastId = 0;
            std::string lastReply;
            listening_ = true;
            ready.set_value();
            started = true;

            try {
                while (!stopRequested_) {
                    if (socket.wait(session ? 5ms : 20ms)) {
                        receiveCommand(socket, session, lastId, lastReply);
                    }
                    if (session) {
                        try {
                            session->process(lastImageId_);
                        } catch (const std::exception& failure) {
                            setError(failure.what());
                            report(socket, EventKind::failed, session->id, failure.what());
                            disable(session);
                        }
                    }
                }
            } catch (const std::exception& failure) {
                if (session) {
                    report(socket, EventKind::failed, session->id, failure.what());
                }
                throw;
            }
        } catch (const std::exception& failure) {
            setError(failure.what());
            if (!started) {
                ready.set_exception(std::current_exception());
            }
        }
        enabled = false;
        listening_ = false;
    }

    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> listening_{false};
    std::thread worker_;
    std::uint16_t guiPort_ = wire::guiPort;
    std::uint16_t requestedControlPort_ = wire::controlPort;
    std::uint16_t controlPort_ = 0;
    std::uint32_t lastImageId_ = 0;
    mutable std::mutex errorMutex_;
    std::string error_;
};

HsmodemInterface::HsmodemInterface() : impl_(std::make_unique<Impl>()) {}
HsmodemInterface::~HsmodemInterface() { stop(); }

void HsmodemInterface::startUdpControl() { startUdpControl(wire::guiPort); }
void HsmodemInterface::startUdpControl(std::uint16_t guiPort) { startUdpControl(guiPort, wire::controlPort); }
std::uint16_t HsmodemInterface::startUdpControl(std::uint16_t guiPort, std::uint16_t controlPort)
{
    return impl_->start(guiPort, controlPort);
}
void HsmodemInterface::stop() noexcept { impl_->stop(); }
bool HsmodemInterface::isRunning() const noexcept { return impl_->enabled; }
std::string HsmodemInterface::lastError() const { return impl_->lastError(); }

} // namespace kmhsmodem
