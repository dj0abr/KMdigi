#include "scheduled_output.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace std::chrono_literals;
using State = kmaudio::PlaybackProgress::State;

void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void checkConcurrentPolling()
{
    kmaudio::detail::ScheduledOutput output;
    output.enabled = true;
    const auto start = std::chrono::system_clock::now() + 10s;
    constexpr std::uint64_t runs = 512;

    const auto play = [&](std::uint64_t id) {
        const auto first = start + std::chrono::milliseconds(id);
        if (!output.queue({id, first, first + 1ms, first + 6ms},
                          {0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f})) return false;

        std::array<float, 4> frames;
        output.render(frames.data(), frames.size(), 1000, first - 2ms, 100);
        if (frames != std::array<float, 4>{0, 0, 0.125f, 0.25f}) return false;
        output.render(frames.data(), frames.size(), 1000, first + 2ms, 100);
        if (frames != std::array<float, 4>{0.375f, 0.5f, 0.625f, 0.75f}) return false;

        output.render(frames.data(), frames.size(), 1000, first + 6ms, 100);
        const auto status = output.progress();
        return frames == std::array<float, 4>{} && status.id == id &&
            status.state == State::completed && status.firstSample == first;
    };

    check(play(1), "Incorrect samples or UTC boundaries without concurrent polling");

    std::atomic<bool> polling{false};
    std::atomic<bool> stop{false};
    bool consistent = true;
    std::thread reader([&] {
        do {
            const auto status = output.progress();
            const auto started = status.state == State::playing || status.state == State::completed;
            const auto expected = started ? start + std::chrono::milliseconds(status.id) : kmaudio::AudioTime{};
            if ((status.id == 0) != (status.state == State::idle) ||
                status.state == State::failed || status.firstSample != expected) consistent = false;
            polling.store(true, std::memory_order_relaxed);
        } while (!stop.load(std::memory_order_relaxed));
    });

    while (!polling.load(std::memory_order_relaxed)) std::this_thread::yield();
    bool uninterrupted = true;
    for (std::uint64_t id = 1; id <= runs && uninterrupted; ++id) {
        uninterrupted = play(id);
        output.cancel();
    }
    stop.store(true, std::memory_order_relaxed);
    reader.join();

    check(uninterrupted, "Concurrent status polling changed samples or UTC boundaries");
    check(consistent, "Concurrent status polling read an inconsistent playback snapshot");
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
    const auto rendered = output.render(frames.data(), frames.size(), rate, start + 2ms, 100);
    check(frames == std::array<float, 4>{0.75f, 1, 0, 0}, "Waveform did not play continuously");
    check(rendered == 2, "Audio output tail includes samples past the end of the waveform");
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

    checkConcurrentPolling();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
