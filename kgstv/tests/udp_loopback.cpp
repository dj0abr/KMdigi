#include <KMkgstv/KMkgstv.hpp>
#include <KMkgstv/UdpImage.hpp>
#include "udp.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace {

using kmkgstv::detail::UdpSocket;
using namespace std::chrono_literals;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

int freePort()
{
    return UdpSocket(0, UdpSocket::Direction::listen).localPort();
}

void checkLifecycle()
{
    UdpSocket images(0, UdpSocket::Direction::listen);
    const auto port = freePort();
    kmkgstv::KgstvInterface first, second;
    first.setUdpPorts(port, images.localPort());
    first.setMode(kmkgstv::Mode::msk);
    first.start();
    require(first.isRunning(), "Start did not bind the audio port");

    second.setUdpPorts(port, images.localPort());
    bool rejected = false;
    try {
        second.start();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected && !second.isRunning() && !second.lastError().empty(),
            "A second worker could claim the same audio port");
    first.setEnabled(false);
    require(!first.isRunning(), "Disable did not join the worker");
    second.setMode(kmkgstv::Mode::fsk4);
    second.setEnabled(true);
    require(second.isRunning() && second.lastError().empty(), "Audio port handoff failed");
    require(!images.wait(20ms), "Silent receiver sent an unexpected UDP packet");
    second.stop();
    first.start();
    first.stop();
}

void checkWire()
{
    constexpr auto size = kmkgstv::imageHeaderBytes;
    const std::array<std::uint8_t, size> valid{'K', 'G', 'S', 'T', 1, 1, 2, 1, 0, 0, 1, 23, 0, 0, 0, 0};
    kmkgstv::ImageMessage message;
    require(kmkgstv::parseImageDatagram(valid.data(), size, message), "Begin packet was rejected");
    require(message.type == kmkgstv::ImageMessageType::begin &&
            message.mode == kmkgstv::Mode::fsk4 && message.convolution && message.imageId == 279,
            "Begin packet was read incorrectly");
    require(!kmkgstv::parseImageDatagram(valid.data(), size - 1, message), "Truncated packet was accepted");
    auto wrong = valid;
    wrong[5] = 2;
    require(!kmkgstv::parseImageDatagram(wrong.data(), size, message), "Tile without RGB data was accepted");
}

void command(const UdpSocket& client, std::string_view request, std::string_view reply)
{
    client.write(request.data(), request.size());
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (!client.wait(100ms)) {
            continue;
        }
        std::array<std::uint8_t, 1025> packet;
        const auto size = client.read(packet.data(), packet.size(), kmkgstv::wire::controlPort);
        if (size > 0) {
            const std::string_view received(reinterpret_cast<const char*>(packet.data()), size);
            if (received.substr(0, 4) == "KMG1") {
                require(received == reply, "Unexpected reply from KG-STV control port");
                return;
            }
        }
    }
    throw std::runtime_error("KG-STV control reply was not received");
}

