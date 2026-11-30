#include <KMsstv/KMsstv.hpp>
#include <KMsstv/UdpImage.hpp>

#include "core/sstv.hpp"
#include "udp.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using kmsstv::ImageMessage;
using kmsstv::ImageMessageType;
using kmsstv::Mode;
using kmsstv::SstvInterface;
using kmsstv::detail::UdpSocket;
namespace codec = qo100::sstv;

constexpr std::array modes{
    Mode::martin1, Mode::martin2, Mode::scottie1, Mode::scottie2
};
constexpr std::array coreModes{
    codec::Mode::martin_m1, codec::Mode::martin_m2, codec::Mode::scottie_1, codec::Mode::scottie_2
};
constexpr std::array<std::uint8_t, 3> txRgb{64, 136, 214};
constexpr std::array<std::uint8_t, 3> rxRgb{195, 73, 122};

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class TestImage {
public:
    TestImage()
    {
        const auto name = "kmsstv-udp-" + std::to_string(Clock::now().time_since_epoch().count());
        directory_ = std::filesystem::temp_directory_path() / name;
        require(std::filesystem::create_directory(directory_), "Could not create temporary directory");
    }

    ~TestImage()
    {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    std::filesystem::path makeBmp() const
    {
        const auto path = directory_ / std::filesystem::u8path(u8"sendebild-größe.bmp");
        // 5x4 RGB24, each scan padded to 16 bytes.
        std::array<std::uint8_t, 118> bmp{};
        bmp[0] = 'B';
        bmp[1] = 'M';
        bmp[2] = bmp.size();
        bmp[10] = 54;
        bmp[14] = 40;
        bmp[18] = 5;
        bmp[22] = 4;
        bmp[26] = 1;
        bmp[28] = 24;
        bmp[34] = 64;
        for (unsigned y = 0; y < 4; ++y) {
            for (unsigned x = 0; x < 5; ++x) {
                const auto start = 54 + y * 16 + x * 3;
                std::reverse_copy(txRgb.begin(), txRgb.end(), bmp.begin() + start);
            }
        }
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bmp.data()), bmp.size());
        require(bool(file), "Could not write test BMP");
        return path;
    }

private:
    std::filesystem::path directory_;
};

void checkPixel(const codec::RgbLine& line, const std::array<std::uint8_t, 3>& expected)
{
    constexpr auto center = 3 * kmsstv::imageWidth / 2;
    for (unsigned color = 0; color < 3; ++color) {
        require(std::abs(int(line[center + color]) - expected[color]) <= 8, "Wrong decoded RGB");
    }
}

void drain(UdpSocket& socket)
{
    std::array<std::uint8_t, 1200> bytes{};
    while (socket.receive(bytes.data(), bytes.size()) >= 0) {}
}

void checkTx(UdpSocket& playback, codec::Mode expected)
{
    const auto deadline = Clock::now() + 5s;
    bool header = false;
    bool line = false;
    unsigned packets = 0;
    Clock::time_point first{};
    codec::Decoder decoder({
        [&](codec::Frame frame) {
            require(frame.mode == expected && !frame.partial, "TX VIS differs from selected mode");
            header = true;
        },
        [&](const codec::Line& row) {
            require(row.index == 0 && row.synchronized, "Wrong first TX line");
            checkPixel(row.rgb, txRgb);
            line = true;
        },
        {}
    });
    while (Clock::now() < deadline && !line) {
        if (!playback.waitReadable(25ms)) {
            continue;
        }
        std::array<std::uint8_t, 241> bytes{};
        require(playback.receive(bytes.data(), bytes.size()) == 240, "Wrong TX PCM packet size");
        if (!packets++) {
            first = Clock::now();
        }
        std::array<std::int16_t, 120> pcm{};
        for (std::size_t i = 0; i < pcm.size(); ++i) {
            const int bits = bytes[2 * i] | (bytes[2 * i + 1] << 8);
            pcm[i] = static_cast<std::int16_t>(bits < 32768 ? bits : bits - 65536);
        }
        decoder.push(pcm.data(), pcm.size());
    }
    require(header && line, "Expected a VIS header and first row in TX audio");
    require(Clock::now() - first >= 800ms, "TX was sent in a burst instead of at audio rate");
}

