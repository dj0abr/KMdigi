#include "scheduled_output.hpp"

#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;
using State = kmaudio::PlaybackProgress::State;

void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
} // namespace

int main()
try {
    kmaudio::detail::ScheduledOutput output;
    output.enabled = true;
    const auto start = std::chrono::system_clock::now() + 1s;
    const kmaudio::PlaybackWindow window{1, start, start + 10ms, start + 30ms};
    std::array<float, 4> frames;
    constexpr int rate = 1000;

    check(output.queue(window, {0.25f, 0.5f, 0.75f, 1}), "Could not queue scheduled audio");
    output.render(frames.data(), frames.size(), rate, start - 8ms, 100);
    check(frames == std::array<float, 4>{} && output.progress().state == State::waiting,
          "Audio played before its UTC slot");
    output.render(frames.data(), frames.size(), rate, start - 2ms, 100);
    check(frames == std::array<float, 4>{0, 0, 0.25f, 0.5f} &&
          output.progress().firstSample == start, "Incorrect in-buffer UTC start");
    output.render(frames.data(), frames.size(), rate, start + 2ms, 100);
    check(frames == std::array<float, 4>{0.75f, 1, 0, 0}, "Waveform did not play continuously");
    output.render(frames.data(), frames.size(), rate, start + 6ms, 100);
    check(output.progress().state == State::completed, "Playback completion was not reported");

    check(output.queue(window, {0.25f, 0.5f, 0.75f, 1}), "Could not queue late audio");
    output.render(frames.data(), frames.size(), rate, start + 2ms, 50);
    check(frames == std::array<float, 4>{0.375f, 0.5f, 0, 0},
          "Late playback did not skip the expired prefix");
    output.cancel();
    output.render(frames.data(), frames.size(), rate, start + 4ms, 100);
    check(frames == std::array<float, 4>{} && output.progress().state == State::idle,
          "Cancelled playback resumed");

    check(output.queue(window, {0.25f}), "Could not queue expired audio for test");
    output.render(frames.data(), frames.size(), rate, start + 11ms, 100);
    check(frames == std::array<float, 4>{} && output.progress().state == State::failed,
          "Playback was allowed after its latest start");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