void playRecording(const char* path, kmkgstv::Mode modulation, bool convolution, const char* rgbPath)
{
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "Could not open PCM recording");
    UdpSocket images(kmkgstv::wire::guiPort, UdpSocket::Direction::listen, kmkgstv::wire::controlPort);
    const auto audioPort = freePort();
    UdpSocket playback(audioPort, UdpSocket::Direction::send);
    kmkgstv::KgstvInterface decoder;
    decoder.startUdpControl();
    command(images, "KMG1 1 ENABLE " + std::to_string(audioPort) + " 1 0", "KMG1 1 OK");
    std::uint32_t activeImage = 0;
    std::bitset<kmkgstv::tileCount> tiles;
    std::array<std::uint8_t, kmkgstv::imageWidth * kmkgstv::imageHeight * 3> pixels{};
    int begin = 0, end = 0;
    bool partial = false;
    const auto receive = [&](bool audioStillPlaying) {
        while (images.wait(2ms)) {
            std::array<std::uint8_t, kmkgstv::maxImageDatagramBytes> packet{};
            const auto size = images.read(packet.data(), static_cast<int>(packet.size()), kmkgstv::wire::controlPort);
            if (size < 0) {
                continue;
            }
            kmkgstv::ImageMessage message;
            require(kmkgstv::parseImageDatagram(packet.data(), static_cast<std::size_t>(size), message),
                    "Invalid image datagram");
            if (message.type == kmkgstv::ImageMessageType::begin) {
                ++begin;
                activeImage = message.imageId;
            }
            require(activeImage != 0 && activeImage == message.imageId, "Image ID changed during reception");
            if (message.type == kmkgstv::ImageMessageType::tile) {
                require(message.mode == modulation && message.convolution == convolution,
                        "Tile reports an unexpected radio mode");
                tiles.set(message.y * kmkgstv::tileColumns + message.x);
                require(message.receivedTiles == tiles.count(), "The number of tiles is inconsistent");
                partial |= audioStillPlaying && tiles.count() < kmkgstv::tileCount;
                for (int row = 0; row < kmkgstv::tileSize; ++row) {
                    const auto y = message.y * kmkgstv::tileSize + row;
                    const auto x = message.x * kmkgstv::tileSize;
                    auto target = pixels.data() + (y * kmkgstv::imageWidth + x) * 3;
                    const auto source = message.rgb.data() + row * kmkgstv::tileSize * 3;
                    std::copy_n(source, kmkgstv::tileSize * 3, target);
                }
            }
            if (message.type == kmkgstv::ImageMessageType::end) {
                ++end;
                require(message.complete() && !message.interrupted && !message.aborted,
                        "Complete recording reported an incomplete or interrupted image");
            }
        }
    };

    std::array<char, 240> pcm{};
    int packets = 0;
    while (input.read(pcm.data(), pcm.size()) || input.gcount() > 0) {
        playback.write(pcm.data(), static_cast<std::size_t>(input.gcount()));
        if (++packets % 16 == 0) {
            receive(true);
        }
    }
    for (int batch = 0; batch < 10; ++batch) {
        pcm.fill(0);
        playback.write(pcm.data(), pcm.size());
    }
    for (int check = 0; check < 25 && end == 0; ++check) {
        if (images.wait(40ms)) {
            receive(false);
        }
    }
    require(end == 1, "No complete on-air END frame was received before DISABLE");
    command(images, "KMG1 2 DISABLE", "KMG1 2 OK");
    std::cout << tiles.count() << "/300 Kacheln, " << begin << " Start, " << end << " Ende\n";
    require(decoder.lastError().empty(), "Receiver worker failed");
    require(partial && begin == 1 && end == 1 && tiles.all(),
            "This recording did not produce one complete, progressive image");

    if (rgbPath) {
        std::ifstream reference(rgbPath, std::ios::binary);
        require(reference.good(), "Could not open RGB reference");
        std::array<std::uint8_t, pixels.size()> expected{};
        require(static_cast<bool>(reference.read(reinterpret_cast<char*>(expected.data()), expected.size())) &&
                reference.peek() == std::char_traits<char>::eof(), "Unexpected RGB reference size");
        int maxError = 0;
        double totalError = 0;
        for (std::size_t n = 0; n < pixels.size(); ++n) {
            const auto difference = std::abs(pixels[n] - expected[n]);
            maxError = std::max(maxError, difference);
            totalError += difference;
        }
        std::cout << "RGB-Abweichung maximal " << maxError
                  << ", Mittelwert " << totalError / pixels.size() << '\n';
        require(maxError <= 1 && totalError / pixels.size() < .01, "RGB output differs from the original");
    }
}

} // namespace

int main(int argc, char* argv[])
{
    try {
        kmkgstv::detail::SocketRuntime runtime;
        if (argc == 1) {
            checkLifecycle();
            checkWire();
        } else {
            require(argc == 4 || argc == 5, "Usage: kmkgstv-udp-test PCM (msk|4fsk) (norm|conv) [RGB]");
            const std::string_view mode = argv[2], fec = argv[3];
            require((mode == "msk" || mode == "4fsk") && (fec == "norm" || fec == "conv"),
                    "Invalid modulation or FEC");
            playRecording(argv[1], mode == "msk" ? kmkgstv::Mode::msk : kmkgstv::Mode::fsk4,
                          fec == "conv", argc == 5 ? argv[4] : nullptr);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
