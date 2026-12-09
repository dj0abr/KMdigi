#include "sample_queue.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <initializer_list>
#include <iostream>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;
using kmaudio::AudioTime;
using kmaudio::detail::SampleQueue;

void read(SampleQueue& queue, AudioTime first, bool gap, std::initializer_list<float> expected,
          std::uint32_t limit = 8)
{
    std::array<float, 8> samples{};
    SampleQueue::CaptureTiming timing;
    const auto count = queue.pop(samples.data(), limit, &timing);
    if (count != expected.size() || !std::equal(expected.begin(), expected.end(), samples.begin())) {
        throw std::runtime_error("Wrong capture samples or a read crossed an overrun");
    }
    if (timing.first != first || timing.discontinuity != gap) {
        throw std::runtime_error("Incorrect capture UTC or discontinuity after an overrun");
    }
}

void checkFullDrop(AudioTime start)
{
    SampleQueue queue;
    queue.prepare(4, 1000);
    const std::array<float, 4> old{1, 2, 3, 4};
    const std::array<float, 4> dropped{90, 91, 92, 93};
    const std::array<float, 2> resumed{5, 6};

    queue.push(old.data(), old.size(), start + 4ms);
    queue.push(dropped.data(), dropped.size(), start + 8ms);
    queue.push(dropped.data(), dropped.size(), start + 12ms);

    read(queue, start, false, {1, 2}, 2);

    queue.push(resumed.data(), resumed.size(), start + 14ms);
    read(queue, start + 2ms, false, {3, 4});
    read(queue, start + 12ms, true, {5, 6});
}

void checkRepeatedPartialDrops(AudioTime start)
{
    SampleQueue queue;
    queue.prepare(8, 1000);
    const std::array<float, 4> first{1, 2, 3, 4};
    const std::array<float, 6> second{5, 6, 7, 8, 90, 91};
    const std::array<float, 4> resumed{9, 10, 11, 92};
    const std::array<float, 3> next{12, 13, 14};

    queue.push(first.data(), first.size(), start + 4ms);
    queue.push(second.data(), second.size(), start + 10ms);
    read(queue, start, false, {1, 2, 3}, 3);

    queue.push(resumed.data(), resumed.size(), start + 14ms);
    read(queue, start + 3ms, false, {4, 5, 6, 7, 8});
    queue.push(next.data(), next.size(), start + 17ms);
    read(queue, start + 10ms, true, {9, 10, 11});
    read(queue, start + 14ms, true, {12, 13}, 2);
    read(queue, start + 16ms, false, {14});
}
} // namespace

int main()
try {
    const AudioTime start{1'760'000'000s};
    checkFullDrop(start);
    checkRepeatedPartialDrops(start);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
