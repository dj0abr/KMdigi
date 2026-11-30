#include <KMrtty/KMrtty.hpp>

#include "udp.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using Rtty = kmrtty::RttyInterface;
using kmrtty::detail::UdpSocket;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr double tau = 6.283185307179586;
constexpr int rate = 12'000;
constexpr int packetSamples = 120;
constexpr int bitSamples = 264;
constexpr int leadBits = 48;
constexpr int frameSamples = 15 * bitSamples / 2;

void check(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::vector<double> referenceSignal(const std::vector<int>& codes, int bitSamples,
                                    int leadBits, int offsetHz, int tailBits = 0)
{
    std::vector<double> signal;
    double phase = 0;
    const auto tone = [&](bool mark, int count) {
        const int hz = (mark ? 2125 : 2295) + offsetHz;
        for (int i = 0; i < count; ++i) {
            signal.push_back(std::sin(phase));
            phase = std::fmod(phase + tau * hz / rate, tau);
        }
    };

    tone(true, leadBits * bitSamples);
    for (const int code : codes) {
        tone(false, bitSamples);
        for (int bit = 0; bit < 5; ++bit) {
            tone((code & (1 << bit)) != 0, bitSamples);
        }
        tone(true, 3 * bitSamples / 2);
    }
    tone(true, tailBits * bitSamples);
    return signal;
}

std::vector<std::uint8_t> incomingAudio()
{
    // ITA2 codes for BYE 5Z followed by CR/LF. Use an independent oscillator,
    // a slightly slow remote symbol clock, frequency offset and additive noise.
    const auto signal = referenceSignal({31, 25, 21, 1, 4, 27, 16, 31, 17, 8, 2, 31, 31},
                                        267, 3, 12, 2);
    std::mt19937 random(45);
    std::uniform_int_distribution<int> noise(-4500, 4500);
    std::vector<std::uint8_t> pcm;
    for (const auto sample : signal) {
        const auto value = static_cast<std::uint16_t>(std::lround(8500 * sample) + 650 + noise(random));
        pcm.push_back(static_cast<std::uint8_t>(value));
        pcm.push_back(static_cast<std::uint8_t>(value >> 8));
    }
    pcm.resize(((pcm.size() + 239) / 240) * 240);
    return pcm;
}

void verifyTransmittedAudio(const std::vector<int>& pcm, const std::vector<double>& expected)
{
    check(pcm.size() >= expected.size(), "TX stream ended prematurely");
    double squaredError = 0;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const double error = pcm[i] / 16383.5 - expected[i];
        squaredError += error * error;
    }
    check(std::sqrt(squaredError / expected.size()) < 0.02,
          "TX idle frames, text, timing or phase differ from the reference");
}