void injectImage(int capturePort, codec::Mode mode, bool full)
{
    const UdpSocket capture(capturePort, UdpSocket::Direction::send);
    std::array<std::uint8_t, 1201> bytes{};
    capture.send(bytes.data(), 1);
    capture.send(bytes.data(), bytes.size());
    auto image = std::make_unique<codec::Image>();
    for (auto& row : *image) {
        for (unsigned x = 0; x < codec::width; ++x) {
            std::copy(rxRgb.begin(), rxRgb.end(), row.begin() + 3 * x);
        }
    }
    codec::Encoder encoder(mode, *image);
    std::array<std::int16_t, 600> pcm{};
    const auto limit = full ? 3000 : 40;
    for (int i = 0; i < limit; ++i) {
        const auto count = encoder.read(pcm.data(), pcm.size());
        for (std::size_t j = 0; j < count; ++j) {
            const auto bits = static_cast<std::uint16_t>(pcm[j]);
            bytes[2 * j] = static_cast<std::uint8_t>(bits);
            bytes[2 * j + 1] = static_cast<std::uint8_t>(bits >> 8);
        }
        if (count < pcm.size()) {
            std::fill(bytes.begin() + 2 * count, bytes.begin() + 2 * pcm.size(), 0);
        }
        capture.send(bytes.data(), 2 * pcm.size());
        // Accelerate the RX fixture while keeping the OS receive queue bounded.
        std::this_thread::sleep_for(2ms);
        if (count < pcm.size()) {
            // The decoder needs samples after the raster to flush its FIR.
            bytes.fill(0);
            capture.send(bytes.data(), 2 * pcm.size());
            break;
        }
    }
}

void checkRx(UdpSocket& images, Mode mode, bool complete, std::uint64_t previousId,
             const SstvInterface& sstv)
{
    std::uint64_t imageId = 0;
    int rows = 0;
    const auto deadline = Clock::now() + 25s;
    while (Clock::now() < deadline) {
        if (!images.waitReadable(25ms)) {
            continue;
        }
        std::array<std::uint8_t, kmsstv::maxImageDatagramBytes> bytes{};
        const auto count = images.receive(bytes.data(), bytes.size());
        ImageMessage message;
        require(count > 0 && kmsstv::decodeImageDatagram(bytes.data(), count, message),
                "Invalid image datagram");
        require(message.mode == mode && !message.partial, "Wrong RX VIS / partial marker");
        if (message.type == ImageMessageType::begin) {
            require(!imageId && message.imageId > previousId, "Missing new image ID");
            require(sstv.isTransmitting(), "RX started without simultaneous TX");
            imageId = message.imageId;
        } else if (message.type == ImageMessageType::line) {
            require(imageId && message.imageId == imageId, "RX line without matching image");
            require(message.row == rows++, "RX rows were lost or out of order");
            checkPixel(message.rgb, rxRgb);
        } else {
            require(imageId && message.imageId == imageId, "RX end without matching image");
            require(message.complete == complete, "Wrong complete marker");
            require(complete ? rows == kmsstv::imageHeight : rows > 0 && rows < kmsstv::imageHeight,
                    "Unexpected count of decoded rows");
            return;
        }
    }
    throw std::runtime_error("Timed out waiting for RX image end");
}

void run()
{
    const kmsstv::detail::SocketRuntime runtime;
    UdpSocket playback(0, UdpSocket::Direction::receive);
    UdpSocket images(0, UdpSocket::Direction::receive);
    int capturePort = 0;
    {
        const UdpSocket freeCapture(0, UdpSocket::Direction::receive);
        capturePort = freeCapture.localPort();
    }

    TestImage file;
    const auto bmp = file.makeBmp();
    SstvInterface sstv;
    sstv.setUdpPorts(capturePort, playback.localPort(), images.localPort());
    sstv.start();
    require(sstv.isRunning(), "Workers did not start");
    require(!playback.waitReadable(50ms), "Unexpected idle audio");

    SstvInterface successor;
    successor.setUdpPorts(capturePort, playback.localPort(), images.localPort());
    bool conflict = false;
    try {
        successor.start();
    } catch (const std::runtime_error&) {
        conflict = true;
    }
    require(conflict && !successor.isRunning(), "Capture port was not exclusive");

    sstv.setImageFile(bmp);
    bool invalidFile = false;
    try {
        sstv.setImageFile(bmp.parent_path() / "missing.png");
    } catch (const std::runtime_error&) {
        invalidFile = true;
    }
    require(invalidFile, "Missing image was accepted");

    for (std::size_t i = 0; i < modes.size(); ++i) {
        const auto rx = modes.size() - 1 - i;
        const bool full = i == 0;
        sstv.setTxMode(modes[i]);
        sstv.startTransmission();
        auto tx = std::async(std::launch::async, checkTx, std::ref(playback), coreModes[i]);
        auto input = std::async(std::launch::async, injectImage, capturePort, coreModes[rx], full);
        checkRx(images, modes[rx], full, i, sstv);
        input.get();
        tx.get();
        sstv.stopTransmission();
        require(!sstv.isTransmitting() && sstv.isRunning(), "Stopping TX also stopped RX");
        drain(playback);
        require(!playback.waitReadable(35ms), "Audio sent after TX stop");
    }

    sstv.setEnabled(false);
    require(!sstv.isRunning() && sstv.lastError().empty(), "SSTV did not shut down cleanly");
    successor.start();
    require(successor.isRunning(), "Disabling SSTV did not release the capture port");
    successor.stop();
    sstv.setEnabled(true);
    require(sstv.isRunning(), "Re-enabling SSTV failed");
}

} // namespace

int main()
{
    try {
        run();
        std::cout << "Four TX/RX VIS modes, RGB, complete and interrupted UDP frames, port handover passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