void testDuplex()
{
    const kmrtty::detail::SocketRuntime network;
    const UdpSocket txAudio(0, UdpSocket::Mode::listen);
    const UdpSocket rxText(0, UdpSocket::Mode::listen);
    Rtty modem;
    int rxAudioPort;
    int txTextPort;
    {
        const UdpSocket rxAudioReserved(0, UdpSocket::Mode::listen);
        const UdpSocket txTextReserved(0, UdpSocket::Mode::listen);
        rxAudioPort = rxAudioReserved.localPort();
        txTextPort = txTextReserved.localPort();
        modem.setUdpPorts(rxAudioPort, txAudio.localPort(), txTextPort, rxText.localPort());
        bool rejected = false;
        try {
            modem.start();
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        check(rejected && !modem.isRunning(), "Start must fail if a listen port is occupied");
    }

    const UdpSocket rxAudio(rxAudioPort, UdpSocket::Mode::send);
    const UdpSocket txText(txTextPort, UdpSocket::Mode::send);
    // Three LTRS frames, AE1B CR/LF 7, two LTRS frames, FIGS 2, and more LTRS.
    const auto expected = referenceSignal({31, 31, 31, 3, 1, 27, 23, 31, 25, 8, 2, 27, 7,
                                           31, 31, 27, 19, 31, 31}, bitSamples, leadBits, 0);
    const auto incoming = incomingAudio();
    // Queue text halfway through the final idle frame in each gap.
    constexpr std::size_t firstInputAt = leadBits * bitSamples + 2 * frameSamples + frameSamples / 2;
    constexpr std::size_t secondInputAt = firstInputAt + 12 * frameSamples;
    const auto began = Clock::now();
    modem.setEnabled(true);
    check(modem.isRunning(), "Modem did not enable");

    const std::string oversized(Rtty::maxTextDatagramBytes + 2, 'Z');
    txText.send(oversized.data(), oversized.size());
    bool firstTextQueued = false;
    bool secondTextQueued = false;
    auto due = began;
    auto lastTx = began;
    std::size_t sent = 0;
    std::vector<int> outgoing;
    std::string decoded;
    const std::string text = u8"ä1b\n7";
    std::array<std::uint8_t, 241> buffer;
    while (Clock::now() - began < 6s) {
        if (firstTextQueued && sent < incoming.size() && Clock::now() >= due) {
            rxAudio.send(incoming.data() + sent, 240);
            sent += 240;
            due += 10ms;
        }

        for (int size = txAudio.receive(buffer.data(), buffer.size()); size >= 0;
             size = txAudio.receive(buffer.data(), buffer.size())) {
            check(size == 240, "Invalid TX UDP packet size");
            for (int i = 0; i < 240; i += 2) {
                const int value = buffer[i] | (buffer[i + 1] << 8);
                outgoing.push_back(value < 32768 ? value : value - 65536);
            }
            lastTx = Clock::now();
        }
        if (!firstTextQueued && outgoing.size() >= firstInputAt) {
            txText.send(text.data(), text.size());
            firstTextQueued = true;
            due = Clock::now();
        }
        if (!secondTextQueued && outgoing.size() >= secondInputAt) {
            txText.send("2", 1);
            secondTextQueued = true;
        }

        for (int size = rxText.receive(buffer.data(), buffer.size()); size >= 0;
             size = rxText.receive(buffer.data(), buffer.size())) {
            decoded.append(reinterpret_cast<const char*>(buffer.data()), size);
        }
        if (sent == incoming.size() && outgoing.size() >= expected.size()) {
            break;
        }
        std::this_thread::sleep_for(1ms);
    }
    check(decoded == "BYE 5Z\r\n", ("Unexpected RX text: " + decoded).c_str());
    verifyTransmittedAudio(outgoing, expected);
    const auto audioDuration = std::chrono::milliseconds(outgoing.size() / packetSamples * 10);
    check(lastTx - began > audioDuration - 100ms, "TX packets were not paced in real time");

    modem.setEnabled(false);
    check(!modem.isRunning() && modem.lastError().empty(), "Modem did not disable cleanly");
    while (txAudio.receive(buffer.data(), buffer.size()) >= 0) {
    }
    check(!txAudio.waitReadable(60ms), "Disabling must end the TX audio stream");

    {
        const UdpSocket otherCapture(rxAudioPort, UdpSocket::Mode::listen);
        const UdpSocket otherPlayback(txAudio.localPort(), UdpSocket::Mode::send);
        const UdpSocket releasedTextPort(txTextPort, UdpSocket::Mode::listen);
        const std::array<std::uint8_t, 2> sample{0x34, 0x12};

        rxAudio.send(sample.data(), sample.size());
        check(otherCapture.waitReadable(300ms), "Replacement module did not receive audio");
        check(otherCapture.receive(buffer.data(), buffer.size()) == static_cast<int>(sample.size())
                  && buffer[0] == sample[0] && buffer[1] == sample[1],
              "Wrong audio at replacement module");

        otherPlayback.send(sample.data(), sample.size());
        check(txAudio.waitReadable(300ms), "Replacement module did not send audio");
        check(txAudio.receive(buffer.data(), buffer.size()) == static_cast<int>(sample.size())
                  && buffer[0] == sample[0] && buffer[1] == sample[1],
              "Disabled modem interfered with playback");
    }

    modem.setEnabled(true);
    check(txAudio.waitReadable(300ms), "Re-enabled modem did not transmit idle audio");
    modem.stop();
}

} // namespace

int main()
{
    try {
        testDuplex();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
